#pragma once
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <nlohmann/json.hpp>

namespace ai_player::event_source { struct Row; }
namespace ai_player::event_options {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
bool Profile(Ptr base) noexcept;
// Caller supplies a live, owned, unresolved event and its current original scope.
// Paged rows contain original indices, never the ordinal on the filtered page.
nlohmann::json Details(Ptr base,Ptr event,Ptr scope,bool primary,Id offset,Id limit,bool allowDialog=false);
// Read-only title and description on a freshly verified receiver row. Does
// not inspect choices, handle effects or turn metadata into an order target.
nlohmann::json Header(Ptr base,const event_source::Row& row);
nlohmann::json DialogResponse(Ptr base,const event_source::Row& row);
// Archaeology uses its panel's option flag and after-effect tooltip owner.
nlohmann::json SiteDetails(Ptr base,Ptr event,Ptr scope,Id offset,Id limit);
bool SiteLegal(Ptr base,Ptr event,Ptr scope,Id index) noexcept;
std::optional<std::string> SiteArchiveText(Ptr base,Ptr event,Ptr scope,Id index);
// The espionage chapter panel uses its own potential flags and stores
// an effects-only archive even though the hover hint includes conditions.
nlohmann::json SpyDetails(Ptr base,Ptr event,Ptr scope,Id offset,Id limit,
    const std::function<bool(Id)>& nativeSelection={});
bool SpyLegal(Ptr base,Ptr event,Ptr scope,Id index) noexcept;
std::optional<std::string> SpyArchiveText(Ptr base,Ptr event,Ptr scope,Id index);
// No localization, JSON, cached scopes or effect previews in the worker check.
bool Legal(Ptr base,Ptr event,Ptr scope,bool primary,Id index,bool dialog=false) noexcept;
// Do not delay forced outcomes or menu-only interactions on the AI worker.
bool ChoiceAvailable(Ptr base,Ptr event,Ptr scope) noexcept;
}

