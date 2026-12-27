import { ContentFiles, parallel, type FileSource } from "./content-files.js";
import { Localisation } from "./content-localisation.js";
import { parseScript, scalar, scriptNumber, strings, type Entry } from "./content-script.js";
import { folders, validKey, type Kind, type Visible } from "./content-visible.js";

type Values=Map<string,string>;
type Definition={source:string; body:Entry[]; local:Values; ambiguous?:boolean};
type Catalog=Map<string,Definition>;
const firstWins=new Set(["component","component_set","section","authority"]);
const wrapper=new Set(["component","component_set","section","project"]);
const modifiers=/^(?:(?:army|ship|fleet|country|planet|pop_group|galcom|councilor|federation|self|system|leader|sector|starbase|relay_network|species|station|district_planet|orbit|defense_platform|waystation_network_country|waystation_network_system)_)?modifier$/u;
const stats=/^(?:area|tier|is_rare|is_dangerous|length|base_buildtime|max_buildings|max_hitpoints|power|size|size_multiplier|max_speed|fleet_slot_size|cost|build_time|construction_days|edict_lock_in_months|edict_cap_usage|small_utility_slots|medium_utility_slots|large_utility_slots|aux_utility_slots|accuracy|tracking|damage|shield_damage|armor_damage|hull_damage|range|cooldown)$/u;
const links=/^(?:prerequisites|upgrades|upgrades_to|adoption_bonus|finish_bonus|traditions|component_set|required_component_set|ship_size|unlocks_agenda|replace_traits)$/u;
const copy=/^(?:inline_script|resources|custom_tooltip|custom_tooltip_with_modifiers|prereqfor_desc|feature_flags|technology_swap|tradition_swap|show_tech_unlock_if|triggered_.*modifier|triggered_desc)$/u;
const effectBlock=/^(?:on_enabled|effect|init_effect|on_gained_effect)$/u;
const condition=(e:Entry)=>["trigger","potential","limit","condition"].includes(e.key);

// Only literal tooltip declarations at the surface of an effect are
// player text. Never walk hidden effects, scripted operations or branches.
function publicTips(value:Entry["value"]){
  if(!Array.isArray(value)||value.some(condition))return [];
  return value.filter(e=>e.op==="=" && (e.key==="custom_tooltip"||e.key==="custom_tooltip_with_modifiers")
    && typeof e.value==="string" && !e.value.includes("$"));
}

function id(kind:Kind,key:string,group=""){return kind+"\0"+group+"\0"+key;}
function collectVariables(entries:Entry[],first:boolean) {
  const vars:Values=new Map();
  for(const {key,value} of entries)
    if(key.startsWith("@") && typeof value==="string" && (!first||!vars.has(key)))vars.set(key,value);
  return vars;
}
function retained(entry:Entry){
  const key=entry.key;
  if(effectBlock.test(key))return [{...entry,value:publicTips(entry.value)}];
  if(modifiers.test(key)||links.test(key)||stats.test(key)||copy.test(key)){
    // Never retain raw hidden effects, weight logic or the bodies of
    // conditions. A flag is enough to tell callers to obtain native detail.
    if(/^triggered_|^show_tech_unlock_if$/u.test(key))return [{...entry,value:"conditional"}];
    if(/_swap$/u.test(key) && Array.isArray(entry.value))
      return [{...entry,value:entry.value.filter(e=>e.key==="inherit_effects")}];
    return [entry];
  }
  return [];
}

export class ContentCatalog {
  readonly localisation:Localisation;
  private readonly groups=new Map<string,Promise<Catalog>>();
  private globals?:Promise<Values>;
  private inline?:Promise<Map<string,FileSource>>;
  private readonly templates=new Map<FileSource,Promise<string>>();
  private readonly summaries=new WeakMap<Definition,ReturnType<ContentCatalog["summarise"]>>();

  constructor(readonly files:ContentFiles){
    this.localisation=new Localisation(files,key=>scriptNumber(key,k=>this.global(k)));
  }

  private async global(key:string){
    this.globals??=this.variables();
    return (await this.globals).get(key);
  }

  private async scripts(folder:string,consume:(entries:Entry[],source:string)=>Promise<void>){
    const list=(await this.files.list("common/"+folder)).filter(file=>/\.txt$/iu.test(file.name));
    for(let i=0;i<list.length;i+=8){
      const batch=list.slice(i,i+8);
      const texts=await parallel(batch,file=>file.read().catch(()=>undefined));
      for(const [index,text] of texts.entries()){
        try{
          if(text===undefined)throw new Error("missing_script");
          await consume(parseScript(text),batch[index].from);
        }catch{this.files.warnings.add(folder+"_incomplete");}
      }
    }
  }

