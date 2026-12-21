#pragma once
#include "domains/designs.hpp"
#include "sdk/access.hpp"

namespace ai_player::design_revision {
using Id=std::uint32_t;
using Ptr=std::uintptr_t;
using engine::Pointer;
using engine::Read;
using engine::Resolve;
namespace rt=sdk::rt;
namespace db=sdk::db;
namespace ent=sdk::ent;

struct NativeYard {
    Ptr base;
    bool operator()(Ptr station,Id& queue) const noexcept {
        // 8B3338..8B3346 selects a ship's build queue or the station's own queue.
        const auto fn=base+sdk::fn::CStarbase_GetShipsBuildQueueRef;
        if (Pointer(fn)!=0x74894808245C8948ULL) return false;
        __try {return reinterpret_cast<Id*(*)(Ptr,Id*)>(fn)(station,&queue)==&queue;}
        __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
    }
};
enum class YardState { clear, busy, unknown };
template<class GetYard>
YardState Yards(Ptr base,Id country,GetYard get) {
    const auto table=engine::OpenReferenceTable(base,db::CStarbase);
    if (!table.slots || !table.capacity || table.capacity>65536) return YardState::unknown;
    for (Id i=0;i<table.capacity;++i) {
        Ptr station{};
        if (!Read(table.slots+i*rt::TPdxRefDatabase_slot_size+rt::TPdxRefDatabase_slot_object,station))
            return YardState::unknown;
        if (!station) continue;
        Id ref{},queue{},owner{},count{};
        if (!Read(station+rt::CStarbase_id,ref) || (ref&rt::TPdxRef_index_mask)!=i ||
            Resolve(base,db::CStarbase,rt::CStarbase_id,ref)!=station || !get(station,queue)) return YardState::unknown;
        if (queue==engine::InvalidId) continue;
        const auto object=Resolve(base,db::CConstructionQueue,rt::CConstructionQueue_id,queue);
        if (!object || !Read(object+ent::CConstructionQueue::owner,owner)) return YardState::unknown;
        if (owner!=country) continue;
        if (!Read(object+ent::CConstructionQueue::items+rt::CPdxArray_count,count) || count>65536)
            return YardState::unknown;
        // No need to infer whether an unfamiliar buildable uses this design.
        if (count) return YardState::busy;
    }
    const auto again=engine::OpenReferenceTable(base,db::CStarbase);
    return again.slots==table.slots && again.capacity==table.capacity ? YardState::clear : YardState::unknown;
}
inline const char* Check(Ptr base,Id country,Id source,std::string_view version) {
    if (!designs::MatchesVersion(base,country,source,version)) return "design_version_changed_or_expired";
    const auto state=Yards(base,country,NativeYard{base});
    if (state==YardState::busy) return "owned_shipyard_busy";
    if (state!=YardState::clear) return "shipyard_readback_incomplete";
    return nullptr;
}
} // namespace ai_player::design_revision
