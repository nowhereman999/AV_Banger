// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <memory>
namespace avb {
enum class Chip { SN, SN94, Sega, AY, YM2149, OPL2, OPL3, OPLL, OPM, OPN2, OPN, OPNA, OPL, OPL4 };
struct Stereo { int l=0,r=0; };
struct Voice {
    virtual ~Voice() = default;
    virtual void reset()=0;
    virtual void write(unsigned bank, uint8_t reg, uint8_t val)=0;
    virtual Stereo sample()=0;
    virtual int status() { return 0; }
};
std::unique_ptr<Voice> voice(Chip, uint32_t clock, uint32_t rate);
}
