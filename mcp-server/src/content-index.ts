import { z } from "zod";
import type { Response } from "./protocol.js";
import { ContentCatalog } from "./content-catalog.js";
import { ContentFiles, parallel, processRoots, type Roots } from "./content-files.js";
import { attachContent, contentBudget } from "./content-page.js";
import { folders, visibleObjects, type Kind, type Visible } from "./content-visible.js";

const contentKey=z.string().min(1).max(4096);
export const contentQuerySchema=z.object({
  keys:z.array(contentKey).min(1).max(32).optional(),
  kind:z.enum(Object.keys(folders) as [Kind,...Kind[]]).optional(),
  search:z.string().trim().min(1).max(256).optional(),
  search_in:z.enum(["name","effects","all"]).optional().describe("Default name/key. Effects include localized modifiers, descriptions and unlocks."),
  related_to:contentKey.optional(),
  detail:z.enum(["brief","full"]).optional(),
  fragment_offset:z.number().int().nonnegative().optional().describe("For a long definition use its offset and next_fragment_offset; retain the same filters."),
  offset:z.number().int().nonnegative().optional(),limit:z.number().int().min(1).max(32).optional()
}).strict().describe("Raw script effects and text for keys visible on this read page only. Search by name/key or related_to. Native rows decide actual costs, eligibility and effects.");
export type ContentQuery=z.infer<typeof contentQuerySchema>;
type Row=Record<string,unknown>;
type Facts=Awaited<ReturnType<ContentCatalog["facts"]>>;
type View=Visible&{source?:string;facts?:Facts;issue?:string;
  textSources?:Set<string>;english?:Set<string>;dynamicText?:boolean};

// Script identifiers and UI localisation identifiers need not be identical.
function localeKeys(item:View,description:boolean){
  const {kind,key}=item;
  const suffix=description?"_desc":"";
  const out:string[]=[];
  if(kind==="policy" || kind==="job" || kind==="edict")out.push(kind+"_"+key+suffix);
  if(kind==="starbase_module" || kind==="starbase_building")out.push("sm_"+key+suffix);
  if(kind==="agenda")out.push("council_agenda_"+key+(description?"_desc":"_name"));
  if(kind==="war_goal"||kind==="casus_belli"||kind==="bombardment")out.push(kind+"_"+key+suffix);
  if(kind==="astral_rift")out.push("astral_rift_"+key+suffix);
  if(kind==="specimen")out.push("specimen_"+key+suffix);
  if(kind==="crisis_objective"&&!description)out.push(key+"_name");
  out.push(key+suffix);
  if(kind==="trait"){
    const replaced=item.facts?.related.get("replace_traits");
    if(replaced?.length===1 && key.startsWith(replaced[0]+"_"))out.push(replaced[0]+suffix);
  }
  return out;
}
async function localised(catalog:ContentCatalog,item:View,field:string,keys:string[],fallback:boolean){
  const selected=catalog.files.language;
  const languages=fallback && selected!=="english"?[selected,"english"]:[selected];
  for(const language of languages)for(const key of keys){
    const text=await catalog.localisation.text(key,language,item.facts?.parameters.get(key),item.textSources??=new Set());
    if(!text)continue;
    if(language!==selected)(item.english??=new Set()).add(field);
    if(/\$[^$\s]+\$|\[[^\]\r\n]+\]/u.test(text))item.dynamicText=true;
    return text;
  }
}

function references(facts:Facts|undefined,keys:Set<string>){
  const result:Record<string,string[]>={};
  for(const [relation,targets] of facts?.related??[]){
    const matched=targets.filter(key=>keys.has(key));
    if(matched.length)result[relation]=matched;
  }
  return result;
}

// Only localize the public modifier and resource keys we are returning.
// Game files use both mod_<key> and the upper-case MOD_<KEY> convention.
async function effectNames(catalog:ContentCatalog,view:View){
  const facts=view.facts;
  const labels:Record<string,string>={};
  if(!facts || view.nativeEffects)return labels;
  const scopes=[...facts.effects,...facts.scaled.map(x=>({scope:x.scope,...x.base}))];
  for(const row of scopes){
    const resource=["produces","cost","upkeep"].includes(String(row.scope));
    if(!resource && view.modifiers!=null)continue;
    for(const key of Object.keys(row)){
      if(key==="scope" || Object.hasOwn(labels,key))continue;
      const names=resource?[key]:["mod_"+key,"MOD_"+key.toUpperCase()];
      const text=await localised(catalog,view,"effect_names",names,false);
      if(text && text!==key)labels[key]=text;
    }
  }
  return labels;
}

