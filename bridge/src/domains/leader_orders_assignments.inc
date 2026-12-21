// get_leaders(leader_id,assignments=true) has one cursor across all
// applicable posting types. Only the selected page creates native probes.
namespace {
struct Appointments {
    Frame frame;
    envoy::Person person;
    std::vector<Id> roster;
    Id offset{},limit{},total{};
    bool complete=true;
    J rows=J::array();
    bool Visit(){return total++>=offset&&rows.size()<limit;}
    bool Open(Ptr base,Id c,Id id,Ptr object,Id start,Id size) {
        offset=start;limit=size;
        return frame.Open(base,c)&&frame.Stable(true)&&Roster(frame.actor,roster)&&
            person.Open(frame,id,roster)&&object==person.object;
    }
    bool Stable() const {
        std::vector<Id> again;
        envoy::Person now;
        return frame.Stable(true)&&Roster(frame.actor,again)&&again==roster&&now.Open(frame,person.id,again)&&
            now.object==person.object&&now.field==person.field&&now.council==person.council&&
            now.cooldown==person.cooldown&&now.mask==person.mask;
    }
    void Diplomatic(envoy::Seat seat,const char* source,std::string key={}) {
        if(!Visit())return;
        if(seat.type==5&&person.field.type==5&&person.field.task!=seat.task){
            const auto args=community_task::Args(person.id,seat.task);
            J row=args;row.erase("commit");
            row.update({{"source","current_community_emissary"},{"arguments",args},{"native_valid",nullptr},{"selectable",false}});
            community_task::Selection s;Order order(frame.b);
            if(s.Open(frame.b,frame.c,args))s.Probe(order,row,true);
            else {row["reason"]="current_emissary_changed";complete=false;}
            rows.push_back(std::move(row));
            return;
        }
        envoy::Mission m;
        if(!m.Open(frame.b,frame.c,person.id,seat)){
            complete=false;
            rows.push_back({{"action",seat.type?"assign_envoy":"recall_envoy"},{"leader_id",person.id},
                {"source",source},{"native_valid",nullptr},{"selectable",false},{"reason","assignment_target_changed"}});
            return;
        }
        const auto args=m.Args();
        J row=args;
        row.erase("commit");
        row["arguments"]=args;
        row["source"]=source;
        if(!key.empty())row["patron_key"]=std::move(key);
        envoy::Payload order(frame.b);
        if(m.Verify(order,row,true)){
            J decoded;
            if(!envoy::Decode(frame.b,order.value,frame.c,decoded)||decoded!=args){
                row.update({{"selectable",false},{"native_valid",nullptr},{"reason","assignment_payload_changed"}});
                complete=false;
            }
        }
        rows.push_back(std::move(row));
    }
    void Standard(std::uint8_t type,const char* verb,const char* target,Id ref,Id holder,J info) {
        if(!Visit())return;
        const auto& src=type==9?person.council:person.field;
        const bool same=src.type==type&&src.target==ref&&holder==person.id;
        if(same&&type!=8)verb=type==9?"unassign_council":type==1?"unassign_governor":"unassign_general";
        J args={{"action",verb},{"leader_id",person.id},{target,ref},{"commit",true}};
        if(type!=8&&!same){
            if(holder!=InvalidId)args["replace_leader_id"]=holder;
            if(src.type){
                args["previous_location_type"]=src.type;
                args["previous_location_id"]=src.target;
            }
        }
        J row=args;
        row.erase("commit");
        row.update(info);
        row.update({{"arguments",args},{"source",type==9?"council":type==1?"colony":type==3?"army":"first_contact"},
            {"assignment_type",type},{"assignment_cooldown",person.cooldown},{"currently_assigned",same},
            {"incumbent_id",holder==InvalidId?J(nullptr):J(holder)}});
        if(type==8&&holder!=InvalidId&&holder!=person.id){
            row.update({{"native_valid",nullptr},{"selectable",false},{"reason","recall_current_contact_envoy_first"}});
        }else if(type!=8&&!same&&src.type&&src.type!=1&&src.type!=3&&src.type!=9){
            row.update({{"native_valid",nullptr},{"selectable",false},{"reason","vacate_current_field_post_first"}});
            row.erase("arguments");
        }else row.update(m56::effects::appointmentChoice(frame.b,frame.c,args,frame.paired!=0));
        rows.push_back(std::move(row));
    }
    void Envoys() {
        namespace dt=diplomatic_terms;
        const auto& old=person.field;
        if(old.type&&old.Prior())Diplomatic({},"current_assignment");
        if(person.mask&0x20000){
            const auto gc=Pointer(frame.world+sdk::ent::CGameState::galactic_community);
            if(gc&&envoy::Matches(gc+envoy::gc::members,frame.c,true))
                for(const auto task:{2u,6u,7u})Diplomatic({5,task},"galactic_community");
        }
        if(person.mask&0x10000){
            Id fed{};
            if(Read(frame.actor+cf::federation,fed)&&fed!=InvalidId)
                Diplomatic({6,3,fed},"federation");
        }
        if(!(person.mask&0x2000))return;
        std::vector<Id> ids;
        if(!dt::Array(frame.actor+envoy::networks,4096,ids))complete=false;
        else for(auto id:ids){
            Id foreign{};
            if(envoy::Network(frame,id,foreign))Diplomatic({7,8,id},"spy_network");
        }
        if(const auto shroud=envoy::Shroud(frame);shroud&&envoy::Supports(frame.b,10)){
            if(!dt::Array(shroud+envoy::relations,4096,ids))complete=false;
            else for(auto ref:ids){
                const auto relation=envoy::Relation(frame,ref);
                if(!relation)continue;
                std::vector<Id> slots;
                if(!dt::Array(relation+envoy::patron::leaders,256,slots)){complete=false;continue;}
                const auto key=engine::DefinitionKey(Pointer(relation+envoy::patron::patron));
                for(Id slot=0;slot<slots.size();++slot)Diplomatic({10,9,ref,slot},"patron_relation",key);
            }
        }
        const auto db=engine::OpenReferenceTable(frame.b,sdk::db::CFirstContact);
        if(!db.slots||db.capacity>65536){complete=false;return;}
        for(Id index=0;index<db.capacity;++index){
            const auto entry=db.At(index);
            Id id{},holder{};
            if(!entry||!Is(entry+first_contact::fields::owner,frame.c)||
               !Read(entry+sdk::rt::CFirstContact_id,id)||(id&sdk::rt::TPdxRef_index_mask)!=index||
               first_contact::ResolveOwned(frame.b,frame.c,id)!=entry)continue;
            if(!Read(entry+first_contact::fields::leader,holder)){complete=false;continue;}
            Standard(8,"assign_first_contact","first_contact_id",id,holder,J::object());
        }
    }
    void Council() {
        namespace seat=sdk::ent::CCouncilPosition;
        const auto db=engine::OpenReferenceTable(frame.b,sdk::db::CCouncilPosition);
        if(!db.slots||db.capacity>65536){complete=false;return;}
        for(Id index=0;index<db.capacity;++index){
            const auto entry=db.At(index);
            Id id{},holder{};
            if(!entry||!Is(entry+seat::country,frame.c))continue;
            if(!Read(entry+sdk::rt::CCouncilPosition_id,id)||id==InvalidId||
               (id&sdk::rt::TPdxRef_index_mask)!=index||!Read(entry+seat::leader,holder)){complete=false;continue;}
            const auto key=engine::DefinitionKey(Pointer(entry+seat::type));
            if(key.empty()){complete=false;continue;}
            Standard(9,"assign_council","position_id",id,holder,{{"position_key",key}});
        }
    }
    void Fleets() {
        // Each candidate is one controlled mobile fleet, never a station.
        // The native ship class mask handles scripted roles as well.
        std::vector<Id> ids;
        if(!fleet_post::ReadRegistry(frame.actor,ids)){complete=false;return;}
        for(const auto id:ids){
            if(!authority::OwnFleet(frame.b,frame.c,id))continue;
            const auto object=engine::Resolve(frame.b,sdk::db::CFleet,sdk::rt::CFleet_id,id);
            std::uint8_t cls{};
            if(!object||!Read(object+fleet_post::ff::ship_class,cls)){complete=false;continue;}
            if(!fleet_post::ShipClass(cls))continue;
            if(!Visit())continue;
            fleet_post::Appointment post;
            const auto ship=science_leader::First(frame.b,frame.c,{id});
            if(!ship||!post.Open(frame.b,frame.c,id,person.id,ship->leader.value==person.id)){
                rows.push_back({{"leader_id",person.id},{"fleet_id",id},{"source","fleet"},
                    {"native_valid",nullptr},{"selectable",false},{"reason","first_ship_or_leader_unavailable"}});
                complete=false;continue;
            }
            const auto args=post.Args();
            J row=args;
            row.erase("commit");
            row.update({{"source","fleet"},{"arguments",args},{"method",post.science?"order_survey":"set_domain_control"},
                {"incumbent_id",post.target.incumbent==InvalidId?J(nullptr):J(post.target.incumbent)}});
            envoy::Payload order(frame.b);
            if(post.Verify(order,row,true)&&!post.science){
                J decoded;
                if(!fleet_post::Decode(frame.b,order.value,frame.c,decoded)||decoded!=args){
                    row.update({{"selectable",false},{"native_valid",nullptr},{"reason","fleet_post_changed"}});
                    complete=false;
                }
            }
            rows.push_back(std::move(row));
        }
    }
    void Field() {
        if(person.mask&0x800){
            const auto colonies=construction::OwnedColonies(frame.b,frame.c);
            if(!colonies.readable)complete=false;
            for(const auto& entry:colonies.entries){
                const auto& p=entry.target;
                Id current{};
                if(!p.planet&&p.ship)continue;
                if(!p.planet||!p.colony||!Read(p.colony+sdk::ent::CColony::governor,current)){complete=false;continue;}
                Standard(1,"assign_governor","colony_id",p.colony_id,current,{{"planet_id",p.planet_id}});
            }
        }
        if(person.mask&2){
            namespace army=sdk::ent::CArmy;
            std::vector<Id> ids;
            if(!diplomatic_terms::Array(frame.actor+cf::owned_armies,65536,ids)){complete=false;return;}
            for(auto id:ids){
                const auto a=engine::Resolve(frame.b,sdk::db::CArmy,sdk::rt::CArmy_id,id);
                Id holder{};std::uint8_t alive{};
                if(!a||!Is(a+army::owner,frame.c)||!Read(a+army::alive,alive)||!Read(a+army::leader,holder)){
                    complete=false;continue;
                }
                if(alive==1)Standard(3,"assign_general","army_id",id,holder,J::object());
            }
        }
    }
};
bool Assignments(Ptr b,Id c,Id who,Ptr person,Id offset,Id limit,J& page) {
    Appointments p;
    if(!p.Open(b,c,who,person,offset,limit))return false;
    p.Envoys();p.Council();p.Field();p.Fleets();
    if(!p.Stable())return false;
    const auto next=(std::min)(offset,p.total)+static_cast<Id>(p.rows.size());
    page.update({{"assignment_options",std::move(p.rows)},{"assignment_option_count",p.total},
        {"assignment_sources_complete",p.complete},{"next_offset",next<p.total?J(next):J(nullptr)}});
    return true;
}
} // namespace

