// Only the simulation thread reads live queues. The raw native pointers
// used by this sampler never leave the current callback.
struct BuildWatch {
    Id owner{},source{},serial{},queue{},item{},colony{},carrier{},ship{},zone{},building{};
    std::string type,key;
    Id start{},deposit{InvalidId};
    bool district{},primed{},terminal{},contested{};
    std::vector<Id> existing;
    std::optional<construction::DistrictLevels> levels;
    std::vector<Id> members;
    std::optional<construction::BuildingSnapshot> sourceRoster;
    Id districtRef{InvalidId};
    std::optional<construction::ZoneSite> priorSite;
    std::optional<construction::DistrictSource> origin;
    J sample=nullptr,peer=nullptr,dual=nullptr,resume=nullptr;
    bool same(const J& row) const{
        return number(row,"source")==source&&number(row,"sequence")==serial&&
            number(row,"queue_id")==queue&&number(row,"queue_item_id")==item&&
            number(row,"country_id")==owner&&number(row,"colony_id")==colony&&
            number(row,"carrier_id")==carrier&&row.value("construction_type","")==type&&
            (deposit!=InvalidId?number(row,"deposit_id")==deposit:row.value("construction_key","")==key)&&(!origin||(number(row,"source_district_id")==origin->id&&row.value("previous_district_key","")==origin->key))&&
            (type!="zone"||(number(row,"zone_slot_id")==zone&&number(row,"district_id")==districtRef))&&
            (district||type=="zone"||deposit!=InvalidId||number(row,"zone_id")==zone)&&
            (building==InvalidId||number(row,row.contains("old_building_id")?"old_building_id":"building_id")==building)&&
            (number(row,"ship_id")==ship);
    }
    void compare(){
        if(terminal&&!sample.is_null()&&sample==peer&&yes(sample,"entity_delta_observed"))dual=sample;
    }
    void observe(){
        if(terminal||targetCountry()!=owner)return;
        auto entry=construction::RevalidateColony(base,owner,colony,0);
        const auto& p=entry.target;
        if(!entry.reason.empty()||p.country_id!=owner||p.colony_id!=colony||p.queue_id!=queue||
           p.carrier_id!=carrier||(p.ship?p.carrier_id:InvalidId)!=ship)return;
        auto list=construction::ReadQueue(base,p);
        if(!list)return;
        bool present=false;
        std::optional<std::int64_t> progress,needed;
        for(const auto& x:*list){
            const bool sameKey=x.colony_id==colony&&(deposit!=InvalidId?x.type==type&&x.deposit_id==deposit:
                x.key==key&&(district?(x.type=="district"||x.type=="replace_district"):x.zone_id==zone));
            if(origin&&x.item_id!=item&&(x.key==origin->key||x.previous_district_key==origin->key||x.previous_district_key==key))contested=true;
            if(type=="zone"&&x.type=="zone"&&x.zone_id==zone&&x.item_id!=item)contested=true;
            if(x.item_id==item){
                if(origin&&(x.zone_id!=origin->id||x.previous_district_key!=origin->key))return;
                if(type=="zone"&&x.district_id!=districtRef)return;
                if(present||!sameKey||x.type!=type||x.paying_country_id!=owner||x.building_id!=building)return;
                present=true;
                progress=x.progress;needed=x.progress_needed;
            }else if(sameKey||x.type=="unknown")contested=true;
        }
        std::optional<Id> built;
        std::optional<construction::DistrictLevels> current;
        std::optional<construction::BuildingSnapshot> snap;
        std::optional<construction::ZoneSite> site;
        if(deposit!=InvalidId){
            const auto blocker=construction::ReadBlocker(base,p,deposit);
            if(!blocker)return;
            built=*blocker?1u:0u;
        }else if(type=="zone"){
            site=construction::OwnedZoneSlot(base,p,zone);
            if(!site||site->district!=districtRef||(priorSite&&!site->SameTarget(*priorSite)))return;
            built=site->zone!=InvalidId&&site->key==key?1u:0u;
            if(priorSite&&present&&(site->zone!=priorSite->zone||site->key!=priorSite->key))contested=true;
        }else if(district){
            current=construction::ReadDistrictLevels(base,p,key);
            if(!current)return;
            built=current->total;
        }else{
            snap=construction::ReadBuildingSnapshot(base,p,key,zone);
            if(!snap||!snap->all_typed)return;
            built=static_cast<Id>(snap->matching_ids.size());
        }
        if(!primed){
            if(!present)return;
            primed=true;start=*built;
            if(snap){existing=snap->matching_ids;members=snap->ids;if(building!=InvalidId)sourceRoster=snap;}
            if(current)levels=current;
            if(site)priorSite=site;
        }
        if(present&&start!=*built)contested=true;
        if(origin&&present&&!origin->unchanged(base,p))contested=true;
        J row={{"country_id",owner},{"source",source},{"sequence",serial},{"queue_id",queue},{"queue_item_id",item},
            {"colony_id",colony},{"carrier_id",carrier},{"construction_type",type},{"construction_key",key},
            {"before_count",start},{"after_count",*built},
            {"item_present",present},{"ambiguous",contested},{"entity_delta_observed",false}};
        if(zone!=InvalidId&&type!="zone")row["zone_id"]=zone;
        if(building!=InvalidId)row["old_building_id"]=building;
        if(progress)row["last_progress_raw"]=std::to_string(*progress);
        if(needed)row["progress_needed_raw"]=std::to_string(*needed);
        bool changed=!present&&!contested&&(deposit!=InvalidId?start==1&&*built==0:*built>start&&*built-start==1);
        if(deposit!=InvalidId){
            row["deposit_id"]=deposit;
            row.erase("construction_key");
            if(changed)row["blocker_cleared"]=true;
        }
        if(ship!=InvalidId)row["ship_id"]=ship;
        row["carrier_type"]=ship!=InvalidId?"ship":"planet";
        row["planet_class"]=engine::DefinitionKey(Pointer(p.carrier+sdk::ent::CColonyCarrier::planet_class));
        if(site&&priorSite){
            row.update({{"zone_slot_id",site->slot},{"district_id",site->district},{"zone_slot_index",site->index},
                {"previous_zone_id",priorSite->zone==InvalidId?J(nullptr):J(priorSite->zone)},
                {"previous_zone_key",priorSite->key},{"zone_id",site->zone==InvalidId?J(nullptr):J(site->zone)}});
        }
        if(changed&&current){
            auto gain=levels?levels->increase(*current):std::nullopt;
            if(!gain)changed=false;
            else row.update({{"district_id",gain->id},{"district_level_before",gain->before},{"district_level_after",gain->after}});
        }
        if(origin){
            row.update({{"source_district_id",origin->id},{"previous_district_key",origin->key},{"source_level_before",origin->level}});
            if(changed){
                changed=origin->reduced(base,p);
                if(changed)row["source_level_after"]=origin->level-1;
            }
        }
        if(sourceRoster&&snap&&building!=InvalidId){
            auto next=construction::UpgradeResult(*sourceRoster,*snap,building,type);
            changed=!present&&!contested&&next.has_value();
            if(changed){
                row.update({{"new_building_id",*next},{"building_key_confirmed",true},
                    {"district_id",snap->district_id},{"zone_slot_id",snap->slot_id},{"zone_slot_index",snap->slot_index},
                    {"building_slot_index",snap->index(*next)}});
                if(type=="repair_building")row["ruin_cleared"]=true;
            }
        }else if(changed&&snap){
            auto& ids=snap->matching_ids;
            changed=std::includes(ids.begin(),ids.end(),existing.begin(),existing.end());
            std::vector<Id> added;
            std::set_difference(ids.begin(),ids.end(),existing.begin(),existing.end(),std::back_inserter(added));
            changed=changed&&added.size()==1;
            if(changed&&building!=InvalidId&&added.front()!=building&&
               std::binary_search(snap->ids.begin(),snap->ids.end(),building))changed=false;
            if(changed&&building==InvalidId&&(snap->ids.size()!=members.size()+1||
               !std::ranges::includes(snap->ids,members)||std::ranges::binary_search(members,added.front())))changed=false;
            if(changed){
                row.update({{"new_building_id",added.front()},{"building_key_confirmed",true},
                    {"district_id",snap->district_id},{"zone_slot_id",snap->slot_id},{"zone_slot_index",snap->slot_index},
                    {"building_slot_index",snap->index(added.front())}});
            }
        }
        row["entity_delta_observed"]=changed;
        // Close the observation window on first verified exit. A later,
        // unrelated build with the same key must never settle this item.
        if(!present&&!changed)row["readback_limit"]=contested?"overlapping_queue_target":"queue_exit_without_matching_entity_delta";
        sample=std::move(row);terminal=!present;
        compare();
    }
};
std::deque<BuildWatch> constructionWatches;
std::size_t nextBuild{};
void trackConstruction(const Witness& w,bool rejoining=false){
    auto& e=w.data;
    BuildWatch watch;
    watch.source=w.source;watch.serial=w.sequence;watch.owner=w.country;
    watch.queue=number(e,"queue_id");watch.item=number(e,"item_id");watch.colony=number(e,"colony_id");
    watch.carrier=number(e,"carrier_id");watch.ship=number(e,"ship_id");watch.zone=number(e,"zone_id");watch.building=number(e,"building_id");
    watch.type=e.at("construction_type");watch.key=e.at("construction_key");watch.district=watch.type=="district";
    if(watch.type==construction::BlockerAction){
        watch.deposit=number(e,"deposit_id");
        if(watch.deposit==InvalidId)return;
    }
    if(watch.type=="replace_district"){
        auto entry=construction::ResolveColony(base,watch.owner,watch.colony);
        if(!entry.reason.empty())return;
        watch.origin=construction::ReplacementSource(base,entry.target,number(e,"source_district_id"));
        if(!watch.origin||watch.origin->key!=e.value("previous_district_key",""))return;
        watch.district=true;
    }
    if(watch.type=="zone"){watch.zone=number(e,"zone_slot_id");watch.districtRef=number(e,"district_id");}
    watch.observe();
    if(rejoining){
        // Seed a new observation only from the exact paid item still present
        // locally. A missing queue after a gap is not evidence of delivery.
        if(!watch.primed||watch.terminal||!watch.same(e))return;
        if(isHost)watch.resume=e;
        if(constructionWatches.size()>=64){
            const auto done=std::ranges::find_if(constructionWatches,[](const auto& x){
                return x.terminal&&(!isHost||!x.dual.is_null());
            });
            if(done==constructionWatches.end())return;
            constructionWatches.erase(done);
        }
    }
    if(constructionWatches.size()>=64)constructionWatches.pop_front();
    constructionWatches.push_back(std::move(watch));
}
// Read-only observation ticket; contains neither an executable command
// nor a claimed result. Both clients revalidate the colony and native item.
void resumeConstruction(const J& row){
    if(!row.is_object()||number(row,"country_id")!=targetCountry())return;
    for(auto key:{"source","sequence","queue_id","queue_item_id","colony_id","carrier_id","country_id"})
        if(number(row,key)==InvalidId)return;
    for(auto key:{"construction_type","construction_key"})
        if(!row.contains(key)||!row.at(key).is_string())return;
    if(row.contains("previous_district_key")&&!row.at("previous_district_key").is_string())return;
    if(std::ranges::any_of(constructionWatches,[&](const auto& w){return w.same(row);}))return;
    Witness w;
    w.country=number(row,"country_id");w.source=number(row,"source");w.sequence=number(row,"sequence");
    w.data=J::object();
    for(auto key:{"country_id","source","sequence","queue_id","queue_item_id","colony_id","carrier_id",
                  "construction_type","construction_key","ship_id","zone_id","building_id","deposit_id",
                  "source_district_id","previous_district_key","zone_slot_id","district_id"})
        if(row.contains(key))w.data[key]=row.at(key);
    w.data["item_id"]=row.at("queue_item_id");
    trackConstruction(w,true);
}

