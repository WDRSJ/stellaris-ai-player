import { matchesObserver, pick, problem, readScopeMatches, record, result, scope,
  type Entry, type Handler, type Row } from "./player-dispatch.js";
import { readScope } from "./player-view.js";

// The game exposes these tabs through distinct readers. Reuse execute_batch's
// individual cursors, errors and scope fence instead of discarding one view.
export function combinedReads(method:string,args:Row){
  const only=(keys:string[])=>Object.keys(args).every(k=>scope.includes(k)||keys.includes(k));
  const common=pick(args,["offset","limit"]);
  if(method==="get_government"&&args.civics===true&&args.edicts===true&&
      only(["civics","edicts","active_only","available_only","offset","limit"])){
    return [{method,tag:"civics",params:{...common,civics:true}},
      {method,tag:"edicts",params:{...common,edicts:true,...pick(args,["active_only","available_only"])}}];
  }
  if(method==="get_star_systems"&&args.system_id!=null&&args.route_fleet_id!=null&&args.detail===true&&args.only_unsurveyed!==true&&
      only(["system_id","route_fleet_id","detail","offset","limit","window_id","only_unsurveyed"])){
    return [{method,tag:"route",params:{...common,...pick(args,["system_id","route_fleet_id","window_id"])}},
      {method,tag:"system",params:{system_id:args.system_id,detail:true}}];
  }
}

// A colony's building zone and the district slot it occupies are different
// references. Resolve only on an explicit read, through the current owner's
// management page. The real construction order must still name an exact zone.
export function buildingRead(entries:Map<string,Entry>,handler:Handler,epoch:()=>number):Handler{
  return async (args,ctx)=>{
    if(args.construction_type!=="building"||args.zone_slot_id==null||args.zone_id!=null||
       args.site_page===true||args.building_id!=null||args.district_id!=null||args.deposit_id!=null)
      return handler(args,ctx);
    const {zone_slot_id,planet_id,...rest}=args,who=pick(args,scope);
    const fields={planet_id,management:true,section:"zones",zone_slot_id};
    const next={method:"get_planets",params:fields};
    const reader=entries.get("get_planets");
    const parsed=reader?.spec.inputSchema.safeParse({...who,...fields});
    if(!reader||!parsed?.success)return problem("zone_lookup_unavailable",{next});
    if(ctx.signal.aborted)return result({status:"cancelled"});
    const read=await reader.handler(parsed.data,{...ctx,inspectRead:true});
    const v=read.structuredContent;
    if(!v||read.isError||v.status!=="ok")return read;
    if(!record(v.data)||!matchesObserver(who,v))return result({status:"session_changed",data:{reason:"zone_scope_changed"}});
    const revision=v.revision,binding=readScope(v),stamp=epoch();
    const rows=v.data.rows;
    if(!Array.isArray(rows)||rows.length!==1||!record(rows[0])||
        rows[0].planet_id!==planet_id||rows[0].zone_slot_id!==zone_slot_id||v.data.available===false)
      return problem("exact_owned_zone_slot_not_found",{next});
    const slot=rows[0];
    if(slot.occupied!==true||typeof slot.zone_id!=="number"||!Number.isSafeInteger(slot.zone_id)||
       slot.zone_id<0||slot.zone_id>=0xffffffff)
      return result({status:"unavailable_action",data:{reason:slot.occupied===false?"zone_slot_empty":"zone_unverified",
        planet_id,zone_slot_id,next}});
    if(ctx.signal.aborted)return result({status:"cancelled"});
    const answer=await handler({...rest,planet_id,zone_id:slot.zone_id},ctx);
    const out=answer.structuredContent;
    if(!out||out.status!=="ok"||answer.isError)return answer;
    if(stamp!==epoch()||!matchesObserver(who,out)||!readScopeMatches(binding,readScope(out))||
       !record(out.data)||out.data.planet_id!=null&&out.data.planet_id!==planet_id)
      return result({status:"session_changed",data:{reason:"zone_scope_changed"}});
    return result({...out,data:{...out.data,zone_lookup:{zone_slot_id,zone_id:slot.zone_id,revision}}});
  };
}
