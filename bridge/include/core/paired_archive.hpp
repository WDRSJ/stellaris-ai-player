#pragma once
#include "core/operations.hpp"
#include <algorithm>
#include <memory>
#include <mutex>

namespace ai_player::m56::archive {
// Independent bounded-window stream for the immutable Peer release record.
// Offsets refer to original UTF-8 bytes. Never decode individual slices.
// The Host acknowledges the last byte only after verification and disk I/O.
inline constexpr std::size_t Limit=8*1024*1024,Chunk=4096,Window=4;
// Independent from the immutable control proof. A small numbered projection
// runs between a binding (or the preceding tail) and a new shared tail. Never
// substitute a ring buffer or a cursor jump for an intact window.
inline constexpr std::size_t MaxRows=8192;
struct Capture {
    std::mutex lock;
    std::string run;
    J rows=J::array();
    std::uint64_t offered{},gaps{};
    void start(std::string key){
        std::lock_guard l(lock);
        run=std::move(key);rows=J::array();offered=gaps=0;
    }
    bool offer(const J& identity,const char* stage,const J& data,const J& op,const J& tick,
               std::uint64_t when) noexcept {
        std::lock_guard l(lock);
        if(run.empty()||!identity.contains("test_run_id")||identity.at("test_run_id")!=run)return false;
        ++offered;
        if(rows.size()>=MaxRows){++gaps;return false;}
        try{
            J state=J::object();
            for(auto key:{"step_before","step_after","sequence","simulation_hours","member_change",
                "country_id","queue_id","queue_item_id","order_id","method","status","operation_phase",
                "submitted","readback_confirmed","native_ai_suppressed","operation_confirmed","reason",
                "control_mode","control_scope","native_valid","cost_complete","amount_raw","charge_matches_quote",
                "origin","event","action","source","phase","observed_stage","request_id"}){
                const auto value=data.find(key);
                if(value!=data.end()&&(value->is_number_integer()||value->is_boolean()||token(*value)))state[key]=*value;
            }
            rows.push_back({{"capture_seq",offered},{"stage",stage},{"monotonic_ms",when},{"tick",tick},
                            {"operation_id",op},{"state",std::move(state)}});
            return true;
        }catch(...){++gaps;return false;}
    }
    J close(const J& receipt,unsigned tail){
        std::lock_guard l(lock);
        if(run.empty()||receipt.at("run")!=run)return nullptr;
        J result={{"offered",offered},{"gaps",gaps},{"complete",offered&&offered==rows.size()&&!gaps},
                  {"tail_turn",tail},{"rows",J::array()}};
        result.at("rows").swap(rows);offered=gaps=0;
        return result;
    }
};
inline Capture numbered;
inline bool completeWindow(const J& window,unsigned tail){
    if(!window.is_object()||!yes(window,"complete")||window.at("gaps")!=0||
       !tail||window.at("tail_turn")!=tail||!window.at("rows").is_array())return false;
    const auto& rows=window.at("rows");
    if(rows.empty()||rows.size()>MaxRows||window.at("offered")!=rows.size())return false;
    std::size_t seq{};
    for(auto& row:rows)
        if(!row.is_object()||row.at("capture_seq")!=++seq||!token(row.at("stage"))||
           !row.at("monotonic_ms").is_number_unsigned()||!row.at("state").is_object())return false;
    return true;
}
struct Transfer {
    std::shared_ptr<std::string> bytes;
    std::size_t size{},offset{};
    bool pending{},sealed{},ack{},conflict{};
    std::uint64_t next{};
    unsigned duplicate{},skipped{},attempts{},retransmits{};
    std::size_t sentThrough{},highWater{};
    // Cumulative ACKs never exceed the bytes offered in this transfer.
    // A gap or a lost ACK restarts from the last acknowledged prefix.
    bool canSend(std::uint64_t now)const{
        return bytes&&size&&!sealed&&!conflict&&!pending&&
            (sentThrough<(std::min)(size,offset+Window*Chunk)||now>=next);
    }
    std::size_t offer(std::uint64_t now){
        if(!canSend(now))return size;
        if(now>=next){
            if(sentThrough>offset)++retransmits;
            sentThrough=offset;next=now+750;
        }
        const auto here=sentThrough;
        sentThrough=(std::min)(size,here+Chunk);
        highWater=(std::max)(highWater,sentThrough);
        ++attempts;
        return here;
    }
    bool load(std::string&& source){
        if(bytes||source.empty()||source.size()>Limit)return false;
        bytes=std::make_shared<std::string>(std::move(source));
        size=bytes->size();return true;
    }
    bool append(std::size_t at,std::size_t total,std::string_view part){
        if(conflict||!total||total>Limit||at>=total||at%Chunk||
            part.size()!=(std::min)(Chunk,total-at))return false;
        if(size&&size!=total){conflict=true;return false;}
        if(!bytes){
            if(at){++skipped;return false;}
            bytes=std::make_shared<std::string>();bytes->reserve(total);
            size=total;
        }
        if(at>offset){++skipped;ack=true;return false;}
        if(at<offset){
            if(bytes->compare(at,part.size(),part)){conflict=true;return false;}
            ++duplicate;
        }else{bytes->append(part);offset+=part.size();}
        ack=sealed||offset<size;
        return true;
    }
    bool acknowledge(std::size_t at,std::size_t total,std::uint64_t now=0){
        if(!size||size!=total||at>size||at<offset||
           (at<size&&at%Chunk)||at>highWater)return false;
        if(at==offset)return true;
        offset=at;sealed=offset==size;
        sentThrough=(std::max)(sentThrough,at);
        if(sentThrough==offset)next=0;else if(now)next=now+750;
        return true;
    }
    bool ready()const{return size&&offset==size&&!conflict&&!pending&&!sealed;}
    J report(bool numberedStream=false) const{
        return {{"bytes",size},{"offset",offset},{"saved_or_acknowledged",sealed&&!conflict},
                {"pending_save",pending},{"duplicates",duplicate},{"out_of_order",skipped},
                {"conflict",conflict},{"attempts",attempts},{"offered_bytes",highWater},{"retry_windows",retransmits},
                {"scope",numberedStream?"peer_numbered_projection":"peer_release_archive_only"}};
    }
};
// This is deliberately narrower than Exchange's numbered capture. The sender
// offers a bounded release record only; paths and control never come from it.
inline bool corroborates(const J& expected,const J& received){
    if(expected.contains("tail_turn")!=received.contains("window"))return false;
    if(expected.contains("tail_turn")){
        auto tail=expected.at("tail_turn").get<unsigned>();
        if(!completeWindow(received.at("window"),tail)||
           received.at("host").at("boundary").at("tail_turn")!=tail||
           received.at("peer").at("boundary").at("tail_turn")!=tail)return false;
    }
    if(!received.is_object()||received.at("origin")!="Peer"||
        !yes(received,"release_confirmed")||!yes(received,"control_released")||
        received.at("build")!=Build||received.at("receipt")!=expected.at("receipt")||
        received.at("control_version")!=expected.at("receipt").at("version")||
        received.at("world_id")!=expected.at("receipt").at("run").get<std::string>()+"."+
            std::to_string(expected.at("peer").at("epoch").get<std::uint64_t>()))return false;
    for(auto role:{"host","peer"}){
        const auto& a=expected.at(role);const auto& b=received.at(role);
        for(auto k:{"build","run","host","epoch","members","ids","boot","echo","version","hold","release","mask"})
            if(a.at(k)!=b.at(k))return false;
        for(auto k:{"site_choices","action_profiles"})
            if(a.contains(k)&&(!b.contains(k)||a.at(k)!=b.at(k)))return false;
        for(auto k:{"scope","phase","effective_turn","applied_turn","release_turn","released_turn","witness"})
            if(a.at("boundary").at(k)!=b.at("boundary").at(k))return false;
    }
    return true;
}
}
