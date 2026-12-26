/* pictures.js: what a browser engine draws, scales, blurs, packs, unpacks and mixes, as checksums: the vector code of its graphics and sound
 * libraries. Two versions of the translator (or a native engine of the same version) must give the same list. For cdp_eval.py. */
(async()=>{const out={},sum=d=>{let h=2166136261;const b=new Uint8Array(d.buffer||d,d.byteOffset||0,d.byteLength);for(let i=0;i<b.length;i++)h=Math.imul(h^b[i],16777619);return (h>>>0).toString(16)};
const mk=(w,h,o)=>{const c=new OffscreenCanvas(w,h);return [c,c.getContext('2d',Object.assign({willReadFrequently:true},o))]},px=(x,c)=>sum(x.getImageData(0,0,c.width,c.height).data);
let s=12345;const rnd=()=>(s=Math.imul(s,1103515245)+12345>>>0)/4294967296;
const [n,nx]=mk(640,360);const im=nx.createImageData(640,360);for(let i=0;i<im.data.length;i+=4){const p=i/4,x=p%640,y=p/640|0;im.data[i]=(x*y>>4)^(rnd()*32);im.data[i+1]=x>>1;im.data[i+2]=y;im.data[i+3]=x<320?255:128+(y&127)}nx.putImageData(im,0,0);out.noise=px(nx,n);
for(const [name,f] of Object.entries({
 gradients:x=>{for(let k=0;k<12;k++){const g=k&1?x.createLinearGradient(k*20,0,400,300):x.createRadialGradient(100+k*20,150,5,200,150,200);for(let j=0;j<5;j++)g.addColorStop(j/4,`rgba(${rnd()*255|0},${rnd()*255|0},${rnd()*255|0},${.3+rnd()*.7})`);x.fillStyle=g;x.fillRect(k*10,k*7,400,280)}},
 modes:x=>{for(const m of ['multiply','screen','overlay','darken','color-dodge','color-burn','hard-light','soft-light','difference','exclusion','hue','saturation','color','luminosity','xor','lighter','source-in','destination-over']){x.globalCompositeOperation=m;x.globalAlpha=.4+rnd()*.6;x.fillStyle=`hsl(${rnd()*360},80%,50%)`;x.fillRect(rnd()*100,rnd()*100,350,250);x.drawImage(n,rnd()*50,0,480,300)}},
 paths:x=>{for(let k=0;k<60;k++){x.beginPath();x.moveTo(rnd()*480,rnd()*300);for(let j=0;j<5;j++)x.bezierCurveTo(rnd()*480,rnd()*300,rnd()*480,rnd()*300,rnd()*480,rnd()*300);x.strokeStyle=x.fillStyle=`rgba(${rnd()*255|0},${rnd()*255|0},${rnd()*255|0},.5)`;x.lineWidth=rnd()*9;k&1?x.stroke():x.fill()}},
 text:x=>{for(let k=0;k<20;k++){x.font=`${8+k*2}px ${k&1?'Helvetica':'Georgia'}`;x.fillStyle=`rgb(${k*12},40,90)`;x.save();x.rotate(k*.02);x.fillText('Příliš žluťoučký kůň Quick 0123 '+k,10,20+k*14);x.restore()}},
 filters:x=>{for(const f of ['blur(3px)','blur(11px)','contrast(1.7)','hue-rotate(70deg)','saturate(2)','sepia(.6)','drop-shadow(4px 6px 5px red)','brightness(.6) invert(.3)']){x.filter=f;x.drawImage(n,rnd()*200,rnd()*100,240,160)}},
 scaling:x=>{for(const q of ['low','medium','high'])for(const k of [.21,.5,.77,1.3,2.6]){x.imageSmoothingQuality=q;x.drawImage(n,rnd()*100,rnd()*100,640*k,360*k)}},
 turned:x=>{for(let k=0;k<9;k++){x.setTransform(1+rnd(),rnd()-.5,rnd()-.5,1+rnd(),k*20,k*10);x.drawImage(n,0,0,200,120)}}}))
 for(const [t,o] of [['',{}],[' p3',{colorSpace:'display-p3'}],[' float',{colorType:'float16'}]]){const [c,x]=mk(480,300,o);s=99;f(x);out[name+t]=px(x,c)}
for(const [t,q] of [['image/png'],['image/jpeg',.8],['image/jpeg',.35],['image/webp',.7],['image/webp',1]]){const b=await n.convertToBlob({type:t,quality:q}),a=await b.arrayBuffer();out[t+' '+q]=sum(a);const p=await createImageBitmap(b),[c,x]=mk(640,360);x.drawImage(p,0,0);out[t+' '+q+' back']=px(x,c);
 const r=await createImageBitmap(b,{resizeWidth:211,resizeHeight:123,resizeQuality:'high'}),[c2,x2]=mk(211,123);x2.drawImage(r,0,0);out[t+' '+q+' small']=px(x2,c2)}
/* one tone at a time: several are added up in an order that changes from run to run */
for(let k=0;k<6;k++){const A=new OfflineAudioContext(2,22050,44100),g=A.createGain(),d=A.createDynamicsCompressor(),v=A.createConvolver(),ir=A.createBuffer(2,8000,44100);for(let c=0;c<2;c++){const a=ir.getChannelData(c);for(let i=0;i<8000;i++)a[i]=(rnd()*2-1)*Math.exp(-i/1500)}v.buffer=ir;
const o=A.createOscillator(),b=A.createBiquadFilter(),p=A.createStereoPanner();o.type=['sine','square','sawtooth','triangle'][k&3];o.frequency.value=110*(k+1);b.type=['lowpass','highpass','bandpass','peaking','notch','allpass'][k];b.frequency.value=300*(k+1);p.pan.value=k/3-.9;o.connect(b).connect(p).connect(g);o.start(k*.05);g.gain.value=.3;g.connect(d).connect(v).connect(A.destination);const B=await A.startRendering();
out['sound '+k]=sum(B.getChannelData(0))+' '+sum(B.getChannelData(1))}
const w=await crypto.subtle.digest('SHA-512',new Uint8Array(1e6).map((_,i)=>i*7));out.sha512=sum(w);
out.gzip=await (async()=>{const z=new Blob([im.data]).stream().pipeThrough(new CompressionStream('gzip')),a=await new Response(z).arrayBuffer(),u=await new Response(new Blob([a]).stream().pipeThrough(new DecompressionStream('gzip'))).arrayBuffer();return sum(a)+(sum(u)===sum(im.data)?' whole':' BROKEN')})();
return JSON.stringify(out)})()
