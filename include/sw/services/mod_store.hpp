// mod_store.hpp - settings and files of a mod: typed values with defaults and bounds, a stable folder, atomic writes, and no
// disk work on a game thread (todo D2, REPORT 3.232).
//
// The folder of a mod is <game>\mods\<mod name>\ (the folder the launcher and the overlay already use for its Data / Meshes; on
// a dedicated server <server>\deltaloader\mods\<mod name>\). It survives a reinstall of the DLL and an update of the mod.
//
//   sw::mod_store::Settings s("settings.ini", 2);              // format 2 of this file
//   s.add_int("max_lights", 32, 1, 512);                        // key, default, low, high
//   s.add_bool("shadows", true);
//   s.add_float("range", 250.0, 10.0, 5000.0);
//   s.on_migrate([](int from, std::map<std::string, std::string>& v) {   // an older file: rename or convert keys
//       if (from < 2 && v.count("lights")) { v["max_lights"] = v["lights"]; v.erase("lights"); }
//   });
//   s.load();                                                   // missing file / bad value -> default; out of bounds -> clamped
//   int n = s.get_int("max_lights");
//   s.set_int("max_lights", 64);  s.save_async();               // written by a worker thread, never on the caller's thread
//
// The file: first line "# format=<n>", then "key=value" lines in the order of add_*; unknown keys of a newer format are kept.
// Every write goes to "<file>.tmp", is flushed, then replaces the file in one step (MoveFileEx with REPLACE_EXISTING and
// WRITE_THROUGH): a crash leaves the old or the new file, never half of one. save_async() coalesces: many calls in a row write
// once. Values are read and written under a lock, so a game callback may call get_*() (no disk access there).
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace sw::mod_store {

// <game>\mods\<mod>\ (created on first use). The mod name is swmod_name() of the calling mod (sw::mod::name()), set_mod()
// overrides it; set_root() replaces <game>\mods (tests, tools).
std::filesystem::path folder();
void set_mod(const std::string& name);
void set_root(const std::filesystem::path& root);

bool write_atomic(const std::filesystem::path& path, const std::string& data, std::string& error);
bool read_file(const std::filesystem::path& path, std::string& out);
// Queued for the worker thread; the last data for a path wins. flush() waits until the queue is written (sw_mod_stop()).
void write_async(const std::filesystem::path& path, std::string data);
void flush();
// Writes what is queued and ends the worker thread; the skeleton calls it before the DLL is freed (after sw_mod_stop()).
void shutdown();

class Settings {
public:
    explicit Settings(std::string file = "settings.ini", int format = 1);

    void add_int(const std::string& key, long long def, long long low, long long high);
    void add_float(const std::string& key, double def, double low, double high);
    void add_bool(const std::string& key, bool def);
    void add_text(const std::string& key, const std::string& def, std::size_t max_length = 256);
    void on_migrate(std::function<void(int from_format, std::map<std::string, std::string>& values)> migrate);

    // Reads the file (missing: defaults). Returns the number of values that were missing, bad or clamped.
    int load();
    std::string text() const;   // the file content save() writes
    bool save_now(std::string& error);
    void save_async();

    long long get_int(const std::string& key) const;
    double get_float(const std::string& key) const;
    bool get_bool(const std::string& key) const;
    std::string get_text(const std::string& key) const;
    // Clamped like a loaded value; false for an unknown key or a wrong type.
    bool set_int(const std::string& key, long long v);
    bool set_float(const std::string& key, double v);
    bool set_bool(const std::string& key, bool v);
    bool set_text(const std::string& key, const std::string& v);

    std::filesystem::path path() const;
    int file_format() const { return loaded_format_; }

private:
    enum class Type { integer, real, boolean, text };
    struct Value {
        Type type;
        long long i = 0, i_low = 0, i_high = 0, i_def = 0;
        double f = 0, f_low = 0, f_high = 0, f_def = 0;
        bool b = false, b_def = false;
        std::string s, s_def;
        std::size_t max_length = 256;
    };
    bool parse_into(Value& v, const std::string& raw) const;   // false: bad or clamped
    static std::string show(const Value& v);

    std::string file_;
    int format_;
    int loaded_format_ = 0;
    std::vector<std::string> order_;
    std::map<std::string, Value> values_;
    std::map<std::string, std::string> extra_;   // unknown keys, kept on save
    std::function<void(int, std::map<std::string, std::string>&)> migrate_;
    mutable std::mutex mutex_;
};

}  // namespace sw::mod_store
