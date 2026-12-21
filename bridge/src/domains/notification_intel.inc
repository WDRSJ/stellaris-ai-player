// 4.6.2 AB6E0C -> 718190 / A7A0D0. The alert reads the rival
// relationship, then *our* CIntelData for that country. Never read a
// reverse report, guess an unidentified empire, or disclose a stale ref.
struct IntelBook {
    std::map<Id,Address> reports;
    List list{};
    bool open(const Frame& f){
        const auto visible=Array(f.actor+ent::CIntelManager::intel,true,16384);
        if(!visible||Pointer(f.actor+ent::CCountry::intel_manager+8)!=f.actor||
           Pointer(f.image+0xA7A0EC)!=0x49C9034C70C86B4CULL||
           Pointer(f.image+0x258B998)!=f.image+0x895030||
           Pointer(f.image+0x258B9C0)!=f.image+0x1C9600||
           Pointer(f.image+0x1C9600)!=0xCCCCCCCCCCC301B0ULL)return false;
        list=*visible;
        for(Id i=0;i<list.count;++i){
            const auto slot=list.data+0x70ull*i;
            Id id{};
            if(!engine::Read(slot,id)||id==Invalid||!reports.emplace(id,slot+8).second)return false;
        }
        return true;
    }
    Address report(const Frame& f,Id id)const{
        const auto iter=reports.find(id);
        if(iter==reports.end()||id==f.country)return 0;
        const auto object=iter->second;
        return At(object-8,id)&&At(object,f.image+0x258B988)?object:0;
    }
    bool unchanged(const Frame& f)const{
        return Array(f.actor+ent::CIntelManager::intel,true,16384)==list&&
            At(f.actor+ent::CCountry::intel_manager+8,f.actor);
    }
};

