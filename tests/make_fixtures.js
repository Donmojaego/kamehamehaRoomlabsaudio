// Fabrique des presets de test avec l'analyse réelle de l'interface, pour l'outil de rendu C++.
const fs=require('fs'),path=require('path');// sources de test reproductibles (le bruit de « pluie » ne change plus d'une compilation à l'autre)
{let z=0x1234abcd;Math.random=()=>{z^=z<<13;z^=z>>>17;z^=z<<5;return (z>>>0)/4294967296}}
const {analyze,generate,generateNext,generate3,cleanSrc,pickWindow,RECIPES,FAMILIES}=require('./analyse.js');
const sr=44100,out=path.join(__dirname,'fixtures');fs.mkdirSync(out,{recursive:true});
function mk(len,fn){const n=Math.floor(len*sr),x=new Float32Array(n);for(let i=0;i<n;i++)x[i]=fn(i/sr);return x}
let lp=0,drop=0,dt=0,ph=0,lp2=0;
const src={
 sonnette:mk(2.2,t=>{let v=0;for(const[s,f]of[[0,659],[0.55,523]]){if(t<s)continue;const u=t-s;for(const[r,a]of[[1,1],[2.76,.5],[5.4,.25],[8.93,.12]])v+=a*Math.sin(2*Math.PI*f*r*u)*Math.exp(-u*(1.6+r*.6))}return v*.3}),
 pluie:mk(3,t=>{lp=lp*.85+(Math.random()*2-1)*.15;if(Math.random()<.0009){drop=.9;dt=2000+Math.random()*3000}drop*=.996;return lp*.5+drop*Math.sin(t*dt)*.4}),
 basse:mk(2,t=>{ph+=55/sr;const saw=2*(ph%1)-1;let v=(saw*.4+Math.sin(2*Math.PI*55*t)*.5)*Math.min(1,t*80)*Math.exp(-t*.7);lp2+=(v-lp2)*.08;return lp2*1.6}),
 silence:new Float32Array(sr),
 // 0.3.0 : cas difficiles — sample déjà saturé et collé à 0 dBFS (avec DC), sample très faible (-50 dB), accord dense en carrés
 sature:mk(2,t=>Math.max(-1,Math.min(1,Math.tanh(6*Math.sin(2*Math.PI*98*t))*1.3+0.15))),
 faible:mk(2,t=>0.003*Math.sin(2*Math.PI*330*t)*Math.exp(-t*0.5)),
 accordDense:mk(3,t=>[130.8,164.8,196,246.9].reduce((a,f)=>a+Math.sign(Math.sin(2*Math.PI*f*t))*0.3,0)),
 // 0.6.0 : vrai cas « sale » — voix tenue avec vibrato, souffle de fond, craquements, écrêtage dur
 sale:mk(2.5,t=>{ph+=196*(1+0.004*Math.sin(2*Math.PI*5*t))/sr;let v=0;for(let h=1;h<=14;h++){const f=196*h,fo=Math.exp(-(((f-700)/350)**2))+0.6*Math.exp(-(((f-2500)/500)**2))+0.15;v+=fo*Math.sin(2*Math.PI*h*ph)/Math.sqrt(h)}
   v=v*0.35*Math.min(1,t*20)+0.02*(Math.random()*2-1);if(Math.random()<0.0004)v+=(Math.random()<0.5?-0.8:0.8);return Math.max(-0.6,Math.min(0.6,v))/0.6})};
let n=0;const list=[];
for(const[name,raw]of Object.entries(src))for(const mod of['m1','m2'])for(const mode of['sample','synth']){const hist=[];for(const seed of[1,2]){
  const x=cleanSrc(raw,sr);                       // comme l'interface : le son est nettoyé avant l'analyse
  const f=analyze(x,sr,'energie');const params=generateNext(f,mode,seed*7919+n,mod,60,hist,'equilibre');hist.push(params.fp);
  const w=pickWindow(x,sr,'energie');const win=x.slice(w.start,w.start+w.len);
  const id=`${name}_${mod}_${mode}_${seed}`;
  const preset={name:`Kaméhaméha_${params.generator_module===2?'M2_':''}${f.note||f.hash}_${params.timbre}`,source:name+'.wav',tags:[params.timbre.toLowerCase(),'module:'+params.module_tag,params.mode],
    mode:params.mode,generator_module:params.generator_module,sample_ref:{name:name+'.wav',hash:f.hash},params};
  fs.writeFileSync(path.join(out,id+'.json'),JSON.stringify(preset));
  fs.writeFileSync(path.join(out,id+'.f32'),Buffer.from(win.buffer,win.byteOffset,win.byteLength));
  list.push(`${id}\t${params.generator_module}\t${params.algo||'-'}\t${params.mode}\t${params.timbre}\t${(params.hidden||[]).map(h=>h.role).join('+')||'-'}`);n++}}
// 0.4.0 : chaque recette du moteur hybride (Module 3), analysée sur la sonnette (forme « son déposé »)
{const x=cleanSrc(src.sonnette,sr),f=analyze(x,sr,'energie');let k=0;
 for(const fam of FAMILIES)for(const rec of RECIPES[fam]){const p=generate3(f,5150+k*31,{family:fam,recipe:rec.id});k++;
  const id='m3_'+rec.id;
  fs.writeFileSync(path.join(out,id+'.json'),JSON.stringify({name:'M3_'+rec.id,source:'sonnette.wav',tags:[],mode:'synth',generator_module:3,sample_ref:{name:'sonnette.wav',hash:f.hash},params:p}));
  list.push(`${id}\t3\thyb\tsynth\t${p.timbre}\t${(p.slots||[]).map(s=>s.t).join('+')||'-'}`);n++}}
// FM extrême dans l'aigu (anti-repliement) et distorsion au maximum autorisé des presets
{const x=cleanSrc(src.sonnette,sr),f=analyze(x,sr,'energie');const p=generate(f,'synth',4242,'m2',60);p.algo='fm';p.module_tag='fm';p.modRatio=5;p.index=20;p.indexSustain=1;p.mod2=7;p.fx.dist=0.15;p.sat=0.2;
 const w=pickWindow(x,sr,'energie'),win=x.slice(w.start,w.start+w.len);
 fs.writeFileSync(path.join(out,'zz_fm_extreme.json'),JSON.stringify({name:'FM_extreme',source:'sonnette.wav',tags:[],mode:'synth',generator_module:2,sample_ref:{name:'sonnette.wav',hash:f.hash},params:p}));
 fs.writeFileSync(path.join(out,'zz_fm_extreme.f32'),Buffer.from(win.buffer,win.byteOffset,win.byteLength));list.push('zz_fm_extreme');n++}
fs.writeFileSync(path.join(out,'LISTE.txt'),list.join('\n'));console.log(n+' presets de test');
