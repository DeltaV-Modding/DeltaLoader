// sdk_testmod - a DLL for swsdk_test: it exports what SW_MOD exports for the SDK services (swmod_name, swmod_status,
// swmod_service) without starting a mod thread, sets a status and offers a service when it is loaded (REPORT 3.232).

#include "sw/services/mod_status.hpp"
#include "sw/services/services.hpp"

#include <windows.h>

namespace {
struct AddV2 {
    int (*add)(int, int);
    int version_marker;
};
int add(int a, int b) { return a + b; }
const AddV2 kAdd{&add, 2};
}  // namespace

extern "C" __declspec(dllexport) const char* swmod_name() { return "sdk_testmod"; }
extern "C" __declspec(dllexport) int swmod_status(void* block, unsigned size) {
    return sw::mod_status::detail::export_status(block, size);
}
extern "C" __declspec(dllexport) const void* swmod_service(const char* name, unsigned min_version, unsigned* version) {
    return sw::services::detail::export_service(name, min_version, version);
}

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        sw::mod_status::set(sw::mod_status::Level::problem, "runs with %d of %d features", 1, 2);
        sw::mod_status::feature("clouds", sw::mod_status::Level::ok, "on");
        sw::mod_status::feature("rain", sw::mod_status::Level::blocked, "the rain field was not found");
        sw::services::provide("test.add", 2, &kAdd);
    }
    return TRUE;
}
