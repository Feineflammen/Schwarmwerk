// SPDX-License-Identifier: GPL-3.0-or-later
// Schwarmwerk - Copyright (C) 2026 Feine Flammen <https://feineflammen.de>
#pragma once
#include "parameters.hpp"
#include <cstdio>
#include <cstring>

namespace swarm {

// A preset sets the sound. How you play it stays as it is: pitch bend range and
// target, the aftertouch settings and all CC assignments are kept.
constexpr bool isPerformance(int id) {
    return id==BendRange || id==BendTarget || id==PressureTarget || id==PressureWander || id==PressureCutoff;
}

struct PresetValue {int id;double value;}; // plain value, as shown in the editor
struct GroupSetting {int wave;double tune,detune,wander,speed,level,width;};
struct Preset {
    const char* name;
    GroupSetting group[groups];
    PresetValue global[20];
};

enum Shape {Sine,Triangle,Saw,Square};
constexpr int presetCount=9;
// Output levels are matched so a C major triad sounds about equally loud in every preset.
constexpr Preset presets[presetCount]={
    {"Schwarm (Grundeinstellung)",
     {{Sine,0,6,0,0.025,80,100},{Triangle,0,6,0,0.025,80,100},{Saw,0,6,0,0.025,80,100},{Square,0,6,0,0.025,80,100}},
     {{Output,-12},{-1,0}}},
    {"Mixtur-Orgel",
     {{Sine,0,6,0,0.025,80,100},{Triangle,0,6,0,0.025,80,100},{Saw,0,6,0,0.025,55,100},{Square,0,6,0,0.025,45,100}},
     {{Sweep,-100},{Octaves,1},{Attack,8},{Release,160},{Cutoff,6000},{Output,-8},{-1,0}}},
    {"Zugriegel-Orgel",
     {{Sine,-12,2,0,0.025,70,60},{Sine,0,2,0,0.025,80,80},{Sine,12,3,0,0.025,55,120},{Sine,19,3,0,0.025,38,140}},
     {{Sweep,0},{Attack,4},{Release,70},{Output,-7},{-1,0}}},
    {"Fläche",
     {{Saw,0,22,10,0.05,70,150},{Saw,0,30,14,0.035,60,150},{Triangle,12,15,8,0.07,35,170},{Square,-12,12,6,0.04,30,120}},
     {{Sweep,0},{Budget,256},{Attack,1800},{Release,3500},{Cutoff,1700},{Resonance,10},
      {VelocityCutoff,0.5},{Output,-4},{-1,0}}},
    {"Streicher",
     {{Saw,0,14,7,0.09,75,120},{Saw,0,20,9,0.12,70,130},{Saw,12,12,6,0.1,30,140},{Triangle,-12,8,4,0.07,25,90}},
     {{Sweep,0},{Budget,256},{Attack,350},{Release,900},{Cutoff,3800},{Resonance,5},
      {VelocityCutoff,1.5},{Output,-4},{-1,0}}},
    {"Zupf",
     {{Saw,0,8,0,0.025,80,100},{Square,0,10,0,0.025,50,110},{Triangle,12,6,0,0.025,35,130},{Sine,-12,3,0,0.025,40,60}},
     {{Sweep,0},{Attack,1},{Decay,450},{Sustain,0},{Release,300},{Cutoff,350},{Resonance,35},
      {FilterEnv,4.5},{FilterDecay,260},{VelocityCutoff,1.5},{Output,-4.5},{-1,0}}},
    {"Klavier",
     {{Triangle,0,3,0,0.025,80,80},{Sine,0,2,0,0.025,55,70},{Saw,0,4,0,0.025,35,100},{Sine,12,2,0,0.025,28,120}},
     {{Sweep,0},{Attack,2},{Decay,3200},{Sustain,0},{Release,450},{Cutoff,1900},
      {FilterEnv,2.5},{FilterDecay,900},{VelocityCutoff,2.5},{Output,-4},{-1,0}}},
    {"Glocken",
     {{Sine,0,2,0,0.025,70,100},{Sine,12,3,1,0.03,45,130},{Sine,19,4,1,0.04,40,150},{Sine,24,5,2,0.05,30,170}},
     {{Sweep,0},{Attack,1},{Decay,5000},{Sustain,0},{Release,2500},{Output,-4},{-1,0}}},
    {"Großer Schwarm",
     {{Saw,0,40,25,0.03,70,170},{Saw,0,35,20,0.02,65,170},{Square,-12,30,18,0.04,35,150},{Triangle,12,30,15,0.05,35,190}},
     {{Sweep,-100},{Octaves,3},{Budget,512},{Glide,2000},{Attack,1500},{Release,4000},
      {Cutoff,5000},{Resonance,12},{Output,-4.5},{-1,0}}},
};

// The values a preset produces. `current` supplies the performance settings.
inline Values presetValues(int index,const Values& current) {
    Values v=defaults();
    const Preset& p=presets[index];
    for(int g=0;g<groups;++g) {
        const auto& s=p.group[g];
        v[groupParam(g,Wave)]=normalized(groupParam(g,Wave),s.wave);
        v[groupParam(g,Tune)]=normalized(groupParam(g,Tune),s.tune);
        v[groupParam(g,Spread)]=normalized(groupParam(g,Spread),s.detune);
        v[groupParam(g,Wander)]=normalized(groupParam(g,Wander),s.wander);
        v[groupParam(g,Speed)]=normalized(groupParam(g,Speed),s.speed);
        v[groupParam(g,Level)]=normalized(groupParam(g,Level),s.level);
        v[FirstWidth+g]=normalized(FirstWidth+g,s.width);
    }
    for(const auto& e:p.global) {
        if(e.id<0)break;
        v[e.id]=normalized(e.id,e.value);
    }
    for(int id=0;id<count;++id) if(isPerformance(id)) v[id]=current[id];
    return v;
}

// Own presets are small text files: a header line, then "parameter-number value" lines.
// Unknown numbers are skipped and missing ones get their default, so files stay
// readable across versions.
inline bool writePreset(std::FILE* f,const Values& v) {
    if(!f || std::fprintf(f,"Schwarmwerk-Preset 1\n")<0)return false;
    for(int id=0;id<count;++id) if(!isPerformance(id) && std::fprintf(f,"%d %.17g\n",id,v[id])<0)return false;
    return true;
}
inline bool readPreset(std::FILE* f,const Values& current,Values& out) {
    char line[128];
    if(!f || !std::fgets(line,sizeof(line),f) || std::strncmp(line,"Schwarmwerk-Preset",18))return false;
    out=defaults();
    int id=0;double x=0;
    while(std::fgets(line,sizeof(line),f))
        if(std::sscanf(line,"%d %lf",&id,&x)==2 && id>=0 && id<count && std::isfinite(x))out[id]=bounded(x);
    for(int i=0;i<count;++i) if(isPerformance(i)) out[i]=current[i];
    return true;
}

}
