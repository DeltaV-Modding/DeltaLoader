#include "sw/world/trees.hpp"

#include "sw/core/runtime.hpp"

#include <windows.h>

#include <atomic>
#include <cctype>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace sw::trees {

namespace {

struct Rule {
    bool is_tile;
    int a, b;
    Kind kind;
};

struct Table {
    std::vector<Rule> rules;
};

constexpr std::size_t kMaxRules = 4096;

std::mutex g_edit;                           // writers of the rule table
std::atomic<const Table*> g_table{nullptr};  // read by the draw thread; a replaced table is never freed (a draw may read it)

bool valid(Kind kind) {
    const int k = static_cast<int>(kind);
    return k >= 0 && k < 3 + kCustomKinds;
}

bool put(bool is_tile, int a, int b, Kind kind) {
    if (!valid(kind)) return false;
    std::lock_guard<std::mutex> lock(g_edit);
    const Table* old = g_table.load();
    auto* next = new Table();
    if (old) next->rules = old->rules;
    for (auto& r : next->rules) {
        if (r.is_tile == is_tile && r.a == a && r.b == b) {
            r.kind = kind;
            g_table.store(next);
            return true;
        }
    }
    if (next->rules.size() >= kMaxRules) {
        delete next;
        return false;
    }
    next->rules.push_back(Rule{is_tile, a, b, kind});
    g_table.store(next);
    return true;
}

bool drop(bool is_tile, int a, int b) {
    std::lock_guard<std::mutex> lock(g_edit);
    const Table* old = g_table.load();
    if (!old) return false;
    auto* next = new Table();
    bool found = false;
    for (const auto& r : old->rules) {
        if (r.is_tile == is_tile && r.a == a && r.b == b) found = true;
        else next->rules.push_back(r);
    }
    if (!found) {
        delete next;
        return false;
    }
    g_table.store(next);
    return true;
}

}  // namespace

bool set_tile(int gx, int gz, Kind kind) { return put(true, gx, gz, kind); }
bool set_chunk(int cx, int cz, Kind kind) { return put(false, cx, cz, kind); }
bool clear_tile(int gx, int gz) { return drop(true, gx, gz); }
bool clear_chunk(int cx, int cz) { return drop(false, cx, cz); }

void clear_rules() {
    std::lock_guard<std::mutex> lock(g_edit);
    g_table.store(nullptr);
}

std::size_t rule_count() {
    const Table* t = g_table.load();
    return t ? t->rules.size() : 0;
}

Kind resolve(Kind original, int cx, int cz) {
    if (!valid(original)) return original;
    const Table* t = g_table.load();
    if (!t) return original;
    const int gx = tile_of_chunk(cx), gz = tile_of_chunk(cz);
    bool any = false;
    Kind want = original;
    for (const Rule& r : t->rules) {   // the last matching rule wins
        if (r.is_tile ? (r.a == gx && r.b == gz) : (r.a == cx && r.b == cz)) {
            want = r.kind;
            any = true;
        }
    }
    if (!any) return original;
    if (want == Kind::burnt) return Kind::burnt;      // forces the dead mesh
    if (original == Kind::burnt) return original;     // a forest fire is never undone
    return want;
}

#if defined(_WIN64)

