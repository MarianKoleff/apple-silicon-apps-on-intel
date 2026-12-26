(async()=>{const T0=performance.now();let errs=[],n=0;const chk=(a,b,w)=>{if(a!==b&&errs.length<5)errs.push(w+": "+a+" != "+b)};
while(performance.now()-T0<45000){n++;
 const k=n%97+3; const f=new Function('n','let s=0;for(let i=0;i<n;i++){s=(s+(i%'+k+')*'+k+')|0}return s'); let w=0;for(let i=0;i<20000;i++)w=(w+(i%k)*k)|0; for(let r=0;r<8;r++)chk(f(20000),w,'loop'+k);
 class A{constructor(v){this.v=v}get(){return this.v+k}} class B extends A{get(){return super.get()*2}} let z=0;for(let i=0;i<5000;i++)z+=(i&1?new A(i):new B(i)).get(); let y=0;for(let i=0;i<5000;i++)y+=i&1?i+k:(i+k)*2; chk(z,y,'class');
 const o={};for(let i=0;i<2000;i++)o['p'+(i*k)%1009]=i; chk(JSON.stringify(JSON.parse(JSON.stringify(o))),JSON.stringify(o),'json');
 const s=Array.from({length:3000},(_,i)=>(i*7919+k)%3001).sort((a,b)=>a-b);for(let i=1;i<s.length;i++)if(s[i-1]>s[i]){errs.push('sort');break}
 chk('a1b22c333'.replace(/[0-9]+/g,m=>'<'+m.length+'>'),'a<1>b<2>c<3>','regex'); let t=0;try{(function r(d){if(d>50)throw new Error('x'+k);r(d+1)})(0)}catch(e){t=e.message}chk(t,'x'+k,'throw');
 const g=function*(){for(let i=0;i<50;i++)yield i*k};let q=0;for(const v of g())q+=v;chk(q,1225*k,'gen'); chk(BigInt(k)**20n%1000007n,BigInt([...Array(20)].reduce(a=>a*k%1000007,1)),'bigint'); const d=new Float64Array(500).map((_,i)=>Math.sqrt(i)*k);let e=0;for(const v of d)e+=v*v;chk(Math.round(e),Math.round(124750*k*k),'float');
 await new Promise(r=>setTimeout(r,0));}
return JSON.stringify({rounds:n,errors:errs})})()
