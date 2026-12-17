#include "rtc.h"

static bool leap(unsigned year) {
    return year%4u==0 && (year%100u!=0 || year%400u==0);
}
static unsigned month_days(unsigned year, unsigned month) {
    static const uint8_t days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    if (!month || month>12) return 0;
    return days[month-1]+(month==2 && leap(year));
}
static int decode(uint8_t value, bool binary) {
    if (binary) return value;
    if ((value&15u)>9 || (value>>4)>9) return -1;
    return (value>>4)*10+(value&15u);
}
bool aether_rtc_decode(const struct aether_rtc_sample *s, uint64_t *seconds) {
    if (!s || !seconds || (s->status_b&0x80u)) return false;
    bool binary=(s->status_b&4u)!=0, full_day=(s->status_b&2u)!=0;
    bool pm=(s->hour&0x80u)!=0;
    if (full_day && pm) return false;
    int sec=decode(s->second,binary), min=decode(s->minute,binary);
    int hour=decode(s->hour&0x7fu,binary), day=decode(s->day,binary);
    int month=decode(s->month,binary), year=decode(s->year,binary);
    if (sec<0 || sec>59 || min<0 || min>59 || hour<0 ||
        day<1 || month<1 || month>12 || year<0 || year>99) return false;
    if (full_day) { if (hour>23) return false; }
    else {
        if (hour<1 || hour>12) return false;
        hour=hour%12+(pm ? 12 : 0);
    }
    year+=2000;
    if ((unsigned)day>month_days((unsigned)year,(unsigned)month)) return false;
    uint64_t days=0;
    for (unsigned y=2000; y<(unsigned)year; ++y) days+=leap(y) ? 366u : 365u;
    for (unsigned m=1; m<(unsigned)month; ++m) days+=month_days((unsigned)year,m);
    days+=(unsigned)day-1u;
    *seconds=((days*24u+(unsigned)hour)*60u+(unsigned)min)*60u+(unsigned)sec;
    return true;
}
uint64_t aether_rtc_format(uint64_t seconds) {
    unsigned sec=(unsigned)(seconds%60u); seconds/=60u;
    unsigned min=(unsigned)(seconds%60u); seconds/=60u;
    unsigned hour=(unsigned)(seconds%24u); uint64_t days=seconds/24u;
    unsigned year=2000;
    while (year<=9999) {
        unsigned n=leap(year) ? 366u : 365u;
        if (days<n) break;
        days-=n; ++year;
    }
    if (year>9999) return 0;
    unsigned month=1;
    while (days>=month_days(year,month)) { days-=month_days(year,month); ++month; }
    return (((((uint64_t)year*100u+month)*100u+days+1u)*100u+hour)*100u+min)*100u+sec;
}
