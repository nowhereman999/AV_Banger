/* GPL-2.0-or-later. Atomic mirror transaction: scroll + bounded patch records. */
#ifndef MIRROR3_WIRE_H
#define MIRROR3_WIRE_H
#include <stdint.h>
static inline int mirror3_batch_valid(const uint8_t *p,unsigned n)
{
    if(n<2 || n>240 || p[0]!=3 || p[1]>15 || (n==2 && !p[1])) return 0;
    for(unsigned i=2;i<n;) {
        if(n-i<3) return 0;
        unsigned offset=((unsigned)p[i]<<8)|p[i+1], count=p[i+2];
        if(!count || count>128 || offset+count>512 || count>n-i-3) return 0;
        i+=3+count;
    }
    return 1;
}
#endif
