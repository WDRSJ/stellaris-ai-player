// A CAddBuildableToQueueCommand is already intercepted by the shared
// production observer. Its executor consumes the payload. Hold only stable
// IDs and values over the call, on each participant independently.
std::function<void()> beginStation(Ptr cmdPtr) noexcept{
    try{
        const auto source=get(cmdPtr+8),serial=get(cmdPtr+0x18);
        const auto queue=get(cmdPtr+cmd::add_buildable_to_queue_command::queue);
        Record r;
        {
            std::lock_guard lock(guard);
            auto w=find(cmdPtr,source,serial);
            if(!w||!stations::building(*w))return {};
            r=*w;
        }
        Before b;
        b.state=world();
        if(!clockAt(b))return {};
        starbase::Site initial;
        if(!stations::owned(r,initial)||initial.queue!=queue)return {};
        auto q=starbase::Queue(base,r.country,queue);
        if(!q.is_object())return {};
        std::vector<Id> preceding;
        for(const auto& line:q.at("orders"))preceding.push_back(num(line,"queue_item_id"));
        b.funds=charge::Read(base,b.state,r.country);
        return [queue,r=std::move(r),b=std::move(b),preceding=std::move(preceding)]()mutable noexcept{
            try{
                Before now;now.state=world();
                const auto c=r.country;
                if(!clockAt(now)||now.state!=b.state||now.hours!=b.hours||now.step!=b.step||
                   c!=targetCountry()||!authority::Actor(base,c,actor(c)))return;
                starbase::Site current;
                if(!stations::owned(r,current)||current.queue!=queue)return;
                const auto after=starbase::Queue(base,c,queue);
                if(!after.is_object()||after.at("orders").size()!=preceding.size()+1)return;
                Id item=InvalidId;
                size_t index{};
                for(const auto& line:after.at("orders")){
                    auto id=num(line,"queue_item_id");
                    if(index<preceding.size()&&preceding[index]==id){++index;continue;}
                    if(item!=InvalidId||!starbase::Matches(line,r.args))return;
                    item=id;
                }
                if(index!=preceding.size()||item==InvalidId)return;
                const auto obj=Resolve(base,sdk::db::CConstructionQueueItem,8,item);
                auto paid=starbase::Reserved(base,obj);
                const auto delta=charge::Compare(b.funds,charge::Read(base,b.state,c),paid,true,true);
                r.effect={{"observed",true},{"step",b.step},{"hours",b.hours},{"completed",false},
                    {"queue_id",queue},{"queue_item_id",item},{"queue_item_confirmed",true},
                    {"starbase_id",current.id},{"reserved_resources_raw",paid},
                    {"charge_raw",yes(delta,"charge_matches_quote")?paid:J(nullptr)},
                    {"charge_confirmed",yes(delta,"charge_matches_quote")},
                    {"stockpile_delta_raw",delta.at("stockpile_delta_raw")}};
                if(r.args.at("category")=="platform"){
                    for(const auto& row:after.at("orders"))if(num(row,"queue_item_id")==item){
                        r.effect["starbase_id"]=row.at("starbase_id");
                        r.effect["design_id"]=row.at("design_id");
                        r.platformLaunch=starbase::platform::Arm(c,r.effect,true);
                    }
                }else r.stationInstall=starbase::installation::Arm(c,r.args,r.effect);
                std::lock_guard lock(guard);
                if(auto w=find(r.identity,r.source,r.serial);w&&stations::building(*w)&&w->country==c&&w->args==r.args){
                    r.identity=0;r.stage=4;*w=std::move(r);
                }
            }catch(...){}
        };
    }catch(...){return {};}
}
