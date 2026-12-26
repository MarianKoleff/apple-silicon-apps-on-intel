(async()=>{
const out={};const now=()=>performance.now();
const run=(n,f)=>{const t=now();f();out[n]=Math.round(now()-t)};
const runA=async(n,f)=>{const t=now();await f();out[n]=Math.round(now()-t)};
let sink=0;
run('int',()=>{let a=1;for(let i=0;i<2e7;i++){a=(a*31+i)|0;a^=a>>>7}sink+=a});
run('float',()=>{const n=8,p=new Float64Array(n*6);for(let i=0;i<n*6;i++)p[i]=(i*7919%101)/50-1;for(let s=0;s<25000;s++){for(let i=0;i<n;i++)for(let j=0;j<n;j++)if(i!=j){const dx=p[i*6]-p[j*6],dy=p[i*6+1]-p[j*6+1],dz=p[i*6+2]-p[j*6+2];const d=dx*dx+dy*dy+dz*dz+.01,m=1e-3/(d*Math.sqrt(d));p[i*6+3]-=dx*m;p[i*6+4]-=dy*m;p[i*6+5]-=dz*m}for(let i=0;i<n;i++)for(let k=0;k<3;k++)p[i*6+k]+=p[i*6+3+k]*.01}sink+=p[0]});
run('objects',()=>{class N{constructor(k){this.k=k;this.l=null;this.r=null;this.v={a:k,b:[k,k+1]}}}let root=null,x=12345;for(let i=0;i<150000;i++){x=(x*1103515245+12345)&0x7fffffff;const n=new N(x);if(!root){root=n;continue}let c=root;for(;;){if(x<c.k){if(!c.l){c.l=n;break}c=c.l}else{if(!c.r){c.r=n;break}c=c.r}}}const st=[root];while(st.length){const c=st.pop();sink+=c.v.b.length;if(c.l)st.push(c.l);if(c.r)st.push(c.r)}});
run('calls',()=>{class A{f(x){return x+1}}class B extends A{f(x){return super.f(x)*2}}class C extends A{f(x){return x-3}}const o=[new A,new B,new C,new B];let s=0;for(let i=0;i<5e6;i++)s=(s+o[i&3].f(i))|0;const fib=n=>n<2?n:fib(n-1)+fib(n-2);sink+=s+fib(31)});
run('strings',()=>{let s='';for(let i=0;i<60000;i++)s+='item '+i+', ';const w=s.split(', ');const m=new Map;for(const e of w)m.set(e,(m.get(e)||0)+1);sink+=s.replace(/item (\d+)/g,(a,b)=>b*2).length+m.size+w.sort().length;for(let i=0;i<30;i++)sink+=(s.match(/m \d*7,/g)||[]).length});
run('json',()=>{const d=[];for(let i=0;i<20000;i++)d.push({id:i,name:'name '+i,tags:['a','b',''+i],n:{x:i/3,y:null,z:true}});for(let i=0;i<4;i++)sink+=JSON.parse(JSON.stringify(d)).length});
run('cold',()=>{for(let i=0;i<1500;i++){const f=new Function('a','b',`const o={x${i}:a,y:b};function g(q){return q.map(e=>e*${i}).filter(e=>e%3).reduce((s,e)=>s+e,0)}let r=0;for(const k in o)r+=o[k];if(r>${i})r-=1;else r+=2;try{r+=g([a,b,${i}])}catch(e){r=0}return r+String(a).length`);sink+=f(i,2);sink+=f(1,i)}});
run('dom',()=>{const c=document.createElement('div');document.body.append(c);for(let k=0;k<1;k++){let h='';for(let i=0;i<2500;i++)h+=`<div class="r c${i%7}"><span style="padding:2px">Row ${i}</span><b>bold ${i}</b><a href="#${i}">link text</a></div>`;c.innerHTML=h;sink+=c.offsetHeight;for(const e of c.querySelectorAll('.c3 > b'))e.textContent='x'+e.offsetTop;c.style.width=(300+k*100)+'px';sink+=c.offsetHeight}c.remove()});
run('canvas',()=>{const c=document.createElement('canvas');c.width=c.height=600;const x=c.getContext('2d',{willReadFrequently:true});for(let i=0;i<4000;i++){x.fillStyle=`rgba(${i%255},${i*3%255},90,.5)`;x.beginPath();x.arc(i*37%600,i*91%600,20,0,7);x.fill();if(i%10==0)x.fillText('hello '+i,i*13%500,i*7%600)}sink+=x.getImageData(0,0,600,600).data[77]});
await runA('timers',async()=>{for(let i=0;i<3000;i++)await new Promise(r=>{const m=new MessageChannel;m.port1.onmessage=()=>{m.port1.close();r()};m.port2.postMessage(i)})});
await runA('crypto',async()=>{const b=new Uint8Array(3e7);sink+=(await crypto.subtle.digest('SHA-256',b)).byteLength});
return JSON.stringify(out)})()