// The diplomacy screen's build/manage network buttons open the same
// assignment chooser. Resolve the selected partner via our network list,
// never by scanning the partner's incoming networks or any global list.
bool SpyAssignments(Ptr b,Id c,Id target,J& page) {
    Frame frame;
    Id network{},country{},incumbent{};
    std::vector<Id> roster;
    if(!frame.Open(b,c)||!frame.Stable(true)||!envoy::NetworkFor(frame,target,network)||
       !Roster(frame.actor,roster))return false;
    const auto at=envoy::Network(frame,network,country);
    if(!at||country!=target||!Read(at+envoy::net::leader,incumbent))return false;
    J rows=J::array();
    bool complete=true;
    for(auto who:roster) {
        envoy::Person person;
        if(!person.Open(frame,who,roster))continue;
        const bool recall=incumbent==who;
        if(!(person.mask&0x2000)&&!recall)continue;
        if(recall&&(person.field.type!=7||person.field.target!=network))return false;
        // One contacts row can contain several choices. A modded roster
        // that exceeds it is still fully pageable by individual leader.
        if(rows.size()>=12){complete=false;break;}
        Appointments p;
        if(!p.Open(b,c,who,person.object,0,1))return false;
        p.Diplomatic(recall?envoy::Seat{}:envoy::Seat{7,8,network},"spy_network");
        if(!p.Stable()||p.rows.size()!=1)return false;
        complete&=p.complete;
        rows.push_back(std::move(p.rows.front()));
    }
    std::vector<Id> again;
    Id ref{};
    if(!Roster(frame.actor,again)||again!=roster||!envoy::NetworkFor(frame,target,ref)||ref!=network||
       envoy::Network(frame,network,country)!=at||country!=target||!Is(at+envoy::net::leader,incumbent)||
       !frame.Stable(true))return false;
    page.update({{"network_id",network},{"assignment_options",std::move(rows)},
        {"assignment_sources_complete",complete},{"spy_master_leader_id",incumbent==InvalidId?J(nullptr):J(incumbent)}});
    return true;
}
