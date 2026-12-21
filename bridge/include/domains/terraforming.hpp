#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

#include "domains/charge_readback.hpp"

namespace ai_player::terraforming {
bool IsQuery(const nlohmann::json& parameters);
bool IsAction(std::string_view action);
nlohmann::json Read(std::uintptr_t image,std::uint32_t country,const nlohmann::json& parameters,
    std::uint32_t offset,std::uint32_t limit,bool allow_start,bool allow_cancel);

struct Witness {
    std::uintptr_t process{};
    std::uint32_t planet{},link{UINT32_MAX};
    std::int64_t progress{},total{};
    std::string original_class,target_class;
    charge::Snapshot resources;
    nlohmann::json quote;
};

bool PreparePaired(std::uintptr_t image,std::uint32_t country,const nlohmann::json& parameters,
    std::uintptr_t& command,nlohmann::json& normalized,nlohmann::json& receipt);
bool DecodePaired(std::uintptr_t image,std::uint32_t country,std::uintptr_t command,bool cancel,nlohmann::json& parameters);
bool Capture(std::uintptr_t image,std::uint32_t country,const nlohmann::json& parameters,Witness& witness);
bool Receipt(std::uintptr_t image,std::uint32_t country,bool cancel,Witness& witness,nlohmann::json& effect);
nlohmann::json Follow(std::uintptr_t image,std::uint32_t country,Witness& witness);

class Watch {
public:
    nlohmann::json Order(std::uintptr_t image,std::uint32_t country,std::uint64_t order_scope,
        std::string_view date,const std::string& operation,const nlohmann::json& parameters,
        const std::function<bool()>& live,nlohmann::json& events);
    void Sample(std::uintptr_t image,std::uint32_t country,std::uint64_t order_scope,std::string_view date,
        nlohmann::json& events);
private:
    struct Active {
        std::uint32_t country{},planet{},link{};
        std::uint64_t scope{};
        std::uintptr_t process{};
        std::string target,before;
        std::int64_t progress{},total{};
        nlohmann::json debit=nullptr;
    };
    std::map<std::string,Active> active_;
};
}
