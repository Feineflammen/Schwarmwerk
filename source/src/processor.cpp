// SPDX-License-Identifier: GPL-3.0-or-later
// Schwarmwerk - Copyright (C) 2026 Feine Flammen <https://feineflammen.de>
#include "interfaces.hpp"
#include "engine.hpp"

namespace swarm {
class Processor final:public IComponent,public IAudioProcessor,public IProcessContextRequirements,public IConnectionPoint,public LightReader,public Storage {
    Engine engine;
    MeterLink link;
    Lights snapshot{};
    std::atomic_flag frameBusy=ATOMIC_FLAG_INIT;
    std::atomic<bool> requested{false};
    // MIDI monitor: kind 4 bits, channel 4 bits, number 7 bits, value 16 bits, sequence above.
    std::atomic<uint64_t> midiSeen{0};
    uint64_t midiSeq=0;
    std::array<bool,16*128> held{}; // keys down, per channel
    void seen(int kind,int channel,int number,double value) {
        int16_t v=int16_t(std::lround(std::clamp(value,-1.0,1.0)*32767));
        midiSeen.store((++midiSeq<<31)|(uint64_t(kind&15)<<27)|(uint64_t(channel&15)<<23)|
            (uint64_t(number&127)<<16)|uint16_t(v),std::memory_order_relaxed);
    }
    void resetSound() {
        engine.reset(rate);held.fill(false);
        if(!frameBusy.test_and_set(std::memory_order_acquire)) {
            snapshot.fill(0);frameBusy.clear(std::memory_order_release);
        }
    }
    std::array<std::atomic<double>,count> current{};
    // Both buses are flagged kDefaultActive, so they start active. Hosts that
    // call activateBus() can still switch them off.
    bool initialized=false,audioOn=true,midiOn=true;
    double rate=48000;
public:
    Processor() {
        for(int i=0;i<count;++i)current[i].store(engine.values[i]);
        for(auto& r:routes)r.store(-1);
        routes[1].store(Sweep);
    }
    SWARM_REFS
    tresult PLUGIN_API queryInterface(const TUID iid,void** obj) override {
        if(!obj)return kInvalidArgument;
        SWARM_IFACE(FUnknown_iid,IComponent)
        SWARM_IFACE(IPluginBase_iid,IComponent)
        SWARM_IFACE(IComponent_iid,IComponent)
        SWARM_IFACE(IAudioProcessor_iid,IAudioProcessor)
        SWARM_IFACE(IProcessContextRequirements_iid,IProcessContextRequirements)
        SWARM_IFACE(IConnectionPoint_iid,IConnectionPoint)
        SWARM_IFACE(lightReaderId,LightReader)
        *obj=nullptr;return kNoInterface;
    }
    tresult PLUGIN_API connect(IConnectionPoint* peer) override{return link.connect(peer);}
    tresult PLUGIN_API disconnect(IConnectionPoint* peer) override{return link.disconnect(peer);}
    tresult PLUGIN_API readLights(Lights& out) override {
        requested.store(true,std::memory_order_relaxed);
        if(frameBusy.test_and_set(std::memory_order_acquire))return kResultFalse;
        out=snapshot;frameBusy.clear(std::memory_order_release);return kResultOk;
    }
    std::atomic<double> sweepShown{0};
    std::array<std::atomic<int16_t>,128> routes{};
    uint64 PLUGIN_API readMidi() override {return midiSeen.load(std::memory_order_relaxed);}
    double PLUGIN_API readSweep() override {return sweepShown.load(std::memory_order_relaxed);}
    void PLUGIN_API setRoutes(const int16* r) override {
        if(!r)return;
        for(int c=0;c<128;++c)routes[c].store(r[c]>=0 && r[c]<count?r[c]:int16(-1),std::memory_order_relaxed);
    }
    tresult PLUGIN_API notify(IMessage* m) override {
        if(!m || !m->getMessageID())return kResultFalse;
        if(!std::strcmp(m->getMessageID(),"Schwarmwerk.Routes")) {
            const void* data=nullptr;uint32 bytes=0;
            if(!m->getAttributes() || m->getAttributes()->getBinary("data",data,bytes)!=kResultOk || !data || bytes!=128*sizeof(int16))return kResultFalse;
            int16 r[128];std::memcpy(r,data,bytes);setRoutes(r);return kResultOk;
        }
        if(std::strcmp(m->getMessageID(),"Schwarmwerk.Lights.Request"))return kResultFalse;
        Lights out;
        if(readLights(out)==kResultOk)link.send("Schwarmwerk.Lights.Frame",&out,readMidi(),readSweep());
        return kResultOk;
    }
    uint32 PLUGIN_API getProcessContextRequirements() override{return 0;}
    tresult PLUGIN_API initialize(FUnknown* host) override {if(initialized)return kResultFalse;initialized=true;link.open(host);return kResultOk;}
    tresult PLUGIN_API terminate() override {initialized=false;link.close();return kResultOk;}
    tresult PLUGIN_API getControllerClassId(TUID id) override {std::memcpy(id,controllerId,16);return kResultOk;}
    tresult PLUGIN_API setIoMode(IoMode) override{return kResultOk;}
    int32 PLUGIN_API getBusCount(MediaType m,BusDirection d) override{return (m==kAudio && d==kOutput)||(m==kEvent && d==kInput);}
    tresult PLUGIN_API getBusInfo(MediaType m,BusDirection d,int32 i,BusInfo& info) override {
        if(i!=0 || !getBusCount(m,d))return kInvalidArgument;
        info={};info.direction=d;info.mediaType=m;info.channelCount=m==kAudio?2:16;
        info.busType=kMain;info.flags=BusInfo::kDefaultActive;utf16(info.name,m==kAudio?"Stereo":"Noten");
        return kResultOk;
    }
    tresult PLUGIN_API activateBus(MediaType m,BusDirection d,int32 i,TBool on) override {
        if(i!=0 || !getBusCount(m,d))return kInvalidArgument;
        (m==kAudio?audioOn:midiOn)=on;return kResultOk;
    }
    tresult PLUGIN_API getRoutingInfo(RoutingInfo&,RoutingInfo&) override{return kNotImplemented;}
    tresult PLUGIN_API setActive(TBool) override {resetSound();return kResultOk;}
    tresult PLUGIN_API setState(IBStream* s) override {
        Values v{};if(!streamValues(s,v,false))return kResultFalse;
        for(int i=0;i<count;++i)current[i].store(v[i],std::memory_order_relaxed);
        return kResultOk;
    }
    tresult PLUGIN_API getState(IBStream* s) override {
        Values v{};for(int i=0;i<count;++i)v[i]=current[i].load(std::memory_order_relaxed);
        return streamValues(s,v,true)?kResultOk:kResultFalse;
    }
    tresult PLUGIN_API setBusArrangements(SpeakerArrangement*,int32 in,SpeakerArrangement* out,int32 n) override {
        return !in && n==1 && out && out[0]==SpeakerArr::kStereo?kResultOk:kResultFalse;
    }
    tresult PLUGIN_API getBusArrangement(BusDirection d,int32 i,SpeakerArrangement& s) override {
        if(d!=kOutput || i!=0)return kInvalidArgument;
        s=SpeakerArr::kStereo;return kResultOk;
    }
    tresult PLUGIN_API canProcessSampleSize(int32 s) override {return s==kSample32 || s==kSample64?kResultOk:kResultFalse;}
    uint32 PLUGIN_API getLatencySamples() override{return 0;}
    uint32 PLUGIN_API getTailSamples() override{return uint32(rate*8.5);} // Release up to 8 s plus filter ringing
    tresult PLUGIN_API setupProcessing(ProcessSetup& p) override {
        if(!std::isfinite(p.sampleRate) || p.sampleRate<=0 || canProcessSampleSize(p.symbolicSampleSize)!=kResultOk)return kResultFalse;
        rate=p.sampleRate;resetSound();return kResultOk;
    }
    tresult PLUGIN_API setProcessing(TBool on) override {if(!on)resetSound();return kResultOk;}
    tresult PLUGIN_API process(ProcessData& data) override;
};
FUnknown* newProcessor(){return static_cast<IComponent*>(new Processor);}

tresult Processor::process(ProcessData& d) {
    if(d.numSamples<0 || canProcessSampleSize(d.symbolicSampleSize)!=kResultOk)return kInvalidArgument;
    for(int i=0;i<count;++i)engine.values[i]=current[i].load(std::memory_order_relaxed);
    struct Cursor {
        IParamValueQueue* q=nullptr;int id=0,point=0,total=0,offset=0;double value=0;
        void next() {
            while(point<total)if(q->getPoint(point++,offset,value)==kResultOk)return;
            offset=INT32_MAX;
        }
    };
    Cursor queues[count+hiddenCount]{};int used=0;
    if(auto* changes=d.inputParameterChanges) {
        for(int j=0;j<changes->getParameterCount() && used<count+hiddenCount;++j) {
            auto* q=changes->getParameterData(j);if(!q || (q->getParameterId()>=count && !isHiddenInput(q->getParameterId())))continue;
            auto& c=queues[used++];c.q=q;c.id=int(q->getParameterId());c.total=q->getPointCount();c.next();
        }
    }
    int eventIndex=0,total=d.inputEvents?d.inputEvents->getEventCount():0;
    Event e{};int eventTime=INT32_MAX;
    auto nextEvent=[&](){
        while(eventIndex<total)if(d.inputEvents->getEvent(eventIndex++,e)==kResultOk){eventTime=e.sampleOffset;return;}
        eventTime=INT32_MAX;
    };
    nextEvent();
    // A routed CC sets its parameter here and reports it back, so host and editor follow.
    auto route=[&](int cc,float x,int offset) {
        int r=routes[cc].load(std::memory_order_relaxed);
        if(r<0 || r>=count)return false;
        engine.values[r]=x;current[r].store(x,std::memory_order_relaxed);
        if(d.outputParameterChanges) {
            int32 index=0,point=0;
            if(auto* q=d.outputParameterChanges->addParameterData(ParamID(r),index))q->addPoint(offset,x,point);
        }
        return true;
    };
    auto* bus=d.numOutputs && d.outputs?&d.outputs[0]:nullptr;
    bool silent=true;
    for(int pos=0;;) {
        int until=d.numSamples;
        for(int j=0;j<used;++j) {
            auto& c=queues[j];
            while(c.offset<=pos) {
                if(std::isfinite(c.value)) {
                    if(isHiddenInput(c.id)) {
                        float x=float(bounded(c.value));
                        if(midiOn && isCCInput(c.id)) {
                            int cc=int(c.id-ccBase);
                            seen(9,0,cc,x);
                            // All Sound Off / All Notes Off, unless deliberately assigned
                            if(!route(cc,x,pos) && (cc==120 || cc==123)){engine.allNotesOff();held.fill(false);}
                        } else if(midiOn) {
                            int ch=hiddenChannel(c.id);
                            if(isPressureInput(c.id)){engine.channelPressure(ch,x);seen(4,ch,0,x);}
                            else if(isBendInput(c.id)){engine.pitchBend(ch,x);seen(2,ch,0,2*x-1);}
                            else if(route(64,x,pos))seen(9,0,64,x);
                            else {engine.sustain(ch,x>=0.5f);seen(3,ch,0,x>=0.5f);}
                        }
                    } else {
                        engine.values[c.id]=bounded(c.value);
                        current[c.id].store(engine.values[c.id],std::memory_order_relaxed);
                    }
                }
                c.next();
            }
            until=std::min(until,c.offset);
        }
        while(eventTime<=pos) {
            if(midiOn && e.busIndex==0) {
                if(e.type==Event::kNoteOnEvent) {
                    auto& n=e.noteOn;
                    if(n.pitch>=0 && n.pitch<=127 && std::isfinite(n.velocity) && std::isfinite(n.tuning)) {
                        engine.noteOn(n.channel,n.pitch,n.noteId,n.velocity,n.tuning);
                        int key=(n.channel&15)*128+n.pitch;
                        if(n.velocity>0) {
                            // A second note-on while the key is still down means the host sent it twice.
                            seen(held[key]?10:1,n.channel,n.pitch,n.velocity);
                            held[key]=true;
                        } else held[key]=false;
                    }
                } else if(e.type==Event::kNoteOffEvent) {
                    engine.noteOff(e.noteOff.channel,e.noteOff.pitch,e.noteOff.noteId);
                    if(e.noteOff.pitch>=0 && e.noteOff.pitch<=127)held[(e.noteOff.channel&15)*128+e.noteOff.pitch]=false;
                }
                else if(e.type==Event::kPolyPressureEvent) {
                    const auto& p=e.polyPressure;
                    engine.polyPressure(p.channel,p.pitch,p.noteId,p.pressure);
                    if(std::isfinite(p.pressure))seen(5,p.channel,p.pitch,p.pressure);
                }
            }
            nextEvent();
        }
        if(pos==d.numSamples)break;
        until=std::min(until,eventTime);
        while(pos<until) {
            float l[128],r[128];int n=std::min(128,until-pos);
            engine.render(l,r,n);
            if(bus && bus->numChannels>=2 && bus->channelBuffers32) {
                for(int ch=0;ch<2;++ch) {
                    auto* src=ch?r:l;
                    for(int i=0;i<n;++i) {
                        float value=audioOn?src[i]:0;silent &= value==0;
                        if(d.symbolicSampleSize==kSample32) {if(bus->channelBuffers32[ch])bus->channelBuffers32[ch][pos+i]=value;}
                        else if(bus->channelBuffers64[ch])bus->channelBuffers64[ch][pos+i]=value;
                    }
                }
            }
            pos+=n;
        }
    }
    if(d.numSamples>0 && requested.load(std::memory_order_relaxed) && requested.exchange(false,std::memory_order_relaxed) && !frameBusy.test_and_set(std::memory_order_acquire)) {
        if(audioOn)engine.lights(snapshot);else snapshot.fill(0);
        frameBusy.clear(std::memory_order_release);
    }
    sweepShown.store(engine.shownSweep(),std::memory_order_relaxed);
    if(bus)bus->silenceFlags=silent?3:0;
    return kResultOk;
}
}
