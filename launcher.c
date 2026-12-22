#define _GNU_SOURCE
#include "worker_protocol.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <unistd.h>

extern char **environ;

static int descriptor(const char *text)
{
    char *end;
    errno = 0;
    long fd = strtol(text, &end, 10);
    return errno || end == text || *end || fd < 0 || fd > INT_MAX ? -1 : (int)fd;
}

int main(int argc, char **argv)
{
    if (argc != 5)
        return 2;

    int root = descriptor(argv[2]);
    int worker = descriptor(argv[3]);
    int channel = descriptor(argv[4]);
    if (root < 0 || worker < 0 || channel < 0)
        return 2;

    /* ELF loads its interpreter before main(), so enter the loader's root first. */
    if (fchdir(root) < 0 || chroot(".") < 0 || chdir("/") < 0)
        return 1;
    close(root);

    int image = fcntl(worker, F_DUPFD_CLOEXEC, COINTOSS_CHANNEL_FD + 1);
    if (image < 0)
        return 1;
    close(worker);
    if (dup2(channel, COINTOSS_CHANNEL_FD) < 0)
        return 1;
    if (channel != COINTOSS_CHANNEL_FD)
        close(channel);

    char *const worker_args[] = {"cointoss-worker", argv[1], NULL};
    execveat(image, "", worker_args, environ, AT_EMPTY_PATH);
    return 1;
}
