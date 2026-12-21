#include "core/p0_effects.hpp"
#include "domains/diplomatic_inbox.hpp"
#include "domains/war_actions.hpp"
#include "domains/diplomatic_terms.hpp"
#include "domains/diplomatic_federation.hpp"
#include "domains/diplomatic_membership.hpp"
#include "domains/diplomatic_agreements.hpp"
#include "domains/diplomacy_read.hpp"
#include "domains/wars.hpp"
#include <charconv>
#include <optional>
#include <vector>

namespace ai_player::diplomatic_inbox {
namespace {
using engine::InvalidId;
using engine::Pointer;
using engine::Resolve;
namespace cmd = sdk::cmd::diplo_action_respond_command;
namespace action = sdk::ent::CDiplomaticAction;
namespace rt = sdk::rt;
namespace glob = sdk::glob;
constexpr Address Check=0xAFFDA0, Execute=0xAFFC60, Destroy=0x1CAF90;
constexpr Address PeaceTable=0x25AAB20, TermsTable=0x25AACC8;
constexpr Address InboxData=0x1DD0, InboxCount=0x1DDC;
constexpr Id Limit=256;
static_assert(cmd::kSize==0x30 && cmd::id==0x20 && cmd::accept==0x28);

template<class T> bool Is(Address at,T expected) noexcept {
    T actual{};
    return engine::Read(at,actual) && actual==expected;
}

bool Branch(Address base,Address source,Address dest,std::uint8_t op=0xe8) noexcept {
    std::int32_t displacement{};
    return Is(base+source,op) && engine::Read(base+source+1,displacement) &&
        static_cast<std::int64_t>(source+5)+displacement==static_cast<std::int64_t>(dest);
}

struct Frame {
    Address base,state,idler,country;
    Id owner;
    DWORD thread;
    bool paired{};
    Frame(Address image,Id id) noexcept : base(image), state(Pointer(base+glob::g_CurrentGameState)),
        idler(Pointer(base+glob::g_CurrentInGameIdler)),country(diplomacy::relations::Country(base,id)),
        owner(id),thread(GetCurrentThreadId()) {}
    bool Safe() const noexcept {
        return base && country && state && idler && owner!=InvalidId && thread==GetCurrentThreadId() &&
            state==Pointer(base+glob::g_CurrentGameState) && idler==Pointer(base+glob::g_CurrentInGameIdler) &&
            Is(base+glob::s_pLoadGameProgress,Address{}) && Is(idler+rt::CGameIdler_is_multiplayer,std::uint8_t(paired)) &&
            Is(idler+rt::CInGameIdler_busy,std::uint8_t{}) && diplomacy::relations::Country(base,owner)==country &&
            Is(country+0x361C,Id{}); // 7D0638/7D065A, active human count must be readable and zero.
    }
};

// AFFDFE..AFFE49 and 7D0379..7D03AC search this exact list. Do not
// enumerate CCountry::proposed_actions (+1E00), the outgoing vote collection.
struct List {
    Address data{};
    Id count{};
    bool Open(const Frame& f) noexcept {
        return f.Safe() && engine::Read(f.country+InboxCount,count) && count<=Limit &&
            engine::Read(f.country+InboxData,data) && (!count || data);
    }
    Address At(Id i) const noexcept { return i<count ? Pointer(data+i*0x10+8) : 0; }
    bool Stable(const Frame& f) const noexcept {
        return f.Safe() && Is(f.country+InboxData,data) && Is(f.country+InboxCount,count);
    }
    // The native command scans the entire list without null checks.
    bool Unique(const Frame& f,std::uint64_t id,Address expected) const noexcept {
        bool found=false;
        if (!Stable(f)) return false;
        for (Id i=0;i<count;++i) {
            const auto current=At(i);
            std::uint64_t key{};
            if (!current || !engine::Read(current+action::id,key)) return false;
            if (key!=id) continue;
            if (found || current!=expected) return false;
            found=true;
        }
        return found && Stable(f);
    }
};

bool Definition(Address base,Address type) noexcept {
    const auto db=Pointer(base+glob::TGameDatabase_CDiplomaticActionTypeDatabase_pInstance);
    const auto items=db ? Pointer(db+rt::TGameDatabase_items) : 0;
    Id n{};
    if (!type || !items || !engine::Read(db+rt::TGameDatabase_count,n) || n>4096) return false;
    for (Id i=0;i<n;++i) if (Pointer(items+i*8)==type)
        return Is(db+rt::TGameDatabase_count,n) && Is(db+rt::TGameDatabase_items,items);
    return false;
}

// This is the recipient's own war list. Do not follow arbitrary offer IDs
// into the global CWar database without checking our side and the sender.
bool Opponents(const Frame& f,Id war_id,Id actor_id) noexcept {
    using namespace wars::detail;
    Array list;
    if (!list.read(f.country+active,maxWars)) return false;
    bool found=false;
    for (Id i=0;i<list.count;++i) {
        if (!Is(list.data+i*4,war_id)) continue;
        if (found) return false;
        found=true;
    }
    if (!found || !list.unchanged(f.country+active)) return false;
    const auto war=Resolve(f.base,sdk::db::CWar,rt::CWar_id,war_id);
    if (!war || !Is(war+CWar::end,std::uint8_t{})) return false;
    int ours=0, theirs=0;
    for (const auto offset : {CWar::attackers,CWar::defenders}) {
        Array members;
        if (!members.read(war+offset,maxParticipants)) return false;
        const int side=offset==CWar::attackers ? 1 : 2;
        for (Id i=0;i<members.count;++i) {
            Id part{};
            if (!engine::Read(members.data+i*0x18+SWarParticipant::country,part)) return false;
            if (part==f.owner) { if (ours) return false; ours=side; }
            if (part==actor_id) { if (theirs) return false; theirs=side; }
        }
        if (!members.unchanged(war+offset)) return false;
    }
    return ours && theirs && ours!=theirs && list.unchanged(f.country+active) &&
        Resolve(f.base,sdk::db::CWar,rt::CWar_id,war_id)==war && Is(war+CWar::end,std::uint8_t{});
}

// A510DA maps state 1 to token 2ED5 (propose). 2/3 are already final.
// AFFC6F resolves the low 32 bits of the 64-bit ID as the responder.
struct Offer {
    Address object{},table{},definition{};
    Id actor{InvalidId},timeout{},war{InvalidId},terms{InvalidId};
    std::uint64_t id{};
    std::uint8_t voting{};
    std::string key;
    Json trade=nullptr;
    Json federation=nullptr;
    Json contract=nullptr;

