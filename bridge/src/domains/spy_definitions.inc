// Typed rows only for assets obtained from the controlled spy network and
// operation types already offered by the native operation picker.
namespace {
bool CategoriesProfile(Ptr b)noexcept {
    // Both category parsers operate on the +78 serializer. In particular
    // +718 (5BFB8B) becomes +790 on the operation type, whose +798/+7A4
    // are consumed by the game's operation-skill calculator.
    return Pointer(b+0x5BED4A)==0x7400000417F88141ULL&&Pointer(b+0x5BEDE0)==0x3302D98871358B4CULL&&
        Pointer(b+0x5BEEDA)==0x08C18348404D8B48ULL&&Pointer(b+0x5BEEE9)==0xC78348FFCD9892E8ULL&&
        Pointer(b+0x5BFA37)==0x0F00000417F88141ULL&&Pointer(b+0x5BFA90)==0x3302D97BC1358B4CULL&&
        Pointer(b+0x5BFB8B)==0x4C000007188F8D49ULL&&Pointer(b+0x5BFB99)==0xC78348FFCD8BE2E8ULL&&
        Pointer(b+0x5BFBF2)==0x4100000768918D48ULL&&Pointer(b+0x5C39A6)==0x4900000798BD8B49ULL&&
        Pointer(b+0x5C39AD)==0x48000007A4856349ULL&&Pointer(b+0x5BECDD)==0x8548000000949F89ULL;
}
J Categories(Ptr b,Ptr list){
    if(!CategoriesProfile(b))return nullptr;
    std::vector<Ptr> rows;
    if(!dt::Array(list,256,rows))return nullptr;
    if(rows.empty())return J::array();
    dt::Registry db;
    if(!db.Open(b,sdk::glob::TGameDatabase_CEspionageOperationCategoriesDatabase_pInstance))return nullptr;
    auto names=J::array();
    for(const auto row:rows){
        Id index{};
        if(!row||!Read(row+8,index)||db.At(index)!=row)return nullptr;
        auto key=db.Name(index);
        if(key.empty())return nullptr;
        names.push_back(std::move(key));
    }
    std::vector<Ptr> after;
    if(!db.Stable()||!dt::Array(list,256,after)||rows!=after)return nullptr;
    return names;
}
void DescribeType(Ptr b,Ptr type,J& row){
    row["category_keys"]=Categories(b,type+0x790);
    // Use the entries that were actually loaded. The authored 'stages'
    // value may disagree with the stage array in a modified definition.
    if(Pointer(b+0x5C017E)!=0xD72D8D4C1C718B44ULL||Pointer(b+0x5C0189)!=0x7400000788B13944ULL||
       Pointer(b+0x5C01A4)!=0x18788349A8418D4CULL||Pointer(b+0x5C3E02)!=0x0000000094BB8341ULL)return;
    Id count{},capacity{},declared{};
    const auto data=Pointer(type+0x88);
    if(Read(type+0x90,capacity)&&Read(type+0x94,count)&&count<=65536&&count<=capacity&&(!count||data)&&
       Is(type+0x88,data)&&Is(type+0x94,count)){
        row["stage_count"]=count;
        if(Read(type+0x800,declared)&&count!=declared)row["declared_stage_count"]=declared;
    }
}
J AssetModifiers(Ptr b,Ptr modifier){
    const auto table=b+sdk::glob::CModifier_Definitions,slot=modifier+rt::CModifier_entries;
    Ptr defs{},data{};Id count{},size{};
    if(!Read(table,defs)||!defs||!Read(table+rt::CModifierDefinitions_count,count)||!count||count>131072||
       !Read(slot,data)||!Read(slot+12,size)||size>256||(size&&!data))return nullptr;
    auto rows=J::array();
    for(Id i=0;i<size;++i){
        const auto at=data+i*rt::CModifier_entry_size;
        Id type{};std::int64_t raw{};
        if(!Read(at+rt::CModifierEntry_type,type)||type>=count||!Read(at,raw))return nullptr;
        auto key=engine::String(defs+type*rt::CModifierDefinition_size+0x10);
        if(key.empty())return nullptr;
        rows.push_back({{"key",std::move(key)},{"value_raw",std::to_string(raw)},{"value",raw/100000.0}});
    }
    if(!Is(slot,data)||!Is(slot+12,size)||!Is(table,defs)||!Is(table+rt::CModifierDefinitions_count,count))return nullptr;
    return rows;
}
}
void AssetType(Ptr b,Ptr type,J& row){
    if(!b||!type||!row.contains("type_key")||!row.at("type_key").is_string())return;
    dt::Registry defs;
    Id index{};
    if(!defs.Open(b,sdk::glob::TGameDatabase_CEspionageAssetTypeDatabase_pInstance)||
       !Read(type+8,index)||defs.At(index)!=type||row.at("type_key")!=std::string(defs.Name(index)))return;
    auto key=row.at("type_key").get<std::string>();
    auto name=engine::Localize(b,key);
    auto categories=Categories(b,type+0x80);
    if(!defs.Stable()||defs.At(index)!=type)return;
    if(!name.empty())row["localized_type"]=std::move(name);
    if(categories.is_array()&&!categories.empty())row["primary_category_key"]=categories.front();
    row["category_keys"]=std::move(categories);
    // 6EB1A1 and 6EB278 add the passive modifiers of stored and assigned
    // assets. 6EADB0 separately adds only the assets selected by the player.
    if(Pointer(b+0x5BED69)!=0xE900000210C18148ULL||Pointer(b+0x5BEF5A)!=0x4800000090C18148ULL||
       Pointer(b+0x5BECAE)!=0xE8000001088F8D48ULL||Pointer(b+0x6EB1A1)!=0x4100000108C28148ULL||
       Pointer(b+0x6EB278)!=0x4100000108C28148ULL||Pointer(b+0x6EADB0)!=0x4100000288C28148ULL||
       Pointer(b+0x6EADC2)!=0xC38348FFD62B79E8ULL)return;
    auto passive=AssetModifiers(b,type+0x108),active=AssetModifiers(b,type+0x288);
    if(!defs.Stable()||defs.At(index)!=type)return;
    row["passive_modifiers"]=std::move(passive);
    row["active_modifiers"]=std::move(active);
}
