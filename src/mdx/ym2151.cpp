// SPDX-License-Identifier: GPL-2.0-or-later
#include "../soundchip.h"
#include <algorithm>
extern "C" {
#include "ym2151.h"
void *YM2151Init(int,int clock,int rate){
    try { return avb::voice(avb::Chip::OPM,clock,rate).release(); }
    catch(...) {return nullptr;}
}
void YM2151Shutdown(void *p){delete static_cast<avb::Voice*>(p);}
void YM2151ResetChip(void *p){static_cast<avb::Voice*>(p)->reset();}
void YM2151WriteReg(void *p,int r,int v){static_cast<avb::Voice*>(p)->write(0,r,v);}
int YM2151ReadStatus(void *p){return static_cast<avb::Voice*>(p)->status();}
void YM2151UpdateOne(void *p,short **out,int n){
    for(int i=0;i<n;i++){
        auto v=static_cast<avb::Voice*>(p)->sample();
        out[0][i]=std::clamp(v.l,-32768,32767);
        out[1][i]=std::clamp(v.r,-32768,32767);
    }
}
}