function matchesEffect(row:Row,search:string){
  const matches=(value:unknown)=>typeof value==="string"&&value.toLowerCase().includes(search);
  const scan=(value:unknown):boolean=>{
    if(Array.isArray(value))return value.some(scan);
    if(value&&typeof value==="object")return Object.entries(value)
      .some(([k,v])=>!["scope","factors"].includes(k)&&(matches(k)||scan(v)));
    return matches(value);
  };
  return ["native_effects","effective_modifiers","effects","base_variant_effects","scaled",
    "base_variant_scaled","description","effect_names","tooltips","effect_tooltips","unlocks"].some(k=>scan(row[k]));
}

async function describe(catalog:ContentCatalog,object:Visible,full:boolean,keys:Set<string>,view:View,rendered:string,
                        showEffects=full){
  const {kind,key}=object;
  const row:Row={kind,key};
  if(object.group)row.group_key=object.group;
  if(view.source)row.source=view.source;
  if(view.issue)row.issue=view.issue;
  const needs=(value:unknown)=>full || !rendered.includes(JSON.stringify(value));
  if(!object.name || needs(object.name)){
    const name=view.name??await nameOf(catalog,view);
    if(name)row.name=name;
  }
  const facts=view.facts;
  const flags:string[]=[];
  if(object.nativeEffects && needs(object.nativeEffects))row.native_effects=object.nativeEffects;
  if(kind==="patron_calling"&&object.callingTier!=null){
    const trigger=await localised(catalog,view,"calling_trigger",[key+"_tier"+object.callingTier+"_trigger_desc"],showEffects);
    if(trigger)row.calling_trigger=trigger;
  }
  if(object.modifiers!=null && needs(object.modifiers))row.effective_modifiers=object.modifiers;
  if(facts){
    const links=references(facts,keys);
    if(Object.keys(links).length)row.links=links;
    if(full && Object.keys(facts.attributes).length)row.base={...facts.attributes};
    if(!object.nativeEffects){
      const hasQuote=object.nativeCost!=null || object.nativeCostRaw!=null;
      if(object.multipleQuotes)flags.push("multiple_native_quotes");
      else if(object.nativeCost!=null){
        if(!rendered.includes(JSON.stringify(object.nativeCost)))row.native_cost=object.nativeCost;
      }else if(object.nativeCostRaw!=null && !rendered.includes(JSON.stringify(object.nativeCostRaw))){
        row.native_cost_raw=object.nativeCostRaw;
      }
      const show=(scope:unknown)=>full || !hasQuote || scope!=="cost";
      const effects=facts.effects.filter(e=>show(e.scope) && (object.modifiers==null || !String(e.scope).endsWith("modifier")));
      if(effects.length)row[facts.variant?"base_variant_effects":"effects"]=effects.map(e=>({...e}));
      const scaled=facts.scaled.filter(e=>show(e.scope));
      if(scaled.length)row[facts.variant?"base_variant_scaled":"scaled"]=scaled.map(e=>({
        scope:e.scope,base:{...e.base},factors:[...e.factors]
      }));
    }
    if(showEffects){
      const names=await effectNames(catalog,view);
      if(Object.keys(names).length)row.effect_names=names;
    }
    if(facts.conditional && !object.nativeEffects)flags.push("conditional");
    if(full && facts.conditionalUnlock)flags.push("conditional_unlock");
    if(facts.scripted)flags.push("scripted");
    if(facts.unresolved)flags.push("unresolved_script");
    if(facts.variant)flags.push("country_variant");
    if(!object.nativeEffects && facts.unlocks.size){
      const unlocks=[];
      for(const [title,detail] of facts.unlocks){
        const name=await localised(catalog,view,"unlocks",[title],showEffects);
        if(!name){flags.push("no_localised_unlock");continue;}
        const description=showEffects&&detail?await localised(catalog,view,"unlocks",[detail],true):undefined;
        unlocks.push(description?{name,description}:{name});
      }
      if(unlocks.length)row.unlocks=unlocks;
    }
    if(!object.nativeEffects && facts.tips.size){
      const texts=[];
      for(const tip of facts.tips){
        const text=await localised(catalog,view,"tooltips",[tip],showEffects);
        if(text && text!==object.description)texts.push(text);
        else if(!text)flags.push("missing_tooltip");
      }
      if(texts.length)row.tooltips=texts;
    }
    if(!object.nativeEffects && facts.effectTips.size){
      const groups:Record<string,string[]>={};
      for(const [scope,tips] of facts.effectTips)for(const key of tips){
        if(facts.tips.has(key))continue;
        const text=await localised(catalog,view,"effect_tooltips",[key],showEffects);
        if(!text){flags.push("missing_tooltip");continue;}
        if(text!==object.description && !groups[scope]?.includes(text))(groups[scope]??=[]).push(text);
      }
      if(Object.keys(groups).length)row.effect_tooltips=groups;
    }
  }
  if(object.description && needs(object.description))row.description=object.description;
  if(!object.description && !object.nativeEffects){
    const description=await localised(catalog,view,"description",localeKeys(view,true),full||!!view.english);
    if(description)row.description=description;
    else if(!row.effects && !row.base_variant_effects && !row.scaled && !row.base_variant_scaled &&
            !row.tooltips && !row.effect_tooltips && !row.unlocks)flags.push("no_localised_description");
  }
  if(!view.name && !row.name)flags.push("no_localised_name");
  if(view.dynamicText)flags.push("dynamic_text");
  if(view.english?.size)row.english_fallback=[...view.english];
  if(full && view.textSources && [...view.textSources].some(source=>source!==view.source))
    row.localisation_sources=[...view.textSources];
  if(flags.length)row.limits=[...new Set(flags)];
  return row;
}

