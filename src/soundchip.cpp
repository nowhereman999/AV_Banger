// SPDX-License-Identifier: GPL-2.0-or-later
#include "soundchip.h"
#include "vendor/ymfm/ymfm_misc.h"
#include "vendor/ymfm/ymfm_opl.h"
#include "vendor/ymfm/ymfm_opm.h"
#include "vendor/ymfm/ymfm_opn.h"
#include <algorithm>
#include <type_traits>
namespace avb {
// Clock native chips independently of the mixer. Average the ticks contributing
// to an output frame, retaining the fractional clock across register writes.
struct Clocked : Voice {
    uint32_t hz,rate,phase=0;
    Stereo last;
    virtual Stereo tick()=0;
    Stereo sample() override {
        phase+=hz;
        if(phase<rate) return last;
        Stereo sum;
        int count=0;
        do {
            last=tick(); sum.l+=last.l; sum.r+=last.r;
            phase-=rate; count++;
        } while(phase>=rate);
        return {sum.l/count,sum.r/count};
    }
};
template<class T> struct Yamaha final : Clocked, ymfm::ymfm_interface {
    T chip;
    double dc=0;
    Yamaha(unsigned clock,unsigned output):chip(*this) {
        rate=output; hz=chip.sample_rate(clock);
        if constexpr(std::is_same_v<T,ymfm::ym2149>) hz=clock/8;
        reset();
    }
    void reset() override {chip.reset(); dc=0; last={}; phase=0;}
    int status() override {return chip.read(1);}
    void write(unsigned bank,uint8_t r,uint8_t v) override {
        if constexpr(std::is_same_v<T,ymfm::ym2149>) {
            // YM2149 uses BC2/BC1 = 10 for data. Offset 1 is inactive.
            chip.write_address(r); chip.write_data(v);
        } else {chip.write(2*bank,r); chip.write(2*bank+1,v);}
    }
    Stereo tick() override {
        typename T::output_data out{};
        chip.generate(&out);
        auto d=out.data;
        if constexpr(std::is_same_v<T,ymfm::ym2149>) {
            double sum=d[0]+d[1]+d[2];
            dc+=(sum-dc)*0.0005;
            int v=int((sum-dc)*0.8); return {v,v};
        } else if constexpr(std::is_same_v<T,ymfm::ym2413>) {
            int v=(d[0]+d[1])*2; return {v,v};
        } else if constexpr(std::is_same_v<T,ymfm::ym2203>) {
            int v=d[0]+(d[1]+d[2]+d[3])/2; return {v,v};
        } else if constexpr(T::OUTPUTS==1) return {d[0],d[0]};
        else if constexpr(T::OUTPUTS==3) return {d[0]+d[2]/2,d[1]+d[2]/2};
        else if constexpr(T::OUTPUTS==4) return {d[0]+d[2],d[1]+d[3]};
        else return {d[0],d[1]};
    }
};
// TI and Sega PSG. Each latched channel has a tone/noise divider and
// 2 dB attenuation steps. Port one selects Game Gear stereo outputs.
struct PSG final : Clocked {
    bool sega;
    unsigned latched,noise,mask,lfsr;
    int count[4],level[4],period[3],sign[4];
    PSG(Chip t,unsigned clock,unsigned output):sega(t==Chip::Sega) {
        hz=clock/(t==Chip::SN94?2:16); rate=output; reset();
    }
    void reset() override {
        latched=noise=phase=0; mask=255; last={}; lfsr=sega?32768:16384;
        for(int i=0;i<4;i++){count[i]=1;sign[i]=1;level[i]=15;if(i<3)period[i]=0;}
    }
    void write(unsigned bank,uint8_t,uint8_t v) override {
        if(bank){if(sega)mask=v;return;}
        if(v&128)latched=(v>>4)&7;
        unsigned i=latched/2;
        if(latched&1)level[i]=v&15;
        else if(i==3){noise=v&7;lfsr=sega?32768:16384;count[i]=1;}
        else period[i]=(v&128)?(period[i]&1008)|(v&15):(period[i]&15)|((v&63)<<4);
    }
    int divisor(int i) const {return period[i]?period[i]:(sega?1:1024);}
    Stereo tick() override {
        static constexpr int amp[]={6500,5163,4101,3258,2588,2055,1633,1297,1030,818,650,516,410,326,259,0};
        Stereo s;
        for(int i=0;i<4;i++){
            if(--count[i]<=0){
                if(i<3){count[i]=divisor(i); sign[i]*=-1;}
                else {
                    count[i]=(noise&3)==3?2*divisor(2):32<<(noise&3);
                    unsigned bit=lfsr&1;
                    if(noise&4)bit^=(lfsr>>(sega?3:1))&1;
                    lfsr=(lfsr>>1)|(bit<<(sega?15:14));
                    sign[i]=(lfsr&1)?1:-1;
                }
            }
            int x=sign[i]*amp[level[i]];
            if(mask&(16<<i))s.l+=x;
            if(mask&(1<<i))s.r+=x;
        }
        return s;
    }
};
std::unique_ptr<Voice> voice(Chip t,uint32_t clock,uint32_t rate){
    if(clock<10000 || clock>40000000 || rate<8000 || rate>384000)return {};
    switch(t){
    case Chip::SN: case Chip::SN94: case Chip::Sega:return std::make_unique<PSG>(t,clock,rate);
    case Chip::AY: case Chip::YM2149:return std::make_unique<Yamaha<ymfm::ym2149>>(clock,rate);
    case Chip::OPL:return std::make_unique<Yamaha<ymfm::ym3526>>(clock,rate);
    case Chip::OPL2:return std::make_unique<Yamaha<ymfm::ym3812>>(clock,rate);
    case Chip::OPL4:clock=uint64_t(clock)*288/684;[[fallthrough]];
    case Chip::OPL3:return std::make_unique<Yamaha<ymfm::ymf262>>(clock,rate);
    case Chip::OPLL:return std::make_unique<Yamaha<ymfm::ym2413>>(clock,rate);
    case Chip::OPM:return std::make_unique<Yamaha<ymfm::ym2151>>(clock,rate);
    case Chip::OPN2:return std::make_unique<Yamaha<ymfm::ym2612>>(clock,rate);
    case Chip::OPN:return std::make_unique<Yamaha<ymfm::ym2203>>(clock,rate);
    case Chip::OPNA:return std::make_unique<Yamaha<ymfm::ym2608>>(clock,rate);
    }
    return {};
}
}
