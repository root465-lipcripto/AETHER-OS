#include "hda.h"
#include "pci.h"
#include "vm.h"

#define HDA_DEVICE_CLASS 0x04u
#define HDA_DEVICE_SUBCLASS 0x03u
#define HDA_GCTL 0x08u
#define HDA_STATESTS 0x0eu
#define HDA_CORBLBASE 0x40u
#define HDA_CORBUBASE 0x44u
#define HDA_CORBWP 0x48u
#define HDA_CORBRP 0x4au
#define HDA_CORBCTL 0x4cu
#define HDA_CORBSIZE 0x4eu
#define HDA_RIRBLBASE 0x50u
#define HDA_RIRBUBASE 0x54u
#define HDA_RIRBWP 0x58u
#define HDA_RINTCNT 0x5au
#define HDA_RIRBCTL 0x5cu
#define HDA_RIRBSTS 0x5du
#define HDA_RING_COUNT 256u
#define HDA_POLL_LIMIT 1000000u
#define HDA_PARAMETER 0x0f00u
#define HDA_PARAM_SUBORDINATE_NODES 0x04u
#define HDA_PARAM_FUNCTION_GROUP_TYPE 0x05u
#define HDA_PARAM_WIDGET_CAPABILITIES 0x09u
#define HDA_FUNCTION_GROUP_AUDIO 0x01u
#define HDA_WIDGET_AUDIO_OUTPUT 0x01u
#define HDA_WIDGET_PIN_COMPLEX 0x04u

struct hda_rirb_entry { uint32_t response, extension; };

static volatile uint32_t corb[HDA_RING_COUNT] __attribute__((aligned(128)));
static volatile struct hda_rirb_entry rirb[HDA_RING_COUNT] __attribute__((aligned(128)));
static uintptr_t registers;
static uint8_t codec_address;
static uint32_t codec_id;
static uint16_t audio_function_group_count;
static uint16_t widget_count;
static uint16_t output_converter_count;
static uint16_t pin_complex_count;
static uint8_t rirb_read_pointer;
static const char *error;
static bool initialized;

