#pragma once
#include "domains/native_setting.hpp"

// Plain reference commands on the 4.6.2 SDK. Table, validation and execution
// entries are shared by SP preparation and the actual paired observers.
namespace ai_player::field_orders {
using namespace native_setting;
namespace cmd = sdk::cmd;
enum Op : unsigned { Leave, Track, Pin, Buy, Sell, Store, Display, Toggle, Unlock, Cancel, Cull, Critter };
struct Spec {
    const char* action;
    Ptr table, factory, destroy, check, run, bytes;
};
inline constexpr Spec Profiles[]{
    {"leave_archaeological_site",cmd::leave_archaeological_site_command::kVtableRva,cmd::leave_archaeological_site_command::kFactoryRva,0x1cafd0,0x7997e0,0x799720,0x83485708245c8948ULL},
    {"track_first_contact",cmd::track_first_contact_command::kVtableRva,cmd::track_first_contact_command::kFactoryRva,0x1caf90,0x154e340,0x154e480,0x4801e0bc81058b4cULL},
    {"pin_first_contact",cmd::pin_first_contact_command::kVtableRva,cmd::pin_first_contact_command::kFactoryRva,0x1caf90,0x154e340,0x154e2e0,0x4801e0be21058b4cULL},
    {"configure_auto_buy",cmd::update_auto_buy_settings::kVtableRva,cmd::update_auto_buy_settings::kFactoryRva,0x1cafd0,0xb9ccd0,0xb9cf20,0x83485708245c8948ULL},
    {"sell_specimen",cmd::sell_specimen::kVtableRva,cmd::sell_specimen::kFactoryRva,0x1cafd0,0xb9bf30,0xb9bc00,0x8d4860ec83485540ULL},
    {"store_specimen",cmd::move_specimen_to_storage::kVtableRva,cmd::move_specimen_to_storage::kFactoryRva,0x1cafd0,0xb9c2e0,0xb9c140,0x74894808245c8948ULL},
    {"display_specimen",cmd::move_specimen_from_storage::kVtableRva,cmd::move_specimen_from_storage::kFactoryRva,0x1cafd0,0xb9c7e0,0xb9c710,0x83485708245c8948ULL},
    {"toggle_exhibit",cmd::toggle_activate_exhibit::kVtableRva,cmd::toggle_activate_exhibit::kFactoryRva,0x1caf90,0xb9bab0,0xb9ba10,0x83485708245c8948ULL},
    {"unlock_exhibit",cmd::unlock_exhibit::kVtableRva,cmd::unlock_exhibit::kFactoryRva,0x1caf90,0xb9b600,0xb9b340,0x8d4860ec83485540ULL},
    {"cancel_special_project",cmd::cancel_project_command::kVtableRva,cmd::cancel_project_command::kFactoryRva,0x1cafd0,0x78b4e0,0x78b2e0,0x6c894808245c8948ULL},
    {"configure_auto_culling",cmd::update_auto_culling_settings::kVtableRva,cmd::update_auto_culling_settings::kFactoryRva,0x781640,0xb9ccd0,0xb9cd80,0x83485708245c8948ULL},
    {"cull_vivarium_critter",cmd::cull_vivarium_critter::kVtableRva,cmd::cull_vivarium_critter::kFactoryRva,0x1cafd0,0xb9c9e0,0xb9caf0,0x83485708245c8948ULL}
};
using Proof = std::function<bool(J&)>;
bool Profile(Ptr,std::string_view);
bool Prepare(Ptr,Id,const J&,Ptr&,J&);
bool Decode(Ptr,Id,Ptr,J&);
Proof Observe(Ptr,Id,const J&);
std::string Execute(Ptr,Id,const J&,J&,const std::function<bool()>&);
J Archive(Ptr,Id,Id,Id,bool vivarium=false);
}
