#include "../src/config_editor/model.h"
#include "../src/config_editor/spice_launch.h"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace editor;
namespace {
int assertions = 0;
void check(bool pass, const char* message) {
    ++assertions;
    if (!pass)
        throw std::runtime_error(message);
}
template <class F> void rejects(F action, const char* message) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, message);
}
void write(const Path& file, const std::string& text) {
    std::ofstream out(file, std::ios::binary);
    out.write(text.data(), text.size());
    check(bool(out), "write fixture");
}
std::string bytes(const Path& file) {
    auto data = read_file(file).bytes;
    return {data.begin(), data.end()};
}
bool errors(const Model& model) {
    auto issues = model.validate();
    return std::any_of(issues.begin(), issues.end(), [](const auto& i) { return i.error; });
}
std::wstring profile(const Path& file, const wchar_t* section, const wchar_t* key) {
    wchar_t value[1024]{};
    GetPrivateProfileStringW(section, key, L"<absent>", value, DWORD(std::size(value)), file.c_str());
    return value;
}
} // namespace
int main() {
    Path directory =
        std::filesystem::temp_directory_path() /
        (L"gd-config-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    try {
        {
            DiagnosticFacts facts;
            SpiceLaunchOptions options;
            for (const auto line :
                 {"I:launcher: arguments:", "  -apipass example-secret", "  -w", "  -graphics-force-refresh 144",
                  "  -graphics-force-refresh 60", "  -sp2x-nod3d9devhook", "  -k \"C:\\sample path\\GD-ARENA-FIX.DLL\"",
                  "  -forceres 1920,1080", "  -changeres 1920,example-secret",
                  "W:launcher: multiple values for -graphics-force-refresh, spicecfg values take precedence: 144",
                  "  -overlaydisable"})
                options.read(line, facts);
            check(facts.at(L"flag.graphics-force-refresh") == L"144" &&
                      facts.at(L"flagSource.graphics-force-refresh") == L"cfg",
                  "effective SpiceCfg value wins over alternatives");
            check(facts.contains(L"flag.nod3d9devhook") && facts.contains(L"flag.w") &&
                      facts.at(L"flag.k") == L"gd-arena-fix.dll" && facts.at(L"flag.forceres") == L"1920,1080",
                  "display flags and plugin basename are normalized");
            check(!facts.contains(L"flag.apipass") && !facts.contains(L"flag.changeres") &&
                      !facts.contains(L"flag.overlaydisable"),
                  "unrelated, malformed and out-of-header options are ignored");
        }
        check(std::filesystem::create_directory(directory), "unique test directory");
        auto path = directory / L"设置 with spaces.ini";
        {
            auto exclusive_path = directory / L"exclusive.ini";
            auto exclusive = Model::open(exclusive_path);
            exclusive.set(L"output.main.mode", L"exclusive");
            exclusive.set(L"output.main.refresh", L"144");
            check(!errors(exclusive), "exclusive output model accepts independent refresh");
            exclusive.save(exclusive_path, exclusive.loaded);
            auto reopened = Model::open(exclusive_path);
            check(reopened.get(L"output.main.mode") == L"exclusive" && reopened.get(L"output.main.refresh") == L"144",
                  "exclusive settings round trip");
            reopened.set(L"output.touch.enabled", L"1");
            check(errors(reopened), "exclusive duplicate selectors rejected");
            reopened.set(L"output.touch.monitor", LR"(\\.\DISPLAY2)");
            check(!errors(reopened), "two distinct output selectors accepted");
            reopened.set(L"output.main.x", L"10");
            check(errors(reopened), "exclusive offset rejected");
            reopened.set(L"output.main.x", L"0");
            reopened.set(L"output.main.refresh", L"1001");
            check(errors(reopened), "exclusive unsupported refresh range rejected");
            reopened.set(L"output.main.mode", L"borderless");
            check(!errors(reopened), "borderless ignores stale exclusive refresh");
            reopened.set(L"output.main.mode", L"exclusive");
            reopened.set(L"output.main.refresh", L"0");
            std::vector<Monitor> monitors{{LR"(\\.\DISPLAY1)", L"", L"first", {0, 0, 1920, 1080}, true},
                                          {LR"(\\.\DISPLAY2)", L"", L"second", {0, 0, 1920, 1080}, false}};
            auto issues = reopened.validate(monitors);
            check(std::any_of(issues.begin(), issues.end(), [](const Issue& issue) { return issue.error; }),
                  "cloned monitors rejected for exclusive outputs");
        }
        {
            auto keys_path = directory / "keyboard.ini";
            auto keys = Model::open(keys_path);
            check(keys.get(L"display.keyvolume") == L"V" && !keys.on(L"display.keyboardnavigation"),
                  "keyboard defaults");
            check(!keys.on(L"display.fastlogin"), "fast login defaults off");
            check(!keys.on(L"display.faststartup"), "fast startup defaults off");
            keys.set(L"display.faststartup", L"1");
            check(!keys.on(L"display.fastlogin"), "startup and login are independent");
            keys.set(L"display.fastlogin", L"1");
            keys.set(L"display.keyboardnavigation", L"1");
            keys.set(L"outputs.customrouting", L"0");
            keys.set(L"display.keyvolume", L"H");
            check(errors(keys), "single key overlaps Premium Exit");
            keys.set(L"display.keyvolume", L"T+R");
            check(errors(keys), "reversed chord conflicts");
            keys.set(L"display.keyvolume", L"Q+Q");
            check(errors(keys), "duplicate key");
            keys.set(L"display.keyvolume", L"F8");
            keys.set(L"display.keyrestart", L"Off");
            check(!errors(keys), "custom binding and disabled shortcut");
            keys.save(keys_path, keys.loaded);
            auto saved = Model::open(keys_path);
            check(saved.on(L"display.faststartup"), "fast startup roundtrip");
            check(saved.on(L"display.fastlogin") && saved.on(L"display.keyboardnavigation") &&
                      saved.get(L"display.keyvolume") == L"F8" && saved.get(L"display.keyrestart") == L"Off",
                  "keyboard roundtrip");
        }
        auto model = Model::open(path);
        check(!model.loaded.exists && !model.dirty() && !std::filesystem::exists(path), "load must not create file");
        check(model.get(L"display.width") == L"3840" && model.get(L"display.height") == L"2160",
              "fresh native resolution");
        check(model.get(L"display.refresh") == L"120" && model.get(L"display.animationtiming") == L"2" &&
                  model.on(L"display.notesmoothing"),
              "fresh plugin timing");
        check(model.on(L"outputs.enabled") && model.on(L"output.main.enabled"), "fresh main routing");
        for (auto role : {L"main", L"left", L"right", L"touch"})
            check(model.get(L"output." + std::wstring(role) + L".mode") == L"exclusive",
                  "new configurations default all routes to exclusive fullscreen");
        check(!model.on(L"output.left.enabled") && !model.on(L"output.right.enabled") &&
                  !model.on(L"output.touch.enabled"),
              "fresh other outputs off");
        model.set(L"output.left.renderlive2d", L"0");
        model.set(L"output.right.renderlive2d", L"0");
        model.save(path, model.loaded);
        check(profile(path, L"display", L"Width") == L"3840", "Win32 rendering defaults");
        check(profile(path, L"output.left", L"RenderLive2D") == L"0" &&
                  profile(path, L"output.left", L"Enabled") == L"0",
              "save side preference while off");
        model.set(L"outputs.enabled", L"0");
        model.save(path, model.loaded);
        model.set(L"outputs.enabled", L"1");
        check(!model.on(L"output.left.renderlive2d"), "mode preserves preference");
        model.set(L"output.main.monitor", LR"(\\.\DISPLAY99)");
        model.set(L"output.main.mode", L"borderless");
        model.set(L"output.main.x", L"-160");
        model.set(L"output.main.width", L"800");
        model.set(L"output.main.height", L"600");
        check(!errors(model), "unavailable monitor is only a warning");
        model.restore_rendering();
        check(model.get(L"output.main.monitor") == LR"(\\.\DISPLAY99)" && model.get(L"output.main.x") == L"-160" &&
                  model.get(L"output.main.width") == L"800" && model.on(L"outputs.enabled"),
              "restore preserves layout");
        check(model.on(L"output.left.renderlive2d") && model.get(L"display.refresh") == L"60", "restore rendering");
        model.save(path, model.loaded);
        model.restore_rendering();
        check(!model.dirty(), "restore defaults no-op");
        model.set(L"output.main.enabled", L"0");
        check(!errors(model), "all-off supported");
        model.set(L"output.touch.enabled", L"1");
        check(!errors(model), "touch-only supported");

        auto empty = directory / L"empty.ini";
        write(empty, "");
        auto legacy = Model::open(empty);
        check(legacy.get(L"output.main.mode") == L"borderless", "existing files without Mode retain borderless");
        check(!legacy.on(L"outputs.enabled") && legacy.get(L"display.width") == L"1920" &&
                  legacy.on(L"display.notesmoothing") && legacy.on(L"display.disablelive2d"),
              "existing empty retains fallbacks");
        legacy.set(L"display.refresh", L"144");
        legacy.set(L"display.refresh", L"60");
        check(!legacy.dirty() && legacy.serialize().empty(), "absent fallback reversion");
        legacy.save(empty, legacy.loaded);
        check(bytes(empty).empty(), "empty no-op save");

        auto duplicate = directory / L"duplicates.ini";
        write(duplicate, "; keep\n[DISPLAY]\nWidth=1920\nHeight=1080\nRefresh=60\nrefresh=240\nUnknown=abc\n"
                         "[display]\nWidth=3840\nLaterOnly=retained\n[outputs]\nEnabled=1\nEnabled=0\n"
                         "[output.main]\nEnabled=1\nMonitor=primary\n[output.main]\nX=999\n"
                         "[unknown]\nA=one\nA=two\n");
        auto original = read_file(duplicate);
        auto dup = Model::open(duplicate);
        check(dup.get(L"display.width") == L"1920" && dup.get(L"display.refresh") == L"60" &&
                  dup.get(L"output.main.x") == L"0",
              "first section and key win");
        dup.set(L"display.refresh", L"144");
        dup.save(duplicate, dup.loaded);
        check(profile(duplicate, L"display", L"Refresh") == L"144" &&
                  profile(duplicate, L"display", L"Width") == L"1920",
              "effective duplicate edit");
        check(profile(duplicate, L"output.main", L"X") == L"<absent>", "ignored section never activated");
        check(bytes(duplicate).find("LaterOnly=retained") != std::string::npos &&
                  bytes(duplicate).find("A=one\nA=two") != std::string::npos,
              "ignored text and unknown sections retained");
        check(bytes(duplicate).find('\r') == std::string::npos, "LF preserved");
        wchar_t section[1024]{};
        GetPrivateProfileSectionW(L"outputs", section, DWORD(std::size(section)), duplicate.c_str());
        check(std::wstring(section) == L"Enabled=1" && section[wcslen(section) + 1] == 0,
              "runtime gets no duplicate keys");
        bool backup_found = false;
        for (const auto& entry : std::filesystem::directory_iterator(directory))
            if (entry.path().filename().wstring().starts_with(L"duplicates.ini.bak-"))
                backup_found |= read_file(entry.path()) == original;
        check(backup_found, "backup contains exact original bytes");
        auto unchanged = read_file(duplicate);
        dup.save(duplicate, dup.loaded);
        check(read_file(duplicate) == unchanged, "compatible no-op save");
        write(duplicate, bytes(duplicate) + "; external\n");
        auto external = read_file(duplicate);
        dup.set(L"display.refresh", L"120");
        rejects([&] { dup.save(duplicate, dup.loaded); }, "external edit must reject");
        check(read_file(duplicate) == external, "external edit preserved");
        auto save_as = directory / L"save-as.ini";
        dup.save(save_as, read_file(save_as));
        check(dup.path == save_as && profile(save_as, L"display", L"Refresh") == L"120", "Save As retargets");
        auto raced = directory / L"created-later.ini";
        auto missing = Model::open(raced);
        write(raced, "; another process\n");
        rejects([&] { missing.save(raced, missing.loaded); }, "created missing target is conflict");

        auto unicode = directory / L"unicode.ini";
        write(unicode, "\xef\xbb\xbf; \xe6\x97\xa5\xe6\x9c\xac\n[display]\nRefresh=60\n");
        auto utf = Model::open(unicode);
        check(!utf.encoding_warning.empty() && !utf.dirty(), "UTF8 conversion explicit warning");
        utf.save(unicode, utf.loaded);
        auto encoded = read_file(unicode).bytes;
        check(encoded[0] == 0xff && encoded[1] == 0xfe, "UTF16LE conversion");
        check(profile(unicode, L"display", L"Refresh") == L"60", "Unicode Win32 readback");
        utf.set(L"display.refresh", L"144");
        utf.save(unicode, utf.loaded);
        check(profile(unicode, L"display", L"Refresh") == L"144", "UTF16 edit readback");
        const std::vector<unsigned char> japanese{0xe5, 0x65, 0x2c, 0x67};
        check(std::search(encoded.begin(), encoded.end(), japanese.begin(), japanese.end()) != encoded.end(),
              "Unicode comment preserved");

        auto invalid = directory / L"invalid.ini";
        write(invalid, "[outputs]\nEnabled=1\n[output.left]\nEnabled=0\nRenderLive2D=broken\nWidth=bad\n");
        auto inert = Model::open(invalid);
        check(!errors(inert), "unchanged inactive invalid values preserved");
        inert.set(L"display.refresh", L"120");
        inert.save(invalid, inert.loaded);
        check(profile(invalid, L"output.left", L"Width") == L"bad", "inactive invalid roundtrip");
        inert.set(L"output.left.width", L"newbad");
        check(errors(inert), "new invalid edits must block even if off");
        inert = Model::open(invalid);
        inert.set(L"output.left.enabled", L"1");
        check(errors(inert), "active invalid values must block");
        inert.set(L"outputs.customrouting", L"0");
        check(!errors(inert) && inert.on(L"outputs.enabled"), "Spice2x layout ignores saved routes");
        inert.save(invalid, inert.loaded);
        inert = Model::open(invalid);
        check(!inert.on(L"outputs.customrouting") && inert.on(L"output.left.enabled"), "ownership and route retained");
        inert.set(L"display.refresh", L"0");
        check(errors(inert), "game timing validation remains active with Spice2x output");
        for (auto bad : {L"", L"59", L"4294967296", L"-60", L"60; comment", L"00000000060"}) {
            auto m = Model::open(empty);
            m.set(L"outputs.enabled", L"1");
            m.set(L"display.refresh", bad);
            check(errors(m), "strict refresh validation");
        }
        auto m = Model::open(empty);
        m.set(L"outputs.enabled", L"1");
        m.set(L"display.refresh", L"4294967295");
        check(!errors(m), "refresh unsigned boundary");
        m.set(L"outputs.enabled", L"invalid");
        check(errors(m), "invalid mode blocked");
        m.set(L"outputs.enabled", L"0");
        m.set(L"outputs.missingmonitor", L"invalid");
        check(!errors(m), "ignored missing policy does not block");
        m.set(L"outputs.missingmonitor", L"disable");
        m.set(L"outputs.enabled", L"1");
        m.set(L"display.disablelive2d", L"invalid");
        check(!errors(m), "ignored legacy render flag does not block custom layout");
        m.set(L"outputs.enabled", L"0");
        check(!errors(m), "disabled plugin ignores inactive settings");
        std::vector<Monitor> displays{{LR"(\\.\DISPLAY1)", LR"(\\?\one)", L"One", {-1920, 0, 0, 1080}, false},
                                      {LR"(\\.\DISPLAY2)", LR"(\\?\two)", L"Two", {0, 0, 2560, 1440}, true}};
        check(match_monitor(displays, L"primary") == &displays[1], "primary selected independently of order");
        check(match_monitor(displays, LR"(\\?\ONE)") == &displays[0], "stable selector case-insensitive");
        check(match_monitor(displays, LR"(\\.\display2)") == &displays[1], "device selector");
        check(!match_monitor(displays, LR"(\\?\disconnected)"), "unavailable selector retained");
        for (auto good : {L"primary", LR"(\\.\DISPLAY1)", LR"(\\?\target)"})
            check(selector_valid(good), "selector valid");
        for (auto bad : {L"", L"display1", LR"(\\.\DISPLAY0)", LR"(\\?\)"})
            check(!selector_valid(bad), "selector invalid");
        for (const auto& entry : std::filesystem::directory_iterator(directory))
            check(entry.path().filename().wstring().find(L".tmp-") == std::wstring::npos, "temporary cleaned up");
        std::cout << "PASS: " << assertions << " assertions; artifacts: " << directory.string() << "\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << "; artifacts: " << directory.string() << "\n";
        return 1;
    }
}
