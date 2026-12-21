// Included after CommandOwner. Each candidate came from one already scoped
// page. The same native payload and slot 8 are used by the business action.
// This query does not publish, post or execute any command.
namespace {
namespace civic_query {
using Table=tradition_quote::Table;
int check(Ptr command,unsigned kind,void* message=nullptr) noexcept {
    __try{return reinterpret_cast<bool(*)(Ptr,void*)>(base+layouts[kind].check)(command,message)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
int condition(Ptr method,Ptr first,Ptr second,void* message) noexcept {
    __try{return reinterpret_cast<bool(*)(Ptr,Ptr,void*)>(base+method)(first,second,message)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
// 8052A7/8052B4 use one unit in native fixed-point and the resolved CLeader.
bool measureLeader(Ptr image,Ptr leader,Table& table) noexcept {
    if(!leader||Pointer(image+0x8052b4)!=0x8e8b490004a587e8ULL)return false;
    __try{
        reinterpret_cast<void(*)(Ptr,Table*,Id,void*)>(image+0x84f840)(leader,&table,100000,nullptr);
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// 79C28B/79C292 run the native validation + price calculation on a table
// initialized exactly like the stack price in 79C1F0.
bool measureApproach(Ptr image,Ptr command,Table& table) noexcept {
    if(!command||Pointer(image+0x79c292)!=0x8b4890000002a9e8ULL)return false;
    __try{return reinterpret_cast<bool(*)(Ptr,Table*,void*)>(image+0x79c540)(command,&table,nullptr);}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool readScope(Ptr image,Id c,bool pairedRead){
    return (pairedRead?image&&image==base&&c==targetCountry()&&fleet_native::FrameReady(image):soloFrame(image))&&
        authority::Actor(image,c,actor(c));
}
J appointment(Id c,const J& args,Ptr cmd,const char* failure,bool pairedRead=false){
    J r={{"native_valid",nullptr},{"reason",failure?J(failure):J(nullptr)}};
    const auto* role=posts::role(args.value("action",""));
    if(!role||!readScope(base,c,pairedRead)||!posts::ready())return r;
    const std::string_view why=failure?failure:"";
    if(why=="native_incumbent_assignment_rejected"||why=="incumbent_assignment_cooldown"){
        const auto who=num(args,role->remove?"leader_id":"replace_leader_id");
        posts::Link original{};
        if(!original.read(c,who,role->type==9))return r;
        r["assignment_cooldown"]=original.cooldown;
        r["incumbent_can_leave"]=false;
        if(engine::semantic_detail::Profile(base)){
            choice_message::Buffer msg(base);
            if(!posts::canLeave(original.leader,role->type!=9,&msg.data)){
                auto text=msg.text();
                if(!text.empty())r["native_explanation"]=std::move(text);
            }
        }
    }else if(cmd&&Pointer(cmd)==base+layouts[Assign].table&&why!="assignment_command_unavailable"&&why!="appointment_payload_changed"){
        auto verdict=check(cmd,Assign);
        if(verdict<0||bool(verdict)==bool(failure))return r;
        r["native_valid"]=bool(verdict);
        if(!verdict&&engine::semantic_detail::Profile(base)){
            choice_message::Buffer msg(base);
            if(check(cmd,Assign,&msg.data)==0){
                auto text=msg.text();
                if(!text.empty())r["native_explanation"]=std::move(text);
            }
        }
    }
    return r;
}
J explain(Id c,Kind kind,const J& params,bool pairedRead=false){
    J r={{"native_valid",nullptr},{"reason","readback_unavailable"}};
    const auto a=actor(c);
    if(!readScope(base,c,pairedRead)||!domestic::ready(kind))return r;
    domestic::Choice state;
    if(kind==Policy){
        if(!domestic::policy(c,params,state))return r;
        if(state.state.at("current")==params.at("option_key"))return {{"reason","already_selected"},{"native_valid",nullptr}};
    }else if(kind==Situation){
        if(!domestic::situation(c,params,state))return r;
        if(state.state.at("current")==params.at("approach_key"))return {{"reason","already_selected"},{"native_valid",nullptr}};
        if(yes(state.state,"locked"))return {{"reason","approach_locked"},{"native_valid",nullptr}};
    }else if(kind!=Hire||!domestic::prior(kind,c,params,state))return r;
    CommandOwner obj{0,base+layouts[kind].table};
    const auto prepared=domestic::prepare(c,params,obj.cmd);
    if(!obj.cmd||Pointer(obj.cmd)!=obj.vt)return r;
    Record decoded{c,InvalidId,0,obj.cmd,kind};
    if(!domestic::decode(obj.cmd,decoded)||decoded.args!=params)return r;
    const auto ok=check(obj.cmd,kind);
    if(ok<0||bool(ok)!=prepared)return r;
    r["native_valid"]=bool(ok);
    r["reason"]=ok?J(nullptr):J("native_validation_rejected");
    if(kind==Policy){
        // 79055F checks option triggers and 790572 calls the group change
        // rule. A false predicate is reported separately from the final gate.
        if(Pointer(base+0x79055f)==0x74c084ffdcd89ce8ULL&&Pointer(base+0x790572)==0x74c08400077b99e8ULL){
            const auto allowed=condition(0x55de00,state.target,a,nullptr);
            const auto change=condition(0x808110,a,state.group,nullptr);
            if(allowed>=0)r["option_allowed"]=bool(allowed);
            if(change>=0)r["group_change_allowed"]=bool(change);
            if(!ok&&(allowed==0||change==0)&&engine::semantic_detail::Profile(base)){
                choice_message::Buffer msg(base);
                if(allowed==0)condition(0x55de00,state.target,a,&msg.data);
                if(change==0)condition(0x808110,a,state.group,&msg.data);
                auto text=msg.text();
                if(!text.empty())r["native_explanation"]=std::move(text);
            }
        }
    }else{
        const auto leader=kind==Hire?Resolve(base,sdk::db::CLeader,sdk::rt::CLeader_id,num(params,"leader_id")):0;
        if(!ok&&engine::semantic_detail::Profile(base)){
            choice_message::Buffer msg(base);
            int verdict=-1;
            if(kind==Situation)verdict=check(obj.cmd,kind,&msg.data);
            if(kind==Hire&&leader&&Pointer(base+0x78df4a)==0x74c084000771b1e8ULL)
                verdict=condition(0x805100,a,leader,&msg.data);
            if(verdict==0){
                auto text=msg.text();
                if(!text.empty())r["native_explanation"]=std::move(text);
            }
        }
        const auto quote=tradition_quote::MeasurePrice(base,a,c,[&](Ptr image,Ptr,Table& t){
            return kind==Hire?measureLeader(image,leader,t):ok&&measureApproach(image,obj.cmd,t);
        });
        if(yes(quote,"available")){
            r["quote"]=quote;
            r["quote"]["scope"]=kind==Hire?"hire_leader":"situation_approach";
        }else r["quote"]=nullptr;
    }
    return r;
}
}
}
Json appointmentChoice(Ptr image,Id c,const Json& args,bool pairedRead){
    const auto unavailable=[]()->Json{
        return {{"native_valid",nullptr},{"selectable",nullptr},{"reason","appointment_readback_unavailable"}};
    };
    if(!civic_query::readScope(image,c,pairedRead)||!posts::role(args.value("action",""))||
       !posts::ready())return unavailable();
    CommandOwner obj{0,base+layouts[Assign].table};
    const char* why=nullptr;
    const bool ok=posts::prepare(c,args,obj.cmd,&why);
    auto result=civic_query::appointment(c,args,obj.cmd,why,pairedRead);
    if(!civic_query::readScope(image,c,pairedRead))return unavailable();
    result["selectable"]=ok;
    return result;
}
void civicChoices(Ptr image,Id c,std::string_view method,J& data,bool pairedRead){
    if(!data.is_object()||!civic_query::readScope(image,c,pairedRead))return;
    if(method=="get_government"&&data.contains("policies")&&data["policies"].is_object()&&
        data["policies"].contains("groups")&&data["policies"]["groups"].is_array()){
        auto& policies=data["policies"];
        for(auto& group:policies["groups"]){
            if(!group.value("active",true))continue;
            for(auto& option:group["options"]){
                auto r=civic_query::explain(c,Policy,{{"action","policy"},{"commit",true},
                    {"group_key",group.at("group_key")},{"option_key",option.at("key")}},pairedRead);
                if(r.contains("group_change_allowed")){
                    group["group_change_allowed"]=r.at("group_change_allowed");
                    r.erase("group_change_allowed");
                }
                option.update(r);
                if(option.at("selected")==true)option["selectable"]=false;
                else if(!r.at("native_valid").is_null())option["selectable"]=r.at("native_valid")==true;
                if(r.at("native_valid")==false&&r.value("reason","")=="native_validation_rejected"){
                    if(r.contains("option_allowed")&&r.at("option_allowed")==false)option["reason"]="policy_option_conditions";
                    else if(group.contains("cooldown_remaining_hours")&&group.at("cooldown_remaining_hours")>0)
                        option["reason"]="policy_cooldown";
                    else if(group.contains("group_change_allowed")&&group.at("group_change_allowed")==false)
                        option["reason"]="policy_group_conditions";
                }
            }
        }
        policies["options_scope"]="native_validation_on_alternatives";
    }else if(method=="get_leaders"&&(data.contains("non_roster_candidates")||data.contains("hired_leaders"))){
        if(data.contains("hired_leaders"))for(auto& row:data["hired_leaders"]){
            for(const auto& role:posts::roles)if(role.remove){
                const auto target=num(row,(std::string("assigned_")+role.key).c_str());
                if(target==InvalidId)continue;
                J args={{"action",role.name},{"leader_id",row.at("leader_id")},{role.key,target},{"commit",true}};
                auto result=appointmentChoice(image,c,args,pairedRead);
                row[role.type==9?"council_vacate_check":"field_vacate_check"]=std::move(result);
            }
        }
        if(data.contains("non_roster_candidates"))for(auto& row:data["non_roster_candidates"])
            row["hire_check"]=civic_query::explain(c,Hire,{{"action","hire_leader"},
                {"commit",true},{"leader_id",row.at("leader_id")}},pairedRead);
    }else if(method=="get_diplomacy"&&data.contains("first_contacts")){
        const auto country=actor(c);
        const auto roster=country+CCountry::owned_leaders;
        const auto raw=Pointer(roster+sdk::rt::CPdxArray_data);
        Id count{};
        if(!Read(roster+sdk::rt::CPdxArray_count,count)||count>4096||(!raw&&count))return;
        std::vector<Id> envoys;
        for(Id i=0;i<count;++i){
            Id id{};
            if(!Read(raw+i*4,id))return;
            if(diplomatic_action::OwnedEnvoy(image,c,id))envoys.push_back(id);
        }
        const bool submissionSupported=posts::ready()&&localProfile(Assign)&&
            (!pairedRead||(yes(data,"first_contact_submission_supported")&&mine(Assign)&&
            (enabled&(missions::adapter("set_domain_control")|missions::scientistExtended))==
                (missions::adapter("set_domain_control")|missions::scientistExtended)));
        for(auto& row:data["first_contacts"]){
            row["submission_supported"]=submissionSupported;
            row["envoy_candidates"]=J::array();
            for(const auto leader:envoys){
                J args={{"action","assign_first_contact"},{"first_contact_id",row.at("first_contact_id")},
                        {"leader_id",leader},{"commit",true}};
                CommandOwner obj{0,base+layouts[Assign].table};
                const char* why=nullptr;
                const bool ok=submissionSupported&&posts::prepare(c,args,obj.cmd,&why);
                auto result=civic_query::appointment(c,args,obj.cmd,why,pairedRead);
                result["leader_id"]=leader;
                result["currently_available"]=submissionSupported?J(ok):J(nullptr);
                if(submissionSupported)result["arguments"]=std::move(args);
                row["envoy_candidates"].push_back(std::move(result));
            }
        }
    }else if(method=="get_situations"&&data.contains("items")){
        for(auto& row:data["items"])if(row.contains("approach_keys")&&row.contains("situation_id")){
            auto& checks=row["approach_checks"]=J::array();
            for(const auto& key:row.at("approach_keys")){
                auto r=civic_query::explain(c,Situation,{{"action","situation"},{"commit",true},
                    {"situation_id",row.at("situation_id")},{"approach_key",key}},pairedRead);
                r["approach_key"]=key;checks.push_back(std::move(r));
            }
        }
    }else return;
    data["choice_eligibility"]=pairedRead?"paired_read_native_checks":"singleplayer_native_checks_recheck_on_submit";
}