async function nameOf(catalog:ContentCatalog,item:View){
  if(item.name)return item.name;
  item.name=await localised(catalog,item,"name",localeKeys(item,false),true);
  return item.name;
}
async function staticFacts(catalog:ContentCatalog,item:Visible):Promise<View> {
  const definition=await catalog.definition(item);
  if(!definition)return {...item,issue:"definition_not_found"};
  if(definition.ambiguous)return {...item,issue:"ambiguous_definition"};
  return {...item,source:definition.source,facts:await catalog.facts(item,definition)};
}

async function page(catalog:ContentCatalog,visible:Visible[],selected:Visible[],query:ContentQuery,rendered:string,detailRequested:boolean) {
  const keys=new Set(visible.map(item=>item.key));
  const prepared=new Map<Visible,View>();
  const referenced=new Map<string,string[]>();
  // The lightweight native tradition page can contain keys from both
  // databases. Distinguish them from mounted definitions, not key prefixes.
  for(const item of selected)if(item.untypedTradition){
    if(!await catalog.definition(item) && await catalog.definition({kind:"ascension_perk",key:item.key}))
      item.kind="ascension_perk";
  }
  selected=selected.filter(item=>!query.kind||item.kind===query.kind);
  const search=query.search?.toLowerCase();
  const effectMatches=new Set<Visible>();
  if(search){
    const match=await parallel(selected,async item=>{
      const byEffect=query.search_in==="effects" || query.search_in==="all";
      const view=byEffect || (item.kind==="trait"&&!item.name)?await staticFacts(catalog,item):{...item};
      prepared.set(item,view);
      if(query.search_in!=="effects"){
        if(item.key.toLowerCase().includes(search) || (await nameOf(catalog,view))?.toLowerCase().includes(search))return true;
        if(item.name && (await localised(catalog,view,"name",localeKeys(item,false),false))?.toLowerCase().includes(search))return true;
      }
      if(!byEffect || !matchesEffect(await describe(catalog,item,true,keys,view,""),search))return false;
      effectMatches.add(item);
      return true;
    });
    selected=selected.filter((_,index)=>match[index]);
  }
  if(query.related_to){
    const target=query.related_to;
    const same=visible.filter(item=>item.key===target);
    const connected=new Set<string>();
    for(const item of same){
      const view=await staticFacts(catalog,item);
      for(const [field,values] of Object.entries(references(view.facts,keys)))for(const key of values){
        connected.add(key);
        referenced.set(key,[...referenced.get(key)??[],field]);
      }
    }
    const match=await parallel(selected,async item=>{
      if(connected.has(item.key) || item.group===target || same.some(s=>s.group===item.key))return true;
      const view=await staticFacts(catalog,prepared.get(item)??item);
      prepared.set(item,view);
      return Object.values(references(view.facts,keys)).some(values=>values.includes(target));
    });
    selected=selected.filter((_,index)=>match[index]);
  }
  const offset=query.offset??0;
  const slice=selected.slice(offset,offset+(query.limit??12));
  const full=query.detail==="full";
  const items=await parallel(slice,async item=>{
    const known=prepared.get(item);
    const view=known?.facts?known:await staticFacts(catalog,known??item);
    const row=await describe(catalog,item,full,keys,view,rendered,full||effectMatches.has(item));
    if(referenced.has(item.key))row.referenced_by_target=referenced.get(item.key);
    return row;
  });
  const next=offset+items.length;
  const foldersOnPage=new Set(slice.map(s=>folders[s.kind]));
  const warnings=[...catalog.files.warnings].filter(code=>{
    for(const [kind,folder] of Object.entries(folders))
      if(code===folder+"_incomplete" || code===kind+"_inline_unresolved")return foldersOnPage.has(folder);
    return true;
  }).sort();
  const partial=warnings.length || items.some(item=>item.issue);
  const nativeDetail=!detailRequested&&items.some((item,i)=>(item.kind==="tradition"||item.kind==="ascension_perk")&&
    !slice[i].nativeEffects&&(item.issue||item.limits))?{native_detail:"get_traditions(native_detail=true)"}:{};
  return {status:!selected.length?"no_matching_objects":offset>=selected.length?"page_exhausted":partial?"partial":"ok",
    basis:"raw_script_values_native_row_authoritative",language:catalog.files.language,matched:selected.length,
    ...(next<selected.length?{next_offset:next}:{}),...(warnings.length?{warnings}:{}),...nativeDetail,items};
}

