// CAddEdictCommand / CRemoveEdictCommand. Native lookup compares the whole
// name, excludes definitions with +71 set and tests the country's active list.
namespace civic_query {int check(Ptr,unsigned,void*) noexcept;}
namespace edicts {
using Table=tradition_quote::Table;
bool handles(unsigned k){return k==EdictAdd||k==EdictRemove;}
Kind kind(const J& p){
    auto a=p.value("action","");
    return a=="edict_add"?EdictAdd:a=="edict_remove"?EdictRemove:Proposal;
}
Ptr factory(unsigned k){return k==EdictAdd?cmd::add_edict_command::kFactoryRva:cmd::remove_edict_command::kFactoryRva;}
bool ready(unsigned k){
    return handles(k)&&localProfile(k)&&Pointer(base+factory(k))==0x000058b928ec8348ULL&&
        Pointer(base+sdk::fn::CString_Assign)==0x6c894810245c8948ULL;
}
// UI 13C2BEE / 13C2C03 test both country predicates before adding a row.
// Slot 8 by itself checks cost and activation conditions only.
bool visible(Id c,Ptr def)noexcept{
    if(!def||Pointer(base+0x13c2bee)!=0x0fc084ff120e3de8ULL||Pointer(base+0x13c2c03)!=0x0fc084ff1211b8e8ULL||
       Pointer(base+0x429770)!=0x8b4820ec83485340ULL||Pointer(base+0x2d00b0)!=0x8b4820ec83485340ULL||
       Pointer(base+0x4e3a30)!=0x4856415756535540ULL||Pointer(base+0x4e3dc0)!=0x74894808245c8948ULL)return false;
    alignas(16) std::uint8_t scope[0x170]{};
    __try{
        using Test=bool(*)(Ptr,void*);
        reinterpret_cast<void*(*)(void*)>(base+0x429770)(scope);
        *reinterpret_cast<Ptr*>(scope+8)=4;
        *reinterpret_cast<Id*>(scope+0x10)=c;
        const bool show=reinterpret_cast<Test>(base+0x4e3a30)(def,scope)&&
            reinterpret_cast<Test>(base+0x4e3dc0)(def,scope);
        reinterpret_cast<void(*)(void*)>(base+0x2d00b0)(scope);
        return show;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
struct Catalog {
    Ptr defs{},active{};
    Id count{},n{};
    bool open(Id c){
        const auto owner=actor(c),db=Pointer(base+sdk::glob::TGameDatabase_CEdictsDatabase_pInstance);
        if(!db||!authority::Actor(base,c,owner))return false;
        defs=Pointer(db+0x58);count=get(db+0x64);
        active=Pointer(owner+CCountry::edicts);n=get(owner+CCountry::edicts+12);
        return defs&&count&&count<=65536&&n<=4096&&(!n||active);
    }
    bool state(Ptr def,J& r,bool includeDisabled=false)const{
        std::uint8_t skip{};
        if(!def||!Read(def+0x71,skip)||(skip&&!includeDisabled))return false;
        r={{"active",false}};
        for(Id i=0;i<n;++i){
            const auto row=active+i*0x20;
            if(Pointer(row+16)!=def)continue;
            Id end{},start{};std::uint8_t perpetual{};
            if(yes(r,"active")||!Read(row+24,perpetual)||perpetual>1||
               !Read(row+8,end)||!Read(row+12,start))return false;
            r={{"active",true},{"date_raw",end},{"start_date_raw",start},{"perpetual",bool(perpetual)}};
        }
        if(skip&&!yes(r,"active"))return false;
        if(includeDisabled)r["disabled"]=bool(skip);
        return true;
    }
    bool find(const std::string& key,Ptr& def,J& r)const{
        Id index{};
        return key.size()<=256&&key.find('\0')==std::string::npos&&
            domestic::unique(defs,count,65536,key,def,index)&&state(def,r);
    }
};
bool allocate(Id c,unsigned k,const char* key,size_t n,Ptr& out)noexcept{
    __try{
        out=reinterpret_cast<Ptr(*)()>(base+factory(k))();
        if(!out||Pointer(out)!=base+layouts[k].table||get(out+0x50)!=InvalidId||Pointer(out+0x40))return false;
        *reinterpret_cast<Id*>(out+0x50)=c;
        // +30 is the string payload. The containing CString starts at +20.
        static_assert(cmd::add_edict_command::name==0x20+sdk::rt::CString_text);
        return reinterpret_cast<Ptr(*)(Ptr,const char*,size_t)>(base+sdk::fn::CString_Assign)(out+0x20,key,n)==out+0x20&&get(out+0x50)==c;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool price(Ptr country,Ptr def,Table& t)noexcept{
    if(Pointer(base+0x78fac8)!=0x8e8b48000763e3e8ULL||Pointer(base+0x805eb0)!=0x5741564157565540ULL)return false;
    __try{
        reinterpret_cast<void(*)(Ptr,Table*,Ptr,void*)>(base+0x805eb0)(country,&t,def,nullptr);
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
J quote(Id c,Ptr def){
    J q=tradition_quote::MeasurePrice(base,actor(c),c,[&](Ptr,Ptr owner,Table& t){return price(owner,def,t);},true);
    if(!yes(q,"available"))return nullptr;
    q["scope"]="edict_activation_only";
    return q;
}
// 8064E2..80650D constructs one country modifier context per active edict.
// Reuse that same call for a prospective entry. Aggregate with a fresh table
// per row instead of 806400's unbounded stack allocation per active edict.
struct UpkeepSource {Id country,planet;Ptr modifiers,edict;};
static_assert(offsetof(UpkeepSource,edict)==0x10&&CCountry::edicts==0x2cb8);
bool upkeep(const UpkeepSource& source,Table& table)noexcept{
    if(Pointer(base+0x8064e2)!=0x20468b41104b8b48ULL||Pointer(base+0x80650d)!=0x078b4800043c3ee8ULL||
       Pointer(base+0x84a150)!=0x5756551024548948ULL)return false;
    __try{
        reinterpret_cast<void(*)(const UpkeepSource*,Table*,std::int64_t,void*)>(base+0x84a150)(&source,&table,100000,nullptr);
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool fund(Ptr owner,std::int64_t& amount)noexcept{
    if(Pointer(base+0x13c2059)!=0xbe8b48ff445142e8ULL||Pointer(base+0x8071a0)!=0x6c894808245c8948ULL||
       Pointer(base+0x8072e7)!=0x840ff68548138948ULL)return false;
    __try{
        return reinterpret_cast<std::int64_t*(*)(Ptr,std::int64_t*,void*)>(base+0x8071a0)(owner,&amount,nullptr)==&amount;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
struct Budget {
    Id c{},n{}; Ptr owner{},resourceDB{},defs{};
    std::vector<std::int64_t> row;
    std::vector<std::string> names;
    bool open(Id country){
        c=country;owner=actor(c);resourceDB=Pointer(base+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
        if(!authority::Actor(base,c,owner)||!resourceDB||!tradition_quote::Profile(base)||
           !(defs=Pointer(resourceDB+sdk::rt::TGameDatabase_items))||
           !Read(resourceDB+sdk::rt::TGameDatabase_count,n)||!n||n>4096)return false;
        std::set<std::string> seen;
        for(Id i=0;i<n;++i){
            const auto def=Pointer(defs+8*i);
            if(!def||get(def+8)!=i)return false;
            auto key=engine::DefinitionKey(def);
            if(key.empty()||!seen.insert(key).second)return false;
            names.push_back(std::move(key));
        }
        row.resize(n);
        return true;
    }
    bool measure(Ptr def){
        if(!def||!n||row.size()!=n||Pointer(base+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance)!=resourceDB||
           Pointer(resourceDB+sdk::rt::TGameDatabase_items)!=defs||get(resourceDB+sdk::rt::TGameDatabase_count)!=n||
           !authority::Actor(base,c,owner))return false;
        std::fill(row.begin(),row.end(),0);
        Table t{};t.holder=&t.storage;t.storage={row.data(),n,n};
        t.allocator=&t.stack;t.stack={base+0x25366a0,row.data(),n};
        return upkeep({c,InvalidId,owner+0x3670,def},t)&&t.holder==&t.storage&&t.allocator==&t.stack&&
            t.storage.data==row.data()&&t.storage.capacity==n&&t.storage.size==n&&
            t.stack.data==row.data()&&t.stack.capacity==n&&t.stack.vt==base+0x25366a0;
    }
    J amounts(const std::vector<std::int64_t>& values)const{
        J exact=J::object(),display=J::object();
        for(Id i=0;i<n;++i)if(values[i]){
            exact[names[i]]=std::to_string(values[i]);display[names[i]]=values[i]/100000.0;
        }
        return {{"resources",display},{"resources_raw",exact},{"raw_per_unit",100000},{"before_edict_fund",true}};
    }
    J summary(const Catalog& catalog){
        J result={{"active_count",catalog.n},{"monthly_upkeep",nullptr},{"edict_fund_raw",nullptr}};
        if(!n||row.size()!=n)return result;
        std::int64_t value{};
        // 13C2017 obtains the fund resource from the live database at E8.
        const auto resource=Pointer(resourceDB+0xe8);
        const auto index=resource?get(resource+8):InvalidId;
        if(index<n&&Pointer(defs+8*index)==resource&&Pointer(base+0x13c2017)==0x4801f95aba058b48ULL&&fund(owner,value)){
            result["edict_fund"]=value/100000.0;result["edict_fund_raw"]=std::to_string(value);
            result["edict_fund_resource"]=names[index];
        }
        std::vector<std::int64_t> total(n);
        for(Id i=0;i<catalog.n;++i){
            if(!measure(Pointer(catalog.active+i*0x20+0x10)))return result;
            for(Id j=0;j<n;++j){
                if((row[j]>0&&total[j]>INT64_MAX-row[j])||(row[j]<0&&total[j]<INT64_MIN-row[j]))return result;
                total[j]+=row[j];
            }
        }
        if(Pointer(owner+CCountry::edicts)==catalog.active&&get(owner+CCountry::edicts+12)==catalog.n)
            result["monthly_upkeep"]=amounts(total);
        return result;
    }
};
// 806B99..806BDB uses days, 78FFE6..790007 checks elapsed calendar months.
// A permanent edict can still have a lock-in period.
bool duration(Ptr def,Ptr owner,std::int32_t& days)noexcept{
    if(Pointer(base+0x806b99)!=0x0d8b48ffcddd42e8ULL||Pointer(base+0x4e48e0)!=0x4c00000504816348ULL)return false;
    __try{days=reinterpret_cast<std::int32_t(*)(Ptr,Ptr)>(base+0x4e48e0)(def,owner);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool elapsed(Id now,Id start,std::int32_t& months)noexcept{
    if(Pointer(base+0x78fffe)!=0x85d82b002d848de8ULL||Pointer(base+0xa68490)!=0x74894808245c8948ULL)return false;
    __try{months=reinterpret_cast<std::int32_t(*)(const Id*,const Id*)>(base+0xa68490)(&now,&start);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void timing(Ptr def,Ptr owner,J& item){
    std::int32_t lock{},days{},months{};
    if(!yes(item,"active")&&duration(def,owner,days)){
        item["perpetual"]=days<0;
        item["duration_days"]=days<0?J(nullptr):J(days);
    }
    if(Pointer(base+0x78ffe6)!=0x8b4800000898988bULL||!Read(def+0x898,lock)||lock<0)return;
    item["lock_in_months"]=lock;
    if(!yes(item,"active"))return;
    const auto state=world();Id now{};
    const auto start=num(item,"start_date_raw"),end=num(item,"date_raw");
    if(!state||!Read(state+sdk::rt::CGameState_date_hours,now)||now<start)return;
    if(elapsed(now,start,months)&&months>=0)
        item["lock_remaining_months"]=lock>months?lock-months:0;
    if(!yes(item,"perpetual")&&end!=InvalidId&&end>=start){
        item["end_date_raw"]=end;
        item["remaining_hours"]=end>now?end-now:0;
    }
}
bool prepare(Id c,const J& p,Ptr& out,J& info){
    const auto k=kind(p);
    const auto key=p.value("edict_key","");
    auto fail=[&](const char* why){info["reason"]=why;return false;};
    Catalog db;Ptr def{};J s;
    if(!ready(k)||!yes(p,"commit")||!db.open(c)||!db.find(key,def,s))return fail("edict_unavailable");
    if(!visible(c,def))return fail("edict_not_visible_to_country");
    if(yes(s,"active")!=(k==EdictRemove))return fail(k==EdictAdd?"edict_already_active":"edict_not_active");
    if(!allocate(c,k,key.data(),key.size(),out)||engine::String(out+0x30)!=key)return fail("edict_payload_unavailable");
    if(domestic::valid(out,k))return true;
    info["native_valid"]=false;
    if(engine::semantic_detail::Profile(base)){
        choice_message::Buffer message(base);
        if(civic_query::check(out,k,&message.data)==0){
            auto text=message.text();
            if(!text.empty())info["native_explanation"]=std::move(text);
        }
    }
    if(k==EdictAdd)info["quote"]=quote(c,def);
    return fail("native_validation_rejected");
}
bool decode(Ptr at,Record& r){
    const auto key=engine::String(at+0x30);
    if(!ready(r.kind)||get(at+0x50)!=r.country||key.empty()||key.size()>256)return false;
    r.method="set_domain_control";
    r.args={{"action",r.kind==EdictAdd?"edict_add":"edict_remove"},{"commit",true},{"edict_key",key}};
    return true;
}
bool prior(Record& r,J& s,charge::Snapshot& funds){
    Catalog db;Ptr def{};
    if(!db.open(r.country)||!db.find(r.args.at("edict_key"),def,s)||!visible(r.country,def)||yes(s,"active")!=(r.kind==EdictRemove))return false;
    if(r.kind==EdictAdd)r.quote=quote(r.country,def);
    funds=charge::Read(base,world(),r.country);
    return true;
}
bool result(Record& r,const J& before,const charge::Snapshot& funds){
    Catalog db;Ptr def{};J s;
    if(!db.open(r.country)||!db.find(r.args.at("edict_key"),def,s)||before.at("active")==s.at("active")||
       yes(s,"active")!=(r.kind==EdictAdd))return false;
    r.effect.update({{"completed",true},{"action",r.args.at("action")},{"edict_key",r.args.at("edict_key")},
              {"active_before",before.at("active")},{"active",s.at("active")},{"edict_state",s}});
    const bool quoted=r.quote.is_object()&&r.quote.contains("cost_raw");
    const auto cost=quoted?r.quote.at("cost_raw"):J::object();
    auto cash=charge::Compare(funds,charge::Read(base,world(),r.country),cost);
    r.effect["stockpile_delta_raw"]=cash["stockpile_delta_raw"];
    if(quoted){
        r.effect["cost_raw"]=cost;
        r.effect["charge_matches_quote"]=cash["charge_matches_quote"];
    }
    return true;
}
}
