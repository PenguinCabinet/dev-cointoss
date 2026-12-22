#include "simulation.h"

#include <errno.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

enum { WIDTH = 640, HEIGHT = 480, CHANNELS = 3 };
typedef struct { double x, y; } Point;
typedef struct { size_t first, count; Vec normal; } Face;
typedef struct {
    int side;
    Vec color;
    const Vec *vertices;
    size_t vertex_count;
    const Face *faces;
    size_t face_count;
    const unsigned short *indices;
} Mesh;

#include "coin_model.h"

extern char **environ;

static Point project(Vec position)
{
    position.z -= target_height;
    return (Point){WIDTH / 2.0 + WIDTH / model_scale * dot(camera[0], position),
                   HEIGHT / 2.0 - WIDTH / model_scale * dot(camera[1], position)};
}

static void rgb(Vec color, double light, unsigned char pixel[3])
{
    pixel[0] = (unsigned char)lround(255 * pow(color.x * light, 0.75));
    pixel[1] = (unsigned char)lround(255 * pow(color.y * light, 0.75));
    pixel[2] = (unsigned char)lround(255 * pow(color.z * light, 0.75));
}

static int compare_double(const void *left, const void *right)
{
    double a = *(const double *)left, b = *(const double *)right;
    return (a > b) - (a < b);
}

static void fill(unsigned char *frame, const Point *polygon, size_t count,
                 const unsigned char color[3])
{
    double top = polygon[0].y, bottom = top;
    for (size_t i = 1; i < count; i++) {
        top = fmin(top, polygon[i].y);
        bottom = fmax(bottom, polygon[i].y);
    }
    for (int row = (int)fmax(0, ceil(top - 0.5));
         row < (int)fmin(HEIGHT, ceil(bottom - 0.5)); row++) {
        double cuts[MAX_MODEL_FACE];
        size_t intersections = 0;
        for (size_t i = 0; i < count; i++) {
            Point a = polygon[i], b = polygon[(i + 1) % count];
            double y = row + 0.5;
            if ((a.y <= y && y < b.y) || (b.y <= y && y < a.y))
                cuts[intersections++] = a.x + (y - a.y) * (b.x - a.x) / (b.y - a.y);
        }
        qsort(cuts, intersections, sizeof(*cuts), compare_double);
        for (size_t i = 0; i + 1 < intersections; i += 2) {
            int start = (int)fmax(0, ceil(cuts[i] - 0.5));
            int end = (int)fmin(WIDTH, ceil(cuts[i + 1] - 0.5));
            for (int x = start; x < end; x++)
                memcpy(frame + (row * WIDTH + x) * CHANNELS, color, CHANNELS);
        }
    }
}

static void draw(unsigned char *frame, const unsigned char *background, Pose pose)
{
    unsigned char color[CHANNELS];
    Point shadow[48];
    Vec position = pose.position;
    memcpy(frame, background, WIDTH * HEIGHT * CHANNELS);
    for (size_t i = 0; i < sizeof(shadow) / sizeof(*shadow); i++) {
        double angle = 6.283185307179586 * i / (sizeof(shadow) / sizeof(*shadow));
        shadow[i] = project((Vec){position.x + 0.18 * position.z + 0.34 * cos(angle),
                                  position.y + 0.12 * position.z + 0.34 * sin(angle), 0});
    }
    rgb(ground_color, 0.67, color);
    fill(frame, shadow, sizeof(shadow) / sizeof(*shadow), color);

    double face_view = dot(camera[2], rotate(pose.rotation, (Vec){0, 0, 1}));
    for (size_t model = 0; model < sizeof(meshes) / sizeof(*meshes); model++) {
        const Mesh *mesh = &meshes[model];
        if (mesh->side && mesh->side * face_view <= 0)
            continue;
        Point points[MAX_MODEL_VERTICES];
        for (size_t i = 0; i < mesh->vertex_count; i++)
            points[i] = project(add(position, rotate(pose.rotation, mesh->vertices[i])));
        for (size_t i = 0; i < mesh->face_count; i++) {
            const Face *face = &mesh->faces[i];
            Vec normal = rotate(pose.rotation, face->normal);
            if (dot(camera[2], normal) <= 0)
                continue;
            Point polygon[MAX_MODEL_FACE];
            for (size_t j = 0; j < face->count; j++)
                polygon[j] = points[mesh->indices[face->first + j]];
            rgb(mesh->color, 0.48 + 0.52 * fmax(0, dot(normal, (Vec){0, -0.6, 0.8})), color);
            fill(frame, polygon, face->count, color);
        }
    }
}

static int start_encoder(const char *encoder, const char *path, int *writer, pid_t *pid)
{
    char size[24], fps[12];
    snprintf(size, sizeof(size), "%dx%d", WIDTH, HEIGHT);
    snprintf(fps, sizeof(fps), "%d", FPS);
    char *const args[] = {
        (char *)encoder, "-hide_banner", "-loglevel", "error", "-nostdin",
        "-f", "rawvideo", "-pixel_format", "rgb24", "-video_size", size,
        "-framerate", fps, "-i", "pipe:0", "-an", "-map_metadata", "-1",
        "-map_chapters", "-1", "-fflags", "+bitexact", "-flags:v", "+bitexact",
        "-metadata:s:v", "encoder=", "-c:v", "mpeg4", "-q:v", "4",
        "-pix_fmt", "yuv420p", "-movflags", "+faststart", "-f", "mp4", (char *)path, NULL,
    };
    int ends[2];
    if (pipe(ends) < 0)
        return -1;
    posix_spawn_file_actions_t actions;
    int error = posix_spawn_file_actions_init(&actions);
    if (!error) {
        error = posix_spawn_file_actions_addclose(&actions, ends[1]);
        if (!error && ends[0] != STDIN_FILENO)
            error = posix_spawn_file_actions_adddup2(&actions, ends[0], STDIN_FILENO);
        if (!error && ends[0] != STDIN_FILENO)
            error = posix_spawn_file_actions_addclose(&actions, ends[0]);
        if (!error)
            error = posix_spawnp(pid, encoder, &actions, NULL, args, environ);
        posix_spawn_file_actions_destroy(&actions);
    }
    close(ends[0]);
    if (error) {
        close(ends[1]);
        errno = error;
        return -1;
    }
    *writer = ends[1];
    return 0;
}

int render_video(const Trajectory *trajectory, const char *path, const char *encoder)
{
    size_t length = WIDTH * HEIGHT * CHANNELS;
    unsigned char *pixels = malloc(2 * length);
    if (!pixels)
        return -1;
    unsigned char *background = pixels + length;
    unsigned char base[CHANNELS];
    rgb(ground_color, 1, base);
    for (size_t i = 0; i < length; i += CHANNELS)
        memcpy(background + i, base, CHANNELS);

    pid_t pid;
    int writer;
    if (start_encoder(encoder, path, &writer, &pid) < 0) {
        free(pixels);
        return -1;
    }
    int error = 0;
    for (size_t i = 0; i < trajectory->count && !error; i++) {
        draw(pixels, background, trajectory->frames[i]);
        size_t offset = 0;
        while (offset < length) {
            ssize_t written = write(writer, pixels + offset, length - offset);
            if (written > 0)
                offset += (size_t)written;
            else if (written == 0 || errno != EINTR) {
                error = written == 0 ? EIO : errno;
                break;
            }
        }
    }
    close(writer);
    free(pixels);
    int status;
    pid_t done;
    do {
        done = waitpid(pid, &status, 0);
    } while (done < 0 && errno == EINTR);
    if (error || done < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        errno = error ? error : EIO;
        return -1;
    }
    return 0;
}
