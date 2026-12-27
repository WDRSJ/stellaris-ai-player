type Fields = Record<string, unknown>;

// Stable native option order. The same sets feed discovery, input schemas
// and canonical order arguments for idempotent retries.
const scienceOnly=["explore","survey","anomalies","astral_rifts","digsites","gravity_snares"] as const;
const sharedProjects="special_projects";
const constructionOnly=["mining_stations","research_stations","observation_posts"] as const;
export const automationByRole = {
  science:[...scienceOnly,sharedProjects],
  constructor:[sharedProjects,...constructionOnly]
} as const;
export const automationOptions=[...scienceOnly,sharedProjects,...constructionOnly] as const;

type Refresh = { method: string; params: Fields; menu: true };
type Action = {
  method: string;
  required: readonly string[];
  optional?: readonly string[];
  anyOf?: readonly string[];
  singlePlayerOnly?: boolean;
  soloCommit?: boolean;
  refresh: (args: Fields) => Refresh;
};

function params(args: Fields, keys: readonly string[]): Fields {
  return Object.fromEntries(keys.filter(key => args[key] != null).map(key => [key, args[key]]));
}

const read = (method: string, params: Fields): Refresh => ({ method, params, menu: true });
const agenda = {
  method: "set_domain_control", required: ["agenda_key"], soloCommit: true,
  refresh: (a: Fields) => read("get_government", { agendas: true, agenda_key: a.agenda_key })
} as const satisfies Action;
const armySetting = {
  method: "set_domain_control", required: ["planet_id", "selected"], soloCommit: true,
  refresh: (a: Fields) => read("get_armies", { army_settings: true, planet_id: a.planet_id })
} as const satisfies Action;

const resolutionAction = {
  method:"set_domain_control",required:["resolution_id"],soloCommit:true,
  refresh:(a:Fields)=>read("get_diplomacy",{resolutions:true,resolution_id:a.resolution_id})
} as const satisfies Action;
const communityMembership = {
  method:"set_domain_control",required:[],soloCommit:true,
  refresh:()=>read("get_diplomacy",{resolutions:true,resolution_view:"members"})
} as const satisfies Action;
export const galacticActions = {
  set_galactic_focus:{
    method:"set_domain_control",required:["resolution_key"],soloCommit:true,
    refresh:a=>read("get_diplomacy",{resolutions:true,resolution_view:"focus",resolution_key:a.resolution_key})
  },
  propose_resolution:{
    method:"set_domain_control",required:["resolution_key"],optional:["target_country_id","ideology_id"],soloCommit:true,
    refresh:a=>read("get_diplomacy",{resolutions:true,resolution_view:"proposals",
      ...params(a,["resolution_key","target_country_id","ideology_id"])})
  },
  support_proposed_resolution:resolutionAction,
  oppose_proposed_resolution:resolutionAction,
  remove_support_for_proposed_resolution:resolutionAction,
  withdraw_proposed_resolution:resolutionAction,
  propose_emergency_measure:resolutionAction,
  veto_resolution:resolutionAction,
  freeze_proposed_resolution:resolutionAction,
  end_senate_session:resolutionAction,
  join_community:communityMembership,
  leave_community:communityMembership,
  borrow_diplo_weight_for_resolution:{
    method:"set_domain_control",required:["resolution_id","favors"],soloCommit:true,
    refresh:a=>read("get_diplomacy",{resolutions:true,resolution_view:"favors",...params(a,["resolution_id","favors"])})
  }
} as const satisfies Record<string,Action>;

