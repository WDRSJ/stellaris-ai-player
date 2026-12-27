#pragma once
#include "core/operations.hpp"
#include "core/authority.hpp"
#include <filesystem>
#include <array>

namespace ai_player::m56::p0 {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
void install(Ptr image,bool host,bool construction,bool research,
             std::uint64_t localUser=0,std::uint64_t remoteUser=0) noexcept;
void pump(const std::filesystem::path& finish) noexcept;
void boundary(Ptr image) noexcept;
struct NativeStep {
    Id serial,hours,step;
    std::array<Id,2> members,progress;
};
bool interior(Ptr image,const NativeStep&) noexcept;
bool advance(Ptr image,const NativeStep&,std::array<Id,11>&) noexcept;
void inbox(const J& packet);
J outbox();
J snapshot();
// Drop a transport lease while retaining the native epoch, command receipts
// and the original handback route. The next round-trip must echo a new pulse.
void transport_gap() noexcept;
std::uint64_t transport_lease_ms() noexcept;
void dispatch(Ptr image) noexcept;
void invalidate() noexcept;
bool held(Id country,unsigned domain) noexcept;
bool intercept(Id country,unsigned domain) noexcept;
bool events_held(Id country) noexcept;
void strategy_fault(const char* reason) noexcept;
bool can_submit(Id country,unsigned domain) noexcept;
J inspectBusiness(Ptr image,const std::string& session,Id country,const std::string& method,const J& selection=nullptr);
bool hasDomainAction(Ptr image,const std::string& session,Id country,std::string_view action);
bool hasSpecialUpgrade(Ptr image,const std::string& session,Id country,std::string_view action="upgrade");
bool hasGarrisonActions(Ptr image,const std::string& session,Id country,std::string_view action);
bool hasExploration(Ptr image,const std::string& session,Id country,std::string_view method,std::string_view action);
bool hasSiteChoices(Ptr image,const std::string& session,Id country,bool rift=false);
J status(Ptr image,const std::string& session);
J request(Ptr image,const std::string& session,const J& req,Operations& ledger,const authority::Connection& writer);
}
