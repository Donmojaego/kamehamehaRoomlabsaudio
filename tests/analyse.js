// Généré depuis ui/index.html (bloc ANALYSE) : même code que l'interface.
/*ANALYSE-START*/
// ---------- Analyse (pur JS, sans dépendance) ----------
function fft(re,im){const n=re.length;
  for(let i=1,j=0;i<n;i++){let bit=n>>1;for(;j&bit;bit>>=1)j^=bit;j^=bit;if(i<j){let t=re[i];re[i]=re[j];re[j]=t;t=im[i];im[i]=im[j];im[j]=t;}}
  for(let len=2;len<=n;len<<=1){const ang=-2*Math.PI/len,wr=Math.cos(ang),wi=Math.sin(ang),h=len>>1;
    for(let i=0;i<n;i+=len){let cr=1,ci=0;for(let k=0;k<h;k++){const a=i+k,b=a+h,tr=re[b]*cr-im[b]*ci,ti=re[b]*ci+im[b]*cr;
      re[b]=re[a]-tr;im[b]=im[a]-ti;re[a]+=tr;im[a]+=ti;const t=cr*wr-ci*wi;ci=cr*wi+ci*wr;cr=t;}}}}
function pickWindow(x,sr,mode){const N=Math.min(x.length,Math.round(4*sr));
  if(x.length<=N)return{start:0,len:x.length};
  if(mode==="debut")return{start:0,len:N};
  if(mode==="centre")return{start:Math.floor((x.length-N)/2),len:N};
  const P=new Float64Array(x.length+1);for(let i=0;i<x.length;i++)P[i+1]=P[i]+x[i]*x[i];
  const hop=Math.max(1,Math.round(sr*0.05));let best=-1,bs=0;
  for(let s=0;s+N<=x.length;s+=hop){const e=P[s+N]-P[s];if(e>best){best=e;bs=s}}
  return{start:bs,len:N};}
function envelope(x,sr){const hop=256,win=1024,fr=[];
  for(let i=0;;i+=hop){const e=Math.min(x.length,i+win);let s=0;for(let j=i;j<e;j++)s+=x[j]*x[j];fr.push(Math.sqrt(s/Math.max(1,e-i)));if(e>=x.length)break;}
  let pk=0,pi=0;for(let i=0;i<fr.length;i++)if(fr[i]>pk){pk=fr[i];pi=i}
  let a0=0;for(let i=0;i<fr.length;i++)if(fr[i]>=pk*0.1){a0=i;break}
  let a1=pi;for(let i=a0;i<pi;i++)if(fr[i]>=pk*0.5&&fr[i]>=fr[i+1]){a1=i;break}
  let di=fr.length-1;for(let i=pi;i<fr.length;i++)if(fr[i]<pk*0.1){di=i;break}
  const tail=fr.slice(pi),half=tail.slice(Math.floor(tail.length/2));
  const sustain=half.length&&pk?half.reduce((a,b)=>a+b,0)/half.length/pk:0;
  let flux=0;for(let i=1;i<fr.length;i++){if(fr[i]<pk*0.05)continue;const d=20*Math.log10((fr[i]+1e-7)/(fr[i-1]+1e-7));if(d>flux)flux=d}
  const attack=Math.max(0.001,(a1-a0)*hop/sr);
  return{frames:fr,hop,peak:pk,peakIdx:pi,attack,decay:(di-pi)*hop/sr,sustain,flux,transient:flux>12||attack<0.02};}
function yin(x,start,W,sr){const tmin=Math.max(2,Math.floor(sr/1800)),tmax=Math.min(Math.floor(sr/40),x.length-start-W-1);
  if(tmax<tmin*3)return null;
  if(start<0||start+W+tmax>x.length)return null;
  const d=new Float32Array(tmax+1);
  for(let t=1;t<=tmax;t++){let s=0;for(let i=0;i<W;i++){const v=x[start+i]-x[start+i+t];s+=v*v}d[t]=s}
  const c=new Float32Array(tmax+1);c[0]=1;let run=0;
  for(let t=1;t<=tmax;t++){run+=d[t];c[t]=run>0?d[t]*t/run:1}
  let tau=-1;for(let t=tmin;t<=tmax;t++){if(c[t]<0.15){while(t+1<=tmax&&c[t+1]<c[t])t++;tau=t;break}}
  if(tau<0){let m=1e9;for(let t=tmin;t<=tmax;t++)if(c[t]<m){m=c[t];tau=t}}
  const conf=Math.max(0,1-c[tau]);let bt=tau;
  if(tau>1&&tau<tmax){const a=c[tau-1],b=c[tau],g=c[tau+1],den=a-2*b+g;if(Math.abs(den)>1e-9)bt=tau+0.5*(a-g)/den}
  return{f0:sr/bt,conf};}
