#include "domains/government.hpp"
#include "domains/empire_reforms.hpp"
#include "domains/reform_limits.hpp"
#include "domains/leader_orders.hpp"
#include "domains/situation_log.hpp"
#include "domains/diplomatic_action.hpp"
#include "domains/first_contact.hpp"
#include "domains/colony_resolver.hpp"
#include "core/p0_effects.hpp"
#include "domains/tradition_quote.hpp"
#include "domains/science_identity.hpp"
#include "domains/science_leader.hpp"
#include "domains/diplomacy_read.hpp"
#include "domains/fleet_native.hpp"
#include "domains/charge_readback.hpp"

#include "sdk/access.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <map>
#include <set>
#include <utility>
#include <vector>

#include "leader_orders.inc"

namespace ai_player {
namespace {

using Json = nlohmann::json;
namespace fields = sdk::ent::CCountry;
namespace leader_fields = sdk::ent::CLeader;
namespace relation_fields = sdk::ent::CRelation;
namespace government_fields = sdk::ent::CGovernment;
namespace seat_fields = sdk::ent::CCouncilPosition;

constexpr std::uint32_t MaxRows = 24;
constexpr std::uint32_t MaxScan = 256;
constexpr std::uint32_t MaxArrayCount = 65536;
constexpr std::uint32_t HoursPerYear = 360 * 24;

Json StringOrNull(std::string value) {
    return value.empty() ? Json(nullptr) : Json(std::move(value));
}

Json IdOrNull(std::uint32_t id) {
    return id == engine::InvalidId ? Json(nullptr) : Json(id);
}

Json Page(std::string_view key, Json rows, std::uint32_t offset, std::uint32_t next, std::uint32_t count) {
    Json page = {{"offset", offset}, {"next_offset", next < count ? Json(next) : Json(nullptr)}};
    page[std::string(key)] = std::move(rows);
    return page;
}

Json Definition(std::uintptr_t address) {
    return StringOrNull(engine::DefinitionKey(engine::Pointer(address)));
}

Json Leader(std::uintptr_t base, std::uint32_t id, std::uint32_t country_id, std::uint32_t hours) {
    const auto leader = engine::Resolve(base, sdk::db::CLeader, sdk::rt::CLeader_id, id);
    std::uint32_t owner = engine::InvalidId;
    if (!leader || !engine::Read(leader + leader_fields::country, owner) || owner != country_id) return nullptr;

    // LeaderManager::ReadLeader observes the CPersistentName at +0x38 and its key at +0x50.
    constexpr std::ptrdiff_t LeaderName = 0x38;
    std::int32_t level = 0;
    const bool has_level = engine::Read(leader + leader_fields::level, level) && level >= 0;
    std::int32_t age = 0;
    std::uint32_t age_date = 0;
    const bool has_age = engine::Read(leader + leader_fields::age, age) && age >= 0
        && engine::Read(leader + leader_fields::date, age_date) && age_date != 0 && hours >= age_date;
    std::uint32_t species = engine::InvalidId;
    engine::Read(leader + leader_fields::species, species);

    std::uint8_t type{};
    const bool location=engine::Read(leader+leader_fields::location,type);
    std::uint8_t council{};
    std::uint32_t target{},seat{};
    const bool onDuty=location && engine::Read(leader+leader_fields::location+8,target);
    const bool councilKnown=engine::Read(leader+leader_fields::council_location,council) &&
        engine::Read(leader+leader_fields::council_location+8,seat);
    // CAssignLeaderCommand::IsValid 1ED5AF0 and ACA89F..ACAA42.
    // These are independent gates, not a promise that the target is legal.
    static_assert(sdk::kExeTimestamp==0x6B12A621 && fields::ruler==0x1FB0 && leader_fields::cooldown==0x748);
    const auto country=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,country_id);
    const auto cls=engine::Pointer(leader+leader_fields::class_);
    std::int32_t cooldown{};
    std::uint32_t ruler{},mask{};
    std::uint8_t flags{};
    const bool rulerKnown=country && engine::Read(country+fields::ruler,ruler);
    const bool classKnown=cls && engine::Read(cls+0x1A8,mask);
    const bool flagKnown=engine::Read(leader+0xB80,flags);
    const bool cooldownKnown=engine::Read(leader+leader_fields::cooldown,cooldown);
    const auto member=location && type==2?science_leader::Assignment(base,country_id,leader,{id}):std::nullopt;
    Json row={{"leader_id", id}, {"name", StringOrNull(engine::PersistentName(base, leader + LeaderName))},
        {"location_type",location?Json(type):Json(nullptr)},
        {"field_post_vacant",location?Json(type==0):Json(nullptr)},
        {"is_ruler",rulerKnown?Json(ruler==id):Json(nullptr)},
        {"assignment_cooldown",cooldownKnown?Json(cooldown):Json(nullptr)},
        {"field_assignment_enabled",flagKnown?Json((flags&0x80)!=0):Json(nullptr)},
        {"class_can_govern",classKnown?Json((mask&0x800)!=0):Json(nullptr)},
        {"class_can_lead_army",classKnown?Json((mask&2)!=0):Json(nullptr)},
        {"assigned_colony_id",onDuty&&type==1?IdOrNull(target):Json(nullptr)},
        {"assigned_army_id",onDuty&&type==3?IdOrNull(target):Json(nullptr)},
        {"council_post_vacant",councilKnown?Json(council==0):Json(nullptr)},
        {"assigned_position_id",councilKnown&&council==9?IdOrNull(seat):Json(nullptr)},
        {"assigned_ship_id",member?Json(member->ship.value):Json(nullptr)},
        {"assigned_fleet_id",member?Json(member->fleet.value):Json(nullptr)},
        {"ship_location_state",!location?"unknown":type!=2?"not_ship":member?"confirmed":"refresh_required"},
        {"name_key", StringOrNull(engine::String(leader + LeaderName + sdk::ent::CPersistentName::key))},
        {"class_key", Definition(leader + leader_fields::class_)},
        {"ethic_key", Definition(leader + leader_fields::ethic)},
        {"background_job_key", Definition(leader + leader_fields::job)},
        {"level", has_level ? Json(level) : Json(nullptr)},
        {"age", has_age ? Json(static_cast<std::uint32_t>(age) + (hours - age_date) / HoursPerYear) : Json(nullptr)},
        {"species_id", IdOrNull(species)}};
    leader_orders::Describe(base,country_id,id,leader,row);
    return row;
}

std::uint32_t CurrentHours(std::uintptr_t base) {
    const auto state = engine::Pointer(base + sdk::glob::g_CurrentGameState);
    std::uint32_t hours = 0;
    if (state) engine::Read(state + sdk::rt::CGameState_date_hours, hours);
    return hours;
}

Json ReadLeaders(std::uintptr_t base, std::uintptr_t country, std::uint32_t country_id, std::uint32_t offset,
    std::uint32_t limit,const Json& params) {
    const bool exact=params.contains("leader_id"),assignments=params.value("assignments",false);
    if(assignments&&!exact)return nullptr;
    std::uint32_t requested=engine::InvalidId;
    if(exact&&!leader_orders::Reference(params,requested))return nullptr;
    std::vector<std::uint32_t> roster,again;
    if(!leader_orders::Roster(country,roster))return nullptr;
    const auto count=static_cast<std::uint32_t>(roster.size());
    const auto autoPick=leader_orders::AutoPick(base,country);
    const auto hours=CurrentHours(base);
    Json page={{"offset",offset},{"next_offset",nullptr},{"hired_leaders",Json::array()},
        {"hired_count",count},{"autopick_leader_traits",autoPick?Json(*autoPick):Json(nullptr)}};
    std::vector<std::uint32_t> pool;
    const auto knownPool=leader_orders::Recruitment(base,country,pool);
    page["recruitment_pool_available"]=knownPool;
    if(knownPool)page["recruitment"]=leader_orders::RecruitmentInfo(base,country_id,country,roster,pool,hours);
    const auto first=exact?0u:(std::min)(offset,count);
    const auto end=exact?count:(std::min)(first+limit,count);
    bool complete=true;
    if(exact){
        page["leader_id"]=requested;
        page["leader_found"]=false;
        page[assignments?"assignment_options":"trait_options"]=Json::array();
        page["pagination_scope"]=assignments?"assignment_options":"trait_options";
    }else{
        page["pagination_scope"]="hired_leaders";
        if(end<count)page["next_offset"]=end;
    }
    for(auto index=first;index<end;++index){
        const auto id=roster[index];
        if(exact&&id!=requested)continue;
        auto row=Leader(base,id,country_id,hours);
        if(!row.is_object()){
            if(exact)page["leader_found"]=nullptr;
            complete=false;
            continue;
        }
        row["hired"]=true;
        if(exact||params.value("check_choices",false))leader_orders::DismissCheck(base,country_id,id,row,exact);
        if(exact){
            page["leader_found"]=true;
            const auto person=engine::Resolve(base,sdk::db::CLeader,sdk::rt::CLeader_id,id);
            if(!(assignments?leader_orders::Assignments(base,country_id,id,person,offset,limit,page):
                 leader_orders::Options(base,country_id,id,person,offset,limit,page))){
                page["reason"]=assignments?"leader_posts_changed_or_unavailable":"leader_trait_pool_changed_or_unavailable";
                page["next_offset"]=nullptr;
                complete=false;
            }
        }
        if(row.at("trait_pool_complete")!=true)complete=false;
        page["hired_leaders"].push_back(std::move(row));
    }
    if(!exact||page.at("leader_found")==false){
        page["non_roster_candidates"]=Json::array();
        if(knownPool){
            const std::set<std::uint32_t> hired(roster.begin(),roster.end());
            const auto n=static_cast<std::uint32_t>(pool.size());
            auto slot=exact?0u:(std::min)(offset,n);
            const auto maxCandidates=params.value("check_choices",false)?std::min(8u,limit):limit;
            std::size_t bytes{};
            for(;slot<n&&page.at("non_roster_candidates").size()<maxCandidates;++slot){
                const auto id=pool[slot];
                if(exact&&id!=requested)continue;
                if(hired.contains(id)){complete=false;continue;}
                auto row=leader_orders::RecruitmentCard(base,country_id,id,hours,exact);
                if(!row.is_object()){complete=false;continue;}
                row["pool_index"]=slot;
                bytes+=row.dump().size()+1;
                if(bytes>12000&&!page.at("non_roster_candidates").empty())break;
                page["non_roster_candidates"].push_back(std::move(row));
                if(exact){
                    page["leader_found"]=true;
                    page["hired"]=false;
                    page["pagination_scope"]="non_roster_candidates";
                    if(assignments)page["reason"]="leader_not_hired";
                    break;
                }
            }
            if(!exact)page["next_candidate_offset"]=slot<n?Json(slot):Json(nullptr);
        }else{
            if(exact)page["leader_found"]=nullptr;
            page["reason"]="leader_recruitment_pool_unverified";
            complete=false;
        }
    }else if(page.at("leader_found")==true)page["hired"]=true;
    if(knownPool&&(!leader_orders::Recruitment(base,country,again)||pool!=again))return nullptr;
    if(!leader_orders::Roster(country,again)||roster!=again||engine::Resolve(base,sdk::db::CCountry,
       sdk::rt::CCountry_id,country_id)!=country||CurrentHours(base)!=hours||leader_orders::AutoPick(base,country)!=autoPick)
        return nullptr;
    page["readback_complete"]=complete;
    return page;
}

Json CalendarDate(std::uint32_t hours);

int PolicyPotential(std::uintptr_t image,std::uintptr_t definition,std::uintptr_t country,bool option) noexcept {
    const auto method=image+(option?0x55dba0:0x560d30);
    if(engine::Pointer(method)!=0x57565510245c8948ULL)return -1;
    __try{return reinterpret_cast<bool(*)(std::uintptr_t,std::uintptr_t)>(method)(definition,country)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}

int PolicyChange(std::uintptr_t image,std::uintptr_t country,std::uintptr_t group,void* text=nullptr) noexcept {
    if(engine::Pointer(image+0x790572)!=0x74c08400077b99e8ULL||
       engine::Pointer(image+0x808110)!=0x002044918b445340ULL)return -1;
    __try{return reinterpret_cast<bool(*)(std::uintptr_t,std::uintptr_t,void*)>(image+0x808110)(country,group,text)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}

// SPolicyData::CanChange (7A7850) uses the live years define. The time
// gate and scripted group condition are independent. A timer reaching zero
// does not establish eligibility, and a zero last-change skips both gates.
void PolicyTiming(std::uintptr_t image,std::uint32_t now,std::uint32_t changed,Json& row){
    std::int32_t years{};std::uint8_t bypass{};
    if(engine::Pointer(image+0x80814f)!=0xccccccfff9f6fce9ULL||
       engine::Pointer(image+0x7a788d)!=0x0f0229b96c253844ULL||
       engine::Pointer(image+0x7a78a5)!=0x21c002bb331d1569ULL||
       !engine::Read(image+0x335abcc,years)||years<0||!engine::Read(image+0x2a43200,bypass)||
       now==engine::InvalidId||changed>now)return;
    row["cooldown_years"]=years;
    if(bypass||!changed){row["cooldown_remaining_hours"]=0;return;}
    const auto end=std::uint64_t(changed)+std::uint64_t(years)*HoursPerYear;
    if(end>=INT32_MAX)return;
    row["cooldown_end_hours"]=end;
    row["cooldown_end_date"]=CalendarDate(static_cast<std::uint32_t>(end));
    row["cooldown_remaining_hours"]=end>now?end-now:0;
}

void PolicyLabel(std::uintptr_t image,const std::string& primary,const std::string& fallback,bool detail,Json& row){
    auto label=engine::Localize(image,primary);
    if(label.empty())label=engine::Localize(image,fallback);
    if(!label.empty())row["localized_name"]=std::move(label);
    if(!detail)return;
    auto description=engine::Localize(image,primary+"_desc");
    if(description.empty())description=engine::Localize(image,fallback+"_desc");
    if(!description.empty())row["localized_description"]=std::move(description);
}

// 4.6.2 807858 and 79060D. A definition is not evidence of eligibility.
// Native potential predicates determine which options appear in the UI.
Json ReadActivePolicies(std::uintptr_t image,std::uintptr_t country,std::uint32_t now,const Json& params) {
    namespace policy = sdk::ent::SPolicyData;
    constexpr std::size_t MaxKey = 256;
    const auto from=params.value("policy_offset",0u), optionFrom=params.value("option_offset",0u);
    const auto exact=params.value("group_key",""), exactOption=params.value("option_key","");
    constexpr auto count_delta = sdk::rt::CPdxArray_count - sdk::rt::CPdxArray_data;
    static_assert(count_delta == 0xC && fields::active_policies == 0x2038);
    static_assert(sdk::cmd::add_policy_command::option == 0x28);
    Json state = {{"status", "refresh_required"}, {"write_enabled", false},
        {"same_option_forbidden", true}, {"options_scope", "definitions_only"}, {"groups", nullptr}};
    const auto header = country + fields::active_policies; // data field, not array base
    std::uintptr_t data{};
    std::uint32_t count{};
    if (!engine::Read(header, data) || !engine::Read(header + count_delta, count) || (count && !data))
        return state;
    if (count > MaxArrayCount) {
        state["status"] = "limit_exceeded";
        return state;
    }
    // Preserve the active roster's native order and indices. PR 3's
    // CPoliciesDatabase traversal also finds groups which pass potential
    // but have no selected SPolicyData yet. 808147 rejects switching those.
    const auto activeCount=count;
    std::set<std::uintptr_t> used;
    std::vector<std::uintptr_t> refsByGroup;
    for(std::uint32_t j=0;j<activeCount;++j){
        const auto group=engine::Pointer(data+j*policy::stride+policy::policy);
        if(group&&!used.insert(group).second){state["status"]="ambiguous_policy";return state;}
        refsByGroup.push_back(group);
    }
    const auto db=engine::Pointer(image+sdk::glob::TGameDatabase_CPoliciesDatabase_pInstance);
    const auto catalog=db?engine::Pointer(db+sdk::rt::TGameDatabase_items):0;
    std::uint32_t definitions{};
    const bool haveCatalog=catalog&&engine::Read(db+sdk::rt::TGameDatabase_count,definitions)&&definitions&&definitions<=MaxArrayCount;
    state["catalog_available"]=haveCatalog;
    if(haveCatalog){
        for(std::uint32_t j=0;j<definitions;++j){
            const auto group=engine::Pointer(catalog+j*sizeof(std::uintptr_t));
            if(!group||!used.insert(group).second||PolicyPotential(image,group,country,false)!=1)continue;
            refsByGroup.push_back(group);
        }
    }
    count=static_cast<std::uint32_t>(refsByGroup.size());
    state["active_group_count"]=activeCount;
    Json groups = Json::array();
    std::set<std::string> seen;
    state["group_count"]=count;
    state["policy_offset"]=from;
    auto start=std::min(from,count);
    auto stop=count;
    if(!exact.empty()){
        auto found=count;
        for(std::uint32_t index=0;index<count;++index){
            if(engine::DefinitionKey(refsByGroup[index])!=exact)continue;
            if(found!=count){state["status"]="ambiguous_policy_key";return state;}
            found=index;
        }
        start=found;
        stop=found==count?count:found+1;
        state["group_key"]=exact;
        state["group_found"]=found!=count;
    }
    auto i=start;
    std::size_t budget=12000;
    bool split=false;
    for (; i<stop && i-start<MaxRows; ++i) {
        const bool active=i<activeCount;
        const auto row = active?data + i * policy::stride:0;
        const auto group = refsByGroup[i];
        const auto selected = active?engine::Pointer(row + policy::selected):0;
        std::uint32_t changed{}, n{};
        if (!group || (active&&(!selected || !engine::Read(row + policy::last_change_hours, changed)))) continue;
        const auto key = engine::DefinitionKey(group);
        if (key.empty() || key.size() > MaxKey) continue;
        if (!seen.insert(key).second) return state;
        const auto groupPotential=PolicyPotential(image,group,country,false);
        const auto ptrs = engine::Pointer(group + policy::group_options_data);
        if (!ptrs || !engine::Read(group + policy::group_options_count, n) || !n) continue;
        if(n>MaxArrayCount){state["status"]="limit_exceeded";return state;}
        std::vector<std::uintptr_t> refs(n);
        if (!engine::Copy(refs.data(), ptrs, n * sizeof(std::uintptr_t))) continue;
        Json options = Json::array();
        std::uint32_t current = engine::InvalidId;
        std::string current_key;
        std::set<std::string> keys;
        const auto first=i==start?std::min(optionFrom,n):0u;
        auto next=first;
        std::size_t bytes=510+key.size();
        bool complete=true;
        for (std::uint32_t j = 0; j < n; ++j) {
            const auto option = engine::DefinitionKey(refs[j]);
            if (option.empty() || option.size() > MaxKey || !keys.insert(option).second) {complete=false;break;}
            if (refs[j] == selected) {
                current = j;
                current_key = option;
            }
            const auto potential=PolicyPotential(image,refs[j],country,true);
            if(refs[j]!=selected&&(groupPotential!=1||potential!=1)){
                if(j==next)++next;
                continue;
            }
            if(exactOption.empty()?j!=next:option!=exactOption)continue;
            Json entry={{"index",j},{"key",option},{"selected",refs[j]==selected},
                {"option_potential",potential<0?Json(nullptr):Json(potential!=0)}};
            PolicyLabel(image,key+"_"+option,option,!exactOption.empty(),entry);
            if(!active)entry.update({{"selectable",false},{"native_valid",false},{"reason","policy_not_active"}});
            const auto rowBytes=entry.dump().size()+(params.value("check_choices",false)?560:1);
            if(!exactOption.empty()||bytes+rowBytes<=budget||(options.empty()&&groups.empty())){
                options.push_back(std::move(entry));
                if(exactOption.empty())++next;
                bytes+=rowBytes;
            }
        }
        std::uint32_t after{}, changed_after{};
        std::vector<std::uintptr_t> check(n);
        if ((active&&(group != engine::Pointer(row + policy::policy) || selected != engine::Pointer(row + policy::selected)
            || !engine::Read(row + policy::last_change_hours, changed_after) || changed_after != changed))
            || ptrs != engine::Pointer(group + policy::group_options_data)
            || !engine::Read(group + policy::group_options_count, after) || after != n
            || !engine::Copy(check.data(), ptrs, n * sizeof(std::uintptr_t)) || refs != check) return state;
        if(!complete||(active&&current==engine::InvalidId))continue;
        if(exactOption.empty()&&first<n&&first==next)break;
        budget-=std::min(bytes,budget);
        split=exactOption.empty()&&next<n;
        auto date = changed <= now ? CalendarDate(changed) : Json(nullptr);
        Json item={{"group_key", key},{"active",active},{"current_option_key",StringOrNull(current_key)},{"current_option_index", IdOrNull(current)},
            {"group_potential",groupPotential<0?Json(nullptr):Json(groupPotential!=0)},
            {"last_change_hours", date.is_null() ? Json(nullptr) : Json(changed)},
            {"last_change_date", date},{"policy_index",i},{"option_count",n},{"option_offset",first},
            {"next_option_offset",split?Json(next):Json(nullptr)},{"options", std::move(options)}};
        PolicyLabel(image,"policy_"+key,key,!exact.empty(),item);
        if(!exactOption.empty())item["option_found"]=!item.at("options").empty();
        if(active)PolicyTiming(image,now,changed,item);
        const auto permitted=PolicyChange(image,country,group);
        if(permitted>=0)item["group_change_allowed"]=bool(permitted);
        if(!active)item["reason"]="policy_not_active";
        else if(!permitted&&!exact.empty()&&engine::semantic_detail::Profile(image)){
            choice_message::Buffer reason(image);
            if(PolicyChange(image,country,group,&reason.data)==0){
                auto text=reason.text();
                if(!text.empty())item["native_explanation"]=std::move(text);
            }
        }
        groups.push_back(std::move(item));
        if(split){++i;break;}
    }
    std::uint32_t after{};
    std::uintptr_t data_after{};
    if (!engine::Read(header, data_after) || data_after != data ||
        !engine::Read(header + count_delta, after) || after != activeCount||
        (haveCatalog&&(engine::Pointer(image+sdk::glob::TGameDatabase_CPoliciesDatabase_pInstance)!=db||
           engine::Pointer(db+sdk::rt::TGameDatabase_items)!=catalog||
           !engine::Read(db+sdk::rt::TGameDatabase_count,after)||after!=definitions)))return state;
    const auto unresolved=i-start-groups.size();
    const bool paged=optionFrom||i<stop||split||(exact.empty()&&start);
    state["status"]=unresolved?"partial":paged?"paged":"complete";
    state["unresolved_count"]=unresolved;
    state["next_page"]=split?(exact.empty()?Json{{"policy_offset",i-1},{"option_offset",groups.back().at("next_option_offset")}}:
        Json{{"group_key",exact},{"option_offset",groups.back().at("next_option_offset")}}):
        i<stop?Json{{"policy_offset",i}}:Json(nullptr);
    state["groups"] = std::move(groups);
    return state;
}

Json ReadGovernment(std::uintptr_t base, std::uintptr_t country, std::uint32_t country_id, std::uint32_t offset,
    std::uint32_t limit,const Json& params) {
    const auto government = engine::Pointer(country + fields::government);
    if (!government) return nullptr;
    const auto hours = CurrentHours(base);
    const auto seats = engine::OpenReferenceTable(base, sdk::db::CCouncilPosition);
    const auto start = std::min(offset, seats.capacity);
    const auto end = std::min(start + MaxScan, seats.capacity);
    Json rows = Json::array();
    auto index = start;
    for (; index < end && rows.size() < limit; ++index) {
        const auto seat = seats.At(index);
        std::uint32_t owner = engine::InvalidId;
        std::uint32_t id = engine::InvalidId;
        if (!seat || !engine::Read(seat + seat_fields::country, owner) || owner != country_id
            || !engine::Read(seat + sdk::rt::CCouncilPosition_id, id) || id == engine::InvalidId
            || (id & sdk::rt::TPdxRef_index_mask) != index) continue;

        std::uint32_t holder = engine::InvalidId;
        engine::Read(seat + seat_fields::leader, holder);
        rows.push_back({{"position_id", id}, {"key", Definition(seat + seat_fields::type)},
            {"leader_id", IdOrNull(holder)}});
    }
    std::uint32_t ruler = engine::InvalidId;
    engine::Read(country + fields::ruler, ruler);
    std::int64_t progress = 0;
    auto agenda = Definition(government + government_fields::council_agenda);
    const bool has_progress = !agenda.is_null()
        && engine::Read(government + government_fields::council_agenda_progress, progress);

    auto page = Page("council_positions", std::move(rows), offset, index, seats.capacity);
    if (!seats.slots) page["council_positions"] = nullptr;
    page["government_type"] = Definition(government + government_fields::type);
    page["authority"] = Definition(government + government_fields::authority);
    page["origin"] = Definition(government + government_fields::origin);
    page["ruler"] = Leader(base, ruler, country_id, hours);
    page["agenda_key"] = std::move(agenda);
    page["agenda_progress"] = has_progress ? Json(std::round(progress / 1000.0) / 100.0) : Json(nullptr);
    const auto ethics = engine::DefinitionArrayKeys(country + fields::ethos + 0x10, country + fields::ethos + 0x18);
    const auto civics = engine::DefinitionArrayKeys(government + 0x28, government + 0x34);
    page["ethics"] = ethics ? Json(*ethics) : Json(nullptr);
    page["civics"] = civics ? Json(*civics) : Json(nullptr);
    page["policies"] = ReadActivePolicies(base, country, hours, params);
    return page;
}

#include "government_civics.inc"

// v0.8.3 SocietyManager::GetTraditionsJson reads three definition-pointer arrays
// relative to CCountry::last_picked_tradition. All reads use the bound country.
Json ReadTraditions(std::uintptr_t country, std::uint32_t offset, std::uint32_t limit,const Json& params) {
    struct Group {
        const char* kind;
        std::ptrdiff_t data_offset;
        std::ptrdiff_t count_offset;
        std::uintptr_t data{};
        std::uint32_t count{};
    };
    std::array<Group, 3> groups{{{"tree", 0x10, 0x1C}, {"tradition", 0x28, 0x34},
                                {"ascension_perk", 0x40, 0x4C}}};
    const auto state = country + fields::last_picked_tradition;
    const auto requested=params.value("tradition_kind","");
    std::uint32_t total = 0;
    Json summary=Json::object();
    for (auto& group : groups) {
        if (!engine::Read(state + group.count_offset, group.count) || group.count > MaxArrayCount ||
            (group.count && (!engine::Read(state + group.data_offset, group.data) || !group.data))) {
            return nullptr;
        }
        summary[group.data_offset==0x10?"adopted_trees_count":group.data_offset==0x28?"unlocked_traditions_count":"ascension_perks_count"]=group.count;
        if(!requested.empty()&&requested!=group.kind)group.count=0;
        total += group.count;
    }
    const auto start = std::min(offset, total);
    const auto end = start + std::min(limit, total - start);
    Json rows = Json::array();
    std::uint32_t first = 0;
    for (const auto& group : groups) {
        const auto past_last = first + group.count;
        for (auto slot = std::max(first, start); slot < std::min(end, past_last); ++slot) {
            auto key = Definition(group.data + (slot - first) * sizeof(std::uintptr_t));
            rows.push_back({{"kind", group.kind}, {"key", std::move(key)}});
        }
        first = past_last;
    }
    auto page=Page("items",std::move(rows),offset,end,total);
    page["summary"]=std::move(summary);
    if(!requested.empty())page["tradition_kind"]=requested;
    return page;
}

#include "government_traditions.inc"

Json CalendarDate(std::uint32_t hours) {
    constexpr std::uint32_t firstHour=0x029c55c0;
    if (hours<firstHour || hours==engine::InvalidId) return nullptr;
    const auto days=(hours-firstHour)/24u;
    char text[32]{};
    std::snprintf(text,sizeof(text),"%04u.%02u.%02u",days/360u,(days%360u)/30u+1u,days%30u+1u);
    return text;
}

Json RelationDate(std::uintptr_t field) {
    std::uint32_t hours{};
    return engine::Read(field, hours) ? CalendarDate(hours) : Json(nullptr);
}

Json RelationValue(std::uintptr_t field) {
    std::int32_t value{};
    return engine::Read(field,value) ? Json(value) : Json(nullptr);
}

Json Truce(std::uintptr_t base, std::uintptr_t relation) {
    std::uint32_t ref{};
    if (!engine::Read(relation+relation_fields::truce,ref)) return nullptr;
    if (ref==engine::InvalidId) return {{"recorded",false}};
    const auto truce=engine::Resolve(base,sdk::db::CTruce,sdk::rt::CTruce_id,ref);
    if (!truce) return nullptr;
    return {{"recorded",true},{"truce_id",ref},
        {"start_date",RelationDate(truce+sdk::ent::CTruce::start_date)}};
}

// 7B39E5, 7B3A4D and 7119DB read the bound country's overlord and
// direct subject handles. The relation's generic subject bit alone
// cannot tell which country is the overlord.
struct DirectSubjects {
    std::optional<std::uint32_t> overlord;
    std::set<std::uint32_t> subjects;
    bool complete{};

    explicit DirectSubjects(std::uintptr_t country) {
        std::uint32_t id{}, count{};
        if (engine::Read(country+fields::overlord,id)) overlord=id;
        const auto array=country+fields::subjects;
        const auto data=engine::Pointer(array+sdk::rt::CPdxArray_data);
        if (!engine::Read(array+sdk::rt::CPdxArray_count,count) || count>MaxArrayCount || (count && !data)) return;
        for (std::uint32_t i=0;i<count;++i) {
            if (!engine::Read(data+4*i,id)) return;
            if (id!=engine::InvalidId) subjects.insert(id);
        }
        std::uint32_t after{};
        complete=engine::Read(array+sdk::rt::CPdxArray_count,after) && after==count &&
            engine::Pointer(array+sdk::rt::CPdxArray_data)==data;
    }
};

Json ReadDiplomacy(std::uintptr_t base, std::uintptr_t country, std::uint32_t country_id, std::uint32_t offset,
    std::uint32_t limit, decltype(&engine::PersistentName) name_reader=engine::PersistentName) {
    using namespace diplomacy::relations;
    List contacts;
    if (!country || Country(base,country_id)!=country || !contacts.Open(country)) return nullptr;

    // Filter before applying the visible page offset. Neither a hidden
    // relation's slot nor the size of the backing table leaves the bridge.
    std::map<Id,Id> unique;
    std::vector<Id> eligible;
    for (Id i=0;i<contacts.count;++i) {
        const auto row=contacts.At(i,country_id);
        if (!row.relation) continue;
        auto [it,inserted]=unique.emplace(row.target,i);
        if (!inserted) it->second=engine::InvalidId;
        if (inserted && (row.Communicated() || row.FirstContact())) eligible.push_back(row.target);
    }
    const DirectSubjects subjects(country);
    Json rows=Json::array();
    Id visible=0;
    for (const auto target:eligible) {
        const auto pos=unique.at(target);
        if (pos==engine::InvalidId) continue;
        const auto row=contacts.At(pos,country_id);
        if (row.target!=target || (!row.Communicated() && !row.FirstContact())) return nullptr;
        const auto other=Country(base,target);
        if (!other) continue;
        if (visible++<offset) continue;
        if (rows.size()>=limit) break;
        if (!row.Communicated()) {
            rows.push_back({{"relation_offset",visible-1},{"contact_state","first_contact_in_progress"}});
            continue;
        }
        const auto rel=row.relation;
        const auto flag=[&](unsigned bit) { return (row.flags & (1u<<bit))!=0; };
        // CRelation serializer 716BE0, flags from +120. These are the
        // observer's flags. They do not authorize traversal or actions.
        Json attitude=nullptr;
        switch (row.flags&7u) {
            case 1: attitude="hostile"; break;
            case 2: attitude="neutral"; break;
            case 4: attitude="friendly"; break;
        }
        const bool ours=subjects.subjects.contains(target);
        const bool lord=subjects.overlord==target;
        const bool conflict=ours && lord;
        rows.push_back({{"relation_offset",visible-1},{"contact_state","communications_established"},
            {"country_id",target},{"name",StringOrNull(name_reader(base,other+fields::name))},
            {"intelligence_view",{{"diplomatic_view","intelligence"},{"target_country_id",target}}},
            {"country_type",Definition(other+fields::type)},
            {"attitude",attitude},{"relation_current",RelationValue(rel+relation_fields::relation_current)},
            {"relation_last_month",RelationValue(rel+relation_fields::relation_last_month)},
            {"is_our_overlord",subjects.overlord && !conflict ? Json(lord) : Json(nullptr)},
            {"is_subject_of_us",subjects.complete && !conflict ? Json(ours) : Json(nullptr)},
            {"is_rival",flag(14)},{"is_ideological_rival",flag(28)},
            {"closed_borders",flag(15)},{"forced_open_borders_date",RelationDate(rel+relation_fields::forced_open_borders)},
            {"truce",Truce(base,rel)},
            {"agreements",{{"defensive_pact",flag(5)},{"alliance",flag(6)},{"guarantee",flag(8)},
                {"support_independence",flag(9)},{"non_aggression_pledge",flag(10)},{"commercial_pact",flag(11)},
                {"research_agreement",flag(12)},{"migration_pact",flag(13)},{"embassy",flag(18)},{"waystation_pact",flag(27)}}}});
        const auto check=contacts.At(pos,country_id);
        if (check.relation!=rel || check.target!=target || check.flags!=row.flags || Country(base,target)!=other)
            return nullptr;
    }
    if (!contacts.Stable(country) || Country(base,country_id)!=country) return nullptr;
    const auto next=std::min(offset,visible)+static_cast<Id>(rows.size());
    auto page=Page("contacts",std::move(rows),offset,next,visible);
    page["perspective_country_id"]=country_id;
    page["offset_scope"]="visible_contacts";
    page["border_scope"]="relation_flag_only_not_transit_permission";
    page["war_query"]="get_wars";
    return page;
}

} // namespace

#include "government_reform_pair.inc"

nlohmann::json ExecuteGovernmentReform(std::uintptr_t base,std::uint32_t country_id,
    const nlohmann::json& params,const std::function<bool()>& live){
    const auto reject=[](const char* reason){return Json{{"status","invalid_request"},{"submitted",false},{"reason",reason}};};
    Json draft{{"civics",true}};
    if(!params.is_object()||!params.contains("action")||params.at("action")!="reform_government_civics")
        return reject("civic_reform_fields");
    for(const auto& [key,value]:params.items()){
        if((key=="action"&&value=="reform_government_civics")||((key=="commit"||key=="confirm")&&value==true))continue;
        if(key!="add_civics"&&key!="remove_civics"&&key!="authority_key")return reject("civic_reform_fields");
        draft[key]=value;
    }
    if(!params.contains("commit")||params.at("commit")!=true)return reject("civic_reform_commit_required");
    const auto country=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,country_id);
    if(!country||!live())return {{"status","unavailable_action"},{"submitted",false},{"reason","full_strategy_required"}};
    return civic::Draft(base,country,country_id,draft,0,&live);
}

nlohmann::json ColonyGovernor(std::uintptr_t base,std::uint32_t country_id,std::uint32_t id){
    if(!base||country_id==engine::InvalidId||id==engine::InvalidId)return nullptr;
    const auto country=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,country_id);
    std::vector<std::uint32_t> roster;
    if(!country||!leader_orders::Roster(country,roster)||std::ranges::count(roster,id)!=1)return nullptr;
    return Leader(base,id,country_id,CurrentHours(base));
}

