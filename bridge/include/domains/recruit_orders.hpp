#pragma once
#include "domains/recruit.hpp"
#include "core/authority.hpp"
#include "core/order_metrics.hpp"
#include <functional>
#include <optional>
#include <map>

namespace ai_player::recruit {
using Address=std::uintptr_t;
using Ref=std::uint32_t;
using Json=nlohmann::json;
struct Ticket {
    Ref country{},planet{},colony{},species{},queue{},item=UINT32_MAX;
    Address type{},payload{},world{};
    std::atomic<Ref> born{UINT32_MAX};
    std::atomic<bool> conflict{};
};
bool HasActiveOrder(Address base,Ref country) noexcept;
bool HasOrder(Address base,Ref country,Ref queue) noexcept;
bool Install(Address base) noexcept;
void Remove() noexcept;
bool Available(Address base) noexcept;
#ifdef M56_PRODUCTION
void BindValidation(Address image) noexcept;
const char* PrepareMultiplayer(Address image,Ref c,const Json& args,Address& command,Json& out);
void BirthReceipts(Json& events);
void Delivery(Address b,Ref c,Json& op,const Json& remote);
#endif
class Orders {
    struct Order {
        std::shared_ptr<Ticket> ticket;
        Json receipt;
        std::optional<Ref> missing_since;
        order_metrics::Stamp metrics;
    };
    std::map<std::pair<Ref,std::string>,Order> orders;
    std::string scope;
public:
    void Sync(const std::string& session);
    Json Submit(Address base,Ref country,const Json& params,const std::function<bool()>& live);
    void Sample(Address base,Ref country,const std::string& date,Json& events);
    Json Read(Ref country,Ref planet,const std::string& token) const;
};
}
