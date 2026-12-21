// The catalog page enumerates proposal types. A type-specific page
// enumerates the target candidates the native browser actually accepts.
// Selection is tested again against the live catalog at command time.
bool Proposals(const Frame& f,const J& params,Window& window,J& page){
    const bool exact=params.contains("resolution_key");
    std::string key;
    Target filter;
    if(!filter.Parse(params)||(exact?!LawKey(params,key):filter.id!=InvalidId))return false;
    Catalog catalog;
    if(!catalog.Open(f))return false;
    bool complete=catalog.complete;
    for(const auto& d:catalog.items){
        if(exact&&d.key!=key)continue;
        const auto visible=VisibleType(f,d.type);
        if(visible<0){complete=false;continue;}
        if(!visible)continue;
        if(!d.Targeted()){
            if(filter.id!=InvalidId||!window.Take())continue;
            J row=d.Row(f.b);
            Request proposalRequest;proposalRequest.which=Propose;proposalRequest.key=d.key;
            row["actions"]=J::array({Inspect(f,proposalRequest,exact,d.type)});
            page["rows"].push_back(std::move(row));
            if(!d.Stable())return false;
            continue;
        }
        if(filter.id!=InvalidId&&filter.tag!=d.ideology)continue;
        List choices,after;
        if(!d.Targets(f,choices)){complete=false;continue;}
        Refs seen;
        for(const auto id:choices){
            if(id==InvalidId||(filter.id!=InvalidId&&id!=filter.id))continue;
            if(!seen.insert(id).second)return false;
            const Target target{id,d.ideology};
            const auto allowed=d.Allows(f,target);
            if(allowed<0){complete=false;continue;}
            if(!allowed)continue;
            const bool render=window.Take();
            if(render){
                J row=d.Row(f.b);
                row.update({{"requires_target",true},{"actions",J::array()}});
                if(exact){
                    Request proposalRequest;proposalRequest.which=Propose;proposalRequest.key=d.key;
                    proposalRequest.target=target;
                    target.Add(row);
                    row["target_name"]=TargetLabel(f.b,target);
                    row["actions"].push_back(Inspect(f,proposalRequest,true,d.type));
                    if(d.Allows(f,target)!=1)return false;
                }
                page["rows"].push_back(std::move(row));
            }
            if(!exact)break;
        }
        if(!d.Targets(f,after)||choices!=after)return false;
    }
    if(!catalog.types.Stable()||!catalog.categories.Stable())return false;
    page["readback_complete"]=complete;
    if(exact&&!window.total)page["reason"]=complete?"proposal_or_target_not_visible":"proposal_catalog_incomplete";
    return true;
}
bool FocusPage(const Frame& f,const J& params,Window& window,J& page){
    const bool exact=params.contains("resolution_key");
    std::string key;
    if(params.contains("target_country_id")||params.contains("ideology_id")||params.contains("resolution_id")||
       params.contains("favors")||(exact&&!LawKey(params,key)))return false;
    if(!FocusRole(f)){page=Unavailable("galactic_custodian_or_emperor_required");return true;}
    Catalog catalog;
    if(!FocusProfile(f.b)||!catalog.Open(f))return false;
    page["focus_role"]=f.Empire()?"emperor":"custodian";
    page["readback_complete"]=catalog.complete;
    for(const auto& d:catalog.items){
        if((exact&&key!=d.key)||!FocusOption(f,d)||!window.Take())continue;
        J row=d.Row(f.b);
        Request p;p.which=Focus;p.key=d.key;
        row["actions"]=J::array({Inspect(f,p,true)});
        page["rows"].push_back(std::move(row));
        if(!FocusOption(f,d))return false;
    }
    if(exact&&!window.total)page["reason"]="focus_resolution_not_visible";
    return FocusRole(f)&&catalog.types.Stable()&&catalog.categories.Stable();
}