nlohmann::json QueryGovernment(std::uintptr_t base, std::uintptr_t country, std::uint32_t country_id,
    std::string_view method, std::uint32_t offset, std::uint32_t limit,const Json& params) {
    if (!base || !country || country_id == engine::InvalidId) return nullptr;
    limit = std::clamp(limit, 1u, MaxRows);
    if (method == "get_government"){
        if(params.contains("civics")&&params.at("civics")==true){
            if(params.contains("authorities"))return civic::Authorities(base,country,country_id,params,offset,limit);
            if(params.contains("authority_key")||params.contains("add_civics")||params.contains("remove_civics"))
                return civic::Draft(base,country,country_id,params,offset);
            return civic::Page(base,country,country_id,params,offset,limit);
        }
        return ReadGovernment(base, country, country_id, offset, limit,params);
    }
    if (method == "get_traditions") return ReadTraditions(country, offset, limit,params);
    if (method == "get_leaders") return ReadLeaders(base, country, country_id, offset, limit,params);
    if (method == "get_diplomacy") return ReadDiplomacy(base, country, country_id, offset, limit);
    return nullptr;
}

// Choices are read from the active 4.6.2 databases. They are not authorizations,
// and a script definition alone is never a positive native legality result.
void DescribePairedChoices(std::uintptr_t base,std::uintptr_t country,std::uint32_t c,
    std::string_view method,std::uint32_t offset,std::uint32_t limit,Json& page,const Json& params){
    using engine::Read;using engine::Pointer;
    if(!page.is_object()||!base||!country||c==engine::InvalidId)return;
    if(method=="get_situations"&&page.contains("items")&&page.at("items").is_array()){
        for(auto& row:page["items"]){
            if(!row.is_object()||row.value("kind","")!="situation")continue;
            situation_log::Approaches(base,c,row,params);
            if(!row.value("approach_readback_complete",false)||!row.value("stage_readback_complete",false))
                page["readback_complete"]=false;
        }
    }else if(method=="get_traditions"){
        DescribeTraditions(base,country,c,offset,limit,page,params);
        return;
    }else if(method!="get_leaders"||params.contains("leader_id"))return;
    page["choice_eligibility"]="definitions_or_candidates_only_check_native_command_on_submit";
}

} // namespace ai_player
