// 1643E97 and 1643EC8 instantiate the same category list twice. The UI
// resolves the *other* empire via 1647560. Bind that pair explicitly here,
// never the process's local human. Only rows from these menu lists are
// available for a draft; an arbitrary reference into another empire is not.
struct TradeAsset {
    std::string_view view;
    const char* field;
    const char* identifier;
    Address slot,menu,db,id,name;
};
constexpr TradeAsset Assets[]{
    {"systems","system_ids","system_id",dt::side::system,0x81A000,sdk::db::CGalacticObject,
        rt::CGalacticObject_id,sdk::ent::CGalacticObject::name},
    {"leaders","leader_ids","leader_id",dt::side::leaders,0xBADF60,sdk::db::CLeader,
        rt::CLeader_id,0x38}, // CLeaderManager uses the name at +38, as in government.cpp.
    {"fleets","fleet_ids","fleet_id",dt::side::fleets,0xF99000,sdk::db::CFleet,
        rt::CFleet_id,sdk::ent::CFleet::name}
};
bool AssetProfile(Address b,const TradeAsset& asset)noexcept {
    if(!TradeArrayProfile(b)||Pointer(b+0x1643E97)!=0x7C809000000E44E8ULL||
       Pointer(b+0x1643EC8)!=0x8B8D4800000E13E8ULL||Pointer(b+0x21ECDDC)!=0xCCCCCCFFB3FF2FE9ULL||
       Pointer(b+0x24E8370+0x10)!=b+0x16B5D0||Pointer(b+0x24E8370+0x18)!=b+0x16B600)return false;
    if(asset.view=="systems")return Pointer(b+0x81A000)==0x481840894CC48B48ULL&&
        Pointer(b+0x81A80A)==0x158B4CFFB22901E8ULL&&Pointer(b+0x1726F1D)==0x45634CFF0F30DEE8ULL&&
        Pointer(b+0x172795F)==0x4C00DC0A0A2D8D4CULL&&Pointer(b+0x17279D6)==0x247C8BFF0F2625E8ULL&&
        Pointer(b+0x1726F2A)==0x00000000853C8D4AULL&&Pointer(b+0x17276DD)==0xFFF883FEC88CCEE8ULL;
    if(asset.view=="leaders")return Pointer(b+0xBADF60)==0x6C894810245C8948ULL&&
        Pointer(b+0xBAE033)==0x74C084FFA8C178E8ULL&&Pointer(b+0x1727BF6)==0x324590FF486365E8ULL&&
        Pointer(b+0x1728157)==0x4C8B48FF485E04E8ULL&&Pointer(b+0x1727C07)==0x7745894887048D4BULL;
    return asset.view=="fleets"&&Pointer(b+0xF99000)==0x44894C20245C8948ULL&&
        Pointer(b+0xF99279)==0x0FC084FF6A1D32E8ULL&&Pointer(b+0x17282B6)==0x324590FF870D45E8ULL&&
        Pointer(b+0x1728837)==0x4C8B48FF8707C4E8ULL&&Pointer(b+0x17282CA)==0x00000000BD048D4AULL;
}
struct TradeMenuBuffer {
    Address table{},data{};
    Id capacity{},size{};
};
static_assert(sizeof(TradeMenuBuffer)==0x18&&offsetof(TradeMenuBuffer,size)==rt::CPdxArray_count);
bool ReadAssets(Address b,Address menu,Address source,Address other,TradeMenuBuffer& out)noexcept {
    __try {
        // Systems use an explicit out parameter. Leaders and fleets return
        // CPdxArray<TPdxRef<...>> by value through a hidden first parameter.
        if(menu==0x81A000) {
            out.table=b+0x24E8370;
            reinterpret_cast<void(*)(Address,TradeMenuBuffer*,Address)>(b+menu)(source,&out,other);
        } else reinterpret_cast<TradeMenuBuffer*(*)(TradeMenuBuffer*,Address,Address)>(b+menu)(&out,source,other);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void ReleaseTradeMenu(Address b,Address data)noexcept {
    __try {if(data)reinterpret_cast<void(*)(Address)>(b+0x21ECDDC)(data);}
    __except(EXCEPTION_EXECUTE_HANDLER){}
}
struct TradeMenuStorage {
    Address b{},table{};
    TradeMenuBuffer out{};
    ~TradeMenuStorage(){if(out.table==b+table&&out.data)ReleaseTradeMenu(b,out.data);}
    template<class T>bool Copy(std::vector<T>& values)const {
        if(out.table!=b+table||out.size>out.capacity||out.size>65536||(out.size&&!out.data))return false;
        values.resize(out.size);
        return !out.size||engine::Copy(values.data(),out.data,out.size*sizeof(T));
    }
};
struct AssetList {
    std::vector<Id> ids;
    std::set<Id> eligible;
    Id owner=engine::InvalidId;
    bool Open(const Pair& p,const TradeAsset& asset,Id giver) {
        if((giver!=p.country&&giver!=p.target)||!AssetProfile(p.base,asset)||!p.Safe())return false;
        owner=giver;
        const auto source=giver==p.country?p.actor:p.other,other=giver==p.country?p.other:p.actor;
        TradeMenuStorage live{p.base,0x24E8370};
        if(!ReadAssets(p.base,asset.menu,source,other,live.out)||!live.Copy(ids)||!p.Safe())return false;
        for(const auto id:ids)if(id==engine::InvalidId||!eligible.insert(id).second)return false;
        return true;
    }
    Address Resolve(const Pair& p,const TradeAsset& asset,Id id)const {
        if(!eligible.contains(id))return 0;
        const auto object=engine::Resolve(p.base,asset.db,asset.id,id);
        if(!object)return 0;
        if(asset.view=="systems")return dt::Is(object+rt::CGalacticObject_owner,owner)?object:0;
        if(asset.view=="leaders")return dt::Is(object+sdk::ent::CLeader::country,owner)?object:0;
        return object;
    }
};
const char* ChooseAssets(const Pair& p,Address at,Id giver,const json& draft) {
    for(const auto& asset:Assets) {
        if(!draft.contains(asset.field))continue;
        const auto& requested=draft.at(asset.field);
        if(!requested.is_array()||requested.empty()||requested.size()>dt::MaxItems)return "trade_asset_list";
        AssetList menu;
        if(!menu.Open(p,asset,giver))return "trade_asset_menu_unavailable";
        std::vector<Id> ids;
        std::set<Id> seen;
        for(const auto& raw:requested) {
            Id id{};
            if(!TermInt(raw,id,engine::InvalidId-1)||!seen.insert(id).second||
               !menu.Resolve(p,asset,id))return "trade_asset_not_in_native_menu";
            ids.push_back(id);
        }
        if(!p.Safe()||!TradeArray(p.base,at+asset.slot,ids.data(),static_cast<Id>(ids.size())))
            return "trade_private_asset_storage_unavailable";
    }
    return nullptr;
}
bool OppositeAsset(const json& draft) {
    if(!draft.contains("give")||!draft.contains("receive"))return false;
    const auto& a=draft.at("give");
    const auto& b=draft.at("receive");
    for(const auto& asset:Assets) {
        if(!a.contains(asset.field)||!b.contains(asset.field))continue;
        const auto& opposite=b.at(asset.field);
        for(const auto& id:a.at(asset.field))
            if(std::find(opposite.begin(),opposite.end(),id)!=opposite.end())return true;
    }
    return false;
}
json AssetRows(const Pair& p,const TradeAsset& asset,Id giver,Id recipient,Id offset,Id limit,json page) {
    AssetList list;
    if(!list.Open(p,asset,giver)){page["reason"]="native_trade_asset_menu_unavailable";return page;}
    auto rows=json::array();
    const auto count=static_cast<Id>(list.ids.size());
    const auto end=offset<count?offset+(std::min)(limit,count-offset):offset;
    bool complete=true;
    for(Id i=offset;i<end;++i) {
        const auto id=list.ids[i];
        const auto object=list.Resolve(p,asset,id);
        if(!object){complete=false;continue;}
        json row={{"action",Trade.key},{"target_country_id",p.target},{"trade_side",page.at("trade_side")},
            {"trade_clause",asset.view},{"clause_field",asset.field},{asset.identifier,id},
            {"giver_country_id",giver},{"recipient_country_id",recipient},{"menu_index",i},
            {"duration_required",asset.view=="fleets"},{"native_valid",true},{"currently_available",true},
            {"quote_required",true}};
        if(asset.view=="fleets")row["transfer_kind"]="temporary_control";
        auto name=engine::PersistentName(p.base,object+asset.name);
        if(!name.empty())row["name"]=std::move(name);
        if(asset.view=="leaders") {
            auto key=engine::DefinitionKey(Pointer(object+sdk::ent::CLeader::class_));
            if(!key.empty())row["leader_class"]=std::move(key);
        }
        if(list.Resolve(p,asset,id)!=object){complete=false;continue;}
        rows.push_back(std::move(row));
    }
    if(!p.Safe()){page["reason"]="trade_pair_changed";return page;}
    page.update({{"available",true},{"actions",std::move(rows)},{"readback_complete",complete},
        {"cursor_basis","native_trade_menu"},{"total_count",count},{"has_more",end<count},
        {"next_offset",end<count?json(end):json(nullptr)}});
    page["returned_count"]=page.at("actions").size();
    return page;
}
