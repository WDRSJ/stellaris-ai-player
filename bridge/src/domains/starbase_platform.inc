// Included by starbase.inc so observer registration, native ownership,
// queue resolution and resource snapshots are shared with ship orders.
namespace platform {
// The game clones a stack preview with its own allocator and copy
// constructor, including the embedded implementation at +8. This shares
// the native 548h-byte payload shape used by CDFBC2..CDFC21.
const char* Construct(Ptr b,const cb::Api& api,cb::Command& cmd,const Site& s,Ptr def)noexcept{
    if(Pointer(b+BuildTable+0x20)!=b+0xc18af0||Pointer(b+0xc18c11)!=0xf08b4cffff9aaae8ULL)
        return "platform_delivery_profile_unavailable";
    if(Pointer(b+0x9e3850)!=0x74894808245c8948ULL||Pointer(b+0x9e38c3)!=0x4901bb5766058d48ULL||
       Pointer(b+0x9e3868)!=0x952ee800000548b9ULL)return "platform_clone_profile_unavailable";
    Id design{},stage{};
    if(!Read(def+rt::CShipDesign_id,design)||design==InvalidId||!Read(s.object+0x5cc,stage))return "platform_design_unreadable";
    struct Preview{Ptr table;std::byte implementation[rt::CShipDesignImplementation_size];Id site,pad;};
    static_assert(sizeof(Preview)==0x548&&offsetof(Preview,site)==0x540);
    Preview hull{b+BuildTable,{},s.id,0};
    const auto impl=reinterpret_cast<Ptr>(hull.implementation);
    bool initialized{};
    const char* reason="platform_implementation_unavailable";
    __try{
        if(Pointer(b+0x8b3220)==0x74894808245c8948ULL){
            auto queue=reinterpret_cast<Id*(*)(Ptr,Id*)>(b+0x8b3220);
            if(queue(s.object,&cmd.queue)!=&cmd.queue||cmd.queue==InvalidId)return "platform_build_queue_unavailable";
        }
        initialized=api.init(impl,design,static_cast<int>(stage))==impl&&Pointer(impl)==b+sdk::vt::CShipDesignImplementation;
        if(initialized){
            reason="platform_implementation_class_changed";
            if(cb::Is(impl+rt::CShipDesignImplementation_design,design)&&cb::Is(impl+rt::CShipDesignImplementation_ship_class,Class)){
                cmd.buildable=reinterpret_cast<Ptr(*)(const Preview*)>(b+0x9e3850)(&hull);
                reason=cmd.buildable&&Pointer(cmd.buildable)==b+BuildTable?nullptr:"platform_clone_unverified";
            }
        }
    }__except(EXCEPTION_EXECUTE_HANDLER){reason="platform_native_construction_failed";}
    __try{if(initialized)api.destroy_impl(impl,0);}
    __except(EXCEPTION_EXECUTE_HANDLER){return "platform_preview_cleanup_failed";}
    return reason;
}
Ticket Arm(Id country,const J& receipt,bool paired){
    cb::Order order;
    order.country=country;order.military=true;order.ordinaryClass=Class;
    order.starbase=receipt.value("starbase_id",InvalidId);
    order.queue=receipt.value("queue_id",InvalidId);
    order.design=receipt.value("design_id",InvalidId);
    order.item=receipt.value("queue_item_id",InvalidId);
    if(order.starbase==InvalidId||order.queue==InvalidId||order.item==InvalidId||order.design==InvalidId)return {};
    auto record=std::make_shared<cb::Launch>(order);
    record->paired=paired;
    record->item=order.item;
    return cb::Watch(record)?record:Ticket{};
}
bool Confirm(Ptr b,Id country,Ptr station,const J& order,const Ticket& ticket,J& out){
    if(!ticket||ticket->ambiguous.load()||ticket->country!=country||
       ticket->starbase!=order.value("starbase_id",InvalidId)||ticket->design!=order.value("design_id",InvalidId)||
       ticket->queue!=order.value("queue_id",InvalidId)||ticket->item.load()!=order.value("queue_item_id",InvalidId))return false;
    const Id launched=ticket->ship.load();
    if(launched==InvalidId)return false;
    auto list=Roster(b,country,station);
    if(!list.is_array())return false;
    for(const auto& hull:list)if(hull.at("ship_id")==launched&&hull.at("design_id")==ticket->design){
        if(ticket->ambiguous.load()||ticket->ship.load()!=launched)return false;
        out.update(hull);
        out.update({{"delivery_confirmed",true},{"completion_basis","native_delivery_item_and_station_fleet"},
                    {"installed_key",std::to_string(ticket->design)}});
        return true;
    }
    return false;
}
} // namespace platform
