import sys
PORT=sys.argv[1]; EXPR=sys.argv[2]
import json,sys,socket,os,base64,struct,urllib.request
t=[x for x in json.load(urllib.request.urlopen("http://127.0.0.1:"+PORT+"/json",timeout=10)) if x["type"]=="page" and x["url"].startswith(sys.argv[3] if len(sys.argv)>3 else "")][0]
path=t["webSocketDebuggerUrl"].split(PORT,1)[1]
s=socket.create_connection(("127.0.0.1",int(PORT)),timeout=90)
s.sendall(("GET %s HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\n\r\n"%(path,base64.b64encode(os.urandom(16)).decode())).encode())
f=s.makefile("rb")
while f.readline().strip(): pass
def send(o):
    d=json.dumps(o).encode(); m=os.urandom(4); n=len(d)
    h=b"\x81"+(bytes([0x80|n]) if n<126 else bytes([0xfe])+struct.pack(">H",n))
    s.sendall(h+m+bytes(b^m[i%4] for i,b in enumerate(d)))
def recv():
    out=b""
    while True:
        a,b=f.read(2); n=b&127
        if n==126: n=struct.unpack(">H",f.read(2))[0]
        elif n==127: n=struct.unpack(">Q",f.read(8))[0]
        out+=f.read(n)
        if a&0x80: return json.loads(out)
def call(i,m,p={}):
    send({"id":i,"method":m,"params":p})
    while True:
        r=recv()
        if r.get("id")==i: return r
r=call(1,"Runtime.evaluate",{"expression":EXPR,"returnByValue":True,"awaitPromise":True})
x=r.get("result",{}); print(x.get("result",{}).get("value", json.dumps(x)[:600]))
if len(sys.argv)>3:
    r=call(2,"Page.captureScreenshot",{"format":"png"})
    if "result" in r: open(sys.argv[3],"wb").write(base64.b64decode(r["result"]["data"])); print("shot saved")