bool IntelTarget(Address image,Address report,Address actor,Address rival,std::int64_t* out) noexcept{
    if(Pointer(image+0x8954F0)!=0x54894808245C8948ULL)return false;
    __try{
        using Fn=std::int64_t*(*)(Address,std::int64_t*,Address,Address,Address);
        return reinterpret_cast<Fn>(image+0x8954F0)(report,out,actor,rival,0)==out;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void FallingIntel(const Frame& f,Source& out){
    IntelBook intel;
    const auto at=f.actor+ent::CCountry::relations_manager+0x10;
    const auto relations=Array(at,false,16384);
    if(!relations||!intel.open(f)||Pointer(f.image+0xAB6E33)!=0xE8C100000120818BULL||
       Pointer(f.image+0xAB6E8D)!=0x4F8B49FFDDE65EE8ULL)return out.unavailable("rival_intel_profile_unavailable");
    for(Id i=0;i<relations->count;++i){
        const auto slot=relations->data+i*sizeof(Address);
        const auto rel=Pointer(slot);
        Id flags{},id{};
        if(!rel||!At(rel+ent::CRelation::owner,f.country)||!engine::Read(rel+ent::CRelation::communications,flags)){
            out.partial("relation_state_unavailable");continue;
        }
        if((flags&0x4008u)!=0x4008u)continue;
        if(!engine::Read(rel+ent::CRelation::country,id)||id==f.country||id==Invalid){
            out.partial("rival_identity_unavailable");continue;
        }
        if(!intel.reports.contains(id))continue; // A7A10C selects the null report.
        const auto rival=engine::Resolve(f.image,sdk::db::CCountry,rt::CCountry_id,id);
        const auto report=intel.report(f,id);
        std::int64_t current{},target{};
        if(!rival||!report||!engine::Read(report+ent::CIntelData::intel,current)||
           !IntelTarget(f.image,report,f.actor,rival,&target)){
            out.partial("rival_intel_unavailable");continue;
        }
        if(!At(slot,rel)||!At(rel+ent::CRelation::owner,f.country)||!At(rel+ent::CRelation::country,id)||
           !At(rel+ent::CRelation::communications,flags)||!At(rival+rt::CCountry_id,id)||
           intel.report(f,id)!=report||!At(report+ent::CIntelData::intel,current))
            return out.unavailable("rival_intel_changed");
        if(target>=current)continue;
        out.add(f,"intel_negative",std::to_string(id),{{"target_country_id",id},{"intel_raw",std::to_string(current)},
            {"target_intel_raw",std::to_string(target)},{"native_alert_key","alert_intel_negative"},
            {"basis","contacted_rival_intel_above_native_target"},{"review_method","get_diplomacy"}});
    }
    if(!intel.unchanged(f)||Array(at,false,16384)!=relations)out.unavailable("rival_roster_changed");
}

// AB477F / ABD8F3: ask the game's country-scoped visibility filter for
// the list. It tests military knowledge bit 23 and the intended recipient
// before returning a country. Release the temporary in the game's allocator.
struct WarIntelList {
    Address table{},data{};
    Id capacity{},size{};
};
static_assert(sizeof(WarIntelList)==0x18);
bool ReadWarIntel(Address image,Address actor,WarIntelList* out) noexcept{
    __try{
        using Fn=WarIntelList*(*)(Address,WarIntelList*);
        return reinterpret_cast<Fn>(image+0x82F8B0)(actor,out)==out;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void FreeWarIntel(Address image,Address data) noexcept{
    __try{reinterpret_cast<void(*)(Address)>(image+0x21ECDDC)(data);}
    __except(EXCEPTION_EXECUTE_HANDLER){}
}
struct WarIntelBuffer {
    Address image{};
    WarIntelList list{};
    ~WarIntelBuffer(){if(list.table==image+0x24E8370&&list.data)FreeWarIntel(image,list.data);}
};
int MilitaryKnowledge(Address image,Address report) noexcept{
    // ABD977..ABD99E passes a small "military" CString and excludes
    // expired information. Only levels 1..4 have a localized notice.
    if(Pointer(image+0x8964B0)!=0x44894C10245C8948ULL)return -1;
    struct Key {Address reserved[2];engine::PdxString value;};
    Key key{};
    std::memcpy(key.value.inline_text,"military",9);
    key.value.size=8;key.value.capacity=15;
    __try{
        return reinterpret_cast<int(*)(Address,const Key*,bool)>(image+0x8964B0)(report,&key,false);
    }__except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
void WarIntel(const Frame& f,Source& out){
    std::uint64_t features{};
    if(Pointer(f.image+0xAB475E)!=0x480289BCBB058B48ULL||
       !engine::Read(f.image+0x3350420,features))return out.unavailable("war_intel_feature_unknown");
    if(!(features&(1ull<<18)))return;
    IntelBook intel;
    const auto roster=Array(f.game+0x538,true,16384);
    std::set<Id> contacts;
    if(!roster||!intel.open(f)||!wars::detail::readContacts(f.image,f.actor,f.country,contacts)||
       Pointer(f.image+0xAB477F)!=0x683944FFD7B12CE8ULL||Pointer(f.image+0x82F8B0)!=0x6C894808245C8948ULL||
       Pointer(f.image+0x82FA03)!=0xA817E8C14860408BULL||Pointer(f.image+0x21ECDDC)!=0xCCCCCCFFB3FF2FE9ULL||
       Pointer(f.image+0x24E8370+0x10)!=f.image+0x16B5D0||
       Pointer(f.image+0x24E8370+0x18)!=f.image+0x16B600)return out.unavailable("war_intel_profile_unavailable");
    WarIntelBuffer buffer{f.image};
    const auto& list=buffer.list;
    if(!ReadWarIntel(f.image,f.actor,&buffer.list)||list.table!=f.image+0x24E8370||
       list.size>roster->count||list.size>list.capacity||(list.size&&!list.data))
        return out.unavailable("war_intel_observation_failed");
    for(Id i=0;i<list.size;++i){
        Id id{},flags{};
        if(!engine::Read(list.data+sizeof(Id)*i,id)||!contacts.contains(id)){
            out.partial("war_intel_recipient_unverified");continue;
        }
        const auto report=intel.report(f,id);
        if(!report||!engine::Read(report+0x60,flags)||!(flags&(1u<<23))){
            out.partial("war_intel_visibility_unconfirmed");continue;
        }
        const auto level=MilitaryKnowledge(f.image,report);
        if(level<1||level>4){out.partial("military_intel_level_unavailable");continue;}
        Json row={{"basis","native_country_war_warning"},{"target_country_id",id},{"military_intel_level",level},
            {"native_alert_key","alert_ai_preparing_war"},{"review_method","get_diplomacy"}};
        if(level>=3){
            // ABDA49 -> ABDDA6 renders +3FC only at levels 3 or 4.
            // Never expose the true date for the fuzzy estimate at level 2.
            const auto other=engine::Resolve(f.image,sdk::db::CCountry,rt::CCountry_id,id);
            const auto plan=other?Pointer(other+0x1FA8):0;
            Id date{},state{};
            if(!plan||!authority::ComputerControlled(other)||!At(plan+0x400,f.country)||
               !engine::Read(plan+0x580,state)||!(state&4)||!engine::Read(plan+0x3FC,date)||Date(date).empty()){
                row["timing"]="unverified";out.partial("war_warning_date_unavailable");
            }else row.update({{"timing","full_intel"},{"deadline_hours",date},{"date",Date(date)}});
        }else if(level==2){
            row["timing"]="estimate_not_observed";
            out.partial("war_warning_estimate_unavailable");
        }else row["timing"]="insufficient_intel";
        if(intel.report(f,id)!=report||!At(report+0x60,flags)||MilitaryKnowledge(f.image,report)!=level)
            return out.unavailable("war_intel_changed");
        out.add(f,"preparing_war",std::to_string(id),std::move(row));
    }
    if(!intel.unchanged(f)||Array(f.game+0x538,true,16384)!=roster)out.unavailable("war_intel_roster_changed");
}