const NOTES=["C","C#","D","D#","E","F","F#","G","G#","A","A#","B"];
function noteName(f){const m=Math.round(69+12*Math.log2(f/440));return NOTES[((m%12)+12)%12]+(Math.floor(m/12)-1)}
function fnv(x){let h=0x811c9dc5;const step=Math.max(1,Math.floor(x.length/4096));
  for(let i=0;i<x.length;i+=step){h^=(Math.round(x[i]*32767)&0xffff);h=Math.imul(h,0x01000193)>>>0}
  h^=x.length;h=Math.imul(h,0x01000193)>>>0;return h.toString(16).padStart(8,"0").slice(0,6)}
function median(a){const s=a.slice().sort((p,q)=>p-q);return s.length?s[Math.floor(s.length/2)]:0}
function analyze(full,sr,winMode){
  const w=pickWindow(full,sr,winMode),x=full.subarray(w.start,w.start+w.len);
  let ss=0;for(let i=0;i<x.length;i++)ss+=x[i]*x[i];const rms=Math.sqrt(ss/Math.max(1,x.length));
  const f={duration:full.length/sr,window:{start:w.start/sr,len:w.len/sr},rms,hash:fnv(full)};
  const env=envelope(x,sr);Object.assign(f,{attack:env.attack,decay:env.decay,sustain:env.sustain,transient:env.transient,flux:env.flux});
  // Hauteur : plusieurs trames après l'attaque
  const W=Math.min(2048,Math.floor(x.length*0.45)),need=Math.min(W+Math.floor(sr/40),x.length-1),cands=[];
  for(let i=env.peakIdx;i<env.frames.length;i++)if(env.frames[i]>env.peak*0.2)cands.push(i*env.hop);
  const picks=[];const nP=Math.min(8,cands.length);for(let k=0;k<nP;k++)picks.push(cands[Math.floor(k*cands.length/nP)]);
  const res=[];for(const s0 of picks){const s=Math.max(0,Math.min(s0+Math.round(0.01*sr),x.length-need));const r=yin(x,s,W,sr);if(r)res.push(r)}
  const good=res.filter(r=>r.conf>0.6);
  f.conf=res.length?median(res.map(r=>r.conf)):0;
  if(good.length&&good.length>=Math.ceil(res.length/2)){f.f0=median(good.map(r=>r.f0));
    const cents=good.map(r=>1200*Math.log2(r.f0/f.f0));const m=cents.reduce((a,b)=>a+b,0)/cents.length;
    f.stability=Math.sqrt(cents.reduce((a,b)=>a+(b-m)*(b-m),0)/cents.length);f.note=noteName(f.f0)}
  else{f.f0=0;f.stability=0;f.note=null}
  // Spectre
  let N=8192;while(N>1024&&N>x.length)N>>=1;
  const s0=Math.max(0,Math.min(env.peakIdx*env.hop+Math.round(0.02*sr),x.length-N));
  const re=new Float64Array(N),im=new Float64Array(N);
  for(let i=0;i<N;i++){const v=s0+i<x.length?x[s0+i]:0;re[i]=v*(0.5-0.5*Math.cos(2*Math.PI*i/(N-1)))}
  fft(re,im);const H=N/2,mag=new Float64Array(H);let mx=0;
  for(let i=0;i<H;i++){mag[i]=Math.hypot(re[i],im[i]);if(i>0&&mag[i]>mx)mx=mag[i]}
  const bw=sr/N,kmax=Math.min(H-1,Math.floor(10000/bw));let sm=0,sfm=0,lg=0,ar=0;
  for(let i=1;i<=kmax;i++){const p=mag[i]*mag[i]+1e-12;sm+=mag[i];sfm+=i*bw*mag[i];lg+=Math.log(p);ar+=p}
  f.centroid=sm>0?sfm/sm:0;f.flatness=Math.exp(lg/kmax)/(ar/kmax);
  const peaks=[];for(let i=2;i<H-1;i++){if(i*bw<30)continue;if(mag[i]>mag[i-1]&&mag[i]>=mag[i+1]&&mag[i]>mx*0.012){
    const a=Math.log(mag[i-1]+1e-12),b=Math.log(mag[i]),g=Math.log(mag[i+1]+1e-12),den=a-2*b+g,o=Math.abs(den)>1e-12?0.5*(a-g)/den:0;
    peaks.push({f:(i+o)*bw,a:mag[i]})}}
  peaks.sort((p,q)=>q.a-p.a);const top=peaks.slice(0,16);
  const href=f.f0&&f.stability<150?f.f0:(top[0]?top[0].f:0);
  if(href&&top.length){let wsum=0,dev=0;for(const p of top){if(p.f<href*0.75||p.f>href*24)continue;const r=p.f/href,n=Math.max(1,Math.round(r));dev+=p.a*Math.abs(r-n);wsum+=p.a}
    f.inharm=wsum?Math.min(1,2*dev/wsum):1}else f.inharm=top.length?1:0;
  const ref=f.f0||(top[0]?top[0].f:0),amax=top.length?top[0].a:1;
  f.partials=ref?top.slice(0,12).map(p=>({r:+(p.f/ref).toFixed(4),a:+(p.a/amax).toFixed(4)})).sort((p,q)=>p.r-q.r):[];
  f.spectrum=[];for(let b=0;b<64;b++){const lo=Math.floor(Math.pow(2,b/64*Math.log2(kmax))),hi=Math.max(lo+1,Math.floor(Math.pow(2,(b+1)/64*Math.log2(kmax))));let m=0;for(let i=lo;i<hi&&i<H;i++)m=Math.max(m,mag[i]);f.spectrum.push(mx?m/mx:0)}
  f.empty=rms<1e-4||x.length<sr*0.02||(!f.f0&&f.flatness>0.55);
  return f;}
