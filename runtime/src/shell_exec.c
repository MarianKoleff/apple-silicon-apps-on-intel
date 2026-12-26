/*
 * LOCAL ADDITION: libhao_shell.dylib, loaded into our copies of Apple's shells (arm_program.h says why). Programs the
 * shell starts go through arm_exec_prepare: an ARM-only one is started as its prepared copy, a script or another shell
 * with this library again, everything else as before and without a trace of it.
 */
#include "arm_program.h"

__attribute__((constructor)) static void hide(void) { unsetenv("DYLD_INSERT_LIBRARIES"); }

static int shell_execve(const char *path, char *const *argv, char *const *envp)
{
    arm_exec x;
    path = arm_exec_prepare(&x, path, &argv, &envp);
    int r = execve(path, argv, envp);
    arm_exec_done(&x);
    return r;
}

static int shell_posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *fa, const posix_spawnattr_t *attr,
                             char *const *argv, char *const *envp)
{
    arm_exec x;
    path = arm_exec_prepare(&x, path, &argv, &envp);
    int r = posix_spawn(pid, path, fa, attr, argv, envp);
    arm_exec_done(&x);
    return r;
}

__attribute__((used, section("__DATA,__interpose"))) static const struct { const void *with, *what; } interposed[] = {
    {(const void *)(uintptr_t)shell_execve, (const void *)(uintptr_t)execve},
    {(const void *)(uintptr_t)shell_posix_spawn, (const void *)(uintptr_t)posix_spawn},
};
