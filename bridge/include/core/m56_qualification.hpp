#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace ai_player::m56 {
// A per-run observational grant. It cannot attest a shared save, submit a
// command, or transfer control. A new connection alone is not a new world.
struct ReadScope {
    std::uint64_t generation{},epoch{};
    std::string session;
    std::array<std::uint32_t,3> countries{};
    std::array<std::uint32_t,2> members{};
    std::uint32_t local{UINT32_MAX};
    bool host{};
    bool operator==(const ReadScope&) const=default;
};
struct Eligibility {
    enum class Phase { preparing, qualified, active, revoked };
    Phase phase=Phase::preparing;
    ReadScope bound;
    std::string reason="awaiting_world";
    std::uint64_t revokedAt{},revokedGeneration{};
    bool revoked() const {return phase==Phase::revoked;}
    bool active() const {return phase==Phase::active;}
    const char* name() const {
        switch(phase){
        case Phase::qualified:return "qualified";
        case Phase::active:return "active";
        case Phase::revoked:return "revoked";
        default:return "preparing";
        }
    }
    bool revoke(std::string_view why,std::uint64_t generation,std::uint64_t now){
        if(revoked())return false;
        reason=why;revokedAt=now;revokedGeneration=generation;phase=Phase::revoked;
        return true;
    }
    bool evaluate(const ReadScope& s,bool controllers,bool roster,bool native,bool role,std::uint64_t now){
        if(revoked())return false;
        const bool membersValid=s.members[0]!=s.members[1]&&s.members[0]!=UINT32_MAX&&s.members[1]!=UINT32_MAX;
        const auto [a,b,c]=s.countries;
        const bool actorsDistinct=a!=UINT32_MAX&&b!=UINT32_MAX&&a!=b&&a!=c&&b!=c;
        const char* why=!s.generation||s.session.empty()?"awaiting_world":
            !controllers||!actorsDistinct?"controllers_not_ready":!roster||!membersValid?"roster_not_ready":
            !native||!s.epoch?"native_session_unverified":
            !role||s.local!=s.members[s.host?0:1]?"native_role_mismatch":
            s.countries[2]==UINT32_MAX?"invalid_target":nullptr;
        if(active()){
            if(s.generation!=bound.generation||s.session!=bound.session)return revoke("world_changed",s.generation,now);
            if(!controllers||s.countries!=bound.countries)return revoke("controllers_changed",s.generation,now);
            if(!roster||s.members!=bound.members)return revoke("roster_changed",s.generation,now);
            if(why||s!=bound)return revoke("native_session_changed",s.generation,now);
            return false;
        }
        if(why){
            bool changed=reason!=why;
            phase=Phase::preparing;reason=why;return changed;
        }
        bound=s;phase=Phase::qualified;reason="local_checks_passed";
        return true;
    }
    void activate(){
        if(phase==Phase::qualified){phase=Phase::active;reason="local_observation_only";}
    }
    bool allows(const ReadScope& s) const {return active()&&bound.host&&bound==s;}
};
// Project transitions and the first sample of a new simulation hour.
// Repeated samples during a persistent revocation do not expand the window.
struct TickProjection {
    std::uint64_t hours{};
    bool valid{},members{};
    std::array<std::uint32_t,2> keys{};
    bool observe(std::uint64_t h,bool current,std::array<std::uint32_t,2> ids){
        bool emit=!valid||hours!=h||members!=current||(current&&ids!=keys);
        hours=h;valid=true;members=current;keys=ids;
        return emit;
    }
};
}
