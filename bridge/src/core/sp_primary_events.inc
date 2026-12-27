// 52B680 evaluates the trigger and immediate block, then either creates
// a primary instance (52C485 / 30A040) or selects synchronously without
// an instance (52BD21 / 52C14B). The latter never reaches the weekly AI
// chooser. SP can use the unchanged primary path for a qualified country;
// ownership, player flags, other AI countries and hidden scripts stay intact.
constexpr Ptr fastEntry=0x52bd21;
constexpr Edge primaryProfile[]{
    {0x52b680,0x54894820244c8844ULL},{0x52b92e,0x361cbf831774c084ULL},
    {0x52b932,0x74000000361cbf83ULL},{0x52b809,0x7400000006aabe80ULL},
    {0x52b913,0xb60f44004d2628e8ULL},{0x52b918,0x000006afaeb60f44ULL},
    {0x52bcf2,0xf680412a75ed8445ULL},{0x52bcf7,0x8b4812eb01f68041ULL},
    {0x52bd0f,0x0006fc840ff68445ULL},{0x52bd21,0x8500000634866348ULL},
    {0x52c14b,0x017d80004d24a0e8ULL},{0x52c40a,0x013ce9004d1e21e8ULL},
    {0x52c414,0x1cbe834110758b4cULL},{0x52c434,0x0112850f00017d80ULL},
    {0x52c485,0xff02e2d70c058b48ULL},{0x52c48c,0xb88b0000017080ffULL},
    {0x52c4c4,0x247c8901282444c6ULL},{0x52c4cd,0x8b49c78b4dcb8b4cULL},
    {0x52c4dd,0xb0be80ffdddb5ee8ULL},{0x52c4f8,0xbe8041ffe97b83e8ULL},
    {0x30a040,0x74894810245c8948ULL},{0x30a0cf,0x000180868977458bULL},
    {0x30a0fa,0x018c86887f45b60fULL},{0x30a247,0x158b48fffde984e8ULL}
};
void installPrimary(Ptr base)noexcept{
    for(auto [offset,bytes]:primaryProfile)if(Pointer(base+offset)!=bytes)return;
    auto target=reinterpret_cast<void*>(base+fastEntry);
    SPOpenPrimary=reinterpret_cast<void*>(base+0x52c434);
    if(MH_CreateHook(target,reinterpret_cast<void*>(&SPChoiceBoundary),&SPFastChoice)!=MH_OK)return;
    const auto original=reinterpret_cast<Ptr>(SPFastChoice);
    if(!original||(Pointer(original)&0xffffffffffffffULL)!=0x00000634866348ULL||
       !absolute(original+7,base+fastEntry+7)||MH_EnableHook(target)!=MH_OK){
        MH_RemoveHook(target);return;
    }
    managed_events::primaryRouting=true;
}
extern "C" bool SPKeepPrimary(Ptr actor,Ptr event,Ptr scope,Ptr handle)noexcept{
    if(mode.load()!=Mode::control||!managed_events::primaryRouting.load()||!solo::active()||
       !actor||!event||!scope||!handle||solo::fault())return false;
    const auto feed=managed_events::active.load();
    if(!feed||feed->actor!=actor||feed->base!=image||!solo::held(feed->country))return false;
    const auto lease=feed->writer.load();
    const auto bound=solo::binding.load();
    if(!bound||!authority::Live(lease)||!feed->Live()||!world(false)||
       !controller(Pointer(actor+0x1fa8),feed->country))return false;
    Id playerCount{},count{},last{};
    std::uint64_t type{};
    auto read=[](Ptr at,auto& v){return Read(at,v);};
    auto def=event_source::Classify(event,read);
    if(!Read(actor+0x361c,playerCount)||playerCount||!Read(event+0xb0,type)||
       !Read(event+0x634,count)||count<2||count>64||Pointer(handle)!=event||
       !(def==event_source::Definition::ordinary||def==event_source::Definition::special)||
       !Read(feed->state+sdk::ent::CGameState::last_event_id,last)||last>=0x7ffffffe||
       !managed_events::Ready(image)||!event_execution::Ready()){
        ++feed->ineligible;return false;
    }
    event_source::Subject subject;
    if(!event_source::OwnedSubject(image,scope,feed->country,false,subject)||subject.kind!=type){
        ++feed->scopeUnknown;return false;
    }
    if(!event_options::ChoiceAvailable(image,event,scope,{true,false})){
        ++feed->choiceUnknown;return false;
    }
    if(Pointer(handle)!=event||feed!=managed_events::active.load()||!feed->Live()||
       bound!=solo::binding.load()||!solo::held(feed->country)||solo::fault()||
       feed->writer.load()!=lease||!authority::Live(lease)||!world(false))return false;
    ++feed->routed;
    return true;
}
