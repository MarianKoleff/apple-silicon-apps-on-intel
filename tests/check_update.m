// What Squirrel.Mac does with an unpacked update: is it signed as this app is? Prints the answer.
// With "move WORDS...": renames as other updaters do, one after the other: swap|excl|rename|at|swapat|files|replace FROM TO; the last two
// through macOS's FileManager. Prints the answers.
#import <Foundation/Foundation.h>
#import <Security/Security.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
static int moves(int n, char **w)
{
    for (; n >= 3; n -= 3, w += 3) {
        char dir[1024];
        snprintf(dir, sizeof dir, "%.*s", (int)(strrchr(w[1], '/') - w[1]), w[1]);
        if (!strcmp(w[0], "files") || !strcmp(w[0], "replace")) {
            NSURL *a = [NSURL fileURLWithPath:@(w[1])], *b = [NSURL fileURLWithPath:@(w[2])];
            NSError *e = nil;
            BOOL ok = *w[0] == 'f' ? [NSFileManager.defaultManager moveItemAtURL:a toURL:b error:&e]
                                   : [NSFileManager.defaultManager replaceItemAtURL:b withItemAtURL:a backupItemName:nil options:0 resultingItemURL:NULL error:&e];
            printf("%s %s;", w[0], ok ? "done" : e ? "error" : "no");
            continue;
        }
        errno = 0;
        int d = open(dir, O_RDONLY | O_DIRECTORY);
        int r = !strcmp(w[0], "swap") ? renamex_np(w[1], w[2], RENAME_SWAP) : !strcmp(w[0], "excl") ? renamex_np(w[1], w[2], RENAME_EXCL)
              : !strcmp(w[0], "at") ? renameat(d, strrchr(w[1], '/') + 1, AT_FDCWD, w[2])
              : !strcmp(w[0], "swapat") ? renameatx_np(AT_FDCWD, w[1], AT_FDCWD, w[2], RENAME_SWAP) : rename(w[1], w[2]);
        printf("%s %s;", w[0], r ? strerror(errno) : "done");
    }
    printf("\n");
    return 0;
}
int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "move")) return moves(argc - 2, argv + 2);
    @autoreleasepool {
        SecStaticCodeRef code = NULL;
        SecRequirementRef want = NULL;
        CFErrorRef error = NULL;
        NSURL *u = [NSURL fileURLWithPath:@(argv[1])];
        SecStaticCodeCreateWithPath((__bridge CFURLRef)u, kSecCSDefaultFlags, &code);
        SecRequirementCreateWithString((__bridge CFStringRef)@(argv[2]), kSecCSDefaultFlags, &want);
        int a = SecStaticCodeCheckValidityWithErrors(code, kSecCSDefaultFlags, want, &error);
        printf("answer %d error %s\n", a, error ? "yes" : "no");
        if (argc > 3) printf("short %d\n", (int)SecStaticCodeCheckValidity(code, kSecCSDefaultFlags, want));
    }
    return 0;
}
