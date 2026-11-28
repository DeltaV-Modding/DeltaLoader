// game.hpp - every function of the game, found by name.
//
// One entry point for everything that has a name in the mapping: the 194
// Lua functions ("server.getPlayers") and the functions whose name was
// proven from the code ("c_ui_main_menu_default_view_tick"). No address,
// no RVA, no pointer.
//
//   #include "sw/core/game.hpp"
//
//   auto fn = sw::game::function("c_ui_main_menu_default_view_tick");
//   if (fn) fn.on_call(&my_callback, nullptr, error);   // run code when it is called
//   fn.call<void>(arg1, arg2);                           // call it yourself
//
// What a name can and cannot give:
//   * on_call: the callback runs BEFORE the original code; it cannot change
//     the result or the arguments.
//   * call<R>(args...): the mod states the signature. The mapping proves
//     the NAME and the address of a function, not its parameter list, so
//     the call is unchecked. Use sw/protos.hpp where a signature is proven.
//   * Lua functions need a prepared Lua stack and cannot be called this way.
//
// Fields of objects: sw::Obj::get / set (sw/obj.hpp).
// Objects of a class: sw::api::objects("c_scene_object").
// Events: sw::events::on("onTick", ...).
// Main menu: sw::ui::main_menu (sw/ui.hpp).
#pragma once

#include "sw/core/hook.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace sw::game {

class Function;
Function function(std::string_view name);

class Function {
public:
    Function() = default;

    explicit operator bool() const noexcept { return address_ != 0; }
    std::string_view name() const noexcept { return name_; }
    bool is_lua() const noexcept { return lua_; }

    // Run the callback whenever the game calls this function.
    bool on_call(HookCallback callback, void* user, std::string& error) const;
    bool remove_call(HookCallback callback, void* user, std::string& error) const;

    // Replace the function: the callback decides whether the original code
    // runs, and the value it writes is then the result of the function.
    // The value is 64 bit wide - a function that returns a float or a
    // double has to put it into that value itself.
    // A Lua function cannot be replaced: its result belongs to the Lua
    // stack.
    bool replace(ReplaceCallback callback, void* user, std::string& error) const;
    bool remove_replace(ReplaceCallback callback, void* user, std::string& error) const;

    // Calls the function. The caller states the signature; it is NOT
    // checked. Returns a default value if the function is not valid.
    template <typename R, typename... Args>
    R call(Args... args) const {
        if (!address_) return R();
        return reinterpret_cast<R (*)(Args...)>(address_)(args...);
    }

private:
    friend Function function(std::string_view name);
    std::string name_;
    std::uintptr_t address_ = 0;
    bool lua_ = false;
};

// The names of all functions that begin with the prefix ("server.",
// "c_ui_"). An empty prefix lists everything.
std::vector<std::string> functions(std::string_view prefix = {});

}  // namespace sw::game
