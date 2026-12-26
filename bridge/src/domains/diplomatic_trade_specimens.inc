// 87C0A0 collects definitions from both displayed and stored specimens.
// The active command stores definition pointers rather than archive indices.
bool ReadSpecimens(Address b,Address module,TradeMenuBuffer& out)noexcept {
    __try {
        return reinterpret_cast<TradeMenuBuffer*(*)(Address,TradeMenuBuffer*)>(b+0x87C0A0)(module,&out)==&out;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
struct SpecimenList {
    dt::Registry db;
    Address source{},other{},inventory{},destination{};
    std::vector<Address> entries;
    std::set<Address> unique;
    bool Stable(const Pair& p)const {
        return db.Stable()&&p.Safe()&&Pointer(source+0x2F78)==inventory&&Pointer(other+0x2F78)==destination;
    }
    bool Open(const Pair& p,Id giver) {
        if(!TradeArrayProfile(p.base)||!dt::SpecimenProfile(p.base)||!p.Safe()||
           !db.Open(p.base,glob::TGameDatabase_CSpecimenDatabase_pInstance))return false;
        source=giver==p.country?p.actor:p.other;
        other=giver==p.country?p.other:p.actor;
        inventory=dt::Archive(p.base,source);
        destination=dt::Archive(p.base,other);
        TradeMenuStorage menu{p.base,0x24E82C8};
        std::vector<Address> all;
        if(!inventory||!destination||inventory==destination||!ReadSpecimens(p.base,inventory,menu.out)||!menu.Copy(all))
            return false;
        for(const auto type:all) {
            Id index{};
            if(!type||!Read(type+8,index)||db.At(index)!=type)return false;
            if(unique.insert(type).second)entries.push_back(type);
        }
        return Stable(p);
    }
    bool Option(const Pair& p,Address type,bool& tradable,bool& duplicate)const {
        bool held{};std::uint8_t flags{};
        if(!unique.contains(type)||!Read(type+0x228,flags)||!dt::HoldsSpecimen(p.base,inventory,type,held)||
           !held||!dt::HoldsSpecimen(p.base,destination,type,duplicate)||!Stable(p))return false;
        tradable=(flags&1)!=0;
        return true;
    }
};
const char* ChooseSpecimens(const Pair& p,Address at,Id giver,const json& draft) {
    if(!draft.contains("specimen_keys"))return nullptr;
    const auto& keys=draft.at("specimen_keys");
    if(!keys.is_array()||keys.empty()||keys.size()>dt::MaxItems)return "trade_specimen_keys";
    SpecimenList list;
    if(!list.Open(p,giver))return "trade_archive_pair_unavailable";
    std::vector<Address> selected;
    for(const auto& item:keys) {
        if(!item.is_string()||!dt::Key(item.get_ref<const std::string&>()))return "trade_specimen_key";
        Id index{};
        const auto type=list.db.Resolve(item.get_ref<const std::string&>(),index);
        bool tradable{},duplicate{};
        if(!type||!list.Option(p,type,tradable,duplicate)||!tradable||duplicate||
           std::find(selected.begin(),selected.end(),type)!=selected.end())return "trade_specimen_not_selectable";
        selected.push_back(type);
    }
    if(!list.Stable(p)||!TradeArray(p.base,at+0x58,selected.data(),static_cast<Id>(selected.size())))
        return "trade_private_specimen_storage_unavailable";
    return nullptr;
}
json SpecimenRows(const Pair& p,Id giver,Id recipient,Id offset,Id limit,bool onlyAvailable,json page) {
    SpecimenList list;
    if(!list.Open(p,giver)){page["reason"]="native_trade_archive_menu_unavailable";return page;}
    std::optional<empire_settings::ArchiveIndex> own;
    if (giver == p.country) own.emplace(p.base, p.actor, p.country, list.inventory);
    auto rows=json::array();
    const auto count=static_cast<Id>(list.entries.size());
    const auto end=offset<count?offset+(std::min)(limit,count-offset):offset;
    bool complete=true;
    for(Id i=offset;i<end;++i) {
        auto type=list.entries[i];
        bool tradable{},duplicate{};
        if(!list.Option(p,type,tradable,duplicate)){complete=false;continue;}
        // The native list omits a duplicate when browsing the other party
        // (172B606..172B614). Do not reveal its unselectable holdings.
        if((duplicate&&giver!=p.country)||(onlyAvailable&&(!tradable||duplicate)))continue;
        auto key=engine::DefinitionKey(type);
        if(!dt::Key(key)){complete=false;continue;}
        json row={{"action",Trade.key},{"target_country_id",p.target},{"trade_side",page.at("trade_side")},
            {"trade_clause","specimens"},{"clause_field","specimen_keys"},{"specimen_key",key},
            {"giver_country_id",giver},{"recipient_country_id",recipient},{"menu_index",i},
            {"native_valid",tradable&&!duplicate},{"currently_available",tradable&&!duplicate},{"quote_required",true}};
        if (own) {
            const auto exhibit = own->find(type);
            row["own_exhibit"] = exhibit ? json{{"exhibit_id",exhibit->id},
                {"location",exhibit->stored ? "storage" : "display"},{"activated",exhibit->activated}} : json(nullptr);
        }
        if(duplicate)row["reason"]="recipient_already_has_specimen";
        else if(!tradable)row["reason"]="specimen_not_tradable";
        auto name=engine::Localize(p.base,key);
        if(!name.empty())row["localized_name"]=std::move(name);
        rows.push_back(std::move(row));
    }
    if(!list.Stable(p)){page["reason"]="trade_archive_or_pair_changed";return page;}
    if (own) {
        const auto enabled = own->automaticPurchases();
        page["own_specimen_auto_buy"] = enabled ? json(*enabled) : json(nullptr);
    }
    page.update({{"available",true},{"actions",std::move(rows)},{"readback_complete",complete},
        {"cursor_basis","native_trade_specimen_definition"},{"total_count",count},{"has_more",end<count},
        {"next_offset",end<count?json(end):json(nullptr)}});
    page["returned_count"]=page.at("actions").size();
    return page;
}
