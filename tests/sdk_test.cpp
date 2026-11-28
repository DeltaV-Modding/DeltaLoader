// sdk_test - the SDK capabilities of todo D without a game (REPORT 3.232): mod status across DLLs (D1), settings and storage
// (D2), task queues (D3), dependencies and services across DLLs (D4), peer messages on a fake ring (D5), the UI toolkit (D6),
// diagnostics (D7). Argument 1: the path of sdk_testmod.dll; argument 2 (optional): a folder for the PNG of the UI test.

#include "sw/services/diagnostics.hpp"
#include "sw/services/mod_status.hpp"
#include "sw/services/mod_store.hpp"
#include "sw/net/net_blocks.hpp"
#include "sw/net/peer.hpp"
#include "sw/services/services.hpp"
#include "sw/services/tasks.hpp"
#include "sw/ui/ui_kit.hpp"

#include <windows.h>
#include <objidl.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include <gdiplus.h>

namespace fs = std::filesystem;

namespace {

int g_bad = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    g_bad += ok ? 0 : 1;
}

struct AddV2 {
    int (*add)(int, int);
    int version_marker;
};
int mul(int a, int b) { return a * b; }

bool save_png(const sw::panel::Image& image, const std::wstring& path) {
    using namespace Gdiplus;
    Bitmap bmp(image.width, image.height, image.width * 4, PixelFormat32bppARGB,
               reinterpret_cast<BYTE*>(const_cast<std::uint32_t*>(image.pixels.data())));
    UINT n = 0, size = 0;
    GetImageEncodersSize(&n, &size);
    std::vector<std::uint8_t> buf(size);
    auto* codecs = reinterpret_cast<ImageCodecInfo*>(buf.data());
    GetImageEncoders(n, size, codecs);
    for (UINT i = 0; i < n; ++i)
        if (std::wstring(codecs[i].MimeType) == L"image/png") return bmp.Save(path.c_str(), &codecs[i].Clsid, nullptr) == Ok;
    return false;
}

}  // namespace

