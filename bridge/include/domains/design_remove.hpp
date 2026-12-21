#pragma once

#include "core/p0_effects.hpp"
#include "domains/design_pair.hpp"
#include "domains/choice_message.hpp"

namespace ai_player::design_remove {
using namespace design_pair;
namespace cmd=sdk::cmd::remove_ship_design;
constexpr Ptr Check=0x1ed06c0,Run=0x1ed0510,Destroy=0x1cafd0;

inline bool Ready(Ptr image) noexcept {
    const auto vt=image+cmd::kVtableRva;
    return image&&Pointer(vt)==image+Destroy&&Pointer(vt+0x40)==image+Check&&Pointer(vt+0x48)==image+Run&&
        Pointer(image+cmd::kFactoryRva)==0x000028b928ec8348ULL&&Pointer(image+Check)==0x83485708245c8948ULL&&
        m56::effects::entry(image,Run,0x8b4820ec83485340ULL);
}
inline std::optional<bool> Owned(Ptr image,Id country,Id design) {
    const auto actor=Resolve(image,db::CCountry,rt::CCountry_id,country);
    const auto refs=actor+ent::CCountry::ship_design_collection+ent::CShipDesignCollection::ship_design+rt::CPdxArray_data;
    Span list;
    if(!authority::Actor(image,country,actor)||design==InvalidId||!list.open(refs))return {};
    Id count{};
    for(Id i=0;i<list.size;++i){
        Id value{};
        if(!Read(list.data+i*sizeof(Id),value))return {};
        count+=value==design;
    }
    if(!list.stable(refs)||count>1)return {};
    return count==1;
}
struct Command {
    Ptr image,object{};
    ~Command() noexcept {
        if(!object||Pointer(object)!=image+cmd::kVtableRva)return;
        __try{reinterpret_cast<void(*)(Ptr,unsigned)>(image+Destroy)(object,1);}
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    bool Make(Id actor,Id design) noexcept {
        __try{
            object=reinterpret_cast<Ptr(*)()>(image+cmd::kFactoryRva)();
            Id before{},previous{};
            if(!object||Pointer(object)!=image+cmd::kVtableRva||!Read(object+cmd::country,before)||before!=InvalidId||
                !Read(object+cmd::design,previous)||previous!=InvalidId)return false;
            *reinterpret_cast<Id*>(object+cmd::country)=actor;
            *reinterpret_cast<Id*>(object+cmd::design)=design;
            return true;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    int CheckNative(void* reason=nullptr) const noexcept {
        __try{return reinterpret_cast<bool(*)(Ptr,void*)>(image+Check)(object,reason)?1:0;}
        __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
    }
    bool Execute() const noexcept {
        __try{reinterpret_cast<void(*)(Ptr)>(image+Run)(object);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};
inline J Arguments(Id design){return {{"action","delete_ship_design"},{"design_id",design},{"commit",true}};}
inline bool Decode(Ptr image,Id country,Ptr command,J& args){
    Id actor{},design{};
    if(!Ready(image)||Pointer(command)!=image+cmd::kVtableRva||!Read(command+cmd::country,actor)||actor!=country||
       !Read(command+cmd::design,design)||Owned(image,country,design)!=true||
       !Resolve(image,db::CShipDesign,rt::CShipDesign_id,design))return false;
    args=Arguments(design);
    return true;
}
inline bool Prepare(Ptr image,Id country,Id design,const J& args,Ptr& object,J& receipt){
    if(!Ready(image)||object||Owned(image,country,design)!=true)return false;
    const auto payload=Arguments(design);
    auto submitted=args;
    submitted.erase("expected_version");
    if(submitted!=payload)return false;
    const auto versionMatches=[&]{
        if(!args.contains("expected_version"))return true;
        const auto& token=args.at("expected_version");
        if(token.is_string()&&designs::MatchesVersion(image,country,design,token.get_ref<const std::string&>()))return true;
        receipt["reason"]="design_version_changed";
        return false;
    };
    if(!versionMatches())return false;
    Command command{image};
    J decoded;
    if(!command.Make(country,design)||!Decode(image,country,command.object,decoded)||decoded!=payload)return false;
    if(const auto valid=command.CheckNative();valid!=1){
        receipt["reason"]=valid==0?"native_design_removal_rejected":"native_validation_unavailable";
        if(valid==0&&engine::semantic_detail::Profile(image)){
            choice_message::Buffer text(image);
            if(command.CheckNative(&text.data)==0)receipt["native_explanation"]=text.text();
        }
        return false;
    }
    if(Owned(image,country,design)!=true||!versionMatches())return false;
    if(args.contains("expected_version")){
        receipt["source_version"]=args.at("expected_version");
        receipt["source_version_scope"]="pre_submit_session_snapshot";
    }
    object=command.object;command.object=0;
    return true;
}
inline bool Result(Ptr image,Id country,Id design,J& receipt){
    if(Owned(image,country,design)!=false)return false;
    receipt.update({{"action","delete_ship_design"},{"design_id",design},{"design_removed_from_empire",true},
        {"retained_native_reference",Resolve(image,db::CShipDesign,rt::CShipDesign_id,design)!=0},
        {"completed",true}});
    return true;
}
inline J Execute(Ptr image,Id country,Id design,const J& args,const std::function<bool()>& live){
    J result={{"status","unavailable_action"},{"submitted",false},{"design_id",design}};
    Command command{image};
    if(!live()||!Prepare(image,country,design,args,command.object,result)||!live())return result;
    result.update({{"status","outcome_unknown"},{"submitted",nullptr},{"do_not_retry",true}});
    if(!command.Execute())return result;
    result["submitted"]=true;
    if(Result(image,country,design,result))
        result.update({{"status","completed"},{"completion_confirmed",true},{"readback_confirmed",true},{"do_not_retry",false}});
    return result;
}
inline void Describe(Ptr image,Id country,Id design,J& data,bool submission){
    if(!data.is_object()||Owned(image,country,design)!=true)return;
    Command command{image};
    J row={{"design_id",design},{"native_valid",nullptr},{"submission_supported",submission&&Ready(image)}};
    auto args=Arguments(design);
    if(data.contains("designs")&&data.at("designs").is_array())for(const auto& entry:data.at("designs")){
        if(entry.contains("design_id")&&entry.at("design_id")==design&&entry.contains("design_version")&&
           entry.at("design_version").is_string())args["expected_version"]=entry.at("design_version");
    }
    if(Ready(image)){
        const bool valid=Prepare(image,country,design,args,command.object,row);
        if(valid||row.value("reason","")=="native_design_removal_rejected")row["native_valid"]=valid;
        else if(!row.contains("reason"))row["reason"]="design_remove_command_unverified";
        if(submission&&valid)row["arguments"]=args;
    }
    data["deletion"]=std::move(row);
}
}
