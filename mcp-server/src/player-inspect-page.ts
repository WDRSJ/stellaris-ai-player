type Row=Record<string,unknown>;
type Path=(string|number)[];
type Fragment={path:Path;value:unknown}|{path:Path;offset:number;items:unknown[]}|{path:Path;offset:number;text:string};
const record=(v:unknown):v is Row=>!!v&&typeof v==="object"&&!Array.isArray(v);
export const inspectBytes=(value:unknown)=>Buffer.byteLength(JSON.stringify(value)??"");
const fragmentLimit=2400;

// Each piece carries its own absolute path and, for arrays or strings, its
// offset. A caller can fetch just the details it needs from the same sample.
export function inspectFragments(page:Row){
  const fragments:Fragment[]=[];
  function visit(path:Path,value:unknown){
    const whole={path,value};
    if(inspectBytes(whole)<=fragmentLimit){fragments.push(whole);return;}
    if(Array.isArray(value)){
      for(let i=0;i<value.length;){
        const start=i,part={path,offset:start,items:[] as unknown[]};
        let size=inspectBytes(part);
        while(i<value.length){
          const width=inspectBytes(value[i])+1;
          if(size+width>fragmentLimit)break;
          part.items.push(value[i++]);
          size+=width;
        }
        if(i>start)fragments.push(part);
        else visit([...path,i],value[i++]);
      }
    }else if(record(value)){
      for(const [key,item] of Object.entries(value))if(item!==undefined)visit([...path,key],item);
    }else if(typeof value==="string"){
      let offset=0,part="",size=0;
      for(const character of value){
        const width=inspectBytes(character)-2;
        if(part&&size+width>1800){
          fragments.push({path,offset,text:part});
          offset+=part.length;
          part="";
          size=0;
        }
        part+=character;
        size+=width;
      }
      if(part)fragments.push({path,offset,text:part});
    }else fragments.push(whole);
  }
  for(const [key,value] of Object.entries(page))if(value!==undefined)visit([key],value);
  return fragments;
}

const context=["method","status","list","country_id","game_date","revision","result_scope","source_rows","matched_on_page","readback_complete","view_reset"];
const survey=["fleet_id","native_valid","native_append_valid","can_start","reason","unavailable_reason","native_explanation","append_reason","append_native_explanation","current_task","estimated_days_raw","reachable"];
const identity=["system_id","fleet_id","planet_id","colony_id","country_id","name","display_name","localized_name","role","key","operation_id","operation_phase","status","action","native_valid","currently_available","surveyed","owner_id","home_starbase_id","restricted_by_empire","can_build_outpost","outpost_probe_fleet_id","cost_complete","survey_check","native_route"];
const pick=(value:Row,keys:string[])=>Object.fromEntries(keys.filter(k=>Object.hasOwn(value,k)).map(k=>[k,value[k]]));
const scalars=(value:Row)=>Object.fromEntries(Object.entries(value).filter(([,v])=>!record(v)&&!Array.isArray(v)&&inspectBytes(v)<384));
export function inspectSummary(page:Row){
  const rows=(Array.isArray(page.rows)?page.rows:Array.isArray(page.changes)?page.changes:[]) as Row[];
  const summaries:Row[]=[];
  for(const item of rows.slice(0,3)){
    const inserted=record(item.row)?item.row:item;
    const summary=pick(scalars(inserted),identity);
    if(record(inserted.survey_check))summary.survey_check=pick(scalars(inserted.survey_check),survey);
    if(record(inserted.native_route))summary.native_route=scalars(inserted.native_route);
    if(Array.isArray(inserted.menu)){
      const cards=inserted.menu.filter(record);
      // Start with the closest actionable orders, then show how to read more.
      const first=cards.find(c=>c.read_only===false&&record(c.params)&&c.params.action===undefined);
      const preferred=[...new Set([first,...cards].filter(record))];
      summary.menu=preferred.filter(c=>inspectBytes(c)<=700).slice(0,3);
    }
    summaries.push(record(item.row)?{index:item.index,row:summary}:summary);
    if(inspectBytes(summaries)>2900&&summaries.length>1){summaries.pop();break;}
  }
  return {...pick(page,context),...(record(page.survey_fleet)?{survey_fleet:scalars(page.survey_fleet)}:{}),
    ...(record(page.current_process)?{current_process:{
      ...scalars(page.current_process),
      ...(Array.isArray(page.current_process.menu)?{menu:page.current_process.menu.slice(0,1)}:{})}}:{}),
    fragmented:true,rows:summaries,rows_in_snapshot:rows.length};
}
