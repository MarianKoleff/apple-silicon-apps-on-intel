"""electron_bench.py [--packages A,B,...] CONVERTED_ELECTRON_APP NEW.app: an Electron app for measuring, made from a converted one: its Electron, our page and main
program, a name and identity of its own, no window. --packages: packages of the app that the main process loads, for the time that takes. The app itself is not changed."""
import json,struct,hashlib,os,sys,subprocess,plistlib,shutil
here=os.path.dirname(os.path.abspath(__file__)); a=sys.argv[1:]; packages=[]
if a and a[0]=='--packages': packages=a[1].split(','); a=a[2:]
if len(a)!=2 or os.path.exists(a[1]): sys.exit(__doc__)
src,dst=a[0].rstrip('/'),a[1].rstrip('/')
f=open(src+'/Contents/Resources/app.asar','rb'); a=struct.unpack('<4I',f.read(16)); h=json.loads(f.read(a[3])); base=8+a[1]
keep=h['files'].get('node_modules',{'files':{}})['files'] if packages else {}   # with all they may need
blob=bytearray(); root={'files':{}}; B=4<<20
def put(d,name,data,x=False):
    d['files'][name]={'size':len(data),'offset':str(len(blob)),'integrity':{'algorithm':'SHA256','hash':hashlib.sha256(data).hexdigest(),'blockSize':B,'blocks':[hashlib.sha256(data[i:i+B]).hexdigest() for i in range(0,max(1,len(data)),B)]}}
    blob.extend(data)
def walk(s,d):
    for k,v in s['files'].items():
        if 'files' in v: d['files'][k]={'files':{}}; walk(v,d['files'][k])
        elif v.get('unpacked') or 'link' in v or k.endswith('.map') or k.endswith('.d.ts'): continue
        else: f.seek(base+int(v['offset'])); put(d,k,f.read(v['size']))
root['files']['node_modules']={'files':{}}; walk({'files':keep},root['files']['node_modules'])
for n in ('main.js','page.html','package.json'): put(root,n,open(here+'/electron/'+n,'rb').read())
put(root,'packages.json',json.dumps(packages).encode())
j=json.dumps(root,separators=(',',':')).encode(); pad=(4-len(j)%4)%4
hdr=struct.pack('<4I',4,len(j)+pad+8,len(j)+pad+4,len(j))+j+b'\0'*pad
if not os.path.exists(dst):
    subprocess.check_call(['/bin/cp','-Rc',src,dst]); r=dst+'/Contents/Resources/'
    for n in os.listdir(r):
        if n=='default_app.asar': continue
        (shutil.rmtree if os.path.isdir(r+n) and not os.path.islink(r+n) else os.unlink)(r+n)
open(dst+'/Contents/Resources/app.asar','wb').write(hdr+blob)
p=dst+'/Contents/Info.plist'; i=plistlib.load(open(p,'rb'))
for k in('CFBundleURLTypes','CFBundleDocumentTypes','UTExportedTypeDeclarations','UTImportedTypeDeclarations','CFBundleIconFile'): i.pop(k,None)
i['CFBundleIdentifier']='local.hao.bench'; i['CFBundleDisplayName']='Bench'; i['LSUIElement']=True; i['ElectronAsarIntegrity']={'Resources/app.asar':{'algorithm':'SHA256','hash':hashlib.sha256(j).hexdigest()}}
plistlib.dump(i,open(p,'wb')); print(len(root['files']['node_modules']['files']),'packages',len(blob)>>20,'MB')
