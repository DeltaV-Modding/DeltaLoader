// physics.hpp - the Bullet world of the game: gravity and solver iterations you can change.
//
// What is proven (REPORT 3.103; static, the constructors and the step function):
// the game steps a btDiscreteDynamicsWorld / btSoftRigidDynamicsWorld with
// DOUBLE precision (btScalar is a double here). Seen in the constructors:
//
//   world + 0x0a8   btContactSolverInfo, 0x98 bytes: tau 0.6 | damping 1.0 | friction 0.3 |
//                   +0x18 timeStep (set from the step) | +0x20 restitution |
//                   +0x28 int numIterations (10 by default) | +0x30 maxErrorReduction 20 | ...
//   world + 0x0c0   the time step of the solver (solver info + 0x18)
//   world + 0x0d0   numIterations (solver info + 0x28), an int
//   world + 0x1e0   m_gravity, 4 doubles (x, y, z, pad); the default is (0, -10, 0)
//   world + 0x200   m_localTime (double), the time that is left over between steps
//   world + 0x208   m_fixedTimeStep (double), the fixed step of the last call
//
// stepSimulation (0x133e90, "btDiscreteDynamicsWorld::stepSimulation") takes the
// time to advance, maxSubSteps and fixedTimeStep AS ARGUMENTS. They are not fields.
// It is called (virtually) from two places (REPORT 3.184):
//
//   * THE WORLD: c_scene::update_thread_task slot 1 (0x5e6870), the scene a game builds when it
//     loads a world (c_game_save_thread_task). Fixed step = the float 1/60 at 0xbb3e0c - one
//     sub-step per tick - unless the game is the client of a remote server (byte 0xcef64f set by
//     the join), then 1.0f / [task + 0xb8]; time to advance = [task + 0xd0] / 60; maxSubSteps 1000.
//     The dedicated server has only this place (0x4ed200). set_world_step() below changes it.
//   * the main menu and the tile editor: the step of the physics scene (0x1a3bc0), with constants:
//
//   movsd xmm3, [0xbb4308]   the fixed time step  1/180 s  (a double in .rdata)
//   movsd xmm1, [0xbb4390]   the time to advance  1/60 s   (a double in .rdata)
//   mov   r8d, 1000          maxSubSteps                    (imm32 at 0x1a3be4)
//
// Nothing else reads the two doubles (a scan of all rip-relative operands), so they
// are changed in place; the immediate is changed in the code. Each fixed step is one
// internal step of Bullet: a smaller fixed step is a finer simulation and costs more
// time; "the time to advance" per call is the speed of the simulation.
//
//   #include "sw/world/physics.hpp"
//
//   sw::physics::watch();                              // once, in sw_mod_start
//   sw::physics::set_gravity({0, -3.7, 0});            // the moon
//   sw::physics::set_solver_iterations(30);            // a stiffer solver
//   sw::physics::Vec3 g; sw::physics::gravity(g);      // read it back
//
// Changes are applied on the physics thread, at the next step, by the game's own
// setGravity (0x134290) - which also hands the value to every body - and by one write
// of the iteration count. They are kept: if the game writes another value, the next
// step puts yours back, until clear_overrides().
#pragma once

#include <cstddef>
#include <cstdint>