int main(int argc, char** argv) {
    namespace ms = sw::mod_status;
    // ---- D1 + D4 across a DLL ----
    HMODULE dll = argc > 1 ? LoadLibraryA(argv[1]) : nullptr;
    check(dll != nullptr, "sdk_testmod.dll loads");
    ms::Report r;
    check(ms::query("sdk_testmod", r), "D1: the status of another mod is found by its name");
    check(r.level == ms::Level::problem && r.worst == ms::Level::blocked && r.features.size() == 2 && r.message == "runs with 1 of 2 features",
          "D1: level, message and features come across the DLL boundary; the worst feature decides the colour");
    check(ms::line(r) == "sdk_testmod: blocked - runs with 1 of 2 features (2 features, 1 not ok)", "D1: one line for a label");
    ms::set(ms::Level::ok, "test %d", 7);
    ms::feature("a", ms::Level::ok, "x");
    ms::feature("a", ms::Level::problem, "y");
    auto own = ms::snapshot();
    check(own.feature_count == 1 && ms::overall(own) == ms::Level::problem && std::strcmp(own.message, "test 7") == 0,
          "D1: a feature of the same name is replaced; overall() is the worst");
    for (int i = 0; i < 20; ++i) ms::feature(("f" + std::to_string(i)).c_str(), ms::Level::ok, "");
    check(ms::snapshot().feature_count == ms::kMaxFeatures, "D1: at most 16 features");
    {   // an older reader with a smaller block gets only what fits
        std::vector<unsigned char> older(offsetof(ms::Block, features) + sizeof(ms::BlockFeature) * 2, 0);
        check(ms::detail::export_status(older.data(), static_cast<unsigned>(older.size())) == 1 &&
                  reinterpret_cast<ms::Block*>(older.data())->feature_count == 2,
              "D1: a smaller block of an older reader is filled without overflow");
    }
    std::uint32_t version = 0;
    const auto* add = sw::services::get_as<AddV2>("test.add", 1, &version);
    check(add && version == 2 && add->add(2, 3) == 5, "D4: a service of another DLL is found and called (version 2 >= 1)");
    check(!sw::services::get("test.add", 3), "D4: a service older than asked for is not given");
    check(sw::services::loaded("sdk_testmod") && sw::services::require("sdk_testmod", 500), "D4: require() finds a loaded provider");
    const DWORD t0 = GetTickCount();
    check(!sw::services::require("not_there", 300) && GetTickCount() - t0 >= 250, "D4: require() of a missing mod waits and fails");
    check(ms::snapshot().level == static_cast<std::int32_t>(ms::Level::blocked), "D4: a failed require() blocks the mod with the reason");
    static const AddV2 mine{&mul, 1};
    check(sw::services::provide("test.mul", 1, &mine) && sw::services::detail::export_service("test.mul", 1, nullptr) == &mine,
          "D4: provide() and the export of this module");
    sw::services::withdraw("test.mul");
    check(!sw::services::detail::export_service("test.mul", 0, nullptr), "D4: withdraw()");

    // ---- D2 ----
    const fs::path root = fs::temp_directory_path() / ("swsdk_" + std::to_string(GetCurrentProcessId()));
    fs::remove_all(root);
    sw::mod_store::set_root(root);
    sw::mod_store::set_mod("store_test");
    check(sw::mod_store::folder() == root / "store_test" && fs::is_directory(root / "store_test"), "D2: the mod's folder");
    {
        sw::mod_store::Settings s("settings.ini", 2);
        s.add_int("max_lights", 32, 1, 512);
        s.add_bool("shadows", true);
        s.add_float("range", 250.0, 10.0, 5000.0);
        s.add_text("name", "x", 8);
        s.on_migrate([](int from, std::map<std::string, std::string>& v) {
            if (from < 2 && v.count("lights")) {
                v["max_lights"] = v["lights"];
                v.erase("lights");
            }
        });
        check(s.load() == 4 && s.get_int("max_lights") == 32 && s.get_bool("shadows"), "D2: without a file every value is its default");
        std::string error;
        check(sw::mod_store::write_atomic(s.path(), "# format=1\nlights=9999\nshadows=nope\nrange=12.5\nname=abcdefghijk\nfuture=1\n", error),
              "D2: an atomic write");
        const int bad = s.load();
        check(s.file_format() == 1 && s.get_int("max_lights") == 512 && s.get_bool("shadows") && s.get_float("range") == 12.5 &&
                  s.get_text("name") == "abcdefgh" && bad == 3,
              "D2: migration of an old key, a clamped value, a bad value -> default, a cut text (3 counted)");
        check(s.text().find("future=1") != std::string::npos && s.text().rfind("# format=2", 0) == 0, "D2: unknown keys are kept, the new format is written");
        check(s.set_int("max_lights", 0) && s.get_int("max_lights") == 1 && !s.set_bool("max_lights", true), "D2: set_* clamps and checks the type");
        s.save_async();
        s.save_async();
        sw::mod_store::flush();
        std::string back;
        check(sw::mod_store::read_file(s.path(), back) && back.find("max_lights=1") != std::string::npos && !fs::exists(s.path().wstring() + L".tmp"),
              "D2: save_async() writes on the worker thread; no .tmp is left");
        sw::mod_store::shutdown();
    }

    // ---- D3 ----
    {
        using sw::tasks::Queue;
        static int ran = 0, rep = 0;
        auto h1 = sw::tasks::post(Queue::game, [](void*) { ++ran; }, nullptr);
        auto h2 = sw::tasks::post(Queue::game, [](void*) { ++ran; }, nullptr, 2);
        auto h3 = sw::tasks::every(Queue::game, [](void*) { ++rep; }, &rep, 3);
        sw::tasks::pump(Queue::game);
        check(ran == 1, "D3: a task runs at the next pump, a delayed one waits");
        sw::tasks::pump(Queue::game);
        sw::tasks::pump(Queue::game);
        check(ran == 2 && rep == 1, "D3: the delayed task after 2 frames, the repeating one every 3rd");
        for (int i = 0; i < 6; ++i) sw::tasks::pump(Queue::game);
        check(rep == 3 && sw::tasks::cancel(h3) && !sw::tasks::cancel(h1), "D3: it repeats until cancelled; a finished task cannot be cancelled");
        (void)h2;
        int ctx_ran = 0;
        sw::tasks::post(Queue::render, [](void* c) { ++*static_cast<int*>(c); }, &ctx_ran);
        sw::tasks::cancel_context(&ctx_ran);
        sw::tasks::pump(Queue::render);
        check(ctx_ran == 0, "D3: cancel_context() removes the tasks of a context");
        int accepted = 0;
        for (std::size_t i = 0; i < sw::tasks::kCapacity + 10; ++i) accepted += sw::tasks::post(Queue::render, [](void*) {}, nullptr) ? 1 : 0;
        const auto st = sw::tasks::stats(Queue::render);
        check(accepted == static_cast<int>(sw::tasks::kCapacity) && st.rejected == 10, "D3: a full queue refuses and counts it");
        sw::tasks::pump(Queue::render);
        sw::tasks::set_budget_ms(Queue::game, 1.0);
        sw::tasks::post(Queue::game, [](void*) { Sleep(5); }, nullptr);
        sw::tasks::pump(Queue::game);
        check(sw::tasks::stats(Queue::game).over_budget == 1, "D3: a slow task is counted as over budget");
        std::thread other([] { for (int i = 0; i < 50; ++i) sw::tasks::post(sw::tasks::Queue::game, [](void*) { ++ran; }, nullptr); });
        other.join();
        sw::tasks::pump(Queue::game);
        check(ran == 52, "D3: tasks posted from another thread run on the pumping thread");
    }

    // ---- D5 ----
    {
        namespace pr = sw::peer;
        pr::testing::reset();
        static std::string got;
        static bool from_server = false;
        static const void* conn = nullptr;
        // the server learns two connections (two rings) from bundles it reads
        void* slots[2] = {};
        pr::testing::Ring ring_a{slots, 2, 0, 0}, ring_b{slots, 2, 0, 0};
        std::vector<std::uint8_t> empty(32, 0);
        pr::testing::set_side(true);
        pr::testing::Stream rs{nullptr, empty.data(), 32, 0};
        pr::testing::after_read(&ring_a, &rs);
        pr::testing::after_read(&ring_b, &rs);
        check(pr::send("test.hello", "hi", 2) && pr::stats().connections == 2, "D5: the server sends to every connection it knows");
        check(!pr::send("test.big", std::string(pr::kMaxPayload + 1, 'x').data(), pr::kMaxPayload + 1), "D5: a message over 1024 bytes is refused");
        std::vector<std::uint8_t> packet(4096, 0);
        pr::testing::Stream ws{nullptr, packet.data(), 4096, 1};
        pr::testing::after_write(&ring_a, &ws);
        const std::size_t n = static_cast<std::size_t>(ws.cursor - packet.data());
        check(n > 12, "D5: the message goes behind the bundle of connection A");
        // the player's game reads it
        pr::testing::set_side(false);
        pr::on_message("test.hello", [](const pr::Message& m, void*) {
            got.assign(reinterpret_cast<const char*>(m.data), m.size);
            from_server = m.from_server;
        }, nullptr);
        pr::testing::Stream rp{nullptr, packet.data(), static_cast<std::uint32_t>(n), 0};
        pr::testing::after_read(&ring_a, &rp);
        check(got == "hi" && from_server && rp.cursor == packet.data(), "D5: the player gets it, marked as from the server, the stream left as it is");
        // the player answers, the server replies to that connection only
        check(pr::send("test.hello", "back", 4), "D5: the player sends to the server");
        std::vector<std::uint8_t> up(4096, 0);
        pr::testing::Stream wu{nullptr, up.data(), 4096, 1};
        pr::testing::after_write(&ring_a, &wu);
        pr::testing::set_side(true);
        pr::on_message("test.hello", [](const pr::Message& m, void*) {
            got.assign(reinterpret_cast<const char*>(m.data), m.size);
            from_server = m.from_server;
            conn = m.connection;
        }, nullptr);
        pr::testing::Stream ru{nullptr, up.data(), static_cast<std::uint32_t>(wu.cursor - up.data()), 0};
        pr::testing::after_read(&ring_b, &ru);
        check(got == "back" && !from_server && conn == &ring_b, "D5: the server gets it, from a player, with the connection it came in");
        // a block of the handshake in front of ours does not hide it
        std::vector<std::uint8_t> two(16, 0);
        const std::uint32_t mh = sw::net_blocks::kMagicHandshake;
        std::memcpy(two.data(), &mh, 4);
        two.insert(two.end(), up.begin(), up.begin() + (wu.cursor - up.data()));
        got.clear();
        pr::testing::Stream r2{nullptr, two.data(), static_cast<std::uint32_t>(two.size()), 0};
        pr::testing::after_read(&ring_b, &r2);
        check(got == "back", "D5: the peer block is found behind a handshake block");
        two[30] ^= 0xff;   // a payload byte of the peer block (16 handshake + 8 header + 6)
        got.clear();
        pr::testing::Stream r3{nullptr, two.data(), static_cast<std::uint32_t>(two.size()), 0};
        pr::testing::after_read(&ring_b, &r3);
        check(got.empty() && pr::stats().bad_blocks == 1, "D5: a damaged block is refused and counted");
    }

    // ---- D6 ----
    {
        sw::ui_kit::Window w("SDK test");
        static int clicks = 0;
        static bool toggled = false;
        auto& col = w.root();
        col.label("Settings", true);
        col.label("Physics step");
        auto& row = col.row();
        row.button("60 Hz", [] { ++clicks; });
        row.toggle("Sleep far vehicles", false, [](bool on) { toggled = on; });
        const auto img = w.render(1280, 720);
        check(img.width == 1280 && img.pixels.size() == 1280u * 720u, "D6: a window is drawn");
        if (argc > 2) save_png(img, (fs::path(argv[2]) / "ui_kit.png").wstring());
        // click the button and the toggle where the layout put them: the row is the third child, its children are placed
        double bx = 0, by = 0;
        for (int y = 200; y < 520 && clicks == 0; y += 3)
            for (int x = 400; x < 900 && clicks == 0; x += 3)
                if (!w.close_box().contains(x, y) && w.click(x, y) && clicks) { bx = x; by = y; }
        check(clicks == 1, "D6: a click on the button calls it");
        for (int x = static_cast<int>(bx) + 60; x < 1100 && !toggled; x += 3)
            if (!w.close_box().contains(x, by)) w.click(x, by);
        check(toggled, "D6: a click on the toggle switches it");
        check(w.is_open(), "D6: the window is open until closed");
        const auto cb = w.close_box();
        w.click(cb.x + cb.w / 2, cb.y + cb.h / 2);
        check(!w.is_open(), "D6: the close button closes it");
    }

    // ---- D7 ----
    {
        const auto rep = sw::diagnostics::collect();
        const auto js = sw::diagnostics::json(rep);
        check(!rep.attached && rep.mods.size() >= 1 && js.find("\"sdk_testmod\"") != std::string::npos && js.find("\"render_queue\"") != std::string::npos,
              "D7: the report holds the runtime, every mod with its status and the queues");
        const fs::path out = root / "diag.json";
        std::string back;
        check(sw::diagnostics::write_json(rep, out) && sw::mod_store::read_file(out, back) && back == js, "D7: written as JSON");
        std::printf("%s\n", sw::diagnostics::text(rep).c_str());
    }
    fs::remove_all(root);
    std::printf("%s\n", g_bad == 0 ? "all ok" : "FAILED");
    return g_bad == 0 ? 0 : 1;
}