// One contract for full/compact discovery, validation, orders and refresh.
function extra(required:readonly string[],refresh:Action["refresh"],optional?:readonly string[]):Action{
  return {method:"set_domain_control",required,soloCommit:true,refresh,...(optional?{optional}:{})};
}
const siteRead=(a:Fields)=>read("get_situations",{archaeological_sites:true,...params(a,["site_id"])});
const contactRead=(a:Fields)=>read("get_diplomacy",{first_contacts:true,...params(a,["first_contact_id"])});
const archiveRead=()=>read("get_government",{archive:true});
const baseRead=(a:Fields)=>read("get_military_ship_build_options",{starbase_management:true,...params(a,["starbase_id"])});
const fleetRead=(a:Fields)=>read("get_fleets",{detail:true,...params(a,["fleet_id"])});
const sectorsRead=(a:Fields)=>read("get_galaxy",{sectors:true,...params(a,["sector_id"])});
const civicRead=()=>read("get_government",{civic_targets:true});
const leaderRead=(a:Fields)=>read("get_leaders",params(a,["leader_id"]));
const systemRead=(a:Fields)=>read("get_star_systems",params(a,["system_id"]));
const armyRead=()=>read("get_armies",{});
const templateRead=(a:Fields)=>read("get_fleets",{role:"templates",...params(a,["template_id"])});
const projectRead=(a:Fields)=>read("get_situations",params(a,["project_id"]));
const megaRead=()=>read("get_fleets",{megastructure_offset:0});
export const additionalActions={
  switch_fleet_mission:extra(["fleet_id","mission_key"],fleetRead),
  set_bombardment_stance:extra(["fleet_id","bombardment_stance"],fleetRead),
  set_fleet_automation:extra(["automation_group","automation_keys"],fleetRead),
  lock_bypass:extra(["fleet_id","bypass_id","queue_mode"],fleetRead),
  active_reconnaissance:extra(["fleet_id","planet_id","queue_mode"],fleetRead),
  assist_detection:extra(["fleet_id","target_fleet_id","queue_mode"],fleetRead),
  terraform_fleet:extra(["fleet_id","planet_id","queue_mode"],fleetRead),
  explore_astral_rift:extra(["fleet_id","astral_rift_id","queue_mode"],fleetRead),
  initiate_cosmic_storm:extra(["fleet_id","planet_id","queue_mode"],fleetRead),
  sustain_cosmic_storm:extra(["fleet_id","planet_id","storm_id","queue_mode"],fleetRead),
  send_gravity_snare:extra(["fleet_id","system_id","target_fleet_id","queue_mode"],fleetRead),
  use_planet_killer:extra(["fleet_id","planet_id","queue_mode"],fleetRead),
  set_ship_design_upgrade_target:extra(["fleet_id","ship_id","target_design_id"],fleetRead),
  overclock_megastructure:extra(["megastructure_id","overclock_key"],megaRead),
  build_megastructure_module:extra(["megastructure_id","module_key","slot_index"],megaRead),
  dismantle_megastructure_module:extra(["megastructure_id","module_key","slot_index"],megaRead),
  cancel_special_project:extra(["project_id"],projectRead),
  cull_vivarium_critter:extra(["vivarium_critter_id"],()=>read("get_government",{archive:"vivarium"})),
  configure_auto_culling:extra(["enabled"],archiveRead,["ship_category_key"]),
  create_fleet_template:extra([],templateRead),
  copy_fleet_template:extra(["template_id"],templateRead),
  overwrite_fleet_template:extra(["template_id"],templateRead),
  destroy_fleet_template:extra(["template_id"],templateRead),
  rename_council_titles:extra(["position_id","male","female"],civicRead),
  rename_ruler_titles:extra(["heir","male","female"],civicRead),
  activate_accord:extra(["relation_id","active_accord"],civicRead),
  reject_calling:extra(["relation_id","calling_key"],civicRead),
  confirm_calling_completion:extra(["relation_id","completion_key_id","completion_id"],civicRead),
  faction_action:extra(["faction_id","action_key"],civicRead),
  unlock_council_position:extra(["position_key"],civicRead),
  emergency_election:extra([],civicRead),
  elect_ruler:extra(["leader_id"],civicRead),
  support_election_candidate:extra(["leader_id"],civicRead),
  leave_archaeological_site:extra(["site_id"],siteRead),
  track_first_contact:extra(["first_contact_id","enabled"],contactRead),
  pin_first_contact:extra(["first_contact_id","enabled"],contactRead),
  configure_auto_buy:extra(["enabled"],archiveRead),
  sell_specimen:extra(["exhibit_id"],archiveRead),
  store_specimen:extra(["exhibit_id"],archiveRead),
  display_specimen:extra(["exhibit_id"],archiveRead),
  toggle_exhibit:extra(["exhibit_id","enabled"],archiveRead),
  unlock_exhibit:extra(["exhibit_id"],archiveRead),
  downgrade_starbase:extra(["starbase_id"],baseRead),
  dismantle_starbase:extra(["starbase_id"],baseRead),
  disband_fleet:extra(["fleet_id"],fleetRead),
  set_force_evasive_pathfinding:extra(["fleet_id","enabled"],fleetRead),
  toggle_fleet_rally_troops:extra(["fleet_id","enabled"],fleetRead),
  activate_cloaking:extra(["fleet_id"],fleetRead),
  deactivate_cloaking:extra(["fleet_id"],fleetRead),
  set_space_fauna_growth_stance:extra(["fleet_id","stance"],fleetRead),
  rename_country:extra(["name"],civicRead),
  rename_planet:extra(["planet_id","name"],sectorsRead),
  rename_fleet:extra(["fleet_id","name"],fleetRead),
  rename_ship:extra(["ship_id","name"],fleetRead),
  rename_army:extra(["army_id","name"],armyRead),
  rename_system:extra(["system_id","name"],systemRead),
  rename_leader:extra(["leader_id","name"],leaderRead),
  rename_sector:extra(["sector_id","name"],sectorsRead),
  rename_faction:extra(["faction_id","name"],civicRead),
  rename_ideology:extra(["ideology_id","name"],civicRead),
  rename_waystation_network:extra(["waystation_network_id","name"],civicRead),
  create_sector:extra(["planet_id"],sectorsRead),
  move_capital:extra(["planet_id"],civicRead),
  move_sector_capital:extra(["sector_id","planet_id"],sectorsRead),
  add_to_sector:extra(["sector_id","system_id"],sectorsRead),
  remove_from_sector:extra(["sector_id","system_id"],sectorsRead),
  delete_sector:extra(["sector_id"],sectorsRead),
  set_sector_auto_expand:extra(["sector_id","enabled"],sectorsRead),
  set_colony_automation:extra(["planet_id","enabled"],sectorsRead),
  set_pending_colony_designation:extra(["ship_id","enabled"],fleetRead,["designation_key"]),
};
export const additionalFields=Object.fromEntries(Object.entries(additionalActions).map(([k,v])=>[k,v.required])) as
  Record<keyof typeof additionalActions,readonly string[]>;
