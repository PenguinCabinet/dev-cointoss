#include <BulletCollision/BroadphaseCollision/btDbvtBroadphase.h>
#include <BulletCollision/CollisionDispatch/btCollisionDispatcher.h>
#include <BulletCollision/CollisionDispatch/btDefaultCollisionConfiguration.h>
#include <BulletCollision/CollisionShapes/btCylinderShape.h>
#include <BulletCollision/CollisionShapes/btStaticPlaneShape.h>
#include <BulletDynamics/ConstraintSolver/btSequentialImpulseConstraintSolver.h>
#include <BulletDynamics/Dynamics/btDiscreteDynamicsWorld.h>
#include <BulletDynamics/Dynamics/btRigidBody.h>

#include <fstream>
#include <iomanip>
#include <iostream>
#include <random>
#include <vector>

namespace {
constexpr int steps_per_second = 240;
constexpr int video_stride = steps_per_second / 30;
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

int toss(std::random_device &entropy, std::vector<btTransform> *frames)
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

    auto launch = [&entropy](btScalar low, btScalar high) {
        return std::uniform_real_distribution<btScalar>(low, high)(entropy);
    };
    const btTransform start(btQuaternion(btVector3(1, 0, 0), launch(-SIMD_PI, SIMD_PI)),
                            btVector3(0, 0, 0.75));
    coin.setWorldTransform(start);
    coin.setLinearVelocity(btVector3(launch(-0.3, 0.3), launch(-0.25, 0.25),
                                    launch(3.3, 4.1)));
    coin.setAngularVelocity(btVector3(launch(15, 40), launch(-3, 3), launch(-2, 2)));
    world.addRigidBody(&coin);

    if (frames)
        frames->push_back(start);

    int stable_steps = 0;
    int result = -1;
    for (int step = 1; step <= 12 * steps_per_second; ++step) {
        world.stepSimulation(btScalar(1) / steps_per_second, 0);
        const auto &pose = coin.getWorldTransform();
        const auto face_up = pose.getBasis().getColumn(2).dot(up);
        const bool stable = coin.getLinearVelocity().length2() < 0.0004 &&
                            coin.getAngularVelocity().length2() < 0.01 &&
                            touching_ground(dispatcher);
        stable_steps = stable ? stable_steps + 1 : 0;
        if (frames && step % video_stride == 0)
            frames->push_back(pose);
        if (stable_steps >= steps_per_second / 4) {
            if (frames && step % video_stride != 0)
                frames->push_back(pose);
            if (btFabs(face_up) > 0.995)
                result = face_up > 0;
            break;
        }
    }
    world.removeRigidBody(&coin);
    world.removeRigidBody(&floor);
    return result;
}
}

int main(int argc, char **argv)
{
    if (argc > 2) {
        std::cerr << "usage: toss-physics [trajectory.csv]\n";
        return 2;
    }

    try {
        std::random_device entropy;
        std::vector<btTransform> frames;
        int result = -1;
        // Retry an edge landing or timeout without inventing a result.
        for (int attempt = 0; attempt < 8 && result < 0; ++attempt) {
            frames.clear();
            result = toss(entropy, argc == 2 ? &frames : nullptr);
        }
        if (result < 0) {
            std::cerr << "coin did not settle on a face\n";
            return 1;
        }
        if (argc == 2) {
            std::ofstream out;
            out.exceptions(std::ios::failbit | std::ios::badbit);
            out.open(argv[1]);
            out << std::setprecision(9);
            for (const auto &pose : frames) {
                const auto &p = pose.getOrigin();
                const auto q = pose.getRotation();
                out << p.x() << ',' << p.y() << ',' << p.z() << ','
                    << q.w() << ',' << q.x() << ',' << q.y() << ',' << q.z() << '\n';
            }
            out.close();
        }
        std::cout << result << '\n';
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
