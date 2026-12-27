// Only the bridge chooses visible objects. A content query may narrow this set,
// never supply a missing ID, select a file, or turn a suggested action into evidence.
export const folders = {
  technology:"technology", tradition:"traditions", tree:"tradition_categories", ascension_perk:"ascension_perks",
  building:"buildings", district:"districts", zone:"zones", decision:"decisions", job:"pop_jobs",
  policy:"policies", policy_option:"policies", edict:"edicts", trait:"traits", ethic:"ethics",
  civic:"governments/civics", origin:"governments/civics", authority:"governments/authorities", hull:"ship_sizes",
  agenda:"council_agendas", designation:"colony_types",
  section:"section_templates", component:"component_templates", component_set:"component_sets",
  resolution:"resolutions", army:"armies", starbase_module:"starbase_modules", starbase_building:"starbase_buildings",
  relic:"relics", artifact_action:"artifact_actions", astral_action:"astral_actions", specimen:"specimens",
  patron_calling:"patrons/callings",
  crisis_path:"crisis_paths", crisis_level:"crisis_levels", crisis_objective:"crisis_objectives",
  situation:"situations", approach:"situations", project:"special_projects", site:"archaeological_site_types",
  astral_rift:"astral_rifts", operation:"espionage_operation_types", war_goal:"war_goals", casus_belli:"casus_belli",
  megastructure:"megastructures", megastructure_module:"megastructure_modules", overclock:"megastructure_overclock_types",
  bombardment:"bombardment_stances"
} as const;
export type Kind = keyof typeof folders;
type Row = Record<string,unknown>;
export type Visible = {kind:Kind; key:string; name?:string; description?:string; group?:string; nativeCost?:unknown;
  nativeCostRaw?:unknown; multipleQuotes?:boolean; callingTier?:number;
  nativeEffects?:string; modifiers?:unknown; untypedTradition?:boolean};
export function validKey(key:unknown):key is string {
  return typeof key==="string" && key.length>0 && key.length<=4096 && !/[\x00-\x1f]/u.test(key);
}

const typed: Record<string,Kind> = {
  tech_key:"technology",current_tech_key:"technology",pending_tech_key:"technology",technology_key:"technology",
  tree_key:"tree",adoption_key:"tradition",finisher_key:"tradition",ascension_perk_key:"ascension_perk",
  building_key:"building",result_building_key:"building",district_key:"district",zone_key:"zone",current_zone_key:"zone",
  decision_key:"decision",job_key:"job",edict_key:"edict",trait_key:"trait",ethic_key:"ethic",civic_key:"civic",authority_key:"authority",
  hull_key:"hull",section_key:"section",component_key:"component",installed_component_key:"component",installed_section_key:"section",
  agenda_key:"agenda",designation_key:"designation",
  resolution_key:"resolution",army_type_key:"army",starbase_building_key:"starbase_building",starbase_module_key:"starbase_module"
};
const construction:Record<string,Kind> = {
  district:"district",replace_district:"district",building:"building",upgrade_building:"building",
  repair_building:"building",replace_building:"building",zone:"zone",decision:"decision"
};
const ignore=/^(?:next|params?|parameters|query|filters?|request|input|arguments|selections?|examples?|diagnostics?|probes?|preview|draft|rejected|unavailable|errors?|debug|echo|payload|raw|recommendations?|failed|unknown|missing|unresolved)(?:_|$)|_(?:params?|parameters|arguments|request|query|example|template|filter|input|page)$/u;
function label(row:Row,key:string,fields:string[]) {
  for(const field of fields) {
    const value=row[field];
    if(typeof value==="string" && value.trim() && value!==key && value!==key+"_desc")return value;
  }
}

