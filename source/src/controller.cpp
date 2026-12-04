// SPDX-License-Identifier: GPL-3.0-or-later
// Schwarmwerk - Copyright (C) 2026 Feine Flammen <https://feineflammen.de>
#include "interfaces.hpp"
namespace swarm {
Controller::Controller() {
    mapping.fill(-1);mapping[1]=Sweep;
    for(int c=0;c<channelCount;++c)hiddenInputs[bendBase-pressureBase+c]=0.5;
}
FUnknown* newController(){return static_cast<IEditController*>(new Controller);}
tresult Controller::queryInterface(const TUID iid,void** obj) {
    if(!obj)return kInvalidArgument;
    SWARM_IFACE(FUnknown_iid,IEditController)
    SWARM_IFACE(IPluginBase_iid,IEditController)
    SWARM_IFACE(IEditController_iid,IEditController)
    SWARM_IFACE(IMidiMapping_iid,IMidiMapping)
    SWARM_IFACE(IMidiLearn_iid,IMidiLearn)
    SWARM_IFACE(IConnectionPoint_iid,IConnectionPoint)
    *obj=nullptr;return kNoInterface;
}
tresult Controller::initialize(FUnknown* host) {if(initialized)return kResultFalse;initialized=true;link.open(host);return kResultOk;}
tresult Controller::terminate(){initialized=false;learning=-1;if(reader){reader->release();reader=nullptr;}link.close();setComponentHandler(nullptr);return kResultOk;}
tresult Controller::connect(IConnectionPoint* peer) {
    auto result=link.connect(peer);
    if(result==kResultOk){peer->queryInterface(lightReaderId,(void**)&reader);pushRoutes();}
    return result;
}
tresult Controller::disconnect(IConnectionPoint* peer) {
    auto result=link.disconnect(peer);
    if(result==kResultOk){if(reader)reader->release();reader=nullptr;frame.fill(0);}
    return result;
}
void Controller::absorb(uint64 m) {
    uint64 seq=m>>31;
    if(!seq || seq==processorSeq)return;
    processorSeq=seq;
    midi={int((m>>27)&15),int((m>>23)&15),int((m>>16)&127),int16(uint16(m&0xffff))/32767.0};
    ++midiRevision;
    // Learning listens to what the processor received, so it needs no help from the host.
    if(learning>=0) {
        if(midi.kind==9){learnNotice=0;assign(learning,midi.number);}
        else if(midi.kind==3){learnNotice=0;assign(learning,64);}
        else if(midi.kind==2)learnBend();
        else if(midi.kind==4 || midi.kind==5){learnNotice=2;++revision;}
        return;
    }
    // The processor already set the routed parameter. Mirror it so the slider follows.
    if(midi.kind==9 && mapping[midi.number]>=0)setParamNormalized(ParamID(mapping[midi.number]),midi.value);
}
void Controller::learnBend() {
    // Pitch bend has no CC number. It can drive the pitch or the sweep, nothing else.
    if(learning==Sweep || learning==BendRange || learning==BendTarget) {
        pendingBendTarget=learning==Sweep?1:0;learning=-1;learnNotice=0;
    } else learnNotice=1;
    ++revision;
}
void Controller::pushRoutes() {
    if(reader)reader->setRoutes(mapping.data());
    else link.send("Schwarmwerk.Routes",nullptr,0,0,mapping.data(),sizeof(mapping));
}
void Controller::pollLights() {
    if(reader){reader->readLights(frame);sweepNow=reader->readSweep();haveSweep=true;absorb(reader->readMidi());}
    else link.send("Schwarmwerk.Lights.Request");
}
tresult Controller::notify(IMessage* m) {
    if(!m || !m->getMessageID() || std::strcmp(m->getMessageID(),"Schwarmwerk.Lights.Frame") || !m->getAttributes())return kResultFalse;
    const void* data=nullptr;uint32 bytes=0;
    if(m->getAttributes()->getBinary("led",data,bytes)!=kResultOk || !data || bytes!=frame.size())return kResultFalse;
    std::memcpy(frame.data(),data,bytes);
    int64 packed=0;
    double sweep=0;
    if(m->getAttributes()->getFloat("sweep",sweep)==kResultOk && std::isfinite(sweep)){sweepNow=sweep;haveSweep=true;}
    if(m->getAttributes()->getInt("midi",packed)==kResultOk)absorb(uint64(packed));
    return kResultOk;
}
tresult Controller::setComponentState(IBStream* s) {
    Values next{};if(!streamValues(s,next,false))return kResultFalse;
    values=next;++revision;return kResultOk;
}
tresult Controller::getState(IBStream* s) {
    uint32 tag=0x314d5343;
    return transfer(s,&tag,4,true) && transfer(s,mapping.data(),sizeof(mapping),true)?kResultOk:kResultFalse;
}
tresult Controller::setState(IBStream* s) {
    uint32 tag=0;decltype(mapping) next{};
    if(!transfer(s,&tag,4,false) || tag!=0x314d5343 || !transfer(s,next.data(),sizeof(next),false))return kResultFalse;
    for(auto id:next) if(id < -1 || id>=count)return kResultFalse;
    mapping=next;learning=-1;++revision;
    pushRoutes();
    return kResultOk;
}
tresult Controller::getParameterInfo(int32 id,ParameterInfo& p) {
    if(id>=count && id<count+hiddenCount) {
        int index=id-count,channel=index%channelCount;char name[40];
        constexpr const char* kinds[]={"Channel Pressure","Pitch Bend","Sustain"};
        if(index>=3*channelCount)std::snprintf(name,sizeof(name),"MIDI CC %d",index-3*channelCount);
        else std::snprintf(name,sizeof(name),"%s %d",kinds[index/channelCount],channel+1);
        p={};p.id=pressureBase+index;utf16(p.title,name);utf16(p.shortTitle,name);
        p.defaultNormalizedValue=isBendInput(p.id)?0.5:0;
        p.flags=ParameterInfo::kIsHidden;return kResultOk;
    }
    if(id<0 || id>=count)return kInvalidArgument;
    p={};auto s=spec(id);char title[80]{};
    if(ownerGroup(id)>=0)std::snprintf(title,sizeof(title),"Gruppe %d - %s",1+ownerGroup(id),s.title);
    else std::snprintf(title,sizeof(title),"%s",s.title);
    p.id=id;utf16(p.title,title);utf16(p.shortTitle,s.title);utf16(p.units,s.unit);
    p.defaultNormalizedValue=defaults()[id];p.stepCount=s.steps;p.flags=ParameterInfo::kCanAutomate;
    return kResultOk;
}
tresult Controller::getParamStringByValue(ParamID id,ParamValue x,String128 out) {
    if(isHiddenInput(id) && out){char b[24];std::snprintf(b,sizeof(b),"%.4f",bounded(x));utf16(out,b);return kResultOk;}
    if(id>=count || !out)return kInvalidArgument;
    char b[80];display(id,x,b,sizeof(b));utf16(out,b);return kResultOk;
}
tresult Controller::getParamValueByString(ParamID id,TChar* str,ParamValue& x) {
    if((id>=count && !isHiddenInput(id)) || !str)return kInvalidArgument;
    // Back to UTF-8, so texts with umlauts compare correctly.
    char b[128]{};int n=0;
    for(int i=0;str[i];++i) {
        unsigned c=unsigned(str[i]);
        int need=c<0x80?1:c<0x800?2:3;
        if(n+need>127)break;
        if(need==1)b[n++]=char(c);
        else if(need==2){b[n++]=char(0xC0|(c>>6));b[n++]=char(0x80|(c&0x3F));}
        else {b[n++]=char(0xE0|(c>>12));b[n++]=char(0x80|((c>>6)&0x3F));b[n++]=char(0x80|(c&0x3F));}
    }
    if(id==PressureTarget) {
        if(!std::strcmp(b,"Wanderung")){x=0;return kResultOk;}
        if(!std::strcmp(b,"Cutoff")){x=1;return kResultOk;}
    }
    if(id==BendTarget) {
        if(!std::strncmp(b,"Ton",3)){x=0;return kResultOk;}
        if(!std::strcmp(b,"Sweep")){x=1;return kResultOk;}
    }
    if(id==Cutoff && !std::strcmp(b,"Offen")){x=1;return kResultOk;}
    if(isWave(id)) {
        for(int i=0;i<4;++i)if(std::strcmp(waves[i],b)==0){x=normalized(id,i);return kResultOk;}
        if(!std::strcmp(b,"Saegezahn")){x=normalized(id,2);return kResultOk;} // spelling up to 1.7.0
    }
    bool major=id==Sweep && std::strncmp(b,"Dur ",4)==0;
    bool minor=id==Sweep && std::strncmp(b,"Moll ",5)==0;
    if(id==Sweep && std::strcmp(b,"Grundton")==0){x=center;return kResultOk;}
    char* start=b+(major?4:minor?5:0);char* end=nullptr;
    double v=std::strtod(start,&end);if(start==end || !std::isfinite(v))return kResultFalse;
    x=isHiddenInput(id)?bounded(v):normalized(id,major?-v:v);return kResultOk;
}
tresult Controller::setParamNormalized(ParamID id,ParamValue x) {
    if(isHiddenInput(id) && std::isfinite(x)){hiddenInputs[id-pressureBase]=bounded(x);return kResultOk;}
    if(id>=count || !std::isfinite(x))return kInvalidArgument;
    values[id]=spec(id).steps?normalized(id,plain(id,x)):bounded(x);++revision;return kResultOk;
}
tresult Controller::setComponentHandler(IComponentHandler* h) {
    if(h)h->addRef();
    if(handler)handler->release();
    handler=h;return kResultOk;
}
void Controller::edit(int id,double x) {
    setParamNormalized(id,x);
    if(handler)handler->performEdit(id,values[id]);
}
int Controller::assigned(int id) const {
    for(int c=0;c<128;++c)if(mapping[c]==id)return c;
    return -1;
}
void Controller::assign(int id,int cc) {
    if(id<0 || id>=count || cc>=128 || cc< -1)return;
    for(auto& entry:mapping)if(entry==id)entry=-1;
    if(cc>=0)mapping[cc]=int16(id);
    learning=-1;++revision;
    pushRoutes();
    if(handler) {
        IComponentHandler2* h=nullptr;
        if(handler->queryInterface(IComponentHandler2_iid,(void**)&h)==kResultOk && h) {
            h->setDirty(true);h->release();
        }
    }
}
tresult Controller::getMidiControllerAssignment(int32 bus,int16 ch,CtrlNumber cc,ParamID& id) {
    if(bus || ch<0 || ch>=channelCount)return kResultFalse;
    if(cc==kAfterTouch){id=pressureBase+ch;return kResultOk;}
    if(cc==kPitchBend){id=bendBase+ch;return kResultOk;}
    // Fixed for the host. Whether CC 64 sustains or drives an assigned
    // parameter, and where any other CC goes, is decided in the processor.
    if(cc==kCtrlSustainOnOff){id=sustainBase+ch;return kResultOk;}
    if(cc>=0 && cc<128){id=ccBase+ParamID(cc);return kResultOk;}
    return kResultFalse;
}
tresult Controller::onLiveMIDIControllerInput(int32 bus,int16 ch,CtrlNumber cc) {
    if(bus || ch<0 || ch>=channelCount || cc<0 || cc>=kCountCtrlNumber)return kResultFalse;
    midi={cc==kPitchBend?7:cc==kAfterTouch?8:6,ch,cc<128?int(cc):0,0};++midiRevision;
    if(learning<0)return kResultFalse;
    if(cc==kPitchBend){learnBend();return kResultOk;}
    if(cc==kAfterTouch){learnNotice=2;++revision;return kResultOk;}
    learnNotice=0;assign(learning,cc);return kResultOk;
}
IPlugView* Controller::createView(FIDString name) {
    return name && !std::strcmp(name,ViewType::kEditor)?makeView(this):nullptr;
}
}
