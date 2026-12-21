#pragma once
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <nlohmann/json.hpp>

// Public copies only. The ledger and both native follow-up observers retain
// the complete original evidence for exact comparison after a delayed answer.
namespace ai_player::m56::diplomatic_pages {
using Json=nlohmann::json;
inline constexpr std::size_t MaxOffset=262144, Inline=6144, PageBytes=7168, PageRows=24;

inline const char* field(const Json& receipt){
    if(receipt.contains("attackers")&&receipt.at("attackers").is_array())return "attackers";
    if(receipt.contains("federation")&&receipt.at("federation").contains("trade")&&!receipt.contains("trade"))return "federation";
    for(auto name:{"trade","agreement_terms"}){
        const auto it=receipt.find(name);
        if(it!=receipt.end()&&it->is_object())return name;
    }
    return nullptr;
}
inline bool relevant(const Json& r){
    const auto it=r.find("method");
    return it!=r.end()&&(*it=="propose_diplomatic_action"||*it=="respond_diplomatic_offer");
}
inline void omitCopies(Json& r) {
    for(auto k:{"paired_action","effect","paired_effect","last_readback"}){
        if(!r.contains(k))continue;
        if(std::string_view(k)=="paired_effect"&&r.at(k).contains("peer_confirmed"))
            r["peer_confirmed"]=r.at(k).at("peer_confirmed");
        r.erase(k);
        r["original_evidence_retained"]=true;
    }
}
inline void summary(Json& r){
    if(!relevant(r)||r.dump().size()<=Inline)return;
    omitCopies(r);
    if(const auto name=field(r)){
        r["diplomatic_terms_field"]=name;
        r["diplomatic_receipt_offset"]=0;
        r.erase(name);
    }
}
// Integer path components preserve native array order. Object keys, even
// numeric script keys or names containing dots, remain exact strings.
struct Collector {
    std::size_t from{},total{},bytes{};
    bool full=false;
    Json rows=Json::array(),path=Json::array();
    void emit(const Json& value,std::size_t offset=0,std::size_t length=0){
        if(total++<from||full)return;
        Json row={{"path",path},{"value",value}};
        if(length)row.update({{"string_fragment",true},{"byte_offset",offset},{"string_bytes",length}});
        const auto cost=row.dump().size()+1;
        if(rows.size()>=PageRows||bytes+cost>PageBytes){full=true;return;}
        rows.push_back(std::move(row));bytes+=cost;
    }
    void visit(const Json& value){
        if(value.is_structured()&&!value.empty()){
            if(value.is_array()){
                for(std::size_t i=0;i<value.size();++i){
                    path.push_back(i);visit(value.at(i));path.erase(path.end()-1);
                }
            }else for(const auto& [key,item]:value.items()){
                path.push_back(key);visit(item);path.erase(path.end()-1);
            }
            return;
        }
        // Long localized strings can exceed one page after JSON escaping.
        // Split only at UTF-8 boundaries. Every fragment consumes one offset.
        if(value.is_string()){
            const auto& s=value.get_ref<const std::string&>();
            if(s.size()>1024&&value.dump().size()>4096){
                for(std::size_t pos=0;pos<s.size();){
                    auto end=s.size()-pos>1024?pos+1024:s.size();
                    while(end<s.size()&&end>pos&&(static_cast<unsigned char>(s[end])&0xc0)==0x80)--end;
                    if(end==pos){full=true;return;}
                    emit(s.substr(pos,end-pos),pos,s.size());pos=end;
                }
                return;
            }
        }
        emit(value);
    }
};
// Quotes and offers share the same paths as the source JSON. A list row
// carries an exact proposal link instead of a prefix that looks complete.
// On re-read, include derived counter offers in the same page sequence.
inline bool inspect(Json& row,const Json& args,bool exact){
    const bool explicitPage=args.contains("terms_offset");
    if(!row.is_object())return false;
    if(!explicitPage&&row.dump().size()<=Inline)return true;
    if(explicitPage&&(!exact||!args.at("terms_offset").is_number_integer()||
       args.at("terms_offset")<0||args.at("terms_offset")>MaxOffset))return false;
    Json terms=Json::object();
    for(const char* key:{"trade","agreement","agreement_terms","federation","counter_offer_arguments",
                         "agreement_presets","prior_agreement_terms","discrete_term_options","resource_term_options"}){
        auto it=row.find(key);
        if(it==row.end()||!it->is_structured())continue;
        terms[key]=*it;
    }
    if(terms.empty())return !explicitPage;
    Collector c;
    c.from=explicitPage?args.at("terms_offset").get<std::size_t>():0;
    c.visit(terms);
    if(c.from>=c.total||c.total>MaxOffset||c.rows.empty())return false;
    Json keys=Json::array();
    for(const auto& [key,value]:terms.items()){
        keys.push_back(key);
        row.erase(key);
    }
    row["terms_fields"]=std::move(keys);
    row["terms_paged"]=true;
    row["terms_inline"]=false;
    if(!exact){
        row["terms_offset"]=0;
        row["terms_count"]=c.total;
        return true;
    }
    const auto next=c.from+c.rows.size();
    row["terms_page"]={{"offset",c.from},{"count",c.rows.size()},{"total",c.total},
        {"has_more",next<c.total},{"next_offset",next<c.total?Json(next):Json(nullptr)},{"terms",std::move(c.rows)}};
    return true;
}
inline bool page(Json& r,std::optional<std::size_t> offset=std::nullopt){
    if(!relevant(r))return !offset;
    const auto name=field(r);
    if(!name)return !offset;
    if(!offset&&r.dump().size()<=Inline)return true;
    if(!offset&&r.at(name).dump().size()<=Inline){
        omitCopies(r);return true;
    }
    Collector c;
    c.from=offset.value_or(0);
    c.visit(r.at(name));
    if(c.from>=c.total||c.total>MaxOffset||c.rows.empty())return false;
    const auto next=c.from+c.rows.size();
    omitCopies(r);
    r.erase(name);
    r.erase("diplomatic_receipt_offset");
    r["diplomatic_receipt"]={{"field",name},{"offset",c.from},{"total",c.total},{"count",c.rows.size()},
        {"has_more",next<c.total},{"next_offset",next<c.total?Json(next):Json(nullptr)},{"terms",std::move(c.rows)}};
    return true;
}
inline bool project(Json& data,const Json& args){
    std::optional<std::size_t> offset;
    if(args.contains("diplomatic_receipt_offset")){
        const auto& n=args.at("diplomatic_receipt_offset");
        if(!n.is_number_integer()||n<0||n>MaxOffset)return false;
        offset=n.get<std::size_t>();
    }
    if(!data.contains("operations")||!data.at("operations").is_array()||data.at("operations").size()!=1)return !offset;
    auto& row=data.at("operations").at(0);
    if(!page(row,offset))return false;
    if(data.contains("operation"))data["operation"]=row;
    return true;
}
inline Json unavailable(){
    return {{"status","invalid_target"},{"reason","original_diplomatic_terms_unavailable"},
        {"operations",Json::array()},{"operation_count",0},{"more_operations",false}};
}
} // namespace ai_player::m56::diplomatic_pages
