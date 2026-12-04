// SPDX-License-Identifier: GPL-3.0-or-later
// Schwarmwerk - Copyright (C) 2026 Feine Flammen <https://feineflammen.de>
#pragma once
#include "parameters.hpp"
#include "meter_link.hpp"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstmidilearn.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/gui/iplugview.h"
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <new>

namespace swarm {
using namespace Steinberg;
using namespace Steinberg::Vst;
// Hidden per-channel inputs, fed by the host's IMidiMapping (MIDI is not an event in VST3).
// CC inputs 0x4130-0x41AF have a fixed host mapping. The processor routes them itself,
// so a new assignment works at once, even in hosts that read the mapping only at load.
constexpr ParamID pressureBase=0x4100, bendBase=0x4110, sustainBase=0x4120, ccBase=0x4130;
constexpr int channelCount=16, hiddenCount=3*channelCount+128;
inline bool isPressureInput(ParamID id){return id>=pressureBase && id<pressureBase+channelCount;}
inline bool isBendInput(ParamID id){return id>=bendBase && id<bendBase+channelCount;}
inline bool isSustainInput(ParamID id){return id>=sustainBase && id<sustainBase+channelCount;}
inline bool isCCInput(ParamID id){return id>=ccBase && id<ccBase+128;}
inline bool isHiddenInput(ParamID id){return id>=pressureBase && id<pressureBase+hiddenCount;}
inline int hiddenChannel(ParamID id){return int(id-pressureBase)%channelCount;}
DECLARE_UID(processorId,0xF1DCD007,0x5C524927,0xAC8BE45B,0x747FBD92)
DECLARE_UID(controllerId,0x8BD83835,0xC9BF4D18,0x88855672,0xC95F8CAA)

// These classes only implement interface vtables. Allocate from the platform C runtime.
class Storage {
public:
    static void* operator new(size_t n) noexcept { return std::malloc(n); }
    static void operator delete(void* p) noexcept { std::free(p); }
};
#define SWARM_REFS \
    std::atomic<uint32> refs{1}; \
    uint32 PLUGIN_API addRef() override {return ++refs;} \
    uint32 PLUGIN_API release() override {auto n=--refs; if(!n) delete this; return n;}
#define SWARM_IFACE(id, type) \
    if(std::memcmp(iid,id,16)==0) {*obj=static_cast<type*>(this);addRef();return kResultOk;}

// Decodes UTF-8 (all texts here stay in the Basic Multilingual Plane).
inline void utf16(TChar* out,const char* in,int capacity=128) {
    auto* p=reinterpret_cast<const unsigned char*>(in);int i=0;
    while(*p && i+1<capacity) {
        unsigned c=*p++;
        if(c>=0xE0 && p[0] && p[1]){c=((c&0x0F)<<12)|((p[0]&0x3F)<<6)|(p[1]&0x3F);p+=2;}
        else if(c>=0xC0 && p[0]){c=((c&0x1F)<<6)|(p[0]&0x3F);p+=1;}
        out[i++]=TChar(c);
    }
    out[i]=0;
}
inline bool transfer(IBStream* s,void* data,int bytes,bool write) {
    if(!s) return false;
    auto* p=static_cast<char*>(data);
    while(bytes>0) {
        int32 done=0;
        auto result=write?s->write(p,bytes,&done):s->read(p,bytes,&done);
        if(result!=kResultOk || done<=0 || done>bytes) return false;
        bytes-=done;p+=done;
    }
    return true;
}
inline bool streamValues(IBStream* s,Values& v,bool write) {
    uint32 tag=0x36575343; // CSW6, little endian
    if(!transfer(s,&tag,4,write) || tag<0x31575343 || tag>0x36575343 || (tag&0x00ffffff)!=0x575343)return false;
    if(!write)v=defaults();
    // CSW1 = 1.0.x, CSW2 = 1.1.x, CSW3 = 1.2.x, CSW4 = 1.3.x, CSW5 = 1.4.x-1.6.x, CSW6 = 1.7.x
    int stored=tag==0x31575343?legacyCount:tag==0x32575343?int(PressureTarget):tag==0x33575343?int(BendRange):
        tag==0x34575343?int(BendTarget):tag==0x35575343?int(Decay):int(count);
    int bytes=stored*int(sizeof(double));
    if(!transfer(s,v.data(),bytes,write))return false;
    for(double x:v) if(!std::isfinite(x) || x<0 || x>1) return false;
    if(!write && tag<0x36575343) {
        // Until 1.6.x Attack ran linearly over 1-400 ms and Release over 10-2000 ms.
        v[Attack]=normalized(Attack,1+v[Attack]*399);
        v[Release]=normalized(Release,10+v[Release]*1990);
    }
    return true;
}
FUnknown* newProcessor();
FUnknown* newController();
class Controller final:public IEditController,public IMidiMapping,public IMidiLearn,public IConnectionPoint,public Storage {
public:
    SWARM_REFS
    tresult PLUGIN_API queryInterface(const TUID iid,void** obj) override;
    tresult PLUGIN_API initialize(FUnknown*) override;
    tresult PLUGIN_API terminate() override;
    tresult PLUGIN_API setComponentState(IBStream*) override;
    tresult PLUGIN_API setState(IBStream*) override;
    tresult PLUGIN_API getState(IBStream*) override;
    int32 PLUGIN_API getParameterCount() override {return count+hiddenCount;}
    tresult PLUGIN_API getParameterInfo(int32,ParameterInfo&) override;
    tresult PLUGIN_API getParamStringByValue(ParamID,ParamValue,String128) override;
    tresult PLUGIN_API getParamValueByString(ParamID,TChar*,ParamValue&) override;
    ParamValue PLUGIN_API normalizedParamToPlain(ParamID id,ParamValue x) override {return id<count?plain(id,x):isHiddenInput(id)?bounded(x):0;}
    ParamValue PLUGIN_API plainParamToNormalized(ParamID id,ParamValue x) override {return id<count?normalized(id,x):isHiddenInput(id)?bounded(x):0;}
    ParamValue PLUGIN_API getParamNormalized(ParamID id) override {return id<count?values[id]:isHiddenInput(id)?hiddenInputs[id-pressureBase]:0;}
    tresult PLUGIN_API setParamNormalized(ParamID,ParamValue) override;
    tresult PLUGIN_API setComponentHandler(IComponentHandler*) override;
    IPlugView* PLUGIN_API createView(FIDString) override;
    tresult PLUGIN_API getMidiControllerAssignment(int32,int16,CtrlNumber,ParamID&) override;
    tresult PLUGIN_API onLiveMIDIControllerInput(int32,int16,CtrlNumber) override;
    tresult PLUGIN_API connect(IConnectionPoint*) override;
    tresult PLUGIN_API disconnect(IConnectionPoint*) override;
    tresult PLUGIN_API notify(IMessage*) override;
    void pollLights();
    Lights frame{};
    Controller();
    ~Controller() {if(reader)reader->release();setComponentHandler(nullptr);}
    void assign(int id,int cc);
    void edit(int id,double value);
    void begin(int id) {if(handler)handler->beginEdit(id);}
    void end(int id) {if(handler)handler->endEdit(id);}
    int assigned(int id) const;
    Values values=defaults();
    int learning=-1;
    unsigned revision=0;
    // MIDI monitor. Kinds 1-5 come from the processor, 6-8 from the host's live input.
    struct MidiSeen {int kind=0,channel=0,number=0;double value=0;};
    MidiSeen midi{};
    std::atomic<unsigned> midiRevision{0};
    int learnNotice=0; // 1: bend wheel on a row it cannot drive, 2: aftertouch
    std::atomic<int> pendingBendTarget{-1}; // applied by the editor on the UI thread
    double sweepNow=0; // sounding sweep reported by the processor
    bool haveSweep=false;
    void pushRoutes();
private:
    std::array<double,hiddenCount> hiddenInputs{};
    MeterLink link;
    LightReader* reader=nullptr;
    uint64 processorSeq=0;
    void absorb(uint64 packed);
    void learnBend();
    std::array<int16,128> mapping{};
    IComponentHandler* handler=nullptr;
    bool initialized=false;
};
IPlugView* makeView(Controller*);
}
