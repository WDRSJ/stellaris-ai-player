#pragma once
#include <algorithm>
#include <cstdint>
#include <utility>
#include <nlohmann/json.hpp>

namespace ai_player::construction_sites {
using J=nlohmann::json;
// A page advances by builder/system pairs, then by the index of a *probe*
// inside that pair. Validity and affordability may change between frames.
// Counting successes would skip a different site whenever an earlier choice
// stopped being affordable. Submit-time quotes never use this window.
class Window {
    std::size_t first_,start_,maximum_,pair_{},skip_{},count_{},shown_{},bytes_{},probes_{};
    std::size_t resume_{};
    bool precise_,pending_{};
public:
    Window(const J& params,bool precise):
        first_(params.value("offset",0u)),start_(params.value("site_offset",0u)),
        maximum_(params.value("site_limit",12u)),precise_(precise){}
    bool Valid()const noexcept{return maximum_&&maximum_<=16;}
    void Begin(std::size_t pair) noexcept {
        pair_=pair;count_=0;skip_=pair==first_?start_:0;
    }
    struct Range {std::size_t from,to,base;};
    Range Select(std::size_t count) noexcept {
        const auto base=count_;
        count_+=count;
        const auto from=skip_>base?(std::min)(skip_-base,count):0;
        // A broad query may have no valid candidates for hundreds of bodies.
        // Cap native validators per frame even when every single one fails.
        const auto left=(precise_?maximum_:256u)-probes_;
        const auto amount=(std::min)(count-from,left);
        probes_+=amount;
        if(amount<count-from&&!pending_){pending_=true;resume_=base+from+amount;}
        return {from,from+amount,base};
    }
    bool Display(std::size_t index,std::size_t bytes) noexcept {
        // Leave room for the builders, rejections, P0 readiness and scope.
        if(shown_&&(shown_>=maximum_||bytes_+bytes>11000)){
            pending_=true;resume_=index;return false;
        }
        ++shown_;bytes_+=bytes;
        return true;
    }
    bool Pending()const noexcept{return pending_;}
    bool Full()const noexcept{return shown_>=maximum_||probes_>=(precise_?maximum_:256u);}
    void Finish(J& out,const J& params,std::size_t next,std::size_t pairs)const {
        if(pending_)next=pair_;
        const bool more=next<pairs;
        out.update({{"offset",first_},{"site_offset",start_},{"site_limit",maximum_},
            {"returned_site_count",shown_},{"site_probes",probes_},{"has_more",more},
            {"next_offset",more?J(next):J(nullptr)},{"next_site_offset",pending_?J(resume_):J(nullptr)},
            {"next_page",nullptr}});
        if(more){
            auto page=params;
            page["offset"]=next;
            if(pending_)page["site_offset"]=resume_;
            else page.erase("site_offset");
            out["next_page"]=std::move(page);
        }
    }
};
}
