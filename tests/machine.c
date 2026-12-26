/* What a program is told about the processor: an app that was converted must hear "arm64", as on an Apple silicon Mac,
 * or its tools fetch Intel packages (an app's Python: numpy). */
#include <mach/mach.h>
#include <stdio.h>
#include <string.h>
#include <sys/sysctl.h>
#include <sys/utsname.h>

int main(void)
{
    struct utsname u;
    char name[64] = "", mibname[64] = "";
    int mib[2] = {CTL_HW, HW_MACHINE}, type = 0, arm = 0, translated = 7;
    size_t n = sizeof name;
    uname(&u);
    sysctlbyname("hw.machine", name, &n, NULL, 0);
    n = sizeof mibname; sysctl(mib, 2, mibname, &n, NULL, 0);
    n = sizeof type; sysctlbyname("hw.cputype", &type, &n, NULL, 0);
    n = sizeof arm; sysctlbyname("hw.optional.arm64", &arm, &n, NULL, 0);
    n = sizeof translated; sysctlbyname("sysctl.proc_translated", &translated, &n, NULL, 0);
    host_basic_info_data_t h;
    mach_msg_type_number_t c = HOST_BASIC_INFO_COUNT;
    host_info(mach_host_self(), HOST_BASIC_INFO, (host_info_t)&h, &c);
    printf("machine %s %s %s type %x %x arm64 %d translated %d\n", u.machine, name, mibname, type, h.cpu_type, arm, translated);
    return 0;
}
