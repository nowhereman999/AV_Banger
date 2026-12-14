#include "protocol.h"

unsigned proto_build(uint8_t *o, uint8_t cmd, const uint8_t *d, uint8_t len)
{
    unsigned n = 0, s;
    o[n++] = 0xAA; o[n++] = cmd; o[n++] = len;
    for (unsigned i = 0; i < len; i++) o[n++] = d[i];
    s = 0; for (unsigned i = 0; i < n; i++) s += o[i];
    o[n++] = (uint8_t)s;
    return n;
}

