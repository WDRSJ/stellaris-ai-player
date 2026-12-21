#pragma once
#include "sdk/access.hpp"
#include <atomic>
#include <memory>

namespace ai_player::authority {
// One writer connection for a session. Independent short-lived Lite readers
// never acquire this lease. Closing the writer invalidates it on every thread.
using Connection = std::shared_ptr<std::atomic_bool>;
struct Lifetime {
    const Connection open=std::make_shared<std::atomic_bool>(true);
    Lifetime()=default;
    Lifetime(const Lifetime&)=delete;
    ~Lifetime() { open->store(false,std::memory_order_release); }
};
inline bool Live(const Connection& c) noexcept {
    return c && c->load(std::memory_order_acquire);
}
inline bool ComputerControlled(std::uintptr_t country) noexcept {
    std::uint32_t count{};
    return country && engine::Read(country+0x361C,count) && !count;
}
inline bool Actor(std::uintptr_t base,std::uint32_t id,std::uintptr_t country) noexcept {
    return base && id!=engine::InvalidId && country &&
        engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,id)==country && ComputerControlled(country);
}
inline bool OwnFleet(std::uintptr_t base,std::uint32_t country,std::uint32_t fleet) noexcept {
    const auto f=engine::Resolve(base,sdk::db::CFleet,sdk::rt::CFleet_id,fleet);
    std::uint32_t owner{},controller{};
    return f && engine::Read(f+0x448,controller) && controller==country &&
        engine::Read(f+0x44C,owner) && owner==country &&
        Actor(base,country,engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,country));
}
}
