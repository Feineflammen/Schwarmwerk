// SPDX-License-Identifier: GPL-3.0-or-later
// Schwarmwerk - Copyright (C) 2026 Feine Flammen <https://feineflammen.de>
#include "engine.hpp"
#include <limits>
#include <algorithm>

namespace swarm {
namespace {
constexpr double cycle=4294967296.0;
constexpr double tau=6.283185307179586;
uint32_t hash(uint32_t n) {
    n ^= n>>16; n *= 0x7feb352du; n ^= n>>15; n *= 0x846ca68bu;
    return n^(n>>16);
}
float unit(uint32_t n) { return float(n>>8)*(1.f/16777216.f); }
}
Engine::Engine() {
    for(int i=0;i<size;++i) tables[0][0][i]=float(std::sin(tau*i/size));
    tables[0][0][size]=0;
    // Each octave bank doubles the highest harmonic. Above Nyquist we select a leaner bank.
    for(int bank=0;bank<levels;++bank) {
        int first=bank==0?1:(1<<(bank-1))+1;
        for(int i=0;i<size;++i) {
            float saw=bank?tables[2][bank-1][i]:0;
            float square=bank?tables[3][bank-1][i]:0;
            float triangle=bank?tables[1][bank-1][i]:0;
            for(int h=first;h<=(1<<bank);++h) {
                float sine=tables[0][0][(i*h)&(size-1)];
                saw += float(-2.0/3.141592653589793)*sine/h;
                if(h&1) {
                    square += float(4.0/3.141592653589793)*sine/h;
                    triangle += ((h&2)?-1.f:1.f)*0.81056947f*sine/(h*h);
                }
            }
            tables[1][bank][i]=triangle; tables[2][bank][i]=saw; tables[3][bank][i]=square;
        }
        for(int w=1;w<4;++w) tables[w][bank][size]=tables[w][bank][0];
    }
    for(int i=0;i<=1200;++i) pitchTable[i]=float(std::exp2(i/1200.0));
    reset(rate);
}
void Engine::reset(double r) {
    sampleClock=lastLightFrame=0;
    rate=r; serial=0; countdown=0; field=-1; width=-1;
    sweep=sweepTarget=plain(Sweep,values[Sweep])*0.01;
    sweepTime=-1;sweepSlope=sweepLeft=0;
    cutoffSmooth=values[Cutoff];resonanceSmooth=values[Resonance];
    filterMix=filterTarget=values[Cutoff]<1?1:0;
    channelPress.fill(0);channelBend.fill(0);pedal.fill(false);bendSweep.fill({});focusChannel=0;
    bendRange=float(plain(BendRange,values[BendRange]));
    bendToSweep=values[BendTarget]>=0.5;
    pressureBlend=-std::expm1(-tick/(0.020*rate));
    for(int g=0;g<groups;++g)stereo[g]=2*values[FirstWidth+g];
    master=float(std::pow(10.0,plain(Output,values[Output])/20));
    for(auto& v:voices) { v.active=false; v.sustained=false; v.decaying=false; v.filterEnv=0; v.env=0; v.filter={};v.keyPressure=v.wanderCt=v.cutoffOct=0; v.dcL=v.dcR=v.lastL=v.lastR=0; }
    antiClick=float(std::exp(-1.0/(0.002*rate)));
}
float Engine::lookup(const float* t,uint32_t p) const {
    unsigned i=p>>22;
    return t[i]+(t[i+1]-t[i])*float(p&0x3fffff)*(1.f/4194304.f);
}
float Engine::frequency(float midi) const {
    double oct=(midi-69)/12.0;
    int exponent=int(std::floor(oct));
    float cents=float((oct-exponent)*1200);
    int i=std::min(1199,int(cents));
    return std::ldexp(440.f*(pitchTable[i]+(pitchTable[i+1]-pitchTable[i])*(cents-i)),exponent);
}
void Engine::noteOn(int ch,int pitch,int id,float vel,float tuning) {
    if(ch<0 || ch>=int(channelPress.size()))return;
    if(vel<=0) {noteOff(ch,pitch,id);return;}
    // The same key again on the same channel restrikes its voice instead of stacking a
    // second one with other phases (that sounds doubled, like a flanger). This covers
    // fast repeats, the pedal and hosts that deliver a note twice.
    Voice* same=nullptr;
    for(auto& v:voices) if(v.active && v.channel==ch && v.pitch==pitch && (!same || v.order>same->order)) same=&v;
    if(same) {
        auto& v=*same;
        v.id=id; v.order=++serial; focusChannel=ch;
        v.velocity=std::clamp(vel,0.f,1.f); v.tuning=std::clamp(tuning,-120.f,120.f)*0.01f;
        v.releasing=false; v.sustained=false; v.keyPressure=0;
        v.decaying=false; v.filterEnv=1;
        countdown=0; // envelope rises again from its current level, oscillators keep running
        return;
    }
    Voice* selected=nullptr;
    for(auto& v:voices) {
        if(!v.active) {selected=&v;break;}
        if(!selected || (v.releasing!=selected->releasing ? v.releasing : v.order<selected->order)) selected=&v;
    }
    auto& v=*selected;
    v.bridge=v.active; if(!v.active) v.lastL=v.lastR=0;
    v.keyPressure=v.wanderCt=v.cutoffOct=0;
    v.channel=ch; v.pitch=pitch; v.id=id; v.order=++serial; focusChannel=ch;
    v.velocity=std::clamp(vel,0.f,1.f); v.tuning=std::clamp(tuning,-120.f,120.f)*0.01f;
    v.active=true; v.releasing=false; v.sustained=false; v.fresh=true; v.env=0; v.lanes=v.rendered=0;
    v.decaying=false; v.filterEnv=1;
    countdown=0;
}
void Engine::channelPressure(int ch,float value) {
    if(ch>=0 && ch<int(channelPress.size()) && std::isfinite(value))
        channelPress[ch]=std::clamp(value,0.f,1.f);
}
void Engine::pitchBend(int ch,float value) {
    if(ch<0 || ch>=int(channelBend.size()) || !std::isfinite(value))return;
    float b=std::clamp(value,0.f,1.f)*2-1;
    focusChannel=ch;
    // 14-bit centre 8192 arrives as 0.50003. Snap it so the rest position is exactly in tune.
    channelBend[ch]=std::abs(b)<1.f/8192?0.f:b;
}
void Engine::sustain(int ch,bool down) {
    if(ch<0 || ch>=int(pedal.size()))return;
    pedal[ch]=down;
    if(down)return;
    for(auto& v:voices) if(v.active && v.sustained && v.channel==ch) {v.sustained=false;v.releasing=true;}
}
void Engine::allNotesOff() {
    pedal.fill(false);
    for(auto& v:voices) if(v.active){v.sustained=false;v.releasing=true;}
}
void Engine::polyPressure(int ch,int pitch,int id,float value) {
    if(!std::isfinite(value))return;
    for(auto& v:voices) {
        if(v.active && !v.releasing && !v.sustained && v.channel==ch && (id>=0?v.id==id:v.pitch==pitch))
            v.keyPressure=std::clamp(value,0.f,1.f);
    }
}
void Engine::noteOff(int ch,int pitch,int id) {
    Voice* oldest=nullptr;
    auto find=[&](bool byId) {
        for(auto& v:voices) if(v.active && !v.releasing && !v.sustained && v.channel==ch &&
            (byId ? v.id==id : v.pitch==pitch) && (!oldest || v.order<oldest->order)) oldest=&v;
    };
    find(id>=0);
    // A restruck voice carries the newest note ID. An off for an older ID of the same key
    // still ends it.
    if(!oldest && id>=0)find(false);
    if(!oldest)return;
    if(pedal[oldest->channel]) {oldest->sustained=true;oldest->keyPressure=0;}
    else oldest->releasing=true;
}
// Update control-rate coefficients, including while the envelopes are silent.
void Engine::controls() {
    double target=plain(Sweep,values[Sweep])*0.01;
    double glide=plain(Glide,values[Glide]);
    if(target!=sweepTarget || glide!=sweepTime) {
        sweepTarget=target;sweepTime=glide;sweepLeft=rate*glide*0.001;
        if(sweepLeft<1){sweep=target;sweepLeft=0;}
        sweepSlope=sweepLeft>0?(target-sweep)/sweepLeft:0;
    }
    // A bend routed to the sweep follows the same glide time as the slider and the mod wheel.
    bendToSweep=values[BendTarget]>=0.5;
    for(int ch=0;ch<int(bendSweep.size());++ch) {
        auto& b=bendSweep[ch];
        double goal=bendToSweep?channelBend[ch]:0.0;
        if(goal==b.target)continue;
        b.target=goal;b.left=rate*glide*0.001;
        if(b.left<1){b.value=goal;b.left=0;}
        b.slope=b.left>0?(goal-b.value)/b.left:0;
    }
    bendRange=float(plain(BendRange,values[BendRange]));
    double blend=1-std::exp(-tick/(0.008*rate));
    for(int g=0;g<groups;++g)stereo[g]+=(2*values[FirstWidth+g]-stereo[g])*blend;
    filterAmount=plain(FilterEnv,values[FilterEnv]);
    velocityAmount=plain(VelocityCutoff,values[VelocityCutoff]);
    filterTarget=values[Cutoff]<1 || std::abs(filterAmount)>1e-3 || velocityAmount>1e-3?1:0;
    cutoffSmooth+=(values[Cutoff]-cutoffSmooth)*blend;
    resonanceSmooth+=(values[Resonance]-resonanceSmooth)*blend;
    if(!filterTarget && !filterMix)return;
    baseCutoffHz=plain(Cutoff,cutoffSmooth);
    damping=1.41421356237/(1+9*resonanceSmooth);
    baseFilter=coefficients(baseCutoffHz);
}
Engine::Coefficients Engine::coefficients(double hz) const {
    double g=std::tan(0.5*tau*std::min({hz,20000.0,0.45*rate})/rate);
    double a1=1/(1+g*(g+damping));
    return {a1,g*a1,g*g*a1};
}
float Engine::VoiceFilter::sample(float x,int c,double mix) {
    double delta=x-low[c];
    double v1=coeff.a1*band[c]+coeff.a2*delta;
    double v2=low[c]+coeff.a2*band[c]+coeff.a3*delta;
    band[c]=2*v1-band[c];low[c]=2*v2-low[c];
    if(std::abs(band[c])+std::abs(low[c])<1e-17)low[c]=band[c]=0;
    return float(x+(v2-x)*mix);
}
// The bend wheel blends from the slider position to the ends: fully down is
// always Major 100 %, fully up always Minor 100 %, the rest position is the slider.
double Engine::sweepFor(int ch) const {
    double b=bendSweep[ch].value;
    return std::clamp(b>0?sweep+b*(1-sweep):sweep+b*(1+sweep),-1.0,1.0);
}
double Engine::nominalPitch(const Voice& v,const Lane& o,float tune) const {
    double s=sweepFor(v.channel);
    int chord=o.degree==0?0:(o.degree==1?(s<0?4:3):7);
    double bend=bendToSweep?0.0:channelBend[v.channel]*bendRange;
    return v.pitch+v.tuning+tune+bend+std::abs(s)*(12*o.octave+chord);
}
void Engine::lights(Lights& out) {
    out.fill(0);
    const double elapsed=std::min(0.20,double(sampleClock-lastLightFrame)/rate);
    lastLightFrame=sampleClock;
    // Visual phase advances on meter requests in audio time. Reopening a view
    // resumes the display without integrating across a long unobserved gap.
    float tune[groups],detune[groups],wander[groups];
    for(int g=0;g<groups;++g) {
        auto val=[&](GroupControl c){int id=groupParam(g,c);return float(plain(id,values[id]));};
        tune[g]=val(Tune);detune[g]=val(Spread);wander[g]=val(Wander);
    }
    int next[groups]{};
    // Newest note first, so a note keeps its LED cells while older tails fade behind it.
    Voice* order[poly];int count=0;
    for(auto& v:voices) if(v.active) order[count++]=&v;
    std::sort(order,order+count,[](const Voice* a,const Voice* b){return a->order>b->order;});
    for(int k=0;k<count;++k) {
        auto& v=*order[k];
        for(int i=0;i<v.rendered;++i) {
            auto& o=v.lane[i];
            int g=o.group;
            int cell=next[g]++;
            if(cell>=256 || gains[g]==0)continue;
            double cents=detune[g]*o.spread+(wander[g]+v.wanderCt)*lookup(tables[0][0],o.motion);
            double nominal=nominalPitch(v,o,tune[g]);
            double ceiling=rate*0.48;
            double reference=std::min(ceiling,double(frequency(float(nominal))));
            double shifted=std::min(ceiling,double(frequency(float(nominal+cents*0.01))));
            double difference=shifted-reference;
            // Map the signed beat rate into a readable display range. A large
            // interval still gives distinct rates instead of a common hard cap.
            double pulseHz=difference/(1.0+std::abs(difference)/4.0);
            o.lightPhase+=elapsed*pulseHz;
            o.lightPhase-=std::floor(o.lightPhase);
            double pulse=lookup(tables[0][0],uint32_t(uint64_t(o.lightPhase*cycle)));
            double depth=std::abs(cents)/(std::abs(cents)+2.0);
            double level=std::sqrt(std::clamp(v.env*v.velocity*gains[g]*o.level,0.f,1.f));
            out[g*256+cell]=uint8_t(255*level*(0.55+0.45*depth*pulse));
        }
    }
}
void Engine::prepare() {
    int active=0;
    for(const auto& v:voices) active+=v.active;
    controls();
    if(!active) return;
    int budget=int(plain(Budget,values[Budget]));
    int newField=int(plain(Field,values[Field])), newWidth=int(plain(Octaves,values[Octaves]));
    bool changed=newField!=field || newWidth!=width;
    field=newField; width=newWidth;

    float tune[groups],detune[groups],wander[groups],tempo[groups];
    for(int g=0;g<groups;++g) {
        auto val=[&](GroupControl c){int id=groupParam(g,c);return float(plain(id,values[id]));};
        wave[g]=int(val(Wave)); tune[g]=val(Tune); detune[g]=val(Spread)*0.01f;
        wander[g]=val(Wander)*0.01f; tempo[g]=val(Speed); gains[g]=val(Level)*0.01f;
    }
    attack=float(1.0-std::exp(-4.6/(rate*plain(Attack,values[Attack])*0.001)));
    release=float(std::exp(-9.21/(rate*plain(Release,values[Release])*0.001)));
    decay=float(std::exp(-4.6/(rate*plain(Decay,values[Decay])*0.001)));
    sustainLevel=float(plain(Sustain,values[Sustain])*0.01);
    filterFall=float(std::exp(-4.6*tick/(rate*plain(FilterDecay,values[FilterDecay])*0.001)));
    // Smooth both destinations so rerouting a held note also releases its old modulation.
    bool toCutoff=values[PressureTarget]>=0.5;
    float depthCt=toCutoff?0.f:float(plain(PressureWander,values[PressureWander]));
    float depthOct=toCutoff?float(plain(PressureCutoff,values[PressureCutoff])):0.f;
    // Held notes (pedal included) share the budget. A releasing note keeps what it
    // had, so a new note gets its full share at once and nothing joins it later.
    // Tails together may use one more budget; beyond that the oldest tails thin out.
    int held=0;
    for(const auto& v:voices) held+=v.active && !v.releasing;
    int share=held?budget/held:0,remainder=held?budget%held:0,groupOffset=0;
    int target[poly]{};
    {
        int tails=budget;
        const Voice* order[poly];int count=0;
        for(const auto& v:voices) if(v.active && v.releasing) order[count++]=&v;
        std::sort(order,order+count,[](const Voice* a,const Voice* b){return a->order>b->order;});
        // Oscillators still fading out count too, so fast runs cannot pile up.
        for(int k=0;k<count;++k) {
            int n=std::min(order[k]->lanes,tails);tails-=std::max(n,std::min(order[k]->rendered,tails));
            target[order[k]-voices.data()]=n;
        }
    }
    // Fades: joining oscillators blend in over 150 ms, leaving ones out over 30 ms.
    // A tail that has to give up oscillators is already fading, so it lets go in 5 ms.
    const float fadeIn=float(tick/(0.150*rate)), fadeOut=float(tick/(0.030*rate)), tailOut=float(tick/(0.005*rate));
    for(int vi=0;vi<poly;++vi) {
        auto& v=voices[vi]; if(!v.active) continue;
        if(!v.releasing)target[vi]=share+(remainder-->0?1:0);
        float pressure=v.releasing?0.f:std::max(channelPress[v.channel],v.keyPressure);
        v.wanderCt+=float((depthCt*pressure-v.wanderCt)*pressureBlend);
        v.cutoffOct+=float((depthOct*pressure-v.cutoffOct)*pressureBlend);
        if(filterTarget || filterMix) {
            // Aftertouch, filter envelope and velocity all move the cutoff in octaves.
            // Full velocity plays at the set cutoff, softer notes are darker.
            double shift=v.cutoffOct+filterAmount*v.filterEnv+velocityAmount*(double(v.velocity)-1);
            v.filter.coeff=std::abs(shift)>1e-6?coefficients(baseCutoffHz*std::exp2(shift)):baseFilter;
        }
        v.filterEnv*=filterFall;
        int n=target[vi];
        int span=std::max(n,v.rendered),last=n;
        double power0=0,power1=0;
        for(int i=0;i<span;++i) {
            auto& o=v.lane[i];
            // Rotate incomplete quartets so all four groups fit their 256 LED cells.
            bool init=v.fresh || i>=v.rendered;
            // The group is fixed when an oscillator starts, so a fade never switches its wave.
            if(init)o.group=(i+(i>=n-n%groups?groupOffset:0))%groups;
            int g=o.group;
            if(init) {
                o.level=v.fresh?1.f:0.f; // a new note starts complete; later additions fade in
                uint32_t h=hash(uint32_t(i+1)*377u+uint32_t(v.order)*31u);
                o.phase=h; o.motion=hash(h);o.lightPhase=double(h)/cycle;
                o.spread=2*unit(hash(i+197))-1; o.pan=0.24f+0.52f*unit(hash(i+3857));
                o.speed=0.65f+0.7f*unit(hash(i+734));
            }
            if(init || changed) {
                uint32_t h=hash(uint32_t(i/3)+uint32_t(field)*13007u);
                o.degree=(i%3+int(h%3))%3;
                o.octave=int(hash(i+uint32_t(field)*1741u)%uint32_t(2*width+1))-width;
            }
            float midi=nominalPitch(v,o,tune[g])
                +detune[g]*o.spread+(wander[g]+v.wanderCt*0.01f)*lookup(tables[0][0],o.motion);
            float hz=frequency(midi);
            float target=float(std::min(0.48,double(hz)/rate)*cycle);
            if(init) o.step=target;
            o.stepDelta=(target-o.step)/float(tick);
            o.motionStep=uint32_t(cycle*tempo[g]*o.speed/rate);
            int exponent=0;
            std::frexp(0.49*cycle/std::max(1.f,std::max(target,o.step)),&exponent);
            o.table=wave[g]?std::clamp(exponent-1,0,levels-1):0;
            float to=i<n?std::min(1.f,o.level+fadeIn):std::max(0.f,o.level-(v.releasing?tailOut:fadeOut));
            o.levelDelta=(to-o.level)/float(tick);
            power0+=double(o.level)*o.level;power1+=double(to)*to;
            if(i>=n && o.level>0)last=i+1;
        }
        groupOffset=(groupOffset+n)%groups;
        v.lanes=n; v.rendered=last; v.fresh=false;
        // Keep the summed level steady while oscillators fade in or out.
        float n0=power0>0?float(1/std::sqrt(power0)):0.f, n1=power1>0?float(1/std::sqrt(power1)):0.f;
        v.norm=n0; v.normDelta=(n1-n0)/float(tick);
    }
}
void Engine::render(float* left,float* right,int frames) {
    sampleClock+=frames;
    float target=float(std::pow(10.0,plain(Output,values[Output])/20));
    for(int pos=0;pos<frames;) {
        if(!countdown) {prepare();countdown=tick;}
        int n=std::min(countdown,frames-pos);
        for(int s=0;s<n;++s) left[pos+s]=right[pos+s]=0;
        double wet[tick]{};
        bool filtering=filterTarget || filterMix;
        if(filtering) {
            for(int s=0;s<n;++s) {
                filterMix=filterTarget+(filterMix-filterTarget)*antiClick;
                if(!filterTarget && filterMix<1e-7)filterMix=0;
                wet[s]=filterMix;
            }
        }
        for(auto& v:voices) {
            if(!v.active) {
                if(filtering && v.filter.ringing()) {
                    for(int s=0;s<n;++s) {
                        left[pos+s]+=v.filter.sample(0,0,wet[s]);
                        right[pos+s]+=v.filter.sample(0,1,wet[s]);
                    }
                }
                continue;
            }
            float l[tick]{},r[tick]{};
            for(int i=0;i<v.rendered;++i) {
                auto& o=v.lane[i]; int g=o.group;
                float pan=stereo[g]==1?o.pan:std::clamp(float(0.5+(o.pan-0.5)*stereo[g]),0.f,1.f);
                const float* t=tables[wave[g]][o.table];
                for(int s=0;s<n;++s) {
                    float a=lookup(t,o.phase)*gains[g]*o.level;
                    l[s]+=a*(1-pan); r[s]+=a*pan;
                    o.phase+=uint32_t(std::max(0.f,o.step)); o.step+=o.stepDelta;
                    o.level+=o.levelDelta;
                }
                o.motion+=o.motionStep*uint32_t(n);
            }
            for(int s=0;s<n;++s) {
                if(v.releasing)v.env*=release;
                else if(v.decaying)v.env=sustainLevel+(v.env-sustainLevel)*decay;
                else {
                    v.env+=(1-v.env)*attack;
                    if(v.env>=0.99f && sustainLevel<0.9999f)v.decaying=true;
                }
                float norm=v.velocity*v.norm; v.norm+=v.normDelta;
                float a=l[s]*v.env*norm,b=r[s]*v.env*norm;
                if(v.bridge) {v.dcL=v.lastL-a;v.dcR=v.lastR-b;v.bridge=false;}
                v.lastL=a+v.dcL; v.lastR=b+v.dcR;
                v.dcL*=antiClick; v.dcR*=antiClick;
                if(filtering) {
                    left[pos+s]+=v.filter.sample(v.lastL,0,wet[s]);
                    right[pos+s]+=v.filter.sample(v.lastR,1,wet[s]);
                } else {
                    left[pos+s]+=v.lastL;right[pos+s]+=v.lastR;
                }
            }
            // A held note with sustain 0 ends by itself once it has decayed.
            if((v.releasing || (v.decaying && sustainLevel<0.0001f)) && v.env<0.0001f) v.active=false;
        }
        if(filtering && !filterTarget && !filterMix)
            for(auto& v:voices)v.filter={};
        for(int s=0;s<n;++s) {
            master=target+(master-target)*antiClick;
            auto limit=[&](float x){x*=master;return x/(1+std::abs(x));};
            left[pos+s]=limit(left[pos+s]);right[pos+s]=limit(right[pos+s]);
        }
        if(sweepLeft>0) {
            double elapsed=std::min(sweepLeft,double(n));
            sweepLeft-=elapsed;sweep=sweepLeft>0?sweep+elapsed*sweepSlope:sweepTarget;
        }
        for(auto& b:bendSweep) if(b.left>0) {
            double elapsed=std::min(b.left,double(n));
            b.left-=elapsed;b.value=b.left>0?b.value+elapsed*b.slope:b.target;
        }
        pos+=n;countdown-=n;
    }
}
}
