// A7A0D0 returns CIntelData on the viewer, indexed by the other country's
// full reference. Never call this with the two countries reversed.
namespace intel {
namespace dt=diplomatic_terms;
using engine::Pointer;
using Mask=std::uint64_t;
inline bool Profile(Ptr b)noexcept {
    return b&&Pointer(b+0xA7A0EC)==0x49C9034C70C86B4CULL&&Pointer(b+0x258B998)==b+0x895030&&
        Pointer(b+0x258B9C0)==b+0x1C9600&&Pointer(b+0x1C9600)==0xCCCCCCCCCCC301B0ULL&&
        Pointer(b+0x894FC0)==0x48C18B4C60418B48ULL&&Pointer(b+0x8964B0)==0x44894C10245C8948ULL&&
        Pointer(b+0x8964D5)==0x74C0854858418B48ULL&&Pointer(b+0x896548)==0x3089410374C0854DULL&&
        Pointer(b+0x896550)==0x2C41634820598B48ULL&&Pointer(b+0x8965AE)==0x48C68BF74C0FF73BULL&&
        Pointer(b+0x5CFC10)==0x0F08000000F98148ULL&&Pointer(b+0x5CFC69)==0xF5B8C300003919B8ULL&&
        Pointer(b+0x5CFC7B)==0x7BB8C300003917B8ULL&&Pointer(b+0x5CFD96)==0x8EB8C300003F97B8ULL&&
        Pointer(b+0x5CF877)==0x000200000000B848ULL&&Pointer(b+0x5CF866)==0xB848C300020000B8ULL;
}
struct Span {
    Ptr slot{},data{};
    Id count{},capacity{};
    bool Open(Ptr at,Id cap)noexcept {
        slot=at;
        return Read(slot,data)&&Read(slot+8,capacity)&&Read(slot+12,count)&&count<=cap&&count<=capacity&&(!count||data);
    }
    bool Same()const noexcept {
        return dt::Is(slot,data)&&dt::Is(slot+8,capacity)&&dt::Is(slot+12,count);
    }
};
struct Snapshot {
    Ptr base{},owner{},other{},report{},level{};
    Id actor{},target{};
    Mask current{},stale{};
    std::int64_t amount{};
    Span entries,normal,temporary;
    bool Open(Ptr b,Ptr countryPtr,Id who,Id id) {
        base=b;owner=countryPtr;actor=who;target=id;
        if(!Profile(b)||!diplomacy::Known(b,actor,id)||!(other=Resolve(b,db::CCountry,rt::CCountry_id,id))||
           Pointer(owner+country::intel_manager+8)!=owner||
           !entries.Open(owner+ent::CIntelManager::intel,16384))return false;
        for(Id i=0;i<entries.count;++i) {
            const auto entry=entries.data+0x70ull*i;
            Id candidate{};
            if(!Read(entry,candidate))return false;
            if(candidate!=target)continue;
            if(report)return false;
            report=entry+8;
        }
        if(!report||!dt::Is(report,b+0x258B988)||!Read(report+ent::CIntelData::intel,amount)||
           !Read(report+0x60,current)||!Read(report+0x38,stale)||!Read(report+0x58,level)||
           !temporary.Open(report+0x20,1024))return false;
        if(level) {
            dt::Registry levels;
            Id index{};
            if(!levels.Open(b,sdk::glob::TGameDatabase_CIntelLevelDatabase_pInstance)||
               !Read(level+8,index)||levels.At(index)!=level||!levels.Stable()||!normal.Open(level+0xA8,1024))
                return false;
        }
        return Stable();
    }
    bool Stable()const noexcept {
        return entries.Same()&&temporary.Same()&&(!level||normal.Same())&&
            dt::Is(owner+country::intel_manager+8,owner)&&dt::Is(report-8,target)&&dt::Is(report,base+0x258B988)&&
            dt::Is(report+ent::CIntelData::intel,amount)&&dt::Is(report+0x58,level)&&
            dt::Is(report+0x60,current)&&dt::Is(report+0x38,stale)&&
            Resolve(base,db::CCountry,rt::CCountry_id,target)==other&&
            authority::Actor(base,actor,owner)&&diplomacy::Known(base,actor,target);
    }
    bool Target(std::int64_t& value)const noexcept {
        if(Pointer(base+0x8954F0)!=0x54894808245C8948ULL)return false;
        __try {
            using Compute=std::int64_t*(*)(Ptr,std::int64_t*,Ptr,Ptr,Ptr);
            return reinterpret_cast<Compute>(base+0x8954F0)(report,&value,owner,other,0)==&value;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    // 896548 writes the base level to the optional *third* argument.
    // 8965AE returns max(base, all active reports). The UI at 1649AAA
    // uses the same category key beginning at +10.
    bool Levels(Ptr key,Id& standard,Id& effective)const noexcept {
        __try {
            using Query=Id(*)(Ptr,Ptr,Id*);
            effective=reinterpret_cast<Query>(base+0x8964B0)(report,key,&standard);
            return standard<=effective&&effective<=0x7FFFFFFF;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool Has(unsigned bit)const noexcept {return (current&(Mask{1}<<bit))!=0;}
};
// 5CFC10..5D0031 is the engine's inverse table for 5CF810. A category
// level does not imply a fixed set of unlocks: treaties and mods alter the
// final mask. 894FC0 returns 2=current, 1=stale, 0=not observed.
constexpr const char* Fields[]{
    "ascension_perks","authority","capital_location","intel_casus_belli","civics",
    "diplomatic_pacts","diplomatic_pacts_secret","intel_economy_civships_locations","intel_economy_civships_orders",
    "intel_economy_colonies_full","intel_economy_colonies_high","intel_economy_colonies_low","intel_economy_colonies_med",
    "intel_empire_sprawl","envoy_locations","envoy_missions","envoy_names","ethics","factions","federation_name",
    "governors","heir","intel_military_admirals","intel_military_ai_prepare_war","intel_military_armies",
    "intel_military_fleet_details","intel_military_fleet_orders","intel_military_cloaked_fleets","intel_military_fleets",
    "intel_military_generals","intel_military_starbases","num_of_envoys","opinion_breakdown","origin",
    "relative_economy","relative_fleet","relative_power","intel_tech_relative_power","relics","resource_production",
    "rivalries","ruler","specialist_subject_tier","system_full_intel","intel_economy_systems_high",
    "intel_economy_systems_low","intel_economy_systems_med","intel_tech_num_category","intel_tech_current_research",
    "intel_tech_researched_all","intel_tech_scientists","galactic_community_vote_breakdown","intel_economy_waystations",
    "intel_military_arkship_colonies","intel_economy_deposits"
};
static_assert(std::size(Fields)==55);
struct Category {
    Ptr key{};
    Id standard{},effective{};
    J reports=J::array();
};
bool Categories(const Snapshot& s,J& result,Id offset,Id limit) {
    std::map<std::string,Category> categories;
    for(const auto& span:{s.normal,s.temporary})for(Id i=0;i<span.count;++i) {
        const auto entry=span.data+0x38ull*i;
        const auto name=engine::String(entry+0x10);
        Id level{},end{};
        if(!dt::Key(name)||!Read(entry+0x30,level)||level>0x7FFFFFFF)return false;
        auto& group=categories[name];
        if(!group.key)group.key=entry;
        if(span.slot==s.temporary.slot) {
            if(!Read(entry+0x34,end))return false;
            group.reports.push_back({{"level",level},{"end_date_hours_raw",end}});
        }else group.standard=(std::max)(group.standard,level);
        group.effective=(std::max)(group.effective,level);
    }
    J rows=J::array();
    Id index{};
    for(const auto& [name,group]:categories) {
        if(index++<offset||rows.size()>=limit)continue;
        Id standard{},effective{};
        if(!s.Levels(group.key,standard,effective)||standard!=group.standard||effective!=group.effective||
           engine::String(group.key+0x10)!=name)return false;
        rows.push_back({{"category",name},{"base_level",standard},{"current_level",effective},
            {"temporary_reports",group.reports}});
    }
    const auto next=offset+rows.size();
    result.update({{"rows",std::move(rows)},{"total_count",categories.size()},{"offset",offset},{"limit",limit},
        {"next_offset",next<categories.size()?J(next):J(nullptr)}});
    return true;
}
J Capital(const Snapshot& s) {
    Id id{},system{};
    if(!Read(s.other+country::capital,id)||id==InvalidId)return nullptr;
    const auto capital=construction::ResolveColony(s.base,s.target,id);
    const auto& at=capital.target;
    if(!capital.reason.empty()||!at.planet||at.country!=s.other||at.colony_id!=id||
       !Read(at.planet+ent::CPlanet::coordinate+ent::CCelestialCoordinate::origin,system)||
       !Resolve(s.base,db::CGalacticObject,rt::CGalacticObject_id,system)||!dt::Is(s.other+country::capital,id))return nullptr;
    return {{"colony_id",id},{"planet_id",at.planet_id},{"system_id",system}};
}
J Person(const Snapshot& s,Ptr field) {
    Id id{};
    if(!Read(field,id)||id==InvalidId)return nullptr;
    const auto person=Resolve(s.base,db::CLeader,rt::CLeader_id,id);
    if(!person||!dt::Is(person+ent::CLeader::country,s.target)||!dt::Is(field,id))return nullptr;
    return {{"leader_id",id},{"name",Name(s.base,person+0x38)}};
}
// 12AED15..12AED27 passes the contact as this and the viewer as r8.
// The three contacts-list widgets do the same, with both options false.
// The overall function returns a localization key. Each domain returns
// already-localized text. Do not derive tiers from raw foreign scores.
bool Compare(const Snapshot& s,unsigned bit,engine::detail::CString* out)noexcept {
    const auto b=s.base;
    if(!s.Has(bit)||!engine::semantic_detail::Profile(b)||Pointer(b+0x7FDD00)!=0x8B4D20EC83485340ULL||
       Pointer(b+0x7FC890)!=0x74894808245C8948ULL)return false;
    __try {
        if(bit==36) {
            using Function=void*(*)(Ptr,void*,Ptr);
            return Pointer(b+0x12AED27)==0x8D4890FF54DEB4E8ULL&&Pointer(b+0x7FCBE0)==0x74894808245C8948ULL&&
                Pointer(b+0x7FCC05)==0xC93345FFFFEA86E8ULL&&Pointer(b+0x7FB690)==0x44894C20244C894CULL&&
                reinterpret_cast<Function>(b+0x7FCBE0)(s.other,out,s.owner)==out;
        }
        struct Variant {unsigned bit;Ptr call,bytes,entry,check,mask;};
        static constexpr Variant variants[]{
            {34,0x1581518,0x8D4890FF27BB03E8ULL,0x7FD020,0x7FD0AE,0x22E8C14860438B48ULL},
            {35,0x1580AF8,0x8D4890FF27C1E3E8ULL,0x7FCCE0,0x7FCD6E,0x23E8C14860438B48ULL},
            {37,0x1581DB8,0x8D4890FF27B5C3E8ULL,0x7FD380,0x7FD40E,0x25E8C14860438B48ULL}
        };
        using Function=void*(*)(Ptr,void*,Ptr,bool,bool);
        for(const auto& v:variants)if(v.bit==bit)
            return Pointer(b+v.call)==v.bytes&&Pointer(b+v.entry)==0x57565510245C8948ULL&&
                Pointer(b+v.check)==v.mask&&reinterpret_cast<Function>(b+v.entry)(s.other,out,s.owner,false,false)==out;
        return false;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
J Comparisons(const Snapshot& s) {
    J result=J::object();
    constexpr const char* names[]{"economy","fleet","overall","technology"};
    constexpr const char* tiers[]{"pathetic","inferior","equivalent","superior","overwhelming"};
    std::string labels[5];
    for(unsigned i=0;i<5;++i)labels[i]=engine::Localize(s.base,"RELATIVE_POWER_"+std::to_string(i+1));
    for(unsigned i=0;i<std::size(names);++i) {
        if(!s.Has(i+34))continue;
        choice_message::Buffer value(s.base);
        J& row=result[names[i]];
        if(!Compare(s,i+34,&value.data))continue;
        const auto text=value.text();
        if(text.empty())continue;
        row={{"label",text},{"tier",nullptr}};
        for(unsigned n=0;n<5;++n) {
            const auto key="RELATIVE_POWER_"+std::to_string(n+1);
            if(text==key||(text==labels[n]&&std::count(std::begin(labels),std::end(labels),text)==1)) {
                row["tier"]=tiers[n];
                if(!labels[n].empty())row["label"]=labels[n];
                break;
            }
        }
    }
    return result;
}
J Visible(const Snapshot& s) {
    J fields=J::object();
    if(s.Has(34)||s.Has(35)||s.Has(36)||s.Has(37)) {
        fields["relative_power"]=Comparisons(s);
        fields["perspective"]="target_relative_to_viewer";
    }
    if(s.Has(1)||s.Has(4)||s.Has(21)||s.Has(33)) {
        const auto gov=Pointer(s.other+country::government);
        if(gov) {
            const auto definition=[&](Ptr at)->J {
                auto key=engine::DefinitionKey(Pointer(gov+at));
                return dt::Key(key)?J(std::move(key)):J(nullptr);
            };
            if(s.Has(1))fields["authority"]=definition(ent::CGovernment::authority);
            if(s.Has(4)) {
                const auto list=engine::DefinitionArrayKeys(gov+0x28,gov+0x34);
                fields["civics"]=list?J(*list):J(nullptr);
            }
            if(s.Has(21))fields["heir"]=Person(s,gov+ent::CGovernment::heir);
            if(s.Has(33))fields["origin"]=definition(ent::CGovernment::origin);
            if(!dt::Is(s.other+country::government,gov))return nullptr;
        }
    }
    if(s.Has(2))fields["capital_location"]=Capital(s);
    if(s.Has(13)) {
        std::int32_t size{};
        fields["empire_size"]=Read(s.other+country::empire_size,size)&&size>=0?J(size):J(nullptr);
    }
    if(s.Has(17)) {
        const auto list=engine::DefinitionArrayKeys(s.other+country::ethos+0x10,s.other+country::ethos+0x18);
        fields["ethics"]=list?J(*list):J(nullptr);
    }
    if(s.Has(19)) {
        Id id{};
        fields["federation_name"]=nullptr;
        if(Read(s.other+country::federation,id)&&id!=InvalidId) {
            const auto federation=Resolve(s.base,db::CFederation,rt::CFederation_id,id);
            bool member{};
            if(federation&&diplomatic_membership::Member(federation+fed::members,s.target,member)&&member&&
               dt::Is(s.other+country::federation,id))fields["federation_name"]=Name(s.base,federation+fed::name);
        }
    }
    if(s.Has(41))fields["ruler"]=Person(s,s.other+country::ruler);
    return fields;
}
J ReadCountry(Ptr b,Ptr actor,Id c,Id target,Id offset,Id limit) {
    Snapshot report;
    if(target==InvalidId||!report.Open(b,actor,c,target))return Deny("contact_intel_unavailable");
    J result={{"available",true},{"section","intelligence"},{"target_country_id",target},{"country_id",c},
        {"source","own_country_intel_manager"},{"intel_raw",std::to_string(report.amount)}};
    if(!Categories(report,result,offset,limit))return Deny("intel_category_reports_changed");
    std::int64_t equilibrium{};
    const bool trend=report.Target(equilibrium);
    result["target_intel_raw"]=trend?J(std::to_string(equilibrium)):J(nullptr);
    result["trend"]=trend?J(report.amount>equilibrium?"decreasing":report.amount<equilibrium?"increasing":"at_target"):J(nullptr);
    J current=J::array(),stale=J::array();
    for(unsigned i=0;i<std::size(Fields);++i) {
        if(report.Has(i))current.push_back(Fields[i]);
        else if(report.stale&(Mask{1}<<i))stale.push_back(Fields[i]);
    }
    result["unlocked_information"]=std::move(current);
    result["stale_information"]=std::move(stale);
    result["visible_information"]=Visible(report);
    result["readback_complete"]=true;
    result["trend_available"]=trend;
    result["readback_scope"]="own_intel_and_category_levels";
    if(!report.Stable()||!result["visible_information"].is_object())return Deny("contact_intel_changed");
    return result;
}
} // namespace intel
