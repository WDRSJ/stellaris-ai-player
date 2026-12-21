namespace survey_receipt {
using Id=std::uint32_t;
using Address=std::uintptr_t;
constexpr Id invalid=engine::InvalidId;
constexpr Address FinishCallReturn=0xE03274, MarkSurveyed=0x7EEB30;
constexpr auto SurveyedArray=sdk::ent::CCountry::surveyed_deposit_holders;
using Mark=void(*)(Address,Address,Address);
Address image{};
Mark mark{};
std::atomic_bool enabled{};
std::mutex mutex;
struct Scan {
    Id native;
    Holder holder;
    bool committed{};
};
struct Run {
    Address state,idler;
    Id country,fleet,ship,system,planet,required;
    std::vector<Scan> scans;
    Id last{invalid};
    bool retired{};
};
std::vector<std::weak_ptr<Run>> watches;

// 7EEB30 looks up a CMetaRef before inserting it. 7EEBB4 compares the
// signed tag, 7EEBC5 the unsigned full reference, including its generation.
std::optional<bool> Surveyed(Address country,const Holder& holder) noexcept {
    using engine::Read;
    const auto data=engine::Pointer(country+SurveyedArray);
    Id length{};
    if(!Read(country+SurveyedArray+0xC,length)||length>1048576||(!data&&length))return {};
    Id begin{},end=length;
    while(begin<end){
        const auto mid=begin+(end-begin)/2;
        Holder candidate;
        const auto item=data+16ull*mid;
        if(!Read(item+8,candidate.first)||!Read(item+0xC,candidate.second))return {};
        if(candidate==holder)return true;
        if(candidate.first==holder.first?candidate.second<holder.second:
           static_cast<std::int32_t>(candidate.first)<static_cast<std::int32_t>(holder.first))begin=mid+1;
        else end=mid;
    }
    return false;
}

bool Live(const Run& run) noexcept {
    return run.state==engine::Pointer(image+sdk::glob::g_CurrentGameState)&&
        run.idler==engine::Pointer(image+sdk::glob::g_CurrentInGameIdler);
}

Watch Bind(Address base,Id country,Id fleet,Id ship,Id system,Id planet,const std::vector<Id>& native) noexcept {
    if(!enabled.load()||base!=image||ship==invalid||native.empty()||native.size()>100)return {};
    try{
        const auto state=engine::Pointer(image+sdk::glob::g_CurrentGameState);
        const auto idler=engine::Pointer(image+sdk::glob::g_CurrentInGameIdler);
        if(!state||!idler||!authority::OwnFleet(base,country,fleet))return {};
        const auto f=space::ReadFleet(base,country,fleet,ship);
        const auto s=space::ReadSurveyState(base,country,system);
        if(!f.readable||!f.controlled||!f.owned||!f.science||!f.orders_readable||f.ship_id!=ship||
           !s.readable||!s.known||s.country!=f.country||!s.survey_readable||s.surveyed)return {};
        auto run=std::make_shared<Run>();
        run->state=state;run->idler=idler;run->country=country;run->fleet=fleet;run->ship=ship;
        run->system=system;run->planet=planet;run->required=planet==invalid?s.total_holders-s.surveyed_holders:1u;
        std::set<Id> seen;
        std::set<Holder> bound;
        for(auto id:native){
            if(id==invalid||!seen.insert(id).second)return {};
            auto it=std::ranges::find(f.orders,id,&space::OrderSnapshot::id);
            if(it==f.orders.end()||it->target_system_id!=system)return {};
            if(it->jump)continue;
            Holder holder{it->holder_kind,it->holder_id};
            if(!it->survey||!bound.insert(holder).second||(planet!=invalid&&holder!=Holder{0,planet})||
               std::ranges::find(s.unsurveyed_holders,holder)==s.unsurveyed_holders.end())return {};
            run->scans.push_back({id,holder});
        }
        if(run->scans.empty()||!Live(*run))return {};
        std::lock_guard lock(mutex);
        std::erase_if(watches,[&](auto& weak){
            auto old=weak.lock();
            if(!old)return true;
            if(old->country==country&&old->fleet==fleet&&std::ranges::any_of(old->scans,
                [&](const Scan& row){return seen.contains(row.native);})){
                old->retired=true;
                return true;
            }
            return false;
        });
        watches.push_back(run);
        return run;
    }catch(...){return {};}
}

bool Actor(const Run& run,Address country,Address fleet) noexcept {
    using engine::Read;
    if(!Live(run)||!authority::OwnFleet(image,run.country,run.fleet)||
       engine::Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,run.country)!=country||
       engine::Resolve(image,sdk::db::CFleet,sdk::rt::CFleet_id,run.fleet)!=fleet)return false;
    const auto roster=fleet+sdk::ent::CFleet::ships;
    Id count{},ship{},parent{};
    if(!Read(roster+12,count)||count!=1||!Read(engine::Pointer(roster),ship)||ship!=run.ship)return false;
    const auto object=engine::Resolve(image,sdk::db::CShip,sdk::rt::CShip_id,ship);
    return object&&Read(object+sdk::ent::CShip::fleet,parent)&&parent==run.fleet;
}

