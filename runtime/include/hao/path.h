/* LOCAL ADDITION: realpath for a process that is locked in by sandbox rules. realpath asks for the attributes of every folder
 * above a file; rules that allow only the file's own folder refuse that, while the file can be opened. macOS's own loader
 * takes the path of the opened file then, and so does this. OUT: PATH_MAX bytes. */
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <unistd.h>

static inline char *hao_realpath(const char *path, char *out)
{
    char *r = realpath(path, out);
    if (r || (errno != EPERM && errno != EACCES)) return r;
    int e = errno, fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd >= 0) {
        if (fcntl(fd, F_GETPATH, out) == 0) r = out;
        close(fd);
    }
    errno = r ? 0 : e;
    return r;
}
