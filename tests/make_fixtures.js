// Fabrique des presets de test avec l'analyse réelle de l'interface, pour l'outil de rendu C++.
const fs=require('fs'),path=require('path');const {analyze,generate,pickWindow}=require('./analyse.js');
const sr=44100,out=path.join(__dirname,'fixtures');fs.mkdirSync(out,{recursive:true});
function mk(len,fn){const n=Math.floor(len*sr),x=new Float32Array(n);for(let i=0;i<n;i++)x[i]=fn(i/sr);return x}
let lp=0,drop=0,dt=0,ph=0,lp2=0;
const src={
 sonnette:mk(2.2,t=>{let v=0;for(const[s,f]of[[0,659],[0.55,523]]){if(t<s)continue;const u=t-s;for(const[r,a]of[[1,1],[2.76,.5],[5.4,.25],[8.93,.12]])v+=a*Math.sin(2*Math.PI*f*r*u)*Math.exp(-u*(1.6+r*.6))}return v*.3}),
 pluie:mk(3,t=>{lp=lp*.85+(Math.random()*2-1)*.15;if(Math.random()<.0009){drop=.9;dt=2000+Math.random()*3000}drop*=.996;return lp*.5+drop*Math.sin(t*dt)*.4}),
 basse:mk(2,t=>{ph+=55/sr;const saw=2*(ph%1)-1;let v=(saw*.4+Math.sin(2*Math.PI*55*t)*.5)*Math.min(1,t*80)*Math.exp(-t*.7);lp2+=(v-lp2)*.08;return lp2*1.6}),
 silence:new Float32Array(sr)};
let n=0;const list=[];
for(const[name,x]of Object.entries(src))for(const mod of['m1','m2'])for(const mode of['sample','synth'])for(const seed of[1,2]){
  const f=analyze(x,sr,'energie');const params=generate(f,mode,seed*7919+n,mod,60);
  const w=pickWindow(x,sr,'energie');const win=x.slice(w.start,w.start+w.len);
  const id=`${name}_${mod}_${mode}_${seed}`;
  const preset={name:`Kaméhaméha_${params.generator_module===2?'M2_':''}${f.note||f.hash}_${params.timbre}`,source:name+'.wav',tags:[params.timbre.toLowerCase(),'module:'+params.module_tag,params.mode],
    mode:params.mode,generator_module:params.generator_module,sample_ref:{name:name+'.wav',hash:f.hash},params};
  fs.writeFileSync(path.join(out,id+'.json'),JSON.stringify(preset));
  fs.writeFileSync(path.join(out,id+'.f32'),Buffer.from(win.buffer,win.byteOffset,win.byteLength));
  list.push(`${id}\t${params.generator_module}\t${params.algo||'-'}\t${params.mode}\t${params.timbre}`);n++}
fs.writeFileSync(path.join(out,'LISTE.txt'),list.join('\n'));console.log(n+' presets de test');
