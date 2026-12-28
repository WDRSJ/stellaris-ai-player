#include "domains/diplomatic_details.hpp"
#include "domains/diplomatic_terms.hpp"
#include "domains/diplomatic_action.hpp"
#include "domains/choice_message.hpp"
#include "domains/colony_resolver.hpp"
#include "domains/diplomacy_read.hpp"
#include "domains/subject_details.hpp"
#include "core/authority.hpp"
#include "sdk/access.hpp"
#include <algorithm>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ai_player::diplomatic_details {
namespace {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using J=nlohmann::json;
using engine::InvalidId;
using engine::Resolve;
using engine::Read;
namespace db=sdk::db;
namespace rt=sdk::rt;
namespace ent=sdk::ent;
namespace fed=ent::CFederation;
namespace country=ent::CCountry;
namespace trade=ent::CTradeDeal;
namespace side=ent::CTradeDealSide;

J Deny(const char* reason){return {{"available",false},{"reason",reason},{"readback_complete",false}};}
J Name(Ptr base,Ptr at){
    auto name=engine::PersistentName(base,at);
    return !name.empty()&&name.size()<=384&&engine::IsUtf8(name)?J(std::move(name)):J(nullptr);
}
bool Refs(Ptr at,std::vector<Id>& refs,Id cap){
    Id count{},after{};Ptr data{},tail{};
    if(!Read(at+rt::CPdxArray_count,count)||count>cap||!Read(at+rt::CPdxArray_data,data)||
       (count&&!data))return false;
    refs.resize(count);
    if(count&&!engine::Copy(refs.data(),data,count*sizeof(Id)))return false;
    return Read(at+rt::CPdxArray_count,after)&&Read(at+rt::CPdxArray_data,tail)&&after==count&&tail==data;
}
#include "diplomatic_intelligence.inc"
J ReadFederation(Ptr b,Ptr actor,Id c,bool associates,Id offset,Id limit){
    Id member{},association{};
    if(!Read(actor+country::federation,member)||!Read(actor+country::associated_federation,association))
        return Deny("federation_reference_unreadable");
    if(member==InvalidId){
        if(association!=InvalidId){
            const auto linked=Resolve(b,db::CFederation,rt::CFederation_id,association);
            std::vector<Id> list;
            if(!linked||!Refs(linked+fed::associates,list,4096)||std::ranges::count(list,c)!=1)
                return Deny("federation_association_unverified");
            return {{"available",true},{"member",false},{"associated_federation_id",association},
                {"federation_name",Name(b,linked+fed::name)},{"roster_available",false},{"readback_complete",true}};
        }
        return {{"available",true},{"member",false},{"associated_federation_id",nullptr},{"readback_complete",true}};
    }
    const auto object=Resolve(b,db::CFederation,rt::CFederation_id,member);
    std::vector<Id> members,list;
    if(!object||!Refs(object+fed::members,members,4096)||std::ranges::count(members,c)!=1)
        return Deny("federation_membership_unverified");
    if(associates){if(!Refs(object+fed::associates,list,4096))return Deny("federation_associates_unreadable");}
    else list=members;
    Id leader{};
    const bool leaderKnown=Read(object+fed::leader,leader)&&std::ranges::count(members,leader)==1;
    const auto total=static_cast<Id>(list.size());
    const auto end=offset<total?(std::min)(total,offset+limit):offset;
    std::set<Id> seen;
    for(auto id:list)if(id==InvalidId||!seen.insert(id).second)return Deny("federation_roster_identity_ambiguous");
    J rows=J::array();bool complete=leaderKnown;
    for(Id i=offset;i<end;++i){
        const auto id=list[i];
        const auto partner=Resolve(b,db::CCountry,rt::CCountry_id,id);
        Id linked{};
        const bool verified=partner&&Read(partner+(associates?country::associated_federation:country::federation),linked)&&linked==member;
        complete=complete&&verified;
        rows.push_back({{"country_id",id},{"membership_confirmed",verified},
            {"name",verified?Name(b,partner+country::name):J(nullptr)}});
    }
    J progress=J::object();
    diplomatic_federation::Membership verified;
    const bool progressReady=diplomatic_federation::Profile(b)&&verified.Open(b,actor,c)&&verified.object==object&&
        diplomatic_federation::Progress(verified,progress);
    const auto other=progressReady?verified.TypeTarget():InvalidId;
    return {{"available",true},{"member",true},{"federation_id",member},{"federation_name",Name(b,object+fed::name)},
        {"leave_target_country_id",other==InvalidId?J(nullptr):J(other)},
        {"leader_country_id",leaderKnown?J(leader):J(nullptr)},{"section",associates?"federation_associates":"federation"},
        {"offset",offset},{"total_count",total},{"next_offset",end<total?J(end):J(nullptr)},
        {"rows",std::move(rows)},{"readback_complete",complete},{"federation_progression",std::move(progress)},
        {"progression_complete",progressReady},{"laws_view","federation_laws"}};
}

enum class Participation { Unknown, Outside, Confirmed };
Participation Participants(Ptr deal,Id c,Id& sender,Id& receiver){
    const auto first=deal+trade::first,second=deal+trade::second;
    Id reverseSender{},reverseReceiver{};
    if(!deal||!Read(first+side::country,sender)||!Read(first+side::recipient,receiver))return Participation::Unknown;
    if(c!=sender&&c!=receiver)return Participation::Outside;
    if(sender==InvalidId||receiver==InvalidId||sender==receiver||
       !Read(second+side::country,reverseSender)||!Read(second+side::recipient,reverseReceiver)||
       sender!=reverseReceiver||receiver!=reverseSender)return Participation::Unknown;
    return Participation::Confirmed;
}
J TradeList(Ptr b,Id c,Id offset,Id limit){
    const auto table=engine::OpenReferenceTable(b,db::CTradeDeal);
    if(!table.slots)return Deny("trade_registry_unreadable");
    const auto end=(std::min)(table.capacity,offset+1024);
    J rows=J::array();Id i=offset;bool complete=true;
    for(;i<end&&rows.size()<limit;++i){
        Ptr object{};
        if(!Read(table.slots+Ptr(i)*rt::TPdxRefDatabase_slot_size+rt::TPdxRefDatabase_slot_object,object)){
            complete=false;continue;
        }
        if(!object)continue;
        Id sender{},receiver{};
        const auto participation=Participants(object,c,sender,receiver);
        if(participation==Participation::Unknown)complete=false;
        if(participation!=Participation::Confirmed)continue;
        Id id{};std::uint8_t killed{};
        if(!Read(object+rt::CTradeDeal_id,id)||id==InvalidId||(id&rt::TPdxRef_index_mask)!=i||
           !Read(object+trade::killed,killed)||killed>1){complete=false;continue;}
        Id years{},date{};
        const bool period=Read(object+trade::length,years)&&years<=0x7fffffff&&Read(object+trade::date,date);
        if(!period)complete=false;
        rows.push_back({{"deal_id",id},{"other_country_id",sender==c?receiver:sender},{"native_killed_flag",killed!=0},
            {"duration_years",period?J(years):J(nullptr)},{"date_hours_raw",period?J(date):J(nullptr)}});
        if(!killed&&diplomatic_terms::CancelProfile(b))
            rows.back()["cancellation_quote"]={{"action",diplomatic_terms::CancelKey},{"deal_id",id},
                {"target_country_id",sender==c?receiver:sender}};
    }
    const auto after=engine::OpenReferenceTable(b,db::CTradeDeal);
    if(after.slots!=table.slots||after.capacity!=table.capacity)return Deny("trade_registry_changed");
    return {{"available",true},{"section","trade_deals"},{"offset",offset},{"next_offset",i<table.capacity?J(i):J(nullptr)},
        {"rows",std::move(rows)},{"cursor_basis","native_reference_slot"},{"readback_complete",complete}};
}
J ReadTrade(Ptr b,Id c,Id id,Id offset,Id limit){
    const auto deal=Resolve(b,db::CTradeDeal,rt::CTradeDeal_id,id);
    Id sender{},receiver{};
    if(Participants(deal,c,sender,receiver)!=Participation::Confirmed)return Deny("participant_trade_deal_not_verified");
    const auto first=deal+trade::first,second=deal+trade::second;
    bool readback=true;
    bool keysComplete=true;
    Id totalSlots{};
    const auto registry=engine::Pointer(b+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
    const auto definitions=registry?engine::Pointer(registry+rt::TGameDatabase_items):0;
    Id definitionCount{};
    const bool keysAvailable=registry&&definitions&&Read(registry+rt::TGameDatabase_count,definitionCount)&&
        definitionCount<=65536;
    const auto resourceKey=[&](Id index)->J {
        if(keysAvailable&&index<definitionCount){
            const auto slot=definitions+index*sizeof(Ptr);
            const auto object=engine::Pointer(slot);
            Id nativeIndex{};
            if(object&&Read(object+8,nativeIndex)&&nativeIndex==index){
                auto key=engine::DefinitionKey(object);
                Id afterCount{};
                if(!key.empty()&&key.size()<=256&&engine::IsUtf8(key)&&
                   engine::Pointer(slot)==object&&
                   engine::Pointer(b+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance)==registry&&
                   engine::Pointer(registry+rt::TGameDatabase_items)==definitions&&
                   Read(registry+rt::TGameDatabase_count,afterCount)&&afterCount==definitionCount)return J(std::move(key));
            }
        }
        keysComplete=false;
        return nullptr;
    };
    auto terms=[&](Ptr at,Id who,Id other){
        J row={{"country_id",who},{"recipient_country_id",other}};
        const auto add=[&](const char* key,std::ptrdiff_t field){
            std::vector<Id> ids;
            if(!Refs(at+field,ids,diplomatic_terms::MaxItems)){readback=false;row[key]=nullptr;return;}
            row[key]=std::move(ids);
        };
        add("system_ids",side::system);add("leader_ids",side::leaders);add("fleet_ids",side::fleets);
        add("join_war_ids",side::join_war);add("leave_war_ids",side::leave_war);
        if(!diplomatic_terms::Profile(b)||!diplomatic_terms::Extras(b,at,row,false))readback=false;
        for(const auto [key,field]:{std::pair{"sensor_charts",side::sensor_charts},std::pair{"sensor_link",side::sensor_link}}){
            std::uint8_t value{};
            if(Read(at+field,value)&&value<=1)row[key]=value!=0;
            else {readback=false;row[key]=nullptr;}
        }
        // CTradeDealSide::resources (0xC0) and ::monthly_resources (0xE0) are inline
        // index-addressed vectors: data at field+CPdxArray_data, count at
        // field+CPdxArray_count, each slot an 8-byte signed value. The native
        // dumper at PE RVA 0x17C2F30 iterates side+0xC8/side+0xE8 by the
        // count at side+0xD4/side+0xF4, skips zero slots, and prints each
        // nonzero slot as a fixed-point value with denominator 100000.
        const auto add_resource_slots=[&](const char* count_key,const char* terms_key,std::ptrdiff_t field){
            constexpr Id max_slots=diplomatic_terms::MaxSlots;
            Id native_count{},after_count{};
            Ptr data{},after_data{};
            const auto container=at+field;
            const auto unreadable=[&](){
                readback=false;row[count_key]=nullptr;row[terms_key]=nullptr;
            };
            if(engine::Pointer(container)!=container+rt::CPdxArray_data||
               !Read(container+rt::CPdxArray_count,native_count)||native_count>max_slots||
               !Read(container+rt::CPdxArray_data,data)||(native_count&&!data)){unreadable();return;}
            std::vector<std::int64_t> raw(native_count);
            if(native_count&&!engine::Copy(raw.data(),data,static_cast<std::size_t>(native_count)*sizeof(std::int64_t))){
                unreadable();return;
            }
            if(!Read(container+rt::CPdxArray_count,after_count)||
               !Read(container+rt::CPdxArray_data,after_data)||
               after_count!=native_count||after_data!=data){unreadable();return;}
            J listed=J::array();
            totalSlots=std::max(totalSlots,native_count);
            for(Id i=offset,end=std::min(native_count,offset+limit);i<end;++i){
                if(raw[i]!=0)listed.push_back({{"slot_index",i},{"resource_key",resourceKey(i)},
                    {"raw_value",std::to_string(raw[i])}});
            }
            row[count_key]=native_count;
            row[terms_key]=std::move(listed);
        };
        add_resource_slots("resource_slot_count","resource_terms",side::resources);
        add_resource_slots("monthly_resource_slot_count","monthly_resource_terms",side::monthly_resources);
        return row;
    };
    auto outgoing=terms(c==sender?first:second,c,c==sender?receiver:sender);
    auto incoming=terms(c==sender?second:first,c==sender?receiver:sender,c);
    std::uint8_t killed{};
    Id years{},date{};
    const bool state=Read(deal+trade::killed,killed)&&killed<=1&&Read(deal+trade::length,years)&&
        years<=0x7fffffff&&Read(deal+trade::date,date);
    Id finalSender{},finalReceiver{};
    if(Resolve(b,db::CTradeDeal,rt::CTradeDeal_id,id)!=deal||
       Participants(deal,c,finalSender,finalReceiver)!=Participation::Confirmed||
       finalSender!=sender||finalReceiver!=receiver)return Deny("participant_trade_deal_not_verified");
    const auto partner=sender==c?receiver:sender;
    J cancellation=nullptr;
    if(state&&!killed&&diplomatic_terms::Deal(b,c,partner,id)==deal)
        cancellation={{"action",diplomatic_terms::CancelKey},{"deal_id",id},{"target_country_id",partner}};
    return {{"available",true},{"section","trade_terms"},{"deal_id",id},{"outgoing_terms",std::move(outgoing)},
        {"other_country_id",partner},{"cancellation_quote",std::move(cancellation)},
        {"incoming_terms",std::move(incoming)},{"native_killed_flag",state?J(killed!=0):J(nullptr)},
        {"duration_years",state?J(years):J(nullptr)},{"date_hours_raw",state?J(date):J(nullptr)},
        {"resource_raw_value_denominator",100000},{"resource_keys_page_complete",keysComplete&&readback},
        {"cursor_basis","resource_slot_index"},{"offset",offset},{"limit",limit},
        {"next_offset",offset+limit<totalSlots?J(offset+limit):J(nullptr)},
        {"readback_complete",readback&&state},{"terms_complete",readback&&state&&keysComplete&&!offset&&limit>=totalSlots},
        {"terms_page_complete",readback&&state&&keysComplete},
        {"omitted",J::array({"localized_resource_names","native_proposal_attribution"})}};
}
}

nlohmann::json Read(std::uintptr_t base,std::uintptr_t actor,std::uint32_t c,const J& args){
    if(!args.is_object())return Deny("diplomatic_view_fields");
    auto it=args.find("diplomatic_view");
    if(it==args.end()||!it->is_string())return Deny("diplomatic_view_fields");
    const auto& kind=it->get_ref<const std::string&>();
    Id offset{},limit=kind=="trade_terms"?8:16,deal=InvalidId,target=InvalidId;
    for(const auto& [key,v]:args.items()){
        if(key=="diplomatic_view")continue;
        if((kind=="federation_votes"||kind=="war_invitations")&&key=="proposal_id"&&v.is_string()){
            const auto& token=v.get_ref<const std::string&>();
            if(token.empty()||token.size()>20||token.front()=='0'||token.find_first_not_of("0123456789")!=std::string::npos)
                return Deny(kind=="war_invitations"?"invalid_war_invitation_id":"invalid_federation_vote_id");
            continue;
        }
        if(kind=="federation_votes"&&key=="terms_offset"&&args.contains("proposal_id")&&
           v.is_number_integer()&&v>=0&&v<=262144)continue;
        if(!v.is_number_integer()||v<0||v>=InvalidId)return Deny("diplomatic_view_fields");
        if(key=="offset"&&v<=(kind=="trade_terms"?diplomatic_terms::MaxSlots:1048576))offset=v.get<Id>();
        else if(key=="limit"&&v>0&&v<=(kind=="trade_terms"?8:32))limit=v.get<Id>();
        else if(key=="deal_id"&&kind=="trade_terms")deal=v.get<Id>();
        else if(key=="target_country_id"&&(kind=="intelligence"||kind=="pre_ftl"))target=v.get<Id>();
        else return Deny("diplomatic_view_fields");
    }
    if(!authority::Actor(base,c,actor))return Deny("diplomatic_actor_not_authorized");
    if(kind=="pre_ftl")return diplomatic_preftl::Directory(base,actor,c,target,offset,limit);
    if(kind=="intelligence"&&target!=InvalidId)return intel::ReadCountry(base,actor,c,target,offset,limit);
    if(kind=="subjects"||kind=="subject_agreements"){
        auto page=args;
        page.erase("diplomatic_view");
        return subject_details::Read(base,actor,c,page,kind=="subject_agreements");
    }
    if(kind=="federation"||kind=="federation_associates")return ReadFederation(base,actor,c,kind=="federation_associates",offset,limit);
    if(kind=="federation_laws")return diplomatic_action::LawPage(base,engine::Pointer(base+sdk::glob::g_CurrentGameState),c,offset,limit);
    if(kind=="war_invitations")return diplomatic_action::WarInvitationPage(base,engine::Pointer(base+sdk::glob::g_CurrentGameState),c,offset,limit,args);
    if(kind=="federation_votes"){
        if(args.contains("proposal_id")&&offset)return Deny("exact_federation_vote_without_offset");
        return diplomatic_action::VotePage(base,engine::Pointer(base+sdk::glob::g_CurrentGameState),c,offset,limit,args);
    }
    if(kind=="trade_deals")return TradeList(base,c,offset,limit);
    if(kind=="trade_terms"&&deal!=InvalidId)return ReadTrade(base,c,deal,offset,limit);
    return Deny("diplomatic_view_fields");
}
}
