// SPDX-License-Identifier: GPL-3.0-or-later
// Schwarmwerk - Copyright (C) 2026 Feine Flammen <https://feineflammen.de>
#pragma once
#include "pluginterfaces/vst/ivsthostapplication.h"
#include <array>
#include <cstdint>
#include <cstring>

namespace swarm {
using Lights=std::array<uint8_t,1024>;
// The direct interface is optional. Hosts with a connection proxy use ordinary
// VST messages containing bytes, so instances never pass pointers in messages.
// The interface ID changes whenever the methods change (1.4.1, 1.5.0).
DECLARE_UID(lightReaderId,0x02331BB0,0x65E94E34,0x9AFB662B,0x0A545EA1)
struct LightReader:Steinberg::FUnknown {
    virtual Steinberg::tresult PLUGIN_API readLights(Lights& frame)=0;
    // Last MIDI input seen by the processor, packed (see Processor::seen).
    virtual Steinberg::uint64 PLUGIN_API readMidi()=0;
    // Sweep that is sounding right now (-1 major ... +1 minor), including glide and bend.
    virtual double PLUGIN_API readSweep()=0;
    // CC number -> parameter ID, 128 entries, -1 = free.
    virtual void PLUGIN_API setRoutes(const Steinberg::int16* routes)=0;
};
class MeterLink {
    using Host=Steinberg::Vst::IHostApplication;
    using Point=Steinberg::Vst::IConnectionPoint;
    using Message=Steinberg::Vst::IMessage;
    Host* host=nullptr;
    Point* peer=nullptr;
public:
    ~MeterLink(){close();}
    void open(Steinberg::FUnknown* context) {
        if(context)context->queryInterface(Steinberg::Vst::IHostApplication_iid,(void**)&host);
    }
    void close() {
        if(peer){peer->release();peer=nullptr;}
        if(host){host->release();host=nullptr;}
    }
    Steinberg::tresult connect(Point* p) {
        if(!p || peer)return Steinberg::kResultFalse;
        p->addRef();peer=p;return Steinberg::kResultOk;
    }
    Steinberg::tresult disconnect(Point* p) {
        if(!p || p!=peer)return Steinberg::kResultFalse;
        peer=nullptr;p->release();return Steinberg::kResultOk;
    }
    void send(const char* name,const Lights* frame=nullptr,Steinberg::uint64 midi=0,double sweep=0,
              const void* blob=nullptr,Steinberg::uint32 blobSize=0) {
        if(!host || !peer)return;
        Message* m=nullptr;Steinberg::TUID id;
        std::memcpy(id,Steinberg::Vst::IMessage_iid,16);
        if(host->createInstance(id,id,(void**)&m)!=Steinberg::kResultOk || !m)return;
        m->setMessageID(name);
        auto* a=m->getAttributes();
        bool ok=true;
        if(frame)ok=a && a->setBinary("led",frame->data(),frame->size())==Steinberg::kResultOk;
        if(ok && blob)ok=a && a->setBinary("data",blob,blobSize)==Steinberg::kResultOk;
        if(ok) {
            if(frame && a){a->setInt("midi",Steinberg::int64(midi));a->setFloat("sweep",sweep);}
            peer->notify(m);
        }
        m->release();
    }
};
}
