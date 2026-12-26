// Public C functions that take or give a structure, which Apple silicon and Intel pass in different ways, and that no
// program of macOS itself calls (scripts/signatures.py). Without their signature the result went to a wrong address.
#import <Foundation/Foundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreText/CoreText.h>
#import <SceneKit/SceneKit.h>
#include <malloc/malloc.h>
int main(void) {
    @autoreleasepool {
        void *p = malloc(100000); struct mstats m = mstats(); free(p);
        int ok = m.bytes_total > 100000 && m.bytes_used >= 100000 && m.bytes_used <= m.bytes_total && m.chunks_used > 0;
        if (!ok) printf("mstats %zu %zu\n", m.bytes_total, m.bytes_used);
        CMTime t = CMTimeMakeWithEpoch(7, 25, 3); int o2 = t.value == 7 && t.timescale == 25 && t.epoch == 3;
        CMTimeRange a = CMTimeRangeMake(CMTimeMake(0, 1), CMTimeMake(10, 1)), b = CMTimeRangeMake(CMTimeMake(2, 1), CMTimeMake(3, 1));
        int o3 = CMTimeRangeContainsTimeRange(a, b) && !CMTimeRangeContainsTimeRange(b, a);
        CMTime f = CMTimeFoldIntoRange(CMTimeMake(12, 1), a); int o4 = CMTimeGetSeconds(f) == 2;
        CTFontRef font = CTFontCreateWithName(CFSTR("Helvetica"), 20, &(CGAffineTransform){1, 0, 0.25, 1, 3, 4});
        CGAffineTransform x = CTFontGetMatrix(font); int o5 = x.a == 1 && x.c == 0.25 && x.d == 1 && x.tx == 0;   // a font drops the shift
        SCNMatrix4 s = SCNMatrix4Scale(SCNMatrix4MakeTranslation(1, 2, 3), 2, 2, 2), i = SCNMatrix4Mult(s, SCNMatrix4Invert(s));
        int o6 = s.m11 == 2 && s.m43 == 3 && SCNMatrix4EqualToMatrix4(i, SCNMatrix4Identity) && !SCNMatrix4IsIdentity(s);
        printf("struct results %s %d%d%d%d%d%d\n", ok && o2 && o3 && o4 && o5 && o6 ? "ok" : "WRONG", ok, o2, o3, o4, o5, o6);
    }
}
