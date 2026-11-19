const {analyze,generate}=require('./analyse.js');
const sr=44100;
function mk(len,fn){const n=Math.floor(len*sr),x=new Float32Array(n);for(let i=0;i<n;i++)x[i]=fn(i/sr,i);return x}
const cases={
 sonnette:mk(2.2,t=>{let v=0;for(const[s,f]of[[0,659],[0.55,523]]){if(t<s)continue;const u=t-s;for(const[r,a]of[[1,1],[2.76,.5],[5.4,.25],[8.93,.12]])v+=a*Math.sin(2*Math.PI*f*r*u)*Math.exp(-u*(1.6+r*.6))}return v*.3}),
 pluie:(()=>{let lp=0;return mk(3,()=>{lp=lp*.85+(Math.random()*2-1)*.15;return lp*.5})})(),
 basse:mk(2,t=>{const ph=(55*t)%1;return (2*ph-1)*.4*Math.exp(-t*.7)}),
 pianoA3:mk(3,t=>{let v=0;for(let k=1;k<8;k++)v+=Math.sin(2*Math.PI*220*k*t)/k;return v*.3*Math.exp(-t)}),
 silence:new Float32Array(sr),
 bruitBlanc:mk(1,()=>Math.random()*2-1),
 court:mk(0.05,t=>Math.sin(2*Math.PI*440*t)),
 long10s:mk(10,t=>Math.sin(2*Math.PI*330*t)*(t>6&&t<8?1:0.1)),
};
for(const[k,x]of Object.entries(cases)){const t=Date.now();const f=analyze(x,sr,'energie');const p=generate(f,'auto',123);
 console.log(k.padEnd(10),`${Date.now()-t}ms`,'f0',f.f0.toFixed(1),f.note,'conf',f.conf.toFixed(2),'stab',f.stability.toFixed(0),'inh',f.inharm.toFixed(2),'flat',f.flatness.toFixed(2),'cent',f.centroid.toFixed(0),'att',f.attack.toFixed(3),'tr',f.transient,'empty',f.empty,'win',f.window.start.toFixed(2),'->',p.mode,p.timbre,'parts',p.partials.length, JSON.stringify(p).includes('NaN')?'NAN!':'')}
// unicité: 5 générations même son -> différents
const f=analyze(cases.pianoA3,sr,'debut');const set=new Set();for(let i=0;i<5;i++)set.add(JSON.stringify(generate(f,'random',i+1)));console.log('variantes distinctes',set.size);
const {generate:g2}=require('./analyse.js');
for(const[k,x]of Object.entries(cases)){const f=analyze(x,sr,'energie');for(const ms of['auto','m2','random']){const p=g2(f,'auto',7,ms,60);if(JSON.stringify(p).includes('NaN')||JSON.stringify(p).includes('null,'))console.log('PROBLEME',k,ms);}
 const p=g2(f,'auto',7,'m2',60);console.log(k.padEnd(10),'M2',p.algo,p.mode,p.timbre,p.algo==='fm'?`ratio ${p.modRatio} idx ${p.index}`:`modes ${p.modes.length}`)}
