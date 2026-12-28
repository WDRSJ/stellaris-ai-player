#include "core/p0_effects.hpp"
#include "core/joint_declaration.hpp"
#include "domains/joint_vote.hpp"
#include <charconv>
#include "domains/war_actions.hpp"
#include "domains/diplomacy_read.hpp"
#include "domains/diplomatic_terms.hpp"
#include "domains/choice_message.hpp"
#include "domains/wars.hpp"
#include "sdk/semantics.hpp"
#include <algorithm>
#include <array>
#include <set>
#include <span>

namespace ai_player::war_actions {
namespace {
using engine::InvalidId;
using engine::Pointer;
using engine::Read;
using fleet_native::Result;
namespace cmd=sdk::cmd::diplo_action_propose_command;
namespace ent=sdk::ent;
constexpr Address declareTable=0x25AAD00, peaceTable=0x25AAB20;
constexpr Address actionByToken=0xAD1A40, bindPair=0xA4F460;
constexpr Id peaceToken=0x2D80;
constexpr std::array<std::string_view,3> terms{"status_quo","surrender","demand_surrender"};
bool Calls(Address base,Address site,Address fn) noexcept {
    std::uint8_t op{}; std::int32_t rel{};
    return Read(base+site,op) && op==0xe8 && Read(base+site+1,rel) && site+5+rel==fn;
}

// 4.6.2 filters the goal picker separately from CDeclareWarAction::IsValid.
// 124FB27..124FC16 uses mode 4 for a new declaration. For existing wars
// 124FBCE derives the proxy bit from the instigator. The proxy editor
// (12EBFF2..12EC003) passes mode 2 instead and must not use this filter.
enum class GoalAccess { Allowed, ProxyOnly, Excluded, Unknown };
GoalAccess PlayerGoal(Address b,Address goal,Address war=0) noexcept {
    Id flags{},type{};
    if(!b||!goal||!Calls(b,0x124FC16,0x917450)||Pointer(b+0x124FBEF)!=0x3850FF04CF83FE0BULL||
       Pointer(b+0x9174E1)!=0xE8C10000059C868BULL||Pointer(b+0x9174E7)!=0x8B087401A807E8C1ULL||
       Pointer(b+0x9174EE)!=0x1F7401A8E8D1C38BULL||Pointer(b+0x9174F6)!=0x7401A802E8C1C38BULL||
       Pointer(b+0x9174FF)!=0x7401000005A0BE83ULL||
       !Read(goal+0x59C,flags)||!Read(goal+0x5A0,type))return GoalAccess::Unknown;
    if(flags&(1u<<7)){
        if(!war)return GoalAccess::ProxyOnly;
        if(!Calls(b,0x124FBCE,0x9EF930)||Pointer(b+0x9EF930)!=0x0128918B28EC8348ULL)return GoalAccess::Unknown;
        __try {
            if(!reinterpret_cast<bool(*)(Address)>(b+0x9EF930)(war))return GoalAccess::ProxyOnly;
        }__except(EXCEPTION_EXECUTE_HANDLER){return GoalAccess::Unknown;}
    }
    return type==1?GoalAccess::Excluded:GoalAccess::Allowed;
}
const char* GoalReason(GoalAccess gate) noexcept {
    return gate==GoalAccess::ProxyOnly?"proxy_wars_only":
        gate==GoalAccess::Excluded?"excluded_by_war_goal_picker":"war_goal_picker_unavailable";
}
void GoalNames(Address b,Json& row) {
    const auto resolve=[&](const char* field,const char* prefix,const char* name,const char* localization){
        const auto& key=row.at(field).get_ref<const std::string&>();
        auto label=key.starts_with(prefix)?key:prefix+key;
        auto text=engine::Localize(b,label);
        if(text.empty()&&label!=key){
            auto direct=engine::Localize(b,key);
            if(!direct.empty()){text=std::move(direct);label=key;}
        }
        row[localization]=std::move(label);
        row[name]=text.empty()?Json(nullptr):Json(std::move(text));
    };
    resolve("war_goal","war_goal_","localized_name","localization_key");
    resolve("casus_belli","casus_belli_","casus_belli_localized","casus_belli_localization_key");
}

struct Frame {
    Address base,state,idler,from,to;
    Id country,target;
    bool paired{};
    bool Safe() const noexcept {
        std::uint8_t busy{},mp{}; Id humans{}; Address loading{};
        return base && state && idler && from && to && country!=InvalidId && country!=target &&
            Pointer(base+sdk::glob::g_CurrentGameState)==state &&
            Pointer(base+sdk::glob::g_CurrentInGameIdler)==idler &&
            Read(base+sdk::glob::s_pLoadGameProgress,loading) && !loading &&
            Read(idler+sdk::rt::CGameIdler_is_multiplayer,mp) && mp==std::uint8_t(paired) &&
            Read(idler+sdk::rt::CInGameIdler_busy,busy) && !busy &&
            diplomacy::relations::Country(base,country)==from && diplomacy::relations::Country(base,target)==to &&
            Read(from+0x361C,humans) && !humans && diplomacy::Known(base,country,target);
    }
};
Frame Context(Address b,Address s,Id c,Id t) {
    return {b,s,Pointer(b+sdk::glob::g_CurrentInGameIdler),diplomacy::relations::Country(b,c),
        diplomacy::relations::Country(b,t),c,t};
}
struct Definitions {
    Address items{}; Id count{};
    bool Open(Address base,Address key) {
        const auto p=Pointer(base+key);
        return p && Read(p+sdk::rt::TGameDatabase_count,count) && count && count<=8192 &&
            Read(p+sdk::rt::TGameDatabase_items,items) && items;
    }
    Address At(Id index) const {return index<count?Pointer(items+index*8):0;}
    Address Find(std::string_view key) const {
        Address found{};
        for (Id i=0;i<count;++i) {
            const auto item=At(i);
            if (!item || engine::DefinitionKey(item)!=key) continue;
            if (found) return 0;
            found=item;
        }
        return found;
    }
};
Address ActionType(const Frame& f,bool peace) {
    Definitions actions;
    if (!actions.Open(f.base,sdk::glob::TGameDatabase_CDiplomaticActionTypeDatabase_pInstance)) return 0;
    auto type=actions.Find(peace?"action_offer_peace":"action_declare_war");
    Id token{};
    return type && Read(type+0x88,token) && token==(peace?peaceToken:0x2D7Fu)?type:0;
}

// 4.6.2: BC599F requires is_listed (+660 bit 0). Vanilla peace offers
// are unlisted because they originate in the war view. The token factory
// creates COfferPeaceAction, and its pair initializer dispatches the same
// two setters as the dedicated native proposal path. Keep this narrower
// profile local to peace so drift cannot disable unrelated diplomacy.
bool PeaceProfile(Address b) noexcept {
    return b && Pointer(b+0xFE9887)==0x81afe800002d80b9ULL && Calls(b,0xFE988C,actionByToken) &&
        Pointer(b+0xAD1AED)==0x90b90000445ee9ULL && Pointer(b+0xAD5F65)==0xf18b4800002d80baULL &&
        Calls(b,0xAD5F6D,0xA4F3A0) && Pointer(b+peaceTable+0x38)==b+bindPair &&
        Pointer(b+bindPair)==0x83485708245c8948ULL &&
        Pointer(b+peaceTable+0xA8)==b+0xAD5FD0 && Pointer(b+peaceTable+0xB0)==b+0xAD60F0 &&
        Calls(b,0xAD6AFF,0x9EC4B0) && Calls(b,0xAD6BDC,0x9EC4B0) && Calls(b,0xAD6E08,0x5AD580);
}

// AD74D3 calls ACE1D0 to take the first participant of the opposing side.
// Restrict negotiation to the two actual principals and an active, own war.
// Never infer a principal from a visibility-filtered participant list.
bool Principals(Address w,Id c,Id target) noexcept {
    auto leader=[&](Address a) {
        Id n{},id{};
        Address data{};
        if (Read(w+a+0x14,n) && n && n<=4096 && Read(w+a+8,data) && data &&
            Read(data+ent::SWarParticipant::country,id)) return id;
        return InvalidId;
    };
    std::uint8_t end{};
    if (!w || c==target || c==InvalidId || target==InvalidId || !Read(w+ent::CWar::end,end) || end) return false;
    auto a=leader(ent::CWar::attackers), b=leader(ent::CWar::defenders);
    return (a==c && b==target) || (b==c && a==target);
}
Address OwnWar(const Frame& f,Id id) {
    const auto page=wars::Read(f.base,f.from,f.country);
    if (!page.value("wars_available",false)) return 0;
    for (const auto& w:page.at("wars")) if (w.at("war_id")==id) {
        const auto p=engine::Resolve(f.base,sdk::db::CWar,sdk::rt::CWar_id,id);
        return Principals(p,f.country,f.target)?p:0;
    }
    return 0;
}

struct Selection {
    Address definition{},goal{},war_object{};
    Id war{InvalidId},status{InvalidId};
    std::span<const Id> invited{};
    bool Valid(const Frame& f) const noexcept {
        if (!definition) return false;
        if (war==InvalidId) return goal && status==InvalidId && !war_object;
        return invited.empty() && !goal && status<terms.size() && war_object &&
            engine::Resolve(f.base,sdk::db::CWar,sdk::rt::CWar_id,war)==war_object &&
            Principals(war_object,f.country,f.target);
    }
};
struct Api {
    Address (*make)();
    Address (*action)(Address,Address,Address);
    Address (*init_goal)(Address,Address);
    Address (*assign_goal)(Address,Address);
    bool (*possible)(Address,Address);
    bool (*check)(Address,Address);
    void (*execute)(Address);
    Address (*destroy)(Address,unsigned);
    Address (*by_token)(Id);
    void (*bind_pair)(Address,Address,Address);
};
Api Functions(Address b,bool peace) {
    return {reinterpret_cast<decltype(Api::make)>(b+cmd::kFactoryRva),
        reinterpret_cast<decltype(Api::action)>(b+sdk::fn::NDiplomacyUtil_CreateDiplomaticAction),
        reinterpret_cast<decltype(Api::init_goal)>(b+0x913770),
        reinterpret_cast<decltype(Api::assign_goal)>(b+0x9137E0),
        reinterpret_cast<decltype(Api::possible)>(b+(peace?0xAD6CD0:0xAD4690)),
        reinterpret_cast<decltype(Api::check)>(b+0xAFFBF0),
        reinterpret_cast<decltype(Api::execute)>(b+0xAFFAE0),
        reinterpret_cast<decltype(Api::destroy)>(b+0xAFFA20),
        reinterpret_cast<decltype(Api::by_token)>(b+actionByToken),
        reinterpret_cast<decltype(Api::bind_pair)>(b+bindPair)};
}
#include "war_actions_invites.inc"
// The only writable objects here are factory-owned temporary command payloads.
// The game populates actor and recipient. No CB is granted, even temporarily.
bool Fill(const Frame& f,Address a,const Selection& s,const Api& api) noexcept {
    const auto peace=s.war!=InvalidId;
    Id actor{},recipient{};
    if (!a || Pointer(a)!=f.base+(peace?peaceTable:declareTable) ||
        Pointer(a+0x40)!=s.definition ||
        !Read(a+0x20,actor) || actor!=f.country || !Read(a+0x24,recipient) || recipient!=f.target) return false;
    if (peace) {
        // COfferPeaceAction uses a CPeaceOffer at +50, AD5E8B..AD5EBC.
        std::array<Id,2> pair{};
        if (Pointer(a+0x50)!=f.base+0x25AACC8 || s.status>=terms.size() ||
            !Read(a+0x58,pair) || pair!=std::array<Id,2>{actor,recipient}) return false;
        const std::array<Id,2> payload{s.war,s.status};
        std::memcpy(reinterpret_cast<void*>(a+0x60),payload.data(),sizeof(payload));
    } else {
        // CWarGoal and the optional list of ordinary invitations are
        // independent. Never fill an instigator or proxy-war goal here.
        Id count{},instigator{};
        if (!s.goal || Pointer(a+0x50)!=f.base+0x25922C8 ||
            !Read(a+0x84,count) || count || !Read(a+0x88,instigator) || instigator!=InvalidId) return false;
        alignas(8) std::uint8_t storage[0x20]{};
        auto temp=reinterpret_cast<Address>(storage);
        if (api.init_goal(temp,s.goal)!=temp || Pointer(temp)!=f.base+0x25922C8 ||
            api.assign_goal(a+0x50,temp)!=a+0x50 || Pointer(a+0x58)!=s.goal) return false;
        if(!s.invited.empty()&&!invite::Fill(f.base,a,s.invited))return false;
    }
    return true;
}
bool Matches(const Frame& f,const Selection& s,Address command,Address a) noexcept {
    const bool peace=s.war!=InvalidId;
    Id actor{},recipient{},count{},instigator{};
    if (Pointer(command)!=f.base+cmd::kVtableRva || Pointer(command+0x20)!=a ||
        Pointer(a)!=f.base+(peace?peaceTable:declareTable) || Pointer(a+0x40)!=s.definition ||
        !Read(a+0x20,actor) || actor!=f.country || !Read(a+0x24,recipient) || recipient!=f.target) return false;
    if (!peace) return Pointer(a+0x50)==f.base+0x25922C8 && Pointer(a+0x58)==s.goal &&
        Read(a+0x84,count) && count==s.invited.size() && Read(a+0x88,instigator) && instigator==InvalidId &&
        (!count||invite::Matches(f.base,a,s.invited));
    std::array<Id,4> payload{};
    return Pointer(a+0x50)==f.base+0x25AACC8 && Read(a+0x58,payload) &&
        payload==std::array<Id,4>{actor,recipient,s.war,s.status};
}
// The UI presents the consequences of the selected terms, evaluated from
// the viewer's country (12BF985). It is not an AI acceptance estimate.
bool NativePeaceTerms(Address b,Address action,Address country,void* text) noexcept {
    if(!country||Pointer(action)!=b+peaceTable||Pointer(action+0x50)!=b+0x25AACC8||
       Pointer(b+0x12BF985)!=0x8D4890FF83FD76E8ULL||Pointer(b+0xAFF700)!=0x74894808245C8948ULL||
       Pointer(b+0xAFF834)!=0x7C894CFFE144A7E8ULL||Pointer(b+0xAFF8DE)!=0x8D4890FFE1464DE8ULL)return false;
    __try {
        return reinterpret_cast<void*(*)(Address,void*,Address)>(b+0xAFF700)(action+0x50,text,country)==text;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
struct WarPreview {
    Address reason{},termsText{};
    bool explained{},hasTerms{},automatic{},modeKnown{};
    void Inspect(const Frame& f,Address action,Address command,const Api& api,bool peace,bool possible,bool valid) noexcept {
        __try {
            if(!valid&&reason)explained=!(possible?api.check(command,reason):api.possible(action,reason));
            if(!peace||!valid)return;
            if(termsText)hasTerms=NativePeaceTerms(f.base,action,f.from,reinterpret_cast<void*>(termsText));
            // 7D0B85 routes the actual proposal to immediate resolution
            // when its concrete action returns true. AD6320 covers surrender,
            // forced status quo and full occupation.
            if(Pointer(f.base+peaceTable+0xE0)==f.base+0xAD6320&&Pointer(f.base+0x7D0B85)==0xC084000000E090FFULL&&
               Pointer(f.base+0xAD6320)==0x83485720245C8948ULL&&Calls(f.base,0xAD6441,0x9EF740)&&
               Calls(f.base,0xAD646F,0x9EF000)) {
                automatic=reinterpret_cast<bool(*)(Address)>(f.base+0xAD6320)(action);
                modeKnown=true;
            }
        } __except(EXCEPTION_EXECUTE_HANDLER){}
    }
};
Result Invoke(const Frame& f,const Selection& s,const Api& api,bool submit,const char** diagnostic=nullptr,
              Address* detach=nullptr,WarPreview* preview=nullptr) noexcept {
    Address cmdptr{};
    Result result=Result::Unavailable;
    if (diagnostic) *diagnostic="selection_unavailable";
    __try {
        if (!f.Safe() || !s.Valid(f)) return result;
        const bool peace=s.war!=InvalidId;
        if (peace && !PeaceProfile(f.base)) {
            if (diagnostic) *diagnostic="peace_profile_unavailable";
            return result;
        }
        if (diagnostic) *diagnostic="native_factory_unavailable";
        cmdptr=api.make();
        if (cmdptr && Pointer(cmdptr)==f.base+cmd::kVtableRva && !Pointer(cmdptr+0x20)) {
            auto action=peace?api.by_token(peaceToken):api.action(s.definition,f.from,f.to);
            *reinterpret_cast<Address*>(cmdptr+0x20)=action; // AFFA20 owns it from here
            if (peace && action && Pointer(action)==f.base+peaceTable &&
                Pointer(action+0x40)==s.definition && Pointer(action+0x50)==f.base+0x25AACC8) {
                if (diagnostic) *diagnostic="peace_pair_initialization_failed";
                api.bind_pair(action,f.from,f.to);
            }
            if (diagnostic) *diagnostic="action_payload_mismatch";
            if (Fill(f,action,s,api)) {
                if (diagnostic) *diagnostic="native_validation_unavailable";
                const bool possible=api.possible(action,0);
                const bool valid=possible && api.check(cmdptr,0);
                if(preview&&!submit&&!detach&&Matches(f,s,cmdptr,action))
                    preview->Inspect(f,action,cmdptr,api,peace,possible,valid);
                if (!f.Safe() || !s.Valid(f) || !Matches(f,s,cmdptr,action)) {
                    if (diagnostic) *diagnostic="selection_changed";
                } else if (!valid) {
                    if (diagnostic) *diagnostic=possible?"native_command_rejected":"native_action_rejected";
                    result=Result::Rejected;
                } else {
                    // Probe result never implies that a command was submitted.
                    if(f.paired&&detach&&!*detach){*detach=cmdptr;cmdptr=0;}
                    else if (submit&&!f.paired) {
                        result=Result::OutcomeUnknown;
                        api.execute(cmdptr);
                    }
                    result=Result::Submitted;
                }
            }
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) {}
    __try {
        if (cmdptr && Pointer(cmdptr)==f.base+cmd::kVtableRva) api.destroy(cmdptr,1);
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        if (diagnostic) *diagnostic="native_cleanup_unavailable";
        if (result==Result::Submitted) result=submit?Result::OutcomeUnknown:Result::Unavailable;
    }
    return result;
}
}

bool Available(Address b) noexcept {
    const auto t=b+cmd::kVtableRva;
    return b && Pointer(t)==b+0xAFFA20 && Pointer(t+64)==b+0xAFFBF0 && Pointer(t+72)==b+0xAFFAE0 &&
        Pointer(b+declareTable+80)==b+0xAD4690 && Pointer(b+declareTable+88)==b+0xAD52B0 &&
        Pointer(b+peaceTable+80)==b+0xAD6CD0 && Pointer(b+peaceTable+88)==b+0xAD6E40 &&
        Pointer(b+cmd::kFactoryRva)==0x28b928ec8348ULL && Calls(b,cmd::kFactoryRva+9,sdk::kRvaEngineAlloc) &&
        Pointer(b+0xBC5990)==0x74894808245c8948ULL && Calls(b,0xBC59B4,0xAD1A40) &&
        Pointer(b+0x913770)==0x4801c7eb51058d48ULL && Pointer(b+0x9137E0)==0x0841894808428b48ULL &&
        Calls(b,0x12E9422,0x913770) && Calls(b,0xFE9688,0x9137E0) &&
        Calls(b,0xAD5854,0x5ACC30) && Calls(b,0x5ACD44,0x76FE70) &&
        Calls(b,0xAD74D3,0xACE1D0) && Pointer(b+0xAD5E8B)==0x4801ad4c8e058d48ULL &&
        Pointer(b+0xAFFBF0)==0x20498b4828ec8348ULL && m56::effects::entry(b,0xAFFAE0,0x74d2854820518b48ULL);
}

bool PeaceAvailable(Address b) noexcept { return Available(b) && PeaceProfile(b); }

std::string PeaceTerms(Address b,Address action,Id viewer) {
    Id actor{},recipient{},ref{},mode{};
    if(!action||viewer==InvalidId||!PeaceAvailable(b)||!engine::semantic_detail::Profile(b)||
       !Read(action+0x20,actor)||!Read(action+0x24,recipient)||(viewer!=actor&&viewer!=recipient)||
       !diplomatic_terms::Is(action+0x58,actor)||!diplomatic_terms::Is(action+0x5C,recipient)||
       !Read(action+0x60,ref)||!Read(action+0x64,mode)||mode>=terms.size())return {};
    const auto war=engine::Resolve(b,sdk::db::CWar,sdk::rt::CWar_id,ref);
    const auto country=diplomacy::relations::Country(b,viewer);
    if(!Principals(war,actor,recipient)||!diplomacy::Known(b,viewer,viewer==actor?recipient:actor))return {};
    choice_message::Buffer out(b);
    if(!NativePeaceTerms(b,action,country,&out.data)||engine::Resolve(b,sdk::db::CWar,sdk::rt::CWar_id,ref)!=war||
       !Principals(war,actor,recipient))return {};
    return out.text();
}

#include "war_actions_defender.inc"
#include "war_actions_proxy.inc"

bool DecodeInvited(Address b,Id country,Address action,Json& p) {
    // Also validate ordinary declarations with no additional attackers.
    if(!action||PlayerGoal(b,Pointer(action+0x58))!=GoalAccess::Allowed)return false;
    Id count{};
    if(!Read(action+0x84,count)||count>MaxInvited)return false;
    if(!count)return true;
    if(!invite::Profile(b))return false;
    const auto data=Pointer(action+0x78);
    std::vector<Id> ids(count);
    if(!data||!engine::Copy(ids.data(),data,count*sizeof(Id))||!invite::Matches(b,action,ids))return false;
    p["invited_attacker_ids"]=ids;
    invite::Requested selection;
    return selection.Parse(country,p.at("target_country_id").get<Id>(),p)&&
        std::ranges::all_of(ids,[&](Id id){return diplomacy::Known(b,country,id);});
}
Json Invitations(Address b,Address state,Id c,Id target,Id offset,Id limit,const Json& p) {
    const bool quote=p.contains("invited_attacker_ids");
    Json page={{"query",quote?"war_invitation_quote":"war_invitation_candidates"},{"country_id",c},
        {"target_country_id",target},{"war_goal",p.at("war_goal")},{"casus_belli",p.at("casus_belli")},
        {"checks",Json::array()},{"options",Json::array()},{"next_offset",nullptr},{"offset",offset},
        {"limit",limit},{"readback_complete",false},{"currently_available",nullptr},{"count_scope","checks"}};
    const auto fail=[&](const char* why){
        for(auto key:{"automatic_attackers","automatic_defenders","projected_attackers",
                      "projected_defenders","participant_scope","war_projection_only"})page.erase(key);
        page["checks"].clear();page["options"].clear();page["reason"]=why;return page;
    };
    auto f=Context(b,state,c,target);
    std::uint8_t mp{};
    f.paired=Read(f.idler+sdk::rt::CGameIdler_is_multiplayer,mp)&&mp==1;
    Definitions goals;
    if(!limit||limit>32||!Available(b)||!invite::Profile(b)||!f.Safe()||
       !goals.Open(b,sdk::glob::TGameDatabase_CWarGoalTypeDatabase_pInstance))return fail("war_invitation_profile_unavailable");
    const auto goal=goals.Find(p.at("war_goal").get_ref<const std::string&>());
    const auto type=ActionType(f,false);
    if(!type||!goal||engine::DefinitionKey(Pointer(goal+0x80))!=p.at("casus_belli").get_ref<const std::string&>())
        return fail("unknown_goal_or_casus_belli");
    GoalNames(b,page);
    if(const auto gate=PlayerGoal(b,goal);gate!=GoalAccess::Allowed){
        if(gate!=GoalAccess::Unknown)page.update({{"readback_complete",true},{"currently_available",false},
            {"can_submit",false},{"returned_count",0},{"total_count",0}});
        return fail(GoalReason(gate));
    }
    const auto append=[&](Json row,bool allowed){
        row.update({{"target_country_id",target},{"war_goal",p.at("war_goal")},{"casus_belli",p.at("casus_belli")},
            {"native_valid",allowed},{"can_submit",quote&&allowed},{"availability_state",allowed?"available":"unavailable"}});
        if(allowed)page["options"].push_back(row);
        page["checks"].push_back(std::move(row));
    };
    std::set<Id> known;
    const bool contacts=wars::detail::readContacts(b,f.from,c,known);
    known.insert(c);
    Id total{};
    if(quote){
        invite::Requested selected;
        if(offset||!selected.Parse(c,target,p))return fail("invalid_invited_attackers");
        Json row={{"index",0},{"invited_attacker_ids",selected.ids}};
        bool allowed=selected.Check(f,goal,&row,&page,contacts?&known:nullptr);
        if(allowed){
            Selection s{type,goal};s.invited=selected.ids;
            choice_message::Buffer why(b);
            WarPreview preview{};
            if(engine::semantic_detail::Profile(b))preview.reason=reinterpret_cast<Address>(&why.data);
            const char* diagnostic{};
            const auto verdict=Invoke(f,s,Functions(b,false),false,&diagnostic,nullptr,&preview);
            if(verdict!=Result::Submitted&&verdict!=Result::Rejected)return fail("war_invitation_validation_unavailable");
            allowed=verdict==Result::Submitted;
            if(!allowed&&diagnostic)row["reason"]=diagnostic;
            if(preview.explained&&!why.text().empty())row["native_explanation"]=why.text();
        }else if(!row.contains("attacker_country_id"))return fail("invited_side_unverified");
        append(std::move(row),allowed);
        total=1;
    }else{
        invite::Roster automatic;
        diplomacy::relations::List list;
        if(!automatic.Open(f,goal)||!list.Open(f.from))return fail("war_participants_unavailable");
        if(contacts)m56::joint::projection(page,known,automatic.attackers,automatic.defenders,false);
        std::set<Id> seen;
        for(Id i=0;i<list.count;++i){
            const auto contact=list.At(i,c);
            const auto id=contact.target;
            if(!contact.Communicated()||id==target||automatic.attackers.contains(id)||automatic.defenders.contains(id)||
               !seen.insert(id).second)continue;
            const auto index=total++;
            if(index<offset||index-offset>=limit)continue;
            const auto other=diplomacy::relations::Country(b,id);
            if(!other)return fail("invitation_contact_changed");
            const auto verdict=invite::Verdict(f,other);
            if(verdict<0)return fail("invitation_verdict_unavailable");
            Json row={{"index",index},{"attacker_country_id",id},{"invitation_eligible",verdict>0},
                {"invitation_willing",verdict?Json(verdict==2):Json(nullptr)},{"acceptance_confirmed",false}};
            if(!verdict)row["reason"]="not_eligible_for_invitation";
            if(verdict==1)invite::Explain(f,other,row);
            if(verdict==2)row["invited_attacker_ids"]=Json::array({id});
            append(std::move(row),verdict==2);
        }
        if(!list.Stable(f.from))return fail("invitation_contacts_changed");
    }
    if(!f.Safe())return fail("war_invitation_context_changed");
    const bool more=offset+limit<total;
    page.update({{"total_count",total},{"returned_count",page["checks"].size()},{"readback_complete",true},
        {"available_count_on_page",page["options"].size()},{"has_more",more},{"all_candidates_checked",!more&&!offset},
        {"currently_available",!page["options"].empty()?Json(true):more||offset?Json(nullptr):Json(false)}});
    if(more)page["next_offset"]=offset+limit;
    return page;
}

void BeginInvitation(Address b,Id c,const Json& p,Json& before){
    joint_vote::Begin(b,c,p,before);
}
bool ObserveInvitation(Address b,Id c,const Json& p,Json& before,Json& data){
    if(!p.contains("invited_attacker_ids"))return false;
    const bool seen=joint_vote::Describe(b,c,p,before,data);
    if(!seen)data["invitation_dispatch_confirmed"]=nullptr;
    const auto phase=m56::joint::ballotEnd(data);
    data["invitation_state"]=phase?phase:"awaiting_war";
    return seen;
}
bool RefreshInvitation(Address b,Id c,const Json& p,const Json& receipt,Json& data){
    if(!receipt.contains("invitation_ballot_id")||!receipt.at("invitation_ballot_id").is_string()||
       !receipt.contains("invitation_start_hours_raw")||!receipt.contains("invitation_deadline_hours_raw"))return false;
    const auto& text=receipt.at("invitation_ballot_id").get_ref<const std::string&>();
    std::uint64_t id{};
    const auto end=text.data()+text.size();
    const auto [next,ec]=std::from_chars(text.data(),end,id);
    if(ec!=std::errc{}||next!=end)return false;
    Json before={{"joint_vote",{{"id",id},{"start",receipt.at("invitation_start_hours_raw")},
        {"deadline",receipt.at("invitation_deadline_hours_raw")}}}};
    return ObserveInvitation(b,c,p,before,data);
}
bool DeclarationResult(Address b,Id c,const Json& p,const Json& before,Json& data) {
    if(!before.value("wars_available",false)||!p.contains("target_country_id")||
       !p.contains("war_goal")||!p.contains("casus_belli"))return false;
    const auto actor=diplomacy::relations::Country(b,c);
    if(!actor)return false;
    const auto after=wars::Read(b,actor,c);
    if(!after.value("wars_available",false))return false;
    const Json* match=nullptr;
    for(const auto& war:after.at("wars")) {
        if(!war.value("our_principal",false)||war.at("our_side")!="attacker"||
           war.at("opposing_principal_id")!=p.at("target_country_id"))continue;
        bool earlier=false;
        for(const auto& old:before.at("wars"))if(old.at("war_id")==war.at("war_id")){earlier=true;break;}
        if(earlier)continue;
        const auto& goal=war.at("attacker_war_goal");
        if(match||!goal.is_object()||goal.at("actor_id")!=c||goal.at("target_country_id")!=p.at("target_country_id")||
           goal.at("war_goal")!=p.at("war_goal")||goal.at("casus_belli")!=p.at("casus_belli"))return false;
        match=&war;
    }
    if(!match||diplomacy::relations::Country(b,c)!=actor)return false;
    if(p.contains("invited_attacker_ids"))m56::joint::participants(p,match->at("attackers"),data);
    data.update({{"war_started",true},{"war_id",match->at("war_id")},{"start_day",match->at("start_day")},
        {"attacker_war_goal",match->at("attacker_war_goal")},{"readback_confirmed",true},
        {"completion_confirmed",true},{"effect_source","new_war_with_exact_principals_goal_and_casus_belli"}});
    return true;
}

static Json OptionsWith(Address b,Address state,Id c,Id target,Id offset,Id limit,Id war,const Api& api) {
    const bool peace=war!=InvalidId;
    Json page{{"options",Json::array()},{"checks",Json::array()},{"next_offset",nullptr},{"mp_supported",false},
              {"target_country_id",target},{"readback_complete",false},{"query",peace?"peace":"declare_war"},
              {"offset",offset},{"limit",limit},{"total_count",nullptr},{"returned_count",0},{"has_more",false},
              {"count_scope","checks"},{"war_id",peace?Json(war):Json(nullptr)},
              {"all_candidates_checked",false},{"candidate_state","readback_incomplete"},
              {"currently_available",nullptr},{"acceptance_known",false}};
    auto fail=[&](const char* reason) {
        page["reason"]=reason;
        const std::string_view code=reason;
        if (code=="not_active_own_war" || code=="not_war_principal" || code=="opposing_principal_mismatch") {
            page["currently_available"]=false;
            page["candidate_state"]="inapplicable_target";
        }
        page["checks"].clear();
        page["options"].clear();
        return page;
    };
    auto f=Context(b,state,c,target);
    std::uint8_t mp{};
    f.paired=Read(f.idler+sdk::rt::CGameIdler_is_multiplayer,mp)&&mp==1;
    if (!limit || limit>32) return fail("invalid_page");
    if (!Available(b)) return fail("war_profile_unavailable");
    if (!f.Safe()) return fail("diplomatic_pair_unavailable");
    const auto type=ActionType(f,peace);
    if (!type) return fail("action_definition_unavailable");
    Definitions goals;
    Address w{};
    if (peace) {
        w=OwnWar(f,war);
        if (!w) {
            const auto roster=wars::Read(f.base,f.from,f.country);
            if (!roster.at("wars_available").get<bool>()) return fail("war_roster_unavailable");
            for (const auto& row:roster.at("wars")) if (row.at("war_id")==war) {
                if (!row.at("our_principal").get<bool>()) return fail("not_war_principal");
                if (row.at("opposing_principal_id").is_null()) return fail("unknown_opposing_principal");
                if (row.at("opposing_principal_id")==target) return fail("war_reference_unavailable");
                return fail("opposing_principal_mismatch");
            }
            return fail("not_active_own_war");
        }
    } else if (!goals.Open(b,sdk::glob::TGameDatabase_CWarGoalTypeDatabase_pInstance))
        return fail("war_goal_definitions_unavailable");
    const auto total=peace?static_cast<Id>(terms.size()):goals.count;
    page["total_count"]=total;
    constexpr const char* labels[]{"STATUS_QUO","PEACE_SURRENDER","PEACE_DEMAND"};
    bool complete=true;
    Id i=offset;
    for (;i<total && i-offset<limit;++i) {
        Json check{{"index",i},{"native_valid",nullptr},{"availability_state","unknown"}};
        Selection selection{type};
        std::string label;
        if (peace) {
            selection={type,0,w,war,i};
            check["peace_status"]=terms[i];
            check["war_id"]=war;
            label=labels[i];
        } else {
            const auto goal=goals.At(i);
            const auto cb=goal?Pointer(goal+0x80):0;
            const auto goal_key=engine::DefinitionKey(goal),cb_key=engine::DefinitionKey(cb);
            if (goal_key.empty() || cb_key.empty() || goals.Find(goal_key)!=goal) {
                check["reason"]="war_goal_or_cb_unresolved";
                page["checks"].push_back(std::move(check));
                complete=false;
                continue;
            }
            check["war_goal"]=goal_key;
            check["casus_belli"]=cb_key;
            if(const auto gate=PlayerGoal(b,goal);gate!=GoalAccess::Allowed){
                check.update({{"target_country_id",target},{"reason",GoalReason(gate)},{"can_submit",false}});
                if(gate==GoalAccess::Unknown)complete=false;
                else check.update({{"native_valid",false},{"availability_state","unavailable"}});
                page["checks"].push_back(std::move(check));
                continue;
            }
            selection.goal=goal;
            label=goal_key;
        }
        const char* diagnostic{};
        choice_message::Buffer why(b),effects(b);
        WarPreview preview{};
        if(engine::semantic_detail::Profile(b)) {
            preview.reason=reinterpret_cast<Address>(&why.data);
            preview.termsText=reinterpret_cast<Address>(&effects.data);
        }
        const auto result=Invoke(f,selection,api,false,&diagnostic,nullptr,&preview);
        check["target_country_id"]=target;
        check["localization_key"]=label;
        if(preview.explained&&result==Result::Rejected) {
            auto text=why.text();
            if(!text.empty())check["native_explanation"]=std::move(text);
        }
        if (result!=Result::Unavailable) check["native_valid"]=result==Result::Submitted;
        else complete=false;
        if (result==Result::Submitted) {
            check["availability_state"]="available";
            check["can_submit"]=true;
            check["acceptance"]=nullptr;
            const bool noCharge=Pointer(b+(peace?peaceTable:declareTable)+0x198)==b+0x1726A0&&
                Pointer(b+0x1726A0)==0xCCCCCCCCCC0000C2ULL;
            check["cost_scope"]="native_proposal_upfront_only";
            check["cost_complete"]=noCharge;
            check["cost"]=noCharge?Json::object():Json(nullptr);
            if(peace) {
                check["peace_status_perspective"]="actor";
                check["auto_accepted"]=preview.modeKnown?Json(preview.automatic):Json(nullptr);
                check["native_effects"]=nullptr;
                if(preview.hasTerms) {
                    auto text=effects.text();
                    if(!text.empty())check["native_effects"]=std::move(text);
                }
            }
            page["options"].push_back(check);
        } else {
            check["reason"]=diagnostic;
            if (result==Result::Rejected) check["availability_state"]="unavailable";
        }
        page["checks"].push_back(std::move(check));
    }
    if (!f.Safe() || (peace && OwnWar(f,war)!=w)) return fail("diplomatic_context_changed");
    if (i<total) {
        page["next_offset"]=i;
        page["has_more"]=true;
    }
    page["returned_count"]=page["checks"].size();
    page["available_count_on_page"]=page["options"].size();
    page["readback_complete"]=complete;
    // A null acceptance is not a negative vote. The probe only validates
    // submission. Absence on one page cannot exclude a legal later option.
    const bool full=complete && offset==0 && i==total;
    page["all_candidates_checked"]=full;
    if (!page.at("options").empty()) {
        page["candidate_state"]="submittable";
        page["currently_available"]=true;
    } else if (full) {
        page["candidate_state"]="native_rejected_all";
        page["currently_available"]=false;
        page["reason"]="no_native_valid_candidate";
    } else if (complete) {
        page["candidate_state"]="partial_page";
    }
    if (!complete) page["reason"]="incomplete_native_checks";
    return page;
}
Json Options(Address b,Address state,Id c,Id target,Id offset,Id limit,Id war) {
    auto page=OptionsWith(b,state,c,target,offset,limit,war,Functions(b,war!=InvalidId));
    if(war==InvalidId&&invite::Profile(b))page["invitation_query_supported"]=true;
    for (auto& item:page["checks"]) {
        if(item.contains("casus_belli"))GoalNames(b,item);
        else if(item.contains("localization_key")){
            auto name=engine::Localize(b,item.at("localization_key").get<std::string>());
            item["localized_name"]=name.empty()?Json(nullptr):Json(name);
        }else continue;
        if(item.at("native_valid")==true&&page.value("invitation_query_supported",false))item["invitation_query_supported"]=true;
        if(item.at("native_valid")==true)for(auto& available:page["options"])
            if(available.at("index")==item.at("index")){available=item;break;}
    }
    return page;
}
Result Execute(Address b,Address state,Id c,Id target,std::string_view cb,std::string_view goal,Id war,std::string_view term,
               const char** diagnostic,const Json* params,Json* evidence) {
    auto f=Context(b,state,c,target);
    if (diagnostic) *diagnostic="war_profile_unavailable";
    if (!Available(b)) return Result::Unavailable;
    if (diagnostic) *diagnostic="diplomatic_pair_unavailable";
    if (!f.Safe()) return Result::Unavailable;
    if (diagnostic) *diagnostic="action_definition_unavailable";
    const auto type=ActionType(f,war!=InvalidId);
    if (!type) return Result::Unavailable;
    if (diagnostic) *diagnostic="selection_unavailable";
    if (war!=InvalidId) {
        const auto it=std::ranges::find(terms,term);
        const auto w=OwnWar(f,war);
        if (!w || !goal.empty() || !cb.empty() || it==terms.end()) return Result::Rejected;
        return Invoke(f,{type,0,w,war,static_cast<Id>(it-terms.begin())},Functions(b,true),true,diagnostic);
    }
    Definitions goals;
    if (!term.empty() || goal.empty() || cb.empty() ||
        !goals.Open(b,sdk::glob::TGameDatabase_CWarGoalTypeDatabase_pInstance)) return Result::Rejected;
    const auto item=goals.Find(goal);
    if (!item || engine::DefinitionKey(Pointer(item+0x80))!=cb) return Result::Rejected;
    if(const auto gate=PlayerGoal(b,item);gate!=GoalAccess::Allowed){
        if(diagnostic)*diagnostic=GoalReason(gate);
        return gate==GoalAccess::Unknown?Result::Unavailable:Result::Rejected;
    }
    invite::Requested selected;
    if(params&&(!selected.Parse(c,target,*params)||!selected.Check(f,item,evidence))){
        if(diagnostic)*diagnostic="recheck_invited_attackers";
        return Result::Rejected;
    }
    Selection s{type,item};s.invited=selected.ids;
    return Invoke(f,s,Functions(b,false),true,diagnostic);
}

bool PreparePaired(Address b,Id c,Id target,std::string_view cb,std::string_view goal,Id war,std::string_view term,Address& out,const Json& params){
    auto f=Context(b,Pointer(b+sdk::glob::g_CurrentGameState),c,target);f.paired=true;
    if(out||!Available(b)||!f.Safe())return false;
    auto type=ActionType(f,war!=InvalidId);
    if(!type)return false;
    if(war!=InvalidId){
        const auto it=std::ranges::find(terms,term);
        const auto w=OwnWar(f,war);
        return !params.contains("invited_attacker_ids")&&w&&goal.empty()&&cb.empty()&&it!=terms.end()&&
            Invoke(f,{type,0,w,war,static_cast<Id>(it-terms.begin())},Functions(b,true),false,nullptr,&out)==Result::Submitted&&out;
    }
    Definitions goals;
    if(!term.empty()||goal.empty()||cb.empty()||!goals.Open(b,sdk::glob::TGameDatabase_CWarGoalTypeDatabase_pInstance))return false;
    const auto item=goals.Find(goal);
    invite::Requested selected;
    if(!item||PlayerGoal(b,item)!=GoalAccess::Allowed||engine::DefinitionKey(Pointer(item+0x80))!=cb||!selected.Parse(c,target,params)||
       !selected.Check(f,item))return false;
    Selection s{type,item};s.invited=selected.ids;
    return Invoke(f,s,Functions(b,false),false,nullptr,&out)==Result::Submitted&&out;
}
}
