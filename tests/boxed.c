/* A sandboxed app: may it write the first file, and not the second? Usage: boxed ALLOWED ELSEWHERE */
#include <CoreFoundation/CoreFoundation.h>
#include <fcntl.h>
#include <stdio.h>
int main(int c, char **v)
{
    if (c < 3 || !CFBundleGetMainBundle()) return 2;
    int a = open(v[1], O_CREAT | O_WRONLY, 0600), b = open(v[2], O_CREAT | O_WRONLY, 0600);
    printf("allowed %s, elsewhere %s\n", a >= 0 ? "ok" : "refused", b >= 0 ? "ok" : "refused");
    return 0;
}
