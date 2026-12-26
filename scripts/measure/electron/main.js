// Started by compare.py: the times of an Electron app's main process, a window and a page. PACKAGES (electron_bench.py --packages) are loaded first.
const t0=process.hrtime.bigint(); const {app,BrowserWindow}=require('electron'); const path=require('path'),fs=require('fs');
const ms=()=>Number(process.hrtime.bigint()-t0)/1e6; const out=process.env.BENCH_OUT; const r={started:Date.now()}; const born=process.getCreationTime?process.getCreationTime():0; r.main_js=Math.round(Date.now()-born);
app.setPath('userData',process.env.BENCH_HOME); app.commandLine.appendSwitch('use-mock-keychain'); app.dock&&app.dock.hide();
const say=()=>fs.writeFileSync(out,JSON.stringify(r)+'\n');
let a=ms(); for(const m of JSON.parse(fs.readFileSync(path.join(__dirname,'packages.json')))){try{require(m)}catch(e){r.err=(r.err||'')+m+': '+String(e.message).slice(0,60)+'; '}} r.require=Math.round(ms()-a); r.modules=Object.keys(require.cache).length; say();
app.whenReady().then(async()=>{ r.ready=Math.round(Date.now()-born); a=ms(); const w=new BrowserWindow({show:false,width:1200,height:800,webPreferences:{backgroundThrottling:false}}); await w.loadFile(path.join(__dirname,'page.html')); r.window=Math.round(ms()-a); r.up=Math.round(Date.now()-born); say();
 await new Promise(s=>setTimeout(s,+(process.env.SETTLE||1)*1000)); const js=fs.readFileSync(process.env.BENCH_JS,'utf8');
 for(let k=0;k<+(process.env.RUNS||1);k++){ a=ms(); let v=await w.webContents.executeJavaScript(js); r['page'+k]=typeof v==='string'?JSON.parse(v):v; r['page_ms'+k]=Math.round(ms()-a);
  a=ms(); const w2=new BrowserWindow({show:false}); await w2.loadFile(path.join(__dirname,'page.html')); r['window'+k]=Math.round(ms()-a); w2.destroy(); say(); }
 const m=await app.getAppMetrics(); r.mem=Math.round(m.reduce((s,x)=>s+x.memory.workingSetSize,0)/1024); r.done=1; say(); if(process.env.STAY)return; app.quit(); });
app.on('window-all-closed',()=>{});
