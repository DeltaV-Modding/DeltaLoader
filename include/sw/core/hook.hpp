// hook.hpp - minimal detour mechanism for x64.
//
// Purpose: the mapping knows the constructors of the classes (kClassCtors).
// Whoever hooks the constructor sees every created object of this class -
// no matter where it is stored. That is the shortest path from the class to
// the living object.
//
// How it works: 5 bytes are written to the start of the target function
// (jmp rel32) and the original bytes are copied into a trampoline. If the
// trampoline is not reachable, the hook is rejected - no silent failure.
//
// The hook runs BEFORE the original code. The object is not initialized yet
// at that point; the callback may therefore only read it, not use it.
//
// What the mechanism guarantees (and what it does not):
//   * All four register arguments are preserved (rcx, rdx, r8, r9 and
//     xmm0-xmm3): the stub saves them before the callback and restores them
//     afterwards. The hook therefore fits constructors with arbitrary
//     parameters; stack arguments are untouched anyway.
//   * The non-volatile registers are saved by the callback itself according
//     to the ABI.
//   * The callback may lie arbitrarily far away (mod DLL vs. main module):
//     the stub calls it through a pointer in its own page. Jumps between
//     target, stub and trampoline are direct.
//   * Multiple callbacks per target (up to 32), for shared constructors.
//   * The overwrite happens atomically if the bytes lie in an aligned
//     8-byte block - the normal case.
//
// Limits that cannot be conjured away:
//   * The callback runs on the thread of the engine. It has to be fast and
//     must not throw an exception upwards.
//   * If the hook triggers an exception, the unwinder cannot read the
//     machine code of the stub. The stub is therefore not in the unwind
//     table.
//   * x64 only. For x86 install() reports "not supported".
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace sw {

// Callback on entry into the hooked function.
//   self = first argument of the function (for member functions: this)
//   user = the pointer passed to install()
using HookCallback = void (*)(void* self, void* user);

// Callback that REPLACES the function: it decides whether the original
// code runs at all.
//   self   = first argument of the function (for member functions: this)
//   user   = the pointer passed to install_replace()
//   result = the value that is returned to the caller
// Returns true if the original code shall NOT run - the value in *result
// is then the result of the function. Returns false if the original code
// shall run as usual (the value is then ignored).
//
// A replacement only decides about the call it sees: the next call runs
// the original again unless the callback decides again.
using ReplaceCallback = bool (*)(void* self, void* user, std::uint64_t* result);

enum class HookStatus {
    ok,
    unsupported_arch,      // not x64
    target_invalid,        // target does not lie in the main module
    already_hooked,        // a hook is already in place at this location
    decode_failed,         // instructions at the target not safely decodable
    relocation_failed,     //rel8 jump or no memory in reach
    alloc_failed,
    write_failed,
};

const char* to_string(HookStatus status);

class Hook {
public:
    // Installs the hook. On errors the target stays unchanged.
    static HookStatus install(void* target, HookCallback callback, void* user,
                              std::string& error);

    // Installs a replacement: the callback decides whether the original
    // code runs, and the value it writes is then the result of the
    // function. On errors the target stays unchanged.
    static HookStatus install_replace(void* target, ReplaceCallback replace, void* user,
                                      std::string& error);

    // Installs a DETOUR: `detour` runs instead of the target and receives
    // the arguments of the target unchanged. `*original` is set to a
    // function of the same signature that runs the overwritten code and
    // continues the target - the detour usually calls it.
    //
    //   using CreateFileW_t = HANDLE(WINAPI*)(LPCWSTR, DWORD, ...);
    //   CreateFileW_t original = nullptr;
    //   sw::Hook::install_detour(&CreateFileW, &my_CreateFileW,
    //                            reinterpret_cast<void**>(&original), error);
    //
    // Unlike install() this accepts a target in ANY module (the game,
    // kernelbase, steam_api64, ...) - the mod DLL may then hook a function
    // it did not write itself.
    //
    // Several detours on the same target chain: the newest runs first and
    // its `original` is the detour installed before it, the oldest one's
    // `original` is the overwritten code. The order is the reverse of the
    // installation order (last in, first run).
    static HookStatus install_detour(void* target, void* detour, void** original,
                                     std::string& error);

    // Removes this detour from the chain. If it was the last one, the
    // original bytes of the target are restored.
    static HookStatus remove_detour(void* target, void* detour, std::string& error);

    // Removes a replacement again.
    static HookStatus remove_replace(void* target, ReplaceCallback replace, void* user,
                                     std::string& error);

    // Installs a hook. If one is already in place at this location (for
    // example a constructor shared by several classes), the callback is
    // appended; the same callback with the same user is rejected.
    //
    // Removes the hook with all callbacks and restores the original bytes.
    static HookStatus remove(void* target, std::string& error);

    // Removes only this one callback. If it was the last one, the original
    // bytes are restored.
    static HookStatus remove_callback(void* target, HookCallback callback, void* user,
                                      std::string& error);

    // Checks purely arithmetically whether a hook would be possible at
    // these bytes: decodes the first instructions until 5 bytes are
    // covered. Writes nothing and needs no process - that way every target
    // can be checked in advance on the file on disk (swinject hookcheck).
    // length = number of bytes install() would overwrite.
    static HookStatus plan(const std::uint8_t* code, std::size_t available,
                           std::size_t& length, std::string& error);

    static bool is_hooked(void* target);
    static std::size_t count();

    // Valid only inside a callback: the integer argument number index
    // (0 = rcx, 1 = rdx, 2 = r8, 3 = r9, from 4 on the stack) of the hooked
    // function, as it was on entry. Outside a callback 0.
    // It does not deliver floating point arguments (xmm0-3).
    static std::uint64_t arg(unsigned index);

    // Short form of arg(1) as a pointer.
    static void* arg2();

    // The address of the slot that holds the return address of the hooked call (the stack pointer at the entry of the hooked function),
    // or 0 outside a callback. A sample of the stack of the thread later sees the same value as the stack pointer after it has unwound
    // that call, minus 8: that is how a call that is still running is told from one that has returned.
    static std::uintptr_t return_slot();

    // Removes all hooks of this module (every mod DLL has its own list) and
    // waits until no thread is inside a callback any more. Afterwards the
    // DLL may be unloaded. Returns the number of removed hooks.
    static std::size_t remove_all(unsigned timeout_ms = 2000);

    // true if no thread is currently inside a callback of this module.
    static bool idle();
};

}  // namespace sw
