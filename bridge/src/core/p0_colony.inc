// Target binding is independent of command validation. In particular the
// district command carries a definition pointer, never a CDistrict id.
namespace management {
using construction::Planet;
#include "p0_decision.inc"
#include "p0_decision_follow.inc"
#include "p0_labor.inc"
#include "p0_civil.inc"
#include "p0_designation.inc"
constexpr std::array verbs{"toggle_building","destroy_building","downgrade_building","destroy_district","enact_decision"};
constexpr std::array factories{cmd::toggle_building_enabled_command::kFactoryRva,cmd::destroy_building_command::kFactoryRva,
    cmd::downgrade_building_command::kFactoryRva,cmd::destroy_district_command::kFactoryRva,cmd::enact_decision_planet_command::kFactoryRva};
bool handles(unsigned k){return (k>=ToggleBuilding&&k<=EnactDecision)||labor::handles(k)||civil::handles(k)||k==SetDesignation;}
Kind kind(const J& p){
    if(p.value("action","")=="set_colony_designation"||p.value("action","")=="clear_colony_designation")return SetDesignation;
    if(auto v=civil::kind(p);civil::handles(v))return v;
    auto it=std::find(verbs.begin(),verbs.end(),p.value("action",""));
    return it==verbs.end()?labor::kind(p):Kind(ToggleBuilding+(it-verbs.begin()));
}
bool ready(unsigned k){
    if(k==SetDesignation)return designation::ready();
    if(civil::handles(k))return civil::ready(k);
    if(labor::handles(k))return labor::ready(k);
    return handles(k)&&localProfile(k)&&Pointer(base+layouts[k].table)==base+(k==EnactDecision?0x781640:0x1caf90)&&
        Pointer(base+factories[k-ToggleBuilding])==(k==EnactDecision?0x38b928ec8348ULL:0x30b928ec8348ULL)&&
        (k!=EnactDecision||decisionProfile());
}
// Local profile availability is per command. The peer's action bitmap and
// current turn permit are applied later, after the session is revalidated.
J annotateMenu(J page,bool single){
    if((page.contains("available")&&!yes(page,"available"))||!page.contains("rows")||!page.at("rows").is_array())return page;
    std::map<unsigned,bool> adapters;
    Id candidates{},wired{};
    auto describe=[&](J& row){
        const auto args=row.find("arguments");
        if(args==row.end()||!args->is_object()||!args->contains("action"))return;
        const auto verb=args->value("action","");
        const auto k=verb=="cancel_queue"?Cancel:verb=="raise_queue"?Raise:verb=="lower_queue"?Lower:kind(*args);
        const bool queue=k>=Cancel&&k<=Lower;
        if(!queue&&!handles(k))return;
        auto [it,inserted]=adapters.try_emplace(k,false);
        if(inserted)it->second=(single||mine(k))&&(queue?domestic::ready(k):ready(k));
        const bool local=it->second;
        ++candidates;
        if(local)++wired;
        row["native_adapter"]=local;
        if(single||!local){
            row["submission_supported"]=local;
            row["can_submit"]=!local||(row.contains("available")&&row.at("available")==false)?J(false):
                row.contains("native_valid")?J(row.at("native_valid")):J(nullptr);
        }
        if(!local)row["submission_reason"]="local_colony_action_adapter_unavailable";
    };
    for(auto& row:page.at("rows")){
        describe(row);
        if(row.contains("actions")&&row.at("actions").is_array())for(auto& option:row.at("actions"))describe(option);
    }
    if(candidates){
        page["native_adapter"]=wired!=0;
        page["native_adapter_scope"]="any_candidate_on_page";
        page["all_native_adapters_on_page"]=candidates==wired;
    }
    return page;
}
struct State {
    designation::Choice designationChoice;
    civil::Order civilOrder;
    labor::Job job;
    Planet p;
    Id target{InvalidId},zone{InvalidId},index{InvalidId},flags{};
    Ptr def{},lower{};
    std::string key;
    construction::BuildingSnapshot buildings;
    construction::DistrictLevels districts;
    Invocation invocation;
    std::vector<Id> queue;
    J cost;
};
Ptr building(Id id){return Resolve(base,sdk::db::CBuilding,sdk::rt::CBuilding_id,id);}
Ptr district(Id id){return Resolve(base,sdk::db::CDistrict,sdk::rt::CDistrict_id,id);}
Ptr lowerType(Ptr def){
    // EEE2A8 follows the first downgrade path all the way to its root.
    Ptr d=def;
    for(int i=0;d&&i<=100;++i){
        Id n=get(d+0x61c);
        if(!n)return d!=def&&!engine::DefinitionKey(d).empty()?d:0;
        if(n>65536)return 0;
        d=Pointer(Pointer(d+0x610));
    }
    return 0;
}
bool bindBuilding(State& s,Id id,Id zone,const construction::BuildingSnapshot& z){
    auto b=building(id);
    s.index=z.index(id);
    if(!b||s.index==InvalidId||!Read(b+0x1a8,s.flags)||(s.flags&0x80000000u))return false;
    s.target=id;s.zone=zone;s.buildings=z;
    s.def=Pointer(b+CBuilding::type);s.key=engine::DefinitionKey(s.def);
    // The same player confirmation dispatches either downgrade or demolition.
    // 11AED56..11AEDB8 favors downgrade unless the exact building is ruined.
    s.lower=s.flags&1?0:lowerType(s.def);
    return !s.key.empty();
}
bool findBuilding(State& s,Id id){
    auto zones=construction::ActiveZones(base,s.p);
    if(!zones||id==InvalidId)return false;
    for(auto& zone:*zones){
        auto z=construction::ReadBuildingSnapshot(base,s.p,"*",zone.id);
        if(z&&z->index(id)!=InvalidId)return bindBuilding(s,id,zone.id,*z);
    }
    return false;
}
bool findDistrict(State& s,Id id){
    auto d=district(id);
    if(!d||Pointer(d+0x18)!=s.p.colony)return false;
    s.def=Pointer(d+CDistrict::type);s.key=engine::DefinitionKey(s.def);s.target=id;
    auto levels=construction::ReadDistrictLevels(base,s.p,s.key);
    if(!levels||levels->by_id.size()!=1||!levels->by_id.contains(id)||!levels->total)return false;
    s.districts=std::move(*levels);
    return true;
}
bool decision(State& s,Ptr def){
    if(!def||!decisionProfile()||potential(def,{s.p.carrier_id,s.p.carrier_type},s.p.country_id)!=1)return false;
    s.def=def;s.key=engine::DefinitionKey(def);
    return !s.key.empty();
}
J args(const State& s,Kind k){
    if(k==SetDesignation)return s.designationChoice.args();
    if(civil::handles(k))return s.civilOrder.args(k);
    if(labor::handles(k))return s.job.args(k);
    J a={{"colony_id",s.p.colony_id},{"action",verbs[k-ToggleBuilding]},{"commit",true}};
    if(k==EnactDecision)a["decision_key"]=s.key;
    else if(k==RemoveDistrict)a["district_id"]=s.target;
    else {
        a["building_id"]=s.target;
        if(k==ToggleBuilding)a["building_enabled"]=bool(s.flags&2);
    }
    return a;
}
bool resolve(Id c,const J& a,Kind k,State& s){
    auto entry=construction::ResolveColony(base,c,num(a,"colony_id"));
    if(!entry.reason.empty())return false;
    s.p=std::move(entry.target);
    if(k==SetDesignation)return s.designationChoice.open(s.p)&&s.designationChoice.select(a);
    if(civil::handles(k))return s.civilOrder.bind(s.p,k,num(a,"pop_group_id"),num(a,"target_colony_id"));
    if(labor::handles(k))return s.job.bind(s.p,num(a,"job_id"))&&s.job.request(k,a);
    if(k==EnactDecision){
        Definitions d;
        return d.open()&&decision(s,d.find(a.value("decision_key","")));
    }
    if(k==RemoveDistrict)return findDistrict(s,num(a,"district_id"));
    return findBuilding(s,num(a,"building_id"));
}
bool allocate(const State& s,Kind k,Ptr& cmd)noexcept{
    __try{
        cmd=reinterpret_cast<Ptr(*)()>(base+factories[k-ToggleBuilding])();
        if(!cmd||Pointer(cmd)!=base+layouts[k].table)return false;
        auto fields=reinterpret_cast<Id*>(cmd+0x20);
        if(k==EnactDecision){
            if(fields[2]!=InvalidId||fields[4]!=InvalidId)return false;
            *reinterpret_cast<Ptr*>(fields)=s.def;
            fields[2]=s.p.carrier_id;fields[3]=s.p.carrier_type;fields[4]=s.p.country_id;
        }else if(k==RemoveDistrict){
            if(fields[0]!=InvalidId)return false;
            fields[0]=s.p.colony_id;
            *reinterpret_cast<Ptr*>(fields+2)=s.def;
        }else{
            if(fields[0]!=InvalidId||fields[1]!=InvalidId||fields[2]!=InvalidId)return false;
            if(k==ToggleBuilding){fields[0]=s.p.country_id;fields[1]=s.p.colony_id;fields[2]=s.target;}
            else {fields[0]=s.p.colony_id;fields[1]=s.target;fields[2]=s.p.country_id;}
        }
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool decode(Ptr cmd,Record& r){
    auto k=r.kind;
    if(k==SetDesignation)return designation::decode(cmd,r);
    if(civil::handles(k))return civil::decode(cmd,r);
    if(labor::handles(k))return labor::decode(cmd,r);
    if(!ready(k)||Pointer(cmd)!=base+layouts[k].table)return false;
    State s;
    if(k==EnactDecision){
        if(get(cmd+0x30)!=r.country)return false;
        Definitions d;
        auto def=Pointer(cmd+0x20);
        if(!d.open()||!def||d.find(engine::DefinitionKey(def))!=def)return false;
        auto colonies=construction::OwnedColonies(base,r.country);
        if(!colonies.readable)return false;
        for(auto& e:colonies.entries)if(e.reason.empty()&&e.target.carrier_id==get(cmd+0x28)&&e.target.carrier_type==(get(cmd+0x2c)&255)){
            if(s.p.colony)return false;
            s.p=e.target;
        }
        if(!s.p.colony||!decision(s,def))return false;
    }else{
        auto entry=construction::ResolveColony(base,r.country,get(cmd+(k==ToggleBuilding?0x24:0x20)));
        if(!entry.reason.empty())return false;
        s.p=entry.target;
        if(k==RemoveDistrict){
            auto def=Pointer(cmd+0x28);
            auto levels=construction::ReadDistrictLevels(base,s.p,engine::DefinitionKey(def));
            if(!levels||levels->by_id.size()!=1||!findDistrict(s,levels->by_id.begin()->first)||s.def!=def)return false;
        }else if(get(cmd+(k==ToggleBuilding?0x20:0x28))!=r.country||
            !findBuilding(s,get(cmd+(k==ToggleBuilding?0x28:0x24)))||
            (k!=ToggleBuilding&&((k==DowngradeBuilding)!=bool(s.lower)||construction::CanDemolish(base,s.def,s.p.colony)!=1)))return false;
    }
    r.method="set_domain_control";r.args=args(s,k);
    return true;
}
bool validate(const State& s,Kind k,Ptr& cmd,J& info){
    if(k==SetDesignation)return designation::validate(s.designationChoice,cmd,info);
    if(civil::handles(k))return civil::validate(s.p,s.civilOrder,k,cmd,info);
    if(labor::handles(k))return labor::validate(s.job,k,cmd,info);
    auto fail=[&](const char* why){info["reason"]=why;return false;};
    if(!ready(k))return fail("colony_command_profile_unavailable");
    if(k==DowngradeBuilding||k==RemoveBuilding){
        auto permitted=construction::CanDemolish(base,s.def,s.p.colony);
        info["can_demolish"]=permitted<0?J(nullptr):J(bool(permitted));
        if(permitted<0)return fail("demolition_trigger_unavailable");
        if(!permitted){info["native_valid"]=false;return fail("native_can_demolish_rejected");}
        if(k==DowngradeBuilding&&!s.lower)return fail("no_downgrade_target");
        if(k==RemoveBuilding&&s.lower)return fail("player_confirmation_would_downgrade");
    }
    if(k==EnactDecision){
        const bool inQueue=queued(s.def);
        info["queued"]=inQueue;
        info["cost_raw"]=price(s.p,s.def,&info);
        info["estimated_days"]=inQueue?J(nullptr):J(0);
        if(inQueue){
            std::int64_t required{},speed{};
            if(decisionTiming(s.p,s.def,required,speed)){
                info["work_required_raw"]=std::to_string(required);
                info["daily_progress_raw"]=std::to_string(speed);
                if(speed>0)info["estimated_days"]=required/speed+(required%speed!=0);
                info["estimate_excludes_queue_wait"]=true;
            }
        }
        if(!info.at("cost_raw").is_object())return fail("decision_quote_unavailable");
        if(inQueue&&!s.p.queue)return fail("decision_requires_queue");
    }
    if(!allocate(s,k,cmd))return fail("colony_command_unavailable");
    if(exchange::validate(cmd,k,info))return true;
    return fail(info.at("native_valid").is_null()?"colony_validation_unavailable":"colony_native_rejection");
}
bool prepare(Id c,const J& a,Ptr& cmd,J& info){
    auto k=kind(a);
    State s;
    if(!handles(k)||!yes(a,"commit")||!resolve(c,a,k,s)){
        info["reason"]="target_not_in_owned_colony_or_not_visible";
        if(labor::handles(k)&&s.job.obj&&s.job.id!=InvalidId){
            info["reason"]=k==FavoriteJob?"favorite_unchanged_or_not_available":"job_limit_unchanged_or_out_of_range";
            if(k!=FavoriteJob){info["current_limit_raw"]=s.job.current(k);info["maximum_limit_raw"]=s.job.maximum(k);}
        }
        return false;
    }
    if(args(s,k)!=a){
        info["reason"]=k==ToggleBuilding?"building_already_in_requested_state_or_arguments_changed":"colony_arguments_mismatch";
        return false;
    }
    if(!validate(s,k,cmd,info))return false;
    Record r{c,InvalidId,0,cmd,k};
    return decode(cmd,r)&&r.args==a;
}
bool prior(Record& r,State& s,charge::Snapshot& funds){
    if(!resolve(r.country,r.args,r.kind,s)||args(s,r.kind)!=r.args)return false;
    if(civil::handles(r.kind)){
        auto q=civil::quote(s.p,s.civilOrder,r.kind,r.identity);
        if(q.is_null())return false;
        s.civilOrder.cost=q.at("cost_raw");
        funds=charge::Read(base,world(),r.country);
        return true;
    }
    if(r.kind!=EnactDecision)return true;
    s.cost=price(s.p,s.def);
    if(!s.cost.is_object())return false;
    funds=charge::Read(base,world(),r.country);
    if(!queued(s.def)){
        if(!install())return false;
        s.invocation={s.def,s.p.carrier,r.country};return true;
    }
    if(!decisions::install())return false;
    auto list=construction::ReadQueue(base,s.p);
    if(!list)return false;
    for(auto& item:*list)s.queue.push_back(item.item_id);
    return true;
}
bool result(Record& r,const State& s,const charge::Snapshot& funds){
    auto& e=r.effect;
    e["action"]=r.args.at("action");
    e["colony_id"]=s.p.colony_id;
    e["carrier_id"]=s.p.carrier_id;
    e["carrier_type"]=s.p.carrier_type;
    auto found=construction::RevalidateColony(base,r.country,s.p.colony_id,s.p.owned_slot);
    const auto& p=found.target;
    const bool same=found.reason.empty()&&p.carrier==s.p.carrier&&p.colony==s.p.colony&&p.carrier_id==s.p.carrier_id;
    if(r.kind==EnactDecision){
        e["decision_key"]=s.key;e["cost_raw"]=s.cost;
        auto charges=charge::Compare(funds,charge::Read(base,world(),r.country),s.cost);
        for(auto key:{"charge_matches_quote","stockpile_delta_raw","unquoted_delta_raw","charge_window"})
            if(charges.contains(key))e[key]=charges.at(key);
        if(s.invocation.def){
            if(!s.invocation.returned)return false;
            e["decision_effect_returned"]=true;e["queued"]=false;e["completed"]=true;
            e["colony_still_owned"]=same;
            return true;
        }
        if(!same||p.queue_id!=s.p.queue_id)return false;
        auto list=construction::ReadQueue(base,p);
        if(!list||list->size()!=s.queue.size()+1)return false;
        for(size_t i=0;i<s.queue.size();++i)if(list->at(i).item_id!=s.queue[i])return false;
        auto& q=list->back();
        auto item=Resolve(base,sdk::db::CConstructionQueueItem,8,q.item_id);
        auto action=Pointer(item+CConstructionQueueItem::back);
        if(!item||!action||get(item+CConstructionQueueItem::queue)!=p.queue_id||q.paying_country_id!=r.country||
           Pointer(action)!=base+0x2584930||Pointer(action+8)!=s.def||get(action+0x10)!=p.carrier_id||
           (get(action+0x14)&255)!=p.carrier_type)return false;
        e.update({{"queued",true},{"queue_id",p.queue_id},{"queue_item_id",q.item_id},{"queue_append_confirmed",true},
            {"work_done_raw",q.progress?J(std::to_string(*q.progress)):J(nullptr)},
            {"work_required_raw",q.progress_needed?J(std::to_string(*q.progress_needed)):J(nullptr)}});
        // The enqueue window may contain other script-side resource changes.
        // A quote alone cannot identify the debit belonging to this item.
        const auto reserved=starbase::Reserved(base,item);
        const bool paid=reserved.is_object()&&!reserved.empty()&&reserved==s.cost&&
            yes(charges,"charge_matches_quote")&&charges.at("stockpile_delta_raw")==reserved;
        e["reserved_resources_raw"]=reserved;
        e["charge_confirmed"]=paid;
        e["charge_raw"]=paid?reserved:J(nullptr);
        decisions::watch(p,q.item_id,action,s.key);
        return true;
    }
    if(!same)return false;
    if(r.kind==SetDesignation)return designation::result(p,s.designationChoice,e);
    if(civil::handles(r.kind))return civil::result(p,s.civilOrder,r.kind,funds,e);
    if(labor::handles(r.kind))return labor::result(p,s.job,r.kind,e);
    if(r.kind==RemoveDistrict){
        auto levels=construction::ReadDistrictLevels(base,p,s.key);
        if(!levels)return false;
        auto change=levels->increase(s.districts);
        if(!change||change->id!=s.target)return false;
        e.update({{"district_id",s.target},{"district_key",s.key},{"previous_level",change->after},{"level",change->before}});
    }else{
        auto z=construction::ReadBuildingSnapshot(base,p,s.key,s.zone);
        if(!z||z->district_id!=s.buildings.district_id||z->slot_id!=s.buildings.slot_id)return false;
        e.update({{"building_id",s.target},{"building_key",s.key},{"zone_id",s.zone},{"building_index",s.index}});
        if(r.kind==ToggleBuilding){
            Id flags{};
            auto b=building(s.target);
            if(!b||Pointer(b+CBuilding::type)!=s.def||z->member_order!=s.buildings.member_order||
               !Read(b+0x1a8,flags)||(flags^s.flags)!=2)return false;
            e["enabled_before"]=!(s.flags&2);
            e["building_enabled"]=!(flags&2);
        }else {
            if(z->index(s.target)!=InvalidId)return false;
            auto expected=s.buildings.ids;
            std::erase(expected,s.target);
            if(r.kind==DowngradeBuilding){
                if(s.index>=z->member_order.size())return false;
                auto next=z->member_order[s.index];
                if(next==InvalidId||Pointer(building(next)+CBuilding::type)!=s.lower)return false;
                expected.push_back(next);std::ranges::sort(expected);
                e["result_building_id"]=next;e["result_building_key"]=engine::DefinitionKey(s.lower);
            }
            if(expected!=z->ids)return false;
            e["other_zone_buildings_preserved"]=true;
        }
    }
    e["completed"]=true;
    return true;
}
// One preparation path for a colony, a base's effective shared queue and
// the individual ships already paid for by a reinforcement command.
void queueOptions(Id country,Id id,Id pos,Id length,bool single,J& row,J& page){
    row["actions"]=J::array();
    row["management_actions"]=J::array();
    row["management_method"]="set_domain_control";
    for(auto k:{Cancel,Raise,Lower}){
        if((k==Raise&&!pos)||(k==Lower&&pos+1==length))continue;
        const auto action=domestic::verbs[k-Policy];
        J a={{"action",action},{"queue_item_id",id}};
        J candidate={{"action",action},{"arguments",a},{"native_valid",nullptr}};
        exchange::Preview command{k};
        if((!single&&!mine(k))||!domestic::queueCommand(country,id,k,command.cmd))
            candidate["reason"]="queue_command_unavailable";
        else if(!exchange::validate(command.cmd,k,candidate))
            candidate["reason"]=candidate.at("native_valid").is_null()?"queue_validation_unavailable":"queue_native_rejection";
        if(candidate.at("native_valid").is_null())page["readback_complete"]=false;
        if(yes(candidate,"native_valid"))row["management_actions"].push_back(action);
        row["actions"].push_back(std::move(candidate));
    }
}
J queuePage(const Planet& p,Id item,Id offset,Id limit,bool single){
    auto out=construction::QueuePage(base,p,item,offset,std::min(12u,limit));
    if(!yes(out,"available"))return out;
    auto queueLength=num(out,"queue_length");
    for(auto& row:out.at("rows")){
        auto id=num(row,"queue_item_id"),pos=num(row,"position");
        auto obj=Resolve(base,sdk::db::CConstructionQueueItem,8,id);
        if(!obj||get(obj+CConstructionQueueItem::queue)!=p.queue_id||
           get(obj+CConstructionQueueItem::paying_country)!=p.country_id||pos>=queueLength||queueLength==InvalidId){
            row["actions"]=J::array();row["reason"]="queue_item_owner_or_position_unverified";
            out["readback_complete"]=false;continue;
        }
        row["reserved_resources_raw"]=starbase::Reserved(base,obj);
        queueOptions(p.country_id,id,pos,queueLength,single,row,out);
    }
    return out;
}
J page(Id c,const J& query,bool single){
    auto fail=[](const char* why){return J{{"available",false},{"reason",why}};};
    const bool byPlanet=query.contains("planet_id");
    const auto selector=num(query,byPlanet?"planet_id":"colony_id"),offset=query.contains("offset")?num(query,"offset"):0;
    const auto limit=query.contains("limit")?num(query,"limit"):16;
    const auto section=query.value("section",query.contains("decision_key")?"decisions":"buildings");
    if((query.contains("period")&&(section!="demographics"||
          (query.at("period")!="current"&&query.at("period")!="last")))||
       (query.contains("species_id")&&(section!="demographics"||num(query,"species_id")==InvalidId||offset)))
        return fail("colony_demographic_selector_mismatch");
    if((query.contains("deposit_id")&&(section!="features"||num(query,"deposit_id")==InvalidId||offset))||
       (query.contains("modifier_offset")&&(!query.contains("deposit_id")||num(query,"modifier_offset")>65536)))
        return fail("feature_detail_requires_one_deposit");
    for(const auto* field:{"queue_item_id","district_id","zone_slot_id","zone_id","building_id"}){
        if(!query.contains(field))continue;
        const std::string_view name(field);
        if(num(query,field)==InvalidId||
           (name=="queue_item_id"&&(section!="queue"||offset))||
           (name=="zone_slot_id"&&(section!="zones"||offset))||
           (name=="district_id"&&section!="zones"&&section!="districts")||
           ((name=="building_id"||name=="zone_id")&&section!="buildings"))
            return fail("colony_section_selector_mismatch");
    }
    const bool exactJob=query.contains("job_id"),exactGroup=section=="population"&&query.contains("pop_group_id");
    if(query.contains("stratum_offset")&&(exactJob||section!="jobs"||num(query,"stratum_offset")>16384))
        return fail("stratum_page_requires_colony_jobs");
    if((exactJob&&(section!="jobs"||num(query,"job_id")==InvalidId||offset))||
       (query.contains("assignment_offset")&&(!(exactJob||exactGroup)||num(query,"assignment_offset")>16384)))
        return fail("assignment_page_requires_one_job_or_pop_group");
    for(const auto* key:{"workforce_limit_raw","automated_workforce_limit_raw"})if(query.contains(key)){
        const auto& v=query.at(key);
        if(!exactJob||!v.is_number_integer()||v<0||v>9007199254740991LL)return fail("job_limit_requires_one_job_and_absolute_raw_limit");
    }
    if(!limit||limit>32||offset==InvalidId||selector==InvalidId||byPlanet==query.contains("colony_id")||
       (exactGroup&&(offset||num(query,"pop_group_id")==InvalidId))||
       (section!="resettlement"&&((!exactGroup&&query.contains("pop_group_id"))||query.contains("target_colony_id")))||
       (section!="decisions"&&query.contains("decision_key")))return fail("use_one_colony_id_or_planet_id_section_offset_limit");
    auto entry=byPlanet?construction::ResolvePlanet(base,c,selector):construction::ResolveColony(base,c,selector);
    if(!entry.reason.empty()||!entry.target.colony||entry.target.country_id!=c)return fail("colony_not_owned");
    const auto& p=entry.target;
    const auto colony=p.colony_id;
    if(section=="demographics")return colony_statistics::Demographics(base,p,query.value("period","last")=="current",
        num(query,"species_id"),offset,limit);
    if(section=="queue")return annotateMenu(queuePage(p,num(query,"queue_item_id"),offset,limit,single),single);
    if(section=="zones")return construction::SlotPage(base,p,num(query,"district_id"),num(query,"zone_slot_id"),offset,limit);
    if(section=="features")return construction::PlanetFeatures(base,p,offset,std::min(limit,8u),
        num(query,"deposit_id"),query.contains("modifier_offset")?num(query,"modifier_offset"):0);
    auto initial=world();
    J rows=J::array(),workforce=nullptr;
    Id count{},unreadable{};
    auto add=[&](const State& s,Kind k){
        if(count++<offset||rows.size()>=limit)return;
        auto a=args(s,k);a.erase("commit");
        J row={{"arguments",a},{"native_valid",nullptr},{"colony_id",colony},{"action",a.at("action")}};
        row["localized_name"]=labor::localized(s.key);
        if(k==EnactDecision){
            row["decision_key"]=s.key;
            if(query.contains("decision_key"))row["localized_description"]=labor::localized(s.key+"_desc");
        }
        else if(k==RemoveDistrict){
            row.update({{"planet_id",p.planet_id},{"district_id",s.target},{"district_key",s.key},{"level",s.districts.total}});
            auto slots=get(district(s.target)+CDistrict::zone_slots);
            row["zone_slot_count"]=slots<=16384?J(slots):J(nullptr);
        }else{
            row.update({{"building_id",s.target},{"zone_id",s.zone},{"building_key",s.key},
                        {"zone_slot_id",s.buildings.slot_id},{"zone_slot_index",s.buildings.slot_index},
                        {"building_index",s.index},{"building_enabled",!(s.flags&2)},{"district_id",s.buildings.district_id},
                        {"ruined",bool(s.flags&1)},{"planet_id",p.planet_id}});
            if(k==DowngradeBuilding&&s.lower)row["result_building_key"]=engine::DefinitionKey(s.lower);
        }
        exchange::Preview preview{k};
        row["available"]=validate(s,k,preview.cmd,row);
        rows.push_back(std::move(row));
    };
    State s;s.p=p;
    if(section=="designations"){
        if(!designation::menu(p,offset,limit,count,unreadable,rows))return fail("designation_menu_unavailable");
    }else if(section=="production"){
        if(!civil::production(p,offset,limit,count,unreadable,rows))return fail("colony_production_unavailable");
    }else if(section=="ascension"||section=="resettlement"){
        if(!civil::menu(p,query,section=="ascension"?AscendColony:ResettlePop,offset,limit,count,unreadable,rows))
            return fail("colony_target_or_pop_group_unavailable");
    }else if(section=="jobs"||section=="population"){
        labor::Refs refs;
        bool jobs=section=="jobs";
        if(!refs.open(p,jobs))return fail("colony_population_unavailable");
        std::vector<Id> roster,visible;
        std::set<Id> seen;
        if(!refs.snapshot(roster))return fail("colony_population_roster_unavailable");
        labor::Workforce totals;
        const auto selected=jobs?num(query,"job_id"):num(query,"pop_group_id");
        visible.reserve(refs.count);
        for(Id id:roster){
            if(selected!=InvalidId&&id!=selected)continue;
            if(id==InvalidId||!seen.insert(id).second){
                if(selected!=InvalidId)return fail(jobs?"owned_job_not_unique_or_unavailable":"owned_pop_group_not_unique_or_unavailable");
                ++unreadable;continue;
            }
            if(jobs){
                labor::Job j;
                if(!j.load(p,id,false)){++unreadable;continue;}
                if(j.dormant(p))continue;
                if(!exactJob)totals.add(j);
            }else if(!labor::group(p,id)){++unreadable;continue;}
            visible.push_back(id);
        }
        if(jobs&&!exactJob){
            const auto from=query.contains("stratum_offset")?num(query,"stratum_offset"):0;
            if(from>totals.strata.size())return fail("stratum_page_out_of_range");
            workforce=totals.view(unreadable,from);
        }
        count=static_cast<Id>(visible.size());
        if(selected!=InvalidId&&count!=1)return fail(jobs?"owned_job_not_unique_or_unavailable":"owned_pop_group_not_unique_or_unavailable");
        for(Id i=offset;i<count&&i-offset<limit;++i){
            auto id=visible[i];
            auto row=jobs?labor::pageRow(p,id,query):labor::population(p,id);
            if(row.is_null()){++unreadable;continue;}
            if(exactGroup&&!labor::assignedJobs(p,id,query.contains("assignment_offset")?num(query,"assignment_offset"):0,row))
                return fail("colony_assignment_scope_changed");
            if((jobs||exactGroup)&&!row.value("assignment_page_complete",false))++unreadable;
            rows.push_back(std::move(row));
        }
        if(!refs.unchanged(roster))return fail("colony_population_roster_changed");
    }else if(section=="buildings"){
        bool complete=false;
        auto zones=construction::ActiveZones(base,p,{},&complete);
        if(!zones)return fail("active_zones_unavailable");
        if(!complete)++unreadable;
        for(auto& zone:*zones){
            if(query.contains("zone_id")&&num(query,"zone_id")!=zone.id)continue;
            auto z=construction::ReadBuildingSnapshot(base,p,"*",zone.id);
            if(!z){++unreadable;continue;}
            for(auto id:z->member_order)if(id!=InvalidId){
                if(query.contains("building_id")&&num(query,"building_id")!=id)continue;
                if(!bindBuilding(s,id,zone.id,*z)){++unreadable;continue;}
                add(s,ToggleBuilding);
                add(s,s.lower?DowngradeBuilding:RemoveBuilding);
            }
        }
    }else if(section=="districts"){
        auto refs=Pointer(p.colony+0x88);
        auto n=get(p.colony+CColony::districts);
        if(n>16384||(!refs&&n))return fail("owned_districts_unavailable");
        for(Id i=0;i<n;++i){
            Id id=get(refs+i*4);
            if(id==InvalidId)continue;
            if(query.contains("district_id")&&num(query,"district_id")!=id)continue;
            if(!findDistrict(s,id)){
                // A zero-level district can still expose real specialization
                // slots. Preserve the row even when there is nothing to remove.
                auto d=district(id);
                if(!d||Pointer(d+0x18)!=p.colony){++unreadable;continue;}
                auto level=get(d+CDistrict::level),slots=get(d+CDistrict::zone_slots);
                auto key=engine::DefinitionKey(Pointer(d+CDistrict::type));
                if(level>INT32_MAX||slots>16384||key.empty()){++unreadable;continue;}
                if(level)++unreadable;
                if(count++>=offset&&rows.size()<limit)rows.push_back({{"planet_id",p.planet_id},{"colony_id",colony},
                    {"district_id",id},{"district_key",key},{"localized_name",labor::localized(key)},
                    {"level",level},{"zone_slot_count",slots},{"reason",level?"district_removal_target_ambiguous":"no_district_level"}});
                continue;
            }
            add(s,RemoveDistrict);
        }
    }else if(section=="decisions"){
        Definitions d;
        if(!d.open()||!decisionProfile())return fail("decision_profile_unavailable");
        auto key=query.value("decision_key","");
        for(Id i=0;i<d.count;++i){
            auto def=Pointer(d.data+i*sizeof(Ptr));
            if(!def){++unreadable;continue;}
            if(!key.empty()&&key!=engine::DefinitionKey(def))continue;
            auto shown=potential(def,{p.carrier_id,p.carrier_type},c);
            if(shown<0){++unreadable;continue;}
            if(!shown)continue;
            s.def=def;s.key=engine::DefinitionKey(def);
            if(s.key.empty()){++unreadable;continue;}
            add(s,EnactDecision);
        }
    }else return fail("unknown_colony_management_section");
    auto check=construction::RevalidateColony(base,c,colony,p.owned_slot);
    if(world()!=initial||!check.reason.empty()||check.target.colony!=p.colony||check.target.carrier!=p.carrier)
        return fail("colony_scope_changed");
    J out={{"available",true},{"country_id",c},{"colony_id",colony},{"planet_id",p.planet_id},{"carrier_id",p.carrier_id},
        {"carrier_type",p.carrier_type},{"section",section},{"offset",offset},{"limit",limit},
        {"unreadable_targets",unreadable},{"readback_complete",unreadable==0},
        {"rows",std::move(rows)},{"row_count",count},{"total_count",count},
        {"next_offset",offset<count&&count-offset>limit?J(offset+limit):J(nullptr)}};
    if(query.contains("decision_key")&&!count)out["reason"]=unreadable?"decision_visibility_unavailable":"decision_not_in_player_menu";
    if(!count&&(query.contains("district_id")||query.contains("building_id")||query.contains("zone_id")))
        out["reason"]=unreadable?"owned_structure_unverified":"owned_structure_or_building_list_empty";
    if(!workforce.is_null())out["workforce_summary"]=std::move(workforce);
    return annotateMenu(std::move(out),single);
}
}