function timbreOf(f){if(f.empty)return"Nova";
  if(f.inharm>0.2&&f.transient&&f.flatness<0.15&&f.conf>0.5)return"Bell";
  if(f.f0&&f.f0<140&&f.inharm<0.3&&f.stability<40)return"Bass";
  if(f.transient&&f.decay<0.6&&f.flatness<0.35)return"Pluck";
  if(f.flatness>0.3||!f.f0)return"Texture";
  if(f.transient&&f.stability<40)return"Keys";
  if(f.centroid>2500)return"Lead";return"Pad"}
function decideMode(f,sel,rnd){
  if(f.empty)return{mode:"synth",why:"aucune matière exploitable : synthèse pure avec tirage aléatoire"};
  if(sel==="sample")return{mode:"sample",why:"forcé par toi"};
  if(sel==="synth")return{mode:"synth",why:"forcé par toi"};
  if(sel==="random"){const s=rnd()<0.6;return{mode:s?"synth":"sample",why:"tirage aléatoire (60 % synthèse / 40 % sample)"}}
  const tonal=f.f0&&f.conf>0.75&&f.stability<40&&f.inharm<0.3&&f.flatness<0.3;
  if(tonal)return{mode:"synth",why:"son tonal et stable : synthèse pure"};
  return{mode:"sample",why:f.f0?"son ambigu, percussif ou texturé : sample-based":"son bruité ou sans hauteur claire : sample-based"};}