static uint8_t read8(uint16_t offset) {
    return *(volatile uint8_t *)(registers + offset);
}
static uint16_t read16(uint16_t offset) {
    return *(volatile uint16_t *)(registers + offset);
}
static uint32_t read32(uint16_t offset) {
    return *(volatile uint32_t *)(registers + offset);
}
static void write8(uint16_t offset, uint8_t value) {
    *(volatile uint8_t *)(registers + offset) = value;
}
static void write16(uint16_t offset, uint16_t value) {
    *(volatile uint16_t *)(registers + offset) = value;
}
static void write32(uint16_t offset, uint32_t value) {
    *(volatile uint32_t *)(registers + offset) = value;
}
static void io_fence(void) { __asm__ volatile("mfence" ::: "memory"); }
static bool wait_mask(uint16_t offset, uint32_t mask, bool set) {
    for (uint32_t i=0; i<HDA_POLL_LIMIT; ++i) {
        bool current=(read32(offset)&mask)==mask;
        if (current==set) return true;
        __asm__ volatile("pause");
    }
    return false;
}
static bool controller_reset(void) {
    uint32_t control=read32(HDA_GCTL);
    write32(HDA_GCTL,control&~1u);
    if (!wait_mask(HDA_GCTL,1u,false)) { error="controller reset did not assert"; return false; }
    write32(HDA_GCTL,control|1u);
    if (!wait_mask(HDA_GCTL,1u,true)) { error="controller reset did not release"; return false; }
    /* Let the link observe reset deassertion before sampling codec STATESTS. */
    for (uint32_t i=0; i<100000u; ++i) __asm__ volatile("pause");
    if (!read16(HDA_STATESTS)) { error="no codec reported on the HDA link"; return false; }
    return true;
}
static bool ring_start(void) {
    write8(HDA_CORBCTL,0);
    write8(HDA_RIRBCTL,0);
    if (!wait_mask(HDA_CORBCTL,2u,false) || !wait_mask(HDA_RIRBCTL,2u,false)) {
        error="command rings did not stop"; return false;
    }
    uint8_t corb_size=read8(HDA_CORBSIZE), rirb_size=read8(HDA_RIRBCTL+2u);
    if (!(corb_size&0x40u) || !(rirb_size&0x40u)) {
        error="256-entry command rings are unavailable"; return false;
    }
    write8(HDA_CORBSIZE,(uint8_t)((corb_size&0xf0u)|2u));
    write8(HDA_RIRBCTL+2u,(uint8_t)((rirb_size&0xf0u)|2u));
    if ((read8(HDA_CORBSIZE)&3u)!=2u || (read8(HDA_RIRBCTL+2u)&3u)!=2u) {
        error="controller rejected 256-entry command rings"; return false;
    }
    write16(HDA_CORBRP,0x8000u);
    if (!(read16(HDA_CORBRP)&0x8000u)) { error="CORB read pointer reset failed"; return false; }
    write16(HDA_CORBRP,0);
    write16(HDA_CORBWP,0);
    write16(HDA_RIRBWP,0x8000u);
    if (read16(HDA_RIRBWP)&0x8000u) { error="RIRB write pointer reset did not clear"; return false; }
    rirb_read_pointer=0;
    write32(HDA_CORBLBASE,(uint32_t)(uintptr_t)corb);
    write32(HDA_CORBUBASE,(uint32_t)((uint64_t)(uintptr_t)corb>>32));
    write32(HDA_RIRBLBASE,(uint32_t)(uintptr_t)rirb);
    write32(HDA_RIRBUBASE,(uint32_t)((uint64_t)(uintptr_t)rirb>>32));
    write16(HDA_RINTCNT,1);
    io_fence();
    /* Enable response IRQ status even though the kernel polls, so each
       RINTCNT batch can be acknowledged and command DMA can continue. */
    write8(HDA_RIRBCTL,3u);
    write8(HDA_CORBCTL,2u);
    if (!wait_mask(HDA_CORBCTL,2u,true) || !wait_mask(HDA_RIRBCTL,2u,true)) {
        error="command ring DMA did not start"; return false;
    }
    return true;
}
static bool codec_verb(uint8_t address, uint8_t node, uint16_t verb,
                       uint8_t parameter, uint32_t *response) {
    uint16_t write_pointer=read16(HDA_CORBWP)&0xffu;
    uint8_t next=(uint8_t)(write_pointer+1u);
    uint32_t command=((uint32_t)(address&0x0fu)<<28)|((uint32_t)node<<20)|
                     ((uint32_t)(verb&0x0fffu)<<8)|parameter;
    corb[next]=command;
    io_fence();
    write16(HDA_CORBWP,next);
    for (uint32_t i=0; i<HDA_POLL_LIMIT; ++i) {
        uint16_t pointer=read16(HDA_RIRBWP)&0xffu;
        if (pointer!=rirb_read_pointer) {
            io_fence();
            struct hda_rirb_entry entry=rirb[pointer];
            rirb_read_pointer=(uint8_t)pointer;
            /* Acknowledge each response so RINTCNT can admit the next verb. */
            write8(HDA_RIRBSTS,1u);
            if ((entry.extension&0x0fu)!=address || (entry.extension&0x10u)) {
                error="unexpected unsolicited codec response"; return false;
            }
            *response=entry.response;
            return true;
        }
        __asm__ volatile("pause");
    }
    error="codec command timed out";
    return false;
}

static bool codec_parameter(uint8_t address,uint8_t node,uint8_t parameter,
                            uint32_t *response) {
    return codec_verb(address,node,HDA_PARAMETER,parameter,response);
}

static bool node_range(uint32_t response,uint8_t *first,uint8_t *count) {
    uint32_t start=(response>>16)&0xffu;
    uint32_t total=response&0xffu;
    if (start>0x7fu || total>0x80u-start) return false;
    *first=(uint8_t)start;
    *count=(uint8_t)total;
    return true;
}

