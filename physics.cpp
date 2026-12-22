#include "simulation.h"

#include <BulletCollision/BroadphaseCollision/btDbvtBroadphase.h>
#include <BulletCollision/CollisionDispatch/btCollisionDispatcher.h>
#include <BulletCollision/CollisionDispatch/btDefaultCollisionConfiguration.h>
#include <BulletCollision/CollisionShapes/btCylinderShape.h>
#include <BulletCollision/CollisionShapes/btStaticPlaneShape.h>
#include <BulletDynamics/ConstraintSolver/btSequentialImpulseConstraintSolver.h>
#include <BulletDynamics/Dynamics/btDiscreteDynamicsWorld.h>
#include <BulletDynamics/Dynamics/btRigidBody.h>

#include <cerrno>
#include <cstdint>
#include <sys/random.h>

namespace {
constexpr int steps_per_second = 240;
constexpr int video_stride = steps_per_second / FPS;
constexpr btScalar radius = 0.34;
constexpr btScalar half_thickness = 0.04;
const btVector3 up(0, 0, 1);

bool touching_ground(btDispatcher &dispatcher)
{
    for (int i = 0; i < dispatcher.getNumManifolds(); ++i) {
        const auto *contact = dispatcher.getManifoldByIndexInternal(i);
        for (int j = 0; j < contact->getNumContacts(); ++j) {
            if (contact->getContactPoint(j).getDistance() <= 0.002)
                return true;
        }
    }
    return false;
}

bool launch_entropy(std::uint32_t (&values)[7])
{
    auto *out = reinterpret_cast<unsigned char *>(values);
    std::size_t remaining = sizeof(values);
    while (remaining) {
        ssize_t count = getrandom(out, remaining, 0);
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0) {
            if (count == 0)
                errno = EIO;
            return false;
        }
        out += count;
        remaining -= static_cast<std::size_t>(count);
    }
    return true;
}

btScalar range(std::uint32_t bits, btScalar low, btScalar high)
{
    return low + (high - low) * (bits / 4294967296.0);
}

void save_pose(Trajectory &trajectory, const btTransform &transform)
{
    const auto &p = transform.getOrigin();
    const auto q = transform.getRotation();
    trajectory.frames[trajectory.count++] = {{p.x(), p.y(), p.z()}, {q.w(), q.x(), q.y(), q.z()}};
}

int toss(const std::uint32_t (&launch)[7], Trajectory *trajectory)
{
    btDefaultCollisionConfiguration config;
    config.setPlaneConvexMultipointIterations();
    btCollisionDispatcher dispatcher(&config);
    btDbvtBroadphase broadphase;
    btSequentialImpulseConstraintSolver solver;
    btDiscreteDynamicsWorld world(&dispatcher, &broadphase, &solver, &config);
    world.setGravity(btVector3(0, 0, -9.81));
    world.getSolverInfo().m_numIterations = 24;

    btStaticPlaneShape floor_shape(up, 0);
    btRigidBody floor(0, nullptr, &floor_shape);
    floor.setFriction(0.8);
    floor.setRestitution(0.45);
    world.addRigidBody(&floor);

    btCylinderShapeZ coin_shape(btVector3(radius, radius, half_thickness));
    coin_shape.setMargin(0.002);
    btVector3 inertia;
    coin_shape.calculateLocalInertia(1, inertia);
    btRigidBody coin(1, nullptr, &coin_shape, inertia);
    coin.setFriction(0.7);
    coin.setRollingFriction(0.05);
    coin.setSpinningFriction(0.04);
    coin.setRestitution(0.48);
    coin.setDamping(0.06, 0.12);
    coin.setActivationState(DISABLE_DEACTIVATION);

    const btTransform start(btQuaternion(btVector3(1, 0, 0), range(launch[0], -SIMD_PI, SIMD_PI)),
                            btVector3(0, 0, 0.75));
    coin.setWorldTransform(start);
    coin.setLinearVelocity(btVector3(range(launch[1], -0.3, 0.3), range(launch[2], -0.25, 0.25),
                                    range(launch[3], 3.3, 4.1)));
    coin.setAngularVelocity(btVector3(range(launch[4], 15, 40), range(launch[5], -3, 3),
                                     range(launch[6], -2, 2)));
    world.addRigidBody(&coin);

    if (trajectory) {
        trajectory->count = 0;
        save_pose(*trajectory, start);
    }
    int stable_steps = 0;
    int result = -1;
    for (int step = 1; step <= 12 * steps_per_second; ++step) {
        world.stepSimulation(btScalar(1) / steps_per_second, 0);
        const auto &pose = coin.getWorldTransform();
        const bool stable = coin.getLinearVelocity().length2() < 0.0004 &&
                            coin.getAngularVelocity().length2() < 0.01 &&
                            touching_ground(dispatcher);
        stable_steps = stable ? stable_steps + 1 : 0;
        const bool sampled = step % video_stride == 0;
        if (trajectory && sampled)
            save_pose(*trajectory, pose);
        if (stable_steps >= steps_per_second / 4) {
            const auto face_up = pose.getBasis().getColumn(2).dot(up);
            if (btFabs(face_up) > 0.995) {
                if (trajectory && !sampled)
                    save_pose(*trajectory, pose);
                result = face_up > 0;
            }
            break;
        }
    }
    world.removeRigidBody(&coin);
    world.removeRigidBody(&floor);
    return result;
}
}

int simulate(Trajectory *trajectory)
{
    for (int attempt = 0; attempt < 8; ++attempt) {
        std::uint32_t launch[7];
        if (!launch_entropy(launch))
            return -1;
        const int result = toss(launch, trajectory);
        if (result >= 0)
            return result;
    }
    errno = EIO;
    return -1;
}
