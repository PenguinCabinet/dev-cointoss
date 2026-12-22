#include "simulation.h"

#include <errno.h>
#include <stdint.h>
#include <sys/random.h>

enum { STEPS_PER_SECOND = 480, RIM_POINTS = 24 };
static const double radius = 0.34, half_thickness = 0.04;
static const double dt = 1.0 / STEPS_PER_SECOND;

typedef struct {
    Pose pose;
    Vec velocity, angular, axis;
} Coin;

typedef struct {
    Vec arm, friction;
    double normal, target;
} Contact;

static Vec inverse_inertia(Vec axis, Vec torque)
{
    /* Principal moments for a solid unit-mass cylinder. */
    double axial = 2 / (radius * radius);
    double transverse = 12 / (3 * radius * radius + 4 * half_thickness * half_thickness);
    return add(scale(torque, transverse), scale(axis, (axial - transverse) * dot(axis, torque)));
}

static Vec contact_velocity(const Coin *coin, Vec arm)
{
    return add(coin->velocity, cross(coin->angular, arm));
}

static double contact_mass(const Coin *coin, Vec arm, Vec direction)
{
    Vec torque = cross(arm, direction);
    return 1 + dot(torque, inverse_inertia(coin->axis, torque));
}

static void apply_impulse(Coin *coin, Vec arm, Vec impulse)
{
    coin->velocity = add(coin->velocity, impulse);
    coin->angular = add(coin->angular, inverse_inertia(coin->axis, cross(arm, impulse)));
}

static void integrate(Coin *coin)
{
    coin->velocity = scale(coin->velocity, 1 - 0.06 * dt);
    coin->velocity.z -= 9.81 * dt;
    coin->angular = scale(coin->angular, 1 - 0.12 * dt);
    coin->pose.position = add(coin->pose.position, scale(coin->velocity, dt));

    Quat q = coin->pose.rotation;
    Vec qv = {q.x, q.y, q.z};
    double w = q.w - dt * 0.5 * dot(coin->angular, qv);
    Vec v = add(qv, scale(add(scale(coin->angular, q.w), cross(coin->angular, qv)), dt * 0.5));
    double length = sqrt(w*w + dot(v, v));
    coin->pose.rotation = (Quat){w / length, v.x / length, v.y / length, v.z / length};
    coin->axis = rotate(coin->pose.rotation, (Vec){0, 0, 1});
}

static int collide(Coin *coin, const Vec *rim)
{
    Contact contacts[2 * RIM_POINTS];
    size_t count = 0;
    double deepest = 0;
    const Vec up = {0, 0, 1};
    for (size_t i = 0; i < 2 * RIM_POINTS; i++) {
        Vec arm = rotate(coin->pose.rotation, rim[i]);
        double gap = coin->pose.position.z + arm.z;
        if (gap > 0.0005)
            continue;
        deepest = fmin(deepest, gap);
        double approach = contact_velocity(coin, arm).z;
        contacts[count++] = (Contact){
            .arm = arm,
            .target = approach < -0.8 ? -0.28 * approach : 0,
        };
    }
    for (int iteration = 0; iteration < 8; iteration++) {
        for (size_t i = 0; i < count; i++) {
            Contact *c = &contacts[i];
            double delta = (c->target - contact_velocity(coin, c->arm).z) /
                           contact_mass(coin, c->arm, up);
            double normal = fmax(0, c->normal + delta);
            apply_impulse(coin, c->arm, scale(up, normal - c->normal));
            c->normal = normal;

            Vec tangent = contact_velocity(coin, c->arm);
            tangent.z = 0;
            double speed = sqrt(dot(tangent, tangent));
            if (speed <= 1e-8)
                continue;
            Vec direction = scale(tangent, 1 / speed);
            Vec friction = add(c->friction, scale(direction, -speed /
                                                   contact_mass(coin, c->arm, direction)));
            double magnitude = sqrt(dot(friction, friction));
            if (magnitude > 0.55 * normal)
                friction = scale(friction, 0.55 * normal / magnitude);
            apply_impulse(coin, c->arm, add(friction, scale(c->friction, -1)));
            c->friction = friction;
        }
    }
    if (count)
        coin->angular = scale(coin->angular, 1 - 2.5 * dt);
    /* Resolve penetration without injecting upward velocity into a resting coin. */
    coin->pose.position.z -= deepest;
    return count != 0;
}

static int entropy(uint32_t *values, size_t bytes)
{
    unsigned char *out = (unsigned char *)values;
    while (bytes) {
        ssize_t length = getrandom(out, bytes, 0);
        if (length < 0 && errno == EINTR)
            continue;
        if (length <= 0)
            return -1;
        out += length;
        bytes -= (size_t)length;
    }
    return 0;
}

static double range(uint32_t bits, double low, double high)
{
    return low + (high - low) * (bits / 4294967296.0);
}

int simulate(Trajectory *trajectory)
{
    const double pi = 3.141592653589793;
    Vec rim[2 * RIM_POINTS];
    for (int i = 0; i < RIM_POINTS; i++) {
        double angle = 2 * pi * i / RIM_POINTS;
        rim[i] = (Vec){radius * cos(angle), radius * sin(angle), half_thickness};
        rim[i + RIM_POINTS] = rim[i];
        rim[i + RIM_POINTS].z = -half_thickness;
    }

    for (int attempt = 0; attempt < 8; attempt++) {
        uint32_t launch[7];
        if (entropy(launch, sizeof(launch)) < 0)
            return -1;
        double phase = range(launch[0], -pi, pi) / 2;
        Coin coin = {
            .pose = {{0, 0, 0.75}, {cos(phase), sin(phase), 0, 0}},
            .velocity = {range(launch[1], -0.3, 0.3), range(launch[2], -0.25, 0.25),
                         range(launch[3], 3.3, 4.1)},
            .angular = {range(launch[4], 15, 40), range(launch[5], -3, 3),
                        range(launch[6], -2, 2)},
        };
        if (trajectory) {
            trajectory->count = 1;
            trajectory->frames[0] = coin.pose;
        }
        int rest_steps = 0;
        for (int step = 1; step <= 12 * STEPS_PER_SECOND; step++) {
            integrate(&coin);
            int contact = collide(&coin, rim);
            int still = contact && dot(coin.velocity, coin.velocity) < 0.0004 &&
                        dot(coin.angular, coin.angular) < 0.01;
            rest_steps = still ? rest_steps + 1 : 0;
            int sampled = step % (STEPS_PER_SECOND / FPS) == 0;
            if (trajectory && sampled)
                trajectory->frames[trajectory->count++] = coin.pose;
            if (rest_steps >= STEPS_PER_SECOND / 4) {
                if (fabs(coin.axis.z) < 0.995)
                    break;
                if (trajectory && !sampled)
                    trajectory->frames[trajectory->count++] = coin.pose;
                return coin.axis.z > 0;
            }
        }
    }
    errno = EIO;
    return -1;
}
