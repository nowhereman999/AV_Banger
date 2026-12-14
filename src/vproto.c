/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "vproto.h"

static const uint8_t sub_args[128] = {
    /* 00 */ 0, 1, 1, 4, 2, 2, 3, 2, 2, 1, 1, 4, 0, 0, 0, 0,   /* 0B TINT r g b a (CAPS2 0400) */
    /* 10 */ 3, 5, 3, 6, 4, 2, 3, 2, 2, 2, 5, 2, 1, 5, 3, 3,
    /* 20 */ 1, 2, 4, 2, 2, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    /* 30 */ 2, 4, 5, 5, 3, 2, 2, 4, 2, 6, 0, 0, 0, 0, 0, 0,
    /* 40 */ 1, 2, 2, 1, 5, 5, 3, 1, 0, 0, 0, 0, 0, 0, 0, 0,
    /* 50 */ 1, 8, 8, 8, 5, 5, 11, 9, 4, 0, 7, 4, 0, 0, 0, 0,   /* 5A PAINT 7, 5B PRESET 4 (CAPS3 0100) */
    /* 60 */ 5, 6, 1, 2, 2, 0, 0, 0, 3, 0, 8, 0, 0, 0, 0, 0,
    /* 70 */ 0, 0, 1, 1, 0, 0, 0, 0, 1, 3, 5, 2, 0, 0, 0, 0,
};

unsigned vproto_header(uint8_t op)
{
    static const uint8_t sizes[] = {1,1,3,2,2,0,4,3,2,3,2,2,0,0,0,0};
    return op >= 0x40 && op <= 0x4f ? sizes[op-0x40] : 0;
}

unsigned vproto_body(uint8_t op, uint8_t first)
{
    if (op == 0x41) return first;
    if (op == 0x40 && first < sizeof sub_args) return sub_args[first];
    return 0;
}
