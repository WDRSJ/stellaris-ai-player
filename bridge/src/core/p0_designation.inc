// 783640 checks ownership only. Mirror the colony designation selector's
// scope and Potential predicate at 1328B7C..1328C8E for both reads and writes.
namespace designation {
constexpr auto factory=cmd::set_colony_type_command::kFactoryRva;
bool ready(){
    return localProfile(SetDesignation)&&Pointer(base+layouts[SetDesignation].table)==base+0x1caf90&&
        Pointer(base+factory)==0x30b928ec8348ULL&&Pointer(base+0x489700)==0x4856415756535540ULL&&
        Pointer(base+0x1328c87)==0x0fc084ff160a74e8ULL&&Pointer(base+0x1328b82)==0x010000000000b948ULL&&
        Pointer(base+0x783611)==0x4f8b480077d08ae8ULL&&Pointer(base+0x783627)==0x5c8b480077cec4e8ULL&&
        Pointer(base+0x429770)==0x8b4820ec83485340ULL&&Pointer(base+0x2d00b0)==0x8b4820ec83485340ULL;
}
int visible(Ptr def,Id colony,Id country)noexcept{
    alignas(16) std::uint8_t scope[2][0x170]{};
    __try{
        auto init=reinterpret_cast<void*(*)(void*)>(base+0x429770);
        init(scope[0]);init(scope[1]);
        *reinterpret_cast<Ptr*>(&scope[0][8])=0x10000000000ULL;
        *reinterpret_cast<Id*>(&scope[0][0x10])=colony;
        *reinterpret_cast<Ptr*>(&scope[1][8])=4;
        *reinterpret_cast<Id*>(&scope[1][0x10])=country;
        *reinterpret_cast<void**>(&scope[0][0x38])=scope[1];
        bool ok=reinterpret_cast<bool(*)(Ptr,void*)>(base+0x489700)(def,scope[0]);
        auto release=reinterpret_cast<void(*)(void*)>(base+0x2d00b0);
        release(scope[1]);release(scope[0]);
        return ok?1:0;
    }__except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
struct Choice {
    Ptr defs{},automatic{},selected{},active{},requested{};
    Id n{},colony{},country{};
    bool open(const Planet& p){
        if(!ready())return false;
        colony=p.colony_id;country=p.country_id;
        const auto db=Pointer(base+sdk::glob::TGameDatabase_CColonyTypeDatabase_pInstance);
        defs=Pointer(db+sdk::rt::TGameDatabase_items);n=get(db+sdk::rt::TGameDatabase_count);
        automatic=Pointer(base+sdk::glob::TPdxNullObject_CColonyType_pInstance);
        selected=Pointer(p.colony+CColony::designation);active=Pointer(p.colony+CColony::final_designation);
        return defs&&n&&n<=65536&&automatic&&selected&&active;
    }
    bool select(const J& a){
        if(a.value("action","")=="clear_colony_designation")requested=automatic;
        else{
            auto key=a.value("designation_key","");
            if(key.empty())return false;
            for(Id i=0;i<n;++i){
                auto d=Pointer(defs+i*8);
                if(!d||engine::DefinitionKey(d)!=key)continue;
                if(requested||visible(d,colony,country)!=1)return false;
                requested=d;
            }
        }
        return requested&&requested!=selected;
    }
    J args()const{
        J a={{"action",requested==automatic?"clear_colony_designation":"set_colony_designation"},
            {"colony_id",colony},{"commit",true}};
        if(requested!=automatic)a["designation_key"]=engine::DefinitionKey(requested);
        return a;
    }
};
bool allocate(const Choice& s,Ptr& command)noexcept{
    __try{
        command=reinterpret_cast<Ptr(*)()>(base+factory)();
        if(!command||Pointer(command)!=base+layouts[SetDesignation].table||get(command+32)!=InvalidId||
           get(command+36)!=InvalidId||Pointer(command+40)!=s.automatic)return false;
        *reinterpret_cast<Id*>(command+32)=s.colony;
        *reinterpret_cast<Id*>(command+36)=s.country;
        *reinterpret_cast<Ptr*>(command+40)=s.requested;
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool validate(const Choice& s,Ptr& cmd,J& info){
    if(s.selected==s.requested){info["reason"]="designation_already_selected";return false;}
    if(!allocate(s,cmd)){info["reason"]="designation_command_unavailable";return false;}
    if(exchange::validate(cmd,SetDesignation,info))return true;
    info["reason"]=info.at("native_valid").is_null()?"designation_validation_unavailable":"designation_native_rejection";
    return false;
}
bool decode(Ptr cmd,Record& r){
    if(!ready()||Pointer(cmd)!=base+layouts[SetDesignation].table||get(cmd+36)!=r.country)return false;
    auto entry=construction::ResolveColony(base,r.country,get(cmd+32));
    Choice s;
    if(!entry.reason.empty()||!s.open(entry.target))return false;
    auto def=Pointer(cmd+40);
    if(!def)return false;
    J a={{"action",def==s.automatic?"clear_colony_designation":"set_colony_designation"}};
    if(def!=s.automatic)a["designation_key"]=engine::DefinitionKey(def);
    if(!s.select(a)||s.requested!=def)return false;
    r.method="set_domain_control";r.args=s.args();
    return true;
}
bool result(const Planet& p,const Choice& before,J& e){
    Choice after;
    if(!after.open(p)||after.selected!=before.requested||after.selected==before.selected||
       (after.selected!=after.automatic&&after.active!=after.selected))return false;
    e.update({{"previous_designation_key",engine::DefinitionKey(before.active)},
        {"designation_key",engine::DefinitionKey(after.active)},{"automatic",after.selected==after.automatic},
        {"previous_automatic",before.selected==before.automatic},{"completed",true}});
    return true;
}
bool menu(const Planet& p,Id offset,Id limit,Id& count,Id& unreadable,J& rows){
    Choice s;
    if(!s.open(p))return false;
    for(Id i=0;i<=s.n;++i){
        s.requested=i==0?s.automatic:Pointer(s.defs+(i-1)*8);
        if(!s.requested){++unreadable;continue;}
        if(i){
            auto ok=visible(s.requested,s.colony,s.country);
            if(ok<0)++unreadable;
            if(ok!=1||engine::DefinitionKey(s.requested).empty())continue;
        }
        if(count++<offset||rows.size()>=limit)continue;
        J a=s.args();a.erase("commit");
        J row=a;row["arguments"]=a;row["native_valid"]=nullptr;
        row["selected"]=s.selected==s.requested;row["automatic"]=s.selected==s.automatic;
        row["active_designation_key"]=engine::DefinitionKey(s.active);
        exchange::Preview probe{SetDesignation};
        row["available"]=validate(s,probe.cmd,row);
        rows.push_back(std::move(row));
    }
    return true;
}
}
