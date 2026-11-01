#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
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
    std::map<std::wstring, Field> fields;
    std::wstring encoding_warning;
    static Model open(const Path& path);
    std::wstring get(const std::wstring& id) const;
    bool on(const std::wstring& id) const;
    void set(const std::wstring& id, const std::wstring& value);
    bool dirty() const;
    void restore_rendering();
    std::vector<Issue> validate(const std::vector<Monitor>& displays = {}) const;
    std::vector<unsigned char> serialize() const;
    // expected belongs to the destination, including Save As targets. A conflict
    // is never implicitly accepted by this function.
    void save(const Path& destination, const Snapshot& expected);

  private:
    std::wstring text_, newline_ = L"\r\n";
    enum class Encoding { Ansi, Utf16, Convert } encoding_ = Encoding::Ansi;
    std::vector<std::wstring> order_;
    void parse();
    void seed();
};
} // namespace editor
