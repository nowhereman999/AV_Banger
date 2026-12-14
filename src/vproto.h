/* AV_Banger 1.4 video command lengths. SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef AVB_VPROTO_H
#define AVB_VPROTO_H
#include <stdint.h>

/* Header bytes following a video opcode, and additional payload after the header. */
unsigned vproto_header(uint8_t op);
unsigned vproto_body(uint8_t op, uint8_t first);
#endif
