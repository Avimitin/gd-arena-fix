#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "../display_modes.h"
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace editor {
using Path = std::filesystem::path;
struct Snapshot {
    bool exists = false;
    std::vector<unsigned char> bytes;
    bool operator==(const Snapshot&) const = default;
};
struct Spec {
    std::wstring section, key, fallback;
    std::wstring id() const;
};
struct Field {
    Spec spec;
    std::optional<std::wstring> original, current;
    size_t ordinal = 0;
    size_t begin = 0, end = 0; // Original value span in the decoded INI.
    std::wstring value() const;
    bool changed() const;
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
    std::wstring selector() const;
};
std::wstring lower(std::wstring value);
std::wstring trim(const std::wstring& value);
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
    const auto& all_fields() const {
        return fields;
    }
    std::wstring encoding_warning;
    static Model open(const Path& path);
    std::wstring get(const std::wstring& id) const;
    bool on(const std::wstring& id) const;
    void set(const std::wstring& id, const std::wstring& value);
    bool dirty() const;
    bool needs_routing() const;
    void prepare_studio();
    void restore_rendering();
    std::vector<Issue> validate(const std::vector<Monitor>& displays = {}) const;
    std::vector<unsigned char> serialize() const;
    // Save only to the opened file and reject changes since the last load.
    void save(bool backup = true);

  private:
    std::wstring text_, newline_ = L"\r\n";
    enum class Encoding { Ansi, Utf16, Convert } encoding_ = Encoding::Ansi;
    std::map<std::wstring, Field> fields;
    // Schema order, containing every field for a new file and just edits otherwise.
    std::map<size_t, std::wstring> pending_;
    std::map<std::wstring, size_t> section_ends_;
    bool duplicates_ = false;
    void parse();
    void seed();
};
} // namespace editor
