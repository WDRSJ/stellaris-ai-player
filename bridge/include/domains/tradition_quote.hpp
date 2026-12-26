#pragma once
#include "domains/charge_readback.hpp"
#include "domains/choice_message.hpp"
#include <algorithm>
#include <set>
#include <vector>

namespace ai_player::tradition_quote {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using J=nlohmann::json;
using engine::Pointer;
using engine::Read;

// 796A72 delegates to 518B00. With no explanatory string the first rejection
// is final. 518B41 tests eligibility, 518BF5 quotes every non-perk purchase,
// 518C26 checks payment. Execution prices the same table at 796B75.
inline bool Profile(Ptr b) noexcept {
    return b&&Pointer(b+0x796a72)==0x0fc084ffd82089e8ULL&&
        Pointer(b+0x518b41)==0x75c084fffffacae8ULL&&
        Pointer(b+0x518610)==0x57565510245c8948ULL&&
        Pointer(b+0x518b59)==0x0200000080be8341ULL&&
        Pointer(b+0x518bf5)==0x8f8b48ffffe936e8ULL&&
        Pointer(b+0x518c26)==0x8490000000b890ffULL&&
        Pointer(b+0x517530)==0x4154415756535540ULL&&
        Pointer(b+0x796b4c)==0x4801d9fb4d058d48ULL&&
        Pointer(b+0x796b75)==0x8b8b48ffd809b6e8ULL;
}
struct Table {
    struct Storage {std::int64_t* data;Id capacity,size;};
    struct Allocator {Ptr vt;std::int64_t* data;Id capacity;};
    Storage* holder;
    Storage storage;
    Allocator* allocator;
    Allocator stack;
};
static_assert(offsetof(Table,storage)==8&&offsetof(Table,allocator)==0x18&&
    offsetof(Table,stack)==0x20&&offsetof(Table::Storage,size)==12);
inline bool Compute(Ptr b,Ptr c,Table& t) noexcept {
    __try {reinterpret_cast<void(*)(Table*,Ptr,void*)>(b+0x517530)(&t,c,nullptr);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
inline int Prerequisite(Ptr b,Ptr actor,Ptr target) noexcept {
    __try {return reinterpret_cast<bool(*)(Ptr,Ptr,void*)>(b+0x518610)(target,actor,nullptr)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
// 796A69 and 796C7E both pass true as R8b. The third argument
// includes the remaining ascension-slot test at 518C3D.
inline int Allowed(Ptr b,Ptr actor,Ptr target,void* text=nullptr) noexcept {
    __try {return reinterpret_cast<bool(*)(Ptr,Ptr,bool,void*)>(b+0x518b00)(target,actor,true,text)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
inline std::string Rejection(Ptr b,Ptr actor,Ptr target){
    if(!Profile(b)||!engine::semantic_detail::Profile(b))return {};
    choice_message::Buffer text(b);
    if(Allowed(b,actor,target,&text.data)!=0)return {};
    return text.text();
}
inline int Capacity(Ptr image,Ptr actor) noexcept {
    if(Pointer(image+0x518c57)!=0xf4872b0030a424e8ULL||Pointer(image+0x823080)!=0x330000368c898b44ULL)return -1;
    __try{return reinterpret_cast<int(*)(Ptr)>(image+0x823080)(actor);}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
inline J Slots(Ptr image,Ptr actor){
    const auto capacity=Capacity(image,actor);
    Id used{};
    static_assert(sdk::ent::CCountry::last_picked_tradition+0x4c==0x34f4);
    if(capacity<0||!Read(actor+0x34f4,used)||used>65536)return nullptr;
    return {{"total",capacity},{"used",used},{"open",capacity>int(used)?capacity-int(used):0}};
}
// 51867B checks only ordinary adoptions. The perk roster is separate,
// exactly as on the command path. Neither a duplicate nor an unreadable
// roster can be returned as a new selectable purchase.
inline int Owned(Ptr actor,Ptr target,bool perk){
    const auto h=actor+sdk::ent::CCountry::last_picked_tradition;
    auto p=Pointer(h+(perk?0x40:0x28));
    Id n{};
    if(!target||!Read(h+(perk?0x4c:0x34),n)||n>65536||(n&&!p))return -1;
    for(Id i=0;i<n;++i){const auto ref=Pointer(p+8*i);if(!ref)return -1;if(ref==target)return 1;}
    return 0;
}
// 12FF00E uses the live category limit. 142EE79 filters new categories.
// 1432598 is the perk browser's "show unavailable" predicate, not a
// purchase check. 1302770 indexes the actual tree nodes, never a key prefix.
inline int TreeCapacity(Ptr b)noexcept{
    int result{};
    if(Pointer(b+0x12ff00e)!=0x5c7c0205b990053bULL||Pointer(b+0x82294f)!=0x357c02b3804f053bULL||
       !Read(b+0x335a9a4,result)||result<0)return -1;
    return result;
}
inline int Potential(Ptr b,Ptr actor,Ptr target,bool tree)noexcept{
    if(!target||!actor||!b)return -1;
    if(tree?(Pointer(b+0x142ee79)!=0x5e6349ff0e22a2e8ULL||Pointer(b+0x511120)!=0x57565510245c8948ULL):
       (Pointer(b+0x1432598)!=0x0fc084ff0e5d63e8ULL||Pointer(b+0x518300)!=0x57565510245c8948ULL))return -1;
    __try{return reinterpret_cast<bool(*)(Ptr,Ptr)>(b+(tree?0x511120:0x518300))(target,actor)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
inline int UnlockCondition(Ptr b,Ptr actor,Ptr db)noexcept{
    if(!db||Pointer(b+0xab5be2)!=0xd8b60fffd6cd49e8ULL||Pointer(b+0x822930)!=0x6c894810245c8948ULL)return -1;
    __try{return reinterpret_cast<bool(*)(Ptr,Ptr)>(b+0x822930)(actor,db+0x50)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
inline bool MenuProfile(Ptr b)noexcept{
    return b&&Pointer(b+0x1302770)==0x4a000001a8818b48ULL&&Pointer(b+0x1302661)==0xc085000001b4818bULL&&
        Pointer(b+0x5186c1)==0x4900000190b08b4cULL&&Pointer(b+0x51892e)==0x4900000198b08b4cULL&&
        Pointer(b+0x518990)==0x31850f0071788041ULL&&Pointer(b+0x822c4d)==0x48000001988a8b4cULL;
}
inline bool Snapshot(Ptr list,std::vector<Ptr>& values){
    const auto data=Pointer(list);
    Id n{},again{};
    if(!Read(list+12,n)||n>65536||(n&&!data))return false;
    values.resize(n);
    if(n&&!engine::Copy(values.data(),data,n*sizeof(Ptr)))return false;
    return std::find(values.begin(),values.end(),Ptr{})==values.end()&&
        Read(list+12,again)&&again==n&&Pointer(list)==data;
}
struct Roster {
    std::vector<Ptr> trees,nodes,perks;
    std::set<Ptr> categories,adopted,learned,selected;
    int maximum{-1};
    bool read(Ptr b,Ptr actor){
        const auto state=actor+sdk::ent::CCountry::last_picked_tradition;
        if(!actor||!MenuProfile(b)||!Snapshot(state+0x10,trees)||!Snapshot(state+0x28,nodes)||!Snapshot(state+0x40,perks))return false;
        adopted.insert(trees.begin(),trees.end());learned.insert(nodes.begin(),nodes.end());selected.insert(perks.begin(),perks.end());
        if(adopted.size()!=trees.size()||learned.size()!=nodes.size()||selected.size()!=perks.size())return false;
        const auto db=Pointer(b+sdk::glob::TGameDatabase_CTraditionCategoryDatabase_pInstance);
        std::vector<Ptr> all;
        if(db&&Snapshot(db+sdk::rt::TGameDatabase_items,all))categories.insert(all.begin(),all.end());
        categories.insert(adopted.begin(),adopted.end());
        maximum=TreeCapacity(b);
        return true;
    }
    // 822C4D requires both the category and its real finishing bonus.
    bool finished(Ptr tree)const{return adopted.contains(tree)&&learned.contains(Pointer(tree+0x198));}
    bool member(Ptr tree,Ptr node)const{
        std::vector<Ptr> list;
        return categories.contains(tree)&&Snapshot(tree+0x1a8,list)&&std::count(list.begin(),list.end(),node)==1;
    }
    // Returns nullptr when no separate menu restriction applies.
    // Unowned previews are kept separate from whether a player may buy.
    const char* restriction(Ptr b,Ptr actor,Ptr node,bool perk,bool& visible)const{
        visible=false;
        if(!node)return "definition_unavailable";
        const bool owned=perk?selected.contains(node):learned.contains(node);
        if(owned){visible=true;return "already_owned";}
        const auto tree=Pointer(node+0x88);
        if(perk){
            visible=Potential(b,actor,node,false)==1;
            return visible?nullptr:"perk_not_visible";
        }
        if(!categories.contains(tree))return "tree_unavailable";
        const bool known=adopted.contains(tree);
        if(!known&&Potential(b,actor,tree,true)!=1)return "tree_not_visible";
        if(node==Pointer(tree+0x198)&&!member(tree,node)){visible=true;return "automatic_tree_reward";}
        const bool opener=node==Pointer(tree+0x190);
        if(!opener&&!member(tree,node))return "not_a_tree_node";
        visible=true;
        if(!known){
            if(!opener)return "tree_adoption_required";
            if(maximum<0)return "tree_capacity_unavailable";
            if(trees.size()>=static_cast<std::size_t>(maximum))return "no_open_tradition_tree";
        }
        return nullptr;
    }
    J progress(Ptr tree,bool detail)const{
        if(!categories.contains(tree))return nullptr;
        const auto start=Pointer(tree+0x190),finish=Pointer(tree+0x198);
        J r={{"adopted",adopted.contains(tree)},{"is_finished",finished(tree)},
            {"adoption_owned",learned.contains(start)},{"finisher_owned",learned.contains(finish)}};
        const auto key=engine::DefinitionKey(finish);
        if(!key.empty())r["finisher_key"]=key;
        std::vector<Ptr> list;
        if(!Snapshot(tree+0x1a8,list))return r;
        std::size_t owned{},required{};
        J missing=J::array();
        for(auto node:list){
            std::uint8_t disabled{};
            if(!Read(node+0x71,disabled))return r;
            if(node==finish||disabled)continue;
            ++required;
            if(learned.contains(node))++owned;
            else if(detail&&missing.size()<32){
                auto name=engine::DefinitionKey(node);
                if(!name.empty()&&name.size()<=256)missing.push_back(std::move(name));
            }
        }
        r["required_nodes"]=required;
        r["owned_nodes"]=owned;
        r["remaining_nodes"]=required-owned;
        if(detail){
            r["missing_keys_complete"]=missing.size()==required-owned;
            r["missing_keys"]=std::move(missing);
        }
        return r;
    }
};
// The UI resolves tradition_swap, triggered options and effects for the
// viewing country. Never submit a localized or swapped name as the DB key.
inline bool NativeText(Ptr function,Ptr target,Ptr actor,void* output)noexcept{
    __try{return reinterpret_cast<void*(*)(Ptr,void*,Ptr)>(function)(target,output,actor)==output;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// The same two guarded UI formatters serve exact reads and small, explicitly
// requested choice pages. No command construction or extra validation here.
inline void DetailText(Ptr b,Ptr actor,Ptr target,J& row){
    if(!engine::semantic_detail::Profile(b))return;
    auto value=[&](Ptr method){
        choice_message::Buffer text(b);
        return NativeText(b+method,target,actor,&text.data)?text.text():std::string{};
    };
    if(Pointer(b+0x130173b)==0x488b90ff212d90e8ULL&&Pointer(b+0x5144d0)==0x74894808245c8948ULL){
        auto text=value(0x5144d0);
        if(!text.empty())row["native_description"]=std::move(text);
    }
    if(Pointer(b+0x130183a)==0x8d4890ff213c01e8ULL&&Pointer(b+0x515440)==0x74894808245c8948ULL){
        auto text=value(0x515440);
        if(!text.empty())row["native_effects"]=std::move(text);
    }
}
inline void Label(Ptr b,Ptr actor,Ptr target,const std::string& key,J& row,bool detail,bool tree=false){
    if(tree){
        // The category UI formatter renders <key>_desc with country
        // substitutions. The heading is the localized category key.
        const auto title=engine::Localize(b,key);
        if(!title.empty())row["name"]=title;
        if(detail&&engine::semantic_detail::Profile(b)&&
           Pointer(b+0x1300c1f)==0x8b4890ff20fb1ce8ULL&&Pointer(b+0x510740)==0x54894820245c8948ULL){
            choice_message::Buffer text(b);
            if(NativeText(b+0x510740,target,actor,&text.data)){
                auto description=text.text();
                if(!description.empty()&&description!=title)row["native_description"]=std::move(description);
            }
        }
        return;
    }
    std::string label;
    if(engine::semantic_detail::Profile(b)&&
       Pointer(b+0x1301576)==0xd88b48ff212c05e8ULL&&Pointer(b+0x514180)==0x74894808245c8948ULL){
        choice_message::Buffer text(b);
        if(NativeText(b+0x514180,target,actor,&text.data))label=text.text();
    }
    if(label.empty())label=engine::Localize(b,key);
    if(!label.empty())row["name"]=std::move(label);
    if(detail)DetailText(b,actor,target,row);
}
inline J Choice(Ptr b,Ptr actor,Ptr target,const std::string& key,bool explain){
    Id kind{};
    J row={{"tradition_key",key},{"native_valid",nullptr},{"prerequisite_met",nullptr}};
    if(!target||!Read(target+0x80,kind)||kind>2)return row;
    row["action"]=kind==2?"ascension_perk":"tradition";
    const auto owned=Owned(actor,target,kind==2);
    if(owned>=0)row["owned"]=bool(owned);
    Label(b,actor,target,key,row,explain);
    const auto group=Pointer(target+0x88);
    const auto category=engine::DefinitionKey(group);
    if(!category.empty()){
        row["tree_key"]=category;
        const auto opener=Pointer(group+0x190);
        const auto opens=engine::DefinitionKey(opener);
        if(!opens.empty()){
            row["adoption_key"]=opens;
            row["is_adoption"]=opener==target;
            if(opener!=target){
                const auto met=Owned(actor,opener,false);
                if(met>=0)row["adoption_met"]=bool(met);
            }
            row["is_finisher"]=Pointer(group+0x198)==target;
        }
    }
    const auto ok=Allowed(b,actor,target);
    if(ok<0)return row;
    row["native_valid"]=bool(ok);
    const auto pre=ok?1:Prerequisite(b,actor,target);
    if(pre>=0)row["prerequisite_met"]=bool(pre);
    if(!ok&&explain){
        auto why=Rejection(b,actor,target);
        if(!why.empty())row["native_explanation"]=std::move(why);
    }
    return row;
}
inline void DescribeEligibility(J& row,const J& quote,const J& slots,bool detail){
    const bool perk=row.value("action","")=="ascension_perk";
    const bool pass=row.at("native_valid")==true;
    row["selectable"]=nullptr;
    if(!row.contains("owned"))row["reason"]="roster_unverified";
    else if(row.at("owned")==true)row["reason"]="already_owned";
    else if(row.at("native_valid").is_null())row["reason"]="native_validation_unavailable";
    else if(pass){row["selectable"]=true;return;}
    else if(row.contains("adoption_met")&&row.at("adoption_met")==false)row["reason"]="tree_adoption_required";
    else if(row.at("prerequisite_met")==false)row["reason"]="native_prerequisite_rejected";
    else if(perk&&slots.is_object()&&slots.at("open")==0)row["reason"]="no_open_ascension_slot";
    else if(!perk&&quote.is_object()&&quote.at("can_cover_price")==false){
        row["reason"]="insufficient_resources";
        if(detail)row["deficit"]=quote.at("deficit");
    }else row["reason"]="native_validation_rejected";
    if(!row.at("native_valid").is_null()||row.value("owned",false))row["selectable"]=false;
}
inline J Amounts(const J& balances,const J& prices) {
    J raw=J::object(),stored=J::object(),shortage=J::object();
    J cost=J::object(),stockpile=J::object(),deficit=J::object();
    if(!balances.is_object()||!prices.is_object())return nullptr;
    for(const auto& [key,v]:prices.items()){
        if(key.empty()||!v.is_number_integer()||!balances.contains(key)||!balances.at(key).is_number_integer())return nullptr;
        const auto price=v.get<std::int64_t>(),balance=balances.at(key).get<std::int64_t>();
        if(price<0)return nullptr;
        if(!price)continue;
        raw[key]=std::to_string(price);
        cost[key]=price/100000.0;
        stored[key]=std::to_string(balance);
        stockpile[key]=balance/100000.0;
        if(balance<price){
            if(balance<0&&price>INT64_MAX+balance)return nullptr;
            shortage[key]=std::to_string(price-balance);
            deficit[key]=(price-balance)/100000.0;
        }
    }
    if(raw.empty())return nullptr;
    return {{"available",true},{"scope","next_non_perk_tradition"},{"cost",cost},{"stockpile",stockpile},
        {"deficit",deficit},{"cost_raw",raw},{"stockpile_raw",stored},{"deficit_raw",shortage},
        {"can_cover_price",shortage.empty()},{"raw_per_unit",100000}};
}
template<class Measure>
inline J MeasurePrice(Ptr b,Ptr actor,Id country,Measure measure,bool allowFree=false) {
    J r={{"available",false},{"scope","next_non_perk_tradition"},{"can_cover_price",nullptr}};
    r["reason"]="tradition_quote_scope_or_profile_unverified";
    const auto state=Pointer(b+sdk::glob::g_CurrentGameState);
    const auto db=Pointer(b+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
    const auto defs=db?Pointer(db+sdk::rt::TGameDatabase_items):0;
    Id n{},after{},now{};
    if(!state||!defs||!authority::Actor(b,country,actor)||!Profile(b)||
       !Read(db+sdk::rt::TGameDatabase_count,n)||!n||n>4096)return r;
    const auto before=charge::Read(b,state,country);
    r["reason"]="tradition_quote_stockpile_unverified";
    if(!before.balances.is_object())return r;
    std::vector<std::int64_t> amounts(n);
    Table table{};
    table.holder=&table.storage;table.storage={amounts.data(),n,n};
    table.allocator=&table.stack;table.stack={b+0x25366a0,amounts.data(),n};
    r["reason"]="tradition_quote_native_table_unverified";
    if(!measure(b,actor,table)||table.holder!=&table.storage||table.allocator!=&table.stack||
       table.storage.data!=amounts.data()||table.storage.capacity!=n||table.storage.size!=n||
       table.stack.data!=amounts.data()||table.stack.capacity!=n||table.stack.vt!=b+0x25366a0)return r;
    J prices=J::object();
    for(Id i=0;i<n;++i){
        auto price=amounts[i];
        if(!price)continue;
        auto key=engine::DefinitionKey(Pointer(defs+8*i));
        if(price<0||key.empty()||prices.contains(key)||!before.balances.contains(key))return r;
        prices[key]=price;
    }
    if(prices.empty()&&!allowFree)return r;
    r["reason"]="tradition_quote_scope_changed";
    if(!authority::Actor(b,country,actor)||Pointer(b+sdk::glob::g_CurrentGameState)!=state||
       !Read(state+sdk::rt::CGameState_date_hours,now)||now!=before.hours||
       Pointer(b+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance)!=db||
       !Read(db+sdk::rt::TGameDatabase_count,after)||after!=n||Pointer(db+sdk::rt::TGameDatabase_items)!=defs)return r;
    if(prices.empty()&&allowFree)return {{"available",true},{"cost",J::object()},{"cost_raw",J::object()},
        {"can_cover_price",true},{"deficit",J::object()},{"deficit_raw",J::object()},{"raw_per_unit",100000}};
    auto result=Amounts(before.balances,prices);
    if(!result.is_null())return result;
    r["reason"]="tradition_quote_amounts_unverified";
    return r;
}
inline J Describe(Ptr b,Ptr actor,Id country){
    return MeasurePrice(b,actor,country,Compute,true);
}
}
