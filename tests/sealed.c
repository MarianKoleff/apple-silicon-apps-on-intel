/* sealed APP: does macOS accept the app's signature with all its files (the check behind permissions for helpers)? */
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    CFURLRef u = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)argv[1], (CFIndex)strlen(argv[1]), true);
    SecStaticCodeRef code = NULL;
    OSStatus r = SecStaticCodeCreateWithPath(u, kSecCSDefaultFlags, &code);
    if (r == errSecSuccess) r = SecStaticCodeCheckValidity(code, kSecCSDefaultFlags, NULL);
    if (r == errSecSuccess) puts("valid"); else printf("not valid: %d\n", (int)r);
    return r != errSecSuccess;
}
