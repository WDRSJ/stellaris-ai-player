#pragma once
#include "sdk/access.hpp"
#include "domains/diplomatic_limits.hpp"
#include <nlohmann/json.hpp>
#include <array>
#include <set>
#include <string_view>
#include <vector>
#include <charconv>

// Shared by the proposal editor, the participant's inbox/active-deal views and
// the native response witness. All callers supply an already authorised pair.
namespace ai_player::diplomatic_terms {
using Id=std::uint32_t;
using Ptr=std::uintptr_t;
using J=nlohmann::json;
using engine::InvalidId;
using engine::Read;
using engine::Pointer;
namespace side=sdk::ent::CTradeDealSide;
namespace deal=sdk::ent::CTradeDeal;
namespace rt=sdk::rt;
inline constexpr std::string_view TradeKey="action_offer_trade_deal";
inline constexpr Ptr TradeTable=0x25AA7D0;
inline constexpr Ptr TradeObject=0x2528D00;
inline constexpr Ptr TradeSide=0x257FEC0;
inline constexpr Ptr TradeMinimum=0x335AAF0,TradeMaximum=0x335AAEC;
inline constexpr Id TradeToken=0x3081;
inline constexpr std::string_view CancelKey="action_cancel_trade_deal";
inline constexpr Id CancelToken=0x3097;
inline constexpr Ptr CancelTable=0x25A68E0;
inline constexpr std::int64_t Scale=100000;
inline constexpr Id MaxSlots=4096;
inline constexpr Id MaxItems=256;
inline bool NegotiatedValue(const J& value,std::int64_t& raw) {
    if(!value.is_string())return false;
    const auto& s=value.get_ref<const std::string&>();
    if(s.empty()||s.size()>19||s.front()<'0'||s.front()>'9'||(s.size()>1&&s.front()=='0'))return false;
    const auto end=s.data()+s.size();
    const auto result=std::from_chars(s.data(),end,raw);
    return result.ec==std::errc{}&&result.ptr==end&&raw>=0;
}
inline constexpr const char* AccessKeys[]{"military","civilian","construction","fleets","military_station_access","cloaked"};
inline constexpr struct RefField {const char* name;Ptr offset;} ReferenceFields[]{
    {"system_ids",side::system},{"leader_ids",side::leaders},{"fleet_ids",side::fleets},
    {"join_war_ids",side::join_war},{"leave_war_ids",side::leave_war}};
inline constexpr struct KeyField {const char* name;Ptr offset,registry;} DefinitionFields[]{
    {"specimen_keys",0x58,sdk::glob::TGameDatabase_CSpecimenDatabase_pInstance},
    {"action_keys",0xA0,sdk::glob::TGameDatabase_CTradableActionDatabase_pInstance}};

template<class T> inline bool Is(Ptr addr,T expected) noexcept {
    T actual{};
    return Read(addr,actual)&&actual==expected;
}
inline bool Key(const std::string& value) {
    return !value.empty()&&value.size()<=256&&value.find('\0')==std::string::npos&&engine::IsUtf8(value);
}
inline bool Profile(Ptr b) noexcept {
    return b&&Pointer(b+TradeTable+16)==b+0xAED0C0&&Pointer(b+TradeTable+0x58)==b+0xAEDA90&&
        Pointer(b+TradeTable+0x50)==b+0xAED620&&Pointer(b+TradeTable+0x48)==b+0xAED970&&
        Pointer(b+TradeObject+16)==b+0x701CA0&&Pointer(b+TradeSide+16)==b+0x6FB850&&
        Pointer(b+0x1642255)==0x8389000002498389ULL&&Pointer(b+0x1642113)==0x694801D189D30563ULL&&
        Pointer(b+0x17C2E00)==0x83485710245C8948ULL;
}
inline bool Limits(Ptr b,Id& low,Id& high) noexcept {
    // 413BB0/413BD0 bind the loaded, modded defines. 1642112..1642155
    // supplies them to the trade editor's one-year slider.
    return Profile(b)&&Read(b+TradeMinimum,low)&&Read(b+TradeMaximum,high)&&low>0&&
        low<=high&&high<=0x7FFFFFFFu/8640u;
}
inline bool Endpoints(Ptr at,Id who,Id other) noexcept {
    return at&&who!=other&&who!=InvalidId&&other!=InvalidId&&
        Is(at+side::country,who)&&Is(at+side::recipient,other);
}
inline Ptr Giving(Ptr obj,Id who,Id other) noexcept {
    if(!obj)return 0;
    auto a=obj+deal::first,b=obj+deal::second;
    if(Endpoints(a,who,other)&&Endpoints(b,other,who))return a;
    if(Endpoints(b,who,other)&&Endpoints(a,other,who))return b;
    return 0;
}

inline bool CancelProfile(Ptr b)noexcept {
    const auto v=b+CancelTable;
    return Profile(b)&&Pointer(v+0x10)==b+0xAEE5A0&&Pointer(v+0x38)==b+0xA4F460&&
        Pointer(v+0x48)==b+0xAEE780&&Pointer(v+0x50)==b+0xAEE610&&Pointer(v+0x58)==b+0xA52000&&
        Pointer(v+0x148)==b+0xAEE540&&Pointer(b+0xAD1A40)==0x7C894808245C8948ULL&&
        Pointer(b+0xAD1DDA)==0xE9FFFFFFFF5047C7ULL&&Pointer(b+0xA4F460)==0x83485708245C8948ULL&&
        Pointer(b+0xAEE586)==0xCB8B48FFC13A45E8ULL&&Pointer(b+0x7020BA)==0x48010000024883C6ULL;
}
// 80F120 searches 16-byte records by their full CTradeDeal ref at +8.
// 701FD0 -> 80F340 unlinks both countries before setting the killed bit.
inline bool Listed(Ptr b,Id who,Id ref,bool expected=true)noexcept {
    Ptr data{};Id count{},hits{};
    const auto owner=engine::Resolve(b,sdk::db::CCountry,rt::CCountry_id,who);
    if(!owner||!Read(owner+0x2BF8,data)||!Read(owner+0x2C04,count)||count>65536||(!data&&count))return false;
    for(Id i=0;i<count;++i) {
        Id value{};
        if(!Read(data+16*i+8,value))return false;
        if(value==ref)++hits;
    }
    return hits==Id(expected)&&Is(owner+0x2BF8,data)&&Is(owner+0x2C04,count);
}
inline Ptr Deal(Ptr b,Id actor,Id target,Id ref,bool closed=false)noexcept {
    if(ref==InvalidId||!CancelProfile(b))return 0;
    const auto at=engine::Resolve(b,sdk::db::CTradeDeal,rt::CTradeDeal_id,ref);
    return at&&Pointer(at)==b+TradeObject&&Giving(at,actor,target)&&
        Listed(b,actor,ref,!closed)&&Listed(b,target,ref,!closed)&&Is(at+deal::killed,std::uint8_t(closed))&&
        engine::Resolve(b,sdk::db::CTradeDeal,rt::CTradeDeal_id,ref)==at?at:0;
}
inline bool Cancellation(Ptr b,Ptr object,Id actor,Id target,Id ref)noexcept {
    const auto type=Pointer(object+0x40);
    return object&&type&&ref!=InvalidId&&CancelProfile(b)&&Pointer(object)==b+CancelTable&&
        Is(type+0x88,CancelToken)&&Is(object+sdk::ent::CDiplomaticAction::actor,actor)&&
        Is(object+sdk::ent::CDiplomaticAction::recipient,target)&&Is(object+0x50,ref);
}

struct ResourceTable {
    struct Storage { std::int64_t* data; Id capacity,size; };
    struct Allocator { Ptr vtable; std::int64_t* data; Id size; };
    Storage* holder;
    Storage storage;
    Allocator* allocator;
    Allocator stack;
};
static_assert(offsetof(ResourceTable,storage)==8 && offsetof(ResourceTable,allocator)==0x18 &&
    offsetof(ResourceTable,stack)==0x20);
inline bool VisibleBalances(Ptr b,Ptr party,ResourceTable& table) noexcept {
    // 172644C..1726478: trade panel uses the giving empire's economic
    // module. The menu exports only flags. Settlement discards all values after comparison.
    __try {
        const auto module=Pointer(party+0x2F40),vt=Pointer(module);
        const auto exists=Pointer(vt+0x88),fill=Pointer(vt+0x98);
        if(!module||vt<b+0x2400000||vt>=b+0x3000000||
           exists<b+0x1000||exists>=b+0x23FD000||fill<b+0x1000||fill>=b+0x23FD000||
           !reinterpret_cast<bool(*)(Ptr)>(exists)(module))return false;
        reinterpret_cast<void(*)(Ptr,ResourceTable*,Ptr)>(fill)(module,&table,0);
        return Pointer(party+0x2F40)==module&&Pointer(module)==vt;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}
inline bool BalanceMask(Ptr b,Ptr who,std::vector<std::int64_t>& values,Id count) {
    values.assign(count,0);
    ResourceTable t{nullptr,{values.data(),count,count},nullptr,{b+0x25366A0,values.data(),count}};
    t.holder=&t.storage;t.allocator=&t.stack;
    return VisibleBalances(b,who,t)&&t.holder==&t.storage&&t.allocator==&t.stack&&
        t.storage.data==values.data()&&t.storage.capacity==count&&t.storage.size==count;
}
struct Registry {
    Ptr base{},slot{},db{},items{};
    Id count{};
    bool Open(Ptr b,Ptr rva=sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance) noexcept {
        base=b;slot=b+rva;db=Pointer(slot);
        return db&&Read(db+rt::TGameDatabase_count,count)&&count&&count<=MaxSlots&&
            Read(db+rt::TGameDatabase_items,items)&&items;
    }
    Ptr At(Id index) const noexcept {
        return index<count?Pointer(items+sizeof(Ptr)*index):0;
    }
    bool Stable() const noexcept {
        return db&&Pointer(slot)==db&&Is(db+rt::TGameDatabase_count,count)&&
            Pointer(db+rt::TGameDatabase_items)==items;
    }
    std::string Name(Id index) const {
        const auto def=At(index);
        if(!def||!Is(def+8,index))return {};
        auto key=engine::DefinitionKey(def);
        if(!Key(key)||At(index)!=def)return {};
        return key;
    }
    Ptr Resolve(std::string_view requested,Id& index) const {
        Ptr found{};
        for(Id i=0;i<count;++i) {
            const auto def=At(i);
            if(!def)return 0;
            if(engine::DefinitionKey(def)!=requested)continue;
            if(found||!Is(def+8,i)||def!=At(i))return 0;
            found=def;index=i;
        }
        return Stable()?found:0;
    }
};

template<typename T> inline bool Array(Ptr slot,Id max,std::vector<T>& out) {
    Ptr data{};Id count{};
    if(!Read(slot+rt::CPdxArray_data,data)||!Read(slot+rt::CPdxArray_count,count)||
       count>max||(count&&!data))return false;
    out.resize(count);
    return (!count||engine::Copy(out.data(),data,count*sizeof(T)))&&
        Is(slot+rt::CPdxArray_data,data)&&Is(slot+rt::CPdxArray_count,count);
}
// 1729D61 obtains the tradable inventory from the in-game archive module.
// 172B5F6 checks the other archive for duplicates, then 172D273..172D28D
// disables duplicate items and definitions without the tradable flag.
inline bool SpecimenProfile(Ptr b) noexcept {
    return Profile(b)&&Pointer(b+0x1729D61)==0x01BE90FF15233AE8ULL&&
        Pointer(b+0x1729D79)==0x108B48FF0EDF82E8ULL&&Pointer(b+0x87C0A0)==0x4C89481024548948ULL&&
        Pointer(b+0x87C185)==0x81840FC0843850FFULL&&Pointer(b+0x87C190)==0x145F6348086B8B48ULL&&
        Pointer(b+0x87C3B5)==0x81840FC0843850FFULL&&Pointer(b+0x817D00)==0x8B4820EC83485340ULL&&
        Pointer(b+0x817D1D)==0x4802B386FC058B48ULL&&Pointer(b+0x817D2C)==0x4800002F78838B48ULL&&
        Pointer(b+0x87B1A0)==0x6C894808245C8948ULL&&Pointer(b+0x6FCCE6)==0x0FC0840017E4B5E8ULL&&
        Pointer(b+0x172B5F6)==0xB60F44FF14FBA5E8ULL&&Pointer(b+0x172D281)==0x74010000022880F6ULL&&
        Pointer(b+0x87C0CB)==0x4801C6C1F6058D48ULL&&Pointer(b+0x24E82C8+0x10)==b+0x16B5D0;
}
inline Ptr Archive(Ptr b,Ptr who)noexcept {
    const auto module=Pointer(who+0x2F78),table=Pointer(module),check=Pointer(table+0x88);
    if(!who||!module||table<b+0x2400000||table>=b+0x3000000||check<b+0x1000||check>=b+0x23FD000||
       !SpecimenProfile(b))return 0;
    __try {
        const auto active=reinterpret_cast<Ptr(*)(Ptr)>(b+0x817D00)(who);
        return active==module&&Pointer(who+0x2F78)==module&&Pointer(module)==table?module:0;
    } __except(EXCEPTION_EXECUTE_HANDLER){return 0;}
}
inline bool HoldsSpecimen(Ptr b,Ptr archive,Ptr type,bool& held)noexcept {
    if(!archive||!type||!SpecimenProfile(b))return false;
    __try {
        held=reinterpret_cast<bool(*)(Ptr,Ptr)>(b+0x87B1A0)(archive,type);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// 6FB850..6FBE42: specimens and tradable actions are definition pointers,
// unlike the five arrays of 32-bit references. 5DB770/1D72A18 reads key+20.
// 6FBE68 maps the six border_access bytes to distinct law tokens.
inline bool Extras(Ptr b,Ptr at,J& row,bool sparse) {
    bool ok=true;
    for(const auto& field:DefinitionFields) {
        std::vector<Ptr> pointers;
        J names=J::array();
        bool complete=Array(at+field.offset,MaxItems,pointers);
        if(complete&&!pointers.empty()) {
            Registry db;
            complete=db.Open(b,field.registry);
            for(Ptr def:pointers) {
                Id i{};
                if(!complete||!def||!Read(def+8,i)||db.At(i)!=def) {complete=false;break;}
                auto name=db.Name(i);
                if(name.empty()){complete=false;break;}
                names.push_back(std::move(name));
            }
            complete=complete&&db.Stable();
        }
        if(!complete){row[field.name]=nullptr;ok=false;}
        else if(!sparse||!names.empty())row[field.name]=std::move(names);
    }
    J access=J::array();
    for(Id i=0;i<std::size(AccessKeys);++i) {
        std::uint8_t value{};
        if(!Read(at+0xB8+i,value)||value>1){ok=false;access=nullptr;break;}
        if(value)access.push_back(AccessKeys[i]);
    }
    if(!sparse||access.is_null()||!access.empty())row["border_access"]=std::move(access);
    std::int32_t loyalty{};std::int64_t value{};
    if(!Read(at+side::loyalty_change,loyalty)){row["loyalty_change"]=nullptr;ok=false;}
    else if(!sparse||loyalty)row["loyalty_change"]=loyalty;
    if(!Read(at+0x110,value)){row["action_value_raw"]=nullptr;ok=false;}
    else if(!sparse||value)row["action_value_raw"]=std::to_string(value);
    // reserve is mutable escrow, reset at AEDCF8, not a negotiated clause.
    if(!sparse) {
        std::uint8_t reserved{};
        if(Read(at+side::reserve,reserved)&&reserved<=1)row["resources_reserved"]=reserved!=0;
        else {row["resources_reserved"]=nullptr;ok=false;}
    }
    return ok;
}
inline bool ResourceStorage(Ptr slot,Id size,Ptr& data) noexcept {
    Id capacity{};
    // The first pointer selects storage. A fresh 17C2E00 table always owns
    // its inline header. Never edit aliased or undersized resource vectors.
    return size&&size<=MaxSlots&&Pointer(slot)==slot+rt::CPdxArray_data&&
        Read(slot+rt::CPdxArray_data,data)&&data&&Is(slot+rt::CPdxArray_count,size)&&
        Read(slot+0x10,capacity)&&size<=capacity;
}
inline bool Side(Ptr b,Ptr at,Id from,Id to,const Registry& resources,J& out) {
    if(!Endpoints(at,from,to)||!Extras(b,at,out,true))return false;
    for(const auto& field:ReferenceFields) {
        std::vector<Id> refs;
        if(!Array(at+field.offset,MaxItems,refs))return false;
        for(auto id:refs)if(id==InvalidId)return false;
        if(!refs.empty())out[field.name]=std::move(refs);
    }
    for(const auto [field,key]:{std::pair{side::sensor_charts,"sensor_charts"},std::pair{side::sensor_link,"sensor_link"}}) {
        std::uint8_t flag{};
        if(!Read(at+field,flag)||flag>1)return false;
        if(flag)out[key]=true;
    }
    for(const auto [field,key]:{std::pair{side::resources,"resources"},std::pair{side::monthly_resources,"monthly_resources"}}) {
        std::vector<std::int64_t> slots;
        if(Pointer(at+field)!=at+field+rt::CPdxArray_data||
           !Array(at+field,MaxSlots,slots)||slots.size()!=resources.count)return false;
        J amounts=J::object();
        for(Id i=0;i<slots.size();++i)if(slots[i]) {
            auto name=resources.Name(i);
            if(name.empty()||amounts.contains(name))return false;
            if(slots[i]%Scale==0)amounts[name]=slots[i]/Scale;
            else amounts[name]=J{{"raw_value",std::to_string(slots[i])},{"denominator",Scale}};
        }
        if(!amounts.empty())out[key]=std::move(amounts);
    }
    return Endpoints(at,from,to)&&resources.Stable();
}
inline bool Contract(Ptr b,Ptr object,Id actor,Id target,J& out) {
    const auto first=Giving(object,actor,target),second=Giving(object,target,actor);
    Id years{};
    Registry resources;
    if(!first||!second||!Read(object+deal::length,years)||years>0x7FFFFFFFu||
       !resources.Open(b))return false;
    J give=J::object(),receive=J::object();
    if(!Side(b,first,actor,target,resources,give)||!Side(b,second,target,actor,resources,receive)||
       (give.empty()&&receive.empty())||!Is(object+deal::length,years)||
       Giving(object,actor,target)!=first)return false;
    out=J{{"duration_years",years}};
    if(!give.empty())out["give"]=std::move(give);
    if(!receive.empty())out["receive"]=std::move(receive);
    return true;
}
inline bool Offer(Ptr b,Ptr action,Id actor,Id target,J& out) {
    Id replace{};
    const auto at=action+sdk::ent::CAbstractTradeDealAction::trade_deal;
    if(!action||!Profile(b)||Pointer(action)!=b+TradeTable||
       (Pointer(at)!=b+TradeObject&&Pointer(at)!=b+0x252D2A0)||
       !Is(action+0x20,actor)||!Is(action+0x24,target)||
       !Is(at+deal::killed,std::uint8_t{})||
       !Read(action+sdk::ent::CAbstractTradeDealAction::replace,replace)||
       !Contract(b,at,actor,target,out))return false;
    if(replace!=InvalidId)out["replace_deal_id"]=replace;
    return Is(action+sdk::ent::CAbstractTradeDealAction::replace,replace)&&Pointer(action)==b+TradeTable;
}
inline bool Equivalent(const J& request,const J& native) {
    if(!request.is_object()||!native.is_object())return false;
    auto normalized=request;
    for(auto k:{"give","receive"})if(normalized.contains(k)&&normalized[k].is_object()) {
        auto& party=normalized[k];
        if(party.contains("sensor_link")&&party.at("sensor_link")==false)party.erase("sensor_link");
        if(party.contains("action_value_raw")&&party.at("action_value_raw")=="0")party.erase("action_value_raw");
        if(party.empty())normalized.erase(k);
    }
    return normalized==native;
}
// The recipient can negotiate by quoting a new offer in its own perspective.
// A pending proposal id does not identify an active deal to replace. Do not
// discard unfamiliar clauses or implicitly decline the original proposal.
inline J CounterDraft(const J& offer,Id proposer) {
    if(!offer.is_object()||!offer.contains("duration_years")||proposer==InvalidId)return nullptr;
    J draft={{"duration_years",offer.at("duration_years")}};
    if(offer.contains("replace_deal_id"))draft["replace_deal_id"]=offer.at("replace_deal_id");
    for(auto source:{"give","receive"}) {
        if(!offer.contains(source))continue;
        const auto& party=offer.at(source);
        if(!party.is_object())return nullptr;
        for(const auto& [field,value]:party.items()) {
            if(field=="resources"||field=="monthly_resources") {
                if(!value.is_object()||value.empty())return nullptr;
                for(const auto& [resource,amount]:value.items())
                    if(!Key(resource)||!amount.is_number_integer()||amount<=0||amount>0x7FFFFFFFu)return nullptr;
            } else if(field=="sensor_link") {
                if(value!=true||offer.at("duration_years")==0)return nullptr;
            } else if(field=="loyalty_change") {
                if(!value.is_number_integer()||value<=0||value>0x7FFFFFFFu)return nullptr;
            } else if(field=="action_keys"||field=="specimen_keys") {
                if(!value.is_array()||value.empty()||value.size()>MaxItems)return nullptr;
                std::set<std::string> seen;
                for(const auto& item:value) {
                    if(!item.is_string()||!Key(item.get_ref<const std::string&>())||
                       !seen.insert(item.get_ref<const std::string&>()).second)return nullptr;
                }
            } else if(field=="action_value_raw") {
                std::int64_t raw{};
                if(!party.contains("action_keys")||!NegotiatedValue(value,raw))return nullptr;
            } else if(field=="system_ids"||field=="leader_ids"||field=="fleet_ids") {
                if(!value.is_array()||value.empty()||value.size()>MaxItems)return nullptr;
                if(field=="fleet_ids"&&offer.at("duration_years")==0)return nullptr;
                std::set<Id> seen;
                for(const auto& id:value)
                    if(!id.is_number_integer()||id<0||id>=InvalidId||!seen.insert(id.get<Id>()).second)return nullptr;
            } else return nullptr;
        }
        draft[std::string_view(source)=="give"?"receive":"give"]=party;
    }
    return {{"target_country_id",proposer},{"action",TradeKey},{"trade",std::move(draft)}};
}
} // namespace ai_player::diplomatic_terms
