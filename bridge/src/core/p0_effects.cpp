#include "core/p0_effects.hpp"
#include "core/p0.hpp"
#include "core/p0_business.hpp"
#include "domains/fleet_automation.hpp"
#include "core/m56_evidence.hpp"
#include "core/treaties.hpp"
#include "domains/diplomatic_membership.hpp"
#include "core/settlement.hpp"
#include "domains/embark.hpp"
#include "domains/archaeology.hpp"
#include "domains/navigation.hpp"
#include "domains/design_draft.hpp"
#include "domains/design_blank.hpp"
#include "domains/design_pair.hpp"
#include "domains/design_cancellation.hpp"
#include "domains/starbase.hpp"
#include "domains/design_commit.hpp"
#include "domains/armies.hpp"
#include "domains/force_orders.hpp"
#include "domains/first_contact.hpp"
#include "domains/diplomatic_action.hpp"
#include "domains/reinforcement.hpp"
#include "domains/invasion.hpp"
#include "domains/fleet_attack.hpp"
#include "domains/fleet_group.hpp"
#include "domains/move_receipt.hpp"
#include "domains/science_leader.hpp"
#include "domains/leader_orders.hpp"
#include "domains/spy_orders.hpp"
#include "domains/galactic_orders.hpp"
#include "domains/template_retrofit.hpp"
#include "domains/system_restriction_action.hpp"
#include "domains/auto_research_action.hpp"
#include "domains/additional_orders.hpp"
#include "domains/spy_event.hpp"
#include "domains/charge_readback.hpp"
#include "domains/construction_native.hpp"
#include "domains/colony_statistics.hpp"
#include "domains/economy_research.hpp"
#include "domains/tradition_quote.hpp"
#include "domains/claims.hpp"
#include "domains/colonizer_build.hpp"
#include "domains/colonization.hpp"
#include "domains/special_native.hpp"
#include "domains/action_orders.hpp"
#include "domains/special_entity.hpp"
#include "domains/special_receipt.hpp"
#include "domains/terraforming.hpp"
#include "domains/relics.hpp"
#include "domains/reform_limits.hpp"
#include "domains/discoveries.hpp"
#include "domains/empire_choices.hpp"
#include "domains/event_chains.hpp"
#include "domains/situation_log.hpp"
#include "domains/council_agenda.hpp"
#include "domains/army_settings.hpp"
#include "domains/design_remove.hpp"
#include "domains/empire_reforms.hpp"
#include "domains/war_actions.hpp"
#include "domains/world.hpp"
#include "domains/diplomatic_inbox.hpp"
#include <algorithm>
#include <cstdio>
#include <intrin.h>
#include <deque>
#include <MinHook.h>
#include <map>
#include <set>