function mulberry(a){return function(){a|=0;a=a+0x6D2B79F5|0;let t=Math.imul(a^a>>>15,1|a);t=t+Math.imul(t^t>>>7,61|t)^t;return((t^t>>>14)>>>0)/4294967296}}
function rr(r,a,b){return a+(b-a)*r()}
function generate1(f,sel,seed){const r=mulberry(seed);const d=decideMode(f,sel,r);const timbre=timbreOf(f);
  const p={generator_module:1,module_tag:"granular-additive",mode:d.mode,why:d.why,timbre,root:f.f0||261.63};
  let parts=f.partials&&f.partials.length?f.partials.slice():[];
  if(f.empty||!parts.length){const bell=r()<0.5;parts=[];const n=6+Math.floor(r()*6);
    for(let k=1;k<=n;k++){const ratio=bell?k*(1+rr(r,-0.02,0.09)*(k-1)):k;parts.push({r:+ratio.toFixed(4),a:+(Math.pow(r(),1.5)/k+(k===1?0.6:0)).toFixed(4)})}}
  if(!parts.some(q=>Math.abs(q.r-1)<0.03))parts.unshift({r:1,a:0.6});
  parts=parts.filter(q=>q.r>=0.24&&q.r<=40).slice(0,12);
  p.partials=parts;
  p.detune=+rr(r,5,15).toFixed(1);p.layerMix=+rr(r,0.3,0.6).toFixed(2);
  p.morph=+rr(r,0.15,0.45).toFixed(2);p.morphRates=[rr(r,0.05,0.3),rr(r,0.07,0.4),rr(r,0.1,0.5)].map(v=>+v.toFixed(3));
  p.vibrato=f.f0&&f.stability>25?+Math.min(30,f.stability*0.5).toFixed(1):0;
  p.sat=r()<0.6?+rr(r,0.05,0.35).toFixed(2):0;
  const perc=timbre==="Bell"||timbre==="Pluck";
  if(perc){p.attack=+rr(r,0.002,0.012).toFixed(3);p.sustain=0;p.decay=+(timbre==="Bell"?rr(r,1.8,4.5):rr(r,0.4,1.4)).toFixed(2);p.release=+(p.decay*0.8).toFixed(2)}
  else if(timbre==="Keys"){p.attack=+rr(r,0.003,0.012).toFixed(3);p.sustain=+rr(r,0.15,0.35).toFixed(2);p.decay=+rr(r,1,2.5).toFixed(2);p.release=+rr(r,0.6,1.5).toFixed(2)}
  else if(timbre==="Bass"){p.attack=+rr(r,0.005,0.04).toFixed(3);p.sustain=+rr(r,0.6,0.9).toFixed(2);p.decay=+rr(r,0.3,0.9).toFixed(2);p.release=+rr(r,0.2,0.6).toFixed(2)}
  else{p.attack=+Math.min(1.5,Math.max(rr(r,0.15,0.9),f.attack||0)).toFixed(3);p.sustain=+rr(r,0.65,0.95).toFixed(2);p.decay=+rr(r,0.8,2).toFixed(2);p.release=+rr(r,1.5,3.5).toFixed(2)}
  p.cutoff=Math.round(Math.min(16000,Math.max(900,(f.centroid||1500)*rr(r,2,4.5))));
  if(p.mode==="sample"){const noisy=f.flatness>0.3||!f.f0;
    p.grain=+(noisy?rr(r,0.06,0.25):rr(r,0.12,0.4)).toFixed(3);p.density=+rr(r,14,40).toFixed(1);
    p.spray=+rr(r,0.05,0.4).toFixed(2);p.pos=+rr(r,0.05,0.6).toFixed(2);p.drift=+rr(r,0.02,0.15).toFixed(2);p.driftRate=+rr(r,0.03,0.2).toFixed(3);
    p.jitter=+rr(r,0,12).toFixed(1);p.body=f.f0&&f.conf>0.4?+rr(r,0.15,0.35).toFixed(2):+rr(r,0.05,0.15).toFixed(2);
    if(!perc){p.attack=+Math.max(p.attack,rr(r,0.05,0.4)).toFixed(3)}}
  p.fx={reverb:+rr(r,0.25,0.6).toFixed(2),delay:+rr(r,0.08,0.35).toFixed(2),dist:r()<0.5?+rr(r,0,0.25).toFixed(2):0,stutter:r()<0.15?0.3:0};
  return p;}
// ---------- Module 2 : FM / modal ----------
function chooseModule(f,sel,w1,r){
  if(sel==="m1")return{m:1,why:"Module 1 forcé"};
  if(sel==="m2")return{m:2,why:"Module 2 forcé"};
  if(sel==="random"){const one=r()<w1/100;return{m:one?1:2,why:`tirage aléatoire (${w1} % Module 1 / ${100-w1} % Module 2)`}}
  const t=timbreOf(f);
  if(t==="Bell"||t==="Pluck"||t==="Bass"||t==="Keys")return{m:2,why:"son frappé, métallique ou grave : Module 2"};
  if(t==="Pad"||t==="Texture"||t==="Lead")return{m:1,why:"nappe ou texture : Module 1"};
  const one=r()<w1/100;return{m:one?1:2,why:"son ambigu : tirage pondéré"};}
