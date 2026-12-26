/* A converted app that locks its tools in with rules of its own, through sandbox-exec, as apps with AI agents do.
 *   lockdown system|bare PROGRAM ARGS...   starts PROGRAM; its rules allow PROGRAM, lib.dylib and share/ and nothing else
 *   lockdown look PATH...                  what is allowed inside: r read, w write, - neither */
#include <fcntl.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;

int main(int c, char **v)
{
    if (c > 2 && !strcmp(v[1], "look")) {
        for (int k = 2; k < c; k++) {
            int r = open(v[k], O_RDONLY), w = open(v[k], O_WRONLY | O_APPEND);
            printf("%s%s", r >= 0 ? "r" : "-", w >= 0 ? "w" : "-");
        }
        puts(" looked");
        return 0;
    }
    if (c < 3) return 2;
    char program[1024], here[1024], text[8192], a[1100], b[1100];
    if (!realpath(v[2], program) || !getcwd(here, sizeof here)) return 2;
    snprintf(text, sizeof text, "(version 1)\n(deny default)\n%s"
        "(allow process-exec file-read* (literal (param \"PROGRAM\")))\n(allow file-read* (literal (string-append (param \"HERE\") \"/lib.dylib\")) (subpath (string-append (param \"HERE\") \"/tools/share\")))\n"
        "(deny file-read* file-write* (subpath \"/Users\"))", !strcmp(v[1], "system") ? "(import \"system.sb\")\n" :
        "(allow process-fork sysctl-read mach-lookup ipc-posix-shm)\n(allow file-read* (literal \"/\") (literal \"/dev/null\") (literal \"/dev/urandom\") (subpath \"/usr/lib\") (subpath \"/usr/share\") (subpath \"/System\"))\n"
        "(allow file-read-metadata)\n");
    snprintf(a, sizeof a, "PROGRAM=%s", program);
    snprintf(b, sizeof b, "HERE=%s", here);
    char *av[64] = {"sandbox-exec", "-D", a, "-p", text, "-D", b, program};
    for (int k = 3; k < c && k < 50; k++) av[k + 5] = v[k];
    pid_t p;
    int s;
    if (posix_spawn(&p, "/usr/bin/sandbox-exec", NULL, NULL, av, environ)) return 3;
    waitpid(p, &s, 0);
    printf("locked in, exit %d\n", WIFEXITED(s) ? WEXITSTATUS(s) : -WTERMSIG(s));
    return 0;
}
