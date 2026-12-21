// Field spellings and literal-name encoding adapted from Yidhar/stellaris-mcp
// design_text.ts (MIT). Replace only selected spans: comments and unrecognized
// game / MOD syntax outside the edited fields stay byte-for-byte unchanged.
const error=reason=>{throw Error(reason);};
const plain=value=>value!==null&&typeof value==="object"&&!Array.isArray(value);
function quote(value) {
  if(typeof value!=="string"||/[\0-\x1f]/u.test(value)||Buffer.byteLength(value)>8192)
    error("invalid_preset_field_text");
  return '"'+value.replace(/["\\]/gu,'\\$&')+'"';
}
const literal=v=>"{ key = "+quote(v)+" literal = yes }";
const word=v=>typeof v==="string"&&/^[\p{L}\p{N}_\-.]+$/u.test(v)?v:error("invalid_preset_word");
const words=v=>Array.isArray(v)&&v.length<=512?v.map(quote):error("invalid_preset_array");

function spans(source) {
  const tokens=[];
  for(let i=0;i<source.length;){
    const start=i,c=source[i++];
    if(/\s/u.test(c))continue;
    if(c==="#"){while(i<source.length&&source[i]!=="\n")i++;continue;}
    if(c==='"'){
      let closed=false;
      while(i<source.length){
        const next=source[i++];
        if(next==='"'){closed=true;break;}
        if(next==="\\")i++;
      }
      if(!closed)error("unterminated_preset_string");
    }else if(!"{}=".includes(c))while(i<source.length&&!/[\s{}="#]/u.test(source[i]))i++;
    tokens.push({start,end:i,text:source.slice(start,i)});
    if(tokens.length>200000)error("preset_syntax_too_large");
  }
  if(tokens[1]?.text!=="="||tokens[2]?.text!=="{"||tokens.at(-1)?.text!=="}")
    error("exactly_one_preset_required");
  const braces=[];
  for(const token of tokens){
    if(token.text==="{"){
      if(braces.length>=128)error("preset_block_too_deep");
      braces.push(token);
    }else if(token.text==="}"){
      const open=braces.pop();
      if(!open)error("unmatched_preset_brace");
      open.close=token;
    }
  }
  if(braces.length||tokens[2].close!==tokens.at(-1))error("invalid_preset_block");
  const entries=new Map();
  for(let i=0;i<tokens.length;++i)tokens[i].index=i;
  function fields(block){
    if(entries.has(block))return entries.get(block);
    const list=[];
    for(let i=block.index+1;i<block.close.index;){
      const t=tokens[i++];
      if(t.close){i=t.close.index+1;continue;}
      if(tokens[i]?.text!=="=")continue;
      const value=tokens[++i];
      if(!value||value.text==="}"||value.text==="=")error("invalid_preset_field");
      i=(value.close??value).index+1;
      const key=t.text.startsWith('"')?t.text.slice(1,-1):t.text;
      list.push({key,start:t.start,end:(value.close??value).end,block:value.close?value:null});
    }
    entries.set(block,list);
    return list;
  }
  return {fields,root:tokens[2],key:tokens[0]};
}

export function changeDesign(source,changes,newKey) {
  if(!plain(changes)||(!newKey&&!Object.keys(changes).length))error("preset_changes_required");
  const {fields,root,key}=spans(source);
  const eol=source.includes("\r\n")?"\r\n":"\n";
  const edits=[],insertions=new Map(),known=new Set();
  function insert(block,value) {
    if(!value)return;
    if(!insertions.has(block))insertions.set(block,[]);
    insertions.get(block).push(value);
  }
  function replace(block,names,values){
    const list=fields(block).filter(e=>names.includes(e.key));
    if(!list.length){insert(block,values);return;}
    for(const [i,entry] of list.entries())edits.push({...entry,value:i?"":values});
  }
  if(newKey!==undefined){
    if(!newKey||Buffer.byteLength(newKey)>192)error("invalid_preset_key");
    edits.push({...key,value:quote(newKey)});
    replace(root,["key"],"key = "+quote(newKey));
  }
  function change(group,definitions) {
    const rows=[];
    for(const [input,name,format=quote,...aliases] of definitions){
      known.add(input);
      if(!Object.hasOwn(changes,input))continue;
      const value=format(changes[input]);
      const items=Array.isArray(value)?value:[value];
      rows.push({names:[name,...aliases],text:items.map(item=>name+" = "+item).join(eol+(group?"\t\t":"\t"))});
    }
    if(!rows.length)return;
    let block=root;
    if(group){
      const existing=fields(root).filter(e=>e.key===group);
      if(existing.length>1||existing.length&&!existing[0].block)error("ambiguous_preset_subblock");
      if(!existing.length){
        const body=rows.map(r=>r.text).filter(Boolean);
        if(body.length)insert(root,group+" = {"+eol+"\t\t"+body.join(eol+"\t\t")+eol+"\t}");
        return;
      }
      block=existing[0].block;
    }
    for(const row of rows)replace(block,row.names,row.text);
  }
  change(null,[
    ["name","name",literal],["adjective","adjective",literal],["ship_prefix","ship_prefix",literal],
    ["planet_name","planet_name",literal],["system_name","system_name",literal],
    ["ethics","ethic",words],["civics","civics",v=>"{ "+words(v).join(" ")+" }","civic"],
    ["authority","authority"],["government","government"],["origin","origin"],["planet_class","planet_class"],
    ["initializer","initializer"],["ship_set","graphical_culture"],["city_set","city_graphical_culture"],
    ["room","room"],["advisor_voice","advisor_voice_type"],
    ["spawn","spawn_enabled",v=>["yes","no","always"].includes(v)?v:error("invalid_preset_spawn")],
  ]);
  for(const suffix of ["","secondary_"]){
    change(suffix+"species",[
      [suffix+"species_class","class",quote,"species_class"],[suffix+"portrait","portrait"],
      [suffix+"species_name","species_name",literal,"name"],[suffix+"species_plural","species_plural",literal,"plural"],
      [suffix+"species_adjective","species_adjective",literal,"adjective"],[suffix+"name_list","name_list"],
      [suffix+"gender","gender",word],[suffix+"traits","trait",words],
    ]);
  }
  if(Object.hasOwn(changes,"ruler_trait")&&Object.hasOwn(changes,"ruler_traits"))error("ambiguous_ruler_traits");
  change("ruler",[
    ["ruler_name","name"],["ruler_gender","gender",word],["ruler_portrait","portrait"],
    ["ruler_trait","trait"],["ruler_traits","trait",words],["ruler_class","leader_class",word],
  ]);
  if(Object.keys(changes).some(k=>!known.has(k)))error("unknown_preset_field");
  for(const [block,lines] of insertions){
    const indent=block===root?"":"\t",separator=eol+indent+"\t";
    edits.push({start:block.close.start,end:block.close.start,value:separator+lines.join(separator)+eol+indent});
  }
  let end=source.length;
  const pieces=[];
  for(const edit of edits.sort((a,b)=>b.start-a.start)){
    if(edit.end>end)error("overlapping_preset_changes");
    pieces.push(source.slice(edit.end,end),edit.value);
    end=edit.start;
  }
  pieces.push(source.slice(0,end));
  return pieces.reverse().join("");
}
