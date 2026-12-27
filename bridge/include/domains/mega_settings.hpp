#pragma once
#include "domains/diplomatic_terms.hpp"
#include <nlohmann/json.hpp>

// Read the same type-local arrays as E6D7CC (overclock modes) and CF9543
// (module candidates). A database entry alone is not a valid choice here.
namespace ai_player::mega_settings {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using J=nlohmann::json;
using engine::Pointer;
using engine::Read;
namespace mega=sdk::ent::CMegaStructure;

inline Ptr Owned(Ptr base,Id country,Id target){
    const auto object=engine::Resolve(base,sdk::db::CMegaStructure,sdk::rt::CMegaStructure_id,target);
    Id owner{};
    return object&&Read(object+mega::owner,owner)&&owner==country?object:0;
}
inline J Price(Ptr base,Ptr object,Ptr definition,bool module);
inline Ptr Option(Ptr object,bool module,std::string_view key,J* options=nullptr,Ptr base=0,J* prices=nullptr){
    const auto type=Pointer(object+mega::type);
    if(!type)return 0;
    const auto array=type+(module?0x580:0x568);
    const auto data=Pointer(array);
    Id n{};
    Ptr result{};
    if(!Read(array+12,n)||n>65536||(!data&&n))return 0;
    for(Id i=0;i<n;++i){
        const auto value=Pointer(data+sizeof(Ptr)*i);
        const auto name=engine::DefinitionKey(value);
        if(name.empty())continue;
        if(options)options->push_back(name);
        if(prices)(*prices)[name]=Price(base,object,value,module);
        if(name!=key)continue;
        if(result)return 0;
        result=value;
    }
    return result;
}
// 14189C9 (slot UI) and CF9535 use current capacity including modifiers.
// +1A4 is only the existing array length; C266DE grows it on demand.
inline std::optional<Id> Capacity(Ptr base,Ptr object) noexcept {
    if(!object||!Pointer(object+mega::type)||Pointer(base+0xEACE90)!=0x3300000178818B48ULL)return {};
    __try {
        const auto n=reinterpret_cast<int(*)(Ptr)>(base+0xEACE90)(object);
        if(n<=0)return Id{0};
        return static_cast<Id>(n);
    } __except(EXCEPTION_EXECUTE_HANDLER){return {};}
}
struct Slot { Ptr type{}; Id date{}; std::uint8_t active{}; };
inline std::optional<Slot> Get(Ptr base,Ptr object,Id index){
    Id n{};
    if(!object||!Read(object+mega::modules+12,n)||n>65536)return {};
    if(index>=n)return Slot{};
    const auto data=Pointer(object+mega::modules);
    const auto empty=Pointer(base+0x3358268);
    const auto item=data+index*0x28;
    Slot s;
    if(!data||!empty||!Read(item+0x18,s.type)||!s.type)return {};
    if(s.type==empty)return Slot{};
    if(!Read(item+0x20,s.date)||!Read(item+0x24,s.active)||s.active>1)return {};
    return s;
}
// 79685F..796886 and C26B54..C26B78 use the same quote inputs and
// caller-owned CFixedResourceTable. C26D0D reuses the module quote for
// refunds while a module is still under construction.
struct QuoteInputs { Id id,owner; Ptr modifiers,definition; };
inline bool Measure(Ptr base,bool module,QuoteInputs& inputs,diplomatic_terms::ResourceTable& table) noexcept {
    const auto fn=base+(module?0x5FBCC0:0x5F81F0);
    if(Pointer(fn)!=0x5756551024548948ULL||
       Pointer(base+0x796886)!=0x058B4CFFE61965E8ULL||Pointer(base+0xC26B78)!=0xC48348FF9D5143E8ULL)return false;
    __try {
        using Quote=void(*)(QuoteInputs*,diplomatic_terms::ResourceTable*,std::int64_t,Ptr);
        reinterpret_cast<Quote>(fn)(&inputs,&table,100000,0);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
inline J Price(Ptr base,Ptr object,Ptr definition,bool module){
    diplomatic_terms::Registry resources;
    QuoteInputs inputs{};
    if(!object||!definition||!Read(object+sdk::rt::CMegaStructure_id,inputs.id)||
       !Read(object+mega::owner,inputs.owner)||!resources.Open(base))return nullptr;
    inputs.modifiers=object+0x250;
    inputs.definition=definition;
    const auto n=resources.count;
    std::vector<std::int64_t> values(n);
    diplomatic_terms::ResourceTable table{nullptr,{values.data(),n,n},nullptr,{base+0x25366A0,values.data(),n}};
    table.holder=&table.storage;
    table.allocator=&table.stack;
    if(!Measure(base,module,inputs,table)||table.holder!=&table.storage||table.allocator!=&table.stack||
       table.storage.data!=values.data()||table.storage.size!=n||table.storage.capacity!=n)return nullptr;
    J raw=J::object();
    for(Id i=0;i<n;++i)if(values[i]){
        const auto key=resources.Name(i);
        if(key.empty()||raw.contains(key))return nullptr;
        raw[key]=std::to_string(values[i]);
    }
    return resources.Stable()?raw:J(nullptr);
}
inline void Describe(Ptr base,Ptr object,J& row){
    J modes=J::array(),modules=J::array(),modeCosts=J::object(),moduleCosts=J::object();
    Option(object,false,{},&modes,base,&modeCosts);
    Option(object,true,{},&modules,base,&moduleCosts);
    if(!modeCosts.empty())row["overclock_costs_raw"]=std::move(modeCosts);
    if(!moduleCosts.empty())row["module_costs_raw"]=std::move(moduleCosts);
    if(!modes.empty()){
        row["overclock_options"]=std::move(modes);
        const auto current=engine::DefinitionKey(Pointer(object+mega::overclock_type));
        row["overclock_key"]=current.empty()?J(nullptr):J(current);
    }
    Id n{};
    if(!Read(object+mega::modules+12,n)||n>65536||(modules.empty()&&!n))return;
    row["module_options"]=std::move(modules);
    const auto capacity=Capacity(base,object);
    row["module_capacity"]=capacity?J(*capacity):J(nullptr);
    J rows=J::array();
    for(Id i=0;i<n;++i){
        const auto slot=Get(base,object,i);
        if(!slot){rows=nullptr;break;}
        if(slot->type)rows.push_back({{"slot_index",i},{"module_key",engine::DefinitionKey(slot->type)},
            {"start_date_hours",slot->date},{"active",slot->active!=0}});
    }
    row["modules"]=std::move(rows);
}
} // namespace ai_player::mega_settings
