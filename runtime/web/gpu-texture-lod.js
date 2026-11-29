// Conservative sampling-range analysis. Unaccounted texture uses retain the
// original view; this is not a general WGSL evaluator or rewriter.
function withoutComments(code) {
  let out='', block=0, line=false;
  for(let i=0;i<code.length;i++){
    const pair=code.slice(i,i+2), c=code[i];
    if(line){if(c==='\n'){line=false;out+='\n';}continue;}
    if(pair==='/*'){block++;i++;out+=' ';continue;}
    if(block){if(pair==='*/'){block--;i++;}continue;}
    if(pair==='//'){line=true;i++;continue;}
    out+=c;
  }
  return out;
}

function argumentsAt(code,start){
  const args=[];let depth=0,begin=start+1;
  for(let i=begin;i<code.length;i++){
    const c=code[i];
    if(c===')'&&depth===0){args.push(code.slice(begin,i).trim());return args;}
    if('([{'.includes(c))depth++;
    else if(')]}'.includes(c))depth--;
    else if(c===','&&depth===0){args.push(code.slice(begin,i).trim());begin=i+1;}
  }
  return null;
}

// Sampler clamps bound implicit/biased/gradient LODs too. Every texture use
// must be accounted for: loads, queries and handle aliases retain full views.
export function sampledTextureSamplers(source,name){
  if(!/^[A-Za-z_]\w*$/.test(name||''))return null;
  const code=withoutComments(source),samplers=[];
  for(const m of code.matchAll(/\btextureSample(?:Level|Bias|Grad)?\s*\(/g)){
    const args=argumentsAt(code,code.indexOf('(',m.index));
    if(!args||args[0]!==name)continue;
    if(!/^[A-Za-z_]\w*$/.test(args[1]||''))return null;
    samplers.push(args[1]);
  }
  const references=(code.match(new RegExp('\\b'+name+'\\b','g'))||[]).length;
  return samplers.length && references===samplers.length+1 ? [...new Set(samplers)] : null;
}

export function uniformReference(code,text){
  const m=text.match(/^(\w+)\.(\w+)\[\s*(\d+)[iu]?\s*\](?:\[\s*([0-3])[iu]?\s*\]|\.([xyzw]))$/);
  if(!m)return null;
  const uniform=m[1],field=m[2],index=Number(m[3]),component=m[4]===undefined?'xyzw'.indexOf(m[5]):Number(m[4]);
  const declarations=[...code.matchAll(new RegExp('\\bvar\\s*<\\s*uniform\\s*>\\s*'+uniform+'\\s*:\\s*(\\w+)\\s*;','g'))];
  if(declarations.length!==1||(code.match(new RegExp('\\b'+uniform+'\\s*:','g'))||[]).length!==1)return null;
  const structure=code.match(new RegExp('\\bstruct\\s+'+declarations[0][1]+'\\s*\\{([^}]*)\\}'));
  const layout=structure?.[1].match(new RegExp('^\\s*'+field+'\\s*:\\s*array\\s*<\\s*vec4\\s*<\\s*f32\\s*>\\s*,\\s*(\\d+)[iu]?\\s*>\\s*,?\\s*$'));
  if(!layout||index>=Number(layout[1]))return null;
  return {kind:'uniform',name:uniform,offset:index*16+component*4};
}

export function explicitTextureLods(source,name,type){
  if(!/^[A-Za-z_]\w*$/.test(name||''))return null;
  const code=withoutComments(source), aliases=new Map();
  for(const m of code.matchAll(/\b(?:let|const)\s+(\w+)\s*(?::[^=;]+)?=\s*([^;]+);/g)){
    const list=aliases.get(m[1])||[];list.push(m[2].trim());aliases.set(m[1],list);
  }
  const resolve=(expression,seen=new Set())=>{
    const text=expression.trim();
    if(/^[-+]?(?:\d+(?:\.\d*)?|\.\d+)(?:e[-+]?\d+)?[fh]?$/i.test(text))
      return {kind:'constant',value:parseFloat(text)};
    if(/^[A-Za-z_]\w*$/.test(text)){
      // Reject duplicate definitions and possible parameter/typed shadowing.
      const definitions=aliases.get(text);
      if(seen.has(text)||seen.size>=16||definitions?.length!==1||new RegExp('\\b'+text+'\\s*:').test(code))return null;
      return resolve(definitions[0],new Set([...seen,text]));
    }
    return uniformReference(code,text);
  };
  const calls=[];
  for(const m of code.matchAll(/\btextureSampleLevel\s*\(/g)){
    const args=argumentsAt(code,code.indexOf('(',m.index));
    if(!args||args[0]!==name)continue;
    const lodIndex=/array/.test(type)?4:3;
    if(args.length<lodIndex+1||args.length>lodIndex+2||!/^[A-Za-z_]\w*$/.test(args[1]))return null;
    const lod=resolve(args[lodIndex]);if(!lod)return null;
    calls.push({...lod,sampler:args[1]});
  }
  // A declaration plus the accounted samples must be every use. Queries,
  // loads, implicit derivatives and passing texture handles remain unknown.
  const references=(code.match(new RegExp('\\b'+name+'\\b','g'))||[]).length;
  return calls.length&&references===calls.length+1?calls:null;
}

export function sampledMipLimit(lods,levels){
  if(!lods?.length||!Number.isInteger(levels)||levels<1)return null;
  let max=0;
  for(const {value,min=0,max:upper=32} of lods){
    if(!Number.isFinite(value)||!Number.isFinite(min)||!Number.isFinite(upper)||min<0||upper<min)return null;
    // Keep the original base mip. Rebasing would change the meaning of a
    // fractional explicit LOD and its interpolation between adjacent mips.
    max=Math.max(max,Math.ceil(Math.max(0,Math.min(levels-1,Math.max(min,Math.min(upper,value))))));
  }
  return max+1;
}

export {withoutComments as stripWgslComments, argumentsAt as wgslArgumentsAt};