namespace {

// The 35 bytes of both places, and the instruction after them.
const std::uint8_t kOriginal[kSiteBytes] = {
    0x49, 0x63, 0x87, 0xf8, 0x00, 0x00, 0x00,   // movsxd rax, dword [r15 + 0xf8]
    0x48, 0x8d, 0x0c, 0x40,                     // lea rcx, [rax + rax*2]
    0x49, 0x63, 0x87, 0xfc, 0x00, 0x00, 0x00,   // movsxd rax, dword [r15 + 0xfc]
    0x48, 0x03, 0xc8,                           // add rcx, rax
    0x48, 0x8b, 0x45, 0xf0,                     // mov rax, [rbp - 0x10]
    0x48, 0x8d, 0x04, 0xc8,                     // lea rax, [rax + rcx*8]
    0x48, 0x05, 0xc0, 0x01, 0x00, 0x00};        // add rax, 0x1c0
const std::uint8_t kAfter[3] = {0x48, 0x8b, 0xc8};   // mov rcx, rax

constexpr std::uint32_t kSites[2] = {kRvaSiteFoliage, kRvaSiteSecond};

std::uint8_t* g_stub[2] = {nullptr, nullptr};
std::uint8_t g_saved[2][kSiteBytes];
bool g_patched[2] = {false, false};

constexpr std::size_t kSeenMax = 512;
std::mutex g_seen_mutex;
ChunkSeen g_seen[kSeenMax];
std::atomic<std::size_t> g_seen_count{0};
std::atomic<double> g_origin_x{0.0}, g_origin_z{0.0};   // see set_origin

constexpr std::size_t kSampleMax = 24;
std::mutex g_sample_mutex;
ElementSample g_samples[kSampleMax];
std::atomic<std::size_t> g_sample_count{0};

void note_element(const std::uint8_t* el, int kind, int lod) {
    if (g_sample_count.load(std::memory_order_relaxed) >= kSampleMax) return;
    std::lock_guard<std::mutex> lock(g_sample_mutex);
    const std::size_t n = g_sample_count.load();
    if (n >= kSampleMax) return;
    const auto address = reinterpret_cast<std::uintptr_t>(el);
    for (std::size_t i = 0; i < n; ++i)
        if (g_samples[i].address == address) return;
    ElementSample& e = g_samples[n];
    e.address = address;
    e.kind = kind;
    e.lod = lod;
    std::memcpy(e.q, el, sizeof(e.q));
    g_sample_count.store(n + 1);
}

void note_chunk(int cx, int cz, int kind, int lod, int drawn) {
    if (g_seen_count.load(std::memory_order_relaxed) >= kSeenMax) return;
    std::lock_guard<std::mutex> lock(g_seen_mutex);
    const std::size_t n = g_seen_count.load();
    for (std::size_t i = 0; i < n; ++i)
        if (g_seen[i].cx == cx && g_seen[i].cz == cz && g_seen[i].kind == kind) return;
    if (n >= kSeenMax) return;
    g_seen[n] = ChunkSeen{cx, cz, kind, lod, drawn};
    g_seen_count.store(n + 1);
}

// ---- kinds of our own ---------------------------------------------------------------------------
// The game loads its nine tree meshes in 0x6b20c0 (rcx = the mesh library, rdx and r8 = what its loader needs): for every mesh it makes an
// mm_string with the name (0x17b4a0), calls the loader 0x20f8a0(r8, rdx, name, &slot) and frees the string (0x17b520). The same call for our
// own names, into our own slots, is made from a hook on 0x6b20c0 (it runs on the same thread with the same arguments, before the game's
// own loads). A slot is the address the draw code is given; the game reads the mesh from it.
constexpr std::uint32_t kRvaLibraryLoad = 0x6b20c0, kRvaLoader = 0x20f8a0, kRvaStringMake = 0x17b4a0, kRvaStringFree = 0x17b520;
constexpr std::size_t kNameMax = 64;
char g_custom_base[kCustomKinds][kNameMax] = {};
std::uintptr_t g_custom_slots[kCustomKinds * 3] = {};   // filled by the game's loader
std::atomic<int> g_custom_loaded{0};
bool g_custom_hooked = false;
std::atomic<std::uintptr_t> g_library{0};

std::uintptr_t custom_slot(int kind, int lod) {
    const int index = kind - 3;
    if (index < 0 || index >= kCustomKinds || lod < 0 || lod > 2) return 0;
    for (int l = 0; l < 3; ++l)
        if (g_custom_slots[index * 3 + l] == 0) return 0;   // all three meshes or none
    return reinterpret_cast<std::uintptr_t>(&g_custom_slots[index * 3 + lod]);
}

using StringMake = void* (*)(void*, const char*);
using StringFree = void (*)(void*);
using Loader = void* (*)(void*, void*, void*, void*);

void on_library_load(void*, void*) {
    auto& rt = sw::Runtime::get();
    const std::uint64_t context = sw::Hook::arg(1), manager = sw::Hook::arg(2);
    if (!context || !manager) return;
    auto make = reinterpret_cast<StringMake>(rt.address(kRvaStringMake));
    auto free_string = reinterpret_cast<StringFree>(rt.address(kRvaStringFree));
    auto load = reinterpret_cast<Loader>(rt.address(kRvaLoader));
    if (!make || !free_string || !load) return;
    g_library.store(static_cast<std::uintptr_t>(sw::Hook::arg(0)));
    int loaded = 0;
    for (int k = 0; k < kCustomKinds; ++k) {
        if (!g_custom_base[k][0]) continue;
        static const char* const suffix[3] = {".mesh", "_lod_1.mesh", "_lod_2.mesh"};
        for (int l = 0; l < 3; ++l) {
            char path[160];
            std::snprintf(path, sizeof(path), "meshes/trees/%s%s", g_custom_base[k], suffix[l]);
            alignas(16) std::uint8_t name[64] = {};   // an mm_string (16 bytes in the game's own frame; more room for safety)
            make(name, path);
            load(reinterpret_cast<void*>(manager), reinterpret_cast<void*>(context), name, &g_custom_slots[k * 3 + l]);
            free_string(name);
        }
        ++loaded;
    }
    g_custom_loaded.store(loaded);
}

// The code of the four game functions is what this was made for (v1.15.27): the first bytes are checked.
bool custom_code_matches() {
    struct Check {
        std::uint32_t rva;
        std::uint8_t bytes[12];
    };
    static const Check checks[] = {
        {kRvaLibraryLoad, {0x48, 0x89, 0x5c, 0x24, 0x10, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55}},
        {kRvaLoader, {0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x54, 0x24, 0x10, 0x55, 0x56}},
        {kRvaStringMake, {0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x20, 0x33, 0xc0}},
        {kRvaStringFree, {0x40, 0x53, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b, 0xd9, 0x48, 0x8b, 0x09}},
    };
    auto& rt = sw::Runtime::get();
    for (const Check& c : checks) {
        const void* at = rt.at_rva(c.rva);
        if (!at || !rt.readable(at, sizeof(c.bytes)) || std::memcmp(at, c.bytes, sizeof(c.bytes)) != 0) return false;
    }
    return true;
}

// Called by the stub instead of the game's formula. el = the draw element (r15), library = the mesh library.
extern "C" std::uintptr_t sw_trees_choose_slot(const std::uint8_t* el, std::uintptr_t library) {
    std::int32_t kind = 0, lod = 0;
    std::memcpy(&kind, el + kOffElementKind, 4);
    std::memcpy(&lod, el + kOffElementLod, 4);
    std::int32_t drawn = kind;
    if (kind >= 0 && kind <= 2 && lod >= 0 && lod <= 2) {   // anything else: exactly what the game would do
        // the chunk is the one that holds the centre of the bounding box of the element (world metres)
        double lo[3], hi[3];
        std::memcpy(lo, el + kOffElementBoxMin, sizeof(lo));
        std::memcpy(hi, el + kOffElementBoxMax, sizeof(hi));
        const bool plausible_box = std::isfinite(lo[0]) && std::isfinite(lo[2]) && std::isfinite(hi[0]) && std::isfinite(hi[2]) &&
                                   hi[0] >= lo[0] && hi[2] >= lo[2] && std::fabs(lo[0]) < 5.0e6 && std::fabs(lo[2]) < 5.0e6 &&
                                   std::fabs(hi[0]) < 5.0e6 && std::fabs(hi[2]) < 5.0e6;
        if (plausible_box) {
            const int cx = chunk_of_metres((lo[0] + hi[0]) * 0.5 + g_origin_x.load()), cz = chunk_of_metres((lo[2] + hi[2]) * 0.5 + g_origin_z.load());
            drawn = static_cast<std::int32_t>(resolve(static_cast<Kind>(kind), cx, cz));
            note_chunk(cx, cz, kind, lod, drawn);
        }
        note_element(el, kind, lod);
    }
    if (drawn >= 3) {   // a kind of our own: the address of our slot, if its mesh is loaded; else what the game wanted
        const std::uintptr_t slot = custom_slot(drawn, lod);
        if (slot) return slot;
        drawn = kind;
    }
    return library + kLibrarySlotsOffset + (static_cast<std::uintptr_t>(drawn) * 3 + static_cast<std::uintptr_t>(lod)) * 8;
}

std::uint8_t* alloc_near(std::uintptr_t base) {
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    const std::uintptr_t gran = si.dwAllocationGranularity;
    for (std::uintptr_t at = base + 0x10000000; at < base + 0x60000000; at += gran * 16) {
        void* p = VirtualAlloc(reinterpret_cast<void*>(at), 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
        if (p) return static_cast<std::uint8_t*>(p);
    }
    return nullptr;
}

bool same_bytes(const void* at, const std::uint8_t* want, std::size_t n) {
    return sw::Runtime::get().readable(at, n) && std::memcmp(at, want, n) == 0;
}

bool fits_rel32(std::intptr_t rel) {
    return rel >= INT32_MIN && rel <= INT32_MAX;
}

bool patch_site(int i) {
    auto& rt = sw::Runtime::get();
    auto* site = const_cast<std::uint8_t*>(static_cast<const std::uint8_t*>(rt.at_rva(kSites[i])));
    if (!site || !same_bytes(site, kOriginal, kSiteBytes) || !same_bytes(site + kSiteBytes, kAfter, sizeof(kAfter)))
        return false;
    std::uint8_t* stub = alloc_near(rt.base());
    if (!stub) return false;

    std::uint8_t* p = stub;
    *p++ = 0x49; *p++ = 0x8b; *p++ = 0xcf;                  // mov rcx, r15
    *p++ = 0x48; *p++ = 0x8b; *p++ = 0x55; *p++ = 0xf0;     // mov rdx, [rbp - 0x10]
    *p++ = 0x48; *p++ = 0xb8;                               // mov rax, imm64
    const auto fn = reinterpret_cast<std::uintptr_t>(&sw_trees_choose_slot);
    std::memcpy(p, &fn, 8);
    p += 8;
    *p++ = 0xff; *p++ = 0xd0;                               // call rax
    *p++ = 0xe9;                                            // jmp to the instruction after the 35 bytes
    const auto resume = reinterpret_cast<std::intptr_t>(site) + static_cast<std::intptr_t>(kSiteBytes);
    const auto back = resume - (reinterpret_cast<std::intptr_t>(p) + 4);
    const auto jump = reinterpret_cast<std::intptr_t>(stub) - (reinterpret_cast<std::intptr_t>(site) + 5);
    if (!fits_rel32(back) || !fits_rel32(jump)) {
        VirtualFree(stub, 0, MEM_RELEASE);
        return false;
    }
    const auto back32 = static_cast<std::int32_t>(back);
    std::memcpy(p, &back32, 4);
    FlushInstructionCache(GetCurrentProcess(), stub, 64);

    std::memcpy(g_saved[i], site, kSiteBytes);
    std::uint8_t patch[kSiteBytes];
    std::memset(patch, 0x90, sizeof(patch));
    patch[0] = 0xe9;
    const auto jump32 = static_cast<std::int32_t>(jump);
    std::memcpy(patch + 1, &jump32, 4);
    if (!rt.write_bytes(site, patch, sizeof(patch))) {
        VirtualFree(stub, 0, MEM_RELEASE);
        return false;
    }
    g_stub[i] = stub;
    g_patched[i] = true;
    return true;
}

}  // namespace

void set_origin(double x, double z) {
    if (!std::isfinite(x) || !std::isfinite(z) || std::fabs(x) > 5.0e6 || std::fabs(z) > 5.0e6) return;
    g_origin_x.store(x);
    g_origin_z.store(z);
}

bool set_custom_kind(Kind kind, const char* base) {
    const int index = static_cast<int>(kind) - 3;
    if (index < 0 || index >= kCustomKinds || !base || !base[0] || std::strlen(base) >= kNameMax) return false;
    for (const char* p = base; *p; ++p)
        if (!std::isalnum(static_cast<unsigned char>(*p)) && *p != '_' && *p != '-') return false;
    auto& rt = sw::Runtime::get();
    if (!rt.attached() || !custom_code_matches()) return false;
    std::memcpy(g_custom_base[index], base, std::strlen(base) + 1);
    if (!g_custom_hooked) {
        std::string error;
        if (rt.hook_rva(kRvaLibraryLoad, &on_library_load, nullptr, error) != sw::HookStatus::ok) {
            g_custom_base[index][0] = 0;
            return false;
        }
        g_custom_hooked = true;
    }
    return true;
}

int custom_kinds_loaded() {
    return g_custom_loaded.load();
}

std::size_t custom_describe(char* out, std::size_t capacity) {
    if (!out || capacity < 64) return 0;
    auto& rt = sw::Runtime::get();
    std::size_t at = 0;
    auto line = [&](const char* label, std::uintptr_t slot_address) {
        std::uintptr_t value = 0;
        if (!slot_address || !rt.readable(reinterpret_cast<const void*>(slot_address), 8)) return;
        std::memcpy(&value, reinterpret_cast<const void*>(slot_address), 8);
        unsigned long long q[8] = {};
        if (value && rt.readable(reinterpret_cast<const void*>(value), sizeof(q))) std::memcpy(q, reinterpret_cast<const void*>(value), sizeof(q));
        const int n = std::snprintf(out + at, capacity - at, "%s slot %llx -> %llx:", label, static_cast<unsigned long long>(slot_address), static_cast<unsigned long long>(value));
        if (n < 0) return;
        at += static_cast<std::size_t>(n);
        for (int i = 0; i < 8 && at + 24 < capacity; ++i) at += static_cast<std::size_t>(std::snprintf(out + at, capacity - at, " %llx", q[i]));
        if (at + 2 < capacity) out[at++] = '|';
    };
    const std::uintptr_t library = g_library.load();
    for (int k = 0; k < kCustomKinds; ++k)
        if (g_custom_base[k][0])
            for (int l = 0; l < 3; ++l) line("custom", reinterpret_cast<std::uintptr_t>(&g_custom_slots[k * 3 + l]));
    if (library)
        for (int l = 0; l < 3; ++l) line("game fir", library + slot_offset(Kind::fir, l));
    out[at < capacity ? at : capacity - 1] = 0;
    return at;
}

bool watch() {
    if (!sw::Runtime::get().attached()) return false;
    if (g_patched[0] && g_patched[1]) return true;
    for (int i = 0; i < 2; ++i) {
        if (g_patched[i]) continue;
        if (!patch_site(i)) {
            unwatch();   // both places or none: the second pass would draw another kind than the first
            return false;
        }
    }
    return true;
}

void unwatch() {
    if (g_custom_hooked) {
        std::string error;
        sw::Runtime::get().unhook(reinterpret_cast<std::uintptr_t>(sw::Runtime::get().at_rva(kRvaLibraryLoad)), &on_library_load, nullptr, error);
        g_custom_hooked = false;
    }
    auto& rt = sw::Runtime::get();
    for (int i = 0; i < 2; ++i) {
        if (!g_patched[i]) continue;
        auto* site = const_cast<std::uint8_t*>(static_cast<const std::uint8_t*>(rt.at_rva(kSites[i])));
        if (site) rt.write_bytes(site, g_saved[i], kSiteBytes);
        g_patched[i] = false;   // the stub stays allocated
    }
}

bool active() { return g_patched[0] && g_patched[1]; }

std::size_t element_samples(ElementSample* out, std::size_t max) {
    std::lock_guard<std::mutex> lock(g_sample_mutex);
    const std::size_t n = g_sample_count.load() < max ? g_sample_count.load() : max;
    for (std::size_t i = 0; i < n && out; ++i) out[i] = g_samples[i];
    return n;
}

std::size_t chunk_seen(ChunkSeen* out, std::size_t max) {
    std::lock_guard<std::mutex> lock(g_seen_mutex);
    const std::size_t n = g_seen_count.load() < max ? g_seen_count.load() : max;
    for (std::size_t i = 0; i < n && out; ++i) out[i] = g_seen[i];
    return n;
}

#else  // 32 bit build: only the rule table

bool watch() { return false; }
bool set_custom_kind(Kind, const char*) { return false; }
int custom_kinds_loaded() { return 0; }
std::size_t custom_describe(char*, std::size_t) { return 0; }
void unwatch() {}
bool active() { return false; }
std::size_t chunk_seen(ChunkSeen*, std::size_t) { return 0; }
std::size_t element_samples(ElementSample*, std::size_t) { return 0; }

#endif

}  // namespace sw::trees