export const actions = {
  ...additionalActions,
  ...galacticActions,
  auto_research:{
    method:"set_domain_control",required:["area","enabled"],soloCommit:true,
    refresh:a=>read("get_research",{area:a.area})
  },
  set_system_restriction:{
    method:"set_domain_control",required:["system_id","restricted"],soloCommit:true,
    refresh:a=>read("get_star_systems",{system_id:a.system_id,detail:true})
  },
  retrofit_fleet_template:{
    method:"set_domain_control",required:["template_id","design_id","target_design_id"],soloCommit:true,
    refresh:a=>read("get_fleets",{retrofit_options:true,...params(a,["template_id","design_id","target_design_id"])})
  },
  start_spy_operation: {
    method:"set_domain_control", required:["network_id","operation_key","spy_target_id","asset_ids","auto_accept"], soloCommit:true,
    refresh:a=>read("get_diplomacy",{spy_networks:true,operation_options:true,
      ...params(a,["network_id","operation_key","spy_target_id","asset_ids","auto_accept"])})
  },
  cancel_spy_operation: {
    method:"set_domain_control", required:["network_id","spy_operation_id"], soloCommit:true,
    refresh:a=>read("get_diplomacy",{spy_networks:true,...params(a,["network_id","spy_operation_id"])})
  },
  set_spy_operation_auto_accept: {
    method:"set_domain_control", required:["network_id","spy_operation_id","auto_accept"], soloCommit:true,
    refresh:a=>read("get_diplomacy",{spy_networks:true,...params(a,["network_id","spy_operation_id"])})
  },
  assign_fleet_leader: {
    method:"set_domain_control", required:["leader_id","fleet_id"], soloCommit:true,
    optional:["previous_fleet_id","replace_leader_id"],
    refresh:a=>read("get_leaders",{leader_id:a.leader_id,assignments:true})
  },
  unassign_fleet_leader:{
    method:"set_domain_control", required:["leader_id","fleet_id"], soloCommit:true,
    refresh:a=>read("get_leaders",{leader_id:a.leader_id,assignments:true})
  },
  assign_envoy: {
    method:"set_domain_control", required:["leader_id","task"], soloCommit:true,
    optional:["target_country_id","patron_relation_id","slot_index","replace_leader_id"],
    refresh: a => read("get_leaders",{leader_id:a.leader_id,assignments:true})
  },
  change_envoy_task: {
    method:"set_domain_control", required:["leader_id","task"], soloCommit:true,
    refresh: a => read("get_leaders",{leader_id:a.leader_id,assignments:true})
  },
  recall_envoy: {
    method:"set_domain_control", required:["leader_id"], soloCommit:true,
    refresh: a => read("get_leaders",{leader_id:a.leader_id,assignments:true})
  },
  choose_leader_trait: {
    method: "set_domain_control", required: ["leader_id", "trait_key"], soloCommit: true,
    refresh: a => read("get_leaders",{leader_id:a.leader_id,check_choices:true})
  },
  dismiss_leader: {
    method: "set_domain_control", required: ["leader_id"], soloCommit: true,
    refresh: a => read("get_leaders",{leader_id:a.leader_id})
  },
  set_autopick_leader_traits: {
    method: "set_domain_control", required: ["autopick"], soloCommit: true,
    refresh: () => read("get_leaders",{})
  },
  set_council_agenda: agenda,
  finish_council_agenda: agenda,
  finish_council_agenda_early: agenda,
  set_army_deploy_in_orbit: armySetting,
  set_army_builder_inclusion: armySetting,
  delete_ship_design: {
    method: "set_domain_control", required: ["design_id"], optional:["expected_version"], soloCommit: true,
    refresh: a => read("get_ship_designs", { design_id: a.design_id, detail: true })
  },
  create_species_template: {
    method: "set_domain_control", required: ["species_id"], optional: ["name","plural","adjective","trait_keys"], soloCommit: true,
    refresh: a => read("get_species", { modification:true, species_id:a.species_id, template_action:"create", ...params(a,["name","plural","adjective","trait_keys"]) })
  },
  modify_species_template: {
    method: "set_domain_control", required: ["species_id"], optional: ["name","plural","adjective","trait_keys"], soloCommit: true,
    refresh: a => read("get_species", { modification:true, species_id:a.species_id, template_action:"modify", ...params(a,["name","plural","adjective","trait_keys"]) })
  },
  apply_species_template: {
    method: "set_domain_control", required: ["species_id"], optional: ["source_species_id","colony_ids"], soloCommit: true,
    refresh: a => read("get_species", { modification:true, species_id:a.species_id, template_action:"apply", ...params(a,["source_species_id","colony_ids"]) })
  },
  delete_species_template: {
    method: "set_domain_control", required: ["species_id"], soloCommit: true,
    refresh: a => read("get_species", { modification: true, species_id: a.species_id })
  },
  reform_government_civics: {
    method: "set_domain_control", required: [], optional: ["add_civics", "remove_civics", "authority_key"],
    anyOf: ["add_civics", "remove_civics", "authority_key"], soloCommit: true,
    refresh: a => read("get_government", { civics: true, ...params(a,["authority_key","add_civics","remove_civics"]) })
  },
  start_special_project: {
    method: "set_domain_control", required: ["project_id"], optional: ["project_key"],
    soloCommit: true,
    refresh: a => read("get_situations", { project_id: a.project_id })
  },
  track_event_chain: {
    method:"set_domain_control",required:["chain_key","selected"],soloCommit:true,
    refresh:a=>read("get_situations",{event_chains:true,chain_key:a.chain_key})
  },
  pin_event_chain: {
    method:"set_domain_control",required:["chain_key","selected"],soloCommit:true,
    refresh:a=>read("get_situations",{event_chains:true,chain_key:a.chain_key})
  },
  activate_astral_action: {
    method:"set_domain_control",required:["action_key"],optional:["system_id"],soloCommit:true,
    refresh:a=>read("get_government",{discoveries:"astral_actions",...params(a,["action_key","system_id"])})
  },
  activate_artifact_action: {
    method:"set_domain_control",required:["action_key"],soloCommit:true,
    refresh:a=>read("get_government",{discoveries:"artifact_actions",action_key:a.action_key})
  },
  shroud_delve: {
    method:"set_domain_control",required:[],soloCommit:true,
    refresh:()=>read("get_government",{empire_choices:"shroud"})
  },
  select_active_tenet: {
    method:"set_domain_control",required:["ideology_id","tenet_slot","tenet_index","tenet_key"],soloCommit:true,
    refresh:a=>read("get_government",{empire_choices:"tenets",ideology_id:a.ideology_id})
  },
  reroll_tenets: {
    method:"set_domain_control",required:["ideology_id","tenet_slot","tenet_index"],optional:["initial_draw"],soloCommit:true,
    refresh:a=>read("get_government",{empire_choices:"tenets",ideology_id:a.ideology_id})
  },
  ideology_action: {
    method:"set_domain_control",required:["ideology_id","action_key"],soloCommit:true,
    refresh:a=>read("get_government",{empire_choices:"ideology",...params(a,["ideology_id","action_key"])})
  },
  cancel_ideology_action: {
    method:"set_domain_control",required:["ideology_id","action_key"],soloCommit:true,
    refresh:a=>read("get_government",{empire_choices:"ideology",...params(a,["ideology_id","action_key"])})
  },
  activate_relic: {
    method: "set_domain_control", required: ["relic_key"], soloCommit: true,
    refresh: a => read("get_government", { relics: true, relic_key: a.relic_key })
  },
  assign_first_contact: {
    method: "set_domain_control", required: ["leader_id", "first_contact_id"], soloCommit: true,
    refresh: a => read("get_diplomacy", { first_contacts: true, first_contact_id: a.first_contact_id, check_choices: true })
  },
  start_terraforming: {
    method: "set_domain_control", required: ["planet_id"], anyOf: ["link_index", "target_planet_class"],
    soloCommit: true,
    refresh: a => read("get_planets", { management: true, section: "terraforming", planet_id: a.planet_id })
  },
  cancel_terraforming: {
    method: "set_domain_control", required: ["planet_id"], soloCommit: true,
    refresh: a => read("get_planets", { management: true, section: "terraforming", planet_id: a.planet_id })
  },
  excavate_site: {
    method: "order_survey", required: ["site_id", "fleet_id"], optional: ["append_queue"],
    soloCommit: true,
    refresh: a => read("get_situations", { archaeological_sites: true, site_id: a.site_id,
      ...(a.fleet_id == null ? {} : { science_fleet_id: a.fleet_id }) })
  },
  collect_data: {
    method: "order_survey", required: ["fleet_id"], anyOf: ["project_id", "target_system_id"], optional: ["append_queue","replace_current"],
    soloCommit: true,
    refresh: a => a.project_id != null
      ? read("get_situations", { projects: true, project_id: a.project_id })
      : read("get_star_systems", { system_id: a.target_system_id, detail: true, science_fleet_id: a.fleet_id })
  },
  clear_deposit_blocker: {
    method: "queue_construction", required: ["planet_id", "deposit_id"],
    refresh: a => read("get_planet_build_options", {
      construction_type: "clear_deposit_blocker", ...params(a, ["planet_id", "deposit_id"]),
      buildable_only: false, detail: true
    })
  },
  dismantle: {
    method: "order_build_special_expansion", required: ["megastructure_id"], soloCommit: true,
    refresh: a => read("get_special_expansion_options", { megastructure_id: a.megastructure_id })
  },
  abort_dismantle: {
    method: "order_build_special_expansion", required: ["megastructure_id"], soloCommit: true,
    refresh: a => read("get_special_expansion_options", { megastructure_id: a.megastructure_id })
  },
  upgrade: {
    method: "order_build_special_expansion", required: ["megastructure_id", "type"], soloCommit: true,
    refresh: a => read("get_special_expansion_options", { megastructure_id: a.megastructure_id, type: a.type })
  }
} as const satisfies Record<string, Action>;

export type PlayerAction = keyof typeof actions;

export function actionDefinition(method: string, args: Fields): Action | undefined {
  const key = method === "queue_construction" ? args.construction_type : args.action;
  if (typeof key !== "string" || !Object.hasOwn(actions, key)) return;
  const action = actions[key as PlayerAction];
  return action.method === method ? action : undefined;
}

export function actionMenu(name: PlayerAction, args: Fields, paired: boolean) {
  const action: Action = actions[name];
  if (paired && action.singlePlayerOnly) return;
  const selector = action.method === "queue_construction" ? { construction_type: name } : { action: name, commit: true };
  const details = params(args, [...action.required, ...(action.optional ?? []), ...(action.anyOf ?? [])]);
  if (action.anyOf && !action.anyOf.some(key => details[key] !== undefined)) return;
  const required = [...action.required, "operation_id", ...(paired ? ["confirm"] : [])];
  return { method: action.method, seed: { ...selector, ...details }, required };
}
