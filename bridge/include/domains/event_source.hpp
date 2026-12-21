#pragma once
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>

namespace ai_player::event_source {
using Id=std::uint32_t;
using Ptr=std::uintptr_t;
inline constexpr Id SelectionHistoryLimit=1048576;
// AAC9xx executes options for both kinds of primary country events.
// AACA9F and AACAAC branch only *after* the selected effects and native
// after-block. Hidden events (52A03A) and unfamiliar kinds stay native.
enum class Definition : std::uint8_t { ordinary, special, automatic, unreadable };
template<class Reader>
inline Definition Classify(Ptr event,Reader read) noexcept {
    Id kind{};
    if(!event||!read(event+0xb8,kind))return Definition::unreadable;
    if(kind>1)return Definition::automatic;
    bool marked=kind!=0;
    for(auto offset:{0x6acu,0x6adu,0x6afu,0x6b0u,0x6b1u,0x6b2u,0x6b3u}){
        std::uint8_t flag{};
        if(!read(event+offset,flag)||flag>1)return Definition::unreadable;
        if(flag&&offset==0x6af)return Definition::automatic;
        marked|=flag!=0;
    }
    return marked?Definition::special:Definition::ordinary;
}
// 9F974A/51 set these fields before AACA81. Dialog options skip
// history and removal. Only a verified 4EB entry can remain addressable.
template<class Reader>
inline bool DialogSelected(Ptr object,Ptr event,Id& chosen,Reader read) noexcept{
    Id total{};Ptr list{},option{};std::uint8_t flag{};
    return object&&event&&read(object+0x194,chosen)&&read(event+0x634,total)&&total<=64&&chosen<total&&
        read(event+0x628,list)&&list&&read(list+16*chosen,option)&&option&&read(option+0x4eb,flag)&&flag==1;
}
struct Subject {
    std::uint64_t kind{};
    Id id{UINT32_MAX};
    Id fleet{UINT32_MAX};
    bool operator==(const Subject&)const=default;
};
const char* SubjectKind(std::uint64_t kind)noexcept;
struct Row {
    Id id{},country{},definition{},date{};
    Ptr open{},event{},scope{};
    bool primary{};
    std::string key;
    bool timed{},special{};
    Id dialog{UINT32_MAX};
    Subject subject{};
    bool operator==(const Row&) const = default;
};
struct History {
    Id human{},option{};
    bool operator==(const History&) const = default;
};
struct Page {
    Id last_id{},now{},unresolvedSubjects{},unaddressableOptions{};
    std::map<Id,Row> open;
    // Visible primary records without an addressable choice. Never feed
    // these into admission, automatic deferral or command construction.
    std::map<Id,Row> metadata;
    // Internal cross-checks only. Neither structure has country attribution.
    std::map<Id,History> history;
    std::set<Id> present;
    bool operator==(const Page&) const = default;
};
bool Profile(Ptr base) noexcept;
std::optional<Page> Read(Ptr base,Id country);
// Only the single-player watch needs selection records for closed instances.
// The caller supplies ids already attributed to this binding and country.
std::optional<Page> ReadTracked(Ptr base,Id country,const std::set<Id>& tracked);
// The multiplayer caller must already hold a live, scoped P0 binding.
// SP callers retain an explicit SP-only idler check.
std::optional<Page> ReadMultiplayer(Ptr base,Id country);
bool MultiplayerScope(Ptr base,Ptr scope,Id country) noexcept;
bool MultiplayerRecheck(Ptr base,const Row& row) noexcept;
// For the native AI worker. No allocation, lock, game call or UI access.
bool CountryScopeMatches(Ptr base,Ptr scope,Id country) noexcept;
// For a recipient-owned primary instance or a copy of that same scope.
// A subject reference alone is not evidence of receipt by the country.
bool OwnedSubject(Ptr base,Ptr scope,Id country,bool multiplayer,Subject& result)noexcept;
bool CopiedSubject(Ptr base,Ptr scope,const Row& row,bool multiplayer)noexcept;
bool Recheck(Ptr base,const Row& row) noexcept;
// At the verified per-instance AI chooser only. Capture the same identity
// as the main-thread page even if that page has not been sampled yet.
std::optional<Row> First(Ptr base,Id country,Ptr object,Id& now);
}