static bool discover_widgets(uint8_t address,uint8_t function_group) {
    uint32_t nodes_response;
    uint8_t first,count;
    if (!codec_parameter(address,function_group,HDA_PARAM_SUBORDINATE_NODES,
                         &nodes_response)) {
        if (!error) error="cannot query HDA widget node range";
        return false;
    }
    if (!node_range(nodes_response,&first,&count)) {
        error="invalid HDA widget node range"; return false;
    }
    for (uint16_t offset=0; offset<count; ++offset) {
        uint8_t node=(uint8_t)(first+offset);
        uint32_t capabilities;
        if (!codec_parameter(address,node,HDA_PARAM_WIDGET_CAPABILITIES,
                             &capabilities)) {
            if (!error) error="cannot query HDA widget capabilities";
            return false;
        }
        uint8_t type=(uint8_t)((capabilities>>20)&0x0fu);
        ++widget_count;
        if (type==HDA_WIDGET_AUDIO_OUTPUT) ++output_converter_count;
        if (type==HDA_WIDGET_PIN_COMPLEX) ++pin_complex_count;
    }
    return true;
}

static bool discover_function_groups(uint8_t address) {
    uint32_t groups_response;
    uint8_t first,count;
    if (!codec_parameter(address,0,HDA_PARAM_SUBORDINATE_NODES,
                         &groups_response)) {
        if (!error) error="cannot query HDA function-group node range";
        return false;
    }
    if (!node_range(groups_response,&first,&count)) {
        error="invalid HDA function-group node range"; return false;
    }
    for (uint16_t offset=0; offset<count; ++offset) {
        uint8_t node=(uint8_t)(first+offset);
        uint32_t type;
        if (!codec_parameter(address,node,HDA_PARAM_FUNCTION_GROUP_TYPE,&type)) {
            if (!error) error="cannot query HDA function-group type";
            return false;
        }
        if ((type&0xffu)!=HDA_FUNCTION_GROUP_AUDIO) continue;
        if (audio_function_group_count==UINT16_MAX) {
            error="HDA function-group count overflow"; return false;
        }
        ++audio_function_group_count;
        if (!discover_widgets(address,node)) return false;
    }
    return true;
}

bool aether_hda_init(void) {
    if (initialized) return codec_id!=0;
    initialized=true;
    error="no PCI HDA controller found";
    uint32_t count=aether_pci_count();
    for (uint32_t i=0; i<count; ++i) {
        struct aether_pci_device device;
        uint64_t base,size;
        if (!aether_pci_get(i,&device) || device.class_code!=HDA_DEVICE_CLASS ||
            device.subclass!=HDA_DEVICE_SUBCLASS) continue;
        if (!aether_pci_memory_bar(&device,0,&base,&size) || size<0x60u) {
            error="invalid HDA controller BAR"; continue;
        }
        if (!aether_vm_map_mmio(base,0x60u,&registers)) {
            error="cannot map HDA controller registers"; continue;
        }
        uint32_t command;
        if (!aether_pci_read_config32(&device,4,&command) ||
            !aether_pci_write_config16(&device,4,(uint16_t)command|0x0006u)) {
            error="cannot enable HDA PCI memory and bus mastering"; continue;
        }
        if (!controller_reset() || !ring_start()) continue;
        uint16_t codecs=read16(HDA_STATESTS);
        for (uint8_t address=0; address<16; ++address) {
            if (!(codecs&(uint16_t)(1u<<address))) continue;
            uint32_t id;
            if (!codec_verb(address,0,0x0f00u,0,&id)) continue;
            codec_address=address;
            codec_id=id;
            if (!discover_function_groups(address)) return false;
            if (!audio_function_group_count || !widget_count) {
                error="codec has no discoverable audio widgets"; return false;
            }
            error=0;
            return true;
        }
    }
    return false;
}
bool aether_hda_present(void) { return codec_id!=0; }
uint8_t aether_hda_codec_address(void) { return codec_address; }
uint32_t aether_hda_codec_id(void) { return codec_id; }
uint16_t aether_hda_audio_function_group_count(void) { return audio_function_group_count; }
uint16_t aether_hda_widget_count(void) { return widget_count; }
uint16_t aether_hda_output_converter_count(void) { return output_converter_count; }
uint16_t aether_hda_pin_complex_count(void) { return pin_complex_count; }
const char *aether_hda_error(void) { return error ? error : ""; }