  private async variables(){
    const result:Values=new Map();
    await this.scripts("scripted_variables",async entries=>{
      for(const [k,v] of collectVariables(entries,true))if(!result.has(k))result.set(k,v);
    });
    return result;
  }

  private async expand(entries:Entry[],depth=0):Promise<Entry[]>{
    if(depth>=6||!entries.some(e=>e.key==="inline_script"))return entries;
    this.inline??=this.files.list("common/inline_scripts").then(files=>new Map(files.map(
      file=>[file.name.slice("common/inline_scripts/".length).toLowerCase(),file])));
    const scripts=await this.inline;
    const result:Entry[]=[];
    for(const entry of entries){
      if(entry.key!=="inline_script"){result.push(entry);continue;}
      const args=entry.value;
      const name=typeof args==="string"?args:scalar(args,"script");
      const file=name?scripts.get(name.toLowerCase()+".txt"):undefined;
      if(file){
        try{
          let template=this.templates.get(file);
          if(!template){template=file.read();this.templates.set(file,template);}
          // Substitute only scalar parameters. Dynamic blocks and unknown
          // extensions remain unresolved instead of guessing branch results.
          const text=(await template).replace(/\$([a-z0-9_]+)\$/giu,(token,key:string)=>
            typeof args==="string"?token:scalar(args,key)??token);
          // Missing decorative arguments (e.g. a subtitle class) must not
          // discard independent effects. Check unresolved fields when used.
          if(!text.includes("[[")){
            result.push(...await this.expand(parseScript(text),depth+1));continue;
          }
        }catch{/* Keep the unresolved marker. */}
      }
      result.push(entry);
    }
    return result;
  }

  private async load(kind:Kind) {
    const catalog:Catalog=new Map();
    await this.scripts(folders[kind],async(entries,source)=>{
      const expanded=await this.expand(entries);
      const local=collectVariables(expanded,false);
      function put(type:Kind,key:string|undefined,body:Entry[],group?:string){
        if(!validKey(key) || key.includes("$"))return;
        const object=id(type,key,group);
        const existing=catalog.get(object);
        if(existing && firstWins.has(type))return;
        if(existing && (type==="trait"||type==="policy_option")){existing.ambiguous=true;return;}
        catalog.set(object,{source,body:body.flatMap(retained),local});
      }
      for(const entry of expanded){
        if(!Array.isArray(entry.value) || entry.op!=="=" || entry.key.startsWith("@"))continue;
        if(entry.key==="inline_script"){this.files.warnings.add(kind+"_inline_unresolved");continue;}
        let body=entry.value;
        if(wrapper.has(kind) && !scalar(body,"key"))body=await this.expand(body);
        if(kind==="situation" || kind==="approach"){
          // Approach names are local to a situation. Replacing a parent can
          // remove options as well as add them.
          if(catalog.has(id("situation",entry.key))){
            const prefix=id("approach","",entry.key);
            for(const old of catalog.keys())if(old.startsWith(prefix))catalog.delete(old);
          }
          put("situation",entry.key,body);
          for(const option of body)if(option.key==="approach"&&Array.isArray(option.value))
            put("approach",scalar(option.value,"name"),option.value,entry.key);
        }else if(kind==="policy" || kind==="policy_option"){
          // Options have group-local IDs (e.g. the same no-focus option
          // exists in several research policies). Replace whole groups.
          if(catalog.has(id("policy",entry.key))){
            const prefix=id("policy_option","",entry.key);
            for(const key of catalog.keys())if(key.startsWith(prefix))catalog.delete(key);
          }
          put("policy",entry.key,body);
          for(const option of body)if(option.key==="option"&&Array.isArray(option.value))
            put("policy_option",scalar(option.value,"name"),option.value,entry.key);
        }else if(kind==="civic" || kind==="origin"){
          put(scalar(body,"is_origin")==="yes"?"origin":"civic",entry.key,body);
        }else put(kind,wrapper.has(kind)?scalar(body,"key"):entry.key,body);
      }
    });
    return catalog;
  }

  async definition({kind,key,group}:Visible){
    const folder=folders[kind];
    let pending=this.groups.get(folder);
    if(!pending){pending=this.load(kind);this.groups.set(folder,pending);}
    return (await pending).get(id(kind,key,group));
  }

  facts(item:Visible,definition:Definition){
    const cached=this.summaries.get(definition);
    if(cached)return cached;
    const summary=this.summarise(item.key,definition);
    this.summaries.set(definition,summary);
    return summary;
  }