// Both functions run under the same native collector lock as observation.
// Keep the read-only ticket, matching and evidence projection together.
void pairBuildEvidence(const J& events,J* operation){
    if(!isHost){
        if(!operation)for(const auto& row:events)if(row.contains("construction_resume")){
            resumeConstruction(row.at("construction_resume"));
            break;
        }
        return;
    }
    if(operation&&yes(*operation,"prior_pair")&&operation->value("method","")=="queue_construction"&&
       yes(*operation,"execution_verified")&&yes(*operation,"queue_item_confirmed")&&
       yes(*operation,"queued_effect_verified")&&!yes(*operation,"completion_confirmed")&&
       !yes(*operation,"cancellation_confirmed")){
        resumeConstruction(*operation);
        (*operation)["rejoin_observation"]="original_item_not_reobserved";
    }
    for(auto& w:constructionWatches){
        if(operation){
            if(operation->value("method","")!="queue_construction"||!yes(*operation,"execution_verified")||
               yes(*operation,"completion_confirmed")||yes(*operation,"cancellation_confirmed")||!w.same(*operation))continue;
            if(yes(*operation,"prior_pair"))
                (*operation)["rejoin_observation"]=w.peer.is_null()?"host_only":"both_observers";
            (*operation)["construction_readback"]={{"local",w.sample},{"peer",w.peer},{"same_entity_delta",!w.dual.is_null()},
                {"basis","unique_queue_item_exit_and_matching_entity_gain"},{"direct_builder_attribution",false}};
            if(w.sample.is_object()){
                for(auto key:{"last_progress_raw","progress_needed_raw","readback_limit"})
                    if(w.sample.contains(key))(*operation)[key]=w.sample.at(key);
                if(w.terminal&&w.dual.is_null())(*operation)["lifecycle_phase"]="queue_exit_unconfirmed";
            }
            return;
        }
        if(!w.dual.is_null())continue;
        const J* match=nullptr;
        for(const auto& r:events)if(r.contains("construction_follow")&&w.same(r.at("construction_follow"))){
            if(match){match=nullptr;break;}
            match=&r.at("construction_follow");
        }
        if(match){w.peer=*match;w.resume=nullptr;w.compare();}
    }
}
void collectBuildEvidence(J& result){
    if(!constructionWatches.empty()){
        auto& w=constructionWatches[nextBuild++%constructionWatches.size()];
        w.observe();
        if(isHost&&!w.terminal&&w.resume.is_object())result.push_back({{"construction_resume",w.resume}});
        if(!isHost&&w.sample.is_object())result.push_back({{"construction_follow",w.sample}});
    }
}