function generate2(f,sel,seed){const r=mulberry(seed^0x5bd1e995);const d=decideMode(f,sel,r);const timbre=timbreOf(f);
  const p={generator_module:2,mode:d.mode,why:d.why,timbre,root:f.f0||261.63};
  let parts=f.partials&&f.partials.length?f.partials.slice():[];
  if(f.empty||!parts.length){parts=[];const n=5+Math.floor(r()*5);for(let k=1;k<=n;k++)parts.push({r:+(k*(1+rr(r,0,0.12)*(k-1))).toFixed(4),a:+(1/k+r()*0.3).toFixed(4)})}
  if(!parts.some(q=>Math.abs(q.r-1)<0.03))parts.unshift({r:1,a:0.7});
  parts=parts.filter(q=>q.r>=0.24&&q.r<=24).slice(0,10);p.partials=parts;
  const perc=timbre==="Bell"||timbre==="Pluck"||timbre==="Keys";
  let algo;if(timbre==="Bass")algo="fm";else if(perc||f.inharm>0.2)algo=r()<0.6?"modal":"fm";else algo=r()<0.5?"modal":"fm";
  if(d.mode==="sample"&&r()<0.7)algo="modal";
  p.algo=algo;p.module_tag=algo;
  if(perc||timbre==="Bell"){p.attack=+rr(r,0.001,0.006).toFixed(3);p.sustain=0;p.decay=+(timbre==="Bell"?rr(r,2,5):rr(r,0.5,1.8)).toFixed(2);p.release=+(p.decay*0.7).toFixed(2)}
  else if(timbre==="Bass"){p.attack=+rr(r,0.003,0.02).toFixed(3);p.sustain=+rr(r,0.55,0.85).toFixed(2);p.decay=+rr(r,0.2,0.7).toFixed(2);p.release=+rr(r,0.15,0.5).toFixed(2)}
  else{p.attack=+rr(r,0.02,0.5).toFixed(3);p.sustain=+rr(r,0.5,0.85).toFixed(2);p.decay=+rr(r,0.6,2).toFixed(2);p.release=+rr(r,1,3).toFixed(2)}
  p.detune=+rr(r,5,15).toFixed(1);p.layerMix=+rr(r,0.25,0.5).toFixed(2);
  p.sat=r()<0.5?+rr(r,0.05,0.3).toFixed(2):0;p.vibrato=f.f0&&f.stability>25?+Math.min(30,f.stability*0.5).toFixed(1):0;
  p.morph=0;p.morphRates=[0.1,0.17,0.23];
  p.cutoff=Math.round(Math.min(18000,Math.max(1500,(f.centroid||2000)*rr(r,2.5,5))));
  if(algo==="fm"){const strong=parts.filter(q=>Math.abs(q.r-1)>0.05).sort((a,b)=>b.a-a.a)[0];
    p.modRatio=f.inharm>0.15&&strong?+strong.r.toFixed(3):[0.5,1,2,3,4][Math.floor(r()*5)];
    p.index=+(1+Math.min(1,f.inharm||0)*8+rr(r,0,2.5)).toFixed(2);p.indexSustain=+rr(r,0.1,0.5).toFixed(2);
    p.indexDecay=+(timbre==="Bass"?rr(r,0.08,0.3):rr(r,0.2,1.2)).toFixed(2);p.mod2=r()<0.4?+[1.41,2.5,3.5,7][Math.floor(r()*4)].toFixed(2):0;
    p.sub=timbre==="Bass"?+rr(r,0.3,0.6).toFixed(2):0}
  else{p.modes=parts.map(q=>({r:q.r,a:q.a,t:+(Math.max(0.15,(p.sustain===0?p.decay:rr(r,1.5,4))/(1+q.r*0.25))*rr(r,0.8,1.25)).toFixed(3)}));
    p.exciteLen=+rr(r,0.004,0.03).toFixed(3);p.exciteTone=Math.round(rr(r,1500,9000));p.bow=p.sustain>0?+rr(r,0.25,0.6).toFixed(2):0}
  p.fx={reverb:+rr(r,0.2,0.55).toFixed(2),delay:+rr(r,0.05,0.3).toFixed(2),dist:r()<0.4?+rr(r,0,0.3).toFixed(2):0,stutter:r()<0.12?0.3:0};
  return p;}
function generate(f,sel,seed,modSel,w1){const r=mulberry(seed^0x9e3779b9);const c=chooseModule(f,modSel||"m1",w1===undefined?60:w1,r);
  const p=c.m===2?generate2(f,sel,seed):generate1(f,sel,seed);p.moduleWhy=c.why;return p}

module.exports={analyze,generate,timbreOf,pickWindow};
