#pragma once
#include <nlohmann/json.hpp>
#include <cstdint>

// Archaeological sites, astral rifts and operations send a text-archive command followed by a selection command.
// Keep the ledger vocabulary stable and the two native identities disjoint.
namespace ai_player::m56::choice_receipt {
using J=nlohmann::json;
struct Keys {
    bool spy;
    const char *stage,*confirmed,*resume,*submitted,*hold,*basis;
    const char *archiveStep,*archiveHours,*selectionStep,*selectionHours;
    const char *archiveExecution,*selectionExecution,*selectionState,*selectionOrder;

    static bool id(const J& j,const char* key){
        auto it=j.find(key);
        return it!=j.end()&&it->is_number_integer()&&*it>=0&&*it<UINT32_MAX;
    }
    static const char* location(const J& j){return j.contains("astral_rift_id")?"astral_rift_id":"site_id";}
    bool target(const J& j)const {
        if(spy)return !j.contains("astral_rift_id")&&!j.contains("site_id")&&!j.contains("site_stage")&&id(j,"network_id")&&id(j,"spy_operation_id");
        return !j.contains("network_id")&&!j.contains("spy_operation_id")&&!j.contains("spy_stage")&&
            j.contains("astral_rift_id")!=j.contains("site_id")&&id(j,location(j));
    }
    bool same(const J& a,const J& b)const {
        if(!target(a)||!target(b))return false;
        return spy?a.at("network_id")==b.at("network_id")&&a.at("spy_operation_id")==b.at("spy_operation_id"):
                   b.contains(location(a))&&a.at(location(a))==b.at(location(a));
    }
    void copy(J& out,const J& row)const {
        if(spy){
            out["network_id"]=row.at("network_id");
            out["spy_operation_id"]=row.at("spy_operation_id");
        }else out[location(row)]=row.at(location(row));
    }
};
inline constexpr Keys site{false,"site_stage","site_archive_confirmed","site_selection_can_continue",
    "site_selection_submitted","site_hold_operation_id","site_option_basis","site_archive_step","site_archive_hours",
    "site_selection_step","site_selection_hours","dual_site_archive","dual_site_selection",
    "site_selection_state","site_selection_operation_id"};
inline constexpr Keys spy{true,"spy_stage","spy_archive_confirmed","spy_selection_can_continue",
    "spy_selection_submitted","spy_hold_operation_id","spy_option_basis","spy_archive_step","spy_archive_hours",
    "spy_selection_step","spy_selection_hours","dual_spy_archive","dual_spy_selection",
    "spy_selection_state","spy_selection_operation_id"};
inline bool isSpy(const J& args){
    return args.contains("spy_stage")||args.contains("network_id")||args.contains("spy_operation_id");
}
inline bool archived(const J& args){
    return isSpy(args)||args.contains("astral_rift_id")||args.contains("site_id")||args.contains("site_stage")||args.contains("archive_operation_id");
}
inline const Keys& schema(const J& args){return isSpy(args)?spy:site;}
} // namespace ai_player::m56::choice_receipt
