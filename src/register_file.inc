// SPDX-License-Identifier: GPL-2.0-or-later
// Parse register logs on the loader thread. The render path only replays
// validated writes and advances native voices on a common 44100 Hz timeline.
struct VgmB final : Backend {
    using Chip=avb::Chip;
    struct Event { uint32_t delay; uint8_t dev,bank,reg,val; };
    std::vector<Event> events;
    std::vector<std::unique_ptr<avb::Voice>> voices;
    std::vector<uint8_t> bytes;
    size_t pos=0, next=0, repeat=SIZE_MAX;
    double remaining=0, speed=1, elapsed=0, fraction=0;
    bool wrapped=false;
    unsigned burst=0;
    static void require_stream(bool ok){if(!ok)throw std::runtime_error("unsupported or malformed chip stream");}
    unsigned get(){require_stream(pos<bytes.size());return bytes[pos++];}
    unsigned word(size_t p){require_stream(p+2<=bytes.size());return bytes[p]|(unsigned(bytes[p+1])<<8);}
    uint32_t dword(size_t p){return word(p)|(uint32_t(word(p+2))<<16);}
    int add(Chip type,uint32_t clock){
        require_stream(voices.size()<16);
        auto v=avb::voice(type,clock,g_rate);require_stream(bool(v));
        voices.push_back(std::move(v));return int(voices.size()-1);
    }
    void push(Event e){
        require_stream(events.size()<2000000 && ++burst<=16384);
        if(e.delay)burst=0;
        events.push_back(e);
    }
    void write(int id,unsigned bank,unsigned reg,unsigned val){
        require_stream(id>=0 && size_t(id)<voices.size() && bank<2);
        push({0,uint8_t(id),uint8_t(bank),uint8_t(reg),uint8_t(val)});
    }
    void wait(double samples){
        fraction+=samples;require_stream(fraction<4294967296.);
        auto n=uint32_t(fraction);fraction-=n;
        if(n)push({n,0,0,0,0});
    }
    void vgm(){
        require_stream(bytes.size()>=64);
        size_t start=dword(8)>=0x150 && dword(52)?52ull+dword(52):64;
        require_stream(start>=64 && start<bytes.size());
        size_t loopAt=dword(28)?28ull+dword(28):0;
        size_t tag=dword(20)?20ull+dword(20):0;
        if(tag && tag+12<=bytes.size() && dword(tag)==0x20336447){
            for(size_t i=tag+12;i+2<=bytes.size() && word(i) && title.size()<255;i+=2)
                title+=word(i)<128?char(word(i)):'?';
        }
        struct Device {unsigned cmd,offset;Chip type;};
        const Device devices[]={{0x50,12,bytes[42]==15?Chip::SN:Chip::Sega},
          {0x51,16,Chip::OPLL},{0x52,44,Chip::OPN2},{0x54,48,Chip::OPM},
          {0x55,68,Chip::OPN},{0x56,72,Chip::OPNA},{0x5a,80,Chip::OPL2},
          {0x5b,84,Chip::OPL},{0x5e,92,Chip::OPL3},{0xd0,96,Chip::OPL4},
          {0xa0,116,Chip::AY}};
        int ids[256][2];
        for(auto &pair:ids)pair[0]=pair[1]=-1;
        for(auto d:devices)if(d.offset+4<=start){
            auto clock=dword(d.offset);
            if(!(clock&0x3fffffff))continue;
            for(int j=0;j<=int((clock>>30)&1);j++)
                ids[d.cmd][j]=add(d.type,clock&0x3fffffff);
        }
        pos=start;
        std::vector<uint8_t> dac;
        size_t cursor=0;
        for(;;){
            if(pos==loopAt)repeat=events.size();
            auto c=get();
            if(c==0x66)break;
            if(c==0x61){wait(word(pos));pos+=2;continue;}
            if(c==0x62 || c==0x63){wait(c==0x62?735:882);continue;}
            if(c>=0x70 && c<0x80){wait(c-0x6f);continue;}
            if(c==0x67){
                require_stream(get()==0x66 && get()==0);
                auto len=dword(pos);pos+=4;require_stream(len<=bytes.size()-pos);
                dac.insert(dac.end(),bytes.begin()+pos,bytes.begin()+pos+len);pos+=len;continue;
            }
            if(c==0xe0){cursor=dword(pos);pos+=4;continue;}
            if(c>=0x80 && c<=0x8f){
                require_stream(cursor<dac.size());write(ids[0x52][0],0,42,dac[cursor++]);wait(c&15);continue;
            }
            if(c==0x50 || c==0x4f || c==0x30 || c==0x3f){
                write(ids[0x50][c<0x40],(c&15)==15,0,get());continue;
            }
            unsigned second=0,port=0;
            if(c>=0xa1 && c<=0xaf){second=1;c-=0x50;}
            if(c==0x53 || c==0x57 || c==0x5f){port=1;c--;}
            if(c==0xd0){auto b=get();second=b>>7;port=b&127;}
            auto reg=get();
            if(c==0xa0){second=reg>>7;reg&=127;}
            if(ids[c][second]<0){plat_log("chip: unsupported VGM command or missing clock %02x",c);require_stream(false);}
            write(ids[c][second],port,reg,get());
        }
        require_stream(!loopAt || repeat!=SIZE_MAX);
    }
    void s98(){
        require_stream(bytes.size()>=32 && (bytes[3]=='1'||bytes[3]=='3') && !dword(12));
        double tick=44100.*(dword(4)?dword(4):10)/(dword(8)?dword(8):1000);
        unsigned count=bytes[3]=='3'?dword(28):0;require_stream(count<=16);
        if(!count)add(Chip::OPNA,7987200);
        for(unsigned i=0;i<count;i++){
            unsigned p=32+16*i; Chip chip;
            switch(dword(p)){
              case 1:chip=Chip::YM2149;break;
              case 2:chip=Chip::OPN;break;
              case 3:chip=Chip::OPN2;break;
              case 4:chip=Chip::OPNA;break;
              case 5:chip=Chip::OPM;break;
              case 6:chip=Chip::OPLL;break;
              case 7:chip=Chip::OPL;break;
              case 8:chip=Chip::OPL2;break;
              case 9:chip=Chip::OPL3;break;
              case 15:chip=Chip::AY;break;
              case 16:chip=Chip::SN;break;
              default:require_stream(false);return;
            }
            add(chip,dword(p+4));
        }
        pos=dword(20);require_stream(pos>=32+16*count);
        auto loopAt=dword(24);
        for(;;){
            if(pos==loopAt)repeat=events.size();
            unsigned c=get();
            if(c==253)break;
            if(c==255){wait(tick);continue;}
            if(c==254){
                uint32_t n=0;
                for(unsigned shift=0;;shift+=7){
                    require_stream(shift<=21);auto b=get();n|=(b&127)<<shift;if(!(b&128))break;
                }
                wait((n+2)*tick);continue;
            }
            auto reg=get();write(c/2,c&1,reg,get());
        }
    }
    void dro(){
        pos=12;auto version=word(8);
        if(version==2){
            auto pairs=dword(12);pos=20;unsigned hw=get();
            require_stream(hw<=2 && !get() && !get());
            add(hw==2?Chip::OPL3:Chip::OPL2,hw==2?14318180:3579545);
            if(hw==1)add(Chip::OPL2,3579545);
            unsigned small=get(),large=get(),n=get();pos+=n;
            require_stream(pos<=bytes.size() && pairs<=(bytes.size()-pos)/2);
            while(pairs--){
                auto c=get(),v=get();
                if(c==small || c==large)wait((v+1)*(c==small?44.1:11289.6));
                else {require_stream((c&127)<n);write(hw==1?c>>7:0,hw==2?c>>7:0,bytes[26+(c&127)],v);}
            }
        } else {
            require_stream(version<=1);
            unsigned len=dword(16);pos=20;auto hw=get();require_stream(hw<=2);
            if(bytes.size()-pos==len+3ull)pos+=3;
            require_stream(len==bytes.size()-pos);
            add(hw==1?Chip::OPL3:Chip::OPL2,hw==1?14318180:3579545);
            if(hw==2)add(Chip::OPL2,3579545);
            unsigned bank=0;
            while(pos<bytes.size()){
                auto c=get();
                if(c==0)wait((get()+1)*44.1);
                else if(c==1){wait((word(pos)+1)*44.1);pos+=2;}
                else if(c==2 || c==3)bank=c-2;
                else {if(c==4)c=get();write(hw==2?bank:0,hw==1?bank:0,c,get());}
            }
        }
    }
    void gym(){
        add(Chip::OPN2,7670454);add(Chip::Sega,3579545);
        uint32_t start=0,frame=0;
        if(dword(0)==0x584d5947){start=dword(420);require_stream(!dword(424));pos=428;}
        // DAC samples in a GYM frame share one 60 Hz timestamp. Spread
        // them through the frame or only the final write will be audible.
        std::vector<uint8_t> pcm;
        while(pos<bytes.size()){
            if(start && frame==start && repeat==SIZE_MAX)repeat=events.size();
            auto c=get();require_stream(c<=3);
            if(!c){
                if(pcm.empty())wait(735);
                for(size_t i=0;i<pcm.size();++i){
                    write(0,0,42,pcm[i]);
                    wait((i+1)*735/pcm.size()-i*735/pcm.size());
                }
                pcm.clear();
                frame++;
            } else if(c==3)write(1,0,0,get());
            else {
                auto r=get(),v=get();
                if(c==1 && r==42){require_stream(pcm.size()<16384);pcm.push_back(v);}
                else write(0,c-1,r,v);
            }
        }
    }
    bool open(const std::string &path,unsigned,bool lp){
        fmt=CF_VGM;loop=lp;
        gzFile f=gzopen(path.c_str(),"rb");if(!f)return false;
        try {
            uint8_t block[16384];int n;
            while((n=gzread(f,block,sizeof block))>0){
                require_stream(bytes.size()+n<=32*1024*1024);
                bytes.insert(bytes.end(),block,block+n);
            }
            auto rc=gzclose(f);f=nullptr;require_stream(n==0 && rc==Z_OK && bytes.size()>=4);
            if(!memcmp(bytes.data(),"Vgm ",4))vgm();
            else if(!memcmp(bytes.data(),"S98",3))s98();
            else if(bytes.size()>=8 && !memcmp(bytes.data(),"DBRAWOPL",8))dro();
            else if(lower_ext(path)=="gym")gym();
            else require_stream(false);
            require_stream(!voices.empty() && !events.empty());
            if(repeat==SIZE_MAX)repeat=0;
            require_stream(repeat<events.size() && std::any_of(events.begin()+repeat,events.end(),[](Event e){return e.delay!=0;}));
            std::vector<uint8_t>().swap(bytes);
            return true;
        } catch(const std::exception &e){
            if(f)gzclose(f);
            plat_log("chip: %s",e.what());return false;
        }
    }
    bool restart() override {
        for(auto &v:voices)v->reset();
        next=0;elapsed=remaining=0;wrapped=false;return true;
    }
    void set_tempo(double t) override {speed=std::clamp(t,0.1,2.55);}
    uint32_t pos_ms() override {return uint32_t(std::min(elapsed/44.1,4294967294.));}
    bool looped() override {bool result=wrapped;wrapped=false;return result;}
    int render(int16_t *out,int n) override {
        double step=44100.*speed/g_rate;
        for(int i=0;i<n;i++){
            while(remaining<=0){
                if(next==events.size()){
                    if(!loop)return i;
                    next=repeat;wrapped=true;
                }
                const Event &e=events[next++];
                if(e.delay)remaining+=e.delay;
                else voices[e.dev]->write(e.bank,e.reg,e.val);
            }
            avb::Stereo sum;
            for(auto &v:voices){auto s=v->sample();sum.l+=s.l;sum.r+=s.r;}
            *out++=int16_t(std::clamp(sum.l,-32768,32767));
            *out++=int16_t(std::clamp(sum.r,-32768,32767));
            elapsed+=step;remaining-=step;
        }
        return n;
    }
};
