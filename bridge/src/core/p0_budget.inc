// BDE5C0 serializes six categorized resource tables per country budget page.
// 461020 resizes the category array. 17C2E00 initializes each resource row.
// Reads never trigger a budget recalculation, market quote or resource move.
namespace budget {
using Raw=std::int64_t;
struct Series {const char* key;Ptr offset;};
constexpr std::array columns{
    Series{"income",8},Series{"expenses",CCountryBudgetPage::expenses},Series{"net",CCountryBudgetPage::balance},
    Series{"trade_income",CCountryBudgetPage::trade_income},Series{"trade_expenses",CCountryBudgetPage::trade_expenses},
    Series{"trade_net",CCountryBudgetPage::trade_balance}};
constexpr std::array totals{
    Series{"income",0x2c0},Series{"expenses",0x2e0},Series{"net",0x300},
    Series{"income_to_add_in_graphics",CCountryBudgetPage::income_to_add_in_graphics},
    Series{"expenses_to_add_in_graphics",CCountryBudgetPage::expenses_to_add_in_graphics}};
bool read(Ptr row,Id resources,Id index,Raw& value){
    auto holder=Pointer(row),data=Pointer(holder);
    return holder&&data&&get(holder+12)==resources&&Read(data+index*sizeof(Raw),value);
}
bool add(Raw& total,Raw value){
    if((value>0&&total>INT64_MAX-value)||(value<0&&total<INT64_MIN-value))return false;
    total+=value;return true;
}
J page(Id c,const J& query){
    auto fail=[](const char* why){return J{{"available",false},{"reason",why}};};
    const auto offset=query.contains("offset")?num(query,"offset"):0;
    const auto limit=query.contains("limit")?num(query,"limit"):16;
    const auto period=query.value("period","current"),resource=query.value("resource_key","");
    if(offset==InvalidId||limit==0||limit>32||resource.empty()||query.contains("market")||
       (period!="current"&&period!="last"))return fail("use_breakdown_resource_key_current_or_last_limit_1_32");
    const auto initial=world(),country=actor(c);
    const auto resDb=Pointer(base+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
    const auto catDb=Pointer(base+sdk::glob::TGameDatabase_CEconomicCategoryDatabase_pInstance);
    auto defs=Pointer(resDb+sdk::rt::TGameDatabase_items),cats=Pointer(catDb+sdk::rt::TGameDatabase_items);
    Id resources=get(resDb+sdk::rt::TGameDatabase_count),categories=get(catDb+sdk::rt::TGameDatabase_count);
    if(!initial||!country||!defs||!cats||!resources||resources>65536||!categories||categories>65536)
        return fail("budget_definitions_unavailable");
    Id index=InvalidId;
    for(Id i=0;i<resources;++i){
        const auto def=Pointer(defs+i*sizeof(Ptr));
        if(def&&get(def+8)==i&&engine::DefinitionKey(def)==resource){index=i;break;}
    }
    if(index==InvalidId)return fail("resource_not_found");
    auto page=country+CCountry::budget+(period=="last"?CCountryBudget::last_month:CCountryBudget::current_month);
    std::array<Ptr,columns.size()> arrays{};
    std::array<Raw,columns.size()> sums{};
    J summary=J::object(),byCategory=J::object(),rows=J::array(),unavailable=J::array();
    bool consistent=true;
    for(size_t j=0;j<columns.size();++j){
        const auto start=page+columns[j].offset+0x20;
        if(get(start+0x14)==categories)arrays[j]=Pointer(start+8);
        if(!arrays[j])unavailable.push_back(columns[j].key);
    }
    if(unavailable.size()==arrays.size())return fail("budget_categories_unavailable");
    Id unreadable{},count{};
    for(Id i=0;i<categories;++i){
        std::array<Raw,columns.size()> values{};
        bool used=false,partial=false;
        for(size_t j=0;j<columns.size();++j){
            if(!arrays[j])continue;
            if(!read(arrays[j]+i*0x20,resources,index,values[j])||!add(sums[j],values[j]))partial=true;
            if(values[j])used=true;
        }
        if(partial){++unreadable;continue;}
        if(!used)continue;
        auto def=Pointer(cats+i*sizeof(Ptr));
        auto key=engine::DefinitionKey(def);
        if(key.empty()||get(def+8)!=i){++unreadable;continue;}
        if(count++<offset||rows.size()>=limit)continue;
        J row={{"category_key",key},{"resource_key",resource}};
        for(size_t j=0;j<columns.size();++j)if(arrays[j]&&(values[j]||j<3))
            row[columns[j].key]=double(values[j])/exchange::unit;
        rows.push_back(std::move(row));
    }
    // BE12C0 first adds the direct, uncategorized resource table at
    // offset 0, then the category rows. BDF790 combines ordinary and trade
    // columns. Do not invent a category name or infer the residual by
    // subtraction. Each direct amount is sampled from the native table.
    J direct=J::object(),accounted=J::object();
    std::array<Raw,3> combined{};
    bool allDirect=true;
    for(size_t j=0;j<columns.size();++j){
        Raw v{};
        auto& n=combined[j%3];
        if(!arrays[j]||!read(page+columns[j].offset,resources,index,v)||!add(n,sums[j])||!add(n,v)){
            allDirect=false;continue;
        }
        direct[columns[j].key]=double(v)/exchange::unit;
    }
    if(unreadable||!allDirect)consistent=false;
    if(consistent)for(size_t j=0;j<combined.size();++j)accounted[columns[j].key]=double(combined[j])/exchange::unit;
    for(size_t j=0;j<columns.size();++j)if(arrays[j])byCategory[columns[j].key]=double(sums[j])/exchange::unit;
    for(size_t j=0;j<totals.size();++j){
        Raw n{};
        const bool ok=read(page+totals[j].offset,resources,index,n);
        summary[totals[j].key]=ok?J(double(n)/exchange::unit):J(nullptr);
        if(j<3&&(!ok||n!=combined[j]))consistent=false;
    }
    if(world()!=initial||actor(c)!=country||!authority::Actor(base,c,country))return fail("budget_scope_changed");
    return {{"available",true},{"country_id",c},{"resource_key",resource},{"period",period},{"offset",offset},{"limit",limit},
        {"uncategorized",std::move(direct)},{"accounted_totals",std::move(accounted)},{"totals",std::move(summary)},{"category_sums",std::move(byCategory)},{"totals_match_categories",consistent},
        {"unreadable_categories",unreadable},{"unavailable_series",std::move(unavailable)},{"rows",std::move(rows)},
        {"row_count",count},{"next_offset",offset<count&&count-offset>limit?J(offset+limit):J(nullptr)}};
}
}
