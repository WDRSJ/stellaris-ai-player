#pragma once
#include "domains/diplomatic_terms.hpp"
#include <map>
#include <algorithm>

namespace ai_player::diplomatic_federation {
namespace dt=diplomatic_terms;
namespace country=sdk::ent::CCountry;
namespace fed=sdk::ent::CFederation;
namespace prog=sdk::ent::CFederationProgression;
namespace glob=sdk::glob;
namespace rt=sdk::rt;
using dt::Id;
using dt::Ptr;
using dt::J;
using dt::InvalidId;
using dt::Read;
using dt::Pointer;
inline constexpr std::string_view LawKey="action_vote_for_federation_law";
inline constexpr Ptr LawTable=0x25AB050;
inline constexpr Id LawToken=0x4135;
inline constexpr std::string_view TypeKey="action_vote_for_federation_type";
inline constexpr std::string_view InviteKey="action_invite_to_federation";
inline constexpr Ptr TypeTable=0x25AAEA8,InviteTable=0x25AB1F8;
inline constexpr Id TypeToken=0x4136,InviteToken=0x2EBE;
inline constexpr std::string_view Action(Id token) noexcept {
    return token==TypeToken?TypeKey:token==InviteToken?InviteKey:std::string_view{};
}
inline constexpr Ptr Table(std::string_view key) noexcept {
    return key==TypeKey?TypeTable:key==InviteKey?InviteTable:0;
}
inline constexpr Ptr TypeOffset(std::string_view key) noexcept {return key==TypeKey?0x50:0xB0;}

inline bool Profile(Ptr b) noexcept {
    return b&&Pointer(b+LawTable+0x10)==b+0xADC730&&Pointer(b+LawTable+0x58)==b+0xADD300&&
        Pointer(b+LawTable+0x48)==b+0xADCE40&&Pointer(b+LawTable+0x148)==b+0xADCBD0&&
        Pointer(b+0x16CA71E)==0x74C084FF412BDDE8ULL&&Pointer(b+0x16CA738)==0x74C084FF39D043E8ULL&&
        Pointer(b+0xA67780)==0x83485618245C8948ULL&&Pointer(b+0xB3AF60)==0x1D78C08508436348ULL&&
        Pointer(b+0x5BB189)==0x4900000370918B48ULL&&Pointer(b+0x713CB0)==0x918B4C08245C8948ULL;
}
inline bool LawFactoryProfile(Ptr b) noexcept {
    // 00_actions defines the law vote as is_listed=no. Unlike a contacts
    // action, the federation view creates 4135 directly (16CA6D3/16CAC02).
    return Profile(b)&&Pointer(b+0xAD1A40)==0x7C894808245C8948ULL&&
        Pointer(b+0xAD24B5)==0xC88B4800004135BAULL&&Pointer(b+0xAD24C2)==0x4801AD8B87058D48ULL&&
        Pointer(b+0x16CA6E1)==0x4800EE0968058D48ULL&&Pointer(b+LawTable+0x38)==b+0xA4F460&&
        Pointer(b+0xA4F460)==0x83485708245C8948ULL&&Pointer(b+LawTable+0xA8)==b+0xA4FDE0&&
        Pointer(b+LawTable+0xB0)==b+0xA4FE00;
}
// Founding and inviting use the same modal action. A vote to change type
// has a separate unlisted factory and a different field order.
inline bool TypeProfile(Ptr b,std::string_view key) noexcept {
    if(!Table(key)||!Profile(b)||Pointer(b+sdk::fn::CString_Assign)!=0x6C894810245C8948ULL||
       Pointer(b+0x5B995D)!=0x74C084FFFFF1FEE8ULL||Pointer(b+0x5B9972)!=0x75C084FFFFF439E8ULL||
       Pointer(b+0x5B8B60)!=0x74894810245C8948ULL||Pointer(b+0x5B8DB0)!=0x74894810245C8948ULL)return false;
    const auto vt=b+Table(key);
    if(Pointer(vt+0x38)!=b+0xA4F460||Pointer(vt+0xA8)!=b+0xA4FDE0||Pointer(vt+0xB0)!=b+0xA4FE00)return false;
    if(key==TypeKey)return LawFactoryProfile(b)&&Pointer(vt+0x10)==b+0xADD700&&
        Pointer(vt+0x48)==b+0xADDBA0&&Pointer(vt+0x58)==b+0xADDE90&&Pointer(vt+0x148)==b+0xADDA80&&
        Pointer(b+0xAD24EA)==0xC88B4800004136BAULL&&Pointer(b+0xAD24F8)==0x4801AD89A9058D48ULL&&
        Pointer(b+0x16CF6F1)==0x4400000098808B49ULL&&Pointer(b+0x16CF738)==0x4400000098808B49ULL&&
        Pointer(b+0x16CF852)==0x8348C78B48244789ULL&&Pointer(b+0x16D35FD)==0x4800ED78A4058D48ULL&&
        Pointer(b+0x16D360B)==0x584F8D4850478948ULL&&Pointer(b+0xADDB0D)==0x808B8B4850578B48ULL&&
        Pointer(b+0xADDB27)==0x244C8D4858578D48ULL;
    return Pointer(vt+0x10)==b+0xAD9D20&&Pointer(vt+0x48)==b+0xAD8DA0&&
        Pointer(vt+0x58)==b+0xAD9AB0&&Pointer(vt+0x148)==b+0xAD82A0&&
        Pointer(b+0xAD1C73)==0x8B4890000063C8E8ULL&&Pointer(b+0xAD8070)==0x4801AD3181058D48ULL&&
        Pointer(b+0xAD80CD)==0x48000000B0838948ULL&&Pointer(b+0xAD8687)==0x48000000B0958B49ULL&&
        Pointer(b+0xAD8758)==0x244C8D4858558D49ULL&&Pointer(b+0xAD9B68)==0x48000000B08E8B48ULL;
}
inline bool Name(const std::string& s) {
    return !s.empty()&&s.size()<=128&&engine::IsUtf8(s)&&s.find_first_not_of(' ')!=std::string::npos&&
        std::none_of(s.begin(),s.end(),[](unsigned char c){return c<32||c==127;});
}
inline bool TypeName(const std::string& s) {
    return dt::Key(s)&&s.size()<=128&&std::all_of(s.begin(),s.end(),[](unsigned char ch){
        return ch>32&&ch<127;
    });
}
inline bool Fields(const J& terms) {
    return terms.is_object()&&terms.size()==2&&terms.contains("type_key")&&terms.at("type_key").is_string()&&
        TypeName(terms.at("type_key").get_ref<const std::string&>())&&terms.contains("name")&&
        terms.at("name").is_string()&&Name(terms.at("name").get_ref<const std::string&>());
}
inline bool Literal(Ptr name,const std::string& text) {
    namespace n=sdk::ent::CPersistentName;
    return name&&dt::Is(name+n::literal,std::uint8_t{1})&&dt::Is(name+n::variables,Id{})&&
        engine::String(name+n::key)==text;
}
inline bool EmptyName(Ptr address) noexcept {
    namespace n=sdk::ent::CPersistentName;
    engine::PdxString value{};
    return address&&dt::Is(address+n::literal,std::uint8_t{})&&dt::Is(address+n::variables,Id{})&&
        Read(address+n::key,value)&&!value.size;
}
// The decoder accepts empty names only for invitations by existing members.
// UI-generated names have their own rendered form and are never replayed
// as a literal in a paired order.
inline bool Offer(Ptr b,Ptr object,Id actor,Id recipient,std::string_view key,J& terms,bool generated=false) {
    namespace a=sdk::ent::CDiplomaticAction;
    const auto definition=Pointer(object+0x40),type=Pointer(object+TypeOffset(key));
    dt::Registry db;Id index{};std::uint8_t afterRequest{};
    if(!object||!TypeProfile(b,key)||Pointer(object)!=b+Table(key)||actor==recipient||
       !dt::Is(object+a::actor,actor)||!dt::Is(object+a::recipient,recipient)||!definition||
       !dt::Is(definition+0x88,key==TypeKey?TypeToken:InviteToken)||engine::DefinitionKey(definition)!=key||
       (key==InviteKey&&(!Read(object+0x50,afterRequest)||afterRequest>1||(afterRequest&&!generated)))||
       !type||!db.Open(b,glob::TGameDatabase_CFederationTypeDatabase_pInstance)||
       !Read(type+8,index)||db.At(index)!=type)return false;
    const auto name=object+0x58;
    if(EmptyName(name)) {
        if(key!=InviteKey)return false;
        terms=J::object();
    } else {
        auto kind=db.Name(index);
        if(!TypeName(kind))return false;
        auto text=engine::String(name+sdk::ent::CPersistentName::key);
        const bool literal=Name(text)&&Literal(name,text);
        if(!literal&&(!generated||!Name(text=engine::PersistentName(b,name))))return false;
        terms={{"type_key",std::move(kind)},{"name",std::move(text)}};
        if(!literal)terms["name_rendered"]=true;
    }
    // ADAD10 marks an invitation that follows a native ask-to-join.
    // Preserve that distinction in the inbox but never set it on an order.
    if(afterRequest)terms["post_ask"]=true;
    return db.Stable()&&Pointer(object+TypeOffset(key))==type&&
        (key!=InviteKey||dt::Is(object+0x50,afterRequest));
}
struct Membership {
    Ptr base{},actor{},object{},progression{},president{};
    Id id=InvalidId,leader=InvalidId,member=InvalidId;
    bool Stable() const noexcept {
        return object&&actor&&president&&dt::Is(actor+country::federation,id)&&dt::Is(actor+rt::CCountry_id,member)&&
            dt::Is(president+country::federation,id)&&dt::Is(president+rt::CCountry_id,leader)&&
            engine::Resolve(base,sdk::db::CFederation,rt::CFederation_id,id)==object&&
            Pointer(object+fed::federation_progression)==progression&&dt::Is(object+fed::leader,leader);
    }
    bool Open(Ptr b,Ptr owner,Id who) {
        base=b;actor=owner;member=who;
        if(!Profile(b)||!actor||!Read(actor+country::federation,id)||id==InvalidId)return false;
        object=engine::Resolve(b,sdk::db::CFederation,rt::CFederation_id,id);
        if(!object||!Read(object+fed::leader,leader)||leader==InvalidId)return false;
        president=engine::Resolve(b,sdk::db::CCountry,rt::CCountry_id,leader);
        progression=Pointer(object+fed::federation_progression);
        std::vector<Id> members;
        return president&&progression&&Pointer(Pointer(progression)+8)==b+0xB3AE40&&
            dt::Array(object+fed::members,4096,members)&&std::count(members.begin(),members.end(),who)==1&&
            std::count(members.begin(),members.end(),leader)==1&&Stable();
    }
    Id TypeTarget()const {
        // 16CF670 uses members[0], or members[1] if the proposer is first.
        std::vector<Id> ids;
        if(!dt::Array(object+fed::members,4096,ids)||ids.size()<2||!Stable())return InvalidId;
        const auto other=ids[ids[0]==member?1:0];
        const auto countryPtr=engine::Resolve(base,sdk::db::CCountry,rt::CCountry_id,other);
        return countryPtr&&other!=member&&std::count(ids.begin(),ids.end(),other)==1&&
            dt::Is(countryPtr+country::federation,id)?other:InvalidId;
    }
    bool VotePermission(Ptr world,bool& permitted) const noexcept {
        // 16CA71E..16CA73F checks the action and, separately, whether the
        // member is allowed to vote under the current subject agreement.
        __try {
            const auto manager=Pointer(world+0x750);
            if(!manager||!Stable())return false;
            permitted=reinterpret_cast<bool(*)(Ptr,Ptr)>(base+0xA67780)(manager+0x9C0,actor);
            return Pointer(world+0x750)==manager&&Stable();
        } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
    }
};
inline bool AppliedType(const Membership& member,const J& terms) {
    if(!terms.is_object()||!terms.contains("type_key")||!terms.contains("name"))return false;
    const auto current=Pointer(member.progression+prog::federation_type);
    dt::Registry db;
    Id index{};
    if(!current||!db.Open(member.base,glob::TGameDatabase_CFederationTypeDatabase_pInstance)||
       !Read(current+8,index)||db.At(index)!=current||terms.at("type_key")!=std::string(db.Name(index)))return false;
    const auto name=member.object+fed::name;
    const auto& expected=terms.at("name").get_ref<const std::string&>();
    return (terms.value("name_rendered",false)?engine::PersistentName(member.base,name)==expected:Literal(name,expected))&&
        Pointer(member.progression+prog::federation_type)==current&&db.Stable()&&member.Stable();
}
struct Laws {
    dt::Registry definitions,categories;
    std::map<Id,Ptr> current;
    bool Identity(Ptr law,Id& category) const noexcept {
        Id index{};Ptr group{};
        return law&&Read(law+8,index)&&definitions.At(index)==law&&Read(law+0x370,group)&&group&&
            Read(group+8,category)&&categories.At(category)==group&&dt::Is(group+0x71,std::uint8_t{});
    }
    bool Open(const Membership& m) {
        if(!definitions.Open(m.base,glob::TGameDatabase_CFederationLawDatabase_pInstance)||
           !categories.Open(m.base,glob::TGameDatabase_CFederationLawCategoryDatabase_pInstance))return false;
        // B3AEFC/B3AF60/B3B084 and 713CBF: category -> law is a sparse
        // 24-byte native table. The extra nonempty end sentinel is excluded.
        Id size{},mask{};Ptr buckets{};std::uint8_t tail{};
        const auto p=m.progression;
        if(!Read(p+0x2F0,size)||size>categories.count||!Read(p+0x2E8,buckets)||
           !Read(p+0x2F4,mask)||!Read(p+0x2F8,tail)||!buckets||mask>65535||size>mask+1u+tail)return false;
        current.clear();
        for(Id i=0;i<mask+1u+tail;++i) {
            const auto slot=buckets+24*i;
            std::uint8_t occupied{};
            if(!Read(slot+4,occupied))return false;
            if(!occupied)continue;
            Id category{},verified{};Ptr law{};
            if(!Read(slot+8,category)||!Read(slot+16,law)||!Identity(law,verified)||category!=verified||
               !current.emplace(category,law).second)return false;
        }
        return current.size()==size&&dt::Is(p+0x2E8,buckets)&&dt::Is(p+0x2F0,size)&&
            dt::Is(p+0x2F4,mask)&&dt::Is(p+0x2F8,tail)&&definitions.Stable()&&categories.Stable()&&m.Stable();
    }
    Ptr Selected(Id category) const noexcept {
        auto it=current.find(category);
        return it==current.end()?0:it->second;
    }
    bool Option(Ptr law,J& row) const {
        Id category{};
        if(!Identity(law,category))return false;
        const auto selected=Selected(category);
        const auto key=engine::DefinitionKey(law),group=categories.Name(category);
        const auto active=engine::DefinitionKey(selected);
        if(!dt::Key(key)||!dt::Key(group)||(selected&&!dt::Key(active)))return false;
        row.update({{"law_key",key},{"law_category",group},{"current_law_key",selected?J(active):J(nullptr)},
            {"active",selected==law}});
        return true;
    }
};
inline bool Progress(const Membership& m,J& out) {
    dt::Registry types;
    Id index{},term{},succession{},rotation{};
    std::int64_t experience{},base{},cohesion{};
    auto p=m.progression;
    const auto type=Pointer(p+prog::federation_type);
    if(!type||!types.Open(m.base,glob::TGameDatabase_CFederationTypeDatabase_pInstance)||
       !Read(type+8,index)||types.At(index)!=type||!Read(p+prog::experience,experience)||
       !Read(p+prog::base_cohesion,base)||!Read(p+prog::cohesion,cohesion)||
       !Read(p+0x290,succession)||!Read(p+0x294,term)||!Read(m.object+fed::next_rotation,rotation))return false;
    auto key=types.Name(index);
    if(key.empty()||!types.Stable())return false;
    // 3D48D0 and B3B645 emit these succession tokens.
    static constexpr const char* modes[]{"strongest","diplomatic_weight","tech","fleet","rotation","vote","challenge","random","ideology","strongest"};
    static constexpr const char* terms[]{"status_change","years_10","years_20","years_30","years_40","status_change"};
    const auto target=m.TypeTarget();
    out.update({{"federation_type",std::move(key)},{"type_vote_target_country_id",target==InvalidId?J(nullptr):J(target)},
        {"experience_raw",std::to_string(experience)},
        {"base_cohesion_raw",std::to_string(base)},{"cohesion_raw",std::to_string(cohesion)},
        {"next_rotation_hours_raw",rotation},{"succession_type",succession<std::size(modes)?J(modes[succession]):J(nullptr)},
        {"succession_term",term<std::size(terms)?J(terms[term]):J(nullptr)}});
    // B3B401..B3B4E8 uses a 24-byte SUnlockedPerk, not a TPdxRef vector.
    Ptr perks{};Id count{};
    if(!Read(p+0x268,perks)||!Read(p+0x274,count)||count>256||(count&&!perks))return false;
    dt::Registry db;
    if(count&&!db.Open(m.base,glob::TGameDatabase_CFederationPerkDatabase_pInstance))return false;
    J rows=J::array();
    for(Id i=0;i<count;++i) {
        Id level{},idx{};Ptr perk{};
        const auto at=perks+24*i;
        if(Pointer(Pointer(at)+8)!=m.base+0xB39B20||!Read(at+8,level)||!Read(at+16,perk)||!perk||
           !Read(perk+8,idx)||db.At(idx)!=perk)return false;
        auto name=db.Name(idx);
        if(name.empty())return false;
        rows.push_back({{"perk_key",std::move(name)},{"level",level}});
    }
    if(!dt::Is(p+0x268,perks)||!dt::Is(p+0x274,count)||!m.Stable())return false;
    out["perks"]=std::move(rows);
    return succession<std::size(modes)&&term<std::size(terms);
}
} // namespace ai_player::diplomatic_federation
