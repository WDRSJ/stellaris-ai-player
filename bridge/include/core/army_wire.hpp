#pragma once
#include "core/army_receipts.hpp"
#include "domains/designs.hpp"
#include "domains/diplomatic_limits.hpp"
#include "domains/reform_limits.hpp"
#include <algorithm>
#include <cstdint>
#include <deque>
#include <iterator>
#include <string>

namespace ai_player::m56::army_wire {
using Json=nlohmann::json;
using Id=std::uint32_t;
using Number=std::uint64_t;
inline constexpr std::size_t Inline=256, Chunk=10*1024, MaxBytes=512*1024, Slots=16;
inline constexpr std::size_t TemplateMax=128*1024;

enum class Stream : unsigned char { Army,Design,Template,Diplomacy,Domestic };
inline constexpr std::size_t sizeLimit(Stream type){
    if(type==Stream::Domestic)return reform_limits::WireBytes;
    return type==Stream::Diplomacy?diplomatic_terms::MaxWireBytes:type==Stream::Army?MaxBytes:
        type==Stream::Design?designs::PairedWitnessBytes:TemplateMax;
}
inline const char* partKey(Stream type){
    if(type==Stream::Domestic)return "domestic_segment";
    if(type==Stream::Diplomacy)return "diplomacy_segment";
    return type==Stream::Army?"army_segment":type==Stream::Design?"design_segment":"template_segment";
}
inline const char* ackKey(Stream type){
    if(type==Stream::Domestic)return "domestic_segment_ack";
    if(type==Stream::Diplomacy)return "diplomacy_segment_ack";
    return type==Stream::Army?"army_segment_ack":type==Stream::Design?"design_segment_ack":"template_segment_ack";
}
inline const char* countKey(Stream type){
    if(type==Stream::Domestic)return "domestic_action_bytes";
    if(type==Stream::Diplomacy)return "diplomacy_terms_bytes";
    return type==Stream::Army?"army_count":type==Stream::Design?"design_stages":"template_hulls";
}
inline const char* prefix(Stream type){
    if(type==Stream::Domestic)return "domestic";
    if(type==Stream::Diplomacy)return "diplomacy";
    return type==Stream::Army?"army":type==Stream::Design?"design":"template";
}
inline Stream stream(const Json& row){
    if(row.contains("method")&&row.at("method")=="set_domain_control")return Stream::Domestic;
    if(row.contains("method")&&(row.at("method")=="propose_diplomatic_action"||row.at("method")=="respond_diplomatic_offer"))
        return Stream::Diplomacy;
    if(row.contains("method")&&(row.at("method")=="create_ship_design"||row.at("method")=="update_ship_design"))
        return Stream::Design;
    if(row.contains("method")&&row.at("method")=="order_military_action")return Stream::Template;
    return Stream::Army;
}
inline std::size_t entries(const Json& row,Stream type){
    if(type==Stream::Army){
        const auto m=army_receipts::manifest(row);
        return m.rows?m.rows->size():0;
    }
    const auto effect=army_receipts::object(row,"effect"),action=army_receipts::object(row,"paired_action");
    if(!effect||!action)return 0;
    if(type==Stream::Domestic){
        if(!action->contains("action")||!action->at("action").is_string()||action->at("action").empty()||
           !action->contains("commit")||action->at("commit")!=true)return 0;
        const auto n=action->dump(-1,' ',true).size();
        return n<=reform_limits::DraftBytes?n:0;
    }
    if(type==Stream::Diplomacy){
        if(action->value("action","")=="action_start_proxy_war"){
            const auto attackers=army_receipts::array(*action,"attackers");
            if(!attackers||attackers->empty()||attackers->size()>32||!effect->contains("attackers")||
               effect->at("attackers")!=*attackers||!effect->contains("proxy_war_confirmed")||effect->at("proxy_war_confirmed")!=true)return 0;
            const auto bytes=attackers->dump().size();
            return bytes<=diplomatic_terms::MaxPairedDraftBytes?bytes:0;
        }
        if(effect->contains("federation_vote")&&effect->at("federation_vote")==true){
            const auto f=army_receipts::object(*effect,"federation");
            const auto terms=f?army_receipts::object(*f,"trade"):nullptr;
            if(!terms||!effect->contains("vote_recorded")||effect->at("vote_recorded")!=true||
               !effect->contains("proposal_exact")||effect->at("proposal_exact")!=true)return 0;
            const auto bytes=terms->dump().size();
            return bytes<=diplomatic_terms::MaxPairedDraftBytes?bytes:0;
        }
        const auto proposal=army_receipts::object(*effect,"proposal");
        if(!proposal||!proposal->contains("proposal_id")||!proposal->at("proposal_id").is_string()||
           !proposal->contains("proposal_exact")||proposal->at("proposal_exact")!=true)return 0;
        const auto trade=army_receipts::object(*proposal,"trade");
        const auto contract=army_receipts::object(*proposal,"agreement_terms");
        if(!!trade==!!contract)return 0;
        const auto bytes=(trade?trade:contract)->dump().size();
        return bytes<=diplomatic_terms::MaxPairedDraftBytes?bytes:0;
    }
    if(type==Stream::Design){
        const auto layout=army_receipts::array(*action,"layout");
        return layout&&layout->size()<=32&&effect->contains("native_design_witness")?layout->size():0;
    }
    const auto verb=action->value("action","");
    const bool regroup=verb=="merge"||verb=="split_ship"||verb=="split_template";
    if(!regroup&&verb!="upgrade"&&verb!="template_add_one"&&verb!="template_remove_one")return 0;
    const auto witness=army_receipts::object(*effect,regroup?"native_regroup_witness":
        verb=="upgrade"?"native_upgrade_witness":"native_template_witness");
    const auto hulls=witness?army_receipts::array(*witness,"hulls"):nullptr;
    return hulls&&hulls->size()<=65536?hulls->size():0;
}

// Only the readback is split. Every part refers to one immutable Execute
// snapshot, identified by native source + sequence inside a single Round and
// Hold. The Peer cannot know the Host's operation ID. It is matched only by
// the existing dual-command reconciler, never by this transport.
inline bool large(const Json& row){
    if(!row.is_object()||!row.contains("method"))return false;
    const auto type=stream(row);
    if(type!=Stream::Army)return entries(row,type)&&row.dump(-1,' ',true).size()>Chunk;
    return row.at("method")=="order_army_action"&&entries(row,type)>Inline;
}
inline bool number(const Json& row,const char* key,Number limit=UINT32_MAX){
    return row.contains(key)&&row.at(key).is_number_integer()&&row.at(key)>=0&&row.at(key)<limit;
}
inline bool witness(const Json& row,Id owner,Id source){
    if(!large(row)||!number(row,"country_id")||row.at("country_id")!=owner||
       !number(row,"source")||row.at("source")!=source||!number(row,"sequence")||row.at("sequence")==0||
       !row.contains("executed")||row.at("executed")!=true||!row.contains("stage")||row.at("stage")!="executed")
        return false;
    const auto type=stream(row);
    return type==Stream::Army?entries(row,type)<=army_receipts::Limit:entries(row,type)!=0;
}
inline std::size_t parts(std::size_t bytes,std::size_t span){return (bytes+span-1)/span;}
inline std::size_t stride(std::size_t bytes,std::size_t count){
    // Even small numeric IDs must not collapse a >256 member batch into
    // a single piece. The byte bound also covers wide decimal handles.
    return (std::min)(Chunk,bytes/parts(count,Inline));
}

class Channel {
    struct Send {
        Id sequence{};
        Number generation{};
        std::size_t count{},span{},next{},offered{};
        std::string body;
        Stream type{};
        bool finished() const {return !body.empty()&&next==body.size();}
    };
    struct Read {
        Id sequence{};
        Number generation{};
        std::size_t total{},count{},span{};
        std::string body;
        bool conflict{};
        Stream type{};
    };
    std::deque<Send> sending_;
    std::deque<Read> reading_;
    std::string hold_;
    Id control_{},country_{UINT32_MAX},source_{UINT32_MAX};
    Number generation_{},pulse_{};
    std::size_t schedule_{};
    Json ack_=nullptr;
    static bool header(const Json& r){
        return number(r,"sequence")&&r.at("sequence")!=0&&number(r,"generation",UINT64_MAX)&&r.at("generation")!=0&&
            number(r,"source")&&number(r,"country_id")&&number(r,"control")&&number(r,"offset",diplomatic_terms::MaxWireBytes+1);
    }
    Json identity(Id sequence,Number generation,std::size_t offset) const {
        return {{"country_id",country_},{"source",source_},{"sequence",sequence},
            {"generation",generation},{"control",control_},{"offset",offset}};
    }
    void reply(Id sequence,Number generation,std::size_t next,Stream type){
        ack_=identity(sequence,generation,next);
        ack_[ackKey(type)]=1;
    }
    void acknowledged(Id sequence,Number generation,std::size_t offset,Stream type){
        for(auto& f:sending_)if(f.sequence==sequence&&f.generation==generation&&f.type==type){
            // An ACK only advances a byte position that was actually offered.
            if(!offset)f.next=0;
            else if(offset==f.offered&&offset<=f.body.size()&&offset>=f.next)f.next=offset;
            break;
        }
    }
    void receive(const Json& part,Json& out,Stream type){
        if(!header(part)||part.at("source")!=source_||part.at("country_id")!=country_||
           part.at("control")!=control_||!control_)return;
        const auto sequence=part.at("sequence").get<Id>();
        const auto generation=part.at("generation").get<Number>();
        const auto offset=part.at("offset").get<std::size_t>();
        if(part.contains(ackKey(type))){
            if(part.size()==7&&part.at(ackKey(type))==1)acknowledged(sequence,generation,offset,type);
            return;
        }
        const auto limit=sizeLimit(type);
        const auto maxEntries=type==Stream::Domestic?reform_limits::DraftBytes:type==Stream::Diplomacy?diplomatic_terms::MaxPairedDraftBytes:
            type==Stream::Army?army_receipts::Limit:type==Stream::Design?32u:65536u;
        if(part.size()!=10||part.at(partKey(type))!=1||!number(part,"bytes",limit+1)||
           !number(part,countKey(type),maxEntries+1)||part.at(countKey(type))<=(type==Stream::Army?Inline:0)||
           !part.contains("payload")||!part.at("payload").is_string())return;
        const auto total=part.at("bytes").get<std::size_t>();
        const auto count=part.at(countKey(type)).get<std::size_t>();
        const auto span=type==Stream::Army?stride(total,count):Chunk;
        const auto& chunk=part.at("payload").get_ref<const std::string&>();
        if(!span||offset%span||offset>=total||chunk.size()!=(std::min)(span,total-offset))return;
        auto it=std::find_if(reading_.begin(),reading_.end(),[&](const Read& r){return r.sequence==sequence;});
        if(it!=reading_.end()&&it->type!=type){it->conflict=true;return;}
        if(it==reading_.end()||generation>it->generation){
            if(offset){reply(sequence,generation,0,type);return;}
            if(it!=reading_.end())reading_.erase(it);
            if(reading_.size()>=Slots)reading_.pop_front();
            reading_.push_back({sequence,generation,total,count,span,{},false,type});
            it=std::prev(reading_.end());
        }
        auto& r=*it;
        if(r.conflict||generation!=r.generation)return;
        if(total!=r.total||count!=r.count){r.conflict=true;return;}
        if(offset==r.body.size())r.body+=chunk;
        else if(offset<r.body.size()&&r.body.compare(offset,chunk.size(),chunk)!=0){r.conflict=true;return;}
        if(r.body.size()==total&&offset+chunk.size()==total){
            // Decode only complete, bounded ASCII JSON. A malformed snapshot
            // cannot become an Execute row or invalidate unrelated controls.
            Json row=Json::parse(r.body,[](int depth,Json::parse_event_t,Json&){
                if(depth>12)throw 1;
                return true;
            },false);
            if(row.is_discarded()||!witness(row,country_,source_)||row.at("sequence")!=sequence||
               stream(row)!=type||entries(row,type)!=count){r.conflict=true;return;}
            for(auto streamType:{Stream::Army,Stream::Design,Stream::Template,Stream::Diplomacy,Stream::Domestic}){
                auto key=std::string(prefix(streamType));
                if(row.contains(partKey(streamType))||row.contains(ackKey(streamType))||
                   row.contains(key+"_witness_segments")||row.contains(key+"_witness_control")){r.conflict=true;return;}
            }
            const auto key=std::string(prefix(type));
            row[key+"_witness_segments"]=parts(total,span);
            row[key+"_witness_control"]=control_;
            out.push_back(std::move(row));
        }
        reply(sequence,generation,r.body.size(),type);
    }
public:
    void bind(const std::string& hold,Id control,Id owner,Id source){
        if(hold==hold_&&control==control_&&country_==owner&&source_==source)return;
        sending_.clear();reading_.clear();ack_=nullptr;schedule_=0;
        hold_=hold;control_=control;country_=owner;source_=source;
    }
    bool offer(const Json& row){
        if(!control_||hold_.empty()||!witness(row,country_,source_))return false;
        const auto type=stream(row);
        const auto sequence=row.at("sequence").get<Id>();
        auto i=std::find_if(sending_.begin(),sending_.end(),[&](const Send& s){return s.sequence==sequence;});
        if(i!=sending_.end()&&i->type!=type)return false;
        if(i!=sending_.end()&&!i->finished())return true;
        // Never replace an unfinished snapshot with the next simulation
        // sample. This also protects large, changing invasion follow-ups.
        auto body=row.dump(-1,' ',true);
        if(body.size()>sizeLimit(type))return false;
        if(i!=sending_.end()){
            if(i->body==body)return true;
            sending_.erase(i);
        }
        if(sending_.size()>=Slots){
            auto done=std::find_if(sending_.begin(),sending_.end(),[](const Send& s){return s.finished();});
            if(done==sending_.end())return false;
            sending_.erase(done);
        }
        const auto count=entries(row,type);
        sending_.push_back({sequence,++generation_,count,type==Stream::Army?stride(body.size(),count):Chunk,0,0,
                            std::move(body),type});
        return true;
    }
    Json packet(){
        Json batch=Json::array();
        if(ack_.is_object()){batch.push_back(std::move(ack_));ack_=nullptr;}
        ++pulse_;
        const auto n=sending_.size();
        for(unsigned pass=0;pass<2;++pass){
            // Reoffer the tail occasionally. Its complete cached snapshot
            // may be needed after an original-order query or reconnection.
            if(pass&&pulse_%8)break;
            for(std::size_t i=0;i<n;++i){
                const auto pos=(schedule_+i)%n;
                auto& s=sending_[pos];
                if(s.finished()!=(pass==1))continue;
                auto offset=s.finished()?(parts(s.body.size(),s.span)-1)*s.span:s.next;
                auto part=identity(s.sequence,s.generation,offset);
                part.update({{partKey(s.type),1},{"bytes",s.body.size()},{countKey(s.type),s.count},
                    {"payload",s.body.substr(offset,s.span)}});
                s.offered=(std::min)(offset+s.span,s.body.size());
                batch.push_back(std::move(part));
                schedule_=(pos+1)%n;
                return batch;
            }
        }
        return batch;
    }
    Json accept(const Json& events,bool sameHold){
        Json out=Json::array();
        bool seen=false;
        for(const auto& e:events){
            const bool design=e.contains("design_segment")||e.contains("design_segment_ack");
            const bool edit=e.contains("template_segment")||e.contains("template_segment_ack");
            const bool diplomacy=e.contains("diplomacy_segment")||e.contains("diplomacy_segment_ack");
            const bool domestic=e.contains("domestic_segment")||e.contains("domestic_segment_ack");
            const auto type=domestic?Stream::Domestic:design?Stream::Design:edit?Stream::Template:diplomacy?Stream::Diplomacy:Stream::Army;
            if(!e.contains(partKey(type))&&!e.contains(ackKey(type))){
                // A large manifest is never admitted as a naked row. The
                // markers below can only be minted by a completed stream.
                if(!e.contains("army_witness_segments")&&!e.contains("army_witness_control")&&
                   !e.contains("design_witness_segments")&&!e.contains("design_witness_control")&&
                   !e.contains("template_witness_segments")&&!e.contains("template_witness_control")&&
                   !e.contains("domestic_witness_segments")&&!e.contains("domestic_witness_control")&&
                   !e.contains("diplomacy_witness_segments")&&!e.contains("diplomacy_witness_control")&&!large(e))out.push_back(e);
                continue;
            }
            if(!sameHold||!control_)continue;
            if(e.contains(partKey(type))){
                if(seen)continue;
                seen=true;
            }
            try{receive(e,out,type);}catch(...){/* retain a missing, never a partial, proof */}
        }
        return out;
    }
    Json progress(Id sequence,Stream type=Stream::Army) const {
        const auto key=std::string(prefix(type));
        for(const auto& r:reading_)if(r.sequence==sequence&&r.type==type)
            return {{key+"_witness_segments",parts(r.total,r.span)},{key+"_segments_received",parts(r.body.size(),r.span)},
                {key+"_segment_conflict",r.conflict}};
        return {{key+"_segments_received",0}};
    }
};
} // namespace ai_player::m56::army_wire
