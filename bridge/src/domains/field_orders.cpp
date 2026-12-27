#include "domains/field_orders.hpp"
#include <algorithm>
#include "domains/archaeology.hpp"
#include "domains/world.hpp"
#include "domains/first_contact.hpp"
#include "domains/empire_settings.hpp"
#include "domains/charge_readback.hpp"
#include "domains/diplomatic_terms.hpp"

namespace ai_player::field_orders {
namespace {
using engine::Read;
using engine::Pointer;
using engine::InvalidId;
using Index=empire_settings::ArchiveIndex;
using Byte=std::uint8_t;
static_assert(sdk::kExeTimestamp==0x6B12A621 && cmd::leave_archaeological_site_command::archaeological_site==0x20 &&
    cmd::track_first_contact_command::country==0x20 && cmd::track_first_contact_command::id==0x24 &&
    cmd::track_first_contact_command::track==0x28 && cmd::pin_first_contact_command::country==0x20 &&
    cmd::pin_first_contact_command::id==0x24 && cmd::pin_first_contact_command::pinned==0x28 &&
    cmd::update_auto_buy_settings::country==0x20 && cmd::update_auto_buy_settings::enabled==0x24 &&
    cmd::sell_specimen::country==0x20 && cmd::sell_specimen::exhibit==0x24 &&
    cmd::move_specimen_to_storage::country==0x20 && cmd::move_specimen_to_storage::exhibit==0x24 &&
    cmd::move_specimen_from_storage::country==0x20 && cmd::move_specimen_from_storage::exhibit==0x24 &&
    cmd::toggle_activate_exhibit::country==0x20 && cmd::toggle_activate_exhibit::exhibition_index==0x24 &&
    cmd::toggle_activate_exhibit::exhibit_index==0x28 && cmd::unlock_exhibit::country==0x20 &&
    cmd::unlock_exhibit::exhibition_index==0x24 && cmd::unlock_exhibit::exhibit_index==0x28);
std::optional<Op> Find(std::string_view action) {
    for (unsigned i=0;i<std::size(Profiles);++i) if(action==Profiles[i].action)return static_cast<Op>(i);
    return {};
}
Id Ref(const J& p,const char* k){
    auto i=p.find(k);
    return i!=p.end() && i->is_number_integer() && *i>=0 && *i<InvalidId?i->get<Id>():InvalidId;
}
// Both commands fall back to a shared sentinel if the actor has no live
// Grand Archive module. Mirror the engine branch at B9CDCA..B9CDFD.
Ptr archiveModule(Ptr base,Ptr actor){
    std::uint64_t mask{};
    if(!actor||!Read(base+0x3350420,mask)||!(mask&(1ULL<<27)))return 0;
    const auto module=Pointer(actor+0x2f78);
    if(!module||module==Pointer(base+0x3359798)||Pointer(module+0x10)!=actor||
       Pointer(Pointer(module)+0x88)!=base+0x1C9600)return 0;
    return module;
}
Index inventory(Ptr base, Id country) {
    const auto actor=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,country);
    return Index(base,actor,country,archiveModule(base,actor));
}
struct State {
    Op op{};
    Id target{},fleet{},group{},slot{},shown{},stored{};
    bool enabled{},other{};
    Byte state{};
    Ptr type{};
    std::string key;
    J quote=nullptr;
    charge::Snapshot balances;
    std::vector<Id> remaining;
};

// B9BDBB quotes a sale by the specimen definition's rarity, then B9BDEC
// credits that table. B9B456 prices the next slot in this exhibition (not
// slot index), then B9B481 debits it. Both apply the actor's modifiers via
// 4B3860. The output table is local and never touches the country's balances.
using Table=diplomatic_terms::ResourceTable;
bool Measure(Ptr base,Ptr actor,bool sell,Id input,Table& table) noexcept {
    __try {
        if(sell){
            if(Pointer(base+0xB9BDAC)!=0xE080B60F44ULL||Pointer(base+0xB9BDBB)!=0x8E8B48000002A0E8ULL||
               Pointer(base+0xB9BDEC)!=0x8E8B48FFD45F7FE8ULL||Pointer(base+0xB9C060)!=0x8B4820EC83485340ULL)return false;
            reinterpret_cast<void(*)(Table*,Ptr,Byte)>(base+0xB9C060)(&table,actor,static_cast<Byte>(input));
        }else{
            if(Pointer(base+0xB9B456)!=0x8B8B4800000425E8ULL||Pointer(base+0xB9B481)!=0x8B8B48FFD4667AE8ULL||
               Pointer(base+0xB9B880)!=0x6C894810245C8948ULL||Pointer(base+0x87A9D0)!=0x74894808245C8948ULL)return false;
            reinterpret_cast<void(*)(Table*,Ptr,Id,Id)>(base+0xB9B880)(&table,actor,input,0);
        }
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
template<class F>
J ReadTable(Ptr base,Id c,Ptr actor,const diplomatic_terms::Registry& resources,F measure){
    const auto n=resources.count;
    std::vector<std::int64_t> values(n);
    Table table{nullptr,{values.data(),n,n},nullptr,{base+0x25366A0,values.data(),n}};
    table.holder=&table.storage;
    table.allocator=&table.stack;
    if(!measure(table)||table.holder!=&table.storage||table.allocator!=&table.stack||
       table.storage.data!=values.data()||table.storage.size!=n||table.storage.capacity!=n)return nullptr;
    J raw=J::object();
    for(Id i=0;i<n;++i)if(values[i]){
        const auto key=resources.Name(i);
        if(values[i]<0||key.empty()||raw.contains(key))return nullptr;
        raw[key]=std::to_string(values[i]);
    }
    return resources.Stable()&&authority::Actor(base,c,actor)?raw:J(nullptr);
}
J ArchivePrice(Ptr base,Id c,bool sell,Id input){
    const auto actor=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,c);
    diplomatic_terms::Registry resources;
    Id size{},resource{};
    const auto prices=base+(sell?0x2A49E38:0x2A49E58);
    if(!authority::Actor(base,c,actor)||!archiveModule(base,actor)||!resources.Open(base)||
       !Pointer(prices)||!Read(prices+12,size)||!size||size>INT32_MAX||(sell&&input>=size))return nullptr;
    const auto def=Pointer(resources.db+0x98);
    if(!def||!Read(def+8,resource)||resource>=resources.count||resources.At(resource)!=def)return nullptr;
    return ReadTable(base,c,actor,resources,[&](Table& table){return Measure(base,actor,sell,input,table);});
}
#include "vivarium.inc"
// Within one inventory read every copy of a rarity and every locked slot
// in the same group have identical inputs. Resolve each distinct price once.
using Prices=std::map<std::pair<bool,Id>,J>;
J Quote(Ptr base,Id c,Ptr type,Id group,Prices* cache=nullptr){
    Byte rarity{};
    if(type&&!Read(type+0xE0,rarity))return nullptr;
    const bool sell=type!=0;
    const Id input=sell?rarity:group;
    if(!cache)return ArchivePrice(base,c,sell,input);
    auto [it,fresh]=cache->try_emplace(std::make_pair(sell,input));
    if(fresh)it->second=ArchivePrice(base,c,sell,input);
    return it->second;
}
void Payment(Ptr base,Id c,const State& s,J& out){
    const bool sell=s.op==Sell||s.op==Critter;
    out[s.op==Critter?"cull_reward_raw":sell?"sale_proceeds_raw":"cost_raw"]=s.quote;
    // Compare reports before minus after. Negate the sale quote only for
    // comparison, keeping the public quote positive and the window chronological.
    J expected=s.quote.is_object()?s.quote:J::object();
    if(sell)for(auto& value:expected)value="-"+value.get<std::string>();
    const auto after=charge::Read(base,Pointer(base+sdk::glob::g_CurrentGameState),c);
    const auto receipt=charge::Compare(s.balances,after,expected);
    out["stockpile_delta_raw"]=receipt.at("stockpile_delta_raw");
    out["charge_window"]=receipt.at("charge_window");
    out[s.op==Critter?"cull_reward_confirmed":sell?"sale_proceeds_confirmed":"charge_matches_quote"]=
        s.quote.is_object()?receipt.at("charge_matches_quote"):J(nullptr);
}
static_assert(cmd::cancel_project_command::country==0x20&&cmd::cancel_project_command::special_project==0x24&&
    cmd::update_auto_culling_settings::country==0x20&&cmd::update_auto_culling_settings::ship_category==0x28&&
    cmd::update_auto_culling_settings::enabled==0x30);
// B9CBCD and B9D48A resolve a key against the live ship-category DB.
// B9CE0B indexes the byte vector by the definition's ID. The factory's
// default entry selects the independent global switch at +90.
struct CullSettings {
    Ptr root{},sentinel{},vector{};
    Id count{};
    std::map<std::string,Ptr> categories;
    bool load(Ptr base,Id c){
        const auto actor=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,c);
        if(!authority::Actor(base,c,actor))return false;
        root=archiveModule(base,actor);
        sentinel=Pointer(base+0x3357cc0);
        const auto db=Pointer(base+0x3357a60);
        if(!root||!sentinel||!db||!Read(root+0x8c,count)||count>65536)return false;
        vector=Pointer(root+0x80);
        const auto data=Pointer(db+sdk::rt::TGameDatabase_items);
        Id size{};
        if(!Read(db+sdk::rt::TGameDatabase_count,size)||size>65536||!data||(count&&!vector))return false;
        for(Id i=0;i<size;++i){
            const auto def=Pointer(data+8ull*i);
            Id index{};
            if(!def||def==sentinel||!Read(def+8,index)||index>=count)continue;
            const auto k=engine::DefinitionKey(def);
            if(k.empty()||!categories.emplace(k,def).second)return false;
        }
        return root==Pointer(actor+0x2f78)&&vector==Pointer(root+0x80);
    }
    std::optional<bool> enabled(Ptr type) const {
        Id index{}; Byte v{};
        if(!type||(type!=sentinel&&(!Read(type+8,index)||index>=count)))return {};
        if(!Read(type==sentinel?root+0x90:vector+index,v)||v>1)return {};
        return v!=0;
    }
};
bool LoadArchive(const Index& index,State& s) {
    if(s.op==Buy){
        const auto value=index.automaticPurchases();
        if(!value)return false;
        s.enabled=*value;
        return true;
    }
    const auto rows=index.slots();
    if(!rows)return false;
    const auto it=rows->find(s.target);
    if(it==rows->end())return false;
    const auto& x=it->second;
    s.type=x.type;s.group=x.group;s.slot=x.slot;s.state=x.state;s.enabled=x.activated;
    if(s.op==Unlock)return !x.stored && x.state==1 && !x.type;
    if(!x.type)return false;
    if(s.op==Toggle)return !x.stored && x.state==2;
    if((s.op==Store && x.stored)||(s.op==Display && !x.stored))return false;
    for(const auto& [id,row]:*rows)if(row.type==x.type)++(row.stored?s.stored:s.shown);
    return true;
}
std::optional<State> Capture(Ptr base,Id c,const J& p,bool witness=true) {
    auto op=Find(p.value("action",""));
    if(!op||c==InvalidId||!Profile(base,Profiles[*op].action)||!p.contains("commit")||p.at("commit")!=true)return {};
    State s{*op};
    if(*op==Critter){
        s.target=Ref(p,"vivarium_critter_id");
        if(p.size()!=3||!live_archive::Before(base,c,s,witness))return {};
        return s;
    }
    if(*op==Cancel){
        s.target=Ref(p,"project_id");
        if(p.size()!=3||s.target==InvalidId||projects::ResearchQueued(base,c,s.target,s.type,s.key)!=true)return {};
        return s;
    }
    if(*op==Cull){
        const bool specific=p.contains("ship_category_key");
        if(p.size()!=3u+specific||!p.contains("enabled")||!p.at("enabled").is_boolean()||
           (specific&&!p.at("ship_category_key").is_string()))return {};
        CullSettings settings;
        if(!settings.load(base,c))return {};
        s.type=settings.sentinel;
        if(specific){
            s.key=p.at("ship_category_key").get<std::string>();
            auto match=settings.categories.find(s.key);
            if(match==settings.categories.end())return {};
            s.type=match->second;
        }
        const auto before=settings.enabled(s.type);
        if(!before||*before==p.at("enabled").get<bool>())return {};
        s.enabled=*before;
        return s;
    }
    const bool contact=*op==Pin||*op==Track;
    const bool flag=contact||*op==Buy||*op==Toggle;
    if(p.size()!=2u+(*op!=Buy)+flag|| (flag&&(!p.contains("enabled")||!p.at("enabled").is_boolean())))return {};
    if(*op!=Buy){
        s.target=Ref(p,contact?"first_contact_id":*op==Leave?"site_id":"exhibit_id");
        if(s.target==InvalidId)return {};
    }
    if(*op==Leave) {
        if(!archaeology::Excavator(base,c,s.target,s.fleet)||s.fleet==InvalidId)return {};
    }else if(contact){
        const auto at=first_contact::ResolveOwned(base,c,s.target);
        const auto mark=first_contact::Mark(at,*op==Pin),other=first_contact::Mark(at,*op!=Pin);
        if(!mark||!other)return {};
        s.enabled=*mark;s.other=*other;
    }else if(!LoadArchive(inventory(base,c),s))return {};
    if(flag&&s.enabled==p.at("enabled").get<bool>())return {};
    if(witness&&(*op==Sell||*op==Unlock)){
        s.quote=Quote(base,c,s.type,s.group);
        s.balances=charge::Read(base,Pointer(base+sdk::glob::g_CurrentGameState),c);
    }
    return s;
}
// Allocation and release always use the corresponding factory and destructor.
// Only the new command object is written; the game performs every mutation.
struct Owner {
    Ptr base,value{};
    const Spec* spec{};
    explicit Owner(Ptr image) : base(image) {}
    Owner(const Owner&)=delete;
    ~Owner() noexcept {
        if(value && spec && Pointer(value)==base+spec->table){
            __try { reinterpret_cast<Ptr(*)(Ptr,unsigned)>(base+spec->destroy)(value,1); }
            __except(EXCEPTION_EXECUTE_HANDLER){}
        }
    }
    int make(Id c,const State& s) noexcept {
        spec=&Profiles[s.op];
        __try{
            value=reinterpret_cast<Ptr(*)()>(base+spec->factory)();
            if(!value||Pointer(value)!=base+spec->table)return -1;
            *reinterpret_cast<Id*>(value+0x20)=s.op==Leave?s.target:c;
            if(s.op==Cull){
                *reinterpret_cast<Ptr*>(value+0x28)=s.type;
                *reinterpret_cast<Byte*>(value+0x30)=!s.enabled;
            }else if(s.op==Buy)*reinterpret_cast<Byte*>(value+0x24)=!s.enabled;
            else if(s.op!=Leave){
                const bool slot=s.op==Toggle||s.op==Unlock;
                *reinterpret_cast<Id*>(value+0x24)=slot?s.group:s.target;
                if(slot)*reinterpret_cast<Id*>(value+0x28)=s.slot;
                else if(s.op==Track||s.op==Pin)*reinterpret_cast<Byte*>(value+0x28)=!s.enabled;
            }
            return reinterpret_cast<bool(*)(Ptr,void*)>(base+spec->check)(value,nullptr)?1:0;
        }__except(EXCEPTION_EXECUTE_HANDLER){return -1;}
    }
    bool run() const noexcept {
        __try{reinterpret_cast<void(*)(Ptr)>(base+spec->run)(value);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};
bool Result(Ptr base,Id c,const J& p,const State& s,J& out) {
    const auto op=s.op;
    if(op==Sell||op==Unlock||op==Critter)Payment(base,c,s,out);
    if(op==Critter){
        if(!live_archive::Removed(base,c,s,out))return false;
    }else if(op==Cancel){
        auto instance=s.type;
        auto key=s.key;
        if(projects::ResearchQueued(base,c,s.target,instance,key)!=false)return false;
        out.update({{"project_key",s.key},{"native_research_queued",false},{"research_queue_removed",true}});
    }else if(op==Cull){
        CullSettings settings;
        if(!settings.load(base,c))return false;
        if(s.key.empty()?s.type!=settings.sentinel:
            !settings.categories.contains(s.key)||settings.categories.at(s.key)!=s.type)return false;
        if(settings.enabled(s.type)!=!s.enabled)return false;
    }else if(op==Leave){
        // 7997BC clears the full fleet reference. A different assigned ship is not proof.
        Id fleet{};
        if(!archaeology::Excavator(base,c,s.target,fleet)||fleet!=InvalidId)return false;
        out["previous_fleet_id"]=s.fleet;
    }else if(op==Track||op==Pin){
        const auto at=first_contact::ResolveOwned(base,c,s.target);
        if(first_contact::Mark(at,op==Pin)!=!s.enabled||first_contact::Mark(at,op!=Pin)!=s.other)return false;
    }else{
        const auto index=inventory(base,c);
        if(op==Buy){
            if(index.automaticPurchases()!=!s.enabled)return false;
        }else{
            const auto rows=index.slots();
            if(!rows)return false;
            if(op==Toggle||op==Unlock){
                const auto it=rows->find(s.target);
                if(it==rows->end())return false;
                const auto& x=it->second;
                // 87B499 unlocks 1 -> 2 with activation. B9BAA5 toggles +19.
                if(x.group!=s.group||x.slot!=s.slot||x.type!=s.type||x.state!=2||
                   x.activated!=(op==Unlock||!s.enabled))return false;
                out["activated"]=x.activated;out["exhibit_state"]=x.state;
            }else{
                // Native moves can copy a specimen to another exhibit. Check
                // both inventories and the selected source, including duplicates.
                Id stored{},shown{};
                for(const auto& [id,row]:*rows)if(row.type==s.type){
                    if(id==s.target&&(op==Sell||row.stored!=(op==Store)))return false;
                    ++(row.stored?stored:shown);
                }
                if(op==Sell ? (shown+stored+1!=s.shown+s.stored||shown>s.shown||stored>s.stored)
                    : op==Store ? (shown+1!=s.shown||stored!=s.stored+1)
                                : (shown!=s.shown+1||stored+1!=s.stored))return false;
                out["stored_count"]=stored;out["displayed_count"]=shown;
            }
        }
    }
    out.update(p);out.erase("commit");
    if(p.contains("enabled"))out["previous_enabled"]=s.enabled;
    out.update({{"country_id",c},{"completion_scope",Profiles[op].action},{"readback_confirmed",true},
                {"completion_confirmed",true},{"completed",true}});
    return true;
}
}
bool Profile(Ptr base,std::string_view action){
    const auto op=Find(action);
    if(!base||!op)return false;
    const auto& d=Profiles[*op];
    return Pointer(base+d.table)==base+d.destroy&&Pointer(base+d.table+64)==base+d.check&&
           Pointer(base+d.table+72)==base+d.run&&m56::effects::entry(base,d.run,d.bytes);
}
bool Decode(Ptr base,Id c,Ptr at,J& p) {
    const auto table=Pointer(at);
    for(unsigned i=0;i<std::size(Profiles);++i)if(table==base+Profiles[i].table){
        const auto op=static_cast<Op>(i);
        Id first{},second{},slot{};
        if(!Read(at+0x20,first)||c==InvalidId||!Profile(base,Profiles[i].action))return false;
        p={{"action",Profiles[i].action},{"commit",true}};
        if(op==Leave){p["site_id"]=first;return first!=InvalidId;}
        if(first!=c)return false;
        if(op==Cull){
            CullSettings settings;
            Byte enabled{};
            if(!settings.load(base,c)||!Read(at+0x30,enabled)||enabled>1)return false;
            p["enabled"]=enabled!=0;
            const auto type=Pointer(at+0x28);
            if(type==settings.sentinel)return true;
            for(const auto& [key,def]:settings.categories)if(def==type){
                p["ship_category_key"]=key;
                return true;
            }
            return false;
        }
        if(op!=Buy&&!Read(at+0x24,second))return false;
        if(op==Critter){p["vivarium_critter_id"]=second;return second!=InvalidId;}
        if(op==Cancel){p["project_id"]=second;return second!=InvalidId;}
        if(op==Pin||op==Track||op==Buy){
            Byte enabled{};
            if(!Read(at+(op==Buy?0x24:0x28),enabled)||enabled>1)return false;
            p["enabled"]=enabled!=0;
            if(op!=Buy)p["first_contact_id"]=second;
        }else if(op==Toggle||op==Unlock){
            if(!Read(at+0x28,slot))return false;
            const auto index=inventory(base,c);
            if(!index.slots())return false;
            for(const auto& [id,row]:*index.slots())if(row.group==second&&row.slot==slot&&!row.stored){
                p["exhibit_id"]=id;
                if(op==Toggle)p["enabled"]=!row.activated;
                return true;
            }
            return false;
        }else p["exhibit_id"]=second;
        return true;
    }
    return false;
}
bool Prepare(Ptr base,Id c,const J& p,Ptr& command,J& out){
    if(command)return false;
    const auto s=Capture(base,c,p,false);
    if(!s){out["reason"]="target_unavailable_or_state_changed";return false;}
    Owner probe{base};
    const auto valid=probe.make(c,*s);
    if(valid!=1){out["reason"]=valid?"native_validation_unavailable":"native_command_rejected";return false;}
    J canonical;
    if(!Decode(base,c,probe.value,canonical)||canonical!=p)return false;
    command=std::exchange(probe.value,0);
    return true;
}
Proof Observe(Ptr base,Id c,const J& p){
    const auto s=Capture(base,c,p);
    if(!s)return {};
    return [base,c,p,s=*s](J& out){return Result(base,c,p,s,out);};
}
std::string Execute(Ptr base,Id c,const J& p,J& out,const std::function<bool()>& live){
    const auto op=Find(p.value("action",""));
    if(!op)return "invalid_request";
    // The SP owner must also know which vtable owns the transferred object.
    Owner owner{base};owner.spec=&Profiles[*op];
    out={{"submitted",false}};
    if(!live()||!Prepare(base,c,p,owner.value,out))return "unavailable_action";
    const auto before=Capture(base,c,p);
    if(!before||!live())return "unavailable_action";
    out.update({{"submitted",nullptr},{"do_not_retry",true}});
    if(!owner.run())return "outcome_unknown";
    out["submitted"]=true;
    if(!live()||!Result(base,c,p,*before,out))return "outcome_unknown";
    out["do_not_retry"]=false;
    return "completed";
}
J Archive(Ptr base,Id c,Id offset,Id limit,bool vivarium){
    J settings=J::object();
    live_archive::Roster roster;
    if(roster.open(base,c))live_archive::Summary(base,roster,settings);
    else settings["vivarium_available"]=false;
    CullSettings cull;
    const bool categories=cull.load(base,c);
    if(categories)if(const auto flag=cull.enabled(cull.sentinel))settings["auto_culling"]=*flag;
    if(vivarium){
        if(!settings.at("vivarium_available").get<bool>())
            return {{"available",false},{"vivarium_available",false},{"reason","vivarium_unavailable"}};
        J rows=J::array();
        std::map<std::pair<Ptr,Byte>,J> rewards;
        bool complete=true;
        for(std::size_t i=offset;i<roster.ids.size()&&rows.size()<limit;++i){
            const auto id=roster.ids[i];
            const auto object=roster.resolve(base,id);
            if(!object){
                rows.push_back({{"readable",false}});
                complete=false;
                continue;
            }
            J row={{"vivarium_critter_id",id},{"name",engine::PersistentName(base,object+live_archive::critter::name)}};
            live_archive::Animal animal;
            if(animal.load(base,object)){
                animal.describe(row);
                if(categories&&animal.shipCategory){
                    const auto key=engine::DefinitionKey(animal.shipCategory);
                    const auto entry=cull.categories.find(key);
                    if(entry!=cull.categories.end()&&entry->second==animal.shipCategory){
                        row["ship_category_key"]=key;
                        if(auto flag=cull.enabled(entry->second))row["category_auto_culling"]=*flag;
                    }
                }
                auto [it,fresh]=rewards.try_emplace(std::make_pair(animal.rewardDefinition,animal.rarity));
                if(fresh)it->second=animal.reward(base,c,roster.actor);
                row["cull_reward_raw"]=it->second;
            }else complete=false;
            const auto date=[&](const char* key,Ptr relative){
                std::int32_t hours{};
                if(Read(object+relative,hours))row[key]=hours;
            };
            date("creation_hours",live_archive::critter::creation_date);
            date("maturation_hours",live_archive::critter::maturation_date);
            date("last_breeding_hours",live_archive::critter::last_breeding_date);
            State state{Critter};state.target=id;
            Owner probe{base};
            row["can_cull"]=Profile(base,Profiles[Critter].action)&&probe.make(c,state)==1;
            rows.push_back(std::move(row));
        }
        if(!roster.stable(base,c))return {{"available",false},{"reason","vivarium_changed_during_read"}};
        const auto next=offset+rows.size();
        settings.update({{"vivarium_critters",std::move(rows)},{"offset",offset},{"count",roster.ids.size()},
                         {"readback_complete",complete},{"next_offset",next<roster.ids.size()?J(next):J(nullptr)}});
        return settings;
    }
    const auto index=inventory(base,c);
    const auto slots=index.slots();
    if(categories){
        for(const auto& [key,type]:cull.categories)
            if(const auto value=cull.enabled(type))settings["culling_categories"].push_back({{"ship_category_key",key},{"enabled",*value}});
    }
    if(!slots){
        settings["exhibits_available"]=false;
        if(!settings.contains("auto_culling"))settings.update({{"available",false},{"status","unavailable_action"},{"reason","archive_unavailable"}});
        return settings;
    }
    J rows=J::array();
    Prices prices;
    Id i{};
    for(const auto& [id,x]:*slots){
        if(i++<offset)continue;
        if(rows.size()>=limit)break;
        J row={{"exhibit_id",id},{"location",x.stored?"storage":"display"},{"activated",x.activated},{"exhibit_state",x.state}};
        if(x.type){
            row["specimen_key"]=engine::DefinitionKey(x.type);
            if(Profile(base,Profiles[Sell].action))row["sale_proceeds_raw"]=Quote(base,c,x.type,x.group,&prices);
        }else if(!x.stored&&x.state==1&&Profile(base,Profiles[Unlock].action)){
            row["cost_raw"]=Quote(base,c,0,x.group,&prices);
        }
        if(!x.stored){row["exhibition_index"]=x.group;row["exhibit_index"]=x.slot;}
        rows.push_back(std::move(row));
    }
    auto next=offset+rows.size();
    auto buy=index.automaticPurchases();
    settings.update({{"exhibits",std::move(rows)},{"count",slots->size()},{"offset",offset},
            {"next_offset",next<slots->size()?J(next):J(nullptr)},{"auto_buy",buy?J(*buy):J(nullptr)}});
    return settings;
}
}