namespace sw::physics {

struct Vec3 {
    double x = 0, y = 0, z = 0;
};

// Hooks the step function of the world (0x133e90). False if the game does not match,
// the hook fails, or this is the 32 bit build.
bool watch();

// A world was stepped in the last moments.
bool ready();

// The gravity of the world (m_gravity, meters per second squared; (0, -10, 0) by default).
bool gravity(Vec3& out);

// Asks for this gravity; it is written at the next step. Refuses a value that is not
// finite or larger than 1000 in any component.
bool set_gravity(const Vec3& value);

// The solver iterations of the world (10 by default).
bool solver_iterations(int& out);

// Asks for this number of iterations (1 to 256); it is written at the next step.
bool set_solver_iterations(int iterations);

// The fixed time step the game passed to the last step (m_fixedTimeStep, seconds),
// and the time of the last step that has not been simulated yet (m_localTime).
bool fixed_time_step(double& out);
bool local_time(double& out);

// The number of steps seen since watch(). Divided by the time it is the physics rate.
std::uint64_t steps();

// ---- a callback on the physics thread, before the step (REPORT 3.154j) ---------------
// The course of mods/mars uses it to write the gravity fields of a body (REPORT 3.154l). `dt` is the fixed time step of the last
// call (1/180 s). Up to 4 callbacks; they run on the physics thread, in the order they were registered.
// Only the game's own step calls them (kRvaStepSimulation), and only after watch().
using PreStepFn = void (*)(std::uintptr_t world, double dt, void* user);
bool on_pre_step(PreStepFn fn, void* user);
void off_pre_step(PreStepFn fn, void* user);

// ---- the time steps (patches of the constants of the caller) -------------------------
// They need no watch(), only the attached runtime; the code is checked first (the
// opcodes and that the displacements point at the two constants), so a game that does
// not match is refused. The change takes effect at the next call of the step.

// The fixed time step of one internal step (1/180 s in the game), 1/2000 to 1/30.
bool set_fixed_time_step(double seconds);
// The time one call of the physics step advances (1/60 s in the game), 1/480 to 1/10.
// A larger value runs the physics faster than the game clock, a smaller one slower.
bool set_step_time(double seconds);
// The most internal steps of one call (1000 in the game), 1 to 100000.
bool set_max_sub_steps(int steps);
// What the code uses now. False when the code does not match.
bool step_time(double& out);
bool max_sub_steps(int& out);
// Puts the three constants back to the values of the game.
// NOTE: these three are the constants of 0x1a3bc0 - the main menu and the tile editor, NOT the world (REPORT 3.184).
bool restore_time_steps();

// ---- the step of the world (REPORT 3.184) ----------------------------------------------
// The fixed sub-step of the world: 1/60 s in the game (one Bullet step per tick of 1/60 s).
// 1/120 = two finer steps per tick (twice the physics work), 1/30 = one coarser step every
// second tick (half the work). The float 1/60 at 0xbb3e0c is read in 19 places, so it is not
// changed in place: the load `movss xmm0, [rip + d]` of the step (0x5e68e4) is pointed at a
// float of this library near the image. The game's own value stays where it was; restore
// points the load back. Checked first: `jne +8; movss xmm0, [rip + d]` and that d reaches the
// constant (or the float of this library). Works on the dedicated server too (0x4ed246).
// A game that joined a remote server uses the server's rate instead (the byte 0xcef64f), and
// this has no effect there. Range 1/2000 .. 1/10 s.
bool set_world_step(double seconds);
// The step the world uses now (the game's 1/60 or the value of set_world_step). False when the code does not match.
bool world_step(double& out);
// Points the load back at the game's constant.
bool restore_world_step();

// Stops forcing the values of set_gravity / set_solver_iterations. What is in the world
// stays until the game changes it.
void clear_overrides();

// Checks a pointer: it is a world of the game (the vtable of the discrete or the
// soft-rigid world).
bool is_world(std::uintptr_t address);

// Class vtables (RVA, REPORT 3.103) and functions.
inline constexpr std::uint32_t kVtableDiscreteWorld = 0xae7058;    // btDiscreteDynamicsWorld
inline constexpr std::uint32_t kVtableSoftRigidWorld = 0xae7710;   // btSoftRigidDynamicsWorld
inline constexpr std::uint32_t kRvaStepSimulation = 0x133e90;      // 778 bytes
inline constexpr std::uint32_t kRvaSetGravity = 0x134290;          // slot 17, a leaf without .pdata
inline constexpr std::uint32_t kRvaGetGravity = 0x134370;          // slot 18, a leaf without .pdata
inline constexpr std::uint32_t kRvaInternalSingleStep = 0x1341a0;  // slot 39, 230 bytes
inline constexpr std::uint32_t kRvaSolverInfoCtor = 0x1328a0;      // sets 10 iterations
inline constexpr std::uint32_t kRvaPhysicsSceneStep = 0x1a3bc0;    // the step of the main menu and the tile editor, 138 bytes
inline constexpr std::uint32_t kRvaWorldStepTask = 0x5e6870;       // c_scene::update_thread_task slot 1: the step of the world
inline constexpr std::uint32_t kRvaWorldStepLoad = 0x5e68e4;       // movss xmm0, [rip + d] -> kRvaConstWorldStep (after jne +8)
inline constexpr std::uint32_t kRvaConstWorldStep = 0xbb3e0c;      // float 1/60, read in 19 places
inline constexpr std::uint32_t kRvaWorldStepMaxSub = 0x5e68f3;     // mov r8d, 1000 (maxSubSteps of the world)
inline constexpr std::uint32_t kRvaRemoteClientFlag = 0xcef64f;    // byte: the game is the client of a remote server
inline constexpr float kGameWorldStep = 1.0f / 60.0f;
// The three constants the physics scene step passes to the world step: movsd at +0x12 (fixed step), movsd at +0x1d (time to
// advance) and mov r8d, imm32 at +0x22 (max sub steps).
inline constexpr std::uint32_t kRvaConstFixedStep = 0xbb4308;      // double 1/180 (read by 0x1a3bcf)
inline constexpr std::uint32_t kRvaConstStepTime = 0xbb4390;       // double 1/60 (read by 0x1a3bda)
inline constexpr std::uint32_t kRvaImmMaxSubSteps = 0x1a3be4;      // int32 1000 in "mov r8d, imm32"
inline constexpr double kGameFixedStep = 0.0055555556900799274;   // the float 1/180 as a double
inline constexpr double kGameStepTime = 0.01666666753590107;     // the float 1/60 as a double
inline constexpr int kGameMaxSubSteps = 1000;
inline constexpr std::size_t kSlotSetGravity = 17;
inline constexpr std::size_t kSlotGetGravity = 18;
inline constexpr std::size_t kOffSolverInfo = 0xa8;
inline constexpr std::size_t kOffSolverTimeStep = 0xc0;
inline constexpr std::size_t kOffSolverIterations = 0xd0;
inline constexpr std::size_t kOffGravity = 0x1e0;
inline constexpr std::size_t kOffLocalTime = 0x200;
inline constexpr std::size_t kOffFixedTimeStep = 0x208;
inline constexpr std::size_t kOffSynchronizeMotionStates = 0x23c;

}  // namespace sw::physics
