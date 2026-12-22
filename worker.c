#define _POSIX_C_SOURCE 200809L
#include "simulation.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define LOG_DIR "/var/log/cointoss"
enum { TOSSES = 8, FAILED = 256, PATH_SIZE = 128 };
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

int main(int argc, char **argv)
{
    const char *encoder = "ffmpeg";
    if (argc == 3 && strcmp(argv[1], "--ffmpeg") == 0) {
        encoder = argv[2];
    } else if (argc != 1) {
        fprintf(stderr, "Usage: %s [--ffmpeg EXECUTABLE]\n", argv[0]);
        return 2;
    }

    struct sigaction action = {.sa_handler = stop_worker};
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    signal(SIGPIPE, SIG_IGN);
    umask(0077);
    int fd = open("/dev/cointoss-worker", O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        perror("/dev/cointoss-worker");
        return 1;
    }

    int exit_status = 0;
    while (!stopping) {
        uint32_t packet[2];
        ssize_t length = read(fd, packet, sizeof(packet));
        if (length < 0 && errno == EINTR)
            continue;
        if (length != (ssize_t)sizeof(packet)) {
            if (length >= 0)
                errno = EPROTO;
            perror("cointoss worker read");
            exit_status = 1;
            break;
        }
        int value = toss_byte(packet[1] != 0, encoder);
        if (value < 0 && !stopping)
            fprintf(stderr, "cointoss request %u: %s\n", packet[0], strerror(errno));
        packet[1] = value < 0 ? FAILED : (uint32_t)value;
        if (write(fd, packet, sizeof(packet)) != (ssize_t)sizeof(packet)) {
            perror("cointoss worker write");
            exit_status = 1;
            break;
        }
    }
    close(fd);
    return exit_status;
}