export function visibleObjects(method:string,data:Row) {
  const seen=new Map<string,Visible>();
  if(!method.startsWith("get_"))return [];
  function add(kind:Kind|undefined,key:unknown,row?:Row,group?:string) {
    if(!kind || !validKey(key))return;
    const id=kind+"\0"+(group??"")+"\0"+key;
    const item:Visible=seen.get(id)??{kind,key,group};
    if(row) {
      delete item.untypedTradition;
      item.name??=label(row,key,["localized_name","display_name","name"]);
      item.description??=label(row,key,["native_description","localized_description","description"]);
      item.nativeEffects??=label(row,key,["native_effects"]);
      if(row.effective_modifiers!=null)item.modifiers??=row.effective_modifiers;
      const price=row.effective_cost??row.resource_cost;
      // One definition can be offered for multiple sites at different
      // prices. A single static annotation cannot stand in for those rows.
      if((price!=null && item.nativeCost!=null && JSON.stringify(price)!==JSON.stringify(item.nativeCost)) ||
         (row.cost_raw!=null && item.nativeCostRaw!=null && JSON.stringify(row.cost_raw)!==JSON.stringify(item.nativeCostRaw)))
        item.multipleQuotes=true;
      item.nativeCost??=price;
      item.nativeCostRaw??=row.cost_raw;
    }
    seen.set(id,item);
    return item;
  }
  function walk(value:unknown,field:string,parent:Row,depth:number) {
    if(!value || typeof value!=="object" || depth>24)return;
    if(Array.isArray(value)) {
      for(const child of value){
        if(field==="trait_keys" && ["get_species","get_leaders","get_colony_ship_build_options"].includes(method))add("trait",child);
        if(method==="get_government"){
          if(field==="civics" || field==="civic_keys" || field==="current_civic_keys")add("civic",child);
          if(field==="ethics")add("ethic",child);
          if(field==="objective_keys"&&parent.active===true&&validKey(parent.path_key))add("crisis_objective",child);
        }
        if(method==="get_ship_design_options" && field==="hull_keys" && validKey(parent.section_key))add("hull",child);
        if(field==="definition_keys" && method==="get_traditions" && !Array.isArray(parent.choices)){
          const entry=add(parent.tradition_kind==="ascension_perk"?"ascension_perk":"tradition",child);
          if(entry && !parent.tradition_kind)entry.untypedTradition=true;
        }
        walk(child,field,parent,depth+1);
      }
      return;
    }
    const row=value as Row;
    if(row.visible===false || row.hidden===true || row.discovered===false || row.known===false ||
       row.definition_found===false || row.found===false || row.redacted===true)return;
    if(method==="get_ship_design_options" && depth===0 && row.readback_complete===false &&
       Array.isArray(row.options) && row.options.length===0)return;
    if(method==="get_research" && (row.kind==="technology" || ["candidates","current","cards"].includes(field)))
      add("technology",row.key??row.internal_key??row.tech_key,row);
    if(method==="get_traditions") {
      if(row.kind==="tradition" || row.kind==="ascension_perk" || row.kind==="tree")add(row.kind,row.key,row);
      add(row.action==="ascension_perk"?"ascension_perk":"tradition",row.tradition_key,row);
      add("tree",row.tree_key,{name:row.tree_name,native_description:row.tree_description});
    }
    if(method==="get_government") {
      add("authority",row.authority);
      add("origin",row.origin);
      if(Array.isArray(row.options)||"current_option_key" in row)add("policy",row.group_key,row);
      if(validKey(row.group_key))add("policy_option",row.current_option_key,undefined,row.group_key);
      if(field==="options" && validKey(parent.group_key))add("policy_option",row.key,row,parent.group_key);
      if(field==="edicts")add("edict",row.key,row);
      if(field==="civics" || field==="current_civics")add("civic",row.key,row);
      if(field==="authorities")add("authority",row.key,row);
    }
    if((method==="get_species"||method==="get_leaders") && (field==="traits"||field==="trait_options"))add("trait",row.key,row);
    if(method==="get_situations"){
      if(row.site_id!=null)add("site",row.definition_key,row);
      if(row.astral_rift_id!=null)add("astral_rift",row.rift_key,row);
      if(row.project_id!=null)add("project",row.project_key,row);
      if(row.kind==="situation"&&row.situation_id!=null&&validKey(row.key)){
        add("situation",row.key,row);
        add("approach",row.approach,undefined,row.key);
        // Only approaches revealed by the game, never all script branches.
        if(Array.isArray(row.approach_keys))
          for(const key of row.approach_keys)add("approach",key,undefined,row.key);
      }
    }
    if(method==="get_government"){
      if(field==="crisis_progression"&&row.active===true){
        add("crisis_path",row.path_key);
        add("crisis_level",row.current_level_key);
        add("crisis_level",row.next_level_key);
      }
      if(field==="patron_relations"&&row.callings_readable===true&&row.calling&&typeof row.calling==="object"){
        const current=row.calling as Row;
        const entry=add("patron_calling",current.calling_key,current);
        if(entry&&typeof current.tier==="number"&&Number.isSafeInteger(current.tier))entry.callingTier=current.tier;
      }
      if(field==="held_relics")add("relic",row.relic_key,row);
      if(field==="exhibits"&&row.exhibit_id!=null)add("specimen",row.specimen_key,row);
      if(field==="rows"&&data.discoveries==="astral_actions")add("astral_action",row.action_key,row);
      if(field==="rows"&&data.discoveries==="artifact_actions")add("artifact_action",row.action_key,row);
    }
    if(method==="get_war_options"||method==="get_wars"){
      add("war_goal",row.war_goal,row);
      add("casus_belli",row.casus_belli);
    }
    if(method==="get_diplomacy"&&row.native_visible===true&&row.network_id!=null)
      add("operation",row.operation_key,row);
    if(method==="get_fleets"&&(field==="bombardment_options"||row.fleet_id!=null))
      add("bombardment",row.bombardment_stance);
    if(method==="get_fleets"&&row.megastructure_id!=null){
      add("megastructure",row.internal_key,row);
      if(Array.isArray(row.module_options))for(const key of row.module_options)add("megastructure_module",key);
      if(Array.isArray(row.overclock_options))for(const key of row.overclock_options)add("overclock",key);
    }
    if(method==="get_fleets"&&field==="modules"&&parent.megastructure_id!=null)add("megastructure_module",row.module_key,row);
    if(method==="get_ship_design_options")add("component_set",row.set_key,{localized_name:row.set_localized_name});
    if(method==="get_military_ship_build_options" && data.starbase_management===true &&
       ["rows","modules","buildings","orders"].includes(field) &&
       row.starbase_id!=null && row.slot_index!=null){
      const kind=row.category==="module"?"starbase_module":row.category==="building"?"starbase_building":undefined;
      add(kind,row.construction_key,row);
      add(kind,row.existing_key);
    }
    if(method==="get_army_recruit_options" && (row.army_type===row.internal_key || "queue_item_id" in row))
      add("army",row.army_type,row);
    if(method==="get_planets" || method==="get_colonies"){
      add("designation",row.designation);
      add("designation",row.designation_key);
      add("designation",row.active_designation_key);
      if(row.job_id!=null)add("job",row.job_key,{name:row.job_name});
      if(row.building_id!=null)add("building",row.building_key,row);
      else if(row.district_id!=null && row.zone_id==null)add("district",row.district_key,row);
    }
    if(method==="get_planet_build_options" || method==="get_planets"){
      if(row.zone_id!=null)add("zone",row.zone_key,{name:row.zone_name});
      if(row.district_id!=null)add("district",row.district_key,{name:row.district_name});
    }
    if(typeof row.construction_type==="string" && Object.hasOwn(construction,row.construction_type))
      add(construction[row.construction_type],row.construction_key,row);
    for(const [key,v] of Object.entries(row)) {
      if(ignore.test(key))continue;
      if(Object.hasOwn(typed,key)){
        const primary=v===row.key || v===row.internal_key || v===row.construction_key ||
          (key==="tech_key" || key==="resolution_key" || key==="trait_key" || key==="edict_key" || key==="decision_key" ||
           key==="civic_key" || key==="authority_key" || key==="agenda_key") && !("country_id" in row);
        add(typed[key],v,primary?row:undefined);
      }
      walk(v,key,row,depth+1);
    }
  }
  walk(data,"",data,0);
  return [...seen.values()];
}
