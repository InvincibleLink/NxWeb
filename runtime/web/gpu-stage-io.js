// SPIR-V stage interfaces may differ in interpolation decorations. WGSL
// requires a matching pair. Preserve the fragment consumer's interpolation
// and attach it to matching vertex outputs; never rewrite shader operations.
function maskComments(code) {
  const chars=code.split('');let depth=0,line=false;
  for(let i=0;i<chars.length;i++) {
    const pair=code.slice(i,i+2);
    if(line){if(code[i]==='\n')line=false;else chars[i]=' ';continue;}
    if(pair==='/*'){depth++;chars[i]=chars[++i]=' ';continue;}
    if(depth&&pair==='*/'){depth--;chars[i]=chars[++i]=' ';continue;}
    if(depth){if(code[i]!=='\n')chars[i]=' ';continue;}
    if(pair==='//'){line=true;chars[i]=chars[++i]=' ';}
  }
  return chars.join('');
}

function closing(code,start,open,close) {
  let depth=1;
  for(let i=start+1;i<code.length;i++) {
    if(code[i]===open)depth++;
    else if(code[i]===close&&!--depth)return i;
  }
  return -1;
}

function entry(code,stage) {
  const m=new RegExp('@'+stage+'\\s+fn\\s+main\\s*\\(').exec(code);
  if(!m)return null;
  const open=m.index+m[0].length-1,end=closing(code,open,'(',')');
  return end<0?null:{start:open+1,end};
}

function structBody(code,name) {
  const re=new RegExp('\\bstruct\\s+'+name+'\\s*\\{','g'),m=re.exec(code);
  if(!m||re.exec(code))return null;
  const start=m.index+m[0].length,end=closing(code,start-1,'{','}');
  return end<0?null:{start,end};
}

function fields(code,range) {
  const body=code.slice(range.start,range.end),out=new Map();
  const re=/((?:@\w+(?:\([^)]*\))?\s*)*)\w+\s*:\s*(vec[234]\s*<\s*[fiu](?:16|32)\s*>|[fiu](?:16|32))\s*(?=,|$)/g;
  let previous=0,m;
  while((m=re.exec(body))) {
    if(body.slice(previous,m.index).replace(/[\s,]/g,''))return null;
    previous=re.lastIndex;
    const loc=/@location\(\s*(\d+)\s*\)/.exec(m[1]);
    if(!loc)continue;
    const interpolation=/@interpolate\(\s*(?:perspective|linear|flat)\s*(?:,\s*(?:center|centroid|sample|first|either)\s*)?\)/.exec(m[1]);
    if(m[1].includes('@interpolate')&&!interpolation)return null;
    const location=Number(loc[1]);if(out.has(location))return null;
    out.set(location,{type:m[2].replace(/\s/g,''),interpolation:interpolation?.[0]||'',
      interpolationStart:interpolation?range.start+m.index+interpolation.index:0,
      start:range.start+m.index,end:range.start+m.index+m[1].length});
  }
  return body.slice(previous).replace(/[\s,]/g,'')?null:out;
}

export function linkVertexInterpolation(vertex,fragment) {
  const v=maskComments(vertex),f=maskComments(fragment),ve=entry(v,'vertex'),fe=entry(f,'fragment');
  if(!ve||!fe)return vertex;
  const result=/^\s*->\s*(\w+)/.exec(v.slice(ve.end+1));
  if(!result)return vertex;
  const output=structBody(v,result[1]);if(!output)return vertex;
  let inputs=fields(f,fe);
  if(!inputs) {
    const parameter=/^\s*\w+\s*:\s*(\w+)\s*$/.exec(f.slice(fe.start,fe.end));
    const input=parameter&&structBody(f,parameter[1]);
    inputs=input&&fields(f,input);
  }
  const outputs=fields(v,output);
  if(!inputs||!outputs)return vertex;
  const edits=[];
  for(const [location,input] of inputs) {
    const out=outputs.get(location);
    if(!out||out.type!==input.type)return vertex;
    if(out.interpolation.replace(/\s/g,'')===input.interpolation.replace(/\s/g,''))continue;
    let attributes=vertex.slice(out.start,out.end);
    if(out.interpolation) {
      const start=out.interpolationStart-out.start;
      attributes=attributes.slice(0,start)+attributes.slice(start+out.interpolation.length);
    }
    edits.push({...out,text:attributes+(input.interpolation?input.interpolation+' ':'')});
  }
  for(const edit of edits.sort((a,b)=>b.start-a.start))vertex=vertex.slice(0,edit.start)+edit.text+vertex.slice(edit.end);
  return vertex;
}
