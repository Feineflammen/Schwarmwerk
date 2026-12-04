// SPDX-License-Identifier: GPL-3.0-or-later
// Schwarmwerk - Copyright (C) 2026 Feine Flammen <https://feineflammen.de>
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace swarm {
constexpr int groups = 4;
enum Global { Sweep, Budget, Octaves, Field, Attack, Release, Output, FirstGroup };
enum GroupControl { Wave, Tune, Spread, Wander, Speed, Level, GroupSize };
constexpr int legacyCount = FirstGroup + groups * GroupSize;
// IDs from 1.0.x are also used in DAW automation and MIDI assignments.
enum Extra { Glide=legacyCount, Cutoff, Resonance, FirstWidth, PressureTarget=FirstWidth+groups, PressureWander, PressureCutoff, BendRange, BendTarget,
    Decay, Sustain, FilterEnv, FilterDecay, VelocityCutoff, count };
constexpr int ownerGroup(int id) {
    if(id>=FirstWidth && id<PressureTarget)return id-FirstWidth;
    if(id>=FirstGroup && id<legacyCount)return (id-FirstGroup)/GroupSize;
    return -1;
}
constexpr bool isWave(int id) {return id>=FirstGroup && id<legacyCount && (id-FirstGroup)%GroupSize==Wave;}
constexpr int groupParam(int group, GroupControl control) { return FirstGroup + group * GroupSize + control; }
constexpr double center = 64.0 / 127.0;
using Values = std::array<double, count>;
struct Spec {
    const char* title;
    const char* unit;
    double lo, hi, initial;
    int steps;
};
inline Spec spec(int id) {
    constexpr Spec globals[] = {
        {"Swarm Sweep","%",-100,100,0,0}, {"Oszillatoren","",0,6,3,6},
        {"Akkordweite","Okt.",0,4,1,4}, {"Feld","",1,128,1,127},
        {"Attack","ms",1,5000,12,0}, {"Release","ms",10,8000,180,0},
        {"Ausgang","dB",-48,0,-12,0}
    };
    constexpr Spec local[] = {
        {"Wellenform","",0,3,0,3}, {"Tune","st",-24,24,0,0},
        {"Detune","ct",0,100,6,0}, {"Wanderung","ct",0,40,0,0},
        {"Tempo","Hz",0.003,0.2,0.025,0}, {"Pegel","%",0,100,80,0}
    };
    if (id < FirstGroup) return globals[id];
    if (id==Glide) return {"Sweep-Gleitzeit","ms",0,2000,0,0};
    if (id==Cutoff) return {"Cutoff","Hz",20,20000,20000,0};
    if (id==Resonance) return {"Resonanz","%",0,100,0,0};
    if (id==PressureTarget) return {"Aftertouch-Ziel","",0,1,0,1};
    if (id==PressureWander) return {"Aftertouch-Wanderung","ct",0,40,8,0};
    if (id==PressureCutoff) return {"Aftertouch-Cutoff","Okt.",0,4,2,0};
    if (id==BendRange) return {"Pitchbend-Bereich","st",0,24,2,24};
    if (id==BendTarget) return {"Pitchbend-Ziel","",0,1,0,1};
    if (id==Decay) return {"Decay","ms",10,8000,600,0};
    if (id==Sustain) return {"Sustain","%",0,100,100,0};
    if (id==FilterEnv) return {"Filter-Hüllkurve","Okt.",-4,6,0,0};
    if (id==FilterDecay) return {"Filter-Decay","ms",10,8000,400,0};
    if (id==VelocityCutoff) return {"Anschlag → Cutoff","Okt.",0,4,0,0};
    if (id>=FirstWidth) return {"Stereobreite","%",0,200,100,0};
    auto s = local[(id-FirstGroup)%GroupSize];
    if ((id-FirstGroup)%GroupSize == Wave) s.initial = (id-FirstGroup)/GroupSize;
    return s;
}
inline double bounded(double x) { return std::isfinite(x) ? std::clamp(x,0.0,1.0) : 0.0; }
// Times use a square curve: fine steps for short times, still reaching seconds.
constexpr bool isTime(int id) {return id==Attack || id==Release || id==Decay || id==FilterDecay;}
inline double plain(int id,double x) {
    x = bounded(x);
    if (isTime(id)) {auto s=spec(id);return s.lo+(s.hi-s.lo)*x*x;}
    if (id == Sweep) return 100.0*(x <= center ? (x-center)/center : (x-center)/(1-center));
    auto s = spec(id);
    if(id==Cutoff)return s.lo*std::pow(s.hi/s.lo,x);
    if(id==Glide)return s.hi*x*x;
    double v = s.lo + x*(s.hi-s.lo);
    if (id == Budget) return double(16 << int(std::round(v)));
    return s.steps ? std::round(v) : v;
}
inline double normalized(int id,double value) {
    if (id == Sweep) return bounded(center + value*0.01*(value < 0 ? center : 1-center));
    auto s = spec(id);
    if (isTime(id)) return std::sqrt(bounded((value-s.lo)/(s.hi-s.lo)));
    if(id==Cutoff)return bounded(std::log(std::clamp(value,s.lo,s.hi)/s.lo)/std::log(s.hi/s.lo));
    if(id==Glide)return std::sqrt(bounded(value/s.hi));
    if (id == Budget) value = std::round(std::log2(std::clamp(value,16.0,1024.0)/16));
    if (s.steps) value = std::round(value);
    return bounded((value-s.lo)/(s.hi-s.lo));
}
inline Values defaults() {
    Values v{};
    for (int i=0;i<count;++i) v[i]=normalized(i,i==Budget ? 128 : spec(i).initial);
    return v;
}
constexpr const char* waves[]={"Sinus","Dreieck","Sägezahn","Rechteck"};
inline void display(int id,double x,char* dst,size_t n) {
    double v=plain(id,x);
    if (id==Sweep) {
        if (std::abs(v)<0.045) std::snprintf(dst,n,"Grundton");
        else std::snprintf(dst,n,"%s %.1f %%",v<0?"Dur":"Moll",std::abs(v));
    } else if(id==PressureTarget) std::snprintf(dst,n,"%s",v<0.5?"Wanderung":"Cutoff");
    else if(id==BendTarget) std::snprintf(dst,n,"%s",v<0.5?"Tonhöhe":"Sweep");
    else if (id==Cutoff && x>=1) std::snprintf(dst,n,"Offen");
    else if (isTime(id) && v>=1000) std::snprintf(dst,n,"%.2f s",v/1000);
    else if (id==FilterEnv) std::snprintf(dst,n,"%+.1f Okt.",v);
    else if (isWave(id))
        std::snprintf(dst,n,"%s",waves[int(v)]);
    else {
        auto s=spec(id);
        const char* fmt=(s.steps || isTime(id) || id==Cutoff || id==Glide || id==Sustain)?"%.0f %s":
            (id>=FirstGroup && id<legacyCount && (id-FirstGroup)%GroupSize==Speed)?"%.3f %s":"%.1f %s";
        std::snprintf(dst,n,fmt,v,s.unit);
    }
}
}
