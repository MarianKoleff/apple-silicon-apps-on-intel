/* Takes the place of Sparkle's program "Autoupdate" in a converted app (converter/guard-updates.sh).
 * Sparkle starts Autoupdate to put a downloaded version in the place of the app. In a converted app that fails, or it would leave
 * one that cannot run on this Mac. This program leaves the app alone and starts "App Update Saver", which gets the full new version
 * for the Downloads folder. Sparkle sees an installer that has ended and gives up. */
#include <limits.h>
#include <mach-o/dyld.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(void)
{
    char exe[PATH_MAX], app[PATH_MAX], saver[PATH_MAX];
    uint32_t n = sizeof exe;
    if (getuid() == 0 || geteuid() == 0) return 1;   /* never with administrator rights */
    if (_NSGetExecutablePath(exe, &n) || !realpath(exe, app)) return 1;
    for (char *slash; (slash = strrchr(app, '/')) && slash != app;) {   /* the converted app around it */
        *slash = 0;
        size_t len = strlen(app);
        if (len < 5 || strcmp(app + len - 4, ".app")) continue;
        if (snprintf(saver, sizeof saver, "%s/Contents/MacOS/HaoRuntime/converter/kit/bin/App Update Saver", app) >= (int)sizeof saver) return 1;
        if (access(saver, X_OK) == 0) execl(saver, saver, "sparkle", app, (char *)NULL);
    }
    return 1;
}
