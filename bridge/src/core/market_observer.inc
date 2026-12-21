// 4.6.2 rebuilds monthly market tables twice: load-time reconstruction
// (2F5B51, mode 0) and monthly budget posting (2FE73A, mode 1). Read
// only the latter. A0CA69 is the per-row check. Between this return and
// the next check, the only budget writes are for that one row at D095
// and D0D8. They are not a second instant trade or a stockpile delta.
namespace settlement {
struct Terms {
    Id id{},resource{},side{},amount{},price{};
    bool operator==(const Terms&)const=default;
};
Terms terms(const Monthly& m){
    return {m.id,get(m.trade.resource+8),m.trade.side,m.amount,m.price};
}
struct Target {
    Id country{},currency{},count{};
    Ptr state{},market{},who{};
    std::uint64_t epoch{};
    bool operator==(const Target&)const=default;
};
struct Flow {Raw debit{},credit{};};
struct Sample {
    Terms order;
    Id hours{};
    bool allowed{},confirmed{};
    Flow observed;
    Id posting{};
};
struct Account {
    Target target;
    std::map<Id,Sample> recent;
    std::deque<Sample> history;
    bool truncated{};
};
std::mutex mutex;
std::string session;
std::uint64_t generation{};
Id nextPosting{};
std::map<Id,Account> watches;
std::atomic<bool> armed{};
void reset(std::string_view id){
    std::lock_guard lock(mutex);
    if(session==id)return;
    session=id;++generation;watches.clear();armed.store(false);
}
// A0D054 uses country slot * 0x20. Revalidate the full country ref first.
bool read(const Target& t,const Terms& m,Flow& f)noexcept{
    auto countrySlot=t.country&sdk::rt::TPdxRef_index_mask;
    if(m.side>1||m.resource>=t.count||m.resource==t.currency||world()!=t.state||
       Pointer(t.state+CGameState::market)!=t.market||actor(t.country)!=t.who||
       !authority::Actor(base,t.country,t.who))return false;
    const auto table=[&](Ptr offset,Id resource,Raw& value){
        auto a=Pointer(t.market+offset);
        auto n=get(t.market+offset+12);
        if(!a||countrySlot>=n||n>0x1000000u)return false;
        auto holder=Pointer(a+0x20*countrySlot);
        auto values=Pointer(holder);
        return holder&&values&&get(holder+12)==t.count&&resource<t.count&&
            Read(values+resource*sizeof(Raw),value)&&value>=0;
    };
    return table(0xc8,m.side?m.resource:t.currency,f.debit)&&table(0xb0,m.side?t.currency:m.resource,f.credit);
}
struct Run {
    Account* account{};
    Sample* pending{};
    Flow before;
    void close()noexcept{
        if(!pending)return;
        auto& sample=*pending;
        pending=nullptr;
        Flow after;
        if(!read(account->target,sample.order,after)||after.credit<before.credit||after.debit<before.debit)return;
        sample.observed={after.debit-before.debit,after.credit-before.credit};
        const auto& f=sample.observed;
        const auto& t=sample.order;
        const auto quantity=t.amount*unit;
        sample.confirmed=sample.allowed&&(t.side?f.debit==quantity&&f.credit>0:f.credit==quantity&&f.debit>0);
    }
    void start(Ptr market,Ptr row,bool allowed){
        Id country{};
        if(!Read(row+0x1c,country)||!batch.contains(country))return;
        account=&batch.at(country);
        auto& t=account->target;
        Monthly m;
        if(t.market!=market||!Read(row,m)||m.vt!=base+monthlyTable||m.trade.vt!=base+tradeTable||
           m.trade.country!=country||m.trade.side>1||m.id>INT32_MAX||!m.amount||m.amount>INT32_MAX)return;
        auto& s=account->recent[m.id];
        s.order=terms(m);s.hours=get(t.state+sdk::rt::CGameState_date_hours);s.allowed=allowed;
        if(allowed&&read(t,s.order,before))pending=&s;
    }
    std::map<Id,Account> batch;
    void begin(Ptr market){
        std::lock_guard lock(mutex);
        for(const auto& [country,a]:watches)if(a.target.market==market&&a.target.state==world())
            batch[country].target=a.target;
    }
    void finish(){
        close();
        std::lock_guard lock(mutex);
        for(auto& [country,a]:batch){
            auto it=watches.find(country);
            if(it==watches.end()||it->second.target!=a.target)continue;
            auto& account=it->second;
            account.recent=std::move(a.recent);
            for(auto& [order,sample]:account.recent){
                if(sample.hours==InvalidId)continue;
                if(++nextPosting==InvalidId)nextPosting=1;
                sample.posting=nextPosting;
                account.history.push_front(sample);
                if(account.history.size()>1024){account.history.pop_back();account.truncated=true;}
            }
        }
    }
};
thread_local Run* active{};
using Post=void(*)(Ptr,int);
using Eligible=bool(*)(Ptr,Ptr);
Post originalPost{};
Eligible originalEligible{};
bool onCheck(Ptr market,Ptr row){
    const bool observe=active&&reinterpret_cast<Ptr>(_ReturnAddress())==base+0xa0ca6e;
    if(observe)active->close();
    const bool allowed=originalEligible(market,row);
    if(observe)try{active->start(market,row,allowed);}catch(...){}
    return allowed;
}
void onPost(Ptr market,int mode){
    if(!armed.load()||mode!=1||reinterpret_cast<Ptr>(_ReturnAddress())!=base+0x2fe73f){
        originalPost(market,mode);return;
    }
    Run run;
    try{run.begin(market);}catch(...){originalPost(market,mode);return;}
    auto saved=active;active=&run;
    originalPost(market,mode);
    active=saved;
    try{run.finish();}catch(...){}
}
bool install(){
    static std::once_flag once;
    static bool enabled{};
    std::call_once(once,[]{
        if(Pointer(base+0x2fe73a)!=0xcb8b480070e1a1e8ULL||Pointer(base+0xa0c8e0)!=0x5756535510245489ULL||
           Pointer(base+0xa0ca69)!=0x0fc084fffffd02e8ULL||Pointer(base+0xa0c770)!=0x6c894810245c8948ULL||
           Pointer(base+0xa0d063)!=0x4b000000c88f8b4cULL||Pointer(base+0xa0d0a1)!=0x4b000000b08f8b4cULL||
           Pointer(base+0xa0d0e4)!=0x750100000138bd83ULL||Pointer(base+0xa0d117)!=0x8d4c90ffffd964e8ULL)return;
        auto post=reinterpret_cast<void*>(base+0xa0c8e0);
        auto check=reinterpret_cast<void*>(base+0xa0c770);
        if(MH_CreateHook(post,reinterpret_cast<void*>(onPost),reinterpret_cast<void**>(&originalPost))!=MH_OK)return;
        if(MH_CreateHook(check,reinterpret_cast<void*>(onCheck),reinterpret_cast<void**>(&originalEligible))!=MH_OK){
            MH_RemoveHook(post);return;
        }
        if(MH_EnableHook(check)==MH_OK&&MH_EnableHook(post)==MH_OK)enabled=true;
        else {MH_RemoveHook(check);MH_RemoveHook(post);}
    });
    return enabled;
}
bool watch(const Book& b){
    if(!install())return false;
    const auto currency=get(b.find(b.currency)+8);
    std::lock_guard lock(mutex);
    if(session.empty()||currency>=b.count)return false;
    Target target{b.country,currency,b.count,b.state,b.market,b.who,generation};
    auto& a=watches[b.country];
    if(a.target!=target)a={target,{}};
    armed.store(true);
    return true;
}
void changed(const Book& b,Id order){
    // Editing A -> B -> A between months must not attach the previous
    // posting to the new terms. Historical rows keep their original terms.
    std::lock_guard lock(mutex);
    auto it=watches.find(b.country);
    if(it!=watches.end()&&it->second.target.state==b.state&&it->second.target.market==b.market&&
       it->second.target.who==b.who)it->second.recent.erase(order);
}
J describeSample(const Book& b,const Sample& s){
    const auto& m=s.order;
    if(s.hours==InvalidId||m.side>1||m.resource>=b.count||m.resource==get(b.find(b.currency)+8))return nullptr;
    const auto def=Pointer(b.defs+sizeof(Ptr)*m.resource);
    if(!b.valid(def))return nullptr;
    const auto resource=engine::DefinitionKey(def);
    if(resource.empty())return nullptr;
    auto day=(s.hours>=0x029c55c0?s.hours-0x029c55c0:s.hours)/24;
    char date[32]{};
    std::snprintf(date,sizeof date,"%04u.%02u.%02u",day/360,day%360/30+1,day%30+1);
    J out={{"game_date",date},{"date_hours_raw",s.hours},{"posting",s.posting},{"trade_id",m.id},{"native_eligible",s.allowed},
        {"resource_key",resource},{"trade_side",sides[m.side]},{"amount",m.amount},{"price",m.price},{"currency_key",b.currency},
        {"budget_entry_confirmed",s.confirmed},{"stockpile_delta_verified",false}};
    if(s.confirmed){
        out["expense_raw"]={{m.side?resource:b.currency,std::to_string(s.observed.debit)}};
        out["income_raw"]={{m.side?b.currency:resource,std::to_string(s.observed.credit)}};
        out["settled_unit_price"]=double(m.side?s.observed.credit:s.observed.debit)/(double(m.amount)*unit);
    }
    return out;
}
J last(const Book& b,const Monthly& m){
    Sample sample;
    {
        std::lock_guard lock(mutex);
        auto it=watches.find(b.country);
        if(it==watches.end()||it->second.target.state!=b.state||it->second.target.market!=b.market||
           it->second.target.who!=b.who||!it->second.recent.contains(m.id))return nullptr;
        sample=it->second.recent.at(m.id);
    }
    return sample.order==terms(m)?describeSample(b,sample):J(nullptr);
}
// Read only budget postings that this session actually observed. A cursor
// names a retained posting, so an intervening month cannot move the page.
J history(const Book& b,Id tradeId,Id before,Id limit){
    if(!watch(b))return {{"available",false},{"reason","monthly_budget_observer_unavailable"}};
    std::deque<Sample> samples;
    bool truncated{};
    {
        std::lock_guard lock(mutex);
        const auto i=watches.find(b.country);
        if(i==watches.end()||i->second.target.state!=b.state||i->second.target.market!=b.market||i->second.target.who!=b.who)
            return {{"available",false},{"reason","market_scope_changed"}};
        samples=i->second.history;truncated=i->second.truncated;
    }
    J rows=J::array();
    bool found=before==InvalidId,more=false;
    for(const auto& s:samples){
        if(tradeId!=InvalidId&&tradeId!=s.order.id)continue;
        if(!found){found=s.posting==before;continue;}
        if(rows.size()>=limit){more=true;break;}
        auto row=describeSample(b,s);
        if(row.is_null())return {{"available",false},{"reason","market_history_resource_changed"}};
        rows.push_back(std::move(row));
    }
    if(!found)return {{"available",false},{"reason","market_posting_cursor_expired"},{"history_gap",true}};
    if(world()!=b.state||Pointer(b.state+CGameState::market)!=b.market||!authority::Actor(base,b.country,b.who))
        return {{"available",false},{"reason","market_scope_changed"}};
    const J next=more?rows.back().at("posting"):J(nullptr);
    return {{"available",true},{"market_view","history"},{"country_id",b.country},{"currency_key",b.currency},
        {"raw_scale",unit},{"scope","observed_monthly_budget_entries"},{"monthly_budget_observer",true},
        {"history_truncated",truncated},{"has_more",more},{"next_before_posting",next},{"rows",std::move(rows)}};
}
}
