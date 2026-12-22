#ifndef COINTOSS_SIMULATION_H
#define COINTOSS_SIMULATION_H

#include <math.h>
#include <stddef.h>

enum { FPS = 30, MAX_FRAMES = 12 * FPS + 2 };

typedef struct { double x, y, z; } Vec;
typedef struct { double w, x, y, z; } Quat;
typedef struct { Vec position; Quat rotation; } Pose;
typedef struct { size_t count; Pose frames[MAX_FRAMES]; } Trajectory;

static inline Vec add(Vec a, Vec b)
{
    Vec result = {a.x + b.x, a.y + b.y, a.z + b.z};
    return result;
}

static inline Vec scale(Vec v, double s)
{
    Vec result = {v.x * s, v.y * s, v.z * s};
    return result;
}

static inline double dot(Vec a, Vec b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static inline Vec cross(Vec a, Vec b)
{
    Vec result = {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x};
    return result;
}

static inline Vec rotate(Quat q, Vec v)
{
    Vec axis = {q.x, q.y, q.z};
    Vec t = scale(cross(axis, v), 2);
    return add(v, add(scale(t, q.w), cross(axis, t)));
}

#ifdef __cplusplus
extern "C"
#endif
int simulate(Trajectory *trajectory);
int render_video(const Trajectory *trajectory, const char *path, const char *encoder);

#endif
