// vehicle.hpp - the spawned vehicles of the world and their components, read from the living game.
//
// Built only from what mapping/<version>/vehicle.tsv proves (work/gen_vehicle.js, REPORT 6 question 1):
//
//   PROVEN   The Lua API lives in c_script_operators; the world object W is [c_script_operators + 0x10] (the weather
//            environment E is W + 0xbade8). W holds three rings (ptr, capacity, head, count):
//              W+0x30   one RECORD R per vehicle: id (+4), group id (+8), the 4x4 double matrix (+0x10, position at
//                       +0x70/0x78/0x80), name (+0xc0 pointer, +0xc8 length), editable (+0xd6), invulnerable (+0xd7),
//                       the pointer to the STATE record X (+0xe0)
//              W+0x4ca8 the STATE records X (also T+0x320 for T = W+0x4988): id (+4), the scene vehicle SV (+8), state (+0x10;
//                       the event handlers act only on 5), flag (+0) which must be 0
//              W+0x18   the vehicle groups: id (+0xc4) and a ring of u32 vehicle ids (+0)
//            SV (the scene vehicle, 0x408 bytes, no vtable) holds the ring of bodies at +0 and one ring per component kind
//            (seat 0x318, button 0x330, sign 0x348, dial 0x360, tank 0x378, battery 0x390, hopper 0x3a8, weapon 0x3d8,
//            rope hook 0x3f0; element = {u32 key, ptr}). The kind of each ring is derived from the host function of the
//            Lua handler (getVehicleButton ...) and checked against the class: every component class has a vtable
//            (RTTI, 148 slots) and the slots 7..63 are "as_<kind>" queries that return this only for one class.
//            A component has its name at +0xa8/+0xb0 and its grid position as three i32 at +0x18/+0x1c/+0x20.
//            Typed values with two sites: button value / value2, battery charge (raw), tank capacity (raw).
//   NOT PROVEN (not offered under a name; see the "UNPROVEN" rows of vehicle.tsv): the meaning of state values other than
//            5 and of the flag at X+0; the static flag; tags; authors; mass; tooltip text; tank value / fluid type; seat
//            occupant; dial values; how a vehicle is reached on a pure multiplayer CLIENT (the rings are those of the
//            simulation; on a client they may be empty). raw_* reads exist for experiments and carry no meaning.
//
//   #include "sw/world/vehicle.hpp"
//
//   sw::vehicle::watch();                              // once, in sw_mod_start
//   ...
//   if (sw::vehicle::ready()) {
//       for (int id : sw::vehicle::ids()) {
//           sw::vehicle::Info v;
//           if (sw::vehicle::find(id, v))
//               sw::mod::log("vehicle %d '%s' at %.1f %.1f %.1f simulating=%d", v.id, v.name.c_str(), v.x, v.y, v.z, v.simulating);
//           for (const auto& c : sw::vehicle::components(id, sw::vehicle::Kind::button))
//               sw::mod::log("  button '%s' (%s) at %d %d %d", c.name.c_str(), c.class_name.c_str(), c.x, c.y, c.z);
//       }
//   }
//
// watch() hooks three functions that receive the world (or the table inside it) as argument 1: the weather sampler
// (every frame), the vehicle-delta handler and the add-vehicle handler. Until one has run, ready() is false. Nothing is
// written to the game; every read checks that the memory is readable, bounds the loops and refuses (false / empty) on
// anything unexpected. Reads happen on the calling thread while the game may change the rings: call from a game callback.
//
// x64 only. Under 32 bit every function refuses. NOT tested in a running game (static work only).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace sw::vehicle {

enum class Kind { seat, button, sign, dial, tank, battery, hopper, weapon, rope_hook };

const char* kind_name(Kind kind);           // "button", ...
const char* kind_lua_api(Kind kind);        // "server.getVehicleButton", ...
bool kind_from_name(const char* name, Kind& out);

// Starts watching. False if the game functions do not match the mapping or a hook cannot be set.
bool watch();
// A world was seen and its rings pass the checks.
bool ready();
// The world object (address), 0 when not ready. For diagnostics only.
std::uintptr_t world_address();

struct Info {
    int id = 0;
    int group_id = 0;
    std::string name;
    double matrix[16] = {};      // record+0x10, the matrix the Lua API returns (position = elements 12..14)
    double x = 0, y = 0, z = 0;
    bool editable = false;
    bool invulnerable = false;
    bool has_state = false;      // the record points to a state record
    std::uint32_t state = 0;     // state record +0x10 (5 = ready)
    int bodies = 0;              // the number of bodies of the scene vehicle
    bool simulating = false;     // the expression of getVehicleData: state record, state == 5, bodies > 0, flag == 0
};

std::size_t count();                       // vehicles in the record ring (0 when not ready)
std::vector<int> ids();
bool find(int id, Info& out);
std::vector<Info> list();
bool position(int id, double& x, double& y, double& z);
std::vector<int> group_members(int group_id);
// the id of the first vehicle with this exact name, -1 if none
int find_by_name(const std::string& name);

struct Component {
    Kind kind = Kind::sign;
    std::uint32_t key = 0;       // the key of the ring entry
    std::string name;
    std::string class_name;      // RTTI class without the c_scene_vehicle_component_ prefix
    int x = 0, y = 0, z = 0;     // grid position
    std::uintptr_t address = 0;  // the component object (valid while the vehicle lives)
};

std::vector<Component> components(int vehicle_id, Kind kind);
bool find_component(int vehicle_id, Kind kind, const std::string& name, Component& out);

// Typed values (two independent sites each).
struct ButtonValues { float value = 0, value2 = 0; };
bool button_values(int vehicle_id, const std::string& name, ButtonValues& out);
bool battery_charge_raw(int vehicle_id, const std::string& name, float& out);   // the stored float; the Lua value is normalised by the capacity
bool tank_capacity_raw(int vehicle_id, const std::string& name, float& out);    // the Lua capacity is raw * 10

// Experiments: read bytes of a component (offset < 0x1700), no meaning is promised.
bool raw_u32(const Component& c, std::uint32_t offset, std::uint32_t& out);
bool raw_f32(const Component& c, std::uint32_t offset, float& out);

// Despawns a vehicle the way server.despawnVehicle does (host slot 0xb8; instant = the second Lua argument). The request is queued and
// carried out at the next environment_tick 0x2c2d20 (simulation side, where Lua calls it); false when no world is open or the hook fails.
// Needs watch(). Not tested in the game.
bool despawn(int id, bool instant = true);
// How many queued despawns were carried out (a vehicle that no longer exists is skipped).
int despawned();

}  // namespace sw::vehicle
