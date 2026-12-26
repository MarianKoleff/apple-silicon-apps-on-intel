"""browser.py PROGRAM RUNS: starts a converted Chromium browser (a COPY of the app, its program in Contents/MacOS) without a window and in a home folder of its own,
opens a page RUNS times and runs BENCH (default page_test.js) in it. Prints the medians in ms; "up" is the start, "tab" a new tab, "CPU" seconds of processor time.
RAW=1: each run's own answer instead. ARGS: more switches for the browser. AH: folder that keeps the ahead lists between starts. SETTLE: seconds to wait after the start."""
import sys,json,socket,os,base64,struct,urllib.request,subprocess,time,threading,http.server,shutil,statistics,signal,tempfile
binary,runs=sys.argv[1],int(sys.argv[2]); here=os.path.dirname(os.path.abspath(__file__)); js=open(os.environ.get("BENCH",here+"/page_test.js")).read()
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(s): s.send_response(200); s.send_header("Content-Type","text/html"); s.end_headers(); s.wfile.write(b"<!doctype html><title>bench</title><body>")
    def log_message(*a): pass
srv=http.server.ThreadingHTTPServer(("127.0.0.1",0),H); threading.Thread(target=srv.serve_forever,daemon=True).start(); web="http://127.0.0.1:%d/"%srv.server_port
q=socket.socket(); q.bind(("127.0.0.1",0)); port=q.getsockname()[1]; q.close()
home=tempfile.mkdtemp(); env={"HOME":home,"CFFIXED_USER_HOME":home,"PATH":"/usr/bin:/bin","TMPDIR":os.environ["TMPDIR"],"USER":os.environ["USER"]}
for k,v in os.environ.items():
    if k.startswith("HAO_"): env[k]=v
ah=os.environ.get("AH")
if ah:
    os.makedirs(ah,exist_ok=True); d=home+"/Library/Application Support/Intel-Hao-Xcode27"; os.makedirs(d); os.symlink(ah,d+"/ahead")
t0=time.time()
p=subprocess.Popen([binary,"--headless=new","--use-mock-keychain","--no-first-run","--disable-background-networking","--user-data-dir="+home+"/p","--remote-debugging-port=%d"%port,*os.environ.get("ARGS","").split(),"about:blank"],env=env,stdout=subprocess.DEVNULL,stderr=open(os.environ.get("ERR",os.devnull),"w"),start_new_session=True)
def get(path,m="GET"): return json.load(urllib.request.urlopen(urllib.request.Request("http://127.0.0.1:%d%s"%(port,path),method=m),timeout=20))
class Tab:
    def __init__(s,url):
        s.s=socket.create_connection(("127.0.0.1",port),timeout=150); path=url.split(str(port),1)[1]
        s.s.sendall(("GET %s HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\n\r\n"%(path,base64.b64encode(os.urandom(16)).decode())).encode()); s.f=s.s.makefile("rb"); s.i=0
        while s.f.readline().strip(): pass
    def call(s,m,pr={}):
        s.i+=1; d=json.dumps({"id":s.i,"method":m,"params":pr}).encode(); n=len(d); k=os.urandom(4)
        s.s.sendall(b"\x81"+(bytes([0x80|n]) if n<126 else bytes([0xfe])+struct.pack(">H",n) if n<65536 else bytes([0xff])+struct.pack(">Q",n))+k+bytes(b^k[i%4] for i,b in enumerate(d)))
        while True:
            out=b""
            while True:
                a,b=s.f.read(2); n=b&127
                if n==126: n=struct.unpack(">H",s.f.read(2))[0]
                elif n==127: n=struct.unpack(">Q",s.f.read(8))[0]
                out+=s.f.read(n)
                if a&0x80: break
            r=json.loads(out)
            if r.get("id")==s.i: return r
    def ev(s,e):
        r=s.call("Runtime.evaluate",{"expression":e,"returnByValue":True,"awaitPromise":True})["result"]
        if "value" not in r.get("result",{}): raise SystemExit("failed: "+json.dumps(r)[:500])
        return r["result"]["value"]
def cpu():
    o=subprocess.run(["ps","-Ao","time=,comm="],capture_output=True,text=True).stdout; s=0
    for l in o.splitlines():
        a=l.split(None,1)
        if len(a)==2 and binary.split("/Contents")[0] in a[1]:
            v=0
            for x in a[0].replace("-",":").split(":"): v=v*60+float(x)
            s+=v
    return round(s,1)
try:
    while True:
        try: get("/json/version"); break
        except OSError:
            if p.poll() is not None: raise SystemExit("ended at start %s"%p.returncode)
            time.sleep(.05)
            if time.time()-t0>90: raise SystemExit("no start")
    up=time.time()-t0; time.sleep(float(os.environ.get("SETTLE","2"))); res=[]
    c0=cpu()
    for i in range(runs):
        for attempt in range(8):
            t=time.time(); print("open",i,int(time.clock_gettime(time.CLOCK_UPTIME_RAW)*1000),file=sys.stderr)
            try:
                tab=get("/json/new?"+web,"PUT"); w=Tab(tab["webSocketDebuggerUrl"])
                while w.ev("document.title")!="bench": time.sleep(.02)
                break
            except (ValueError,OSError,KeyError,IndexError) as e:
                print("retry",i,round(time.time()-t0,1),repr(e)[:60],[x["type"]+" "+x["url"][:40] for x in get("/json/list")],file=sys.stderr); time.sleep(1)
        opened=int((time.time()-t)*1000)
        r=json.loads(w.ev(js)); r["tab"]=opened; r["CPU"]=cpu(); res.append(r); print("tab",i,opened,"until",int(time.clock_gettime(time.CLOCK_UPTIME_RAW)*1000)-0,file=sys.stderr);
        if i<runs-1: get("/json/list"); w.call("Page.close")
        time.sleep(float(os.environ.get("PAUSE","0")))
    if os.environ.get("RAW"): print(json.dumps([{k:v for k,v in x.items() if k not in ("tab","CPU")} for x in res])); raise SystemExit(0)
    m={k:round(statistics.median(x[k] for x in res),2) for k in res[0]}; m["up"]=int(up*1000); m["tabcpu"]=round((cpu()-c0)/runs,2)
    print(json.dumps(m))
finally:
    try: os.killpg(p.pid,signal.SIGTERM)
    except OSError: pass
    try: p.wait(8)
    except Exception:
        try: os.killpg(p.pid,signal.SIGKILL)
        except OSError: pass
    time.sleep(.5); shutil.rmtree(home,ignore_errors=True)
