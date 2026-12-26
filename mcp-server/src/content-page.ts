import { READ_BUDGET } from "./l2.js";
import { inspectBytes, inspectFragments } from "./player-inspect-page.js";
import type { ContentQuery } from "./content-index.js";
import type { Response } from "./protocol.js";

type Row=Record<string,unknown>;

// The outer batch needs 1100 bytes plus the item envelope. Budget against
// the view already selected by the caller, never against just the addendum.
export function contentBudget(nativeView:unknown){
  const size=typeof nativeView==="string"?Buffer.byteLength(nativeView):inspectBytes(nativeView);
  return READ_BUDGET-1450-size-12; // ,"content":...
}

export function attachContent(reply:Response,page:Row,query:ContentQuery,budget:number):Response {
  const add=(content:Row):Response=>({...reply,data:{...reply.data,content}});
  const offset=query.offset??0;
  const retry={status:"native_page_full",next_offset:offset,next:"Narrow the native read before requesting this content page."};
  const crowded=()=>inspectBytes(retry)<=budget?add(retry):reply;
  const missing=page.not_visible_on_page;
  if(Array.isArray(missing) && inspectBytes(missing)>Math.min(budget/2,2048)){
    // Do not repeat a long list of input strings at the expense of real facts.
    page={...page,not_visible_on_page:undefined,
      not_visible_key_indices:query.keys?.flatMap((key,i)=>missing.includes(key)?[i]:[]),
      ...(missing.includes(query.related_to)?{related_to_not_visible:true}:{})};
  }
  const items=page.items as Row[];
  if(!items.length)return inspectBytes(page)<=budget?add(page):crowded();
  const cap=query.limit===undefined && query.detail!=="full"?Math.min(8192,budget):budget;
  if(query.fragment_offset===undefined){
    if(inspectBytes(page)<=cap)return add(page);
    // Keep complete objects in native order. The cursor is relative to the
    // filtered definitions on this same page, independent of native paging.
    let best:Row|undefined;
    for(let n=1;n<=items.length;n++){
      const candidate={...page,items:items.slice(0,n),...(n<items.length?{next_offset:offset+n}:{})};
      if(inspectBytes(candidate)>(n===1?budget:cap))break;
      best=candidate;
    }
    if(best)return add(best);
  }
  // A single long MOD tooltip can exceed the page. Reuse the existing
  // lossless inspect format; its paths and text offsets are deterministic.
  const {kind,key,group_key,...fields}=items[0];
  const parts=inspectFragments(fields);
  const start=query.fragment_offset??0;
  if(start>=parts.length){
    const exhausted={status:"fragment_exhausted",offset,items:[]};
    return inspectBytes(exhausted)<=budget?add(exhausted):crowded();
  }
  const summary={...page,items:[{kind,key,group_key}],offset,fragment_offset:start,fragment_count:parts.length};
  let end=start,remaining=budget-inspectBytes(summary)-80;
  while(end<parts.length){
    remaining-=inspectBytes(parts[end])+1;
    if(remaining<0)break;
    end++;
  }
  if(end===start)return crowded();
  const more=end<parts.length;
  const next_offset=!more && offset+1<Number(page.matched)?offset+1:undefined;
  const result={...summary,fragments:parts.slice(start,end),next_offset,
    ...(more?{next_fragment_offset:end}:{})};
  return inspectBytes(result)<=budget?add(result):crowded();
}
