#include "domains/design_catalog.hpp"
#include "domains/design_blank.hpp"
#include "domains/designs.hpp"
#include "domains/colonizer_build.hpp"
#include "sdk/semantics.hpp"
#include "core/authority.hpp"
#include <algorithm>
#include <map>
#include <set>

namespace ai_player::design_catalog {
namespace {
using Json=nlohmann::json;
using Address=std::uintptr_t;
using Id=std::uint32_t;
using Byte=std::uint8_t;
using engine::Read;
using engine::Pointer;
using engine::DefinitionKey;
namespace rt=sdk::rt;
namespace glob=sdk::glob;
constexpr auto templates=glob::TGameDatabase_CShipDesignTemplatesDatabase_pInstance;
struct Array {
    Address data{};
    Id count{};
    bool Open(Address field,Id bound=65536) {
        return field && Read(field,data) && Read(field+12,count) && count<=bound && (!count || data);
    }
    Address At(Id i) const { return i<count?Pointer(data+8*i):0; }
    bool Stable(Address field) const {
        Array other;
        return other.Open(field,131072)&&data==other.data&&count==other.count;
    }
};
struct Entry { Address ptr{};std::string set,kind;Address group{}; };
using Index=std::map<std::string,Entry,std::less<>>;
bool Register(Index& index,Entry item) {
    const auto key=DefinitionKey(item.ptr);
    if (key.empty() || key.find_first_of("\r\n\t")!=key.npos || key.find('\0')!=key.npos) return false;
    auto [it,fresh]=index.emplace(key,item);
    if (!fresh && it->second.ptr!=item.ptr) {it->second.ptr=0;return false;}
    return true;
}
// CShipDesignTemplatesDatabase. 861804, 861865 and 8618C5 walk the three
// typed arrays. Resolve component sets by pointer, never by a key prefix.
bool Components(Address b,Index& index,Id* ambiguous=nullptr) {
    const auto db=Pointer(b+templates);
    Array sets;
    if (!db || !sets.Open(db+0x38) || !sets.count) return false;
    bool complete=true;
    std::map<Address,std::string> classes;
    constexpr const char* kinds[]{"weapon","utility","strike_craft"};
    for (Id i=0;i<3;++i) {
        Array items;
        if (!items.Open(db+0x50+i*0x18)) {complete=false;continue;}
        for (Id j=0;j<items.count;++j) if (auto ptr=items.At(j)){
            auto [it,fresh]=classes.emplace(ptr,kinds[i]);
            if(!fresh&&it->second!=kinds[i])it->second="other";
        }
        if(!items.Stable(db+0x50+i*0x18))complete=false;
    }
    Id budget=131072;
    for (Id i=0;i<sets.count;++i) {
        const auto set=sets.At(i);
        const auto key=DefinitionKey(set);
        Array items;
        if (key.empty() || !items.Open(set+0x100,budget)) { complete=false;continue; }
        budget-=items.count;
        for (Id j=0;j<items.count;++j) {
            const auto ptr=items.At(j);
            if (!ptr || Pointer(ptr+rt::CComponentTemplate_component_set)!=set) {complete=false;continue;}
            // Duplicate MOD definitions disable only their ambiguous key.
            // An incomplete traversal still invalidates the writable index.
            if(!Register(index,{ptr,key,classes.contains(ptr)?classes.at(ptr):"other",set})){
                auto it=index.find(DefinitionKey(ptr));
                if(it==index.end()||it->second.ptr)complete=false;
            }
        }
        if(!items.Stable(set+0x100))complete=false;
    }
    if(ambiguous)*ambiguous=static_cast<Id>(std::ranges::count_if(index,[](const auto& pair){return !pair.second.ptr;}));
    return complete&&Pointer(b+templates)==db&&sets.Stable(db+0x38);
}
bool Definitions(Address b,bool hull,Index& index) {
    const auto db=Pointer(b+(hull?glob::TGameDatabase_CShipSizeDatabase_pInstance:templates));
    Array items;
    if (!db || !items.Open(db+(hull?rt::TGameDatabase_items:0x20)) || !items.count) return false;
    bool complete=true;
    for (Id i=0;i<items.count;++i) complete &= Register(index,{items.At(i),{},{}});
    return complete;
}
bool Profile(Address b) {
    return Pointer(b+0x11F0EF7)==0x2c40634820788b4cULL &&
        Pointer(b+0x11F0F72)==0x0f00000230868b49ULL &&
        Pointer(b+0x11F0FD4)==0x0fc084ff544897e8ULL &&
        Pointer(b+0x735870)==0x74894808245c8948ULL &&
        Pointer(b+sdk::fn::CComponentTemplate_CanBeBuiltBy)==0x74894810245c8948ULL &&
        Pointer(b+0x722536)==0xb60f44fffffbb5e8ULL;
}
bool Check(Address b,Address object,Address country,bool component,bool& value) noexcept {
    if (!Profile(b)) return false;
    __try {
        // 11F0FCE..11F0FD9 applies the section conditions to the selected
        // actor. Use only the bound AI country, never the local UI country.
        value=component?reinterpret_cast<bool(*)(Address,Address,Id)>(b+sdk::fn::CComponentTemplate_CanBeBuiltBy)(object,country,0):
            reinterpret_cast<bool(*)(Address,Address)>(b+0x735870)(object,country);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// 4.6.2 domestic new-design selector: 11DEA9E filters hull flags, 11DEAC3
// asks the game for this country's eligibility, 11DEACC skips growth-only
// stages. A saved example, a working yard and the empire's funds play no part.
HullAccess Access(Address b,Address object,Address actor) noexcept {
    HullAccess out{object};
    std::uint64_t flags{};
    if(!object||!actor||!Read(object+rt::CShipSize_flags,flags))return out;
    out.designable=(flags&2)!=0;
    if(Pointer(b+0x11dea9e)!=0x2500000100868b48ULL||Pointer(b+0x11deaa5)!=0xf883480000400225ULL||
       Pointer(b+0x11deac3)!=0x74c084ff446e48e8ULL||Pointer(b+0x11deacc)!=0xc14800000100868bULL||
       Pointer(b+0x625910)!=0x83485708245c8948ULL||Pointer(b+0x62595d)!=0xa8e8d78b48c03345ULL||
       Pointer(b+0xe4a225)!=0x4800002f588a8b48ULL||Pointer(b+0xe4a24f)!=0x4c00000318968d48ULL||
       Pointer(b+0xe4a268)!=0xcc00000098a0ff48ULL||
       Pointer(b+0x62596c)!=0xa9e8cb8b48d78b48ULL||Pointer(b+0x62597b)!=0x8b48d78b48c03345ULL)return out;
    __try {
        // 625963 delegates the hull's technology list (+318) to the tech
        // authority (+2F58, virtual +98) before checking the other conditions.
        out.unlocked=reinterpret_cast<bool(*)(Address,Address,void*)>(b+0xe4a210)(object,actor,nullptr);
        out.eligible=reinterpret_cast<bool(*)(Address,Id,Address)>(b+0x625910)(object,0,actor);
        out.selectable=out.eligible&&(flags&0x84002)==2;
        out.known=true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {}
    return out;
}
struct Slot { Id index;std::string key;Byte size,type; };
struct Section { bool wildcard{}; Json hulls=Json::array();std::vector<Slot> slots; };
bool ReadSection(Address ptr,const Index& hulls,Section& s) {
    // 11F0F64..11F0FA2 checks +230 ship-size pointers or +240 fallback.
    Array sizes,slots;
    Byte wildcard{};
    if (!ptr || !sizes.Open(ptr+0x230,4096) || !Read(ptr+0x240,wildcard) || wildcard>1 ||
        !slots.Open(ptr+rt::CSectionTemplate_slots,512)) return false;
    s.wildcard=wildcard!=0;
    for (Id i=0;i<sizes.count;++i) {
        const auto size=sizes.At(i);
        const auto key=DefinitionKey(size);
        if (!size || !hulls.contains(key) || hulls.at(key).ptr!=size) return false;
        s.hulls.push_back(key);
    }
    for (Id i=0;i<slots.count;++i) {
        const auto at=slots.data+i*rt::CComponentSlot_size;
        Slot slot{i,engine::String(at+rt::CComponentSlot_name),0,0};
        if (slot.key.empty() || !Read(at+rt::CComponentSlot_size_kind,slot.size) ||
            !Read(at+rt::CComponentSlot_type_kind,slot.type)) return false;
        s.slots.push_back(std::move(slot));
    }
    return true;
}
bool Matches(const Slot& s,Byte size,Byte type) {
    return (s.size==rt::kComponentSizeAny || s.size==size) && (s.type==rt::kComponentTypeAny || s.type==type);
}
Json Number(Address at) {
    std::int64_t raw{};
    return Read(at,raw) && raw>=-9007199254740991LL && raw<=9007199254740991LL?Json(raw/100000.0):Json(nullptr);
}
Json Sum(Address at,Address delta){
    std::int64_t n{},d{};
    constexpr std::int64_t limit=9007199254740991LL;
    if(!Read(at,n)||!Read(delta,d)||n>limit||n< -limit||d>limit||d< -limit||
       n+d>limit||n+d< -limit)return nullptr;
    return (n+d)/100000.0;
}
Json Integer(Address at){
    std::int32_t n{};
    return Read(at,n)?Json(n):Json(nullptr);
}
// Resolve modifier keys by the current game's registry. MODs can change
// the order of the entries, so a numeric table of familiar IDs is unsafe.
Json Modifiers(Address b,Address component){
    const auto table=b+glob::CModifier_Definitions,at=component+0x2f8+rt::CModifier_entries;
    Array defs,list;
    if(!defs.Open(table,131072)||!list.Open(at,1024))return nullptr;
    Json rows=Json::array();
    for(Id i=0;i<list.count;++i){
        const auto row=list.data+i*rt::CModifier_entry_size;
        Id type{};
        std::int64_t raw{};
        if(!Read(row,raw)||!Read(row+rt::CModifierEntry_type,type)||type>=defs.count)return nullptr;
        const auto key=engine::String(defs.data+type*rt::CModifierDefinition_size+0x10);
        if(key.empty()||!engine::IsUtf8(key))return nullptr;
        rows.push_back({{"key",key},{"value_raw",std::to_string(raw)},{"value",Number(row)}});
    }
    if(!list.Stable(at)||!defs.Stable(table))return nullptr;
    return rows;
}
Json Stats(Address b,const Entry& item){
    const auto ptr=item.ptr;
    if(item.kind=="weapon"){
        // 72644D, 726B74 and 7272C2..7275DE are the running build's
        // tooltip readers. Shield penetration follows armor in memory.
        if(Pointer(b+0x72644d)!=0x48000011c0978b48ULL||Pointer(b+0x726b74)!=0x4800001190878b48ULL||
           Pointer(b+0x7272d0)!=0x00000011f0bf8348ULL)return nullptr;
        return {{"range",Number(ptr+0x1190)},{"minimum_range",Number(ptr+0x1198)},
            {"cooldown",Number(ptr+0x1188)},{"minimum_windup",Number(ptr+0x1178)},
            {"maximum_windup",Sum(ptr+0x1178,ptr+0x1180)},{"firing_arc",Number(ptr+0x11b0)},
            {"accuracy",Number(ptr+0x11a0)},{"tracking",Number(ptr+0x11a8)},
            {"minimum_damage",Number(ptr+0x11c0)},{"damage_span",Number(ptr+0x11c8)},
            {"maximum_damage",Sum(ptr+0x11c0,ptr+0x11c8)},{"hull_multiplier",Number(ptr+0x11d0)},
            {"armor_multiplier",Number(ptr+0x11d8)},{"shield_multiplier",Number(ptr+0x11e0)},
            {"shield_penetration",Number(ptr+0x11f0)},{"armor_penetration",Number(ptr+0x11e8)},
            {"size_damage_factor",Number(ptr+0x11f8)},{"collateral_minimum_damage",Number(ptr+0x1210)},
            {"collateral_maximum_damage",Sum(ptr+0x1210,ptr+0x1218)},{"collateral_range",Number(ptr+0x1220)},
            {"chain_minimum_damage",Number(ptr+0x1228)},{"chain_maximum_damage",Sum(ptr+0x1228,ptr+0x1230)},
            {"chain_range",Number(ptr+0x1238)},{"chain_count",Integer(ptr+0x1240)}};
    }
    if(item.kind=="strike_craft"){
        // 72E4E5..F3 adds the damage span, 72E6E0..72E963 pairs
        // cooldown, accuracy, tracking and both ranges with tooltip keys.
        if(Pointer(b+0x72e4e5)!=0x4900001200be8b49ULL||Pointer(b+0x72e6e0)!=0x4c000011908e8d4dULL||
           Pointer(b+0x72e75b)!=0x48000011b08e8d4dULL||Pointer(b+0x72f4bc)!=0x8900001170868b41ULL)return nullptr;
        return {{"craft_count",Integer(ptr+0x1170)},{"minimum_damage",Number(ptr+0x11f8)},
            {"damage_span",Number(ptr+0x1200)},{"maximum_damage",Sum(ptr+0x11f8,ptr+0x1200)},
            {"cooldown",Number(ptr+0x1190)},{"range",Number(ptr+0x1198)},{"engagement_range",Number(ptr+0x11a8)},
            {"accuracy",Number(ptr+0x11b0)},{"tracking",Number(ptr+0x11b8)},{"evasion",Number(ptr+0x11f0)},
            {"hull_multiplier",Number(ptr+0x1208)},{"armor_multiplier",Number(ptr+0x1210)},
            {"shield_multiplier",Number(ptr+0x1218)},{"armor_penetration",Number(ptr+0x1220)},
            {"shield_penetration",Number(ptr+0x1228)},{"size_damage_factor",Number(ptr+0x1230)},
            {"hull_points",Number(ptr+0x12a8)},{"shield_points",Number(ptr+0x1280)},{"armor_points",Number(ptr+0x1288)}};
    }
    if(item.kind=="utility"){
        if(Pointer(b+0x729531)!=0x83c7000011708389ULL||Pointer(b+0x729555)!=0x4800001190838948ULL)return nullptr;
        const auto behavior=engine::String(ptr+0x1190);
        return {{"sensor_range",Integer(ptr+0x1170)},{"hyperlane_range",Integer(ptr+0x1174)},
            {"ship_behavior",behavior.empty()||!engine::IsUtf8(behavior)?Json(nullptr):Json(behavior)},
            {"modifiers",Modifiers(b,ptr)}};
    }
    return nullptr;
}
struct Placement {
    Id design{},stageIndex{};
    Address object{},stage{},mount{},sectionObject{},rootHull{};
    std::string rootKey;
    design_blank::Draft blank;
    const char* reason="owned_design_stage_or_slot_unavailable";
    std::map<Address,Address> cores;
    Slot slot{};
    Json snapshot,description;
    bool Open(Address b,Id country,const Json& params){
        stageIndex=params.value("stage_index",0u);
        if(params.contains("base_design_id")){
            design=params.at("base_design_id").get<Id>();
            snapshot=designs::CurrentSource(b,country,design);
            if(!snapshot.is_object()||!snapshot.contains("stages"))return false;
            object=engine::Resolve(b,sdk::db::CShipDesign,rt::CShipDesign_id,design);
        }else{
            rootKey=params.at("hull_key").get<std::string>();
            const auto access=design_blank::Lookup(b,country,rootKey);
            const auto actor=engine::Resolve(b,sdk::db::CCountry,rt::CCountry_id,country);
            reason=!access.known?"native_hull_eligibility_unavailable":"hull_not_selectable";
            if(!access.selectable||!authority::Actor(b,country,actor))return false;
            rootHull=access.object;
            if(auto issue=blank.Prepare(b,actor,country,rootHull)){reason=issue;return false;}
            object=blank.address();
            reason="new_hull_stage_or_slot_unavailable";
            snapshot={{"stages",designs::DraftLayout(b,object)}};
        }
        if(!snapshot.at("stages").is_array()||stageIndex>=snapshot.at("stages").size())return false;
        Array stages;
        if(!object||!stages.Open(object+rt::CShipDesign_stages,32)||stageIndex>=stages.count)return false;
        stage=stages.data+0x110*stageIndex;
        const auto hull=Pointer(stage+rt::CShipGrowthStage_ship_size);
        const auto& source=snapshot.at("stages").at(stageIndex);
        std::uint64_t flags{};
        if(!hull||!Read(hull+rt::CShipSize_flags,flags)||!(flags&2)||
           Json(DefinitionKey(hull))!=source.at("hull_key"))return false;
        description={{"stage_index",stageIndex},{"hull_key",source.at("hull_key")}};
        if(rootHull)description.update({{"draft_source","native_hull_designer"},{"root_hull_key",rootKey}});
        else description["base_design_id"]=design;
        if(!params.contains("section_index")){
            Array parts;
            const auto field=stage+rt::CShipGrowthStage_components;
            if(!parts.Open(field,256))return false;
            for(Id i=0;i<parts.count;++i){
                const auto item=parts.At(i),set=Pointer(item+rt::CComponentTemplate_component_set);
                if(!item||!set||!cores.emplace(set,item).second)return false;
            }
            description["kind"]="required_component_set";
            return parts.Stable(field);
        }
        const auto section=params.at("section_index").get<Id>();
        Array sections,slots;
        if(!sections.Open(stage+rt::CShipGrowthStage_sections,256)||section>=sections.count||
           section>=source.at("sections").size())return false;
        const auto selected=sections.At(section),definition=Pointer(selected+rt::CShipDesignSection_template);
        const auto& sectionRow=source.at("sections").at(section);
        if(!selected||!definition||Json(DefinitionKey(definition))!=sectionRow.at("section_key"))return false;
        if(params.at("category")=="sections"){
            sectionObject=selected;
            description.update({{"kind","section_mount"},{"section_index",section},
                {"section_slot",sectionRow.at("section_slot")},{"installed_section_key",sectionRow.at("section_key")}});
            return sections.Stable(stage+rt::CShipGrowthStage_sections);
        }
        const auto pos=params.at("slot_index").get<Id>();
        if(!slots.Open(definition+rt::CSectionTemplate_slots,512)||pos>=slots.count||
           pos>=sectionRow.at("slots").size())return false;
        mount=slots.data+pos*rt::CComponentSlot_size;
        slot.index=pos;slot.key=engine::String(mount+rt::CComponentSlot_name);
        const auto& slotRow=sectionRow.at("slots").at(pos);
        if(slot.key.empty()||Json(slot.key)!=slotRow.at("slot_key")||!Read(mount+rt::CComponentSlot_size_kind,slot.size)||
           !Read(mount+rt::CComponentSlot_type_kind,slot.type))return false;
        description.update({{"kind","section_slot"},{"section_index",section},{"section_key",sectionRow.at("section_key")},
            {"slot_index",pos},{"slot_key",slot.key},{"installed_component_key",slotRow.at("component_key")},
            {"size_kind",slot.size},{"type_kind",slot.type}});
        return slots.Stable(definition+rt::CSectionTemplate_slots)&&sections.Stable(stage+rt::CShipGrowthStage_sections);
    }
    bool Stable(Address b,Id country) const {
        if(rootHull){
            const auto access=design_blank::Lookup(b,country,rootKey);
            return access.selectable&&access.object==rootHull&&
                stage==Pointer(object+rt::CShipDesign_stages)+0x110*stageIndex&&
                designs::DraftLayout(b,object)==snapshot.at("stages");
        }
        return object==engine::Resolve(b,sdk::db::CShipDesign,rt::CShipDesign_id,design)&&
            stage==Pointer(object+rt::CShipDesign_stages)+0x110*stageIndex&&
            designs::CurrentSource(b,country,design)==snapshot;
    }
};
bool Allowed(Address b,Address component,Address stage,Address actor,Address mount,bool& allowed) noexcept {
    // Engine designer FAE0E2..F3 forwards these exact values. Call the
    // lower check with the controlled empire, never the UI's local player.
    if(!component||!stage||!actor||Pointer(b+0x723a90)!=0x44894c08245c8948ULL||
       Pointer(b+0xfae0f3)!=0x0fc084ff775998e8ULL)return false;
    __try {
        allowed=reinterpret_cast<bool(*)(Address,Address,Address,Address,void*)>(b+0x723a90)(
            component,stage,actor,mount,nullptr);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
}

HullAccess Hull(Address b,Id country,std::string_view key) {
    const auto actor=engine::Resolve(b,sdk::db::CCountry,rt::CCountry_id,country);
    Index hulls;
    if(key.empty()||!authority::Actor(b,country,actor))return {};
    Definitions(b,true,hulls);
    const auto it=hulls.find(key);
    if(it==hulls.end()||!it->second.ptr)return {};
    const auto result=Access(b,it->second.ptr,actor);
    return authority::Actor(b,country,actor)?result:HullAccess{};
}
std::map<std::string,Address,std::less<>> ComponentsByKey(Address b) {
    Index index;
    if (!b || !Components(b,index)) return {};
    std::map<std::string,Address,std::less<>> result;
    for (const auto& [key,entry]:index) if(entry.ptr)result.emplace(key,entry.ptr);
    return result;
}

Address Component(Address b,std::string_view key) {
    if (key.empty()) return 0;
    const auto index=ComponentsByKey(b);
    auto it=index.find(key);
    return it==index.end()?0:it->second;
}

Json Options(Address b,Id country,const Json& params) {
    const auto actor=engine::Resolve(b,sdk::db::CCountry,rt::CCountry_id,country);
    if (!authority::Actor(b,country,actor) || !params.is_object()) return nullptr;
    for (auto& [k,v]:params.items()) {
        if (k=="offset" || k=="limit") { if (!v.is_number_integer() || v.get<std::uint64_t>()>0x100000) return nullptr; }
        else if(k=="base_design_id"||k=="stage_index"||k=="section_index"||k=="slot_index"){
            auto bound=k=="base_design_id"?UINT32_MAX:k=="stage_index"?32u:k=="section_index"?256u:512u;
            if(!v.is_number_integer()||v<0||v>=bound)return nullptr;
        }
        else if (k=="detail" || k=="available_only") { if (!v.is_boolean()) return nullptr; }
        else if (k=="category" || k=="component_key" || k=="set_key" || k=="hull_key" || k=="section_key" || k=="slot_key") {
            if (!v.is_string() || v.get_ref<const std::string&>().empty()) return nullptr;
        } else return nullptr;
    }
    const auto category=params.value("category","hulls"),hull=params.value("hull_key","");
    const auto section=params.value("section_key",""),slot=params.value("slot_key",""),component=params.value("component_key","");
    const auto group=params.value("set_key","");
    const bool based=params.contains("base_design_id");
    const bool indexed=params.contains("stage_index")||params.contains("section_index")||params.contains("slot_index");
    // Keep plain hull/section/slot-key searches structural. An explicit
    // stage (or indexed slot) requests a concrete native draft.
    const bool placed=based||(!hull.empty()&&indexed);
    const bool sizes=category=="hulls",parts=category=="components",sections=category=="sections";
    const Id offset=params.value("offset",0u),limit=params.value("limit",8u);
    if (!limit || limit>32 || (!sizes&&!parts&&!sections) || (!parts&&(!component.empty()||!group.empty())) ||
        (based&&!hull.empty())||(!placed&&indexed)||
        (parts&&params.contains("section_index")!=params.contains("slot_index"))||
        (sections&&placed&&(!params.contains("section_index")||params.contains("slot_index")))||
        (placed&&(!slot.empty()||(parts&&!section.empty())))||
        (sizes && (placed||!section.empty() || !slot.empty()))) return nullptr;
    Placement target;
    if(placed&&!target.Open(b,country,params)){
        Json failed={{"category",category},{"country_id",country},{"readback_complete",false},
            {"options",Json::array()},{"reason",target.reason},{"next_offset",nullptr}};
        if(based)failed["base_design_id"]=params.at("base_design_id");
        else failed["hull_key"]=hull;
        return failed;
    }
    const bool available=params.value("available_only",false),detail=params.value("detail",false);
    const bool structural=parts&&!placed&&(!section.empty() || !slot.empty() || !hull.empty());
    const auto stageHull=placed?target.description.at("hull_key").get<std::string>():hull;
    Index hulls,templatesByKey,components;
    bool complete=true;
    if (sizes || sections || structural) complete &= Definitions(b,true,hulls);
    if (sections || structural) complete &= Definitions(b,false,templatesByKey);
    Id ambiguous{};
    if (parts) complete &= Components(b,components,&ambiguous)&&!ambiguous;
    std::map<std::string,Section> layouts;
    std::vector<Slot> accepted;
    if (sections || structural) for (const auto& [key,item]:templatesByKey) {
        if (!section.empty() && key!=section) continue;
        Section s;
        if (!ReadSection(item.ptr,hulls,s)) { complete=false;continue; }
        if (!stageHull.empty() && (!hulls.contains(stageHull) || !hulls.at(stageHull).ptr ||
            (!s.wildcard && std::find(s.hulls.begin(),s.hulls.end(),stageHull)==s.hulls.end()))) continue;
        if(sections&&placed&&!design_blank::FitsMount(target.sectionObject,item.ptr))continue;
        if (!slot.empty()) std::erase_if(s.slots,[&](const Slot& a){return a.key!=slot;});
        if (!slot.empty() && s.slots.empty()) continue;
        if (structural) accepted.insert(accepted.end(),s.slots.begin(),s.slots.end());
        else layouts.emplace(key,std::move(s));
    }
    // A hull definition alone cannot prove country eligibility. Link owned
    // designs and a bounded sample of native shipyard validations instead.
    const auto owned=sizes?designs::OwnedHulls(b,country):std::nullopt;
    // A growth stage can have its own hull. It is a draft source on the
    // parent design, never a separately purchasable shipyard design.
    std::map<std::string,Json> stageSources;
    std::map<std::string,Id> sourceCounts;
    bool sourcesKnown=owned.has_value();
    if(owned)for(const auto& group:*owned)for(const auto id:group.second){
        const auto object=engine::Resolve(b,sdk::db::CShipDesign,rt::CShipDesign_id,id);
        Array stages;
        if(!object||!stages.Open(object+rt::CShipDesign_stages,32)||!stages.count){sourcesKnown=false;continue;}
        for(Id i=0;i<stages.count;++i){
            const auto key=DefinitionKey(Pointer(stages.data+0x110*i+rt::CShipGrowthStage_ship_size));
            if(key.empty()||(!i&&key!=group.first)){sourcesKnown=false;continue;}
            if(!hull.empty()&&hull!=key)continue;
            if(++sourceCounts[key]<=(detail?32u:4u))
                stageSources[key].push_back(Json{{"base_design_id",id},{"stage_index",i}});
        }
        if(!stages.Stable(object+rt::CShipDesign_stages))sourcesKnown=false;
    }
    std::map<Id,Json> quotes;
    if (owned && (detail || available || !hull.empty()) && colonizer_build::MilitaryAvailable(b)) {
        Id filter=engine::InvalidId;
        if (!hull.empty() && owned->contains(hull) && !owned->at(hull).empty())
            filter=owned->at(hull).front();
        const auto page=colonizer_build::MilitaryOptions(b,country,0,filter==engine::InvalidId?32:4,engine::InvalidId,filter);
        if (page.is_object() && page.contains("options")) for (const auto& q:page["options"]) {
            if (q.contains("can_build") && q.at("can_build")==true && q.contains("design_id") &&
                q.contains("starbase_id") && q.contains("effective_cost") && q["effective_cost"].is_object())
                quotes.try_emplace(q.at("design_id").get<Id>(),q);
        }
    }
    Json rows=Json::array();
    std::map<Address,Id> variants;
    for(const auto& [key,item]:components)if(item.ptr)++variants[item.group];
    Id count{},unknown{};
    const auto& entries=sizes?hulls:sections?templatesByKey:components;
    for (const auto& [key,item]:entries) {
        if (!item.ptr || (sizes && !hull.empty() && hull!=key) || (sections && !layouts.contains(key)) ||
            (parts && ((!component.empty() && component!=key)||(!group.empty()&&group!=item.set)))) continue;
        Byte size{},type{};
        bool matching=true;
        if (parts) {
            if (!Read(item.ptr+rt::CComponentTemplate_size_kind,size) || !Read(item.ptr+rt::CComponentTemplate_type_kind,type)) {
                complete=false;continue;
            }
            if (structural && !std::ranges::any_of(accepted,[&](const Slot& s){return Matches(s,size,type);})) continue;
            if(placed){
                matching=target.mount?Matches(target.slot,size,type):target.cores.contains(item.group);
                if(!matching&&component.empty())continue;
            }
        }
        bool pass{};
        const auto access=sizes?Access(b,item.ptr,actor):HullAccess{};
        const bool designable=access.designable;
        const auto* ownedIds=owned && owned->contains(key)?&owned->at(key):nullptr;
        const Json* quote=nullptr;
        if (ownedIds) for (auto ref:*ownedIds) if (quotes.contains(ref)) {quote=&quotes.at(ref);break;}
        bool checked=!sizes && Check(b,item.ptr,actor,parts,pass);
        if (quote) checked=pass=true;
        bool allowed=pass,valid=checked;
        if(sizes&&access.known){valid=true;allowed=access.selectable;}
        if(parts&&placed){
            if(!matching){allowed=false;valid=true;}
            else if(checked&&pass)valid=Allowed(b,item.ptr,target.stage,actor,target.mount,allowed);
        }
        if (!valid) ++unknown;
        if (available && (!valid || !allowed)) continue;
        if (count++<offset || rows.size()>=limit) continue;
        const auto name=engine::Localize(b,key);
        Json row{{"key",key},{"localized_name",name.empty()?Json(nullptr):Json(name)},
            {"country_can_build",checked?Json(pass):Json(nullptr)},{"effective_cost",nullptr},
            {"availability_state",valid?(allowed?"available":"unavailable"):"unknown"}};
        if (!valid||!allowed)row["reason"]=!matching?"slot_or_required_set_mismatch":
            !checked?"country_validation_unavailable":!pass?"native_requirements_rejected":
            !valid?"native_slot_check_unavailable":"native_slot_requirements_rejected";
        if (sizes) {
            row["hull_key"]=key;
            row["designable"]=designable;
            row["country_unlocked"]=access.known?Json(access.unlocked):Json(nullptr);
            row["country_hull_requirements_met"]=access.known?Json(access.eligible):Json(nullptr);
            row["designer_selectable"]=access.known?Json(access.selectable):Json(nullptr);
            row["buildability_scope"]="sampled_owned_design_and_shipyard";
            if(access.known&&!access.selectable)row["reason"]=!designable?"ship_size_not_designable":
                !access.unlocked?"hull_technology_required":!access.eligible?"country_hull_requirements_rejected":
                "not_a_standalone_designer_hull";
            row["owned_design_count"]=owned?Json(ownedIds?ownedIds->size():0):Json(nullptr);
            row["stage_sources_complete"]=sourcesKnown;
            if(sourcesKnown){
                row["stage_sources"]=stageSources.contains(key)?stageSources.at(key):Json::array();
                row["stage_source_count"]=sourceCounts[key];
                row["stage_sources_truncated"]=sourceCounts[key]>row["stage_sources"].size();
                if(designable&&!sourceCounts[key]){
                    row["draft_source_state"]="no_current_owned_stage_for_hull";
                    row["referenced_source_query"]={{"method","get_ship_designs"},{"params",{{"hull_key",key}}}};
                }
            }
            if (ownedIds) {
                row["example_design_id"]=ownedIds->front();
                if (detail) row["owned_design_ids"]=std::vector<Id>(ownedIds->begin(),
                    ownedIds->begin()+std::min<size_t>(ownedIds->size(),8));
            }
            if (quote) {
                row["example_design_id"]=quote->at("design_id");
                row["quote_starbase_id"]=quote->at("starbase_id");
                row["effective_cost"]=quote->at("effective_cost");
                row["cost_source"]="named_owned_design_and_shipyard";
            }
        } else if (sections) {
            auto& s=layouts.at(key);
            if(placed){
                row["section_index"]=target.description.at("section_index");
                row["section_slot"]=target.description.at("section_slot");
                row["currently_installed"]=target.description.at("installed_section_key")==Json(key);
            }
            row["section_key"]=key;
            row["hull_keys"]=s.hulls;
            row["any_hull"]=s.wildcard;
            row["slot_count"]=s.slots.size();
            if (placed || detail || !section.empty() || !slot.empty()) {
                row["slots"]=Json::array();
                for (const auto& a:s.slots) row["slots"].push_back({{"slot_key",a.key},{"slot_index",a.index},
                    {"size_kind",a.size},{"type_kind",a.type}});
            }
        } else {
            row.update({{"component_key",key},{"set_key",item.set},{"kind",item.kind},
                {"set_variant_count",variants.at(item.group)},{"size_kind",size},{"type_kind",type},
                {"power",Number(item.ptr+0x2F0)}});
            if(placed){
                row["slot_or_core_set_matches"]=matching;
                row["native_slot_allowed"]=valid?Json(allowed):Json(nullptr);
                row["currently_installed"]=target.mount?target.description.at("installed_component_key")==key:
                    (matching&&target.cores.at(item.group)==item.ptr);
            }
            if(detail||!component.empty()||!group.empty()){
                auto name=engine::Localize(b,item.set),icon=engine::String(item.group+0xc8);
                row["set_localized_name"]=name.empty()?Json(nullptr):Json(name);
                row["set_icon"]=icon.empty()||!engine::IsUtf8(icon)?Json(nullptr):Json(icon);
                row["base_stats"]=Stats(b,item);
                row["stat_scope"]="component_template_before_empire_and_ship_modifiers";
                if(row.at("base_stats").is_null())row["stat_reason"]="component_kind_or_stat_profile_unverified";
            }
        }
        rows.push_back(std::move(row));
    }
    if (!authority::Actor(b,country,actor)||(placed&&!target.Stable(b,country))) return nullptr;
    const auto next=offset+rows.size();
    return {{"category",category},{"country_id",country},{"readback_complete",complete},
        {"cost_reason","requires_complete_design_and_shipyard_quote"},{"availability_scope",
        sizes?"native_domestic_designer_selection":sections?(placed?"selected_mount_and_country_requirements":"country_section_requirements"):
            placed?"country_and_current_native_stage_requirements":"country_component_requirements"},
        {"slot_filter",placed?"native_selected_stage":structural?"type_and_size_only":"none"},{"design_validation_required",true},
        {"placement",target.description},{"ambiguous_component_keys",ambiguous},
        {"unknown_count",unknown},{"offset",offset},{"limit",limit},{"total_count",count},
        {"returned_count",rows.size()},{"has_more",next<count},{"next_offset",next<count?Json(next):Json(nullptr)},
        {"mp_supported",false},{"options",std::move(rows)}};
}
}
