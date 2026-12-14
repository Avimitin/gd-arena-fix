#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "../mod.h"
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace editor {
using Path = std::filesystem::path;
using DiagnosticFacts = std::map<std::wstring, std::wstring>;
std::wstring lower(std::wstring value);
std::wstring trim(const std::wstring& value);

struct Snapshot {
    bool exists = false;
    std::vector<unsigned char> bytes;
    bool operator==(const Snapshot&) const = default;
};
struct Spec {
    std::wstring section, key, fallback;
    std::wstring id() const {
        return section + L"." + lower(key);
    }
};
struct Field {
    Spec spec;
    std::optional<std::wstring> original, current;
    size_t ordinal = 0, begin = 0, end = 0;
    std::wstring value() const {
        return current.value_or(spec.fallback);
    }
    bool changed() const {
        return original != current;
    }
};
struct Issue {
    std::wstring field, message;
    bool error = true;
};
struct Monitor {
    std::wstring device, target, name;
    RECT bounds{};
    bool primary = false;
    gd::display::Modes modes;
    std::wstring selector() const {
        return target.empty() ? device : target;
    }
};
bool number(const std::wstring& text, long long minimum, long long maximum, long long& result);
bool selector_valid(const std::wstring& value);
Snapshot read_file(const Path& path);
std::vector<Monitor> monitors();
const Monitor* match_monitor(const std::vector<Monitor>& list, const std::wstring& selector);
std::vector<std::wstring> environment_overrides();

class Model {
  public:
    Path path;
    Snapshot loaded;
    std::wstring encoding_warning;
    const auto& all_fields() const {
        return fields;
    }
    static Model open(const Path& path);
    std::wstring get(const std::wstring& id) const {
        return fields.at(lower(id)).value();
    }
    bool on(const std::wstring& id) const {
        return get(id) == L"1";
    }
    void set(const std::wstring& id, const std::wstring& value);
    bool dirty() const;
    bool needs_routing() const;
    void prepare_studio();
    void restore_rendering();
    std::vector<Issue> validate(const std::vector<Monitor>& displays = {}) const;
    std::vector<unsigned char> serialize() const;
    void save();

  private:
    std::wstring text_, newline_ = L"\r\n";
    enum class Encoding { Ansi, Utf16, Convert } encoding_ = Encoding::Ansi;
    std::map<std::wstring, Field> fields;
    std::map<size_t, std::wstring> pending_;
    std::map<std::wstring, size_t> section_ends_;
    bool duplicates_ = false;
    void parse();
    void seed();
};

inline constexpr wchar_t auto_start_key_path[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                         auto_start_value_name[] = L"GITADORA Display Studio";
struct AutoStartStatus {
    bool enabled = false, other_path = false, error = false;
    std::wstring registered;
};
Path studio_executable();
std::wstring auto_start_command(const Path& exe);
AutoStartStatus query_auto_start(const Path& exe, const wchar_t* subkey = auto_start_key_path,
                                 const wchar_t* name = auto_start_value_name);
AutoStartStatus set_auto_start(const Path& exe, bool enable, const wchar_t* subkey = auto_start_key_path,
                               const wchar_t* name = auto_start_value_name);

struct LaunchPlan {
    Path root;
    bool routed = false;
    std::wstring command, extra, error, detail;
};
std::wstring extra_error(const std::wstring& flags);
inline Path studio_root() {
    return studio_executable().parent_path();
}
inline Path studio_ini(const Path& root) {
    return root / L"modules" / L"gd-arena-fix.ini";
}
LaunchPlan plan_game(const Path& root, const Model& model, const std::wstring& instrument);
bool game_running(const Path& root);
HANDLE start_game(LaunchPlan& plan);

struct DisplayIssue {
    std::wstring kind, role, device, requested, suggested, desktop;
    bool operator==(const DisplayIssue&) const = default;
};
struct DisplayCheck {
    std::vector<DisplayIssue> issues;
    std::map<std::wstring, std::wstring> changes;
    bool blocked = false, fixable = true;
    bool operator==(const DisplayCheck&) const = default;
};
std::vector<Monitor> probe_displays();
DisplayCheck check_displays(const Model& model, const std::vector<Monitor>& displays);
class SpiceLaunchOptions {
    bool in_arguments = false;

  public:
    void read(std::string_view line, DiagnosticFacts& facts);
};
} // namespace editor
