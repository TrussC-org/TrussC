const fs=require('fs'),vm=require('vm'),path=require('path'),cp=require('child_process'),{createRequire}=require('module');
const root=process.cwd();
const baseline=process.argv[2] || '225d5a0f2';
const old=file=>cp.execFileSync('git',['show',`${baseline}:${file}`],{encoding:'utf8'});
const m={exports:{}};vm.runInNewContext(old('addons/tcxLua/tools/platform-guards.js'),{module:m});
const code=[];
for(const file of ['addons/tcxLua/tools/luagen/luagen.js','addons/tcxLua/tools/luagen-types/luagen-types.js']){
 const filename=path.join(root,file);
 vm.runInNewContext(old(file),{require:name=>name==='../platform-guards'?m.exports:name==='fs'?{...fs,writeFileSync:(file,s)=>{if(file.endsWith('.cpp'))code.push(s);}}:createRequire(filename)(name),__dirname:path.dirname(filename),process:{argv:['node',filename,'docs/reference/reference-data.json'],stdout:{write:s=>code.push(s)},exit:c=>{throw Error(c)}},console:{error:()=>{}}});
}
const hosts={macos:{__APPLE__:1,TARGET_OS_IPHONE:0},windows:{_WIN32:1},linux:{__linux__:1},android:{__linux__:1,__ANDROID__:1},ios:{__APPLE__:1,TARGET_OS_IPHONE:1},web:{__EMSCRIPTEN__:1}};
const available=(cond,h)=>Function('return '+cond.replace(/defined\((\w+)\)/g,(_,n)=>n in h?'true':'false').replace(/\bTARGET_OS_IPHONE\b/g,String(h.TARGET_OS_IPHONE||0)))();
const out=[];
for(const s of code){let cond=[],owner='';for(const line of s.split('\n')){
 if(line.startsWith('#if ')){cond.push(line.slice(4));continue;}
 if(line==='#endif'){cond.pop();continue;}
 let match=line.match(/new_usertype<trussc::([^>]+)>\("([^"]+)"/);if(match)owner=match[1];
 if(!cond.length)continue;
 const gained=Object.entries(hosts).filter(([k,h])=>!cond.every(c=>available(c,h))).map(([k])=>k);
 if(!gained.length)continue;
 let binding;
 if(match)binding=owner+' (entire generated type)';
 else if((match=line.match(/set_function\("([^"]+)"/)))binding=match[1];
 else if((match=line.match(/t\["([^"]+)"\]/)))binding=owner+'.'+match[1];
 else if((match=line.match(/t\[sol::meta_function::(\w+)\]/)))binding=owner+'.operator '+match[1];
 else if((match=line.match(/, trussc::([^()]+)\(/)))binding=match[1]+' constructor';
 if(binding)out.push({binding,gained});
}}
const uniq=[...new Map(out.map(e=>[e.binding+'|'+e.gained,e])).values()];
fs.writeFileSync('evidence/followup-gained-bindings.json',JSON.stringify(uniq,null,2)+'\n');
const whole=new Map(uniq.filter(e=>e.binding.endsWith(' (entire generated type)')).map(e=>[e.binding.split(' ')[0],e.gained.join(', ')]));
let rows=[];for(const e of uniq){const base=e.binding.split(/[. ]/)[0];if(whole.has(base)&&!e.binding.endsWith(' (entire generated type)')&&whole.get(base)===e.gained.join(', '))continue;rows.push('| `'+e.binding+'` | '+e.gained.join(', ')+' |');}
fs.writeFileSync('.build/gained-table.md',rows.join('\n')+'\n');console.log(`${uniq.length} bindings; ${rows.length} grouped rows`);
