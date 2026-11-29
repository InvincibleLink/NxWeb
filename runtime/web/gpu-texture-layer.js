// Bounded array-layer analysis for scalar constants and canonical uniform
// varyings. Unknown writes/data flow retain the original array view.
import {stripWgslComments, wgslArgumentsAt, uniformReference, sampledTextureSamplers} from './gpu-texture-lod.js';

const ident=/^[A-Za-z_]\w*$/;
function unparen(text){
  text=text.trim();
  while(text.startsWith('(')&&wgslArgumentsAt(text,0)?.[0]===text.slice(1,-1).trim())text=text.slice(1,-1).trim();
  return text;
}
function number(text){
  text=unparen(text);
  return /^[-+]?(?:\d+(?:\.\d*)?|\.\d+)(?:e[-+]?\d+)?[fiuh]?$/i.test(text)?parseFloat(text):null;
}
function call(text){
  const m=text.match(/^([A-Za-z_]\w*(?:<\s*(?:i32|u32|f32)\s*>)?)\s*\(/);
  if(!m||!text.endsWith(')'))return null;
  let nesting=0;for(let i=text.indexOf('(');i<text.length;i++){
    if(text[i]==='(')nesting++;else if(text[i]===')'&&!--nesting&&i!==text.length-1)return null;
  }
  const args=wgslArgumentsAt(text,text.indexOf('('));
  return args?{name:m[1].replace(/\s/g,''),args}:null;
}
function definitions(code){
  const out=new Map();
  const add=(name,value)=>{const list=out.get(name)||[];list.push(value.trim());out.set(name,list);};
  for(const m of code.matchAll(/\b(?:let|var|const)\s+(\w+)\s*(?::[^=;]+)?=\s*([^;]+);/g))add(m[1],m[2]);
  for(const m of code.matchAll(/(?:^|(?<=[;{}]))\s*(\w+)\s*=\s*([^;]+);/g))add(m[1],m[2]);
  return out;
}
function indexWrites(code,name){
  const writes=[];
  for(const m of code.matchAll(new RegExp('\\b'+name+'\\s*(?:\\)\\s*)*\\[','g'))){
    const start=code.indexOf('[',m.index);let nesting=1,end=start+1;
    for(;end<code.length&&nesting;end++){if(code[end]==='[')nesting++;else if(code[end]===']')nesting--;}
    if(nesting)return null;
    const assignment=code.slice(end).match(/^\s*(?:\)\s*)*((?:[+*/%&|^-]|<<|>>)=|=(?!=)|\+\+|--)\s*([^;]*);/);
    if(assignment)writes.push({index:code.slice(start+1,end-1).trim(),operation:assignment[1],value:assignment[2].trim()});
  }
  return writes;
}
function alias(code,defs,name){
  const list=defs.get(name);
  const annotations=(code.match(new RegExp('\\b'+name+'\\s*(?:\\)\\s*)*:','g'))||[]).length;
  const declarations=(code.match(new RegExp('\\b(?:let|var(?:<[^>]+>)?|const)\\s+'+name+'\\s*:','g'))||[]).length;
  const indexed=indexWrites(code,name);if(!indexed||indexed.length)return null;
  if(new RegExp('\\b'+name+'\\s*\\)\\s*(?:\\)\\s*)*=').test(code))return null;
  if(list?.length!==1||annotations>declarations||new RegExp('&\\s*(?:\\(\\s*)*'+name+'\\b|\\b'+name+'\\s*(?:\\)\\s*)*(?:\\+\\+|--|(?:[+*/%&|^-]|<<|>>)=)').test(code))return null;
  if(new RegExp('\\b'+name+'\\s*(?:\\)\\s*)*(?:\\[[^\\]]+\\]|\\.\\w+)\\s*(?:\\)\\s*)*(?:=|(?:[+*/%&|^-]|<<|>>)=|\\+\\+|--)').test(code))return null;
  return list[0];
}
function privateVector(code,name){
  return (code.match(new RegExp('\\bvar\\s*<\\s*private\\s*>\\s*'+name+'\\s*:\\s*vec4\\s*<\\s*f32\\s*>\\s*;','g'))||[]).length===1 &&
    (code.match(new RegExp('\\b'+name+'\\s*(?:\\)\\s*)*:','g'))||[]).length===1;
}
function zero(text){
  const n=number(text);if(n!==null)return n===0;
  const c=call(text);return /^vec[234](?:<f32>)?$/.test(c?.name||'')&&c.args.every(x=>number(x)===0);
}
function fragmentInputs(code,defs){
  const entry=code.match(/@fragment\s+fn\s+\w+\s*\(([\s\S]*?)\)\s*->/);
  const inputs=new Map();if(!entry)return inputs;
  for(const m of entry[1].matchAll(/@location\(\s*(\d+)\s*\)\s*(\w+)\s*:\s*vec4\s*<\s*f32\s*>/g)){
    for(const [name,list] of defs)if(list.length===1&&list[0]===m[2]&&alias(code,defs,name)===m[2]&&privateVector(code,name)&&
      !new RegExp('&\\s*(?:\\(\\s*)*'+name+'\\b|\\b'+name+'\\s*(?:\\[[^\\]]+\\]|\\.\\w+)\\s*(?:\\)\\s*)*(?:=|(?:[+*/%&|^-]|<<|>>)=|\\+\\+|--)').test(code))inputs.set(name,Number(m[1]));
  }
  return inputs;
}
function fragmentOrigin(code,defs,inputs,text,component=null,depth=0){
  if(depth>24)return null;text=unparen(text);
  if(component!==null&&inputs.has(text))return {kind:'varying',location:inputs.get(text),component,type:'f32'};
  if(ident.test(text)){
    const value=alias(code,defs,text);return value===null?null:fragmentOrigin(code,defs,inputs,value,component,depth+1);
  }
  if(component===null){
    const n=number(text);if(n!==null)return {kind:'constant',value:n,type:/u$/.test(text)?'u32':/i$/.test(text)?'i32':'f32'};
    const u=uniformReference(code,text);if(u)return {...u,stage:1,type:'f32'};
    const m=text.match(/^(.*)(?:\.([xyzw])|\[\s*([0-3])[iu]?\s*\])$/);
    if(m)return fragmentOrigin(code,defs,inputs,m[1],m[2]?'xyzw'.indexOf(m[2]):Number(m[3]),depth+1);
  }else{
    const u=uniformReference(code,text+'['+component+'i]');if(u)return {...u,stage:1,type:'f32'};
  }
  const c=call(text);if(!c)return null;
  const recurse=(x,part=component)=>fragmentOrigin(code,defs,inputs,x,part,depth+1);
  if(component!==null&&/^vec[234](?:<f32>)?$/.test(c.name)){
    const count=Number(c.name[3]);
    return c.args.length===count?recurse(c.args[component],null):c.args.length===1?recurse(c.args[0],null):null;
  }
  if(c.name==='select'&&c.args.length===3&&ident.test(c.args[0])&&zero(c.args[1])&&
    unparen(c.args[2]).replace(/\s/g,'')===c.args[0]+'!='+c.args[0])return recurse(c.args[0]);
  if(component!==null)return null;
  if(['i32','u32','f32','round'].includes(c.name)&&c.args.length===1){
    const origin=recurse(c.args[0],null);return origin?{...origin,type:c.name==='round'?origin.type:c.name}:null;
  }
  if(c.name==='bitcast<i32>'&&c.args.length===1){
    const origin=recurse(c.args[0],null);return origin?.type==='u32'?{...origin,type:'i32'}:null;
  }
  if(c.name==='max'&&c.args.length===2&&number(c.args[1])===0)return recurse(c.args[0],null);
  if(c.name==='clamp'&&c.args.length===3&&number(c.args[1])===0&&number(c.args[2])===65535)return recurse(c.args[0],null);
  return null;
}
function vertexSources(code,location,component){
  const entry=code.match(/@vertex\s+fn[\s\S]*?->\s*(\w+)\s*\{/);if(!entry)return null;
  const structure=code.match(new RegExp('\\bstruct\\s+'+entry[1]+'\\s*\\{([^}]*)\\}'));if(!structure)return null;
  const pattern=/@(location|builtin)\(\s*([\w]+)\s*\)\s*\w+\s*:\s*vec4\s*<\s*f32\s*>\s*,?/g;
  const fields=[...structure[1].matchAll(pattern)];if(structure[1].replace(pattern,'').trim())return null;
  const index=fields.findIndex(m=>m[1]==='location'&&Number(m[2])===location);if(index<0)return null;
  const returns=[...code.matchAll(new RegExp('\\breturn\\s+'+entry[1]+'\\s*\\(','g'))];if(returns.length!==1)return null;
  const args=wgslArgumentsAt(code,code.indexOf('(',returns[0].index));if(args?.length!==fields.length)return null;
  const defs=definitions(code);let name=args[index],depth=0;
  while(ident.test(name)&&defs.has(name)&&depth++<16){const next=alias(code,defs,name);if(next===null)return null;name=next;}
  if(!ident.test(name)||!privateVector(code,name)||new RegExp('&\\s*(?:\\(\\s*)*'+name+'\\b|\\b'+name+'\\s*(?:\\)\\s*)*=|\\b'+name+'\\s*(?:\\)\\s*)*\\.\\w+\\s*(?:\\)\\s*)*=').test(code))return null;
  if(new RegExp('\\b'+name+'\\s*(?:\\)\\s*)*(?:(?:[+*/%&|^-]|<<|>>)=|\\+\\+|--)|\\b'+name+'\\s*\\.\\w+\\s*(?:(?:[+*/%&|^-]|<<|>>)=|\\+\\+|--)').test(code))return null;
  // Private vectors start at zero. Every possible component write must be a
  // literal or a canonical UBO read; include all writes as an upper bound.
  const sources=[{kind:'constant',value:0}];
  const writes=indexWrites(code,name);if(!writes)return null;
  for(const write of writes){
    const part=write.index.match(/^([0-3])[iu]?$/);if(!part)return null;
    if(Number(part[1])!==component)continue;if(write.operation!=='=')return null;
    let value=write.value,seen=0;
    while(ident.test(value)&&defs.has(value)&&seen++<16){const next=alias(code,defs,value);if(next===null)return null;value=next;}
    const n=number(value);if(n!==null){sources.push({kind:'constant',value:n});continue;}
    const uniform=uniformReference(code,value);if(!uniform)return null;sources.push({...uniform,stage:0});
  }
  return sources;
}

export function textureArrayLayerSources(vertexSource,fragmentSource,name){
  const ps=stripWgslComments(fragmentSource),vs=stripWgslComments(vertexSource);
  if(!sampledTextureSamplers(ps,name))return null;
  const defs=definitions(ps),inputs=fragmentInputs(ps,defs),sources=[];
  for(const m of ps.matchAll(/\btextureSample(?:Level|Bias|Grad)?\s*\(/g)){
    const args=wgslArgumentsAt(ps,ps.indexOf('(',m.index));if(args?.[0]!==name)continue;
    if(args.length<4)return null;
    const origin=fragmentOrigin(ps,defs,inputs,args[3]);if(!origin)return null;
    if(origin.kind==='varying'){
      const writes=vertexSources(vs,origin.location,origin.component);if(!writes)return null;sources.push(...writes);
    }else{const {type,...source}=origin;sources.push(source);}
  }
  if(!sources.length||sources.some(s=>s.kind==='constant'&&(!Number.isInteger(s.value)||s.value<0||s.value>65535)))return null;
  return [...new Map(sources.map(s=>[JSON.stringify(s),s])).values()];
}
