#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "simulation.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define LOG_DIR "/var/log/cointoss"
enum { TOSSES = 8, PATH_SIZE = 128 };
static volatile sig_atomic_t stopping;

static void stop_worker(int signal_number)
{
    (void)signal_number;
    stopping = 1;
}

static int publish(const char *clip, char *destination)
{
    static int64_t last_ms;
    struct timespec now;
    if (clock_gettime(CLOCK_REALTIME, &now) < 0)
        return -1;
    int64_t ms = now.tv_sec * INT64_C(1000) + now.tv_nsec / 1000000;
    if (ms <= last_ms)
        ms = last_ms + 1;
    for (; !stopping; ms++) {
        time_t seconds = (time_t)(ms / 1000);
        struct tm local;
        char stamp[32];
        if (!localtime_r(&seconds, &local) ||
            !strftime(stamp, sizeof(stamp), "%Y-%m-%d-%H-%M-%S", &local)) {
            errno = EOVERFLOW;
            return -1;
        }
        snprintf(destination, PATH_SIZE, LOG_DIR "/%s-%03d.mp4", stamp, (int)(ms % 1000));
        if (link(clip, destination) == 0) {
            last_ms = ms;
            return 0;
        }
        if (errno != EEXIST)
            return -1;
    }
    errno = EINTR;
    return -1;
}

static int toss_byte(int video, const char *encoder)
{
    char directory[] = LOG_DIR "/.render-XXXXXX";
    char clips[TOSSES][PATH_SIZE] = {{0}};
    char published[TOSSES][PATH_SIZE];
    size_t count = 0;
    if (video) {
        if (mkdir(LOG_DIR, 0750) < 0 && errno != EEXIST)
            return -1;
        if (!mkdtemp(directory))
            return -1;
    }

    int value = 0, error = 0;
    Trajectory trajectory;
    for (size_t i = 0; i < TOSSES; i++) {
        if (stopping) {
            error = EINTR;
            break;
        }
        int bit = simulate(video ? &trajectory : NULL);
        if (bit < 0) {
            error = errno;
            break;
        }
        value = (value << 1) | bit;
        if (video) {
            snprintf(clips[i], PATH_SIZE, "%s/%zu.mp4", directory, i);
            if (render_video(&trajectory, clips[i], encoder) < 0) {
                error = errno;
                break;
            }
        }
    }
    if (video) {
        while (!error && count < TOSSES) {
            if (publish(clips[count], published[count]) < 0)
                error = errno;
            else
                count++;
        }
        if (error)
            while (count)
                unlink(published[--count]);
        for (size_t i = 0; i < TOSSES && clips[i][0]; i++)
            unlink(clips[i]);
        rmdir(directory);
    }
    if (error) {
        errno = error;
        return -1;
    }
    return value;
}

static int descriptor(const char *text)
{
    char *end;
    errno = 0;
    long fd = strtol(text, &end, 10);
    return errno || end == text || *end || fd < 0 || fd > INT_MAX ? -1 : (int)fd;
}

int main(int argc, char **argv)
{
    if (argc != 4 || (strcmp(argv[1], "0") && strcmp(argv[1], "1")))
        return 2;

    int video = argv[1][0] == '1';
    int root_fd = descriptor(argv[2]), inherited_result = descriptor(argv[3]);
    if (root_fd < 0 || inherited_result < 0 || root_fd == inherited_result)
        return 2;
    int result_fd = fcntl(inherited_result, F_DUPFD_CLOEXEC, 3);
    if (result_fd < 0)
        return 1;
    close(inherited_result);
    if (video && (fchdir(root_fd) < 0 || chroot(".") < 0 || chdir("/") < 0))
        return 1;
    close(root_fd);

    /* Kernel-started processes have no terminal; give FFmpeg harmless standard fds. */
    if (video) {
        int null = open("/dev/null", O_RDWR | O_CLOEXEC);
        if (null < 0)
            return 1;
        for (int fd = STDIN_FILENO; fd <= STDERR_FILENO; fd++) {
            if (dup2(null, fd) < 0 || fcntl(fd, F_SETFD, 0) < 0)
                return 1;
        }
        if (null > STDERR_FILENO)
            close(null);
    }
    struct sigaction action = {.sa_handler = stop_worker};
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    signal(SIGPIPE, SIG_IGN);
    umask(0077);
    int value = toss_byte(video, "/usr/bin/ffmpeg");
    if (value < 0)
        return 1;
    unsigned char byte = (unsigned char)value;
    return write(result_fd, &byte, sizeof(byte)) == sizeof(byte) ? 0 : 1;
}