    bool Peace() const noexcept { return war!=InvalidId; }
    bool Stable(const Frame& f,const List& list) const noexcept {
        if (!f.Safe() || !object || !id || static_cast<Id>(id)!=f.owner ||
            !list.Unique(f,id,object) || !Is(object,table) || !Is(object+action::id,id) ||
            !Is(object+action::recipient,f.owner) || !Is(object+action::actor,actor) ||
            !Is(object+action::type,Id{1}) || !Is(object+action::waiting_for_vote,voting) ||
            !Is(object+action::timeout,timeout) || !Is(object+0x40,definition) ||
            !Definition(f.base,definition) || !diplomacy::Known(f.base,f.owner,actor)) return false;
        const auto valid=Pointer(table+sdk::vt::CDiplomaticAction_IsPossible*8);
        if (table<f.base+0x2400000 || table>=f.base+0x3000000 ||
            valid<f.base+0x1000 || valid>=f.base+0x2400000) return false;
        if(diplomatic_membership::Forwarded(key)) {
            if(key==diplomatic_federation::InviteKey?table!=f.base+diplomatic_federation::InviteTable:
               diplomatic_membership::BallotKey(f.base,object)!=key)return false;
            if(federation.is_null())return true;
            try {
                Json current;
                return diplomatic_membership::ForwardTerms(f.base,object,actor,f.owner,key,current,true)&&current==federation;
            }catch(...){return false;}
        }
        if(const auto vt=diplomatic_agreements::Table(key)) {
            if(table!=f.base+vt)return false;
            if(contract.is_null())return true;
            try {
                Json current;
                return diplomatic_agreements::Offer(f.base,object,actor,f.owner,key,current)&&current==contract;
            } catch(...) {return false;}
        }
        if (key==diplomatic_terms::TradeKey) {
            if(table!=f.base+diplomatic_terms::TradeTable)return false;
            if(trade.is_null())return true;
            try {
                Json current;
                return diplomatic_terms::Offer(f.base,object,actor,f.owner,current)&&current==trade;
            } catch(...) {return false;}
        }
        if (!Peace()) return table!=f.base+PeaceTable && key!="action_offer_peace"&&table!=f.base+diplomatic_terms::TradeTable;
        return table==f.base+PeaceTable && key=="action_offer_peace" && terms<4 &&
            Is(object+0x50,f.base+TermsTable) && Is(object+0x58,actor) && Is(object+0x5C,f.owner) &&
            Is(object+0x60,war) && Is(object+0x64,terms) && Opponents(f,war,actor);
    }
    bool Open(const Frame& f,const List& list,Id index) {
        object=list.At(index);
        if (!object || !engine::Read(object+action::id,id) || !id || static_cast<Id>(id)!=f.owner ||
            !Is(object+action::recipient,f.owner) || !Is(object+action::type,Id{1}) ||
            !engine::Read(object+action::actor,actor) || !diplomacy::Known(f.base,f.owner,actor) ||
            !engine::Read(object+action::timeout,timeout) || !engine::Read(object+action::waiting_for_vote,voting) ||
            voting>1) return false;
        table=Pointer(object);
        definition=Pointer(object+0x40);
        if (!Definition(f.base,definition)) return false;
        key=engine::DefinitionKey(definition);
        if (key.empty()) return false;
        // AD5E8B..AD5EBC constructs the embedded CPeaceOffer.
        if (table==f.base+PeaceTable && (!engine::Read(object+0x60,war) ||
            !engine::Read(object+0x64,terms) || war==InvalidId)) return false;
        if(key==diplomatic_terms::TradeKey&&!diplomatic_terms::Offer(f.base,object,actor,f.owner,trade))trade=nullptr;
        if(diplomatic_membership::Forwarded(key)&&
           !diplomatic_membership::ForwardTerms(f.base,object,actor,f.owner,key,federation,true))federation=nullptr;
        if(diplomatic_agreements::Table(key)&&
           !diplomatic_agreements::Offer(f.base,object,actor,f.owner,key,contract))contract=nullptr;
        return Stable(f,list);
    }
    Json Row(Id recipient) const {
        Json row{{"proposal_id",std::to_string(id)},{"actor_id",actor},{"recipient_id",recipient},
            {"action_key",key},{"waiting_for_vote",voting!=0},{"can_accept",nullptr},{"can_reject",nullptr},
            {"timeout_hours_raw",timeout},{"terms_complete",false}};
        if (Peace()) {
            // AFD91A..AFD967 tokens 3B20, 3B1E, 3B1F, 3058.
            constexpr const char* labels[]{"status_quo","surrender","demand_surrender","trade_deal"};
            row["war_id"]=war;
            row["peace_status"]=labels[terms];
            row["peace_status_perspective"]="actor";
            row["terms_complete"]=terms<3;
            row["terms_scope"]="native_war_and_peace_status";
        } else if(diplomatic_membership::Forwarded(key)) {
            row["terms_scope"]=diplomatic_membership::Ballot(key)?"federation_membership":"federation_invitation";
            row["federation"]=federation;
            row["terms_complete"]=federation.is_object();
            if(!federation.is_object())row["terms_reason"]="incomplete_federation_invitation";
        } else if(diplomatic_agreements::Table(key)) {
            row["terms_scope"]="subject_agreement";
            row["agreement"]=contract;
            row["terms_complete"]=contract.is_object();
            if(!contract.is_object())row["terms_reason"]="incomplete_native_agreement";
        } else if(key==diplomatic_terms::TradeKey) {
            row["terms_scope"]="bilateral_trade";
            row["trade_perspective"]="actor";
            row["trade"]=trade;
            row["terms_complete"]=trade.is_object();
            if(!trade.is_object())row["terms_reason"]="incomplete_native_trade_terms";
        }
        return row;
    }
};

struct Native {
    Address (*make)();
    bool (*valid)(Address,void*);
    void (*execute)(Address);
    Address (*destroy)(Address,unsigned);
};
Native Functions(Address base) {
    return {reinterpret_cast<decltype(Native::make)>(base+cmd::kFactoryRva),
        reinterpret_cast<decltype(Native::valid)>(base+Check),
        reinterpret_cast<decltype(Native::execute)>(base+Execute),
        reinterpret_cast<decltype(Native::destroy)>(base+Destroy)};
}

enum class Result { Unavailable, Rejected, Valid, Executed, Unknown };
Result Invoke(const Native& api,const Frame& f,const List& list,const Offer& offer,bool accept,bool submit,Address* detach=nullptr) noexcept {
    if (offer.voting || !offer.Stable(f,list) ||
        (accept && diplomatic_membership::Forwarded(offer.key) && !offer.federation.is_object())||
        (accept && offer.key==diplomatic_terms::TradeKey && !offer.trade.is_object())||
        (accept && diplomatic_agreements::Table(offer.key) && !offer.contract.is_object()))return Result::Unavailable;
    Address command{};
    auto result=Result::Unavailable;
    const auto table=f.base+cmd::kVtableRva;
    __try {
        command=api.make();
        if (command && Is(command,table) && Is(command+cmd::id,std::uint64_t{}) &&
            Is(command+cmd::accept,std::uint8_t{})) {
            // The factory allocates this command. Never change a proposal,
            // country array or notification in place.
            *reinterpret_cast<std::uint64_t*>(command+cmd::id)=offer.id;
            *reinterpret_cast<std::uint8_t*>(command+cmd::accept)=accept ? 1 : 0;
            if (!api.valid(command,nullptr)) result=Result::Rejected;
            else if (offer.Stable(f,list) && Is(command,table) && Is(command+cmd::id,offer.id) &&
                     Is(command+cmd::accept,static_cast<std::uint8_t>(accept))) {
                result=Result::Valid;
                if(f.paired&&detach&&!*detach){*detach=command;command=0;}
                else if (submit&&!f.paired) {
                    // A human can take control while the native checker runs.
                    // Keep a final owner/session guard next to the only write.
                    if (!f.Safe()) result=Result::Unavailable;
                    else {
                        result=Result::Unknown;
                        api.execute(command);
                        result=Result::Executed;
                    }
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    __try {
        if (command && Is(command,table)) api.destroy(command,1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        result=result==Result::Executed || result==Result::Unknown ? Result::Unknown : Result::Unavailable;
    }
    return result;
}

bool Departed(const Frame& f,std::uint64_t id) {
    List after;
    if (!after.Open(f)) return false;
    for (Id i=0;i<after.count;++i) {
        const auto action_ptr=after.At(i);
        std::uint64_t current{};
        if (!action_ptr || !engine::Read(action_ptr+action::id,current) || current==id) return false;
    }
    return after.Stable(f);
}

std::string Reply(const Native& api,const Frame& f,Id actor_id,std::string_view proposal_id,bool accept,Json& receipt) {
    std::uint64_t id{};
    if (proposal_id.empty() || proposal_id.size()>20 || proposal_id.front()=='0') return "invalid_request";
    const auto end=proposal_id.data()+proposal_id.size();
    const auto parsed=std::from_chars(proposal_id.data(),end,id);
    if (parsed.ec!=std::errc{} || parsed.ptr!=end || !id) return "invalid_request";
    if (static_cast<Id>(id)!=f.owner || !diplomacy::Known(f.base,f.owner,actor_id)) return "invalid_target";
    List inbox;
    if (!inbox.Open(f)) return "unavailable_action";
    for (Id i=0;i<inbox.count;++i) {
        const auto ptr=inbox.At(i);
        if (!ptr || !Is(ptr+action::id,id)) continue;
        Offer offer;
        if (!offer.Open(f,inbox,i) || offer.id!=id || offer.actor!=actor_id) return "invalid_target";
        receipt=offer.Row(f.owner);
        receipt["accept"]=accept;
        if (offer.voting) {
            receipt["reason"]="vote_required";
            return "unavailable_action";
        }
        receipt["response_submitted"]=false;
        receipt["proposal_removed"]=nullptr;
        const auto result=Invoke(api,f,inbox,offer,accept,true);
        if (result==Result::Rejected) return "engine_rejected";
        if (result==Result::Unknown) {
            receipt["response_submitted"]=nullptr;
            return "outcome_unknown";
        }
        if (result!=Result::Executed) return "unavailable_action";
        receipt["response_submitted"]=true;
        // Execution can destroy the action. Only read a fresh inbox, never
        // dereference the old proposal after AFFC60.
        if (!Departed(f,id)) return "outcome_unknown";
        receipt["proposal_removed"]=true;
        return "ok";
    }
    return "invalid_target";
}
} // namespace

bool Available(Address base) noexcept {
    if (!base) return false;
    const auto table=base+cmd::kVtableRva;
    return Pointer(table)==base+Destroy && Pointer(table+8*8)==base+Check &&
        Pointer(table+9*8)==base+Execute && Pointer(table+10*8)==base+0xB01BC0 &&
        Pointer(base+cmd::kFactoryRva)==0x000030b928ec8348ULL &&
        Pointer(base+0xB01FB5)==0xc701aa99c40d8d48ULL && Pointer(base+0xB01FDA)==0x4828508820508948ULL &&
        Pointer(base+0xB01BC0)==0xccccc30000313bb8ULL && Pointer(base+Destroy)==0x8d4820ec83485340ULL &&
        Pointer(base+Check)==0x74894808245c8948ULL && Pointer(base+0xAFFDFE)==0x3300001ddc8a8b45ULL &&
        Pointer(base+0xAFFE11)==0x0f00001dd09a8b4dULL && Pointer(base+0xAFFE26)==0x42394c08c3548b49ULL &&
        Branch(base,0xAFFE49,0x7D0710) && Pointer(base+0x7D09E0)==0x480775c0845050ffULL &&
        Branch(base,0x7D09F6,0xA534D0) && m56::effects::entry(base,Execute,0x4c0285a581158b48ULL) &&
        Pointer(base+0xAFFCA0)==0x518b492841b60f45ULL && Branch(base,0xAFFCA9,0x7D0350,0xe9) &&
        Pointer(base+0x7D0379)==0x4d00001ddc89634cULL && Branch(base,0x7D03D4,0x83EA70) &&
        Pointer(base+0x7D0410)==0x48000000022847c7ULL && Pointer(base+0x7D04D2)==0x48000000032847c7ULL &&
        Pointer(base+0xAD5E8B)==0x4801ad4c8e058d48ULL && Pointer(base+0xAD5E9C)==0x4801ad4e25058d48ULL &&
        Pointer(base+PeaceTable+16)==base+0xAD6860 && Pointer(base+TermsTable+16)==base+0xAFD910 &&
        Pointer(base+0xAFD91A)==0x48fa8b4814418b44ULL && Pointer(base+0xAFD95B)==0xbb05eb00003b1ebbULL;
}

static Json ReadWith(Address base,Id country_id,const Native& api) {
    Json data{{"country_id",country_id},{"readback_complete",false},{"offers",Json::array()}};
    if (!Available(base)) return data;
    Frame f(base,country_id);
    f.paired=Is(f.idler+rt::CGameIdler_is_multiplayer,std::uint8_t{1});
    List inbox;
    if (!inbox.Open(f)) return data;
    Json rows=Json::array();
    bool complete=true;
    for (Id i=0;i<inbox.count;++i) {
        Offer offer;
        if (!offer.Open(f,inbox,i)) {complete=false;continue;}
        auto row=offer.Row(country_id);
        if(offer.Peace()&&offer.terms<3) {
            auto text=war_actions::PeaceTerms(base,offer.object,country_id);
            row["native_effects"]=text.empty()?Json(nullptr):Json(text);
            row["effects_perspective"]="recipient";
        }
        for (bool accept:{true,false}) {
            const auto result=Invoke(api,f,inbox,offer,accept,false);
            if (result==Result::Valid || result==Result::Rejected)
                row[accept?"can_accept":"can_reject"]=result==Result::Valid;
        }
        if (offer.Stable(f,inbox)) rows.push_back(std::move(row));
        else complete=false;
    }
    if (!inbox.Stable(f)) return data;
    data["offers"]=std::move(rows);
    data["readback_complete"]=complete;
    data["inbox_stable"]=true;
    if(!complete)data["reason"]="unresolved_or_changed_incoming_proposal";
    return data;
}

Json Read(Address base,Id country_id) {
    return ReadWith(base,country_id,Functions(base));
}

Json Attention(Address base,Id country_id,bool multiplayer){
    if(!Available(base))return nullptr;
    Frame f(base,country_id);f.paired=multiplayer;
    List inbox;
    if(!inbox.Open(f))return nullptr;
    Json rows=Json::array();
    bool complete=true;
    for(Id index=0;index<inbox.count;++index){
        Offer offer;
        if(!offer.Open(f,inbox,index)||!offer.Stable(f,inbox)){complete=false;continue;}
        Json row={{"proposal_id",std::to_string(offer.id)},{"actor_id",offer.actor},
            {"recipient_id",country_id},{"action_key",offer.key},{"waiting_for_vote",offer.voting!=0},
            {"timeout_hours_raw",offer.timeout}};
        if(offer.Peace())row["war_id"]=offer.war;
        rows.push_back(std::move(row));
    }
    if(!inbox.Stable(f))return nullptr;
    return {{"complete",complete},{"offers",std::move(rows)}};
}

std::string Respond(Address base,Id country_id,Id actor_id,std::string_view proposal_id,bool accept,Json& receipt) {
    if (!Available(base)) return "unavailable_action";
    const Frame frame(base,country_id);
    if (!frame.Safe()) return "unavailable_action";
    try { return Reply(Functions(base),frame,actor_id,proposal_id,accept,receipt); }
    catch (...) { return "outcome_unknown"; }
}

void Tracker::Sample(Address base,Id country_id,Json& events) {
    if (owner_!=country_id) { Reset(); owner_=country_id; }
    if (!Available(base)) return;
    const Frame f(base,country_id);
    List inbox;
    if (!inbox.Open(f)) return;
    for (Id i=0;i<inbox.count;++i) {
        // Observation is read-only. Only explicit Read/Respond probe legality.
        Offer offer;
        if (!offer.Open(f,inbox,i) || seen_.contains(offer.id)) continue;
        auto row=offer.Row(country_id);
        row["event"]=offer.Peace()?"peace_offered":"diplomatic_proposal";
        row["urgent"]=true;
        events.push_back(std::move(row));
        seen_.insert(offer.id);
    }
}

bool PreparePaired(Address b,Id c,Id from,std::string_view key,bool accept,Address& out){
    Frame f(b,c);f.paired=true;
    List inbox;std::uint64_t id{};
    if(out||!Available(b)||key.empty()||key.size()>20||key.front()=='0'||!inbox.Open(f))return false;
    auto end=key.data()+key.size();
    auto parsed=std::from_chars(key.data(),end,id);
    if(parsed.ec!=std::errc{}||parsed.ptr!=end||!id||static_cast<Id>(id)!=c)return false;
    for(Id i=0;i<inbox.count;++i)if(Is(inbox.At(i)+action::id,id)){
        Offer offer;
        return offer.Open(f,inbox,i)&&offer.id==id&&offer.actor==from&&!offer.voting&&
            (!offer.Peace()||offer.terms<3)&&Invoke(Functions(b),f,inbox,offer,accept,false,&out)==Result::Valid&&out;
    }
    return false;
}
} // namespace ai_player::diplomatic_inbox