type ResolveRoots=(session:string)=>Promise<Roots>;
// Cache only static definitions. The caller supplies the already validated
// read response each time, including after a reconnect or player change.
export function makeContentEnricher(resolveRoots:ResolveRoots=processRoots){
  let active:{session:string;catalog:Promise<ContentCatalog>}|undefined;
  return async function enrich(method:string,reply:Response,query:ContentQuery={},signal?:AbortSignal,nativeView:unknown=reply):Promise<Response>{
    if(reply.status!=="ok")return reply;
    const session=reply.session_id;
    if(active && session!==active.session)active=undefined;
    const rendered=JSON.stringify(nativeView);
    const budget=contentBudget(rendered);
    const attach=(page:Row)=>attachContent(reply,page,query,budget);
    if(!session || !reply.player_id || reply.country_id==null)
      return attach({status:"unbound_read",items:[]});
    const parsed=contentQuerySchema.safeParse(query);
    if(!parsed.success)return attach({status:"invalid_content_query",items:[]});
    query=parsed.data;
    const visible=visibleObjects(method,reply.data);
    const keys=new Set(visible.map(item=>item.key));
    const requested=new Set(query.keys);
    const absent=[...requested].filter(key=>!keys.has(key));
    if(query.related_to && !keys.has(query.related_to) && !absent.includes(query.related_to))absent.push(query.related_to);
    const missing=absent.length?{not_visible_on_page:absent}:{};
    const selected=visible.filter(item=>(!requested.size||requested.has(item.key))&&
      (!query.kind||query.kind===item.kind||query.kind==="ascension_perk"&&item.untypedTradition));
    if(!selected.length || query.related_to&&!keys.has(query.related_to)){
      const status=absent.length?"not_visible_on_page":visible.length?"no_matching_kind":"no_visible_definitions";
      return attach({status,...missing,items:[]});
    }
    if(signal?.aborted)return attach({status:"cancelled",items:[]});
    if(budget<280)return attach({status:"native_page_full",next_offset:query.offset??0,items:[],
      next:"Narrow the native read before requesting this content page."});
    if(active?.session!==session){
      const load=async()=>{
        const roots=await resolveRoots(session).catch(()=>{throw new Error("game_process_unverified");});
        const files=await ContentFiles.discover(roots).catch(()=>{throw new Error("content_sources_unavailable");});
        return new ContentCatalog(files);
      };
      active={session,catalog:load()};
    }
    const current=active;
    let stop:()=>void;
    const cancelled=new Promise<undefined>(resolve=>{
      stop=()=>resolve(undefined);
      signal?.addEventListener("abort",stop,{once:true});
    });
    try{
      const detailRequested=reply.data.native_detail_requested===true || reply.data.definition_found===true;
      const result=await Promise.race([current.catalog.then(index=>
        signal?.aborted||active!==current?undefined:page(index,visible,selected,query,rendered,detailRequested)),cancelled]);
      if(active!==current)return attach({status:"session_changed",items:[]});
      if(!result||signal?.aborted)return attach({status:"cancelled",items:[]});
      return attach({...result,...missing,...(absent.length&&result.status==="ok"?{status:"partial"}:{})});
    }catch(error){
      if(active===current)active=undefined;
      const reason=error instanceof Error && ["game_process_unverified","content_sources_unavailable"].includes(error.message)
        ?error.message:"content_read_incomplete";
      return attach({status:"index_unavailable",reason,...missing,items:[]});
    }finally{signal?.removeEventListener("abort",stop!);}
  };
}

export const enrich=makeContentEnricher();