void OnMarkSurveyed(Address country,Address ref,Address fleet) {
    // Only the original native OnFinish call site is eligible. Never hold
    // the lock across the game call (it can itself dispatch scripted events).
    Watch run;
    Scan* pending{};
    if(reinterpret_cast<Address>(_ReturnAddress())==image+FinishCallReturn&&country&&fleet&&ref){
        Id owner{},fleetId{};
        space::OrderSnapshot order;
        if(engine::Read(country+sdk::rt::CCountry_id,owner)&&engine::Read(fleet+sdk::rt::CFleet_id,fleetId)&&
           space::ReadOrderForReceipt(image,ref-sdk::ent::CSurveyDepositHolderFleetOrder::deposit_holder,false,order)&&
           order.survey&&order.id!=invalid){
            const Holder holder{order.holder_kind,order.holder_id};
            std::lock_guard lock(mutex);
            for(auto& weak:watches){
                auto candidate=weak.lock();
                if(!candidate||candidate->country!=owner||candidate->fleet!=fleetId||candidate->system!=order.target_system_id)continue;
                auto it=std::ranges::find(candidate->scans,order.id,&Scan::native);
                if(it==candidate->scans.end()||it->committed||it->holder!=holder)continue;
                pending=&*it;
                run=std::move(candidate);
                break;
            }
        }
    }
    const bool first=run&&Actor(*run,country,fleet)&&Surveyed(country,pending->holder)==false;
    mark(country,ref,fleet);
    if(!first||!Actor(*run,country,fleet)||Surveyed(country,pending->holder)!=true)return;
    std::lock_guard lock(mutex);
    if(!run->retired&&!pending->committed){pending->committed=true;run->last=pending->native;}
}

void Reset() {
    std::lock_guard lock(mutex);
    for(auto& weak:watches)if(auto run=weak.lock())run->retired=true;
    watches.clear();
}

nlohmann::json Read(const Watch& run,std::set<Holder>* accumulated,Id* last) {
    using J=nlohmann::json;
    if(!run)return nullptr;
    auto commits=J::array();
    std::lock_guard lock(mutex);
    if(accumulated){
        if(run->last!=invalid&&(!last||*last!=run->last)){
            for(const auto& row:run->scans)if(row.committed)accumulated->insert(row.holder);
            if(last)*last=run->last;
        }
        return nullptr;
    }
    for(const auto& row:run->scans)if(row.committed){
        commits.push_back(J::array({row.native,row.holder.first,row.holder.second}));
    }
    if(last&&run->last!=invalid)*last=run->last;
    return J{{"survey_target_count",run->required},{"survey_batch_count",run->scans.size()},
        {"survey_batch_confirmed",commits.size()==run->scans.size()},{"ship_contribution_confirmed",!commits.empty()},
        {"survey_native_holder_count",commits.size()},{"survey_commits",std::move(commits)}};
}
} // namespace survey_receipt
