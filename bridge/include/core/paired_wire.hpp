#pragma once
#include "core/native_session.hpp"
#include "core/game_profile.hpp"
#include "core/p0_action_profiles.hpp"

// Wire validation only. The Steam sender, game roster, independent AI and
// native epoch must still be verified by the caller before binding a round.
namespace ai_player::m56::paired_wire {
using U=std::uint64_t;
using Id=std::uint32_t;
struct Hello {
    std::string peer;
    bool echo;
};
inline J hello(const session::Frame& frame,const std::string& nonce,const std::string& partner){
    return {{"hello",Build},{"from",nonce},{"to",partner},{"members",frame.members},{"host",frame.host}};
}
inline std::optional<Hello> readHello(const J& body,const session::Frame& f,const std::string& nonce,
        const std::string& partner,bool nativeRoute,bool bound,bool fresh) try {
    if(!f.identified()||!body.is_object()||body.size()!=5||body.at("hello")!=Build||body.at("members")!=f.members||
       body.at("host")!=!f.host||!body.at("from").is_string())return {};
    const auto& peer=body.at("from").get_ref<const std::string&>();
    if(peer.size()!=32||peer==nonce||peer.find_first_not_of("0123456789abcdef")!=std::string::npos)return {};
    const bool echo=body.at("to")==nonce;
    if(!echo&&(!nativeRoute||body.at("to")!=""))return {};
    if(peer!=partner&&(!nativeRoute||bound||(!echo&&fresh)))return {};
    return Hello{peer,echo};
}catch(const J::exception&){return {};}

inline J envelope(const session::Frame& frame,const std::string& nonce,const std::string& partner,
                  const std::array<Id,3>& actors,const J& packet,J receipts,bool oos){
    return {{"build",Build},{"from",nonce},{"to",partner},{"host",frame.host},{"members",frame.members},
        {"ids",actors},{"c",actors[2]},{"frame",packet},{"receipts",std::move(receipts)},{"oos_alert",oos}};
}
inline bool addressed(const J& envelope,const session::Frame& frame,const std::string& nonce,
                      const std::string& partner,const std::string& run) try {
    if(partner.empty()||run.empty()||!envelope.is_object()||envelope.size()!=10||!envelope.at("oos_alert").is_boolean()||
        !envelope.at("receipts").is_array()||envelope.at("receipts").size()>4||envelope.value("build","")!=Build||
        envelope.at("from")!=partner||envelope.at("to")!=nonce||envelope.at("host")!=!frame.host||
        envelope.at("members")!=frame.members||!envelope.at("c").is_number_unsigned()||
        envelope.at("c")>=UINT32_MAX||!envelope.contains("frame")||!envelope.contains("ids"))return false;
    return frame.identified();
}catch(const J::exception&){return false;}

// Reject malformed transport data before advancing the monotonic heartbeat.
// The P0 round still verifies the reciprocal beat, native turns and transitions.
inline bool controlShape(const J& packet,const std::array<Id,3>& actors,
                         const session::Frame& frame,const std::string& run) try {
    auto number=[](const J& v,U top=UINT32_MAX){return v.is_number_unsigned()&&v.get<U>()<=top;};
    auto tuple=[&](const J& row,std::size_t width){
        if(!row.is_array()||row.size()!=width)return false;
        for(const auto& word:row)if(!number(word))return false;
        return true;
    };
    // HELLO and its envelope identify the sorted pair. The native P0
    // frame instead uses [A, B] (Host, Peer), like rosterFor and p0Frame.
    // Reconstruct that order rather than assuming Host has the lower key.
    if(!frame.identified())return false;
    auto byRole=frame.members;
    if(byRole[frame.host?0:1]!=frame.local)std::swap(byRole[0],byRole[1]);
    if(!packet.is_object()||packet.at("run")!=run||packet.at("host")!=!frame.host||
       packet.at("members")!=byRole||packet.at("ids")!=actors||
       !tuple(packet.at("members"),2)||!tuple(packet.at("ids"),3)||
       packet.at("build")!=Build||packet.at("profile")!=game_profile::kProfile||
       !packet.at("turns").is_array()||packet.at("turns").size()>12||
       !packet.at("events").is_array()||packet.at("events").size()>32||
       !packet.at("site_choices").is_boolean()||!missions::ActionProfiles::valid(packet)||
       !packet.at("seal").is_boolean()||!packet.at("interceptions").is_object()||
       !packet.at("beat").is_number_unsigned()||!packet.at("beat").get<U>()||
       !packet.at("epoch").is_number_unsigned()||!packet.at("epoch").get<U>()||
       !packet.at("echo_beat").is_number_unsigned()||!token(packet.at("boot"))||
       !number(packet.at("hooks"),7)||!number(packet.at("adapters"))||
       !number(packet.at("version"),UINT32_MAX-1)||!number(packet.at("mask"),7))return false;
    for(const auto* keyName:{"hold","release","echo"})
        if(packet.at(keyName)!=""&&!token(packet.at(keyName)))return false;
    for(const auto& turn:packet.at("turns"))if(!tuple(turn,11))return false;
    const auto& b=packet.at("boundary");
    if(!b.is_object()||!number(b.at("phase"),6)||!b.at("revoked").is_boolean()||!b.contains("witness"))return false;
    for(const auto* field:{"effective_turn","release_turn","applied_turn","released_turn","tail_turn"})
        if(!number(b.at(field),INT32_MAX))return false;
    const auto mask=packet.at("mask").get<unsigned>(),phase=b.at("phase").get<unsigned>();
    if(!phase)return b.at("scope")=="domains"&&mask<=3&&b.at("tail_turn")==0;
    if(b.at("scope")!="full_strategy"||(mask!=0&&mask!=7)||
       (mask==7&&b.at("applied_turn")!=b.at("effective_turn")))return false;
    if(phase==5){
        const auto& witness=b.at("witness");
        const auto& end=b.at("released_turn")!=0?b.at("released_turn"):b.at("applied_turn");
        if(!tuple(witness,11)||!end.get<U>()||witness[10]!=end)return false;
    }
    return b.at("tail_turn")==0||(phase==5&&b.at("released_turn")!=0&&
        b.at("released_turn")==b.at("release_turn")&&b.at("tail_turn").get<U>()>=b.at("released_turn").get<U>()+2);
}catch(const J::exception&){return false;}

inline J compact(const J& p){
    J result=J::object();
    for(auto k:{"build","run","host","epoch","members","ids","boot","beat","echo","echo_beat",
                "version","hold","release","mask","boundary","seal","site_choices","action_profiles"})result[k]=p.at(k);
    return result;
}
inline bool pairedProof(const J& snap,const session::Frame& frame,const std::string& run,
                        const std::array<Id,3>& boundActors,Id selected) try {
    if(!yes(snap,"release_confirmed"))return false;
    const auto& a=snap.at("local");const auto& b=snap.at("remote");
    if(!a.is_object()||!b.is_object()||a.at("host")!=frame.host||b.at("host")!=!frame.host||
       a.at("build")!=Build||a.at("run")!=run||a.at("epoch")!=frame.epoch||
       a.at("ids")!=boundActors||a.at("ids").at(2)!=selected||a.at("version")!=snap.at("control_version")||
       a.at("mask")!=0||!token(a.at("hold"))||!token(a.at("release"))||a.at("hold")==a.at("release")||
       a.at("boot")!=b.at("echo")||b.at("boot")!=a.at("echo"))return false;
    auto keys=a.at("members").get<std::array<Id,2>>();
    std::sort(keys.begin(),keys.end());
    if(keys!=frame.members||snap.at("world_id")!=run+"."+std::to_string(frame.epoch)||
       !a.at("echo_beat").is_number_unsigned()||!b.at("echo_beat").is_number_unsigned()||
        a.at("echo_beat")==0||b.at("echo_beat")==0||!b.at("epoch").is_number_unsigned()||b.at("epoch")==0||
        !snap.at("control_version").get<unsigned>()||snap.at("control_version").get<unsigned>()%2)return false;
    for(auto k:{"run","build","members","ids","version","mask","hold","release"})
        if(a.at(k)!=b.at(k))return false;
    const auto& l=a.at("boundary");const auto& r=b.at("boundary");
    for(auto k:{"scope","phase","effective_turn","applied_turn","release_turn","released_turn","witness"})
        if(l.at(k)!=r.at(k))return false;
    return l.at("scope")=="full_strategy"&&l.at("phase")==5&&
        l.at("applied_turn")>0&&l.at("applied_turn")==l.at("effective_turn")&&l.at("released_turn")==l.at("release_turn")&&
        l.at("released_turn")>l.at("applied_turn")&&l.at("witness").size()==11&&
        l.at("witness").at(10)==l.at("released_turn");
} catch(const J::exception&){return false;}
inline J releaseReceipt(const J& a){
    return {{"run",a.at("run")},{"version",a.at("version")},{"hold",a.at("hold")},{"release",a.at("release")},
               {"country_id",a.at("ids").at(2)},{"step",a.at("boundary").at("released_turn")},{"mask",0}};
}
} // namespace ai_player::m56::paired_wire
