// SPDX-License-Identifier: GPL-3.0-or-later
// Schwarmwerk - Copyright (C) 2026 Feine Flammen <https://feineflammen.de>
#pragma once
#include "parameters.hpp"
#include <cstdint>

namespace swarm {
using Lights = std::array<uint8_t,1024>;
class Engine {
public:
    Values values=defaults();
    Engine();
    void lights(Lights& out);
    void reset(double rate);
    void noteOn(int channel,int pitch,int id,float velocity,float tuning=0);
    void channelPressure(int channel,float value);
    void pitchBend(int channel,float value);
    void sustain(int channel,bool down);
    void allNotesOff();
    double shownSweep() const {return sweepFor(focusChannel);}
    void polyPressure(int channel,int pitch,int id,float value);
    void noteOff(int channel,int pitch,int id);
    void render(float* left,float* right,int frames);
private:
    static constexpr int size=1024, levels=10, poly=16, tick=32;
    struct Lane {
        uint32_t phase=0, motion=0;
        float step=0, stepDelta=0, pan=0, spread=0, speed=1;
        uint32_t motionStep=0;
        double lightPhase=0;
        int degree=0, octave=0, table=0, group=0;
        float level=1, levelDelta=0; // fade when a voice gains or loses oscillators
    };
    struct Coefficients {double a1=1,a2=0,a3=0;};
    struct VoiceFilter {
        Coefficients coeff{};
        double band[2]{},low[2]{};
        float sample(float x,int ch,double mix);
        bool ringing() const {return band[0]!=0 || band[1]!=0 || low[0]!=0 || low[1]!=0;}
    };
    struct Voice {
        bool active=false, releasing=false, fresh=true;
        bool sustained=false; // key released, held by the pedal
        bool decaying=false;  // attack done, falling toward the sustain level
        float filterEnv=0;    // 1 at the strike, falls to 0 over Filter-Decay
        int channel=0,pitch=0,id=-1, lanes=0;
        int rendered=0; // lanes still sounding: lanes plus any fading out behind them
        float norm=0, normDelta=0;
        uint64_t order=0;
        float velocity=0, tuning=0, env=0, lastL=0,lastR=0,dcL=0,dcR=0;
        bool bridge=false;
        float keyPressure=0, wanderCt=0, cutoffOct=0;
        VoiceFilter filter{};
        std::array<Lane,size> lane{};
    };
    std::array<Voice,poly> voices{};
    float tables[4][levels][size+1]{};
    float pitchTable[1201]{};
    float gains[groups]{};
    int wave[groups]{};
    double rate=48000;
    int field=-1, width=-1, countdown=0;
    uint64_t serial=0, sampleClock=0, lastLightFrame=0;
    float attack=0,release=0,master=0,antiClick=0;
    float decay=0,sustainLevel=1,filterFall=1;
    double filterAmount=0,velocityAmount=0;
    double sweep=0, sweepTarget=0, sweepTime=-1, sweepSlope=0, sweepLeft=0;
    double cutoffSmooth=1, resonanceSmooth=0, filterMix=0, filterTarget=0;
    std::array<float,16> channelPress{};
    std::array<float,16> channelBend{}; // -1 ... +1
    std::array<bool,16> pedal{};
    float bendRange=2;
    bool bendToSweep=false;
    struct Ramp {double value=0,target=0,slope=0,left=0;};
    std::array<Ramp,16> bendSweep{}; // per-channel sweep offset from the bend wheel
    double pressureBlend=1,baseCutoffHz=20000,damping=1.41421356237;
    Coefficients baseFilter{};
    double stereo[groups]{1,1,1,1};
    double nominalPitch(const Voice& v,const Lane& o,float tune) const;
    double sweepFor(int channel) const;
    int focusChannel=0; // channel of the latest note or bend, for the display
    void controls();
    Coefficients coefficients(double hz) const;
    void prepare();
    float lookup(const float* table,uint32_t phase) const;
    float frequency(float midi) const;
};
}
