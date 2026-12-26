"""shrink.py C_FILE NUMBER...: C_FILE is from tests/chains.py. Prints the shortest version of each chain that translated code and the interpreter still answer differently."""
import re,subprocess,sys,os,tempfile,concurrent.futures as cf
S=tempfile.mkdtemp(); H=os.path.join(os.path.dirname(os.path.abspath(__file__)),'../../build/kit/bin/hao')
src=open(sys.argv[1]).read(); head=src[:src.index('CHAIN(c0')]; tail=src[src.index('int main('):]
def bad(ls,tag):
    if '2:' in ls and ls.index('2:')>0 and 'b.ne 2b' not in ls: return False
    if 'b.ne 2b' in ls and ('2:' not in ls or 'subs x10,x10,#1' not in ls or not any(x.startswith('mov x10') for x in ls)): return False
    if any(x.endswith(' 1f') for x in ls) and '1:' not in ls: return False
    d='%s/%s'%(S,tag); os.makedirs(d,exist_ok=True)
    open(d+'/a.c','w').write(head+'CHAIN(c0, "%s")\nstatic block *const all[] = {c0};\n'%'\\n'.join(ls)+tail)
    if subprocess.run(['clang','-arch','arm64','-O1','-w',d+'/a.c','-o',d+'/a'],capture_output=True).returncode: return False
    def run(e):
        try: r=subprocess.run([H,d+'/a'],capture_output=True,text=True,env=dict(os.environ,**e),timeout=10); return r.stdout or 'rc%d'%r.returncode
        except subprocess.TimeoutExpired: return 'slow'
    return run({})!=run({'HAO_INTERP':'1'})
def go(n):
    m=re.search(r'CHAIN\(c%d, "(.*?)"\)\n'%n,src); ls=m[1].split('\\n')
    if not bad(ls,n): return n,['does not fail alone']
    k=len(ls)//2
    while k:
        i=0
        while i<len(ls):
            t=ls[:i]+ls[i+k:]
            if t and bad(t,n): ls=t
            else: i+=k
        k//=2
    return n,ls
with cf.ThreadPoolExecutor(8) as ex:
    for n,ls in ex.map(go,map(int,sys.argv[2:])): print('c%d: %s'%(n,' ; '.join(ls)))