  private async summarise(objectKey:string,definition:Definition){
    const entries=await this.expand(definition.body);
    const related=new Map<string,string[]>();
    const effects:Record<string,number|string>[]=[];
    const scaled:{scope:string;base:Record<string,number>;factors:(number|"native")[]}[]=[];
    const attributes:Record<string,number|string>={};
    const tips=new Set<string>();
    const effectTips=new Map<string,Set<string>>();
    const parameters=new Map<string,Map<string,number>>();
    const unlocks=new Map<string,string|undefined>();
    let conditional=false,conditionalUnlock=false,scripted=false,unresolved=false,variant=false;
    const lookup=async(key:string)=>{
      if(definition.local.has(key))return definition.local.get(key);
      return this.global(key);
    };
    const number=(value:string)=>scriptNumber(value,lookup);
    async function numeric(scope:string,body:Entry[]){
      if(body.some(condition)){
        conditional=true;return;
      }
      const tooltipOnly=scalar(body,"show_only_custom_tooltip")==="yes";
      const block:Record<string,number>={};
      const factors:(number|"native")[]=[];
      for(const {key,op,value} of body){
        if(key==="description_parameters" && Array.isArray(value)){
          const description=scalar(body,"description");
          if(description){
            const params=new Map<string,number>();
            for(const parameter of value){
              const n=typeof parameter.value==="string"?await number(parameter.value):undefined;
              if(n===undefined)scripted=true;
              else params.set(parameter.key,n);
            }
            parameters.set(description,params);
          }
          continue;
        }
        if(["custom_tooltip","custom_tooltip_with_modifiers","description"].includes(key)){
          if(typeof value==="string" && !value.includes("$") && value!==objectKey+"_desc")tips.add(value);
          continue;
        }
        if(tooltipOnly||key==="show_only_custom_tooltip")continue;
        if(key==="mult"||key==="multiplier"||key==="factor"){
          // A multiplier can depend on country, species, jobs or placement.
          // Preserve the raw factors and never quote a scaled amount as a cost.
          const factor=typeof value==="string"?await number(value):undefined;
          factors.push(factor??"native");
          continue;
        }
        if(!validKey(key) || key.includes("$") || op!=="=" || typeof value!=="string" || key==="scope" || key==="__proto__"){
          unresolved=true;continue;
        }
        const amount=await number(value);
        if(amount===undefined || Object.hasOwn(block,key)){unresolved=true;continue;}
        block[key]=amount;
      }
      if(Object.keys(block).length){
        if(factors.length)scaled.push({scope,base:block,factors});
        else effects.push({scope,...block});
      }
    }
    for(const entry of entries){
      const {key,value}=entry;
      if(entry.op!=="=")continue;
      if(links.test(key)){
        for(const link of strings([entry],key))if(link!==objectKey){
          const values=related.get(key)??[];
          if(!values.includes(link))values.push(link);
          related.set(key,values);
        }
      }else if(modifiers.test(key) && Array.isArray(value)){
        await numeric(key,await this.expand(value));
      }else if(key==="resources" && Array.isArray(value)){
        for(const r of await this.expand(value)){
          if(["cost","upkeep","produces"].includes(r.key)&&Array.isArray(r.value))await numeric(r.key,await this.expand(r.value));
          if(r.key==="inline_script")unresolved=true;
        }
      }else if(stats.test(key)&&typeof value==="string"){
        const n=await number(value);
        if(n!==undefined)attributes[key]=n;
        else if(["size","area"].includes(key) || ["yes","no"].includes(value))attributes[key]=value;
        else unresolved=true;
      }else if(/_swap$/u.test(key)&&Array.isArray(value)){
        if(scalar(value,"inherit_effects")!=="yes")variant=true;
      }else if(key==="feature_flags"){
        for(const flag of strings([entry],key))unlocks.set("feature_"+flag,"feature_"+flag+"_desc");
      }else if(key==="prereqfor_desc" && Array.isArray(value)){
        // Only public tooltip labels explicitly provided by this definition.
        for(const unlock of value)if(Array.isArray(unlock.value)){
          if(unlock.value.some(e=>e.key!=="title"&&e.key!=="desc")){conditional=true;continue;}
          const title=scalar(unlock.value,"title");
          if(title)unlocks.set(title,scalar(unlock.value,"desc"));
        }
      }else if(key==="custom_tooltip" || key==="custom_tooltip_with_modifiers"){
        if(typeof value==="string" && value!==objectKey+"_desc")tips.add(value);
      }else if(key==="inline_script")unresolved=true;
      else if(effectBlock.test(key)){
        scripted=true;
        for(const tip of publicTips(value))if(typeof tip.value==="string"&&tip.value!==objectKey+"_desc"){
          const labels=effectTips.get(key)??new Set<string>();
          labels.add(tip.value);
          effectTips.set(key,labels);
        }
      }
      else if(key==="show_tech_unlock_if")conditionalUnlock=true;
      else if(key.startsWith("triggered_"))conditional=true;
    }
    return {attributes,effects,scaled,related,tips,effectTips,parameters,unlocks,conditional,conditionalUnlock,scripted,unresolved,variant};
  }
}
