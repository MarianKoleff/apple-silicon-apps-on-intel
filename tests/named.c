/* named APP: how macOS names the app when it asks the user for a permission. It must be the Intel part's signature alone:
 * with a maker's ARM part beside it there is no name at all, and macOS refuses without asking (converter/seal.py). */
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    CFURLRef u = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)argv[1], (CFIndex)strlen(argv[1]), true);
    SecStaticCodeRef code = NULL;
    SecRequirementRef name = NULL;
    CFStringRef text = NULL;
    char s[400] = "";
    OSStatus r = SecStaticCodeCreateWithPath(u, kSecCSDefaultFlags, &code);
    if (!r) r = SecCodeCopyDesignatedRequirement(code, kSecCSDefaultFlags, &name);
    if (!r) r = SecRequirementCopyString(name, kSecCSDefaultFlags, &text);
    if (!r && CFStringGetCString(text, s, sizeof s, kCFStringEncodingUTF8)) r = SecStaticCodeCheckValidity(code, kSecCSDefaultFlags, name);
    if (r) printf("no name: %d\n", (int)r); else puts(s);
    return r != 0;
}
