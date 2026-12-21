#pragma once

#include "domains/charge_readback.hpp"
#include "domains/empire_reform_receipt.hpp"
#include "domains/species_scope.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ai_player::empire_reforms {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using Json=nlohmann::json;

// Only full references and primitive facts leave this process. All pointers in
// a witness are for same-session identity checks, never remote dereferencing.
struct Target {
    Id colony{UINT32_MAX};
    std::uint64_t source{},destination{};
    bool operator==(const Target&) const=default;
};
struct Witness {
    Ptr world{},actor{},instance{};
    std::uint64_t ticket{};
    Id country{UINT32_MAX},source{UINT32_MAX},destination{UINT32_MAX},project{UINT32_MAX};
    Json before;
    charge::Snapshot funds;
    std::vector<Target> targets;
    bool uplifting{};
};

bool UpliftProject(Ptr image,Ptr actor,Id country,Ptr instance,Id project,Json& out);
namespace uplift {
bool Profile(Ptr image)noexcept;
bool Prepare(Ptr image,Id c,const Json& args,Ptr& command,Json& info);
bool Decode(Ptr image,Id c,Ptr command,Json& args);
bool Capture(Ptr image,Id c,const Json& args,Witness& state);
bool Result(Ptr image,Id c,const Json& args,Witness& state,Json& out);
Json Quote(Ptr image,Ptr actor,Id c,Id species,bool enabled);
}

namespace government {
bool Prepare(Ptr,Id,const Json&,Ptr&,Json&,Json&);
bool Decode(Ptr,Id,Ptr,Json&);
bool Capture(Ptr,Id,const Json&,Witness&);
bool Result(Ptr,Id,const Json&,const Witness&,Json&);
}
namespace species {
bool Prepare(Ptr,Id,const Json&,Ptr&,Json&,Json&);
bool Decode(Ptr,Id,Ptr,Json&);
bool Capture(Ptr,Id,const Json&,Witness&);
bool Result(Ptr,Id,const Json&,Witness&,Json&);
}

// Prepare returns ownership of exactly one checked factory command to the
// Host's existing native dispatch. Neither side invokes a SP executor here.
inline bool Prepare(Ptr image,Id c,const Json& request,Ptr& command,Json& canonical,Json& output){
    const auto kind=Kind(request.value("action",""));
    if(!kind||command)return false;
    return *kind==Government?government::Prepare(image,c,request,command,canonical,output):
        species::Prepare(image,c,request,command,canonical,output);
}
inline bool Decode(Ptr image,Id c,Ptr command,Json& canonical){
    if(!image||!command)return false;
    return engine::Pointer(command)==image+sdk::cmd::change_government::kVtableRva?
        government::Decode(image,c,command,canonical):species::Decode(image,c,command,canonical);
}
inline bool Capture(Ptr image,Id c,const Json& canonical,Witness& state){
    const auto kind=Kind(canonical.value("action",""));
    if(!kind)return false;
    state={};
    state.world=engine::Pointer(image+sdk::glob::g_CurrentGameState);
    state.actor=engine::Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,c);
    state.country=c;
    if(!state.world||!authority::Actor(image,c,state.actor))return false;
    return *kind==Government?government::Capture(image,c,canonical,state):species::Capture(image,c,canonical,state);
}
inline bool Result(Ptr image,Id c,const Json& canonical,Witness& state,Json& effect){
    const auto kind=Kind(canonical.value("action",""));
    if(!kind||state.country!=c||!state.world||state.world!=engine::Pointer(image+sdk::glob::g_CurrentGameState)||
       !authority::Actor(image,c,state.actor))return false;
    return *kind==Government?government::Result(image,c,canonical,state,effect):
        species::Result(image,c,canonical,state,effect);
}
Json Follow(Ptr image,const Witness& state);
bool Terminal(const Witness& state,const Json& observation);
// Called only for an already registered, exact native completion. After the
// call returns, instance is an identity token and must never be dereferenced.
void SampleConversion(Ptr image,Ptr actor,Ptr instance,std::uint64_t ticket,bool after) noexcept;

class Watch {
public:
    bool CanTrack(Id country,std::uint64_t scope,std::string_view operation)const;
    void Track(Witness&& state,std::uint64_t scope,std::string_view operation);
    Json Read(Ptr image,Id country,std::uint64_t scope,std::string_view operation)const;
    void Sample(Ptr image,Id country,std::uint64_t scope,std::string_view date,Json& events);
    void Clear(){entries.clear();}
private:
    struct Entry {
        Witness state;
        std::uint64_t scope{};
        std::string operation,phase;
        Id hours{UINT32_MAX};
        Json last;
    };
    std::vector<Entry> entries;
};
} // namespace ai_player::empire_reforms