namespace ai_player::m56::effects {
namespace {
using engine::Read;
using engine::Resolve;
using engine::Pointer;
using engine::InvalidId;
using namespace sdk::ent;
namespace dr=diplomatic_receipts;
namespace cmd=sdk::cmd;
struct Profile {Ptr table,check,run,bytes;};
constexpr std::array originalLayouts{
    Profile{cmd::diplo_action_propose_command::kVtableRva,0xAFFBF0,0xAFFAE0,0x74d2854820518b48ULL},
    Profile{cmd::diplo_action_respond_command::kVtableRva,0xAFFDA0,0xAFFC60,0x4c0285a581158b48ULL},
    Profile{cmd::add_system_claim_command::kVtableRva,0x798320,0x798330,0x000080ec81485540ULL},
    Profile{cmd::remove_system_claim_command::kVtableRva,0x798950,0x798CA0,0x83485708245c8948ULL},
    Profile{cmd::assign_leader_command::kVtableRva,0x1ED5A60,0x1ED59F0,0x5d158b4838ec8348ULL},
    Profile{cmd::move_army_to_orbit_command::kVtableRva,0x1EE2680,0x1EE1CF0,0x4154415756535540ULL},
    Profile{cmd::fleet_land_armies_command::kVtableRva,0xB54250,0xB53FD0,0x6c894810245c8948ULL},
    Profile{cmd::fleet_combat_emergency_ftl_command::kVtableRva,0xB5A510,0xB5A4C0,0x48027fd6d9158b48ULL},
    Profile{cmd::reinforce_fleet_command::kVtableRva,0xB64540,0xB64AE0,0x5541544157565540ULL},
    Profile{cmd::split_fleet_template_command::kVtableRva,0xB64F70,0xB65020,0x41575608244c8948ULL},
    Profile{cmd::merge_fleets_command::kVtableRva,0xB5C620,0xB5C4C0,0x4156415441575540ULL},
    Profile{cmd::fleet_upgrade_design_command::kVtableRva,0xB54620,0xB54370,0x74894810245c8948ULL},
    Profile{cmd::queue_fleet_order_command::kVtableRva,0xB5F180,0xB5F0A0,0x83485708245c8948ULL},
    Profile{cmd::follow_command::kVtableRva,0xB62B30,0xB62A80,0x74894808245c8948ULL},
    Profile{cmd::build_megastructure_command::kVtableRva,0xB63670,0xB63900,0x74894808245c8948ULL},
    Profile{cmd::add_buildable_to_queue_command::kVtableRva,0xBDC3B0,0xBDC470,0},
    Profile{0x2587a28,0x7904c0,0x790470,0x4c02bc9d71158b48ULL},
    Profile{0x25880f8,0x78dea0,0x78ddd0,0x83485708245c8948ULL},
    Profile{0x25b7b98,0xbdcbc0,0xbdcb00,0x480277d641158b48ULL},
    Profile{0x25b7ae0,0xbdcdf0,0xbdcd20,0x480277d421158b48ULL},
    Profile{0x25b7970,0xbdd260,0xbdd190,0x480277cfb1158b48ULL},
    Profile{0x25333d8,0x796a20,0x796a90,0x8d4860ec83485540ULL},
    Profile{0x2585e80,0x79c1f0,0x79c2b0,0x8d4870ec83485540ULL},
    Profile{cmd::activate_ascension_perk_command::kVtableRva,0x796c30,0x796ca0,0x4c02bc3541158b48ULL},
    Profile{cmd::create_or_update_ship_design::kVtableRva,0x1ECF870,0x1ECF220,0x74894808245c8948ULL},
    Profile{cmd::research_anomaly_order::kVtableRva,0xB58DF0,0xB58AA0,0x8b4830ec83485340ULL},
    Profile{cmd::cast_vote_command::kVtableRva,0xBA3020,0xBA2ED0,0x6c894808245c8948ULL},
    Profile{cmd::auto_ship_design_command::kVtableRva,0x1ED0980,0x1ED08F0,0x83485708245c8948ULL},
    Profile{cmd::fleet_cancel_order::kVtableRva,0xB539D0,0xB53930,0x4c02804269158b48ULL},
    Profile{cmd::create_fleet_command::kVtableRva,0xB59350,0xB59160,0x74894808245c8948ULL},
    Profile{cmd::market_buy_resource_command::kVtableRva,0x1EDC2D0,0x1EDC340,0x6c894810245c8948ULL},
    Profile{cmd::market_sell_resource_command::kVtableRva,0x1EDC640,0x1EDC6C0,0x6c894810245c8948ULL},
    Profile{cmd::add_monthly_trade_command::kVtableRva,0x1EDC960,0x1EDD160,0x3d8020ec83485340ULL},
    Profile{cmd::update_monthly_trade_command::kVtableRva,0x1EDD250,0x1EDD3F0,0x83485708245c8948ULL},
    Profile{cmd::remove_monthly_trade_command::kVtableRva,0x1C9600,0x1EDD1D0,0x3d8020ec83485340ULL},
    Profile{cmd::add_design_to_fleet_template_command::kVtableRva,0x1EE3270,0x1EE31D0,0x74894810245c8948ULL},
    Profile{cmd::remove_design_from_fleet_template_command::kVtableRva,0x1EE3690,0x1EE35F0,0x74894810245c8948ULL},
    Profile{cmd::toggle_building_enabled_command::kVtableRva,0x784950,0x784860,0x83485708245c8948ULL},
    Profile{cmd::destroy_building_command::kVtableRva,0x784FB0,0x785170,0x4c02bd5211158b48ULL},
    Profile{cmd::downgrade_building_command::kVtableRva,0x784FB0,0x784EF0,0x4c02bd5491158b48ULL},
    Profile{cmd::destroy_district_command::kVtableRva,0x7852A0,0x785230,0x8b4830ec83485340ULL},
    Profile{cmd::enact_decision_planet_command::kVtableRva,0x781EC0,0x781670,0x4154415756535540ULL},
    Profile{cmd::add_edict_command::kVtableRva,0x78F900,0x78F7F0,0x38ec834855415340ULL},
    Profile{cmd::remove_edict_command::kVtableRva,0x78FE80,0x78FD70,0x38ec834855415340ULL},
    Profile{cmd::change_job_priority_command::kVtableRva,0x785890,0x7857C0,0x4c02bd4a71158b48ULL},
    Profile{cmd::change_job_automated_workforce_limit_command::kVtableRva,0x785C00,0x785B30,0x4c02bd4701158b48ULL},
    Profile{cmd::set_favorite_job_command::kVtableRva,0x785E30,0x785DE0,0x4c02bd45a1158b48ULL},
    Profile{cmd::increase_planetary_ascension_tier::kVtableRva,0x786770,0x786150,0x5641554154415540ULL},
    Profile{cmd::resettle_pop_command::kVtableRva,0x1ED2470,0x1ED1B40,0x5641554154415540ULL},
    Profile{cmd::set_colony_type_command::kVtableRva,0x783640,0x7835C0,0x83485708245c8948ULL},
    Profile{cmd::dismantle_starbase_component_command::kVtableRva,0x1ed4010,0x1ed3f60,0x83485708245c8948ULL},
    Profile{cmd::set_species_right_command::kVtableRva,0x796f20,0x797020,0x74894810245c8948ULL},
    Profile{cmd::defensive_platforms_upgrade_design::kVtableRva,0x1ed45b0,0x1ed4350,0x57565508245c8948ULL},
    Profile{cmd::start_terraformation::kVtableRva,0x784560,0x784260,0x4c02bd60f9158b48ULL},
    Profile{cmd::cancel_terraformation::kVtableRva,0x784670,0x784570,0x4c02bd5de9158b48ULL},
    Profile{cmd::upgrade_megastructure_command::kVtableRva,0x7963d0,0x796470,0x8d4870ec83485540ULL},
    Profile{cmd::dismantle_megastructure_command::kVtableRva,0x1ed4f10,0x1ed4ea0,0x83485708245c8948ULL},
    Profile{cmd::abort_dismantle_megastructure_command::kVtableRva,0x1ed5100,0x1ed5090,0x8b4820ec83485340ULL},
    Profile{cmd::activate_relic_command::kVtableRva,0x799020,0x799170,0x38ec834857415340ULL},
    Profile{cmd::set_council_agenda_command::kVtableRva,0x790260,0x790150,0x38ec834855415340ULL},
    Profile{cmd::finish_agenda_command::kVtableRva,0x78cd70,0x78c840,0x74894808245c8948ULL},
    Profile{cmd::early_finish_agenda_command::kVtableRva,0x78d440,0x78ce00,0x74894808245c8948ULL},
    Profile{cmd::research_project_command::kVtableRva,0x78b100,0x78ae10,0x6c894810245c8948ULL},
    Profile{cmd::excavate_archaeological_site_fleet_order_command::kVtableRva,0xb5e8b0,0xb5e760,0x83485710245c8948ULL},
    Profile{cmd::collect_data_fleet_order_command::kVtableRva,0xb5def0,0xb5d5d0,0x56535508244c8948ULL},
    Profile{cmd::toggle_restricted_system_command::kVtableRva,system_restriction::Check,system_restriction::Run,system_restriction::RunBytes},
    Profile{cmd::auto_research_technology_command::kVtableRva,auto_research::Check,auto_research::Run,auto_research::RunBytes},
    Profile{cmd::toggle_deploy_in_orbit_command::kVtableRva,0x785470,0x785410,0x4802bd4f49158b48ULL},
    Profile{cmd::toggle_include_in_army_builder_command::kVtableRva,0x785640,0x7855e0,0x4802bd4da1158b48ULL},
    Profile{cmd::remove_ship_design::kVtableRva,design_remove::Check,design_remove::Run,0x8b4820ec83485340ULL},
    Profile{cmd::fleet_orbit_planet::kVtableRva,0xb53f50,0xb53c20,0x57565520245c8948ULL},
    Profile{cmd::use_bypass_command::kVtableRva,0xb63f50,0xb63e50,0x74894810245c8948ULL},
    Profile{cmd::explore_bypass_command::kVtableRva,0xb63be0,0xb63b20,0x74894810245c8948ULL},
    Profile{cmd::disband_army_command::kVtableRva,0x1ee1a90,0x1ee11f0,0x4154415756535540ULL},
    Profile{cmd::set_site_event_expired_command::kVtableRva,0x799340,0x7992f0,0x4c02bc0e09158b48ULL},
    Profile{cmd::create_species_mod_template_command::kVtableRva,0x1EDB4F0,0x1EDB5A0,0x6c894808245c8948ULL},
    Profile{cmd::update_species_mod_template_command::kVtableRva,0x1EDB720,0x1EDB960,0x74894810245c8948ULL},
    Profile{cmd::delete_species_mod_template_command::kVtableRva,0x1EDB720,0x1EDB7B0,0x8b4820ec83485340ULL},
    Profile{cmd::create_species_mod_special_project::kVtableRva,0x1EDBD90,0x1EDBB40,0x74894808245c8948ULL},
    Profile{cmd::change_government::kVtableRva,0x78BBF0,0x78B860,0x83485708245c8948ULL},
    Profile{cmd::fleet_cancel_orders::kVtableRva,0xB53850,0xB535C0,0x6c894808245c8948ULL},
    Profile{cmd::mia_command::kVtableRva,0xB63080,0xB62F30,0x74894818246c8948ULL},
    Profile{cmd::diplo_action_vote_command::kVtableRva,0xB000D0,0xAFFE80,0x6c894810245c8948ULL},
    Profile{cmd::diplo_action_set_defender_war_goal_command::kVtableRva,0xB002B0,0xB00140,0x8B4820EC83485340ULL},
    Profile{cmd::fire_leader_command::kVtableRva,0x78E5B0,0x78E430,0x83485708245C8948ULL},
    Profile{cmd::add_trait_from_pool_command::kVtableRva,0x1ED6AB0,0x1ED65D0,0x8B4830EC83485640ULL},
    Profile{cmd::set_autopick_leader_traits_command::kVtableRva,0x78A5B0,0x78EA90,0x4802BCB751158B48ULL},
    Profile{cmd::change_leader_assignment_command::kVtableRva,0x1ED7040,0x1ED6FE0,0x4801483371058B4CULL},
    Profile{cmd::activate_astral_action_command::kVtableRva,0x79D1D0,0x79C960,0x5641554154415540ULL},
    Profile{cmd::artifact_action_command::kVtableRva,0x799EC0,0x799A70,0x5641554154415540ULL},
    Profile{cmd::shroud_delve::kVtableRva,0x1ED7740,0x1ED76B0,0x8B4820EC83485340ULL},
    Profile{cmd::select_active_tenet::kVtableRva,0x1ED9AB0,0x1ED9920,0x8D4860EC83485540ULL},
    Profile{cmd::reroll_tenets::kVtableRva,0x1EDA710,0x1EDA540,0x8D4860EC83485540ULL},
    Profile{cmd::ideology_action_command::kVtableRva,0x1ED8030,0x1ED7F70,0x83485708245C8948ULL},
    Profile{cmd::cancel_ideology_action_command::kVtableRva,0x1ED8930,0x1ED8240,0x74894808245C8948ULL},
    Profile{cmd::diplo_action_start_proxy_war_command::kVtableRva,0xB01720,0xB00810,0x4154415756535540ULL},
    Profile{cmd::track_event_chain_command::kVtableRva,0x153DE10,0x153DDB0,0x8B4820EC83485340ULL},
    Profile{cmd::pin_event_chain_command::kVtableRva,0x153DE10,0x154DC40,0x8B4820EC83485340ULL},
    Profile{cmd::set_default_species_right_command::kVtableRva,0x797300,0x797540,0x74894810245C8948ULL},
    Profile{cmd::reset_species_rights_command::kVtableRva,0x797B50,0x797D40,0x8B4820EC83485740ULL},
    Profile{cmd::set_default_species_command::kVtableRva,0x79D720,0x79D660,0x7D158B4828EC8348ULL},
    Profile{cmd::begin_uplifting_command::kVtableRva,0x790F90,0x790720,0x56535508244C8948ULL},
    Profile{cmd::research_anomalies::kVtableRva,0xB67BD0,0xB67640,0x6C894810245C8948ULL},
    Profile{cmd::create_espionage_operation_command::kVtableRva,0x1EE4510,0x1EE42F0,0x000080EC81485540ULL},
    Profile{cmd::destroy_espionage_operation_command::kVtableRva,0x1EE52F0,0x1EE4DC0,0x57565520245C8948ULL},
    Profile{cmd::set_espionage_operation_auto_accept_event_command::kVtableRva,0x1EE58D0,0x1EE5870,0x4C01474899158B48ULL},
    Profile{cmd::set_operation_event_expired_command::kVtableRva,0x1EE5620,0x1EE55D0,0x4C01474B39158B48ULL},
    Profile{cmd::propose_resolution_command::kVtableRva,0xba1b80,0xba18e0,0x4156415441575540ULL},
    Profile{cmd::support_proposed_resolution_command::kVtableRva,0xba3b80,0xba3a00,0x6c894808245c8948ULL},
    Profile{cmd::oppose_proposed_resolution_command::kVtableRva,0xba4430,0xba42b0,0x6c894808245c8948ULL},
    Profile{cmd::remove_support_for_proposed_resolution_command::kVtableRva,0xba4bd0,0xba4a50,0x6c894808245c8948ULL},
    Profile{cmd::withdraw_proposed_resolution_command::kVtableRva,0xba7270,0xba7180,0x3d8020ec83485340ULL},
    Profile{cmd::propose_emergency_measure_command::kVtableRva,0xba6a80,0xba69b0,0x3d8020ec83485340ULL},
    Profile{cmd::veto_resolution_command::kVtableRva,0xba61e0,0xba6040,0x8d4860ec83485540ULL},
    Profile{cmd::freeze_proposed_resolution_command::kVtableRva,0xba75b0,0xba7390,0x8d4870ec83485540ULL},
    Profile{cmd::end_senate_session_command::kVtableRva,0xba7ab0,0xba78d0,0x8d4870ec83485540ULL},
    Profile{cmd::join_community_command::kVtableRva,0xba52e0,0xba51f0,0x74894808245c8948ULL},
    Profile{cmd::leave_community_command::kVtableRva,0xba58d0,0xba57b0,0x74894808245c8948ULL},
    Profile{cmd::borrow_diplo_weight_for_resolution_command::kVtableRva,0x79b130,0x79b6a0,0x000080ec81485540ULL},
    Profile{cmd::pass_resolution_type_command::kVtableRva,0xba2b10,0xba2950,0x000080ec81485540ULL},
    Profile{cmd::retrofit_design_from_fleet_template::kVtableRva,0x1ee3cc0,0x1ee3bc0,0x6c894808245c8948ULL},
    Profile{cmd::set_home_base_command::kVtableRva,0xB65CF0,0xB65E50,0x8b4c20ec83485340ULL},
    Profile{cmd::set_astral_rift_event_effects_command::kVtableRva,0x1EE8F00,0x1EE8CE0,0x74894810245C8948ULL}
};
constexpr auto layouts=[]{
    std::array<Profile,originalLayouts.size()+additional::entries.size()> all{};
    std::size_t i{};
    for(auto row:originalLayouts)all[i++]=row;
    for(auto& d:additional::entries)all[i++]={d.table,d.check,d.run,d.bytes};
    return all;
}();
enum Kind:unsigned {Proposal,Reply,Add,Remove,Assign,Embark,Land,Retreat,Reinforce,Split,Merge,Upgrade,Service,Attack,Special,Yard,Policy,Hire,Cancel,Raise,Lower,Tradition,Situation,Perk,Design,Anomaly,Vote,AutoDesign,SpecialCancel,SplitShip,
    TradeBuy,TradeSell,TradeAdd,TradeUpdate,TradeRemove,TemplateAdd,TemplateRemove,
    ToggleBuilding,RemoveBuilding,DowngradeBuilding,RemoveDistrict,EnactDecision,EdictAdd,EdictRemove,JobLimit,AutomatedJobLimit,FavoriteJob,AscendColony,ResettlePop,SetDesignation,StationDismantle,SpeciesRight,
    PlatformUpgrade,TerraformStart,TerraformCancel,MegaUpgrade,MegaDismantle,MegaAbort,Relic,AgendaSelect,AgendaFinish,AgendaEarly,NationalProject,Excavation,CollectData,
    SystemRestriction,AutoResearch,ArmyDeploy,ArmyBuilder,DesignRemove,OrbitPlanet,UseBypass,ExploreBypass,Disband,SiteArchive,
    TemplateCreate,TemplateUpdate,TemplateDelete,TemplateApply,GovernmentReform,ClearFleet,GoMia,FederationVote,DefenderGoal,LeaderDismiss,LeaderTrait,LeaderAuto,LeaderTask,
    DiscoverAstral,DiscoverArtifact,ShroudDelve,TenetSelect,TenetReroll,IdeologyStart,IdeologyCancel,ProxyWar,ChainTrack,ChainPin,DefaultSpeciesRight,ResetSpeciesRights,SpeciesDefault,BeginUplift,SystemAnomaly,SpyStart,SpyCancel,SpyAuto,SpyArchive,
    GalPropose,GalSupport,GalOppose,GalRemoveSupport,GalWithdraw,GalEmergency,GalVeto,GalFreeze,GalEndSession,GalJoin,GalLeave,GalBorrow,GalFocus,RetrofitTemplate,HomeBase,RiftArchive,Additional,KindCount=Additional+additional::entries.size()};
static_assert(Additional==originalLayouts.size());
static_assert(layouts[Service].table==additional::killer.table&&layouts[Service].run==additional::killer.run&&
              layouts[Service].check==additional::killer.check&&layouts[Service].bytes==additional::killer.bytes);
static_assert(layouts[RiftArchive].table==cmd::set_astral_rift_event_effects_command::kVtableRva);
constexpr bool chapter(Kind k){return k==SiteArchive||k==RiftArchive;}
static_assert(layouts[HomeBase].table==cmd::set_home_base_command::kVtableRva);
static_assert(GalFocus-GalPropose+1==galactic_orders::Actions.size());
static_assert(layouts[SystemRestriction].table==cmd::toggle_restricted_system_command::kVtableRva);
static_assert(layouts[AutoResearch].table==cmd::auto_research_technology_command::kVtableRva);
static_assert(layouts[SpyArchive].table==cmd::set_operation_event_expired_command::kVtableRva);
static_assert(layouts[SpyStart].table==cmd::create_espionage_operation_command::kVtableRva&&
    layouts[SpyCancel].table==cmd::destroy_espionage_operation_command::kVtableRva&&
    layouts[SpyAuto].table==cmd::set_espionage_operation_auto_accept_event_command::kVtableRva&&
    SpyAuto-SpyStart+1==spy_orders::Actions.size());
static_assert(layouts[SystemAnomaly].table==cmd::research_anomalies::kVtableRva);
static_assert(layouts[BeginUplift].table==cmd::begin_uplifting_command::kVtableRva);
static_assert(layouts[SpeciesDefault].table==cmd::set_default_species_command::kVtableRva);
static_assert(layouts[DefaultSpeciesRight].table==cmd::set_default_species_right_command::kVtableRva&&
    layouts[ResetSpeciesRights].table==cmd::reset_species_rights_command::kVtableRva);
static_assert(layouts[ChainTrack].table==cmd::track_event_chain_command::kVtableRva&&
    layouts[ChainPin].table==cmd::pin_event_chain_command::kVtableRva);
static_assert(layouts[DiscoverAstral].table==cmd::activate_astral_action_command::kVtableRva&&
    layouts[DiscoverArtifact].table==cmd::artifact_action_command::kVtableRva&&
    layouts[ShroudDelve].table==cmd::shroud_delve::kVtableRva&&layouts[TenetSelect].table==cmd::select_active_tenet::kVtableRva&&
    layouts[TenetReroll].table==cmd::reroll_tenets::kVtableRva&&layouts[IdeologyStart].table==cmd::ideology_action_command::kVtableRva&&
    layouts[IdeologyCancel].table==cmd::cancel_ideology_action_command::kVtableRva&&
    layouts[ProxyWar].table==cmd::diplo_action_start_proxy_war_command::kVtableRva);
static_assert(layouts[LeaderTask].table==cmd::change_leader_assignment_command::kVtableRva&&
    layouts[LeaderAuto].table==cmd::set_autopick_leader_traits_command::kVtableRva&&
    layouts[LeaderTrait].table==cmd::add_trait_from_pool_command::kVtableRva&&
    layouts[LeaderDismiss].table==cmd::fire_leader_command::kVtableRva&&
    layouts[DefenderGoal].table==cmd::diplo_action_set_defender_war_goal_command::kVtableRva&&
    layouts[Relic].table==cmd::activate_relic_command::kVtableRva&&
    layouts[MegaDismantle].table==cmd::dismantle_megastructure_command::kVtableRva&&
    layouts[MegaAbort].table==cmd::abort_dismantle_megastructure_command::kVtableRva&&
    layouts[Disband].table==cmd::disband_army_command::kVtableRva&&
    layouts[AgendaEarly].table==cmd::early_finish_agenda_command::kVtableRva&&
    layouts[NationalProject].table==cmd::research_project_command::kVtableRva&&
    layouts[Excavation].table==cmd::excavate_archaeological_site_fleet_order_command::kVtableRva&&
    layouts[CollectData].table==cmd::collect_data_fleet_order_command::kVtableRva&&
    layouts[ArmyBuilder].table==cmd::toggle_include_in_army_builder_command::kVtableRva&&
    layouts[OrbitPlanet].table==cmd::fleet_orbit_planet::kVtableRva&&
    layouts[UseBypass].table==cmd::use_bypass_command::kVtableRva&&
    layouts[ExploreBypass].table==cmd::explore_bypass_command::kVtableRva&&KindCount==layouts.size());
bool megaAction(Kind kind){return kind==MegaUpgrade||kind==MegaDismantle||kind==MegaAbort;}
bool megaFollow(Kind kind){return kind==MegaUpgrade||kind==MegaDismantle;}
bool navigationAction(Kind kind){return kind>=OrbitPlanet&&kind<=ExploreBypass;}
std::optional<discoveries::Action> discoveryAction(Kind kind) {
    if(kind<DiscoverAstral||kind>DiscoverArtifact)return {};
    return discoveries::Action(kind-DiscoverAstral);
}
std::optional<empire_choices::Action> empireChoice(Kind kind) {
    if(kind<ShroudDelve||kind>IdeologyCancel)return {};
    return empire_choices::Action(kind-ShroudDelve);
}
std::optional<event_chains::Action> logChoice(Kind kind){
    if(kind<ChainTrack||kind>ChainPin)return {};
    return event_chains::Action(kind-ChainTrack);
}
std::optional<council_agenda::Action> agendaAction(Kind kind) {
    if(kind<AgendaSelect||kind>AgendaEarly)return {};
    return council_agenda::Action(kind-AgendaSelect);
}
std::optional<army_settings::Action> armySetting(Kind kind){
    if(kind<ArmyDeploy||kind>ArmyBuilder)return {};
    return army_settings::Action(kind-ArmyDeploy);
}
using Execute=void(*)(Ptr);
std::array<Execute,layouts.size()> originals{};
std::array<std::atomic<Ptr>,layouts.size()> patches{};
Ptr base{};
bool host{};
unsigned enabled{};
missions::ActionProfiles installedProfiles;
std::mutex guard;
namespace explore {struct Trace;}
struct Record {
    Id country{},source{},serial{};
    Ptr identity{}; // compare only. The game owns it after transfer.
    Kind kind{};
    unsigned stage{};
    std::string id,method;
    J args,effect;
    J priorWars;
    Id observedWar{InvalidId},warSnapshotHours{InvalidId};
    dr::Probe probe;
    std::optional<Treaties::Order> relation;
    J quote;
    std::string token;
    std::shared_ptr<colonizer_build::Order> ship;
    starbase::platform::Ticket platformLaunch;
    starbase::installation::Ticket stationInstall;
    J platformInstalled;
    terraforming::Witness terraform;
    empire_reforms::Witness reform;
    relics::Witness relic;
    discoveries::Witness empireDiscovery;
    empire_choices::Witness empire;
    event_chains::Witness logEntry;
    council_agenda::Witness agenda;
    std::optional<army_settings::Value> armySettingBefore;
    special_native::upgrade::Witness megastructure;
    embark::garrison::Witness garrison;
    Ptr orbitArmy{}; // Identity comparison only, never dereferenced from the retained value.
    std::set<Id> originalLandingRoster;
    invasion::Watch groundLanding;
    J designRequest,designSource,sourceLinks;
    std::optional<Settlement::Watch> settlement;
    J terminal; // local proof on peer, matched proof on host
    J localTerminal,designQuote;
    std::optional<force_orders::Order> navy;
    std::shared_ptr<reinforcement::Tracker> supplies;
    Id combat=InvalidId;
    bool conflict{};
    std::int64_t pointX{},pointY{};
    J previousOrders;
    special_receipt::Watch specialProof;
    fleet_move::Removal moveRemoval;
    projects::PairedResearch nationalProject;
    archaeology::PairedExcavation excavation;
    projects::PairedCollect collecting;
    std::shared_ptr<explore::Trace> discovery;
    navigation::Trace navigating;
    archaeology::PairedArchive archive;
    spy_event::PairedArchive spyArchive;
    Id archiveOption{InvalidId}; // Host intent; the archive command cannot prove an option index on the Peer.
};
Record local;
constexpr unsigned Depth=64;
std::array<Record,Depth> peer{};
unsigned rotating{};
std::deque<Record> history;
// Projects, diplomacy and ship deliveries outlive routine orders. Retain the Execute record
// across turnover of the 64-command ring, scoped to this world and role.
// Move ownership rather than duplicating a terminal or a targeting witness.
std::deque<Record> projectHistory;
std::size_t projectRotation{};
constexpr std::size_t ProjectDepth=512;
bool projectRecord(const Record& r)noexcept{
    return r.kind==NationalProject||r.kind==TemplateApply||r.kind==BeginUplift;
}
bool projectAction(const J& args){
    if(!args.is_object())return false;
    const auto action=args.value("action","");
    return action=="start_special_project"||action=="apply_species_template"||action=="begin_uplifting";
}
bool longProposal(const J& effect){
    if(effect.is_object()&&effect.value("waiting_for","")=="war_declaration")return true;
    if(!effect.contains("proposal")||!effect.at("proposal").is_object())return false;
    const auto action=effect.at("proposal").value("action_key","");
    return action=="action_integrate_subject"||federationRequest(action)||
        effect.at("proposal").value("proposal_state","")=="pending";
}
// Match the original native request, even after the queue item has disappeared
// or the ship has joined another fleet. The two clients may rotate their
// command rings at different rates while a ship is under construction.
bool shipFollow(std::string_view method,const J& args){
    if(method=="build_military_ship"||method=="build_colony_ship")return true;
    if(method!="order_military_action"||!args.is_object())return false;
    const auto action=args.value("action","");
    return action=="reinforce"||action=="upgrade";
}
bool extendedFollow(const J& e){
    return (e.contains("paired_action")&&(projectAction(e.at("paired_action"))||
             shipFollow(e.value("method",""),e.at("paired_action"))))||
        (e.contains("effect")&&longProposal(e.at("effect")));
}
bool extendedRecord(const Record& row){
    return projectRecord(row)||longProposal(row.effect)||shipFollow(row.method,row.args);
}
void retainProject(Record& row){
    if(row.stage!=4||!row.effect.is_object()||yes(row.effect,"completed")||
       (!longProposal(row.effect)&&!shipFollow(row.method,row.args)&&
         (!projectRecord(row)||row.effect.value("project_state","")=="failed"||
         !row.effect.contains("project_id"))))return;
    if(projectHistory.size()>=ProjectDepth){
        auto done=std::find_if(projectHistory.begin(),projectHistory.end(),
            [](const Record& item){return item.terminal.is_object();});
        if(done==projectHistory.end())done=projectHistory.begin();
        dr::Retire(done->probe);
        projectHistory.erase(done);
    }
    row.identity=0;
    projectHistory.push_back(std::move(row));
}
unsigned cursor{};
Id num(const J& o,const char* key){
    auto it=o.find(key);
    return it!=o.end()&&it->is_number_integer()&&*it>=0&&*it<InvalidId?it->get<Id>():InvalidId;
}
Id get(Ptr at){
    Id x{};
    return Read(at,x)?x:InvalidId;
}
Ptr actor(Id c){return diplomacy::relations::Country(base,c);}
Ptr world(){return Pointer(base+sdk::glob::g_CurrentGameState);}
Ptr fleet(Id f){return Resolve(base,sdk::db::CFleet,sdk::rt::CFleet_id,f);}
bool slots(unsigned i){
    const auto& l=layouts[i];
    return Pointer(base+l.table+0x38)==base+0x1C3EEA0&&
        Pointer(base+l.table+0x40)==base+l.check&&Pointer(base+l.table+0x48)==base+l.run;
}
bool mine(unsigned i){
    auto v=patches[i].load();
    return v&&(i==Yard||originals[i])&&slots(i)&&Pointer(base+layouts[i].run)==v;
}
bool commandTable(unsigned i,Ptr table){
    return table==base+layouts[i].table||
        (i==TerraformStart&&table==base+cmd::start_terraformation_2::kVtableRva&&
         Pointer(table+0x40)==base+0x784410&&Pointer(table+0x48)==base+layouts[i].run);
}
// SP executes fresh validated native commands on the game thread. It has
// no multiplayer observer until a paired world is entered. Require either
// the original profile or the exact observer we installed, never a foreign hook.
bool localProfile(unsigned i){
    return mine(i)||(slots(i)&&layouts[i].bytes&&Pointer(base+layouts[i].run)==layouts[i].bytes);
}
#include "p0_domestic.inc"
#include "p0_posts.inc"
#include "p0_design.inc"
#include "p0_explore.inc"
#include "p0_vote.inc"
#include "p0_market.inc"
#include "p0_budget.inc"
#include "p0_colony.inc"
#include "p0_species_rights.inc"
#include "p0_edict.inc"
#include "p0_station.inc"
bool decode(Ptr at,Record& r){
    const auto c=r.country;
    if(c==InvalidId||c!=targetCountry()||!authority::Actor(base,c,actor(c))||
       !mine(r.kind)||!commandTable(r.kind,Pointer(at)))return false;
    if(r.kind>=Additional){
        const auto& d=additional::entries[r.kind-Additional];
        r.method="set_domain_control";
        return d.profile(base,d.action)&&d.decode(base,c,at,r.args)&&r.args.value("action","")==d.action;
    }
    if(r.kind==ClearFleet||r.kind==GoMia){
        r.method="order_military_action";
        return fleet_group::Decode(base,c,at,r.kind==GoMia,r.args);
    }
    if(r.kind==RetrofitTemplate){
        r.method="set_domain_control";
        return template_retrofit::Decode(base,at,c,r.args);
    }
    if(r.kind>=GalPropose&&r.kind<=GalFocus){
        r.method="set_domain_control";
        if(!galactic_orders::Decode(base,at,c,r.args))return false;
        const auto which=galactic_orders::Kind(r.args.value("action",""));
        return which&&*which==r.kind-GalPropose&&yes(r.args,"commit");
    }
    if(r.kind>=SpyStart&&r.kind<=SpyAuto){
        r.method="set_domain_control";
        if(!spy_orders::Decode(base,at,c,r.args))return false;
        const auto which=spy_orders::Kind(r.args.value("action",""));
        return which&&*which==r.kind-SpyStart&&yes(r.args,"commit");
    }
    if(r.kind>=LeaderDismiss&&r.kind<=LeaderTask){
        r.method="set_domain_control";
        if(!leader_orders::Decode(base,at,c,r.args))return false;
        const auto which=leader_orders::Kind(r.args.value("action",""));
        return which&&*which==r.kind-LeaderDismiss&&yes(r.args,"commit");
    }
    if(r.kind==ProxyWar){
        r.method="propose_diplomatic_action";
        return war_actions::DecodeProxy(base,at,c,r.args);
    }
    if(r.kind==DefenderGoal){
        r.method="propose_diplomatic_action";
        return war_actions::DecodeDefender(base,at,c,r.args);
    }
    if(r.kind==FederationVote){
        r.method="respond_diplomatic_offer";
        return diplomatic_action::DecodeVote(base,at,c,r.args);
    }
    if(r.kind>=TemplateCreate&&r.kind<=GovernmentReform){
        r.method="set_domain_control";
        return empire_reforms::Decode(base,c,at,r.args);
    }
    if(r.kind==SpyArchive){
        r.method="resolve_event";
        return spy_event::DecodePairedArchive(base,c,at,r.args,&r.spyArchive);
    }
    if(chapter(r.kind)){
        r.method="resolve_event";
        return archaeology::DecodePairedArchive(base,c,at,r.args,&r.archive);
    }
    if(r.kind==TerraformStart||r.kind==TerraformCancel){
        r.method="set_domain_control";
        return terraforming::DecodePaired(base,c,at,r.kind==TerraformCancel,r.args);
    }
    if(const auto kind=discoveryAction(r.kind)){
        r.method="set_domain_control";
        return discoveries::Decode(base,c,at,*kind,r.args);
    }
    if(const auto kind=empireChoice(r.kind)){
        r.method="set_domain_control";
        return empire_choices::Decode(base,c,at,*kind,r.args);
    }
    if(const auto kind=logChoice(r.kind)){
        r.method="set_domain_control";
        return event_chains::Decode(base,c,at,*kind,r.args);
    }
    if(r.kind==Relic){
        r.method="set_domain_control";
        return relics::DecodePaired(base,c,at,r.args);
    }
    if(r.kind==DesignRemove){
        r.method="set_domain_control";
        return design_remove::Decode(base,c,at,r.args);
    }
    if(const auto agenda=agendaAction(r.kind)){
        r.method="set_domain_control";
        return council_agenda::Decode(base,c,at,*agenda,r.args);
    }
    if(r.kind==SystemRestriction){
        r.method="set_domain_control";
        return system_restriction::Profile(base)&&system_restriction::Decode(base,c,at,r.args);
    }
    if(r.kind==AutoResearch){
        r.method="set_domain_control";
        return auto_research::Profile(base)&&auto_research::Decode(base,c,at,r.args);
    }
    if(const auto setting=armySetting(r.kind)){
        r.method="set_domain_control";
        return army_settings::Decode(base,c,at,*setting,r.args);
    }
    if(r.kind==NationalProject){
        r.method="set_domain_control";
        return projects::DecodePairedResearch(base,c,at,r.args);
    }
    if(r.kind==Excavation){
        r.method="order_survey";
        return archaeology::DecodePaired(base,c,at,r.args);
    }
    if(r.kind==CollectData){
        r.method="order_survey";
        return projects::DecodePairedCollect(base,c,at,r.args);
    }
    if(navigationAction(r.kind)){
        r.method="order_fleet_move";
        return navigation::Decode(base,c,at,r.args);
    }
    if(megaAction(r.kind)){
        r.method="order_build_special_expansion";
        return special_native::upgrade::Decode(base,c,at,r.args);
    }
    if(r.kind==Disband){
        r.method="order_army_action";
        return embark::garrison::Decode(base,c,at,true,r.args);
    }
    if(r.kind==Vote)return ballot::decode(at,r);
    if(exchange::handles(r.kind))return exchange::decode(at,r);
    if(management::handles(r.kind))return management::decode(at,r);
    if(rights::handles(r.kind))return rights::decode(at,r);
    if(edicts::handles(r.kind))return edicts::decode(at,r);
    if(r.kind==AutoDesign)return autoDesign::decode(at,r);
    if(r.kind==Design)return pairedDesign::decode(at,r);
    // The shared CQueueFleetOrderCommand also carries repair, return and
    // automation. Route by the actual order vtable, never by a client label.
    if(r.kind==Service&&Pointer(Pointer(at+0x30))==base+use_planet_killer::task.orderTable){
        r.method="set_domain_control";
        return use_planet_killer::Profile(base)&&use_planet_killer::Decode(base,c,at,r.args);
    }
    if(explore::research(r.kind)||(r.kind==Service&&Pointer(Pointer(at+0x30))==base+explore::surveyTable))
        return explore::decode(at,r);
    if(r.kind>=Policy&&r.kind<=Perk)return domestic::decode(at,r);
    const auto a=get(at+0x20),b=get(at+0x24);
    const auto d=(r.kind==Attack||r.kind==Add||r.kind==Remove||r.kind==Assign||r.kind==Upgrade||r.kind==Service)?get(at+0x28):InvalidId;
    auto& p=r.args;
    switch(r.kind){
    case StationDismantle:return stations::remove(at,r);
    case PlatformUpgrade:{
        if(a!=c||b==InvalidId)return false;
        r.method="set_domain_control";
        p={{"action","starbase_upgrade_platforms"},{"starbase_id",b},{"commit",true}};
        starbase::Site site;
        return stations::owned(r,site);
    }
    case Yard:{
        auto item=Pointer(at+0x20);
        if(!item||get(at+cmd::add_buildable_to_queue_command::country)!=c)return false;
        if(stations::build(at,item,r))return true;
        bool colony=Pointer(item)==base+sdk::vt::CBuildableColonyShip;
        if(!colony&&Pointer(item)!=base+0x2599240)return false;
        auto yard=get(item+0x540),design=get(item+8+sdk::rt::CShipDesignImplementation_design);
        auto species=colony?get(item+0x560+SColonizationData::species):InvalidId;
        const auto station=Resolve(base,sdk::db::CStarbase,sdk::rt::CStarbase_id,yard);
        auto q=get(at+cmd::add_buildable_to_queue_command::queue);
        std::uint8_t cls{};
        if(!colony&&!Read(item+8+sdk::rt::CShipDesignImplementation_ship_class,cls))return false;
        starbase::Queues queues;
        if(!station||!starbase::EffectiveQueues(base,station,queues)||queues.ships!=q||q==InvalidId||
           !colonizer_build::MatchPaired(base,item,yard,design,species,cls))return false;
        r.method=colony?"build_colony_ship":"build_military_ship";
        p={{"starbase_id",yard},{"design_id",design}};
        if(colony)p["species_id"]=species;
        else if(cls)p["ship_role"]=colonizer_build::OrdinaryRole(cls);
        return true;
    }
    case SpecialCancel:{
        const auto native=get(at+cmd::fleet_cancel_order::order);
        if(a!=c||!authority::OwnFleet(base,c,b)||native==InvalidId)return false;
        const auto fleet=space::ReadFleet(base,c,b);
        if(!fleet.readable||!fleet.controlled||!fleet.owned||!fleet.orders_readable)return false;
        const space::OrderSnapshot* selected{};
        for(const auto& row:fleet.orders)if(row.id==native){
            if(selected)return false;
            selected=&row;
        }
        if(!selected)return false;
        if(selected->move||selected->automation||selected->task)r.method="order_fleet_move";
        else if(selected->mega_type||selected->station)r.method="order_build_special_expansion";
        else return false;
        p={{"action","cancel"},{"fleet_id",b},{"native_order_id",native},{"commit",true}};
        return true;
    }
    case Special:{
        namespace k=cmd::build_megastructure_command;
        const auto mode=get(at+k::queue);
        const auto planet=get(at+k::planet);
        if((mode!=1&&mode!=2)||!authority::OwnFleet(base,c,a)||
           !Read(at+k::coordinate+CCelestialCoordinate::x,r.pointX)||
           !Read(at+k::coordinate+CCelestialCoordinate::y,r.pointY))return false;
        // Incoming network callbacks copy only the location. Resolve the
        // native lane and the previous order manifest at slot 9 on both ends.
        r.method="order_build_special_expansion";
        p={{"fleet_id",a},{"target_system_id",get(at+k::coordinate+CCelestialCoordinate::origin)},
           {"type",engine::DefinitionKey(Pointer(at+k::type))},{"replace_current",mode==2}};
        if(planet!=InvalidId){
            if(r.pointX||r.pointY||num(p,"target_system_id")!=InvalidId)return false;
            const auto parent=action_orders::PlanetSystem(base,planet);
            if(parent==InvalidId)return false;
            p["target_system_id"]=parent;p["planet_id"]=planet;
        }
        return true;
    }
    case Proposal:{
        const auto action=Pointer(at+0x20);
        if(!action||get(action+CDiplomaticAction::actor)!=c)return false;
        auto target=get(action+CDiplomaticAction::recipient);
        auto key=engine::DefinitionKey(Pointer(action+0x40));
        if(!(key=="action_vote_for_federation_law"&&target==c)&&!diplomacy::Known(base,c,target)&&
           !diplomatic_preftl::Accessible(base,c,target,key))return false;
        p={{"target_country_id",target}};
        if(key=="action_declare_war"){
            auto goal=Pointer(action+0x58);
            if(Pointer(action)!=base+0x25AAD00||Pointer(action+0x50)!=base+0x25922C8||
               get(action+0x88)!=InvalidId||!goal||!war_actions::DecodeInvited(base,c,action,p))return false;
            r.method="declare_war";
            p.update({{"war_goal",engine::DefinitionKey(goal)},{"casus_belli",engine::DefinitionKey(Pointer(goal+0x80))}});
        }else if(key=="action_offer_trade_deal"||key=="action_cancel_trade_deal"||key=="action_vote_for_federation_law"||
                  key=="action_invite_to_federation"||key=="action_vote_for_federation_type"||
                 key=="action_negotiate_existing_agreement"||key=="action_demand_subjugation"||
                 key=="action_ask_to_become_subjugated"||(key=="action_sow_peace"&&get(action+0x4c)>1)){
            if(!diplomatic_action::ControlledProposal(base,at,c)||!diplomatic_action::DecodeDraft(base,action,c,target,p))return false;
            r.method="propose_diplomatic_action";
        }else if(key=="action_offer_peace"){
            auto term=get(action+0x64),war=get(action+0x60);
            if(Pointer(action)!=base+0x25AAB20||Pointer(action+0x50)!=base+0x25AACC8||
               term>2||war==InvalidId||get(action+0x58)!=c||get(action+0x5c)!=target)return false;
            r.method="offer_peace";
            p.update({{"war_id",war},{"peace_status",term==0?"status_quo":term==1?"surrender":"demand_surrender"}});
        }else{
            if(!diplomatic_action::ControlledProposal(base,at,c))return false;
            r.method="propose_diplomatic_action";
            if(key!="action_sow_peace"&&get(action+0x4c)){
                if(!diplomatic_action::DecodeDraft(base,action,c,target,p)||!p.contains("favors"))return false;
            }else p["action"]=key;
        }
        return true;
    }
    case Reply:{
        dr::Key key{};std::uint8_t answer{};
        if(!Read(at+0x20,key)||!key||Id(key)!=c||!Read(at+0x28,answer)||answer>1)return false;
        auto obj=dr::Exact(actor(c),key);
        if(!obj||get(obj+CDiplomaticAction::recipient)!=c||get(obj+CDiplomaticAction::type)!=1)return false;
        auto from=get(obj+CDiplomaticAction::actor);
        if(!diplomacy::Known(base,c,from))return false;
        r.method="respond_diplomatic_offer";p={{"actor_id",from},{"proposal_id",std::to_string(key)},{"accept",answer==1}};
        return true;
    }
    case Add:case Remove:
        if(a!=c||b==InvalidId||d!=1)return false;
        r.method="claim";p={{"system_id",b},{"remove",r.kind==Remove}};return true;
    case Assign:{
        if(leader_orders::FleetPayload(base,at,c)){
            r.method="set_domain_control";
            return leader_orders::Decode(base,at,c,r.args)&&leader_orders::FleetAction(r.args.value("action",""))&&yes(r.args,"commit");
        }
        if(leader_orders::EnvoyPayload(at)){
            r.method="set_domain_control";
            return leader_orders::Decode(base,at,c,r.args)&&leader_orders::EnvoyAction(r.args.value("action",""))&&yes(r.args,"commit");
        }
        std::uint8_t loc{},cool{};
        Id target=get(at+0x2c);
        if(!Read(at+0x24,loc)||!Read(at+0x34,cool)||cool!=1||target==InvalidId)return false;
        if(loc==1||loc==3||loc==8||loc==9)return posts::decode(at,r);
        if(loc==4&&d<2&&diplomatic_action::ControlledProposal(base,at,c)&&diplomacy::Known(base,c,target)){
            r.method="propose_diplomatic_action";
            p={{"target_country_id",target},{"action",diplomatic_action::EnvoyOnly[d].key},{"envoy_id",a}};
            return true;
        }
        const auto ship=Resolve(base,sdk::db::CShip,sdk::rt::CShip_id,target);
        if(loc!=2||!ship||science_leader::DefaultKind(base)!=d||get(at+0x30)||
            !science_leader::HiredScientist(base,actor(c),c,{a}))return false;
        auto f=get(ship+CShip::fleet);
        auto first=science_leader::First(base,c,{f});
        if(!first||first->object!=ship||first->leader.value!=InvalidId)return false;
        r.method="order_survey";p={{"action","assign_scientist"},{"fleet_id",f},{"leader_id",a},{"commit",true}};
        return true;
    }
    case Embark:{
        std::uint8_t retreat{};
        const auto list=Pointer(at+0x28);
        if(get(at+0x34)>1){
            r.method="order_army_action";
            return embark::garrison::Decode(base,c,at,false,r.args);
        }
        if(!list||Pointer(at+0x20)!=base+0x24E8370||get(at+0x34)!=1||!Read(at+0x38,retreat)||retreat>1)return false;
        auto id=get(list);
        const auto army=Resolve(base,sdk::db::CArmy,sdk::rt::CArmy_id,id);
        if(!army||get(army+CArmy::owner)!=c)return false;
        auto cl=Resolve(base,sdk::db::CColony,sdk::rt::CColony_id,get(army+CArmy::colony));
        std::uint8_t type{};
        if(!cl||!Read(cl+CColony::carrier+4,type)||type)return false;
        r.method="order_army_action";
        p={{"army_id",id},{"planet_id",get(cl+CColony::carrier)},{"action",retreat?"retreat":"embark"},{"commit",true}};
        if(retreat)p["ground_combat_id"]=get(army+CArmy::ground_combat);
        return true;
    }
    case Land:{
        std::uint16_t mode{};
        if(!authority::OwnFleet(base,c,a)||!Read(at+0x28,mode)||mode>1)return false;
        auto cl=Resolve(base,sdk::db::CColony,sdk::rt::CColony_id,b);
        if(!cl)return false;
        auto planet=get(cl+CColony::carrier);
        auto body=Resolve(base,sdk::db::CPlanet,sdk::rt::CPlanet_id,planet);
        const auto f=fleet(a);
        // The command carries a fleet. Use the entire manifest as evidence,
        // and bind the selected army only after both peers agree on it.
        if(!body||get(body+CPlanet::colony)!=b||!f||!get(f+CFleet::ships+12))return false;
        r.method="order_army_action";
        bool invade{};
        if(!invasion::Action(base,c,planet,invade))return false;
        p={{"fleet_id",a},{"planet_id",planet},{"action",invade?"invade":"land"},{"commit",true},
            {mode?"append_queue":"replace_current",true}};
        return true;
    }
    default: break;
    }
    r.method="order_military_action";
    Id f=a;
    switch(r.kind){
    case Attack:{
        const bool attack=bool(d&1);
        if((d&~0x10001u)||b==InvalidId||!fleet_attack::Witness(base,c,a,b,attack))return false;
        p={{"action",attack?"direct_attack":"follow_fleet"},{"target_fleet_id",b}};
        if(!(d&0x10000u))p["replace_current"]=true;
        break;
    }
    case Retreat:p={{"action","retreat"}};break;
    case Merge:{
        const auto list=Pointer(at+0x30);
        const auto size=get(at+0x3c);
        std::uint16_t flags{};
        fleet_merge::Selection merge;
        if(a!=c||!list||size<2||size>merge.fleets.size()||!Read(at+0x40,flags)||
           (flags!=0&&flags!=0x100))return false;
        merge.cancel=flags==0x100;
        for(Id i=0;i<size;++i){
            Id id{};
            if(!Read(list+i*sizeof(Id),id)||!authority::OwnFleet(base,c,id)||!merge.add(id)||merge.count!=i+1)return false;
        }
        f=merge.fleets[0];
        p=merge.payload();
        break;
    }
    case TemplateAdd:case TemplateRemove:{
        const auto model=Resolve(base,sdk::db::CFleetTemplate,sdk::rt::CFleetTemplate_id,a);
        const auto design=get(at+0x28+sdk::rt::CShipDesignImplementation_design);
        const bool add=r.kind==TemplateAdd;
        if(!model||design==InvalidId)return false;
        f=get(model+CFleetTemplate::fleet);
        design_template::Quantity q;
        const military::TemplateEdit edit{get(at+(add?0x568:0x564)),InvalidId,get(at+0x28+0x52c)};
        if(edit.stage>=32||!design_template::Ready(base,c,f,design,add,q,edit)||
           !design_template::Match(base,at,c,q,add,edit.amount))return false;
        p={{"action",add?"template_add_one":"template_remove_one"},{"design_id",design},
           {"amount",edit.amount},{"stage_index",q.stage},{"expected_desired",q.desired},{"expected_template_id",q.model}};break;
    }
    case HomeBase:{
        const auto model=Resolve(base,sdk::db::CFleetTemplate,sdk::rt::CFleetTemplate_id,b);
        const auto target=get(at+cmd::set_home_base_command::orbitable);
        if(a!=c||!model||!military::Available(base,"set_home_base"))return false;
        f=get(model+CFleetTemplate::fleet);
        home_base::Link link;
        if(!home_base::Inspect(base,c,f,target,link)||link.model!=b||home_base::Selected(link,target)||
           !home_base::Match(base,at,c,target,link))return false;
        p={{"action","set_home_base"},{"starbase_id",target},{"template_id",b},{"manual_template",link.manual!=0}};
        break;
    }
    case SplitShip:{
        const auto ship=Resolve(base,sdk::db::CShip,sdk::rt::CShip_id,a);
        if(!ship)return false;
        f=get(ship+CShip::fleet);
        p={{"action","split_ship"},{"ship_id",a}};break;
    }
    case Reinforce:case Split:{
        auto model=Resolve(base,sdk::db::CFleetTemplate,sdk::rt::CFleetTemplate_id,b);
        if(a!=c||!model)return false;
        f=get(model+CFleetTemplate::fleet);
        if(get(fleet(f)+CFleet::fleet_template)!=b)return false;
        p={{"action",r.kind==Reinforce?"reinforce":"split_template"}};break;
    }
    case Upgrade:{
        std::uint16_t flags{};
        if(a!=c||d==InvalidId||!Read(at+0x2c,flags)||flags>1)return false;
        f=b;p={{"action","upgrade"},{"construction_queue_id",d},{flags?"append_queue":"replace_current",true}};
        break;
    }
    case Service:{
        const auto order=Pointer(at+0x30);
        if(a!=1||b!=c||!order||get(order+0x28)%65536)return false;
        f=d;
        if(Pointer(order)==base+0x25C6520&&get(order+0x18)==0x3052)p={{"action","repair"}};
        else if(Pointer(order)==base+0x25C1C00&&get(order+0x18)==0x32C9)p={{"action","return_to_base"}};
        else return false;
        break;
    }
    default:return false;
    }
    p["fleet_id"]=f;
    return authority::OwnFleet(base,c,f)&&((r.kind==Attack&&p.at("action")=="follow_fleet")||
        military::IsMilitary(fleet(f)));
}


using Ids=std::set<Id>;
std::optional<Ids> ships(Id c,Id id){
    if(!authority::OwnFleet(base,c,id))return {};
    auto f=fleet(id),list=Pointer(f+CFleet::ships);
    auto n=get(f+CFleet::ships+12);
    if(!f||!list||!n||n>512)return {};
    Ids ids;
    for(Id i=0;i<n;++i){
        auto sid=get(list+4*i);
        auto obj=Resolve(base,sdk::db::CShip,sdk::rt::CShip_id,sid);
        if(!obj||get(obj+CShip::fleet)!=id||!ids.insert(sid).second)return {};
    }
    return ids;
}
std::optional<Ids> queueItems(Id c,Id id){
    auto f=fleet(id);
    if(!authority::OwnFleet(base,c,id))return {};
    auto model=Resolve(base,sdk::db::CFleetTemplate,sdk::rt::CFleetTemplate_id,get(f+CFleet::fleet_template));
    auto at=model+CFleetTemplate::fleet_template_design;
    auto n=get(at+12);
    auto data=Pointer(at);
    if(!model||get(model+CFleetTemplate::fleet)!=id||!n||n>512||!data)return {};
    Ids out;
    for(Id i=0;i<n;++i){
        auto list=data+0x560*i+CFleetTemplateDesign::items;
        auto refs=Pointer(list+8);
        auto count=get(list+0x14);
        if(count>256||out.size()+count>256||(count&&!refs))return {};
        for(Id j=0;j<count;++j){
            auto ref=get(refs+4*j);
            const auto item=Resolve(base,sdk::db::CConstructionQueueItem,8,ref);
            if(!item||get(item+CConstructionQueueItem::paying_country)!=c||!out.insert(ref).second)return {};
        }
    }
    return out;
}
struct Before {
    Ptr state{};
    Id step{},hours{},orderId{},count{};
    Ids roster,queued;
    std::vector<Id> attackQueue;
    fleet_group::Witness group;
    template_retrofit::Witness retrofit;
    std::optional<system_restriction::State> restriction;
    field_orders::Proof additionalProof;
    std::optional<auto_research::State> automatic;
    J federationVote,defenderGoal,proxyWar,leaderBefore,spyBefore,communityBefore;
    J wars,domesticBefore,resources;
    design_cancellation::Single reinforcementCancellation;
    charge::Snapshot funds;
    pairedDesign::Input design;
    ballot::State vote;
    exchange::State market;
    management::State colonyState;
    std::string anomaly;
    std::int64_t influence{},quote{};
};
struct Claim {Ptr vt;Id country,date;std::int32_t count;Id pad;};
bool claim(Id c,Id id,Id& count,std::int64_t* cost)noexcept{
    Claim row{};
    const auto obj=Resolve(base,sdk::db::CGalacticObject,sdk::rt::CGalacticObject_id,id);
    auto a=actor(c);
    using Count=Claim*(*)(Ptr,Claim*,Ptr);
    using Price=std::int64_t*(*)(Ptr,std::int64_t*,Ptr,int,void*);
    __try{
        if(!obj||!a||reinterpret_cast<Count>(base+sdk::fn::CGalacticObject_GetClaimsBy)(obj,&row,a)!=&row||
           row.vt!=base+0x2527B10||row.count<0||(row.count&&row.country!=c))return false;
        count=static_cast<Id>(row.count);
        return !cost||(reinterpret_cast<Price>(base+0x802940)(a,cost,obj,1,nullptr)==cost&&*cost>=0);
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
std::optional<std::int64_t> influence(Id c){
    auto balances=charge::Read(base,world(),c).balances;
    if(!balances.contains("influence")||!balances.at("influence").is_number_integer())return {};
    return balances.at("influence").get<std::int64_t>();
}
bool clockAt(Before& b){
    auto days=get(b.state+0xc4),sub=get(b.state+8);
    if(!b.state||days>UINT32_MAX/10-1||sub>=10||!Read(b.state+sdk::rt::CGameState_date_hours,b.hours))return false;
    b.step=days*10+sub;
    return b.step!=0;
}
#include "p0_follow_receipts.inc"
#include "p0_forces.inc"
bool specialCancellation(Record& r,bool initiating){
    if(r.method=="order_fleet_move")return fleet_move::SelectRemoval(base,r.country,num(r.args,"fleet_id"),
        num(r.args,"native_order_id"),r.moveRemoval);
    auto view=space::ReadFleet(base,r.country,num(r.args,"fleet_id"));
    if(!view.owned||!view.controlled||!view.readable||!view.orders_readable||
       view.order_count!=view.orders.size()||view.order_count>fleet_native::QueueLimit)return false;
    const auto native=num(r.args,"native_order_id");
    const space::OrderSnapshot* selected{};
    J prior=J::array();
    for(const auto& o:view.orders){
        if(o.id==InvalidId||std::find(prior.begin(),prior.end(),J(o.id))!=prior.end())return false;
        prior.push_back(o.id);
        if(o.id==native)selected=&o;
    }
    if(!selected||selected->target_system_id==InvalidId)return false;
    auto watch=special_receipt::WatchExisting(base,r.country,view.fleet_id,view.ship_id,*selected);
    if(!watch||(host&&!initiating&&r.specialProof!=watch))return false;
    r.specialProof=std::move(watch);
    r.previousOrders=std::move(prior);
    return true;
}
bool specialQueue(Record& r,Ptr at,bool initiating){
    const auto view=space::ReadFleet(base,r.country,num(r.args,"fleet_id"));
    if(!view.owned||!view.controlled||!view.readable||!view.spatial_readable||!view.orders_readable||
       view.evading||view.in_ftl||view.order_count!=view.orders.size()||view.order_count>=96||
       view.order_count>=fleet_native::QueueLimit||military::InCombat(view.fleet)!=false)return false;
    const auto planet=num(r.args,"planet_id");
    if(planet!=InvalidId&&space::VisibleBodySystem(base,r.country,planet)!=num(r.args,"target_system_id"))return false;
    if(!special_receipt::Ready(base)||
       space::NativeSpecialMission(base,r.country,view.fleet_id,num(r.args,"target_system_id"),
                                  r.args.at("type").get<std::string>(),planet)!=false)return false;
    if(!initiating){
        r.specialProof=special_receipt::Arm(base,r.country,view.fleet_id,view.ship_id,
            num(r.args,"target_system_id"),r.args.at("type").get<std::string>());
        if(!r.specialProof)return false;
    }
    const bool replace=yes(r.args,"replace_current");
    const bool append=!replace&&!view.orders.empty();
    const auto toward=planet==InvalidId?special_native::Direction(base,r.country,at):InvalidId;
    if((planet==InvalidId&&toward==InvalidId)||(replace&&view.orders.empty())||(view.orders.empty()&&!view.idle))return false;
    if(host&&(yes(r.args,"append_queue")!=append||num(r.args,"toward_system_id")!=toward))return false;
    J prior=J::array();
    for(const auto& order:view.orders){
        if(order.id==InvalidId||order.colonize||order.target_system_id==InvalidId||
           (append&&order.active&&order.token==fleet_native::ReplacedOnAppend)||
           (replace&&!order.move&&!order.survey)||
           std::find(prior.begin(),prior.end(),J(order.id))!=prior.end())return false;
        prior.push_back(order.id);
    }
    if(host&&!initiating&&prior!=r.previousOrders)return false;
    if(planet==InvalidId)r.args["toward_system_id"]=toward;
    r.args["append_queue"]=append;
    r.previousOrders=std::move(prior);
    return true;
}
J specialResources(Ptr order){
    // E1A6BF constructs the table at +68h. E1B564..E1B590 consumes the
    // same holder. A future reservation is distinct from an Execute debit.
    auto holder=Pointer(order+CBuildMegaStructureFleetOrder::resources);
    auto data=Pointer(holder);
    auto db=Pointer(base+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
    auto defs=Pointer(db+sdk::rt::TGameDatabase_items);
    auto count=get(db+sdk::rt::TGameDatabase_count);
    if(!holder||!data||!db||!defs||!count||count>4096||get(holder+12)!=count)return nullptr;
    J entries=J::object();
    for(Id i=0;i<count;++i){
        std::int64_t raw{};
        if(!Read(data+8*i,raw))return nullptr;
        if(!raw)continue;
        auto key=engine::DefinitionKey(Pointer(defs+8*i));
        if(key.empty()||entries.contains(key))return nullptr;
        entries[key]=std::to_string(raw);
    }
    return Pointer(holder)==data&&get(holder+12)==count?entries:J(nullptr);
}
Ptr orderAt(Ptr f,size_t i){
    auto active=Pointer(f+0x2c8),none=Pointer(base+0x3358200);
    if(!active||!none)return 0;
    if(active!=none){if(!i)return active;--i;}
    auto list=Pointer(f+0x2d8);
    return list&&i<get(f+0x2e4)?Pointer(list+i*sizeof(Ptr)):0;
}
bool sameLocation(Ptr q,const Record& r){
    namespace k=CBuildMegaStructureFleetOrder;
    std::int64_t x{},y{};
    if(r.args.contains("planet_id")){
        const auto body=num(r.args,"planet_id");
        return q&&Pointer(q)==base+0x25B07D0&&get(q+0x18)==0x37e6&&body!=InvalidId&&
            get(q+k::planet)==body&&get(q+k::coordinate+CCelestialCoordinate::origin)==num(r.args,"target_system_id");
    }
    return q&&Pointer(q)==base+0x25B07D0&&get(q+0x18)==0x37e6&&
        Read(q+k::coordinate+CCelestialCoordinate::x,x)&&x==r.pointX&&
        Read(q+k::coordinate+CCelestialCoordinate::y,y)&&y==r.pointY&&
        get(q+k::coordinate+CCelestialCoordinate::origin)==num(r.args,"target_system_id");
}
bool snapshot(Record& r,Before& b){
    auto c=r.country;const auto& p=r.args;
    b.state=world();
    if(!clockAt(b))return false;
    if(r.kind>=Additional||(r.kind==Service&&r.method=="set_domain_control")){
        const auto& d=r.kind==Service?additional::killer:additional::entries[r.kind-Additional];
        if(p.value("action","")!=d.action)return false;
        b.additionalProof=d.observe(base,c,p);
        return static_cast<bool>(b.additionalProof);
    }
    if(r.kind==RetrofitTemplate)return template_retrofit::Capture(base,c,p,b.retrofit);
    if(r.kind==SystemRestriction){
        b.restriction=system_restriction::Capture(base,c,p);
        return b.restriction.has_value();
    }
    if(r.kind==AutoResearch){
        b.automatic=auto_research::Capture(base,c,p);
        return b.automatic.has_value();
    }
    if(r.kind>=GalPropose&&r.kind<=GalFocus)return galactic_orders::Capture(base,c,p,b.communityBefore);
    if(r.kind>=SpyStart&&r.kind<=SpyAuto)return spy_orders::Capture(base,c,p,b.spyBefore);
    if((r.kind>=LeaderDismiss&&r.kind<=LeaderTask)||(r.kind==Assign&&(leader_orders::EnvoyAction(p.value("action",""))||leader_orders::FleetAction(p.value("action","")))))
        return leader_orders::Capture(base,c,p,b.leaderBefore);
    if(r.kind==ProxyWar)return war_actions::CaptureProxy(base,c,p,b.proxyWar);
    if(r.kind==DefenderGoal)return war_actions::CaptureDefender(base,c,p,b.defenderGoal);
    if(r.kind==ClearFleet||r.kind==GoMia)return fleet_group::Capture(base,c,p,b.group);
    if(r.kind==FederationVote||(r.kind==Proposal&&(p.value("action","")=="action_vote_for_federation_law"||
       p.value("action","")=="action_vote_for_federation_type")))
        return diplomatic_action::CaptureVote(base,c,p,b.federationVote);
    if(r.kind>=TemplateCreate&&r.kind<=GovernmentReform)return empire_reforms::Capture(base,c,p,r.reform);
    if(r.kind==SpyArchive)return r.spyArchive.world==b.state&&r.spyArchive.country==c;
    if(chapter(r.kind))return r.archive.world==b.state&&r.archive.country==c;
    if(r.kind==Vote)return ballot::prior(r.country,r.args,b.vote);
    if(exchange::handles(r.kind))return exchange::prior(r,b.market,b.funds);
    if(management::handles(r.kind))return management::prior(r,b.colonyState,b.funds);
    if(rights::handles(r.kind))return rights::prior(r,b.domesticBefore);
    if(edicts::handles(r.kind))return edicts::prior(r,b.domesticBefore,b.funds);
    if(r.kind==AutoDesign)return autoDesign::prior(r.country,r.args,b.domesticBefore);
    if(r.kind==Design)return pairedDesign::snapshot(r,b.design);
    if(r.kind==StationDismantle)return stations::installed(r,b.domesticBefore);
    if(r.kind==PlatformUpgrade){
        starbase::Site site;
        if(!stations::owned(r,site)||!starbase::platform::Capture(base,c,site,b.domesticBefore))return false;
        J preview=J::object();
        if(starbase::platform::Upgrade(base,c,site,preview)&&preview.contains("expected_refit_count"))
            b.domesticBefore["expected_refit_count"]=preview.at("expected_refit_count");
        b.funds=charge::Read(base,b.state,c);
        return true;
    }
    if(r.kind==TerraformStart||r.kind==TerraformCancel)return terraforming::Capture(base,c,p,r.terraform);
    if(const auto kind=discoveryAction(r.kind))return discoveries::Capture(base,c,*kind,p,r.empireDiscovery);
    if(const auto kind=empireChoice(r.kind))return empire_choices::Capture(base,c,*kind,p,r.empire);
    if(const auto kind=logChoice(r.kind))return event_chains::Capture(base,c,*kind,p,r.logEntry);
    if(r.kind==Relic)return relics::Capture(base,c,p,r.relic);
    if(r.kind==DesignRemove)return design_remove::Owned(base,c,num(p,"design_id"))==true;
    if(const auto agenda=agendaAction(r.kind))return council_agenda::Capture(base,c,*agenda,p,r.agenda);
    if(const auto setting=armySetting(r.kind)){
        r.armySettingBefore=army_settings::Current(base,c,num(p,"planet_id"),*setting);
        return r.armySettingBefore&&p.at("selected")!=r.armySettingBefore->selected;
    }
    if(r.kind==NationalProject){
        if(!projects::CapturePairedResearch(base,c,p,r.nationalProject))return false;
        b.funds=charge::Read(base,b.state,c);
        return true;
    }
    if(r.kind==Excavation)return archaeology::CapturePaired(base,c,p,r.excavation);
    if(r.kind==CollectData)return projects::CapturePairedCollect(base,c,p,r.collecting);
    if(navigationAction(r.kind))return navigation::Capture(base,c,p,r.navigating);
    if(megaAction(r.kind))return special_native::upgrade::Capture(base,c,p,r.megastructure);
    if(r.kind==Disband||(r.kind==Embark&&p.value("action","")=="embark_all"))
        return embark::garrison::Capture(base,c,p,r.garrison);
    if(r.method=="set_domain_control"){
        domestic::Choice prior;
        if(r.kind==Assign){
            if(!posts::state(c,p,prior.state,false))return false;
        }else if(!domestic::prior(r.kind,c,p,prior))return false;
        b.domesticBefore=std::move(prior.state);
        if(r.kind==Tradition||r.kind==Perk){
            domestic::traditionState(c,prior.target,b.domesticBefore);
            if(r.kind==Tradition)r.quote=tradition_quote::Describe(base,actor(c),c);
            b.funds=charge::Read(base,b.state,c);
            b.resources=b.funds.balances;
        }else if(r.kind==Cancel){
            const auto item=Resolve(base,sdk::db::CConstructionQueueItem,8,num(p,"queue_item_id"));
            if(!item||get(item+CConstructionQueueItem::paying_country)!=c||
               get(item+CConstructionQueueItem::queue)!=num(b.domesticBefore,"queue_id"))return false;
            b.domesticBefore["reserved_resources_raw"]=starbase::Reserved(base,item);
            b.reinforcementCancellation=design_cancellation::SingleBefore(base,c,num(b.domesticBefore,"queue_id"),num(p,"queue_item_id"));
            b.funds=charge::Read(base,b.state,c);
            b.resources=b.funds.balances;
        }else b.resources=charge::Read(base,world(),c).balances;
        return true;
    }
    if(r.kind==Proposal||r.kind==Reply||r.kind==Assign){
        if(r.method=="declare_war"){
            b.wars=wars::Read(base,actor(c),c);
            war_actions::BeginInvitation(base,c,p,b.wars);
            return yes(b.wars,"wars_available");
        }
        if(r.method=="propose_diplomatic_action"&&Treaties::tracksRelation(p.value("action",""))){
            r.relation=Treaties::prepare(base,c,num(p,"target_country_id"),p.at("action"),num(p,"envoy_id"),"paired",r.id);
            if(!r.relation||r.relation->before==r.relation->expect)return false;
        }
        if(r.kind==Assign)return true;
        r.probe=Treaties::begin(base,c,r.method,p,r.id.empty()?"peer":r.id,"paired",true);
        if(!r.probe)return false;
        const auto& t=r.probe;
        if(t->incoming&&t->requested){
            if(t->war!=InvalidId)r.settlement=Settlement::incoming(t);
            else r.relation=Treaties::prepare(base,c,t->actor,t->key,InvalidId,t->player,t->operation);
        }else if(!t->incoming&&t->war!=InvalidId){
            auto page=wars::Read(base,actor(c),c);
            r.settlement=Settlement::prepare(page,c,t->recipient,t->war,p.at("peace_status"),t->operation);
            if(r.settlement){
                r.settlement->proposal=t;
                r.settlement->player=t->player;
                r.settlement->priorTruce=Treaties::truce(base,c,t->recipient);
            }
        }
        return true;
    }
    if(r.kind==Add||r.kind==Remove){
        auto balance=influence(c);
        if(!balance)return false;
        b.influence=*balance;
        return claim(c,num(p,"system_id"),b.count,r.kind==Add?&b.quote:nullptr);
    }
    if(r.kind==Embark)return forces::orbitSource(r,b);
    auto id=num(p,"fleet_id");
    auto f=fleet(id);
    if(!f||!authority::OwnFleet(base,c,id))return false;
    if(explore::is(r))return explore::capture(r,b.orderId,b.anomaly);
    if(r.kind==Special){
        auto target=space::ReadSurveyState(base,c,num(p,"target_system_id"));
        if(special_entity::Find(base,target,p.at("type").get<std::string>(),num(p,"planet_id"))!=InvalidId||
           !specialQueue(r,r.identity,false))return false;
        b.funds=charge::Read(base,b.state,c);
        return true;
    }
    if(r.kind==SpecialCancel)return specialCancellation(r,false);
    if(!forces::prepare(r,id))return false;
    if(r.kind==Attack){
        const auto queued=fleet_attack::Existing(space::ReadFleet(base,c,id));
        if(!queued||!Read(f+CFleet::order_id,b.orderId))return false;
        b.attackQueue=*queued;
        if(b.orderId==InvalidId)b.orderId=0;
        return true;
    }
    if(r.kind==Retreat)return military::InCombat(f)==true;
    if(r.kind==Upgrade){
        if(!r.navy||r.navy->native==InvalidId)return false;
        b.orderId=r.navy->native;
        return true;
    }
    if(r.kind==Reinforce){
        auto q=queueItems(c,id);
        if(!q)return false;
        b.queued=std::move(*q);
        return true;
    }
    if(r.kind==HomeBase||r.kind==Merge||r.kind==Split||r.kind==SplitShip||r.kind==TemplateAdd||r.kind==TemplateRemove)return r.navy.has_value();
    if(r.kind==Land){
        auto manifest=armies::TransportManifest(base,c,id);
        // Shared P0 evidence includes the exact manifest and a disjoint
        // result partition. Bound the record without capping UI reads.
        if(!manifest||manifest->size()>army_receipts::Limit||
           (!r.originalLandingRoster.empty()&&r.originalLandingRoster!=*manifest))return false;
        b.roster=std::move(*manifest);
        r.groundLanding=invasion::Capture(base,c,id,num(p,"planet_id"),p.at("action")=="invade",
            yes(p,"append_queue"),yes(p,"replace_current"),b.roster,r.groundLanding);
        return bool(r.groundLanding);
    }
    if(!Read(f+CFleet::order_id,b.orderId)||Pointer(f+0x2c8)!=Pointer(base+0x3358200)||get(f+0x2e4))return false;
    if(b.orderId==InvalidId)b.orderId=0;
    return true;
}
bool federationBallot(const Record& r){
    return (r.kind==FederationVote&&!r.args.contains("war_invitation"))||(r.kind==Proposal&&(r.args.contains("law_key")||
        r.args.value("action","")=="action_vote_for_federation_type"));
}
J later(Record& r){
    J out=J::object();
    if(r.kind==EnactDecision&&yes(r.effect,"queue_append_confirmed"))return management::decisions::paired(r);
    if(r.localTerminal.is_object()&&!(r.method=="declare_war"&&yes(r.localTerminal,"war_started")))return r.localTerminal;
    if(r.method=="declare_war"){
        if(!r.priorWars.is_object())return out;
        // The peers may first see a war on different days. Refresh only
        // that war until the two snapshots agree, even for partial rosters.
        const auto state=world();
        const auto hours=state?get(state+sdk::rt::CGameState_date_hours):InvalidId;
        if(r.localTerminal.is_object()&&hours==r.warSnapshotHours)return r.localTerminal;
        if(!war_actions::ObserveInvitation(base,r.country,r.args,r.priorWars,out))out.clear();
        if(!r.localTerminal.is_object()&&joint::ballotEnd(out)){
            r.localTerminal=out;
            return out;
        }
        if(!war_actions::DeclarationResult(base,r.country,r.args,r.priorWars,out))
            return r.localTerminal.is_object()?r.localTerminal:out;
        const auto id=num(out,"war_id");
        if(id==InvalidId||(r.observedWar!=InvalidId&&id!=r.observedWar))
            return r.localTerminal.is_object()?r.localTerminal:J::object();
        r.observedWar=id;
        if(!jointWarConfirmed(r.args,out,r.country))return J::object();
        r.warSnapshotHours=hours;
        r.localTerminal=out;
        return out;
    }
    if(federationBallot(r)){
        if(!diplomatic_action::FollowVote(base,r.country,r.effect,out))return J::object();
        const auto phase=out.value("federation_vote_state","");
        if(phase=="passed"||phase=="failed"||phase=="expired_without_passage")r.localTerminal=out;
        return out;
    }
    if(r.kind==TemplateApply||r.kind==BeginUplift){
        out=empire_reforms::Follow(base,r.reform);
        if(out.is_object()&&empire_reforms::Terminal(r.reform,out))r.localTerminal=out;
        return out;
    }
    if(r.navy){
        out=forces::navy(r);
        if(forces::ended(out))return r.localTerminal=out;
    }
    if(r.kind==Land){
        out=forces::land(r);
        if(yes(out,"landing_terminal"))r.localTerminal=out;
        return out;
    }
    if(r.kind==Embark){
        out=forces::orbit(r);
        if(forces::orbitFinished(out))r.localTerminal=out;
        return out;
    }
    if(explore::is(r))return explore::later(r);
    if(r.kind==Yard&&r.ship){
        auto delivery=colonizer_build::ReadPaired(base,*r.ship);
        if(yes(delivery,"delivery_confirmed"))r.localTerminal=delivery;
        return delivery;
    }
    if(stations::building(r))return stations::follow(r);
    if(r.kind==PlatformUpgrade){
        out=starbase::platform::Follow(base,r.country,r.effect,r.platformInstalled);
        if(out.is_object()&&out.value("platform_refit_state","")!="executing")r.localTerminal=out;
        return out;
    }
    if(r.kind==TerraformStart){
        out=terraforming::Follow(base,r.country,r.terraform);
        if(out.is_object()&&out.contains("terraforming_state")&&out.at("terraforming_state")!="executing")r.localTerminal=out;
        return out;
    }
    if(r.kind==NationalProject){
        out=projects::ReadPairedResearch(base,r.nationalProject);
        if(out.is_object()&&(out.value("project_state","")=="completed"||out.value("project_state","")=="failed"))
            r.localTerminal=out;
        return out;
    }
    if(r.kind==Excavation){
        out=archaeology::FollowPaired(base,r.excavation);
        if(out.is_object()&&out.value("excavation_state","")!="executing"&&out.value("excavation_state","")!="outcome_unknown")
            r.localTerminal=out;
        return out;
    }
    if(r.kind==CollectData){
        out=projects::FollowPairedCollect(base,r.collecting);
        // Project cleanup can fall between the two clients' polls. Bind the
        // returned native effects on both ends independently of list cleanup.
        if(out.is_object()&&yes(out,"collect_dispatched_complete")&&out.contains("collect_observations")){
            for(auto& item:out.at("collect_observations"))if(item.is_array()&&item.size()==7)
                for(unsigned i=3;i<7;++i)item[i]=nullptr;
            out["orders_present"]=nullptr;
            if(!yes(out,"completion_confirmed"))out["collect_data_state"]="effect_observed";
        }
        if(out.is_object()&&out.value("collect_data_state","")!="executing"&&out.value("collect_data_state","")!="outcome_unknown")
            r.localTerminal=out;
        return out;
    }
    if(navigationAction(r.kind)){
        out=navigation::Observe(base,r.navigating);
        if(out.is_object()&&out.value("navigation_state","")!="executing"&&out.value("navigation_state","")!="outcome_unknown")
            r.localTerminal=out;
        return out;
    }
    if(megaFollow(r.kind)){
        out=special_native::upgrade::Follow(base,r.country,r.megastructure);
        if(yes(out,"completion_confirmed")||yes(out,"conversion_confirmed")||yes(out,"cancellation_confirmed"))r.localTerminal=out;
        return out;
    }
    if(r.kind==Disband){
        out=embark::garrison::FollowDisband(base,r.country,r.garrison);
        if(yes(out,"completion_confirmed"))r.localTerminal=out;
        return out;
    }
    if(r.kind==Special){
        if(!special_receipt::Matches(r.specialProof,num(r.effect,"native_order_id")))return {};
        out=special_receipt::Describe(r.specialProof);
        if(yes(out,"builder_attribution_confirmed")||out.contains("refund_step"))
            return r.localTerminal=out;
    }
    if(r.probe&&r.probe->Live()){
        r.probe->SampleFollowup();
        out=r.probe->Describe();out.erase("operation_id");
        out["action_key"]=r.probe->key;
        if(r.settlement&&r.probe->closure.load()){
            const auto& w=*r.settlement;
            if(auto verdict=Settlement::outcome(base,w)){
                for(auto k:{"terms_confirmed","war_end_confirmed","war_start_day","end_day","settlement_attribution","peace_status","observed_terms"})
                    if(verdict->contains(k))out[k]=verdict->at(k);
                out["truce_before"]=w.priorTruce;
                out["truce_after"]=Treaties::truce(base,w.country,w.other);
            }
        }
        if(auto closure=r.probe->closure.load()){
            out.update({{"war_start",closure->start},{"war_end",closure->end},
                {"attackers_surrendered",closure->attackers},{"defenders_surrendered",closure->defenders}});
        }
    }
    if(r.relation){
        auto state=Treaties::state(base,*r.relation);
        auto data=Treaties::readback(*r.relation,state);
        for(auto key:{"effect_before","effect_after","effect_observed","relation_field"})out[key]=data.at(key);
    }
    if(r.kind==Reinforce&&r.effect.contains("new_queue_items")){
        if(auto items=queueItems(r.country,num(r.args,"fleet_id"))){
            J retained=J::array();
            for(const auto& q:r.effect.at("new_queue_items"))if(items->contains(q.get<Id>()))retained.push_back(q);
            out["remaining_queue_items"]=std::move(retained);
            out["delivery_confirmed"]=false; // removal alone does not identify a ship
        }
    }
    if((r.kind==Service||r.kind==Attack||r.kind==Upgrade||r.kind==Special)&&r.effect.contains("native_order_id")){
        auto v=space::ReadFleet(base,r.country,num(r.args,"fleet_id"));
        if(v.readable&&v.controlled&&v.owned&&v.orders_readable){
            out.update({{"system_id",v.system_id},{"in_ftl",v.in_ftl},{"order_present",false},{"active",false}});
            for(size_t i=0;i<v.orders.size();++i){
                const auto& o=v.orders[i];
                if(o.id!=num(r.effect,"native_order_id")||o.token!=num(r.effect,"order_token"))continue;
                if(r.kind==Service&&r.method=="set_domain_control"&&
                   (!o.task||o.task_target!=num(r.args,"planet_id")))continue;
                if(r.kind==Special){
                    auto q=orderAt(v.fleet,i);
                    if(!sameLocation(q,r)||get(q+CFleetOrder::order_id)!=o.id||!o.mega_type||
                       r.args.at("type")!=engine::DefinitionKey(o.mega_type))continue;
                    out["reserved_resources_raw"]=specialResources(q);
                    if(o.progress)out["progress_raw"]=*o.progress;
                }
                out["order_present"]=true;out["active"]=o.active;
            }
        }
    }
    return out;
}
bool resolved(const Record& r,const J& v){
    if(!v.is_object())return false;
    if(r.method=="declare_war")return (jointWarConfirmed(r.args,v,r.country)&&
        (r.observedWar==InvalidId||num(v,"war_id")==r.observedWar))||
        (joint::sameVote(r.effect,v)&&joint::ballotEnd(v))||v.value("invitation_state","")=="superseded";
    if(federationBallot(r)){
        const auto phase=v.value("federation_vote_state","");
        return sameBallot(r.effect,v)&&
            (phase=="passed"||phase=="failed"||phase=="expired_without_passage");
    }
    if(r.kind==TemplateApply||r.kind==BeginUplift)return empire_reforms::Terminal(r.reform,v);
    if(r.kind==EnactDecision){
        if(!yes(r.effect,"queue_append_confirmed")||!yes(v,"completion_confirmed")||!yes(v,"decision_effect_returned")||
           v.value("event","")!="planet_decision_completed"||v.value("completion_basis","")!="native_decision_effect_returned"||
           num(v,"country_id")!=r.country||v.value("decision_key","")!=r.args.value("decision_key",""))return false;
        for(auto key:{"colony_id","carrier_id","carrier_type","queue_id","queue_item_id"})
            if(num(r.effect,key)==InvalidId||num(v,key)!=num(r.effect,key))return false;
        return true;
    }
    if(r.kind==Yard)return yardTerminal(r,v,stations::building(r));
    if(r.kind==PlatformUpgrade)return v.contains("platform_refit_state")&&v.at("platform_refit_state")!="executing"&&
        num(v,"queue_id")==num(r.effect,"queue_id");
    if(r.kind==TerraformStart){
        if(num(v,"planet_id")!=r.terraform.planet||num(v,"country_id")!=r.country||num(v,"link_index")!=r.terraform.link||
           v.value("target_planet_class","")!=r.terraform.target_class)return false;
        const auto phase=v.value("terraforming_state","");
        if(phase=="completed")return yes(v,"completion_confirmed")&&v.value("planet_class","")==r.terraform.target_class&&
            v.value("original_planet_class","")==r.terraform.original_class&&r.terraform.target_class!=r.terraform.original_class;
        if(phase=="cancelled")return yes(v,"cancellation_confirmed")&&num(v,"cancel_sequence")!=InvalidId&&
            num(v,"cancel_source")==r.source;
        return (phase=="interrupted"||phase=="outcome_unknown")&&!yes(v,"completion_confirmed");
    }
    if(r.kind==NationalProject)return num(v,"project_id")==num(r.args,"project_id")&&num(v,"country_id")==r.country&&
        v.value("action","")=="start_special_project"&&v.contains("project_key")&&v.at("project_key")==r.nationalProject.key&&
        ((v.value("project_state","")=="completed"&&num(v,"project_status_raw")==2&&yes(v,"completed")&&yes(v,"project_completion_confirmed"))||
         (v.value("project_state","")=="failed"&&num(v,"project_status_raw")==4&&yes(v,"failure_confirmed")));
    if(r.kind==Excavation)return num(v,"site_id")==num(r.args,"site_id")&&num(v,"native_order_id")==num(r.effect,"native_order_id")&&
        (v.value("excavation_state","")=="completed"||v.value("excavation_state","")=="effect_observed"||v.value("excavation_state","")=="interrupted");
    if(explore::research(r.kind))return num(v,"fleet_id")==num(r.args,"fleet_id")&&
        num(v,"planet_id")==num(r.args,"planet_id")&&num(v,"target_system_id")==num(r.args,"target_system_id")&&
        num(v,"ship_id")==num(r.effect,"ship_id")&&
        num(v,"native_order_id")==num(r.effect,"native_order_id")&&explore::ended(v);
    if(r.kind==CollectData)return num(v,"fleet_id")==num(r.args,"fleet_id")&&
        (v.value("collect_data_state","")=="completed"||v.value("collect_data_state","")=="effect_observed"||
         v.value("collect_data_state","")=="interrupted");
    if(navigationAction(r.kind))return num(v,"fleet_id")==num(r.args,"fleet_id")&&
        num(v,"native_order_id")==num(r.effect,"native_order_id")&&
        (v.value("navigation_state","")=="completed"||v.value("navigation_state","")=="effect_observed"||
         v.value("navigation_state","")=="interrupted");
    if(megaFollow(r.kind))return num(r.args,"megastructure_id")==num(v,"megastructure_id")&&
        v.value("action","")==r.args.value("action","")&&v.value("target_type","")==r.effect.value("target_type","")&&
        (yes(v,"completion_confirmed")||yes(v,"conversion_confirmed")||yes(v,"cancellation_confirmed"));
    if(r.kind==Disband)return yes(v,"army_removed")&&yes(v,"completion_confirmed")&&num(v,"army_id")==num(r.args,"army_id");
    if(r.kind==Embark)return !yes(r.effect,"completed")&&!yes(r.effect,"loss_confirmed")&&forces::orbitFinished(v);
    if(r.kind==Special)return num(v,"native_order_id")==num(r.effect,"native_order_id")&&
        (yes(v,"builder_attribution_confirmed")||v.contains("refund_step"));
    if(r.navy)return navyTerminal(r,v);
    if(r.kind==Land)return yes(v,"landing_terminal")&&v.value("manifest_count",0u)==r.effect.at("armies").size()&&
        v.value("native_order_id",InvalidId)==num(r.effect,"native_order_id");
    if(r.probe)return proposalComplete(v)||integrationEnded(v,false)||requestEnded(v)||(yes(v,"proposal_exact")&&
        (v.value("proposal_state","")=="rejected"||v.value("proposal_state","")=="expired"||invitationBallotClosed(v)));
    return false;
}
bool result(Record& r,const Before& b,bool single=false){
    Before now;now.state=world();
    const auto c=r.country;
    if(!clockAt(now)||now.state!=b.state||now.hours!=b.hours||now.step!=b.step||
       (!single&&targetCountry()!=c)||!authority::Actor(base,c,actor(c)))return false;
    auto& e=r.effect;
    const auto& p=r.args;
    e={{"observed",true},{"step",b.step},{"hours",b.hours},{"completed",false}};
    if(r.kind>=Additional||(r.kind==Service&&r.method=="set_domain_control"))
        return b.additionalProof&&b.additionalProof(e);
    if(r.kind==RetrofitTemplate)return template_retrofit::Result(base,c,p,b.retrofit,e);
    if(r.kind==SystemRestriction)return b.restriction&&system_restriction::Result(base,c,p,*b.restriction,e);
    if(r.kind==AutoResearch)return b.automatic&&auto_research::Result(base,c,p,*b.automatic,e);
    if(r.kind>=GalPropose&&r.kind<=GalFocus){
        if(!galactic_orders::Result(base,c,p,b.communityBefore,e)||!yes(e,"completed")||!yes(e,"readback_confirmed"))return false;
        e.update({{"observed",true},{"step",b.step},{"hours",b.hours},{"country_id",c}});
        return true;
    }
    if(r.kind>=SpyStart&&r.kind<=SpyAuto){
        if(!spy_orders::Result(base,c,p,b.spyBefore,e)||!yes(e,"completed")||!yes(e,"readback_confirmed"))return false;
        e.update({{"observed",true},{"step",b.step},{"hours",b.hours},{"country_id",c}});
        return true;
    }
    if((r.kind>=LeaderDismiss&&r.kind<=LeaderTask)||(r.kind==Assign&&(leader_orders::EnvoyAction(p.value("action",""))||leader_orders::FleetAction(p.value("action",""))))){
        if(!leader_orders::Result(base,c,p,b.leaderBefore,e))return false;
        e.update({{"observed",true},{"step",b.step},{"hours",b.hours},{"completed",true}});
        return true;
    }
    if(r.kind==ProxyWar){
        if(!war_actions::ProxyResult(base,c,p,b.proxyWar,e)||!yes(e,"proxy_war_confirmed"))return false;
        e.update({{"country_id",c},{"observed",true},{"step",b.step},{"hours",b.hours},{"completed",true}});
        return true;
    }
    if(r.kind==DefenderGoal){
        if(!war_actions::DefenderResult(base,c,p,b.defenderGoal,e))return false;
        e.update({{"observed",true},{"step",b.step},{"hours",b.hours},{"completed",true}});
        return true;
    }
    if(r.kind==ClearFleet||r.kind==GoMia)return fleet_group::Result(base,c,p,b.group,e);
    if(r.kind==FederationVote||(r.kind==Proposal&&(p.value("action","")=="action_vote_for_federation_law"||
       p.value("action","")=="action_vote_for_federation_type")))
    {
        if(!diplomatic_action::VoteResult(base,c,p,b.federationVote,e))return false;
        // This confirms the exact proposal or the member's own vote. A law
        // changing requires separate evidence of the final tally and law table.
        const bool submitted=r.kind==FederationVote?yes(e,"vote_recorded"):yes(e,"proposal_exact");
        e.update({{"observed",true},{"step",b.step},{"hours",b.hours},{"completed",submitted}});
        return submitted;
    }
    if(r.kind>=TemplateCreate&&r.kind<=GovernmentReform)
        return empire_reforms::Result(base,c,p,r.reform,e);
    if(r.kind==SpyArchive){
        if(single||!spy_event::ConfirmPairedArchive(base,r.spyArchive,r.source,r.serial,e))return false;
        e["archive_text_bytes"]=r.spyArchive.text.size();
        r.spyArchive={};
        return true;
    }
    if(chapter(r.kind)){
        if(single||!archaeology::ConfirmPairedArchive(base,r.archive,r.source,r.serial,e))return false;
        e["archive_text_bytes"]=r.archive.text.size();
        r.archive={};
        return true;
    }
    if(r.kind==Vote)return ballot::result(r,b.vote);
    if(exchange::handles(r.kind))return exchange::result(r,b.market,b.funds);
    if(management::handles(r.kind))return management::result(r,b.colonyState,b.funds);
    if(rights::handles(r.kind))return rights::result(r,b.domesticBefore);
    if(edicts::handles(r.kind))return edicts::result(r,b.domesticBefore,b.funds);
    if(r.kind==AutoDesign)return autoDesign::result(r,b.domesticBefore);
    if(r.kind==Design)return pairedDesign::result(r,b.design);
    if(r.kind==StationDismantle)return stations::removed(r,b.domesticBefore);
    if(r.kind==PlatformUpgrade){
        if(!starbase::platform::Result(base,c,b.domesticBefore,b.funds,e))return false;
        if(b.domesticBefore.contains("expected_refit_count")){
            e["expected_refit_count"]=b.domesticBefore.at("expected_refit_count");
            e["partial_execution"]=e.at("expected_refit_count")!=e.at("paid_refit_count");
        }
        return true;
    }
    if(r.kind==TerraformStart||r.kind==TerraformCancel)return terraforming::Receipt(base,c,r.kind==TerraformCancel,r.terraform,e);
    if(const auto kind=discoveryAction(r.kind))return discoveries::Result(base,c,*kind,r.empireDiscovery,e);
    if(const auto kind=empireChoice(r.kind))return empire_choices::Result(base,c,*kind,r.empire,e);
    if(const auto kind=logChoice(r.kind))return event_chains::Result(base,c,*kind,r.logEntry,e);
    if(r.kind==Relic)return relics::Receipt(base,c,r.identity,r.relic,e);
    if(r.kind==DesignRemove)return design_remove::Result(base,c,num(p,"design_id"),e);
    if(const auto agenda=agendaAction(r.kind))return council_agenda::Result(base,c,*agenda,r.agenda,e);
    if(const auto setting=armySetting(r.kind))
        return r.armySettingBefore&&army_settings::Result(base,c,*setting,p,*r.armySettingBefore,e);
    if(r.kind==NationalProject){
        auto project=projects::ReadPairedResearch(base,r.nationalProject);
        if(!project.is_object())return false;
        const auto status=project.value("project_state","");
        if(status!="completed"&&status!="failed"&&(status!="in_progress"||!yes(project,"native_research_queued")))return false;
        e.update(project);
        e["project_before_status_raw"]=0;
        const auto& price=r.nationalProject.upfrontCost;
        const auto paid=charge::Compare(b.funds,charge::Read(base,b.state,c),price.is_object()?price:J::object());
        e["stockpile_delta_raw"]=paid.at("stockpile_delta_raw");
        e["charge_matches_quote"]=price.is_object()?paid.at("charge_matches_quote"):J(nullptr);
        return true;
    }
    if(r.kind==Excavation){
        auto excavation=archaeology::FollowPaired(base,r.excavation);
        if(!excavation.is_object()||(!yes(excavation,"native_order_present")&&!yes(excavation,"completion_confirmed")))return false;
        e.update(excavation);
        e["completed"]=yes(excavation,"completion_confirmed");
        return true;
    }
    if(r.kind==CollectData)return projects::AcceptPairedCollect(base,r.collecting,e);
    if(navigationAction(r.kind)){
        if(!navigation::Accept(base,r.navigating,e))return false;
        e["completed"]=yes(e,"completion_confirmed");
        return true;
    }
    if(megaAction(r.kind))return special_native::upgrade::Receipt(base,c,r.megastructure,e);
    if(r.kind==Disband)return embark::garrison::Result(base,c,true,r.garrison,e);
    if(r.kind==Embark&&p.value("action","")=="embark_all"){
        if(embark::garrison::Result(base,c,false,r.garrison,e))return true;
        const auto& w=r.garrison;
        if(w.targets.empty())return false;
        e.update({{"planet_id",w.planet},{"colony_id",w.colony},{"army_ids",w.targets},
            {"army_count",w.targets.size()},{"transport_assignments",J::array()},
            {"unconfirmed_army_ids",w.targets},{"unconfirmed_count",w.targets.size()},
            {"embarked_count",0},{"partial_execution",nullptr},{"initial_readback_available",false}});
        return true;
    }
    if(r.kind==Attack){
        const auto id=num(p,"fleet_id"),target=num(p,"target_fleet_id");
        const auto mode=yes(p,"replace_current")?fleet_attack::Mode::Replace:fleet_attack::Mode::Append;
        const auto after=space::ReadFleet(base,c,id);
        const bool attack=p.at("action")=="direct_attack";
        if(!r.navy||!fleet_attack::Changed(b.attackQueue,after,b.orderId,target,mode,attack))return false;
        e["attack_when_in_range"]=attack;
        if(!attack)e.update({{"completed",true},{"follow_order_installed",true},
            {"completion_basis","non_attack_follow_order_installed"}});
        r.navy->native=b.orderId;
        r.navy->accepted=true;
        if(attack)force_orders::BindAttack(base,*r.navy,e);
        e["fleet_id"]=id;
        e.update({{"native_order_id",b.orderId},{"order_token",fleet_attack::Token},{"target_fleet_id",target},
            {"preceding_order_ids",b.attackQueue},{"native_order_ids",*fleet_attack::Existing(after)},
            {"prior_orders_preserved",mode!=fleet_attack::Mode::Replace},
            {"prior_orders_replaced",mode==fleet_attack::Mode::Replace&&!b.attackQueue.empty()}});
        return true;
    }
    if(r.method=="set_domain_control"){
        if(r.kind==Assign){
            if(!posts::result(r,b.domesticBefore))return false;
        }else if(!domestic::result(r,b.domesticBefore,b.hours))return false;
        const auto after=charge::Read(base,world(),c);
        if(r.kind==Cancel){
            domestic::refund(b.funds,after,e);
            // Only a native removal of the exact item and unchanged other
            // items may close one member of a reinforcement delivery watch.
            if(yes(e,"full_queue_transition_verified")&&yes(e,"cancellation_confirmed")&&b.reinforcementCancellation){
                design_cancellation::SingleAfter(base,b.reinforcementCancellation,single?r.id:std::string{},e);
                if(yes(e,"reinforcement_cancellation")){
                    e["refund_scope"]="single_queue_item";
                    if(single){
                        e["reinforcement_link_confirmed"]=e.contains("original_operation_id")&&e.at("original_operation_id").is_string();
                        e["cancellation_scope"]="one_reinforcement_queue_item";
                    }
                }
            }
        }
        if(r.kind==Tradition){
            // 796B75..796BA0 pays before applying scripted effects. The
            // roster proves adoption, the observed net delta alone cannot
            // distinguish payment from a reward in the same resource.
            const bool quoted=r.quote.is_object()&&yes(r.quote,"available")&&r.quote.contains("cost_raw");
            const auto cost=quoted?r.quote.at("cost_raw"):J::object();
            const auto delta=charge::Compare(b.funds,after,cost);
            e["cost_raw"]=quoted?cost:J(nullptr);
            e["stockpile_delta_raw"]=delta.at("stockpile_delta_raw");
            e["charge_matches_quote"]=quoted?delta.at("charge_matches_quote"):J(nullptr);
            e["charge_window"]="native_execute_including_adoption_effects";
            if(quoted&&delta.contains("unquoted_delta_raw"))e["unquoted_delta_raw"]=delta.at("unquoted_delta_raw");
        }
        const auto& balances=after.balances;
        e["resource_changes"]=nullptr;
        if(b.resources.is_object()&&balances.is_object()&&b.resources.size()==balances.size()){
            J changed=J::object();
            for(const auto& [key,value]:b.resources.items()){
                if(!balances.contains(key))return false;
                if(balances.at(key)!=value)changed[key]=J::array({value,balances.at(key)});
            }
            e["resource_changes"]=std::move(changed);
        }
        return true;
    }
    if(r.method=="declare_war"){
        if(b.wars.contains("joint_vote"))r.priorWars["joint_vote"]=b.wars.at("joint_vote");
        war_actions::ObserveInvitation(base,c,p,r.priorWars,e);
        if(!war_actions::DeclarationResult(base,c,p,b.wars,e)){
            if(single||!p.contains("invited_attacker_ids"))return false;
            // The native Execute can precede an invitee's decision by many
            // ticks. Keep the pre-command identities without retaining full
            // diplomatic snapshots or claiming an invitation was accepted.
            r.priorWars["wars_available"]=true;
            r.priorWars["wars"]=J::array();
            for(const auto& old:b.wars.at("wars"))r.priorWars["wars"].push_back({{"war_id",old.at("war_id")}});
            r.observedWar=num(e,"war_id");
            e.update(p);
            e.update({{"country_id",c},{"waiting_for","war_declaration"},
                {"readback_confirmed",false},{"completion_confirmed",false}});
            return true;
        }
        e["completed"]=true;
        return true;
    }
    if(r.kind==Proposal||r.kind==Reply){
        auto& t=r.probe;
        if(t&&!t->id&&!t->incoming&&(diplomatic_membership::Forwarded(t->key)||t->key==diplomatic_terms::TradeKey))t->ObserveInvitationBallot();
        if(!t||!t->id||(!t->incoming&&!t->sent&&!t->AwaitingBallot())||!t->Live())return false;
        auto outcome=t->result.load();
        if(outcome==dr::Result::Pending){
            const auto exact=t->ExactId();
            if((!t->AwaitingBallot()&&(t->incoming||!t->Match(dr::Exact(actor(t->recipient),exact),exact,1)))||
               !dr::Register(t))return false;
        }else if(outcome!=dr::Result::Accepted&&outcome!=dr::Result::Rejected)return false;
        e["proposal"]=later(r);
        e["completed"]=proposalComplete(e.at("proposal"));
        return true;
    }
    if(r.kind==Assign){
        e["completed"]=true;
        if(r.relation){
            auto data=later(r);
            e["envoy"]=data;return yes(data,"effect_observed");
        }
        const auto leader=num(p,"leader_id");
        auto person=science_leader::HiredScientist(base,actor(c),c,{leader});
        auto ship=science_leader::First(base,c,{num(p,"fleet_id")});
        if(!person||!ship||!science_leader::Located(base,person,*ship,{leader}))return false;
        e["ship_id"]=ship->ship.value;return true;
    }
    if(r.kind==Add||r.kind==Remove){
        Id after{};
        auto cash=influence(c);
        if(!cash||!claim(c,num(p,"system_id"),after,nullptr)||
           (r.kind==Add?after!=b.count+1:b.count!=after+1)||b.influence<INT64_MIN+b.quote)return false;
        e.update({{"claims_before",b.count},{"claims_after",after},{"influence_before_raw",std::to_string(b.influence)},
            {"influence_after_raw",std::to_string(*cash)},{"cost_raw",std::to_string(b.quote)},
            {"charge_matches_quote",*cash==b.influence-b.quote},{"completed",*cash==b.influence-b.quote}});
        return true;
    }
    if(r.kind==Embark){
        auto post=forces::orbit(r);
        e.update(post);
        if(!forces::orbitFinished(post))e["initial_readback_available"]=false;
        return true;
    }
    const auto id=num(p,"fleet_id");
    if(r.kind==HomeBase||r.kind==Split||r.kind==Merge||r.kind==SplitShip||r.kind==TemplateAdd||r.kind==TemplateRemove){
        if(!r.navy)return false;
        const auto state=forces::navy(r);
        const auto phase=state.value("naval_stage","");
        if(phase!="completed"&&(r.kind!=Merge||phase!="accepted"))return false;
        e.update(state);
        if(r.kind==Merge||r.kind==Split||r.kind==SplitShip)e["native_regroup_witness"]=r.navy->regroupWitness;
        if(state.contains("fleet_memberships"))e["fleets"]=state.at("fleet_memberships");
        e["completed"]=phase=="completed";
        return true;
    }
    if(!authority::OwnFleet(base,c,id))return false;
    auto f=fleet(id);
    if(explore::is(r))return explore::result(r,b.orderId,b.anomaly);
    if(r.kind==Retreat){
        if(military::InCombat(f)!=false)return false;
        e["action"]="retreat";e["fleet_id"]=id;e["country_id"]=c;
        e["left_combat"]=true;
        auto state=forces::navy(r);
        if(state.value("naval_stage","")=="completed"){
            e["completion"]=state;e["completed"]=true;
        }
        return true;
    }
    if(r.kind==Reinforce){
        auto after=queueItems(c,id);
        if(!after||after->size()<=b.queued.size())return false;
        for(auto q:b.queued)if(!after->erase(q))return false;
        if(after->empty()||after->size()>128)return false;
        if(!r.navy||r.navy->model==InvalidId)return false;
        e.update({{"fleet_id",id},{"country_id",c},{"action","reinforce"},{"template_id",r.navy->model}});
        e["new_queue_items"]=*after;
        e["template_id"]=r.navy->model;
        e["tracker_armed"]=forces::watchSupply(r,b.queued.empty());
#ifdef M56_PRODUCTION
        e["reinforcement_delivery_tracking"]=design_delivery::Bind(base,c,id,r.navy->model,r.navy->supply,e);
#endif
        return true;
    }
    if(r.kind==SpecialCancel){
        if(r.method=="order_fleet_move")return fleet_move::ConfirmRemoval(base,r.moveRemoval,e);
        const auto native=num(p,"native_order_id");
        auto view=space::ReadFleet(base,c,id);
        if(!view.owned||!view.controlled||!view.readable||!view.orders_readable||
           view.order_count!=view.orders.size()||!special_receipt::Matches(r.specialProof,native))return false;
        J remaining=J::array(),expected=J::array();
        for(const auto& item:view.orders)remaining.push_back(item.id);
        for(const auto& old:r.previousOrders)if(old!=native)expected.push_back(old);
        special_receipt::RefreshStation(r.specialProof);
        const auto proof=special_receipt::Describe(r.specialProof);
        if(remaining!=expected||!proof.contains("refund_step")||num(proof,"builder_ship_id")!=view.ship_id||
           num(proof,"refund_step")!=b.step)return false;
        for(const auto* key:{"builder_ship_id","builder_fleet_id","target_system_id","type","station_class","planet_id","primary_star_id",
              "native_order_id","refund_step","refund_hours",
              "refund_confirmed","refund_raw","credit_raw","native_refund_raw","reserved_table_cleared",
              "position_raw","refund_status","refund_window","no_credit_confirmed"})
            if(proof.contains(key))e[key]=proof.at(key);
        e.update({{"completed",true},{"cancellation_confirmed",true},{"other_orders_preserved",true},
                  {"preceding_order_ids",r.previousOrders},{"native_order_ids",remaining}});
        return true;
    }
    if(r.kind==Special){
        auto view=space::ReadFleet(base,c,id);
        if(!view.orders_readable||!view.order_count||view.order_count>100||view.order_count!=view.orders.size())return false;
        unsigned matches{};
        J ids=J::array();
        const auto& prior=r.previousOrders;
        bool append=yes(p,"append_queue");
        if(!prior.is_array()||(append&&view.orders.size()<=prior.size()))return false;
        for(size_t i=0;i<view.orders.size();++i){
            const auto& item=view.orders[i];
            if(item.id==InvalidId)return false;
            if(append&&i<prior.size()){
                if(prior.at(i)!=item.id)return false;
                continue;
            }
            if(item.target_system_id!=num(p,"target_system_id")||
               std::find(prior.begin(),prior.end(),J(item.id))!=prior.end()||
               std::find(ids.begin(),ids.end(),J(item.id))!=ids.end())return false;
            if(item.mega_type&&p.at("type")==engine::DefinitionKey(item.mega_type)){
                auto q=orderAt(view.fleet,i);
                if(!sameLocation(q,r)||get(q+CFleetOrder::order_id)!=item.id)return false;
                e["reserved_resources_raw"]=specialResources(q);
                e["native_order_id"]=item.id;e["order_token"]=item.token;++matches;
            }else if(!item.jump&&!item.move)return false;
            ids.push_back(item.id);
        }
        auto changes=charge::Compare(b.funds,charge::Read(base,b.state,c),J::object());
        e["stockpile_delta_raw"]=changes.at("stockpile_delta_raw");
        if(matches!=1||!special_receipt::Matches(r.specialProof,num(e,"native_order_id")))return false;
        e.update(special_receipt::Describe(r.specialProof));
        if(!e.contains("native_cost_raw")||e.at("native_cost_raw")!=e.at("reserved_resources_raw"))
            e["charge_confirmed"]=false;
        e["preceding_order_ids"]=prior;
        e["native_order_ids"]=ids;
        return matches==1;
    }
    if(r.kind==Upgrade){
        if(!r.navy||r.navy->native!=b.orderId||r.navy->arg!=num(p,"construction_queue_id")||
           !force_orders::ObserveUpgrade(base,*r.navy,&e))return false;
        e["native_upgrade_witness"]=forces::upgradeHulls(*r.navy);
        return true;
    }
    if(r.kind==Land){
        if(!invasion::Accept(base,r.groundLanding,e))return false;
        e["armies"]=b.roster;return true;
    }
    auto active=Pointer(f+0x2c8),none=Pointer(base+0x3358200);
    if(!active||!none||get(f+0x2e4)!=(active==none?1:0))return false;
    auto q=active==none?Pointer(Pointer(f+0x2d8)):active;
    if(!q||q==none||get(q+CFleetOrder::order_id)!=b.orderId)return false;
    e["native_order_id"]=b.orderId;e["order_token"]=get(q+0x18);
    if(r.kind==Service){
        bool repair=p.at("action")=="repair";
        if(!r.navy||r.navy->native!=b.orderId||Pointer(q)!=base+(repair?0x25c6520:0x25c1c00)||
           get(q+0x18)!=(repair?0x3052:0x32c9))return false;
        e.update({{"fleet_id",id},{"country_id",c},{"action",p.at("action")},{"order_acceptance_confirmed",true}});
        r.navy->accepted=true;
        return true;
    }
    return false;
}


bool payload(Ptr cmd,const Record& w,bool submitted){
    Record v;v.country=w.country;v.kind=w.kind;
    if(!decode(cmd,v))return false;
    auto p=w.args;
    if(w.kind==SpyArchive)return w.method==v.method&&p==v.args&&w.spyArchive==v.spyArchive;
    if(chapter(w.kind))return w.method==v.method&&p==v.args&&w.archive==v.archive;
    if(w.kind==Design)return w.args==v.args;
    if(w.kind==Special){
        p.erase("append_queue");p.erase("toward_system_id");
        return v.pointX==w.pointX&&v.pointY==w.pointY&&p==v.args;
    }
    if(w.method=="embark_army"){
        if(v.method!="order_army_action"||v.args.at("action")!="embark")return false;
        p["action"]="embark";
    }else if(w.method!=v.method)return false;
    if(w.kind==Land&&p.contains("army_id")){
        if(!armies::InTransport(base,w.country,num(p,"army_id"),num(p,"fleet_id")))return false;
        p.erase("army_id");
    }
    return p==v.args;
}
Record* find(Ptr cmd,Id source,Id serial){
    auto matches=[&](const Record& r){return r.identity==cmd&&r.source==source&&r.serial==serial&&r.stage==2;};
    if(host)return matches(local)?&local:nullptr;
    for(auto& r:peer)if(matches(r))return &r;
    return nullptr;
}
template<unsigned i> void callback(Ptr cmd){
    Record r;Before b;bool track=false;
    auto previous=dr::dispatch;
    if(reinterpret_cast<Ptr>(_ReturnAddress())==base+0x1c1d66b&&cmd&&mine(i)){
        try{
            auto serial=get(cmd+0x18),source=get(cmd+8);
            {
                std::lock_guard lock(guard);
                if(auto w=find(cmd,source,serial);w&&w->kind==i&&payload(cmd,*w,true)){
                    r=*w;w->stage=3;
                }
            }
            if(r.stage==2)track=snapshot(r,b);
        }catch(...){track=false;}
    }
    if constexpr(i==Special){
        special_receipt::Capture capture(r.specialProof);
        originals[i](cmd);
    }else if constexpr(i==EnactDecision){
        management::Capture capture(b.colonyState.invocation);
        originals[i](cmd);
    }else originals[i](cmd);
    dr::dispatch=previous;
    if(!track)return;
    try{
        if(!result(r,b)||!r.effect.is_object()||r.effect.empty())return;
        // Every branch must retain the actual Execute clock, including native
        // adapters that construct a fresh effect object on successful readback.
        r.effect.update({{"observed",true},{"step",b.step},{"hours",b.hours}});
        std::lock_guard lock(guard);
        auto finish=[&](Record& w){
            if(w.stage==3&&w.serial==r.serial&&w.source==r.source&&w.identity==r.identity){
                if(r.method=="declare_war"){
                    // A later attempt against the same principal cannot
                    // retrospectively prove an earlier unanswered invitation.
                    auto supersede=[&](Record& old){
                        if(old.priorWars.is_object()&&!old.localTerminal.is_object()&&old.country==r.country&&
                           num(old.args,"target_country_id")==num(r.args,"target_country_id")){
                            J vote=J::object();
                            if(!war_actions::ObserveInvitation(base,old.country,old.args,old.priorWars,vote))vote.clear();
                            if(!joint::ballotEnd(vote))vote["invitation_state"]="superseded";
                            old.localTerminal=std::move(vote);
                        }
                    };
                    for(auto& old:projectHistory)supersede(old);
                    if(!host)for(auto& old:peer)supersede(old);
                }
                if(r.kind==TerraformCancel){
                    auto cancelStart=[&](Record& start){
                        if(start.kind!=TerraformStart||start.stage!=4||start.country!=r.country||
                           start.terraform.planet!=r.terraform.planet||start.terraform.process!=r.terraform.process||
                           start.terraform.link!=r.terraform.link||start.terraform.target_class!=r.terraform.target_class||
                           start.localTerminal.is_object()||start.terminal.is_object())return;
                        start.localTerminal={{"terraforming_state","cancelled"},{"completion_confirmed",false},
                            {"country_id",r.country},{"planet_id",r.terraform.planet},{"link_index",r.terraform.link},
                            {"target_planet_class",r.terraform.target_class},{"original_planet_class",r.terraform.original_class},
                            {"cancellation_confirmed",true},{"cancel_sequence",r.serial},{"cancel_source",r.source},
                            {"refund_raw",r.effect.at("refund_raw")},{"refund_confirmed",r.effect.at("refund_confirmed")},
                            {"refund_status",r.effect.at("refund_status")},{"refund_matches_reserved",r.effect.at("refund_matches_reserved")},
                            {"reserved_resources_raw",r.effect.at("reserved_resources_raw")}};
                    };
                    if(host)for(auto& past:history)cancelStart(past);
                    else for(auto& past:peer)cancelStart(past);
                }
                r.identity=0;r.stage=4;w=std::move(r);
            }
        };
        if(host)finish(local);else for(auto& w:peer)finish(w);
    }catch(...){}
}
template<size_t... I> void installObservers(std::index_sequence<I...>){
    std::array<Execute,sizeof...(I)> hooks{&callback<I>...};
    for(unsigned i=0;i<layouts.size();++i){
        const auto& l=layouts[i];
        if(i==Yard||!slots(i)||Pointer(base+l.run)!=l.bytes)continue;
        auto at=reinterpret_cast<void*>(base+l.run);
        if(MH_CreateHook(at,reinterpret_cast<void*>(hooks[i]),reinterpret_cast<void**>(&originals[i]))!=MH_OK)continue;
        if(!originals[i]||MH_EnableHook(at)!=MH_OK){MH_RemoveHook(at);continue;}
        auto value=Pointer(base+l.run);
        if((value&255)==0xe9&&(value>>40)==(l.bytes>>40))patches[i].store(value);
    }
}
}
// Only a SP idler may use this path. Never store a command in the paired
// slots, call Post, or infer a result from the native call returning.
namespace {
bool soloFrame(Ptr image){
    std::uint8_t mp=1;
    const auto idler=Pointer(image+sdk::glob::g_CurrentInGameIdler);
    if(!image||!idler||!Read(idler+sdk::rt::CGameIdler_is_multiplayer,mp)||mp||
       !fleet_native::FrameReady(image)||(base&&base!=image))return false;
    if(!base)base=image;
    return true;
}
bool callSingle(Ptr p,Ptr fn) noexcept{
    __try{reinterpret_cast<Execute>(fn)(p);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void disposeSingle(Ptr p,Ptr vt) noexcept{
    __try{if(p&&Pointer(p)==vt&&Pointer(vt))
        reinterpret_cast<Ptr(*)(Ptr,unsigned)>(Pointer(vt))(p,1);}
    __except(EXCEPTION_EXECUTE_HANDLER){}
}
struct CommandOwner {
    Ptr cmd{},vt{};
    ~CommandOwner(){disposeSingle(cmd,vt);}
};
}
#include "p0_civic_query.inc"
#include "p0_resolution_query.inc"
void marketSession(std::string_view session){
    exchange::settlement::reset(session);
    explore::singles.clear();
    std::lock_guard lock(management::decisions::mutex);
    management::decisions::orders.clear();
}
void decisionEvents(Id c,std::string_view player,std::string_view date,J& events){
    management::decisions::events(c,player,date,events);
}
void decisionControl(Id c,std::string_view player,std::string_view op,const J& request,J& data){
    management::decisions::control(c,player,op,request,data);
}
#include "p0_edict_query.inc"
J budgetPage(Ptr image,Id c,const J& p){
    bool single=image&&soloFrame(image);
    if(!image||(!single&&(image!=base||c!=targetCountry()))||!authority::Actor(image,c,actor(c)))
        return {{"available",false},{"reason","budget_scope_unavailable"}};
    return budget::page(c,p);
}
J marketPage(Ptr image,Id c,const J& p){
    bool single=image&&soloFrame(image);
    if(!image||(!single&&(image!=base||c!=targetCountry()))||!authority::Actor(image,c,actor(c)))
        return {{"available",false},{"reason","market_scope_unavailable"}};
    return exchange::page(c,p,single);
}
J rightsPage(Ptr image,Id c,const J& p){
    bool single=image&&soloFrame(image);
    if(!image||(!single&&(image!=base||c!=targetCountry()))||!authority::Actor(image,c,actor(c)))
        return {{"available",false},{"reason","species_scope_unavailable"}};
    return rights::page(c,p,single);
}
J colonyPage(Ptr image,Id c,const J& p){
    bool single=image&&soloFrame(image);
    if(!image||(!single&&(image!=base||c!=targetCountry()))||!authority::Actor(image,c,actor(c)))
        return {{"available",false},{"reason","colony_scope_unavailable"}};
    return management::page(c,p,single);
}
void yardQueueChecks(Ptr image,Id c,bool reinforcement,J& page){
    if(!page.is_object()||!page.contains("rows")||!page.at("rows").is_array())return;
    if(reinforcement?!yes(page,"queued_items"):
       (page.value("category","")!="build_queue"&&page.value("category","")!="shipyard_queue"))return;
    const bool single=image&&soloFrame(image);
    const bool authorized=image&&num(page,"country_id")==c&&(single||(image==base&&c==targetCountry()))&&
        authority::Actor(image,c,actor(c));
    std::map<Id,std::map<Id,Id>> queues;
    bool any=false;
    for(auto& row:page.at("rows")){
        row["actions"]=J::array();
        row["management_actions"]=J::array();
        row["submission_supported"]=false;
        const auto id=num(row,"queue_item_id"),queue=num(row,"queue_id");
        auto unavailable=[&](const char* why){page["readback_complete"]=false;row["queue_check_reason"]=why;};
        if(!authorized||id==InvalidId||queue==InvalidId||(!reinforcement&&num(page,"queue_id")!=queue)){
            unavailable("queue_scope_unverified");continue;
        }
        const auto item=Resolve(image,sdk::db::CConstructionQueueItem,8,id);
        if(!item||get(item+CConstructionQueueItem::queue)!=queue||get(item+CConstructionQueueItem::paying_country)!=c){
            unavailable("queue_item_owner_unverified");continue;
        }
        if(reinforcement){
#ifdef M56_PRODUCTION
            // The target design in the template can have changed after
            // payment. Check both references; never identify the paid
            // order by searching for another ship of the current design.
            design_pair::Link link{id,queue,InvalidId,InvalidId,0};
            if(!yes(row,"paid_order_link_verified")||!authority::OwnFleet(image,c,num(row,"fleet_id"))||
               !design_pair::yardPayload(image,c,Pointer(item+CConstructionQueueItem::back),link)||
               link.reinforcement==InvalidId||link.reinforcement!=num(row,"template_id")||
               link.stage!=num(row,"paid_stage_index")||link.stage!=num(row,"stage_index")||
               link.which!=num(row,"paid_design_id")||!design_pair::reinforcementTarget(image,c,link)||
               link.reinforcementTarget!=num(row,"design_id")){
                unavailable("reinforcement_queue_link_unverified");continue;
            }
#else
            unavailable("reinforcement_queue_profile_unavailable");continue;
#endif
        }
        auto [it,newQueue]=queues.try_emplace(queue);
        auto& positions=it->second;
        if(newQueue){
            domestic::Choice snapshot;
            if(domestic::queue(c,row,snapshot)&&num(snapshot.state,"queue_id")==queue){
                Id index{};
                for(const auto& entry:snapshot.state.at("items"))positions.emplace(entry.get<Id>(),index++);
            }
        }
        const auto at=positions.find(id);
        if(at==positions.end()||(!reinforcement&&(num(row,"position")!=at->second||
           num(page,"queue_length")!=positions.size()))){
            unavailable("queue_position_unverified");continue;
        }
        const auto length=static_cast<Id>(positions.size());
        row["position"]=at->second;row["queue_length"]=length;
        management::queueOptions(c,id,at->second,length,single,row,page);
        const auto owner=Resolve(image,sdk::db::CConstructionQueue,sdk::rt::CConstructionQueue_id,queue);
        const auto array=owner+CConstructionQueue::items;
        const auto refs=owner?Pointer(array+sdk::rt::CPdxArray_data):0;
        if(!refs||get(owner+CConstructionQueue::owner)!=c||get(array+sdk::rt::CPdxArray_count)!=length||
           get(refs+4*at->second)!=id||Resolve(image,sdk::db::CConstructionQueueItem,8,id)!=item||
           get(item+CConstructionQueueItem::paying_country)!=c||get(item+CConstructionQueueItem::queue)!=queue){
            row["actions"]=J::array();row["management_actions"]=J::array();
            unavailable("queue_changed_during_validation");continue;
        }
        row["submission_supported"]=!row.at("management_actions").empty();
        any|=yes(row,"submission_supported");
    }
    page["any_submission_supported_on_page"]=any;
    if(!reinforcement)page.update({{"submission_supported",any},{"queue_actions_only",true},{"construction_supported",false}});
    page=management::annotateMenu(std::move(page),single);
}
bool installAnomalyReadback(Ptr image) noexcept {return explore::install(image);}
void disableAnomalyReadback() noexcept {
    if(!explore::watchImage||!explore::installedBytes)return;
    MH_DisableHook(reinterpret_cast<void*>(explore::watchImage+explore::finishRva));
    explore::installedBytes=0;
}
void anomalyChecks(Ptr image,Id c,Id f,J& page,bool paired){
    if(!image||(paired?(base!=image||c!=targetCountry()):!soloFrame(image))||
       !page.contains("systems")||!page.at("systems").is_array()||
       !authority::Actor(image,c,actor(c)))return;
    const bool science=explore::science(c,f,true);
    const auto pairedTargets=page.value("research_anomaly_targets",J::object());
    const bool exact=explore::ready(true)&&(!paired||yes(pairedTargets,"planet_id"));
    const bool system=explore::ready(true,true)&&(!paired||yes(pairedTargets,"target_system_id"));
    page["research_anomaly_targets"]={{"planet_id",exact},{"target_system_id",system}};
    const auto checks=[&](Id target,bool all,bool known){
        J choices=J::array();
        for(Id mode:{1u,2u}){
            J args={{"action","research_anomaly"},{all?"target_system_id":"planet_id",target},{"fleet_id",f},
                    {mode==1?"append_queue":"replace_current",true}};
            J choice={{"arguments",args},{"queue_mode",mode==1?"append":"replace"},
                      {"native_valid",nullptr},{"submitted",false},{"submission_supported",all?system:exact}};
            if(known&&science&&(all?system:exact)){
                CommandOwner cmd{0,image+layouts[all?SystemAnomaly:Anomaly].table};
                const bool valid=explore::make(c,f,target,true,cmd.cmd,mode,all);
                if(cmd.cmd&&Pointer(cmd.cmd)==cmd.vt)choice["native_valid"]=valid;
                if(!valid)choice["reason"]="native_validation_or_preparation_failed";
            }else choice["reason"]="fleet_anomaly_or_observer_unavailable";
            choices.push_back(std::move(choice));
        }
        return choices;
    };
    unsigned inspected{};
    for(auto& row:page.at("systems")){
        if(!row.contains("anomalies")||!row.at("anomalies").is_array()||row.at("anomalies").empty())continue;
        const auto id=num(row,"system_id");
        if(inspected++>=100){page["anomaly_checks_truncated"]=true;return;}
        if(id!=InvalidId)row["research_system_checks"]=checks(id,true,!explore::knownSystem(c,id).empty());
        for(auto& item:row.at("anomalies")){
            const auto planet=num(item,"planet_id");
            if(planet==InvalidId||!item.contains("key")||!item.at("key").is_string())continue;
            if(inspected++>=100){page["anomaly_checks_truncated"]=true;return;}
            item["research_checks"]=checks(planet,false,explore::known(c,planet)==item.at("key").get<std::string>());
        }
    }
}
void anomalyEvents(Id c,std::uint64_t scope,std::string_view date,J& events){
    for(auto it=explore::singles.begin();it!=explore::singles.end();){
        if(it->trace->session!=world()){it=explore::singles.erase(it);continue;}
        if(it->trace->country!=c||it->scope!=scope){++it;continue;}
        auto row=explore::observe(it->trace);
        if(!row.is_object()||row==it->last){++it;continue;}
        const bool ended=explore::ended(row);
        it->last=row;
        row.update({{"event",ended?"anomaly_research_ended":"anomaly_research_progress"},
                    {"game_date",date},{"operation_id",it->operation},{"urgent",ended}});
        events.push_back(std::move(row));
        if(ended)it=explore::singles.erase(it);else ++it;
    }
}
J singleAction(Ptr image,Id c,const J& params,const std::function<bool()>& live,std::uint64_t scope,std::string_view operation,
               empire_reforms::Watch* species_watch){
    J out={{"status","unavailable_action"},{"submitted",false},{"readback_confirmed",false}};
    if(!soloFrame(image)||!live()||!authority::Actor(image,c,actor(c))||!yes(params,"commit"))return out;
    const auto action=params.value("action","");
    const bool survey=action=="auto_survey"||action=="research_anomaly";
    const auto it=std::find(domestic::verbs.begin(),domestic::verbs.end(),action);
    const bool appointment=posts::role(action)!=nullptr;
    const auto trade=exchange::kind(params);
    const auto colonyAction=management::kind(params);
    const auto edictAction=edicts::kind(params);
    const auto rightAction=rights::kind(params);
    if(!rights::handles(rightAction)&&!edicts::handles(edictAction)&&!management::handles(colonyAction)&&!exchange::handles(trade)&&!appointment&&!survey&&action!="cast_vote"&&action!="auto_ship_design"&&it==domestic::verbs.end())return out;
    const auto surveyKind=action=="auto_survey"?Service:params.contains("target_system_id")?SystemAnomaly:Anomaly;
    const auto k=rights::handles(rightAction)?rightAction:edicts::handles(edictAction)?edictAction:management::handles(colonyAction)?colonyAction:exchange::handles(trade)?trade:appointment?Assign:survey?surveyKind:action=="cast_vote"?Vote:action=="auto_ship_design"?AutoDesign:Kind(Policy+(it-domestic::verbs.begin()));
    J args=params;
    if(!survey&&action!="assign_first_contact"&&!yes(args,"confirm"))return out;
    args.erase("confirm");
    if(exchange::handles(k))exchange::normalize(args);
    CommandOwner obj{0,base+layouts[k].table};
    const auto w=world();
    const char* appointmentFailure=nullptr;
    if(k==BeginUplift&&(!species_watch||!species_watch->CanTrack(c,scope,operation))){
        out["reason"]="uplift_project_receipt_tracking_unavailable";return out;
    }
    if(explore::research(k)&&(!scope||operation.empty()||explore::singles.size()>=256)){
        out["reason"]="anomaly_receipt_tracking_unavailable";return out;
    }
    const bool prepared=survey?explore::prepare(c,args,explore::research(k),obj.cmd):
        k==Assign?posts::prepare(c,args,obj.cmd,&appointmentFailure):k==Vote?ballot::prepare(c,args,obj.cmd):
        rights::handles(k)?rights::prepare(c,args,obj.cmd,out):
        edicts::handles(k)?edicts::prepare(c,args,obj.cmd,out):
        management::handles(k)?management::prepare(c,args,obj.cmd,out):
        k==AutoDesign?autoDesign::prepare(c,args,obj.cmd):exchange::handles(k)?exchange::prepare(c,args,obj.cmd,out):domestic::prepare(c,args,obj.cmd);
    if(!prepared||!obj.cmd||Pointer(obj.cmd)!=obj.vt||!localProfile(k)){
        if((rights::handles(k)||edicts::handles(k)||exchange::handles(k)||management::handles(k))&&out.contains("reason"))return out;
        out["reason"]=appointmentFailure?appointmentFailure:"native_profile_or_eligibility";
        if(k==Vote&&live()&&world()==w&&authority::Actor(image,c,actor(c))){
            J view=resolutionPage(image,c,{{"resolution_id",num(args,"resolution_id")}},true);
            if(view.contains("reason"))out["reason"]=view.at("reason");
            else if(!view.contains("current_resolution_id")||view.at("current_resolution_id")!=num(args,"resolution_id"))
                out["reason"]="not_current_resolution";
            else if(view.contains("ballots"))for(const auto& option:view.at("ballots")){
                if(option.at("vote")!=args.value("vote",""))continue;
                for(auto key:{"reason","native_valid","native_explanation"})if(option.contains(key))out[key]=option.at(key);
            }
            for(auto key:{"current_vote","current_resolution_id","vote_reason"})if(view.contains(key))out[key]=view.at(key);
        }
        if(appointment&&appointmentFailure&&live()&&world()==w)
            out.update(civic_query::appointment(c,args,obj.cmd,appointmentFailure));
        if(!prepared&&(k==Policy||k==Hire||k==Situation)&&live()&&authority::Actor(image,c,actor(c))){
            const auto detail=civic_query::explain(c,k,args);
            if(detail.contains("reason")&&detail.at("reason")!=nullptr&&detail.at("reason")!="readback_unavailable")out.update(detail);
        }
        if(k==AutoDesign&&live()&&authority::Actor(image,c,actor(c))){
            J prior;
            if(!autoDesign::ready())out["reason"]="auto_design_profile_unavailable";
            else if(autoDesign::state(c,prior)){
                out["auto_generate_designs"]=prior.at("auto_generate");
                out["reason"]=args.contains("auto_generate")&&args.at("auto_generate")==prior.at("auto_generate")?
                    "auto_design_setting_already_applied":"native_auto_design_validation_unavailable";
            }
        }
        if((k==Tradition||k==Perk)&&live()&&authority::Actor(image,c,actor(c))){
            if(!domestic::ready(k)||!tradition_quote::Profile(image))out["reason"]="tradition_profile_unverified";
            else {
                domestic::Choice probe;
                if(!domestic::tradition(c,args,probe)){
                    out["reason"]="tradition_definition_or_roster_unverified";
                    Id kind{};
                    if(probe.target&&Read(probe.target+0x80,kind)&&kind<=2&&(kind==2)!=(k==Perk)){
                        out["reason"]="tradition_action_mismatch";
                        out["required_action"]=kind==2?"ascension_perk":"tradition";
                    }
                }
                else if(probe.state.at("matches")!=0)out["reason"]="tradition_already_owned";
                else if(const auto* blocked=domestic::blockedTradition(c,probe))out["reason"]=blocked;
                else if(!obj.cmd||Pointer(obj.cmd)!=obj.vt||Pointer(obj.cmd+0x28)!=probe.target||
                    get(obj.cmd+0x20)!=c)out["reason"]="tradition_command_unverified";
                else {
                    auto why=tradition_quote::Rejection(image,actor(c),probe.target);
                    if(!why.empty())out["native_explanation"]=std::move(why);
                    const auto pre=tradition_quote::Prerequisite(image,actor(c),probe.target);
                    if(pre<0)out["reason"]="tradition_eligibility_unverified";
                    else if(!pre)out["reason"]="tradition_native_prerequisite_rejected";
                    else if(get(probe.target+0x80)==2){
                        auto slots=tradition_quote::Slots(image,actor(c));
                        out["reason"]=slots.is_object()&&slots.at("open")==0?"no_open_ascension_slot":"ascension_slot_or_validation_rejected";
                        out["ascension_slots"]=std::move(slots);
                    }
                    else {
                        const auto quote=tradition_quote::Describe(image,actor(c),c);
                        out["tradition_quote"]=quote;
                        out["reason"]=quote.at("can_cover_price")==false?
                            "tradition_insufficient_resources":"tradition_native_validation_rejected";
                    }
                }
            }
        }
        return out;
    }
    Record r{c,InvalidId,0,obj.cmd,k};
    if(k==Cancel)r.id=std::string(operation);
    bool decoded=appointment?posts::decode(obj.cmd,r):survey?explore::decode(obj.cmd,r):k==Vote?ballot::decode(obj.cmd,r):
        rights::handles(k)?rights::decode(obj.cmd,r):
        edicts::handles(k)?edicts::decode(obj.cmd,r):
        management::handles(k)?management::decode(obj.cmd,r):
        k==AutoDesign?autoDesign::decode(obj.cmd,r):exchange::handles(k)?exchange::decode(obj.cmd,r):domestic::decode(obj.cmd,r);
    Before before;
    if(!decoded||r.args!=args||!snapshot(r,before)||!domestic::valid(obj.cmd,k)||
       !soloFrame(image)||world()!=w||!live()||!authority::Actor(image,c,actor(c))){
        out["reason"]="native_payload_or_scope_changed";return out;
    }
    out.update({{"status","outcome_unknown"},{"submitted",nullptr},{"do_not_retry",true},{"action",action}});
    management::Capture capture(before.colonyState.invocation);
    if(!callSingle(obj.cmd,base+layouts[k].run))return out;
    out["submitted"]=true;
    if(!soloFrame(image)||world()!=w||!live())return out;
    if(!result(r,before,true)){
        if((rights::handles(k)||edicts::handles(k)||exchange::handles(k)||management::handles(k))&&r.effect.is_object())out["effect"]=r.effect;
        return out;
    }
    out.update({{"status","ok"},{"effect",r.effect},{"readback_confirmed",true},{"execution_verified",true},
                {"confirmation_scope",survey?"native_order_queued":"native_effect"},{"do_not_retry",false}});
    if(rights::handles(k)||edicts::handles(k)||(management::handles(k)&&k!=EnactDecision)||k==Policy||k==Perk||k==Tradition||k==Situation){
        out.update(fields(r.effect));
        out["completion_confirmed"]=yes(r.effect,"completed");
        out["readback_confirmed"]=yes(r.effect,"completed");
    }
    if(k==BeginUplift){
        species_watch->Track(std::move(r.reform),scope,operation);
        out.update({{"country_id",c},{"status","accepted"},{"accepted",true},{"do_not_retry",true},
            {"confirmation_scope","native_project_created"},{"completion_confirmed",false},
            {"readback_confirmed",false},{"late_readback_eligible",true}});
    }
    if(exchange::handles(k)){
        out.update(fields(r.effect));
        const bool done=yes(r.effect,"completed");
        out.update({{"confirmation_scope",k<TradeAdd?"instant_market_balances":"monthly_order_terms"},
            {"completion_confirmed",done},{"readback_confirmed",done},{"do_not_retry",!done}});
        if(!done)out.update({{"status","outcome_unknown"},{"reason","market_credit_not_observed"}});
    }
    if(survey){
        out.update(fields(r.effect));
        if(explore::research(k)){
            out.update({{"operation_phase","accepted"},{"native_accepted",true},{"completion_confirmed",false},
                        {"readback_confirmed",false},{"operation_confirmed",false},{"do_not_retry",true}});
            explore::singles.push_back({scope,std::string(operation),r.discovery,explore::observe(r.discovery)});
        }else out.update({{"confirmation_scope",args.contains("automation_options")?
            "fleet_automation_order_enabled":"fleet_auto_survey_order_enabled"},{"completion_confirmed",true}});
    }
    if(k==Cancel||k==Raise||k==Lower){
        for(auto key:{"queue_id","queue_item_id","cancellation_confirmed","refund_confirmed","refund_raw",
                      "reserved_resources_raw","stockpile_delta_raw","refund_matches_reserved","full_queue_transition_verified",
                      "reinforcement_cancellation","reinforcement_fleet_id","reinforcement_template_id","paid_design_id",
                      "paid_stage_index","refund_scope","original_operation_id","reinforcement_link_confirmed","cancellation_scope"})
            if(r.effect.contains(key))out[key]=r.effect.at(key);
        out["confirmation_scope"]=k==Cancel?"native_queue_removal":"native_adjacent_queue_swap";
    }
    if(action=="assign_first_contact")out.update({{"first_contact_id",args.at("first_contact_id")},
        {"leader_id",args.at("leader_id")},{"assignment_confirmed",true},{"completion_confirmed",true}});
    if(k==EnactDecision){
        out["country_id"]=c;out["decision_key"]=r.args.at("decision_key");
        for(auto name:{"queue_item_id","queue_id","colony_id","carrier_id","carrier_type","queued","cost_raw",
                       "charge_matches_quote","charge_confirmed","reserved_resources_raw","charge_raw","stockpile_delta_raw",
                       "unquoted_delta_raw","charge_window","work_done_raw","work_required_raw","decision_effect_returned"})
            if(r.effect.contains(name))out[name]=r.effect.at(name);
        if(yes(r.effect,"queued")){
            out.update({{"confirmation_scope","native_order_queued"},{"lifecycle_phase","queued"},{"accepted",true},
                {"queue_append_confirmed",true},{"queue_item_confirmed",true},{"readback_confirmed",false},
                {"completion_confirmed",false},{"do_not_retry",true}});
        }else if(yes(r.effect,"decision_effect_returned")){
            out.update({{"completion_confirmed",true},{"lifecycle_phase","completed"},
                {"completion_basis","native_decision_effect_returned"},{"do_not_retry",true}});
        }
    }
    return out;
}
J agenda(Ptr image,Id country,bool single){
    J out={{"available",false},{"reason","no_verified_current_member_ballot"}};
    ballot::State state;
    if(!image||(single?!soloFrame(image):(image!=base||country!=targetCountry()))||!ballot::read(country,state))return out;
    out=state.rights();
    out.update({{"available",true},{"resolution_id",state.resolution},{"resolution_key",state.key},
        {"current_vote",ballot::choices[state.value]},{"supporter_count",state.supporters.size()},
        {"opponent_count",state.opponents.size()},
        {"native_adapter",(single||mine(Vote))&&ballot::ready()},{"native_legality_checked_on_submit",true}});
    return out;
}
bool ownEntry(Ptr image,Ptr rva,Ptr before) noexcept {
    for(unsigned i=0;i<layouts.size();++i)if(layouts[i].run==rva&&layouts[i].bytes==before)
        return image==base&&mine(i);
    return false;
}
unsigned switchRole(bool now) noexcept{
    std::lock_guard lock(guard);
    host=now;cursor=rotating=0;
    for(auto& r:history){management::decisions::discard(r);dr::Retire(r.probe);}
    for(auto& r:peer){management::decisions::discard(r);dr::Retire(r.probe);}
    for(auto& r:projectHistory)dr::Retire(r.probe);
    dr::Retire(local.probe);
    history.clear();projectHistory.clear();projectRotation=0;local={};peer={};
    return enabled;
}
void bindYard(Ptr image) noexcept{
    auto code=Pointer(image+layouts[Yard].run);
    if((code&255)==0xe9)patches[Yard].store(code);
    colonizer_build::BindPairedValidation(image);
}
unsigned install(Ptr image,bool asHost){
    if(!image||(base&&base!=image)||enabled)return 0;
    base=image;host=asHost;
    installObservers(std::make_index_sequence<layouts.size()>{});
    auto diplomacy=dr::Install(image);
    using namespace missions;
    if(mine(Yard)&&colonizer_build::Install(image)){
        if(colonizer_build::DeliveryHookAvailable())enabled|=adapter("build_colony_ship");
        if(colonizer_build::MilitaryDeliveryAvailable())enabled|=adapter("build_military_ship");
    }
    // Each action negotiates its own observers. The legacy family bit is
    // an index, never permission to run a sibling whose profile failed.
    const auto publish=[&](std::string_view method,std::string_view key,bool valid){
        if(!valid)return;
        installedProfiles.set(key);
        enabled|=adapter(method);
        if(method=="set_domain_control")enabled|=domesticFlag(key);
        if(method=="order_military_action")enabled|=militaryExtended;
        if(method=="order_army_action")enabled|=armyExtended;
        if(method=="order_survey"||method=="order_fleet_move")
            enabled|=key=="assign_scientist"?scientistExtended:exploration;
    };
    const auto civic=[&](std::string_view key,bool valid){publish("set_domain_control",key,valid);};
    const bool designs=mine(Design)&&design_draft::CloneProfile(image);
    publish("create_ship_design","create_ship_design",designs);
    publish("create_ship_design","create_ship_design_from_hull",designs&&design_blank::Profile(image));
    publish("update_ship_design","update_ship_design",designs);
    civic("auto_ship_design",mine(AutoDesign)&&autoDesign::ready());
    civic("delete_ship_design",mine(DesignRemove)&&design_remove::Ready(image));
    for(unsigned k=Policy;k<=Perk;++k)civic(domestic::verbs[k-Policy],mine(k)&&domestic::ready(k));
    civic("edict_add",mine(EdictAdd)&&edicts::ready(EdictAdd));
    civic("edict_remove",mine(EdictRemove)&&edicts::ready(EdictRemove));
    civic("activate_relic",mine(Relic)&&relics::Profile(image));
    for(unsigned i=DiscoverAstral;i<=DiscoverArtifact;++i){
        const auto k=discoveries::Action(i-DiscoverAstral);
        civic(discoveries::Spec(k).action,mine(i)&&discoveries::Ready(image,k));
    }
    for(unsigned i=ShroudDelve;i<=IdeologyCancel;++i){
        const auto k=empire_choices::Action(i-ShroudDelve);
        civic(empire_choices::Spec(k).action,mine(i)&&empire_choices::Ready(image,k));
    }
    civic("track_event_chain",mine(ChainTrack)&&event_chains::Ready(image,event_chains::Action::Track));
    civic("pin_event_chain",mine(ChainPin)&&event_chains::Ready(image,event_chains::Action::Pin));
    civic("set_species_right",mine(SpeciesRight)&&rights::ready(SpeciesRight));
    civic("set_default_species_right",mine(DefaultSpeciesRight)&&rights::ready(DefaultSpeciesRight));
    civic("reset_species_rights",mine(ResetSpeciesRights)&&rights::ready(ResetSpeciesRights));
    civic("set_default_species",mine(SpeciesDefault)&&rights::ready(SpeciesDefault));
    civic("begin_uplifting",mine(BeginUplift)&&rights::ready(BeginUplift));
    civic("set_council_agenda",mine(AgendaSelect)&&council_agenda::Ready(image,council_agenda::Action::Select));
    civic("finish_council_agenda",mine(AgendaFinish)&&council_agenda::Ready(image,council_agenda::Action::Finish));
    civic("finish_council_agenda_early",mine(AgendaEarly)&&council_agenda::Ready(image,council_agenda::Action::Early));
    civic("start_special_project",mine(NationalProject)&&projects::ResearchProfile(image));
    for(unsigned k=TemplateCreate;k<=GovernmentReform;++k)civic(empire_reforms::Actions[k-TemplateCreate],mine(k));
    for(const auto* key:domesticNames){
        const auto k=management::kind({{"action",key}});
        if(const auto which=leader_orders::Kind(key);which)civic(key,mine(LeaderDismiss+*which)&&leader_orders::Profile(image,*which));
        else if(const auto spy=spy_orders::Kind(key);spy)civic(key,mine(SpyStart+*spy)&&spy_orders::Profile(image,*spy));
        else if(leader_orders::FleetAction(key))civic(key,mine(Assign)&&leader_orders::FleetProfile(image));
        else if(leader_orders::EnvoyAction(key))civic(key,mine(Assign)&&leader_orders::EnvoyProfile(image));
        else if(management::handles(k))civic(key,mine(k)&&management::ready(k));
        else if(posts::role(key))civic(key,mine(Assign)&&posts::ready());
    }
    civic("starbase_construction",mine(Yard));
    civic("starbase_dismantle",mine(StationDismantle));
    civic("starbase_upgrade_platforms",mine(PlatformUpgrade));
    civic("start_terraforming",mine(TerraformStart)&&commandTable(TerraformStart,base+cmd::start_terraformation_2::kVtableRva));
    civic("cancel_terraforming",mine(TerraformCancel));
    civic("cast_vote",mine(Vote)&&ballot::ready());
    civic(template_retrofit::Action,mine(RetrofitTemplate)&&template_retrofit::Profile(image));
    civic(system_restriction::Action,mine(SystemRestriction)&&system_restriction::Profile(image));
    for(unsigned i=0;i<additional::entries.size();++i){
        const auto& d=additional::entries[i];
        civic(d.action,mine(Additional+i)&&d.profile(image,d.action));
    }
    civic(additional::killer.action,mine(Service)&&use_planet_killer::Profile(image));
    civic(auto_research::Action,mine(AutoResearch)&&auto_research::Profile(image));
    for(unsigned i=0;i<galactic_orders::Actions.size();++i)
        civic(galactic_orders::Actions[i],mine(GalPropose+i)&&galactic_orders::Profile(image,i));
    installedProfiles.set("spy_event_archive",mine(SpyArchive)&&spy_event::PairedChoiceProfile(image));
    installedProfiles.set("rift_event_archive",mine(RiftArchive)&&archaeology::PairedRiftProfile(image));
    installedProfiles.set("market_buy",mine(TradeBuy)&&exchange::ready(TradeBuy));
    installedProfiles.set("market_sell",mine(TradeSell)&&exchange::ready(TradeSell));
    civic("market_trade",installedProfiles.has("market_buy")||installedProfiles.has("market_sell"));
    for(unsigned k=TradeAdd;k<=TradeRemove;++k)civic(exchange::verbs[k-TradeBuy],mine(k)&&exchange::ready(k));
    const bool special=mine(Special)&&special_native::Available(image)&&special_receipt::Install(image);
    publish("order_build_special_expansion","special_build",special);
    publish("order_build_special_expansion","special_cancel",special&&mine(SpecialCancel));
    publish("order_fleet_move","cancel_move",mine(SpecialCancel)&&special_native::QueueCancellationProfile(image));
    publish("order_build_special_expansion","special_upgrade",mine(MegaUpgrade));
    publish("order_build_special_expansion","special_dismantle",mine(MegaDismantle));
    publish("order_build_special_expansion","special_abort_dismantle",mine(MegaAbort));
    publish("claim","claim_add",mine(Add)&&claims::Available(image,false));
    publish("claim","claim_remove",mine(Remove)&&claims::Available(image,true));
    const bool proposal=mine(Proposal)&&diplomatic_action::Available(image);
    publish("propose_diplomatic_action","diplomatic_proposal",diplomacy&&proposal);
    publish("propose_diplomatic_action","envoy_relation",mine(Assign)&&diplomatic_action::VariantProfile(image,"action_improve_relation"));
    publish("propose_diplomatic_action","proxy_war",mine(ProxyWar)&&war_actions::ProxyProfile(image));
    publish("propose_diplomatic_action","defender_war_goal",mine(DefenderGoal)&&war_actions::DefenderProfile(image));
    publish("propose_diplomatic_action","agreement_draft",diplomacy&&proposal&&diplomatic_action::VariantProfile(image,"action_negotiate_existing_agreement"));
    publish("propose_diplomatic_action","trade_cancel",diplomacy&&proposal&&diplomatic_action::VariantProfile(image,"action_cancel_trade_deal"));
    publish("propose_diplomatic_action","trade_draft",diplomacy&&proposal&&diplomatic_action::VariantProfile(image,"action_offer_trade_deal"));
    publish("propose_diplomatic_action","federation_invite",proposal&&diplomatic_action::VariantProfile(image,"action_invite_to_federation"));
    publish("propose_diplomatic_action","federation_type",proposal&&diplomatic_action::VariantProfile(image,"action_vote_for_federation_type"));
    publish("propose_diplomatic_action","federation_law",proposal&&diplomatic_action::VariantProfile(image,"action_vote_for_federation_law"));
    publish("respond_diplomatic_offer","diplomatic_reply",diplomacy&&mine(Reply)&&diplomatic_inbox::Available(image));
    publish("respond_diplomatic_offer","war_invitation",mine(FederationVote)&&diplomatic_action::VoteProfile(image)&&war_actions::Available(image));
    publish("respond_diplomatic_offer","federation_vote",mine(FederationVote)&&diplomatic_action::VoteProfile(image));
    if(mine(Proposal)&&war_actions::Available(image))enabled|=adapter("declare_war");
    if(diplomacy&&mine(Proposal)&&war_actions::PeaceAvailable(image))enabled|=adapter("offer_peace");
    publish("order_survey","assign_scientist",mine(Assign)&&science_leader::Profile(image));
    publish("order_survey","auto_survey",mine(Service)&&explore::ready(false));
    publish("order_survey","research_anomaly",mine(Anomaly)&&explore::ready(true));
    publish("order_survey","research_system_anomalies",mine(SystemAnomaly)&&explore::ready(true,true));
    publish("order_survey","excavate_site",mine(Excavation)&&archaeology::PairedProfile(image));
    publish("order_survey","collect_data",mine(CollectData)&&projects::CollectReadbackProfile(image));
    const bool navigationReady=navigation::ReadbackProfile(image);
    publish("order_fleet_move","orbit_planet",mine(OrbitPlanet)&&navigationReady);
    publish("order_fleet_move","use_bypass",mine(UseBypass)&&navigationReady);
    publish("order_fleet_move","explore_bypass",mine(ExploreBypass)&&navigationReady);
    const bool embarkReady=mine(Embark)&&embark::Profile(image);
    if(embarkReady)enabled|=adapter("embark_army");
    publish("order_army_action","embark",embarkReady);
    publish("order_army_action","embark_all",embarkReady);
    publish("order_army_action","army_retreat",mine(Embark)&&embark::RetreatProfile(image));
    publish("order_army_action","disband",mine(Disband)&&embark::garrison::DisbandProfile(image));
    const bool landing=mine(Land)&&invasion::SubmissionProfile(image);
    publish("order_army_action","land",landing);
    publish("order_army_action","invade",landing);
    civic("set_army_deploy_in_orbit",mine(ArmyDeploy)&&army_settings::Ready(image,army_settings::Action::Deploy));
    civic("set_army_builder_inclusion",mine(ArmyBuilder)&&army_settings::Ready(image,army_settings::Action::Builder));
    const auto militaryAction=[&](const char* key,Kind k){
        publish("order_military_action",key,mine(k)&&military::Available(image,key));
    };
    militaryAction("retreat",Retreat);militaryAction("reinforce",Reinforce);
    militaryAction("split_template",Split);militaryAction("split_ship",SplitShip);
    militaryAction("template_add_one",TemplateAdd);militaryAction("template_remove_one",TemplateRemove);
    militaryAction("merge",Merge);militaryAction("upgrade",Upgrade);
    militaryAction("repair",Service);militaryAction("return_to_base",Service);
    militaryAction("set_home_base",HomeBase);
    publish("order_military_action","direct_attack",mine(Attack)&&fleet_attack::Profile(image));
    publish("order_military_action","follow_fleet",mine(Attack)&&fleet_attack::Profile(image));
    publish("order_military_action","clear_orders",mine(ClearFleet)&&fleet_group::Profile(image,false));
    publish("order_military_action","go_mia",mine(GoMia)&&fleet_group::Profile(image,true));
    return enabled;
}
missions::ActionProfiles actionProfiles() noexcept {
    auto result=installedProfiles;
    const auto basic=missions::nativeAdapters();
    result.set("move",basic&missions::adapter("order_fleet_move"));
    result.set("transport_move",basic&missions::adapter("order_army_action"));
    result.set("survey",basic&missions::adapter("order_survey"));
    result.set("stance",basic&missions::adapter("order_military_action"));
    return result;
}
bool siteChoiceReady(Ptr image) noexcept {
    return image&&image==base&&mine(SiteArchive)&&archaeology::PairedChoiceProfile(image);
}
bool handles(std::string_view method,const J& p){
    return missions::adapter(method)>=1024||
        (method=="resolve_event"&&p.value(choice_receipt::schema(p).stage,"")=="archive")||
        (method=="order_survey"&&p.contains("action"))||
        (method=="order_fleet_move"&&(navigation::IsAction(p.value("action",""))||p.value("action","")=="cancel"))||
        (method=="order_military_action"&&p.value("action","")!="stance")||
        (method=="order_army_action"&&p.value("action","")!="move");
}
const char* prepare(Ptr image,Id c,Id source,const std::string& id,const std::string& method,const J& raw,Ptr& command,J& out){
    J normalized;
    if(method=="set_domain_control"&&exchange::handles(exchange::kind(raw))){
        normalized=raw;exchange::normalize(normalized);
    }
    if(method=="order_military_action"&&raw.value("action","")=="merge"){
        const auto merge=fleet_merge::Parse(raw);
        if(!merge||raw.size()!=3+raw.contains("cancel_orders"))return "merge_fleet_fields_mismatch";
        normalized=merge->payload();
    }
    const auto& p=normalized.is_null()?raw:normalized;
    bool design=method=="create_ship_design"||method=="update_ship_design";
    // All domain actions share the same segmented evidence stream. A favor
    // offer or spy asset list can exceed the old inline request ceiling too.
    const bool domainAction=method=="set_domain_control";
    const bool reform=domainAction&&p.contains("action")&&p.at("action").is_string()&&
        empire_reforms::Kind(p.at("action").get_ref<const std::string&>()).has_value();
    if(!host||image!=base||command||!authority::Actor(base,c,actor(c))||c!=targetCountry()||
       !handles(method,p))return "paired_scope_or_arguments";
    const bool agreement=method=="propose_diplomatic_action"&&p.contains("agreement");
    const bool draft=method=="propose_diplomatic_action"&&(p.contains("trade")||p.value("action","")==war_actions::ProxyAction||agreement||p.value("action","")=="set_defender_war_goal");
    if(design&&p.dump(-1,' ',true).size()>designs::PairedRecipeBytes)return "design_recipe_exceeds_paired_budget";
    if(!design&&p.dump(-1,' ',domainAction).size()>(draft?diplomatic_terms::MaxPairedDraftBytes:domainAction?reform_limits::DraftBytes:768u))
        return reform?"paired_reform_evidence_too_large":domainAction?"paired_action_evidence_too_large":"paired_scope_or_arguments";
    auto target=num(p,"target_country_id"),f=num(p,"fleet_id"),army=num(p,"army_id"),planet=num(p,"planet_id");
    auto action=p.value("action","");
    auto live=[&]{return authority::OwnFleet(base,c,f)&&c==targetCountry();};
    bool ok=false;
    J quote=nullptr,designQuote=nullptr,nativeArgs;
    archaeology::PairedArchive archive;
    spy_event::PairedArchive spyArchive;
    if(method=="resolve_event"&&p.value("spy_stage","")=="archive"){
        if(!mine(SpyArchive)||!spy_event::PairedChoiceProfile(image)||!p0::events_held(c)||
           !spy_event::PreparePairedArchive(base,c,p,command,nativeArgs,spyArchive))
            return "spy_archive_preflight_failed";
        ok=true;
    }else if(method=="resolve_event"&&p.value("site_stage","")=="archive"){
        const bool ready=p.contains("astral_rift_id")?mine(RiftArchive)&&archaeology::PairedRiftProfile(image):siteChoiceReady(image);
        if(!ready||!p0::events_held(c)||!archaeology::PreparePairedArchive(base,c,p,command,nativeArgs,archive))
            return "site_archive_preflight_failed";
        ok=true;
    }else if(design){
        if(method=="create_ship_design"?(p.contains("expected_version")||p.contains("revision_mode")):!p.contains("expected_version"))
            return "invalid_design_revision_mode";
        const bool fresh=p.contains("hull_key");
        if(fresh==p.contains("base_design_id")||(fresh&&(method!="create_ship_design"||
           p.contains("quote_starbase_id")||!installedProfiles.has("create_ship_design_from_hull"))))
            return "invalid_or_unavailable_design_source";
        const auto verdict=design_draft::PreparePaired(base,c,p,command);
        if(!yes(verdict,"valid")||!yes(verdict,"native_command_valid")||!yes(verdict,"native_stage_valid"))
            return "design_invalid_validate_draft_for_details";
        if(fresh&&(!yes(verdict,"country_unlocked")||!yes(verdict,"designer_selectable")||
           verdict.value("draft_source","")!="native_hull_designer"||!verdict.contains("hull_key")||
           verdict.at("hull_key")!=p.at("hull_key")))return "native_hull_selection_unverified";
        if(p.contains("quote_starbase_id")){
            if(!yes(verdict,"cost_complete")||!yes(verdict,"reference_quote_matches")||
               num(verdict,"quoted_stage_index")!=0||num(verdict,"quote_starbase_id")!=num(p,"quote_starbase_id")||
               num(verdict,"reference_design_id")!=num(p,"base_design_id")||!verdict.contains("cost_raw")||
               !verdict.at("cost_raw").is_object())return "native_yard_quote_unverified";
            designQuote=J::object();
            for(auto key:{"quote_starbase_id","cost_scope","quoted_stage_index","cost_complete","cost_raw","reference_quote_matches",
                          "reference_design_id","cost_source","cost_incomplete_reasons","effective_cost","includes_growth_upgrades"})
                if(verdict.contains(key))designQuote[key]=verdict.at(key);
            if(designQuote.dump().size()>4096)return "yard_quote_exceeds_receipt_bound";
        }
        ok=true;
    }else if(method=="set_domain_control"&&leader_orders::FleetAction(action)){
        ok=yes(p,"commit")&&mine(Assign)&&leader_orders::Prepare(base,c,p,command);
        if(!ok)return "fleet_leader_not_prepared";
    }else if(method=="set_domain_control"&&leader_orders::EnvoyAction(action)){
        ok=yes(p,"commit")&&mine(Assign)&&leader_orders::Prepare(base,c,p,command);
        if(!ok)return "envoy_post_not_prepared";
    }else if(const auto d=additional::Find(action);method=="set_domain_control"&&d){
        const auto kind=d==&additional::killer?static_cast<unsigned>(Service):
            Additional+static_cast<unsigned>(d-additional::entries.data());
        ok=mine(kind)&&d->profile(base,d->action)&&d->prepare(base,c,p,command,out);
        if(!ok)return "native_player_action_not_prepared";
    }else if(method=="set_domain_control"&&action==auto_research::Action){
        ok=mine(AutoResearch)&&auto_research::Prepare(base,c,p,command,out);
        if(!ok)return "auto_research_not_prepared";
    }else if(method=="set_domain_control"&&action==system_restriction::Action){
        ok=mine(SystemRestriction)&&system_restriction::Prepare(base,c,p,command,out);
        if(!ok)return "system_restriction_not_prepared";
    }else if(method=="set_domain_control"&&action==template_retrofit::Action){
        ok=yes(p,"commit")&&mine(RetrofitTemplate)&&template_retrofit::Prepare(base,c,p,command);
        if(!ok)return "fleet_template_retrofit_not_prepared";
    }else if(const auto gal=galactic_orders::Kind(action);method=="set_domain_control"&&gal){
        ok=yes(p,"commit")&&mine(GalPropose+*gal)&&galactic_orders::Prepare(base,c,p,command);
        if(!ok)return "community_command_not_prepared";
    }else if(const auto spy=spy_orders::Kind(action);method=="set_domain_control"&&spy){
        ok=yes(p,"commit")&&mine(SpyStart+*spy)&&spy_orders::Prepare(base,c,p,command);
        if(!ok)return "spy_command_not_prepared";
    }else if(const auto which=leader_orders::Kind(action);method=="set_domain_control"&&which){
        ok=yes(p,"commit")&&mine(LeaderDismiss+*which)&&leader_orders::Prepare(base,c,p,command);
        if(!ok)return "leader_command_not_prepared";
    }else if(const auto k=empire_reforms::Kind(action);method=="set_domain_control"&&k){
        ok=mine(TemplateCreate+*k)&&empire_reforms::Prepare(base,c,p,command,nativeArgs,out);
        if(!ok)return "empire_reform_not_prepared";
        if(out.contains("cost_raw"))quote=out.at("cost_raw");
    }else if(method=="set_domain_control"&&starbase::Handles(p)){
        const auto kind=action=="starbase_construction"?Yard:action=="starbase_upgrade_platforms"?PlatformUpgrade:StationDismantle;
        if(!yes(p,"commit")||!mine(kind))return "station_profile_unavailable";
        auto prepared=starbase::Submit(image,c,p,[&]{return c==targetCountry()&&authority::Actor(image,c,actor(c));},&command);
        ok=prepared.value("status","")=="prepared";
        if(!ok){out=prepared;return "station_order_not_prepared";}
        if(kind!=StationDismantle)quote=prepared.at("cost_raw");
    }else if(method=="set_domain_control"&&terraforming::IsAction(action)){
        if(!mine(action=="cancel_terraforming"?TerraformCancel:TerraformStart))return "terraforming_profile_unavailable";
        ok=terraforming::PreparePaired(image,c,p,command,nativeArgs,out);
        if(!ok)return "terraforming_order_not_prepared";
    }else if(const auto discover=discoveries::Kind(action);method=="set_domain_control"&&discover){
        ok=mine(DiscoverAstral+static_cast<unsigned>(*discover))&&discoveries::Prepare(base,c,*discover,p,command,out);
    }else if(const auto choice=empire_choices::Kind(action);method=="set_domain_control"&&choice){
        ok=mine(ShroudDelve+static_cast<unsigned>(*choice))&&empire_choices::Prepare(base,c,*choice,p,command,out);
    }else if(const auto log=event_chains::Kind(action);method=="set_domain_control"&&log){
        ok=mine(ChainTrack+static_cast<unsigned>(*log))&&event_chains::Prepare(base,c,*log,p,command,out);
    }else if(method=="set_domain_control"&&action=="activate_relic"){
        ok=mine(Relic)&&relics::PreparePaired(base,c,p,command,out);
    }else if(method=="set_domain_control"&&action=="delete_ship_design"){
        const auto designId=num(p,"design_id");
        ok=mine(DesignRemove)&&design_remove::Prepare(base,c,designId,p,command,out);
        if(ok)nativeArgs=design_remove::Arguments(designId);
    }else if(const auto agenda=council_agenda::Kind(action);method=="set_domain_control"&&agenda){
        ok=mine(AgendaSelect+static_cast<unsigned>(*agenda))&&council_agenda::Prepare(base,c,*agenda,p,command,out);
    }else if(const auto setting=army_settings::Kind(action);method=="set_domain_control"&&setting){
        ok=mine(ArmyDeploy+static_cast<unsigned>(*setting))&&army_settings::Prepare(base,c,*setting,p,command,out);
    }else if(method=="set_domain_control"&&action=="start_special_project"){
        ok=mine(NationalProject)&&projects::PreparePairedResearch(base,c,p,command,nativeArgs,out);
    }else if(method=="set_domain_control"){
        const char* assignmentFailure=nullptr;
        ok=posts::role(action)?posts::prepare(c,p,command,&assignmentFailure):action=="cast_vote"?ballot::prepare(c,p,command):
            action=="auto_ship_design"?autoDesign::prepare(c,p,command):
            rights::handles(rights::kind(p))?(mine(rights::kind(p))&&rights::prepare(c,p,command,out,true)):
            edicts::handles(edicts::kind(p))?edicts::prepare(c,p,command,out):
            management::handles(management::kind(p))?management::prepare(c,p,command,out):
            exchange::handles(exchange::kind(p))?exchange::prepare(c,normalized,command,out):domestic::prepare(c,p,command);
        if(assignmentFailure)return assignmentFailure;
    }else if(method=="build_military_ship"||method=="build_colony_ship"){
        if((method=="build_colony_ship")!=(num(p,"species_id")!=InvalidId)||
           (p.contains("build_token")&&(!token(p.at("build_token"))||p.at("build_token")!=id)))
            return "ship_token_must_match_operation_id";
        if(p.contains("ship_role")&&(method!="build_military_ship"||!p.at("ship_role").is_string()||p.at("ship_role")==""))return "invalid_ship_role";
        J cost;
        ok=colonizer_build::PreparePaired(base,c,num(p,"starbase_id"),num(p,"design_id"),num(p,"species_id"),command,cost,p.value("ship_role",""));
        if(ok)quote=cost.at("cost_raw");
    }else if(method=="order_build_special_expansion"&&special_native::upgrade::Action(action)){
        if(!mine(action=="upgrade"?MegaUpgrade:action=="dismantle"?MegaDismantle:MegaAbort))
            return "megastructure_action_profile_unavailable";
        out=special_native::upgrade::Prepare(base,c,p,command);
        ok=out.value("status","")=="prepared"&&command;
        if(!ok)return "megastructure_action_not_prepared";
        quote=out.at("cost_raw");
    }else if(method=="order_fleet_move"&&action=="cancel"){
        const auto native=num(p,"native_order_id");
        if(p.size()!=4||!yes(p,"commit")||native==InvalidId||!mine(SpecialCancel))return "explicit_single_move_required";
        special_native::CancelMove(base,c,f,native,&command);
        ok=command!=0;
    }else if(method=="order_build_special_expansion"&&action=="cancel"){
        if(p.size()!=4||!yes(p,"commit")||!mine(SpecialCancel))return "explicit_single_special_order_required";
        ok=special_native::PrepareCancel(base,c,f,num(p,"native_order_id"),command);
    }else if(method=="order_build_special_expansion"){
        auto targetSystem=num(p,"target_system_id");
        if((yes(p,"append_queue")&&yes(p,"replace_current"))||p.contains("planet_id")==p.contains("toward_system_id")||
           special_entity::Find(base,space::ReadSurveyState(base,c,targetSystem),p.value("type",""),planet)!=InvalidId)
            return "special_site_or_queue_not_clear";
        if(planet!=InvalidId)
            ok=special_native::PreparePairedBody(base,c,f,targetSystem,p.value("type",""),planet,command,quote,
                                         yes(p,"append_queue"),yes(p,"replace_current"));
        else ok=special_native::PreparePaired(base,c,f,targetSystem,p.value("type",""),num(p,"toward_system_id"),command,quote,
                                         yes(p,"append_queue"),yes(p,"replace_current"));
    }else if(method=="propose_diplomatic_action")
        ok=action==war_actions::ProxyAction?mine(ProxyWar)&&war_actions::PrepareProxy(base,c,p,command):
            action=="set_defender_war_goal"?mine(DefenderGoal)&&war_actions::PrepareDefender(base,c,p,command):
            agreement?diplomatic_action::PrepareDraft(base,c,target,p,command,&nativeArgs):
            p.contains("stacks")?action=="action_sow_peace"&&diplomatic_action::PrepareDraft(base,c,target,p,command):
            p.contains("favors")?diplomatic_action::PrepareDraft(base,c,target,p,command):
            (action=="action_offer_trade_deal"||action=="action_cancel_trade_deal"||action=="action_vote_for_federation_law"||
             action=="action_invite_to_federation"||action=="action_vote_for_federation_type")?diplomatic_action::PrepareDraft(base,c,target,p,command):
            !p.contains("trade")&&!p.contains("deal_id")&&!p.contains("law_key")&&!p.contains("agreement")&&!p.contains("federation")&&diplomatic_action::PreparePaired(base,c,target,action,num(p,"envoy_id"),command);
    else if(method=="respond_diplomatic_offer"&&(p.contains("war_invitation")||p.contains("federation_vote")))
        ok=(yes(p,"war_invitation")||yes(p,"federation_vote"))&&diplomatic_action::PrepareVote(base,c,p,command);
    else if(method=="respond_diplomatic_offer")
        ok=p.contains("accept")&&p.at("accept").is_boolean()&&
           diplomatic_inbox::PreparePaired(base,c,num(p,"actor_id"),p.value("proposal_id",""),yes(p,"accept"),command);
    else if(method=="claim")
        ok=p.contains("remove")&&p.at("remove").is_boolean()&&claims::PreparePaired(base,c,num(p,"system_id"),yes(p,"remove"),command);
    else if(method=="declare_war"||method=="offer_peace")
        ok=war_actions::PreparePaired(base,c,target,p.value("casus_belli",""),p.value("war_goal",""),
            num(p,"war_id"),p.value("peace_status",""),command,p);
    else if(method=="order_survey"&&action=="assign_scientist"&&yes(p,"commit")){
        science_leader::Assign(base,c,f,num(p,"leader_id"),live,&command);ok=command!=0;
    }else if(method=="order_survey"&&yes(p,"commit")&&(action=="research_anomaly"||action=="auto_survey")){
        nativeArgs=p;
        ok=explore::prepare(c,nativeArgs,action=="research_anomaly",command);
    }else if(method=="order_survey"&&action=="excavate_site"){
        ok=mine(Excavation)&&archaeology::PreparePaired(base,c,p,command,nativeArgs,out);
    }else if(method=="order_survey"&&action=="collect_data"){
        ok=mine(CollectData)&&projects::PreparePairedCollect(base,c,p,command,nativeArgs,out);
    }else if(method=="order_fleet_move"&&navigation::IsAction(action)){
        ok=navigation::Prepare(base,c,p,command,nativeArgs,out);
    }else if(method=="order_military_action"){
        if(fleet_group::Handles(action)){
            auto result=fleet_group::Dispatch(base,c,p,false,live,&command);
            if(!command||!yes(result,"currently_available")){out=std::move(result);return "native_fleet_group_not_prepared";}
            nativeArgs=result.at("arguments");
            ok=true;
        }else if(action=="direct_attack"||action=="follow_fleet"){
            const auto mode=fleet_attack::Selection(p);
            if(!mode||p.size()!=3+unsigned(p.contains("append_queue"))+unsigned(p.contains("replace_current")))
                return "attack_queue_fields_mismatch";
            auto result=fleet_attack::Dispatch(base,c,f,num(p,"target_fleet_id"),false,live,&command,*mode,action=="direct_attack");
            ok=yes(result,"currently_available")&&command;
            if(!ok){out=std::move(result);return action=="direct_attack"?"native_attack_not_prepared":"native_follow_not_prepared";}
            nativeArgs=p;
            nativeArgs.erase("append_queue");
            if(*mode!=fleet_attack::Mode::Replace)nativeArgs.erase("replace_current");
        }else if(action=="set_home_base"){
            const auto target=num(p,"starbase_id");
            if(p.size()!=3||f==InvalidId||target==InvalidId||!mine(HomeBase))return "home_base_fields_or_observer_unavailable";
            const auto before=force_orders::Military(base,c,f,action,target,id);
            if(!before)return "home_base_template_or_paid_orders_unverified";
            ok=military::PreparePaired(base,c,f,action,target,command);
            nativeArgs=p;
            nativeArgs.update({{"template_id",before->model},{"manual_template",before->homeBefore.manual!=0}});
        }else if(action=="merge"){
            const auto merge=fleet_merge::Parse(p);
            const auto before=merge?force_orders::Military(base,c,f,action,InvalidId,id,&*merge):std::nullopt;
            if(!before||before->regroupWitness.dump().size()>81920u)return "merge_fleet_evidence_unavailable_or_too_large";
            ok=merge&&military::PreparePairedMerge(base,c,*merge,command);
        }else if(action=="upgrade"){
            const auto options=design_template::ParseEdit(p);
            if(!options||p.size()!=3u+p.contains("append_queue")+p.contains("replace_current"))
                return "upgrade_queue_fields_mismatch";
            const auto queue=num(p,"construction_queue_id");
            const auto before=force_orders::Military(base,c,f,action,queue,id,nullptr,*options);
            if(!before||forces::upgradeHulls(*before).dump().size()+before->ships.size()*46u>110592u)
                return "upgrade_fleet_evidence_unavailable_or_too_large";
            ok=military::PreparePairedUpgrade(base,c,f,queue,options->upgrade,command);
            nativeArgs={{"action","upgrade"},{"fleet_id",f},{"construction_queue_id",queue},
                {options->upgrade==military::UpgradeMode::Replace?"replace_current":"append_queue",true}};
        }else if(design_template::Action(action)){
            const auto edit=design_template::ParseEdit(p);
            if(!edit)return "template_amount_stage_or_expected_quantity_invalid";
            const auto before=force_orders::Military(base,c,f,action,num(p,"design_id"),id,nullptr,*edit);
            if(!before||before->templateWitness.is_null())return "template_hull_or_paid_order_unverified";
            if(before->templateWitness.dump(-1,' ',true).size()>65536)return "template_reference_evidence_too_large";
            ok=military::PreparePairedEdit(base,c,f,action,num(p,"design_id"),*edit,command,nativeArgs);
        }else{
            const auto arg=num(p,action=="split_ship"?"ship_id":"construction_queue_id");
            if(action=="split_ship"||action=="split_template"){
                const auto before=force_orders::Military(base,c,f,action,arg,id);
                if(!before||before->regroupWitness.dump().size()>81920u)return "split_fleet_evidence_unavailable_or_too_large";
            }
            ok=military::PreparePaired(base,c,f,action,arg,command);
        }
    }else if((method=="embark_army"||method=="order_army_action")&&yes(p,"commit")){
        if(action=="embark_all"||action=="disband"){
            if(!mine(action=="disband"?Disband:Embark))return "army_command_observer_unavailable";
            out=embark::garrison::Prepare(base,c,p,command,nativeArgs,true);
            if(!command||out.value("status","")!="prepared")return "garrison_command_not_prepared";
            if(action=="embark_all"){
                const auto& ids=nativeArgs.at("army_ids");
                if(ids.size()==1){
                    const auto only=ids[0];
                    nativeArgs={{"action","embark"},{"army_id",only},{"planet_id",p.at("planet_id")},{"commit",true}};
                }
            }
            ok=true;
        }else if(action=="land"||action=="invade"){
            for(const auto key:{"append_queue","replace_current"})if(p.contains(key)&&!p.at(key).is_boolean())
                return "invalid_landing_queue_mode";
            const bool append=yes(p,"append_queue"),replace=yes(p,"replace_current");
            ok=invasion::PreparePaired(base,c,army,f,planet,action=="invade",command,append,replace);
            nativeArgs=p;nativeArgs.erase("append_queue");nativeArgs.erase("replace_current");
            nativeArgs[replace?"replace_current":"append_queue"]=true;
        }else if(method=="embark_army"||action=="embark"||action=="retreat")
            ok=embark::PreparePaired(base,c,army,planet,num(p,"ground_combat_id"),command);
    }
    std::uint8_t ai{};
    if(!ok||!command||get(command+8)!=InvalidId||!Read(command+0x16,ai)||ai||get(command+0x18))
        return "native_preparation_or_validation_failed";
    for(unsigned i=0;i<layouts.size();++i)if(Pointer(command)==base+layouts[i].table){
        Record r{c,source,0,command,static_cast<Kind>(i),0,id,method,nativeArgs.is_object()?nativeArgs:p};
        if(agreement&&(!nativeArgs.is_object()||nativeArgs.dump().size()>diplomatic_terms::MaxPairedDraftBytes||
            !diplomatic_action::MatchAgreementRequest(p,nativeArgs)))return "paired_agreement_draft_unverified_or_too_large";
        if(reform&&!nativeArgs.is_object())return "paired_reform_arguments_unavailable";
        if(domainAction&&(!r.args.is_object()||r.args.dump(-1,' ',true).size()>reform_limits::DraftBytes))
            return reform?"paired_reform_evidence_too_large":"paired_action_evidence_too_large";
        if(r.kind==SpyArchive){
            r.spyArchive=std::move(spyArchive);
            r.archiveOption=num(p,"option_index");
        }
        if(chapter(r.kind)){
            r.archive=std::move(archive);
            r.archiveOption=num(p,"option_index");
        }
        if(r.kind==SpecialCancel&&!specialCancellation(r,true))return "unique_active_or_pending_order_required";
        if(r.kind==Special){
            namespace k=cmd::build_megastructure_command;
            if(!Read(command+k::coordinate+CCelestialCoordinate::x,r.pointX)||
               !Read(command+k::coordinate+CCelestialCoordinate::y,r.pointY)||
               !specialQueue(r,command,true))return "special_queue_committed_ambiguous_or_changed";
        }
        if(r.kind==DesignRemove&&p.contains("expected_version"))r.designRequest=p;
        if(r.kind==Design&&!pairedDesign::record(r,command))return "design_snapshot_or_references_unavailable";
        if(r.kind==Yard&&p.contains("build_token")){
            r.token=p.at("build_token").get<std::string>();r.args.erase("build_token");
        }
        r.quote=quote;r.designQuote=designQuote;
        if(!mine(i)||!payload(command,r,false))return "native_payload_or_target_changed";
        if(r.kind==Land){
            Before b;
            if(!snapshot(r,b)||!b.roster.contains(army))return "transport_manifest_unverified";
            r.originalLandingRoster=std::move(b.roster);
        }
        out={{"method",method},{"country_id",c},{"source",source},
            {"paired_action",nativeArgs.is_object()?r.args:p},{"completion_confirmed",false}};
        if(r.kind==Land)out.update({{"army_ids",r.originalLandingRoster},{"army_count",r.originalLandingRoster.size()},
            {"unconfirmed_count",r.originalLandingRoster.size()},{"readback_confirmed",false}});
        if(quote.is_object())out["cost_raw"]=quote;
        if(designQuote.is_object())out["design_quote"]=designQuote;
        std::lock_guard lock(guard);
        if(local.identity||!local.id.empty())return "paired_attempt_unresolved";
        local=std::move(r);
        return nullptr;
    }
    return "native_command_profile_unavailable";
}
void posted(bool ok) noexcept{
    if(!ok){std::lock_guard lock(guard);local.stage=5;local.identity=0;}
}
void observe(Ptr cmd,unsigned stage) noexcept{
    try{
        if(!enabled||!cmd||(stage==3)==host)return;
        const auto vt=Pointer(cmd);
        for(unsigned i=0;i<layouts.size();++i)if(commandTable(i,vt)){
            std::uint8_t ai{};
            const auto source=get(cmd+8),serial=get(cmd+0x18);
            if(!Read(cmd+0x16,ai)||ai!=1||source==InvalidId||serial==InvalidId||bool(serial)!=(stage!=1))return;
            std::lock_guard lock(guard);
            if(host){
                if(local.identity!=cmd||local.kind!=i||local.source!=source||local.stage+1!=stage||!payload(cmd,local,true))return;
                local.stage=stage;local.serial=serial;
            }else{
                Record r{targetCountry(),source,serial,cmd,static_cast<Kind>(i),2};
                if(find(cmd,source,serial)||!decode(cmd,r))return;
                auto& prior=peer[cursor++%peer.size()];
                if(extendedRecord(prior))retainProject(prior);
                management::decisions::discard(prior);
                dr::Retire(prior.probe);prior=std::move(r);
            }
            return;
        }
    }catch(...){}
}
#include "p0_station_capture.inc"
bool expectsYard(Ptr cmd) noexcept{
    try{
        if(!base||!mine(Yard)||Pointer(cmd)!=base+layouts[Yard].table)return false;
        std::lock_guard lock(guard);
        auto r=find(cmd,get(cmd+8),get(cmd+0x18));
        return r&&r->kind==Yard&&payload(cmd,*r,true);
    }catch(...){return false;}
}
bool yardResult(const J& e,const J& paid){
    std::lock_guard lock(guard);
    auto record=[&](Record& r){
        if(r.kind!=Yard||r.stage!=2||r.source!=num(e,"source")||r.serial!=num(e,"serial")||
           r.country!=num(e,"country")||num(e,"design_id")!=num(r.args,"design_id")||
           num(e,"starbase_id")!=num(r.args,"starbase_id")||num(e,"species_id")!=num(r.args,"species_id"))return false;
        auto order=std::make_shared<colonizer_build::Order>();
        order->country=r.country;order->item=num(e.at("after"),"inserted_item_id");
        order->queue=num(e,"queue");order->starbase=num(e,"starbase_id");
        order->design=num(e,"design_id");order->species=num(e,"species_id");
        order->military=r.method=="build_military_ship";order->submitted=true;
        if(r.args.value("ship_role","")!=e.value("ship_role",""))return false;
        order->ordinaryClass=colonizer_build::OrdinaryClass(r.args.value("ship_role",""));
        Before b;b.state=world();
        if(!clockAt(b)||!colonizer_build::WatchPaired(base,*order))return false;
        const auto reserved=starbase::Reserved(base,Resolve(base,sdk::db::CConstructionQueueItem,8,order->item));
        const auto funds=[&](const J& snapshot)->charge::Snapshot{
            if(num(snapshot,"balance_hours")!=b.hours)return {};
            return {b.hours,r.country,snapshot.at("balances"),snapshot.at("research_mirror")};
        };
        // Keep the measured delta even if it disagrees with the queue.
        // A reservation alone never proves a debit.
        const auto debit=charge::Compare(funds(e.at("before")),funds(e.at("after")),reserved,true,true);
        const auto& delta=debit.at("stockpile_delta_raw");
        const bool charged=debit.at("charge_matches_quote")==true && delta==reserved &&
            (reserved.empty()?paid.is_null():paid==delta);
        r.effect={{"observed",true},{"step",b.step},{"hours",b.hours},{"completed",false},{"delivery_confirmed",false},
            {"starbase_id",order->starbase},{"design_id",order->design},{"queue_item_confirmed",true},
            {"queue_id",order->queue},{"queue_item_id",order->item},{"reserved_resources_raw",reserved},
            {"charge_raw",charged?delta:J(nullptr)},{"charge_confirmed",charged},
            {"stockpile_delta_raw",delta},{"charge_count",charged?J(delta.empty()?0:1):J(nullptr)}};
        if(order->military)r.effect["ship_role"]=colonizer_build::OrdinaryRole(order->ordinaryClass);
        else r.effect["species_id"]=order->species;
        r.ship=std::move(order);r.identity=0;r.stage=4;
        return true;
    };
    if(host)return record(local);
    for(auto& r:peer)if(record(r))return true;
    return false;
}
void collect(J& rows){
    std::lock_guard lock(guard);
    auto emit=[&](Record& w){
        if(w.stage!=4||w.country!=targetCountry())return;
        J e={{"method",w.method},{"source",w.source},{"sequence",w.serial},{"country_id",w.country},
            {"stage","executed"},{"executed",true},{"paired_action",w.args},{"effect",w.effect}};
        if(host){
            e["operation_id"]=w.id;
            // The Peer may need several control frames to transmit a large
            // manifest. Preserve a local terminal before that delay expires.
            if((w.kind==Embark||w.kind==Land)&&!yes(w.effect,"completed")&&!yes(w.effect,"loss_confirmed")&&
                !w.localTerminal.is_object())later(w);
            if(chapter(w.kind)||w.kind==SpyArchive)e["archive_option_intent"]=w.archiveOption;
            if(!w.token.empty())e["build_token"]=w.token;
            if(w.kind==DesignRemove&&w.designRequest.is_object())e["design_request"]=w.designRequest;
            if(w.kind==Design){
                e["design_request"]=w.designRequest;
                e["source_references"]=w.sourceLinks;
                if(w.designQuote.is_object())e["design_quote"]=w.designQuote;
            }
            if(w.quote.is_object())e["cost_raw"]=w.quote;
        }
        else if(federationBallot(w)||(!yes(w.effect,"completed")&&!yes(w.effect,"loss_confirmed"))){
            const bool refresh=w.method=="declare_war"&&yes(w.terminal,"war_started");
            auto update=w.terminal.is_object()&&!refresh?w.terminal:later(w);
            if(!update.empty()){
                if(resolved(w,update))w.terminal=update;
                e["follow"]=std::move(update);
            }
        }
        if(w.kind==Land)e["paired_action"].erase("army_id");
        // Publish each design Execute exactly once. A save-as-new is
        // natively a create. The Host matches that row to its versioned
        // update recipe in sameNativeMethod, without a second alias.
        if(!host&&w.kind==Embark&&w.args.at("action")=="embark"){
            rows.push_back(e);
            e["method"]="embark_army";e["paired_action"].erase("action");
        }
        rows.push_back(std::move(e));
    };
    if(host)emit(local);
    else{
        const unsigned count=std::min(cursor,Depth);
        auto recent=[&](unsigned age)->Record& {return peer[(cursor-1-age)%Depth];};
        for(unsigned i=0;i<2&&i<count;++i)emit(recent(i));
        if(!projectHistory.empty())emit(projectHistory[projectRotation++%projectHistory.size()]);
        // One historical read per pulse. Rotate absolute slots so a stream of
        // newly inserted commands cannot starve a stationary late delivery.
        for(unsigned i=0;i<count&&count>2;++i){
            auto& w=peer[rotating++%count];
            if(&w==&recent(0)||&w==&recent(1)||w.stage!=4||w.country!=targetCountry())continue;
            if(w.method!="declare_war"&&!federationBallot(w)&&!w.ship&&!w.probe&&!w.navy&&w.kind!=Land&&w.kind!=Embark&&w.kind!=Service&&w.kind!=Attack&&w.kind!=Upgrade&&
               w.kind!=Special&&w.kind!=Reinforce&&w.kind!=PlatformUpgrade&&w.kind!=TerraformStart&&!megaFollow(w.kind)&&w.kind!=Disband&&
               w.kind!=NationalProject&&w.kind!=TemplateApply&&w.kind!=BeginUplift&&w.kind!=Excavation&&w.kind!=CollectData&&
               !(w.kind==EnactDecision&&yes(w.effect,"queue_append_confirmed"))&&!navigationAction(w.kind)&&!explore::is(w))continue;
            if(!federationBallot(w)&&(yes(w.effect,"completed")||yes(w.effect,"loss_confirmed")))continue;
            emit(w);break;
        }
    }
}
#ifdef M56_PRODUCTION
// The template editor cancels a paid row as a side effect of reducing the
// desired count to zero. Queue ids alone cannot identify the original order.
// Feed the ledger only items marked cancelled in the retained factory watch
// and witnessed, in full, in both executions of this one edit.
J templateQueueLinks(const J& receipt,const J& effect) noexcept{
    try{
        if(!yes(receipt,"execution_verified")||!yes(receipt,"host_executed")||!yes(receipt,"peer_executed")||
           !yes(effect,"completed")||!yes(effect,"cancellation_confirmed"))return nullptr;
        const bool direct=yes(effect,"reinforcement_cancellation");
        const auto c=num(receipt,"country_id"),model=num(effect,direct?"reinforcement_template_id":"template_id"),
            fleet=num(effect,direct?"reinforcement_fleet_id":"fleet_id");
        if(c==InvalidId||model==InvalidId||fleet==InvalidId)return nullptr;
        using Key=std::array<Id,4>;
        std::map<Id,Key> wanted;
        if(direct){
            if(!yes(receipt,"reinforcement_cancellation")||!yes(effect,"full_queue_transition_verified")||
               effect.value("action","")!="cancel_queue"||num(receipt,"reinforcement_template_id")!=model||
               num(receipt,"reinforcement_fleet_id")!=fleet)return nullptr;
            Key tuple{num(effect,"queue_id"),num(effect,"queue_item_id"),num(effect,"paid_design_id"),num(effect,"paid_stage_index")};
            if(tuple[3]>=32||std::find(tuple.begin(),tuple.end(),InvalidId)!=tuple.end()||
               tuple!=Key{num(receipt,"queue_id"),num(receipt,"queue_item_id"),num(receipt,"paid_design_id"),
                          num(receipt,"paid_stage_index")})return nullptr;
            wanted.emplace(tuple[1],tuple);
        }else{
            if(!yes(receipt,"dual_template_references_confirmed")||!yes(effect,"template_paid_rows_removed")||
               num(effect,"desired_after")!=0||!num(effect,"desired_before")||num(effect,"desired_before")==InvalidId)return nullptr;
            const auto& paid=effect.at("native_template_witness").at("paid");
            if(!paid.is_array()||paid.empty()||paid.size()!=num(effect,"template_cancelled_item_count")||paid.size()>4096)return nullptr;
            for(const auto& row:paid){
                Key tuple{num(row,"queue_id"),num(row,"queue_item_id"),num(row,"design_id"),num(row,"stage_index")};
                if(num(row,"reinforcement_template_id")!=model||tuple[3]!=num(effect,"stage_index")||tuple[3]>=32||
                   std::find(tuple.begin(),tuple.end(),InvalidId)!=tuple.end()||!wanted.emplace(tuple[1],tuple).second)
                    return nullptr;
            }
        }
        std::lock_guard lock(guard);
        if(!host||c!=targetCountry())return nullptr;
        std::set<Id> conflicts;
        std::map<Id,J> claims;
        for(const auto& r:projectHistory){
            if(r.kind!=Reinforce||r.country!=c||!r.navy||r.navy->fleet!=fleet||r.navy->model!=model||
               r.source!=num(receipt,"source")||r.serial==num(receipt,"sequence")||r.id.empty())continue;
            auto batch=r.navy->supply.batch;
            if(!batch||batch->model!=model||batch->country!=c||batch->fleet!=fleet)continue;
            for(const auto& item:batch->items){
                if(!item)continue;
                auto found=wanted.find(item->item);
                if(found==wanted.end()||found->second!=Key{item->queue,item->item,item->design,item->stage})continue;
                if(r.conflict||item->ambiguous.load()||item->claimedHull.load()!=InvalidId||item->hull.load()!=InvalidId||
                   !item->cancelled.load()||item->cancelledByTemplate==direct||claims.contains(item->item)){
                    conflicts.insert(item->item);continue;
                }
                claims.emplace(item->item,J::array({r.id,r.source,r.serial,found->second}));
            }
        }
        J linked=J::array();
        for(auto& [item,row]:claims)if(!conflicts.contains(item))linked.push_back(std::move(row));
        return {{"count",wanted.size()},{"matches",std::move(linked)},{"conflicts",conflicts.size()}};
    }catch(...){return nullptr;}
}
void retireTemplateQueues(const J& receipt) noexcept{
    try{
        if(!yes(receipt,"execution_verified")||!yes(receipt,"cancellation_confirmed"))return;
        const auto direct=yes(receipt,"reinforcement_cancellation")&&yes(receipt,"reinforcement_link_confirmed")&&
            yes(receipt,"full_queue_transition_verified");
        if(!direct&&(!yes(receipt,"dual_template_references_confirmed")||!receipt.contains("template_cancelled_orders")))return;
        std::lock_guard lock(guard);
        if(!host)return;
        const auto release=[&](const J& link){
            if(!yes(link,"all_items_cancelled"))return;
            for(auto& r:projectHistory){
                if(r.kind!=Reinforce||!r.navy||r.country!=num(receipt,"country_id")||
                   r.id!=link.value("original_operation_id","")||r.source!=num(link,"original_queue_source")||
                   r.serial!=num(link,"original_queue_sequence"))continue;
                auto batch=r.navy->supply.batch;
                if(batch&&!batch->items.empty()&&std::ranges::all_of(batch->items,[](const auto& item){
                    return item&&item->cancelled.load()&&!item->ambiguous.load()&&
                        item->claimedHull.load()==InvalidId&&item->hull.load()==InvalidId;
                }))r.supplies.reset();
                // Keep the factory evidence for final paired readback.
                break;
            }
        };
        if(direct)release(receipt);
        else for(const auto& link:receipt.at("template_cancelled_orders"))release(link);
    }catch(...){}
}
#endif
bool queueWitness(const Record& r) noexcept{
    return r.terminal.is_object()||r.localTerminal.is_object()||
        (r.ship&&(r.ship->ship!=InvalidId||colonizer_build::Launched(r.ship->launch)))||
        colonizer_build::Launched(r.platformLaunch)||starbase::installation::Installed(r.stationInstall);
}
bool queueAlreadyDelivered(const J& proof) noexcept{
    try{
        std::lock_guard lock(guard);
        if(!host)return true;
        const auto queue=num(proof,"queue_id"),item=num(proof,"queue_item_id");
        if(queue==InvalidId||item==InvalidId)return true;
        for(const auto* records:{&history,&projectHistory})for(const auto& r:*records){
            if(r.country!=num(proof,"country_id")||num(r.effect,"queue_id")!=queue||
               num(r.effect,"queue_item_id")!=item||r.kind==Cancel||r.kind==Raise||r.kind==Lower)continue;
            if(queueWitness(r))return true;
            if(r.kind==EnactDecision){
                std::lock_guard decisionLock(management::decisions::mutex);
                auto& orders=management::decisions::orders;
                const auto it=orders.find(item);
                if(it!=orders.end()&&it->second.queue==queue&&it->second.country==r.country&&it->second.applied)return true;
            }
        }
        return false;
    }catch(...){return true;}
}
void stopCancelledQueue(const J& proof) noexcept{
    try{
        std::lock_guard lock(guard);
        if(!host||!yes(proof,"cancellation_confirmed")||!yes(proof,"execution_verified")||
           proof.value("cancellation_scope","")!="one_queue_item")return;
        const auto queue=num(proof,"queue_id"),item=num(proof,"queue_item_id");
        if(queue==InvalidId||item==InvalidId)return;
        for(auto* records:{&history,&projectHistory})for(auto& r:*records){
            if(r.id!=proof.value("original_operation_id","")||r.country!=num(proof,"country_id")||
               r.source!=num(proof,"original_queue_source")||r.serial!=num(proof,"original_queue_sequence")||
               num(r.effect,"queue_id")!=queue||num(r.effect,"queue_item_id")!=item||
               queueWitness(r))continue;
            if(r.kind==EnactDecision){
                std::lock_guard decisionLock(management::decisions::mutex);
                auto& decisions=management::decisions::orders;
                const auto it=decisions.find(item);
                if(it!=decisions.end()&&it->second.queue==queue&&it->second.country==r.country&&!it->second.applied)
                    decisions.erase(it);
            }
            r.ship.reset();
            r.stationInstall.reset();
            r.platformLaunch.reset();
            r.localTerminal={{"queue_id",queue},{"queue_item_id",item},{"completion_confirmed",false},
                             {"cancellation_confirmed",true},{"cancel_operation_id",proof.at("operation_id")}};
            return;
        }
    }catch(...){}
}
void retire(const std::string& id){
    std::lock_guard lock(guard);
    if(local.id!=id||!(local.stage==0||local.stage==4))return;
    if(local.stage==4&&extendedRecord(local))retainProject(local);
    else if(local.stage==4){
        history.push_back(std::move(local));
        if(history.size()>Depth){
            management::decisions::discard(history.front());
            dr::Retire(history.front().probe);history.pop_front();
        }
    }
    local={};
}
void receiveFollow(const J& rows) noexcept{
    try{
        if(!host||!rows.is_array()||rows.size()>32)return;
        std::lock_guard lock(guard);
        unsigned reads{};
        for(const auto& e:rows){
            if(!e.contains("follow")||!e.at("follow").is_object())continue;
            auto& candidates=extendedFollow(e)?projectHistory:history;
            for(auto it=candidates.rbegin();it!=candidates.rend();++it){
                auto& r=*it;
                if(r.terminal.is_object()||r.country!=targetCountry()||!sameFollow(r,e))continue;
                const auto& value=e.at("follow");
                if(!uniqueFollow(r,rows,value))break;
                // Track the active native child on both machines, even before
                // arrival. A peer result alone can never complete this order.
                if(!resolved(r,value)&&!r.navy&&r.kind!=Land)break;
                if(++reads>3)return;
                if(later(r)==value&&resolved(r,value))r.terminal=value;
                break;
            }
        }
    }catch(...){}
}
void follow(Ptr image,Id c,J& op,const J& remote){
    if(!host||image!=base||c!=targetCountry()||!yes(op,"execution_verified")||!op.contains("effect"))return;
    std::lock_guard lock(guard);
    auto& candidates=extendedFollow(op)?projectHistory:history;
    for(auto& r:candidates)if(r.country==c&&r.id==op.value("operation_id","")&&
        num(op,"sequence")==r.serial&&num(op,"source")==r.source&&forces::sameEffect(r,op.at("effect"))){
        if(r.kind==Embark&&(yes(r.effect,"completed")||yes(r.effect,"loss_confirmed")))return;
        const bool cached=r.terminal.is_object();
        auto value=cached?r.terminal:later(r);
        if(value.empty())return;
        const bool agreed=compareFollow(r,op,remote,value,cached);
        if(r.method=="declare_war"){
            if(agreed&&(resolved(r,value)||joint::sameVote(r.effect,value))){
                if(resolved(r,value))r.terminal=value;
                updateDeclaration(op,value);
            }
            return;
        }
        if(agreed&&projectRecord(r)&&!resolved(r,value)){
            if(num(value,"project_id")!=num(r.effect,"project_id")||num(value,"country_id")!=r.country||
               value.value("action","")!=r.args.value("action",""))return;
            const auto phase=value.value("project_state","");
            const bool missing=phase=="outcome_unknown";
            const bool awaitingPopulation=r.kind==BeginUplift&&phase=="completed"&&
                yes(value,"project_completion_confirmed")&&!yes(value,"uplift_confirmed");
            if(!missing&&!awaitingPopulation&&phase!="available"&&phase!="in_progress")return;
            const char* status=(missing||awaitingPopulation)?"outcome_unknown":phase=="available"?"accepted":"executing";
            op.update(fields(value));
            op.update({{"operation_phase",status},{"status",status},{"readback_confirmed",false},
                {"operation_confirmed",false},{"completion_confirmed",false},{"failure_confirmed",false},
                {"late_readback_eligible",true},{"do_not_retry",true}});
            if(!missing&&!awaitingPopulation)op.erase("reason");
            return;
        }
        if(r.navy)projectNavy(r,op,value,agreed);
        if(federationBallot(r)){
            if(agreed)op.update(fields(value));
            return;
        }
        if(r.probe){
            if(!agreed||!r.effect.contains("proposal")||!value.contains("proposal_id")||
               !r.effect.at("proposal").contains("proposal_id")||
               value.at("proposal_id")!=r.effect.at("proposal").at("proposal_id")||
               !missions::reconcileProposal(r.args,value,op))return;
            if(resolved(r,value))r.terminal=value;
            return;
        }
        if(agreed&&r.kind==Land){
            for(auto key:{"landed_count","attacking_count","unconfirmed_count","control_confirmed","landing_confirmed",
                "manifest_resolved","ground_combat_id","conflicting_combat","occupied_by_us","ground_result_confirmed",
                "ground_outcome","ground_won","defending_count","ground_loss_count","ground_combat_observed",
                "ground_combat_side","ground_result_hours","disembark_observed","loss_confirmed","landing_terminal",
                "order_present","active","system_id","in_ftl"})
                if(value.contains(key))op[key]=value.at(key);
        }
        if(agreed&&r.kind==Embark){
            op.update(fields(value));
            if(op.value("action","")=="embark_all"&&r.args.value("action","")=="embark"&&yes(value,"completed")){
                op.update({{"embarked_count",1},{"unconfirmed_count",0},{"unconfirmed_army_ids",J::array()},
                    {"transport_assignments",J::array({J::array({value.at("army_id"),value.at("ship_id"),value.at("fleet_id")})})}});
            }
        }
        if(agreed&&megaFollow(r.kind)){
            const auto phase=value.at("megastructure_state");
            op.update(fields(value));
            op["operation_phase"]=phase;
            op["status"]=phase;
            op["completion_confirmed"]=yes(value,"completion_confirmed");
            if(!value.contains("reason"))op.erase("reason");
        }
        if(agreed&&((explore::research(r.kind)&&value.value("anomaly_state","")=="executing")||
           (r.kind==CollectData&&value.value("collect_data_state","")=="executing")||
           (navigationAction(r.kind)&&value.value("navigation_state","")=="executing"))){
            op.update(fields(r.kind==CollectData?projects::DescribeCollect(value):value));
            op.update({{"operation_phase","executing"},{"status","executing"},{"operation_confirmed",false},
                       {"completion_confirmed",false},{"readback_confirmed",false}});
            return;
        }
        if(agreed&&resolved(r,value)){
            r.terminal=value;
            if(r.kind==EnactDecision){
                // The ledger binds this exact queued decision before publishing a terminal.
                op["decision_effect_returned"]=true;
                op["completion_basis"]=value.at("completion_basis");
            }else if(r.kind==Yard){
                completeYard(op,value);
            }else if(r.kind==PlatformUpgrade){
                op["completion_confirmed"]=yes(value,"physical_refit_confirmed");
                op["verified_refit_count"]=value.at("verified_refit_count");
                op["operation_phase"]=value.at("platform_refit_state");
                op["status"]=value.at("platform_refit_state");
                op["unresolved_refit_count"]=value.at("unresolved_refit_count");
            }else if(r.kind==TerraformStart){
                // The world ledger also checks the original cancellation
                // receipt before adopting a terminal for this process.
                op["terraforming_state"]=value.at("terraforming_state");
            }else if(megaFollow(r.kind)){
                op["operation_phase"]=value.at("megastructure_state");
                op["status"]=value.at("megastructure_state");
                op["completion_confirmed"]=yes(value,"completion_confirmed");
                op["operation_confirmed"]=op["readback_confirmed"]=yes(value,"completion_confirmed");
                op["current_type"]=value.at("current_type");
            }else if(r.kind==Embark){
                const bool done=yes(value,"completion_confirmed"),lost=yes(value,"loss_confirmed");
                const char* phase=done?"completed":lost?"failed":"outcome_unknown";
                op.update({{"operation_phase",phase},{"status",phase},{"operation_confirmed",done},
                    {"completion_confirmed",done},{"readback_confirmed",done},{"late_readback_eligible",false}});
                if(done)op.erase("reason");
                if(lost)op["reason"]="confirmed_army_loss";
            }else if(r.kind==Disband){
                op["operation_phase"]="completed";
                op["status"]="completed";
                op["completion_confirmed"]=true;
                op["operation_confirmed"]=op["readback_confirmed"]=true;
                op["army_removed"]=true;
            }else if(r.kind==NationalProject||r.kind==TemplateApply||r.kind==BeginUplift){
                op.update(fields(value));
                const bool done=yes(value,"completed");
                op.update({{"operation_phase",value.at("project_state")},{"status",value.at("project_state")},
                    {"project_completion_confirmed",done},
                    {"completion_confirmed",done},{"operation_confirmed",done},{"readback_confirmed",done},
                    {"failure_confirmed",!done},{"late_readback_eligible",false},
                    {"execution_stage","dual_project_terminal"}});
                if(done)op.erase("reason");
                else op["reason"]="native_project_failed";
            }else if(r.kind==Excavation){
                op.update(fields(value));
                op["operation_phase"]=value.at("excavation_state");
                op["status"]=value.at("excavation_state");
                op["completion_confirmed"]=yes(value,"completion_confirmed");
            }else if(r.kind==CollectData){
                op.update(fields(projects::DescribeCollect(value)));
                op["operation_phase"]=value.at("collect_data_state");
                op["status"]=value.at("collect_data_state");
                const bool done=yes(value,"completion_confirmed");
                op.update({{"readback_confirmed",done},{"operation_confirmed",done},{"completion_confirmed",done}});
                if(done)op.erase("reason");
            }else if(navigationAction(r.kind)||explore::research(r.kind)){
                op.update(fields(value));
                op["operation_phase"]=value.at(explore::research(r.kind)?"anomaly_state":"navigation_state");
                op["status"]=op.at("operation_phase");
                const bool done=yes(value,"completion_confirmed");
                op.update({{"completion_confirmed",done},{"readback_confirmed",done},{"operation_confirmed",done}});
                if(done)op.erase("reason");
            }else if(r.kind==Special){
                missions::constructionResult(op,value,false);
            }else if(r.kind==Land){
                op["landed_armies"]=value.at("landed_armies");
                const bool landed=yes(value,"landing_confirmed")&&yes(value,"manifest_resolved");
                const char* phase=landed?"completed":"failed";
                op.update({{"status",phase},{"operation_phase",phase},{"completion_confirmed",landed},
                    {"readback_confirmed",landed},{"operation_confirmed",landed},{"late_readback_eligible",false}});
                if(landed)op.erase("reason");else op["reason"]=value.at("ground_outcome");
            }else if(r.navy){
                completeNavy(r,op,value);
            }
        }
        return;
    }
}
}
namespace ai_player::m56::missions {
void followPaired(Ptr image,Id country,J& op,const J& remote){
    if(yes(op,"dual_move_queue"))return followMove(image,country,op,remote);
    if(yes(op,"dual_survey_queue"))return followSurvey(image,country,op,remote);
    if(op.value("method","")=="order_colonization")
        return followLanding(image,country,op,remote);
    if(op.value("method","")=="order_build_outpost"&&op.contains("planet_id"))
        return followStation(image,country,op,remote);
    effects::follow(image,country,op,remote);
}
}
