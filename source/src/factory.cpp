// SPDX-License-Identifier: GPL-3.0-or-later
// Schwarmwerk - Copyright (C) 2026 Feine Flammen <https://feineflammen.de>
#include "interfaces.hpp"
namespace swarm {
class Factory final:public IPluginFactory3,public Storage {
public:
    SWARM_REFS
    tresult PLUGIN_API queryInterface(const TUID iid,void** obj) override {
        if(!obj)return kInvalidArgument;
        SWARM_IFACE(FUnknown_iid,IPluginFactory3)
        SWARM_IFACE(IPluginFactory_iid,IPluginFactory3)
        SWARM_IFACE(IPluginFactory2_iid,IPluginFactory3)
        SWARM_IFACE(IPluginFactory3_iid,IPluginFactory3)
        *obj=nullptr;return kNoInterface;
    }
    tresult PLUGIN_API getFactoryInfo(PFactoryInfo* p) override {
        if(!p)return kInvalidArgument;
        *p=PFactoryInfo("Feine Flammen","https://feineflammen.de","apps@feineflammen.de",PFactoryInfo::kUnicode);return kResultOk;
    }
    int32 PLUGIN_API countClasses() override{return 2;}
    tresult PLUGIN_API getClassInfo(int32 i,PClassInfo* out) override {
        PClassInfo2 c;
        if(!out || getClassInfo2(i,&c)!=kResultOk)return kInvalidArgument;
        *out=PClassInfo(c.cid,c.cardinality,c.category,c.name);return kResultOk;
    }
    tresult PLUGIN_API getClassInfo2(int32 i,PClassInfo2* out) override {
        if(!out || i<0 || i>1)return kInvalidArgument;
        *out=PClassInfo2(i?controllerId:processorId,PClassInfo::kManyInstances,
            i?kVstComponentControllerClass:kVstAudioEffectClass,i?"Schwarmwerk Controller":"Schwarmwerk",
            0,i?"":"Instrument|Synth","Feine Flammen","1.7.0",kVstVersionString);return kResultOk;
    }
    tresult PLUGIN_API getClassInfoUnicode(int32 i,PClassInfoW* out) override {
        PClassInfo2 c;if(!out || getClassInfo2(i,&c)!=kResultOk)return kInvalidArgument;
        out->fromAscii(c);return kResultOk;
    }
    tresult PLUGIN_API setHostContext(FUnknown*) override{return kResultOk;}
    tresult PLUGIN_API createInstance(FIDString cid,FIDString iid,void** obj) override {
        if(!obj || !cid || !iid)return kInvalidArgument;
        *obj=nullptr;FUnknown* p=nullptr;
        if(!std::memcmp(cid,processorId,16))p=newProcessor();
        else if(!std::memcmp(cid,controllerId,16))p=newController();
        else return kNoInterface;
        if(!p)return kOutOfMemory;
        auto result=p->queryInterface(iid,obj);p->release();return result;
    }
};
}
// One factory per module. The host owns one reference per call.
extern "C" SMTG_EXPORT_SYMBOL Steinberg::IPluginFactory* PLUGIN_API GetPluginFactory() {
    static swarm::Factory* factory=new swarm::Factory; // keeps its first reference until unload
    factory->addRef();return factory;
}
#ifdef _WIN32
namespace swarm { void releaseWindowClass(); }
extern "C" SMTG_EXPORT_SYMBOL bool InitDll(){return true;}
extern "C" SMTG_EXPORT_SYMBOL bool ExitDll(){swarm::releaseWindowClass();return true;}
#else
extern "C" SMTG_EXPORT_SYMBOL bool ModuleEntry(void*){return true;}
extern "C" SMTG_EXPORT_SYMBOL bool ModuleExit(){return true;}
#endif
