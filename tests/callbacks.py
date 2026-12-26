#!/usr/bin/env python3
"""callbacks.py SEED N: an Objective-C program of N methods with arguments of random types, each called by macOS (NSInvocation, a block
through imp_implementationWithBlock too) with random values. It prints what every method was given and what came back: the translated program and the same
one built for Intel must print the same."""
import random, sys
seed, n = int(sys.argv[1]), int(sys.argv[2])
R = random.Random(seed)
T = {'char': '%d', 'unsigned char': '%u', 'short': '%d', 'unsigned short': '%u', 'int': '%d', 'unsigned': '%u', 'long': '%ld', 'unsigned long': '%lu',
     'BOOL': '%d', 'float': '%.9g', 'double': '%.17g', 'id': '%s', 'const void *': '%p'}
P = 'struct P', 'struct Q'
def val(t):
    if t == 'float': return '(float)%r' % R.uniform(-1e6, 1e6)
    if t == 'double': return repr(R.uniform(-1e9, 1e9))
    if t == 'id': return '@"s%d"' % R.randrange(1000)
    if t == 'const void *': return '(const void *)%dul' % (R.randrange(1, 1 << 46) & ~15)
    if t == 'BOOL': return R.choice(['YES', 'NO'])
    if t == 'struct P': return '(struct P){%d, %r}' % (R.randrange(-1 << 31, 1 << 31), R.uniform(-9, 9))
    if t == 'struct Q': return '(struct Q){%r, %r}' % (R.uniform(-9, 9), R.uniform(-9, 9))
    return '(%s)%dl' % (t, R.randrange(-1 << 62, 1 << 62))
def show(t, e):
    if t == 'struct P': return '" %d/%.9g"', '%s.a, %s.b' % (e, e)
    if t == 'struct Q': return '" %.17g/%.17g"', '%s.a, %s.b' % (e, e)
    if t in ('char', 'unsigned char', 'short', 'unsigned short', 'BOOL'): e = '({ volatile %s v = %s; v; })' % (t, e)     # Intel code trusts its caller to have extended it, and NSInvocation does not
    return '" ' + T[t] + '"', '[(id)%s UTF8String]' % e if t == 'id' else e
print('#import <Foundation/Foundation.h>\n#import <objc/runtime.h>\nstruct P { int a; double b; }; struct Q { double a, b; };\n@interface C : NSObject @end\n@implementation C')
calls = []
for k in range(n):
    kinds = list(T) + (list(P) if R.random() < .3 else [])
    ts = [R.choice(kinds) for _ in range(R.choice([0, 1, 2, 3, 4, 4, 5, 6, 8, 10]))]
    r = R.choice(list(T) + ['void'])
    sel = 'm%d' % k + (':' + 'x:' * (len(ts) - 1) if ts else '')
    decl = '- (%s)m%d' % (r, k) + ''.join((':' if i == 0 else ' x:') + '(%s)a%d' % (t, i) for i, t in enumerate(ts))
    f = [show(t, 'a%d' % i) for i, t in enumerate(ts)]
    body = 'printf("m%d" %s "\\n"%s);' % (k, ' '.join(a for a, _ in f), ''.join(', ' + b for _, b in f))
    # what it returns: made of its arguments where one has the type
    same = [i for i, t in enumerate(ts) if t == r]
    ret = '' if r == 'void' else ' return a%d;' % same[0] if same else ' return %s;' % val(r)
    print('%s { %s%s }' % (decl, body, ret))
    c = ['{ NSInvocation *v = [NSInvocation invocationWithMethodSignature:[C instanceMethodSignatureForSelector:@selector(%s)]]; v.selector = @selector(%s);' % (sel, sel)]
    for i, t in enumerate(ts): c.append('__unsafe_unretained %s a%d = %s; [v setArgument:&a%d atIndex:%d];' % (t, i, val(t), i, i + 2) if t == 'id' else '%s a%d = %s; [v setArgument:(void *)&a%d atIndex:%d];' % (t, i, val(t), i, i + 2))
    c.append('[v invokeWithTarget:o];')
    if r != 'void':
        a, b = show(r, 'r')
        c.append('__unsafe_unretained %s r; [v getReturnValue:&r]; printf("  =" %s "\\n", %s);' % (r, a, b) if r == 'id' else '%s r; [v getReturnValue:(void *)&r]; printf("  =" %s "\\n", %s);' % (r, a, b))
    # the same through a block made a method
    bt = ''.join(', %s b%d' % (t, i) for i, t in enumerate(ts))
    f = [show(t, 'b%d' % i) for i, t in enumerate(ts)]
    ret = '' if r == 'void' else ' return b%d;' % same[0] if same else ' return (%s)0;' % r
    c.append('IMP p = imp_implementationWithBlock(^%s (id me%s) { printf("  b" %s "\\n"%s);%s }); class_replaceMethod(k, @selector(%s), p, method_getTypeEncoding(class_getInstanceMethod([C class], @selector(%s)))); [v invokeWithTarget:bo]; }'
             % (r, bt, ' '.join(a for a, _ in f), ''.join(', ' + b for _, b in f), ret, sel, sel))
    calls.append(' '.join(c))
print('@end')
for k, c in enumerate(calls): print('static void c%d(id o, id bo, Class k) %s' % (k, c))
print('int main(void) { @autoreleasepool { id o = [C new]; Class k = objc_allocateClassPair([C class], "B", 0); objc_registerClassPair(k); id bo = [k new]; for (int i = 0; i < 2; i++) {')
print(' '.join('c%d(o, bo, k);' % k for k in range(n)), '} } printf("callbacks: %d methods, done\\n"); return 0; }' % n)
