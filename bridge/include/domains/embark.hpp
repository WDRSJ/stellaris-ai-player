#pragma once
#include "core/army_receipts.hpp"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>
#include <nlohmann/json.hpp>

namespace ai_player::embark {
const char* ProfileFailure(std::uintptr_t base,bool retreat=false) noexcept;
bool Profile(std::uintptr_t base) noexcept;
bool RetreatProfile(std::uintptr_t base) noexcept;
nlohmann::json Retreat(std::uintptr_t base,std::uint32_t country,std::uint32_t army,
    std::uint32_t planet,std::uint32_t combat,const std::function<bool()>& live);
// Only for the synchronous main-thread write path. The caller owns the
// per-session lock against replay after an uncertain execution.
nlohmann::json Submit(std::uintptr_t base,std::uint32_t country,std::uint32_t army,
    std::uint32_t planet,const std::function<bool()>& live);

namespace garrison {
inline constexpr std::size_t PairedManifestLimit=m56::army_receipts::Limit;
inline constexpr std::size_t SoloManifestLimit=m56::army_receipts::Limit;
struct Witness {
    std::uintptr_t state{},actor{},planet_object{},colony_object{};
    std::uint32_t planet{UINT32_MAX},colony{UINT32_MAX},hours{};
    std::vector<std::uint32_t> before,owned,targets;
    std::vector<std::uintptr_t> target_objects;
};
bool DisbandProfile(std::uintptr_t base) noexcept;
bool Decode(std::uintptr_t base,std::uint32_t country,std::uintptr_t command,bool disband,nlohmann::json& arguments);
bool Capture(std::uintptr_t base,std::uint32_t country,const nlohmann::json& arguments,Witness& witness);
bool Result(std::uintptr_t base,std::uint32_t country,bool disband,const Witness& witness,nlohmann::json& effect);
nlohmann::json FollowDisband(std::uintptr_t base,std::uint32_t country,const Witness& witness);
nlohmann::json Prepare(std::uintptr_t base,std::uint32_t country,const nlohmann::json& parameters,
    std::uintptr_t& command,nlohmann::json& normalized,bool paired=false);
nlohmann::json Options(std::uintptr_t base,std::uint32_t country,std::uint32_t planet,std::uint32_t army,
    bool canSubmit,bool paired=false);
class Watch {
public:
    nlohmann::json Submit(std::uintptr_t base,std::uint32_t country,std::uint64_t scope,std::string_view operation,
        const nlohmann::json& parameters,const std::function<bool()>& live);
    void Sample(std::uintptr_t base,std::uint32_t country,std::uint64_t scope,std::string_view date,nlohmann::json& events);
private:
    struct Pending {
        std::uint64_t scope;
        std::string operation;
        Witness witness;
        bool disband{};
        bool skip_publication_frame{true};
        unsigned samples{};
        nlohmann::json assignments=nlohmann::json::array();
    };
    std::vector<Pending> pending_;
    struct Publication {
        std::uint64_t scope;
        std::string operation;
        std::uint32_t planet,colony;
        nlohmann::json assignments;
    };
    std::vector<Publication> publications_;
};
}
}
