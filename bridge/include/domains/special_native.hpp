#pragma once

#include "domains/fleet_native.hpp"
#include "domains/charge_readback.hpp"
#include "sdk/access.hpp"
#include <nlohmann/json.hpp>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace ai_player::special_native {

// OpenSpaceType is worker-safe. All other probes run on the game thread.
inline bool OpenSpaceType(std::uintptr_t type) noexcept {
    std::uint32_t placement{};
    return type && engine::Read(type + sdk::rt::CMegaStructureType_build_type, placement)
        && (placement == 1 || placement == 2);
}
bool Available(std::uintptr_t base) noexcept;
inline bool BuilderType(std::uintptr_t type) noexcept {
    std::uint32_t placement{};
    return type&&engine::Read(type+sdk::rt::CMegaStructureType_build_type,placement)&&placement<=2;
}
nlohmann::json Discover(std::uintptr_t base,std::uint32_t country,const nlohmann::json& params);
namespace upgrade {
inline bool Action(std::string_view name) noexcept {
    return name=="upgrade"||name=="dismantle"||name=="abort_dismantle";
}
void InstallObservers(std::uintptr_t base) noexcept;
void DisableObservers() noexcept;
struct Observation;
struct Witness {
    std::uintptr_t world{},object{},owner{},original_type{},target_type{},queue_object{};
    std::uint32_t country{UINT32_MAX};
    std::uint32_t id{UINT32_MAX};
    std::uint32_t system{UINT32_MAX},planet{UINT32_MAX},queue{UINT32_MAX};
    std::int64_t x{},y{};
    std::string action,before,target;
    std::shared_ptr<Observation> observation;
    std::uint32_t dismantle_finish{UINT32_MAX};
    std::optional<std::vector<std::uint32_t>> baseline_roster;
    bool coordinate_readable{};
    charge::Snapshot funds;
    nlohmann::json quote;
};
nlohmann::json Page(std::uintptr_t base,std::uint32_t country,const nlohmann::json& parameters,bool submission,
    bool dismantle=false,bool abort=false);
nlohmann::json Prepare(std::uintptr_t base,std::uint32_t country,const nlohmann::json& parameters,
    std::uintptr_t& command);
bool Decode(std::uintptr_t base,std::uint32_t country,std::uintptr_t command,nlohmann::json& arguments);
bool Capture(std::uintptr_t base,std::uint32_t country,const nlohmann::json& arguments,Witness& witness);
bool Receipt(std::uintptr_t base,std::uint32_t country,Witness& witness,nlohmann::json& effect);
nlohmann::json Follow(std::uintptr_t base,std::uint32_t country,const Witness& witness);
class Watch {
public:
    nlohmann::json Start(std::uintptr_t base,std::uint32_t country,std::uint64_t scope,std::string_view operation,
        const nlohmann::json& arguments,const std::function<bool()>& live);
    void Sample(std::uintptr_t base,std::uint32_t country,std::uint64_t scope,std::string_view date,nlohmann::json& events);
private:
    struct Record {
        std::uint64_t scope;
        std::string operation;
        Witness witness;
        nlohmann::json last;
        std::string last_uncertain_day;
        unsigned uncertain_days{};
    };
    std::vector<Record> orders_;
};
}
fleet_native::Result Cancel(std::uintptr_t base,std::uint32_t country,std::uint32_t fleet,
                            std::uint32_t native_order_id) noexcept;
bool PrepareCancel(std::uintptr_t base,std::uint32_t country,std::uint32_t fleet,
                   std::uint32_t native_order_id,std::uintptr_t& command) noexcept;
bool QueueCancellationProfile(std::uintptr_t base) noexcept;
fleet_native::Result CancelMove(std::uintptr_t base,std::uint32_t country,std::uint32_t fleet,
                               std::uint32_t native_order_id,std::uintptr_t* paired=nullptr) noexcept;
std::optional<bool> Applicable(std::uintptr_t base, std::uint32_t country, std::uint32_t fleet);
nlohmann::json Options(std::uintptr_t base, std::uint32_t country, std::uint32_t fleet,
                       std::uint32_t system, bool append = false);
nlohmann::json BodyOptions(std::uintptr_t base,std::uint32_t country,std::uint32_t fleet,
                           std::uint32_t system,bool append,std::uint32_t planet);
fleet_native::Result ExecuteBody(std::uintptr_t base,std::uint32_t country,std::uint32_t fleet,
                               std::uint32_t system,std::string_view type,std::uint32_t planet,bool append) noexcept;
bool PreparePairedBody(std::uintptr_t base,std::uint32_t country,std::uint32_t fleet,std::uint32_t system,
                       std::string_view type,std::uint32_t planet,std::uintptr_t& out,nlohmann::json& quote,
                       bool append,bool replace);

// The fleet guard owns queue policy and session locks. This operation re-resolves
// the builder, menu item and placement, then executes at most one native command.
fleet_native::Result Execute(std::uintptr_t base, std::uint32_t country, std::uint32_t fleet,
                             std::uint32_t system, std::string_view type, std::uint32_t toward,
                             bool append) noexcept;

} // namespace ai_player::special_native
