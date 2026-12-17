#include "gpt.h"

/* Type GUID 2126eaea-99d3-4046-88db-6d907e4c5c6d, in GPT byte order. */
static const uint8_t afs_type[16] = {
    0xea,0xea,0x26,0x21,0xd3,0x99,0x46,0x40,0x88,0xdb,0x6d,0x90,0x7e,0x4c,0x5c,0x6d
};
static const uint8_t esp_type[16] = {
    0x28,0x73,0x2a,0xc1,0x1f,0xf8,0xd2,0x11,0xba,0x4b,0x00,0xa0,0xc9,0x3e,0xc9,0x3b
};
static const uint8_t signature[8] = {'E','F','I',' ','P','A','R','T'};
/* The kernel calls the selector under the storage lock. */
static uint8_t page[4096];
struct range { uint64_t first, last; uint8_t id[16]; };
static struct range ranges[128];

static uint32_t u32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}
static uint64_t u64(const uint8_t *p) { return u32(p) | (uint64_t)u32(p+4)<<32; }
static bool equal(const uint8_t *a, const uint8_t *b, size_t n) {
    for (size_t i=0; i<n; ++i) if (a[i]!=b[i]) return false;
    return true;
}
static bool nonzero(const uint8_t *a, size_t n) {
    for (size_t i=0; i<n; ++i) if (a[i]) return true;
    return false;
}
static void copy(uint8_t *a, const uint8_t *b, size_t n) {
    for (size_t i=0; i<n; ++i) a[i]=b[i];
}
static uint32_t crc_update(uint32_t crc, const uint8_t *p, size_t n) {
    for (size_t i=0; i<n; ++i) {
        crc ^= p[i];
        for (unsigned bit=0; bit<8; ++bit)
            crc = (crc>>1) ^ ((0u-(crc&1u)) & 0xedb88320u);
    }
    return crc;
}
struct header {
    uint64_t first, last, entries;
    uint32_t count, crc;
    uint8_t id[16];
};
static bool header_read(aether_gpt_read read, void *ctx, uint64_t lba,
                        uint64_t alternate, uint64_t total, uint32_t unit,
                        struct header *h) {
    if (!read(ctx, lba*unit, page, unit) || !equal(page,signature,8) ||
        u32(page+8)!=0x00010000u || u32(page+20)!=0) return false;
    uint32_t size=u32(page+12), stored=u32(page+16);
    if (size<92 || size>unit*512u) return false;
    for (unsigned i=16; i<20; ++i) page[i]=0;
    if (~crc_update(~0u,page,size)!=stored || u64(page+24)!=lba ||
        u64(page+32)!=alternate) return false;
    h->first=u64(page+40); h->last=u64(page+48);
    copy(h->id,page+56,16);
    h->entries=u64(page+72); h->count=u32(page+80); h->crc=u32(page+88);
    if (!nonzero(h->id,16) || !h->count || h->count>128 || u32(page+84)!=128 ||
        h->first<2 || h->first>h->last || h->last>=total-1) return false;
    uint64_t table_blocks=((uint64_t)h->count*128u+unit*512u-1)/(unit*512u);
    if (h->entries<2 || h->entries>=total || table_blocks>total-h->entries) return false;
    if (lba==1)
        return h->entries+table_blocks<=h->first;
    return h->entries>h->last && h->entries+table_blocks<=lba;
}
static bool table_read(aether_gpt_read read, void *ctx, const struct header *h,
                       uint32_t unit, bool select, const uint8_t *boot_esp,
                       struct aether_volume *v) {
    uint32_t crc=~0u, remaining=h->count, index=0, used=0;
    bool found=false;
    bool found_esp=!boot_esp;
    uint32_t per=unit*512u/128u;
    while (remaining) {
        uint32_t entries=remaining<per ? remaining : per;
        if (!read(ctx,(h->entries + index/per)*unit,page,unit)) return false;
        crc=crc_update(crc,page,(size_t)entries*128u);
        if (select) for (uint32_t i=0; i<entries; ++i) {
            const uint8_t *p=page+i*128u;
            if (!nonzero(p,16)) continue;
            uint64_t first=u64(p+32), last=u64(p+40);
            if (!nonzero(p+16,16) || first<h->first || first>last || last>h->last)
                return false;
            for (uint32_t j=0; j<used; ++j)
                if (!(last<ranges[j].first || first>ranges[j].last) ||
                    equal(p+16,ranges[j].id,16)) return false;
            ranges[used].first=first; ranges[used].last=last;
            copy(ranges[used++].id,p+16,16);
            if (boot_esp && equal(p,esp_type,16) && equal(p+16,boot_esp,16))
                found_esp=true;
            if (equal(p,afs_type,16)) {
                if (found || first>UINT64_MAX/unit || last-first+1>UINT64_MAX/unit)
                    return false;
                v->start=first*unit; v->sectors=(last-first+1)*unit;
                if ((v->start%8) || (v->sectors%8) || v->sectors<2048) return false;
                copy(v->partition_id,p+16,16); found=true;
            }
        }
        remaining-=entries; index+=entries;
    }
    return ~crc==h->crc && (!select || (found && found_esp));
}
bool aether_gpt_select(aether_gpt_read read, void *ctx, uint64_t sectors,
                       uint32_t logical, const uint8_t *boot_esp, const uint8_t *boot_disk,
                       struct aether_volume *v) {
    if (!read || !v || (logical!=512 && logical!=4096)) return false;
    uint32_t unit=logical/512;
    if (sectors<2u*unit || sectors%unit || !read(ctx,0,page,unit)) return false;
    uint8_t types[4];
    bool mbr=page[510]==0x55 && page[511]==0xaa;
    unsigned protective=0, other=0;
    for (unsigned i=0; i<4; ++i) {
        types[i]=page[446+i*16+4];
        if (types[i]==0xee) ++protective;
        else if (types[i]) ++other;
    }
    if (!read(ctx,unit,page,unit)) return false;
    bool magic=equal(page,signature,8);
    if (!mbr || !protective) {
        if (boot_esp || boot_disk || magic || (mbr && (other || protective))) return false;
        v->start=0; v->sectors=sectors; v->gpt=false;
        for (unsigned i=0; i<16; ++i) v->disk_id[i]=v->partition_id[i]=0;
        return true;
    }
    if (protective!=1 || other || !magic) return false;
    uint64_t total=sectors/unit;
    struct header primary, backup;
    if (total<6 || !header_read(read,ctx,1,total-1,total,unit,&primary) ||
        !header_read(read,ctx,total-1,1,total,unit,&backup) ||
        primary.first!=backup.first || primary.last!=backup.last ||
        primary.count!=backup.count || primary.crc!=backup.crc ||
        !equal(primary.id,backup.id,16) ||
        (boot_disk && !equal(primary.id,boot_disk,16))) return false;
    if (!table_read(read,ctx,&primary,unit,true,boot_esp,v) ||
        !table_read(read,ctx,&backup,unit,false,0,v)) return false;
    v->gpt=true; copy(v->disk_id,primary.id,16);
    return true;
}
bool aether_gpt_same(const struct aether_volume *a, const struct aether_volume *b) {
    return a->gpt==b->gpt && a->start==b->start && a->sectors==b->sectors &&
        equal(a->disk_id,b->disk_id,16) && equal(a->partition_id,b->partition_id,16);
}
