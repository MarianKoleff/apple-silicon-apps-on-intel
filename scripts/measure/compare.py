"""compare.py [-n ROUNDS] [-b PAGE_TEST.js] KIND COPY.app LIBHAO... [-- ARGUMENTS]: several versions of the translator in the same copy of a converted app, in turn; medians.
  browser   a Chromium browser, without a window (browser.py)
  electron  an app made by electron_bench.py
  PROGRAM   any other word: a program inside COPY.app/Contents (such as MacOS/ffmpeg), started with ARGUMENTS; also says if what it prints differs. %O in them: a new file to write
COPY must be a copy (cp -Rc APP COPY): its translator is replaced. Each version runs once first, to learn its lists of blocks. The copy's home folder is a temporary one."""
import collections,hashlib,json,os,resource,shutil,statistics,subprocess,sys,tempfile,time
here=os.path.dirname(os.path.abspath(__file__)); a=sys.argv[1:]; n,bench,args=3,here+'/page_test.js',[]
if '--' in a: k=a.index('--'); args=a[k+1:]; a=a[:k]
while a and a[0] in('-n','-b'):
    if a[0]=='-n': n=int(a[1])
    else: bench=os.path.abspath(a[1])
    a=a[2:]
if len(a)<3: sys.exit(__doc__)
kind,app,libs=a[0],os.path.abspath(a[1]),a[2:]
if app.startswith('/Applications/') or not os.path.isdir(app+'/Contents/MacOS/HaoRuntime'): sys.exit('needs a copy of a converted app, not in /Applications: '+app)
home=tempfile.mkdtemp(); support=home+'/Library/Application Support/Intel-Hao-Xcode27'; os.makedirs(support); lib=app+'/Contents/MacOS/HaoRuntime/libhao.dylib'
env={'HOME':home,'CFFIXED_USER_HOME':home,'PATH':'/usr/bin:/bin','TMPDIR':os.environ['TMPDIR'],'USER':os.environ['USER']}; says={}
exe=app+'/Contents/MacOS/'+subprocess.check_output(['plutil','-extract','CFBundleExecutable','raw',app+'/Contents/Info.plist'],text=True).strip()
def one(l):
    if kind=='browser':
        return json.loads(subprocess.run([sys.executable,here+'/browser.py',exe,'3'],env=dict(os.environ,BENCH=bench,AH=support+'/ahead'),capture_output=True,text=True,timeout=300).stdout)
    if kind=='electron':
        out=home+'/out.json'; ud=home+'/ud'; shutil.rmtree(ud,ignore_errors=True); os.makedirs(ud)
        if os.path.exists(out): os.unlink(out)
        subprocess.run([exe],env=dict(env,BENCH_OUT=out,BENCH_HOME=ud,BENCH_JS=bench),capture_output=True,timeout=180); r=json.load(open(out)); r.update(r.pop('page0',{}))
        return {k:v for k,v in r.items() if isinstance(v,(int,float)) and k not in('started','done','modules')}
    out=home+'/written'; t=time.time(); u=resource.getrusage(resource.RUSAGE_CHILDREN).ru_utime
    if os.path.exists(out): os.unlink(out)
    r=subprocess.run([app+'/Contents/'+kind]+[x.replace('%O',out) for x in args],env=env,stdin=subprocess.DEVNULL,capture_output=True,timeout=300)
    says.setdefault(l,set()).add(hashlib.sha256(r.stdout+(open(out,'rb').read() if os.path.exists(out) else b'')+str(r.returncode).encode()).hexdigest()[:12])
    return {'ms':(time.time()-t)*1000,'user ms':(resource.getrusage(resource.RUSAGE_CHILDREN).ru_utime-u)*1000}
rows=collections.defaultdict(lambda:collections.defaultdict(list))
try:
    for r in range(n+1):
        for l in libs:
            shutil.copy(l,lib+'.new'); os.replace(lib+'.new',lib); shutil.rmtree(support+'/ahead',ignore_errors=True)
            if os.path.isdir(home+'/'+os.path.basename(l)): os.rename(home+'/'+os.path.basename(l),support+'/ahead')
            got=one(l)
            if os.path.isdir(support+'/ahead'): os.rename(support+'/ahead',home+'/'+os.path.basename(l))
            for k,v in got.items():
                if r: rows[k][l].append(v)
finally: shutil.rmtree(home,ignore_errors=True)
print('%-10s'%''+''.join('%14s'%os.path.basename(l).replace('.dylib','')[:13] for l in libs))
for k in rows: print('%-10s'%k+''.join('%14.0f'%statistics.median(rows[k][l]) for l in libs)+('' if len(libs)<2 or not statistics.median(rows[k][libs[0]]) else '%8.0f %%'%(100*statistics.median(rows[k][libs[-1]])/statistics.median(rows[k][libs[0]]))))
if says: print('the same answers' if len(set().union(*says.values()))==1 else 'DIFFERENT ANSWERS %s'%says)
