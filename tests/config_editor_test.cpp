#include "../src/config_editor/model.h"
#include "../src/config_editor/auto_start.h"
#include "../src/model_assets.h"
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
void display_check_test(Model model) {
    Monitor main{LR"(\\.\DISPLAY1)", L"", L"Main", {0, 0, 3840, 2160}, true};
    Monitor touch{LR"(\\.\DISPLAY2)", L"", L"Portrait", {3840, 0, 5040, 1920}, false};
    auto mode = [](UINT w, UINT h, UINT hz) {
        return D3DDISPLAYMODEEX{sizeof(D3DDISPLAYMODEEX), w, h, hz, D3DFMT_X8R8G8B8, D3DSCANLINEORDERING_PROGRESSIVE};
    };
    main.modes.desktop = mode(3840, 2160, 60);
    main.modes.progressive = {main.modes.desktop, mode(1920, 1080, 120), mode(1920, 1080, 144)};
    touch.modes.desktop = mode(1200, 1920, 60);
    touch.modes.progressive = {touch.modes.desktop};
    main.modes.complete = touch.modes.complete = true;
    model.set(L"output.main.refresh", L"120");
    model.set(L"output.touch.enabled", L"1");
    model.set(L"output.touch.monitor", touch.device);
    model.prepare_studio();
    const auto problem = check_displays(model, {main, touch});
    check(problem.blocked && problem.issues.front().kind == L"unsupportedMode" &&
              problem.changes.at(L"output.main.refresh") == L"60" && problem.changes.at(L"display.refresh") == L"60",
          "4K120 rejected despite 1080p120 support, suggests 4K60 and matching game timing");
    auto corrected = model;
    for (const auto& [key, value] : problem.changes)
        corrected.set(key, value);
    check(check_displays(corrected, {main, touch}).issues.empty(), "accepted correction passes recheck");
    model.set(L"output.main.width", L"1920");
    model.set(L"output.main.height", L"1080");
    check(check_displays(model, {main, touch}).issues.empty(), "slower auxiliary monitor does not cap main");
    model.set(L"output.main.refresh", L"0");
    check(check_displays(model, {main, touch}).changes.at(L"output.main.refresh") == L"120",
          "desktop rate must also match explicit size");
    model.set(L"output.main.width", L"1111");
    auto fix = check_displays(model, {main, touch});
    check(fix.blocked && fix.changes.at(L"output.main.width") == L"0" && fix.changes.at(L"output.main.height") == L"0",
          "invalid geometry can revert to desktop size");
    model.set(L"output.main.mode", L"borderless");
    auto warning = check_displays(model, {main, touch});
    check(!warning.blocked && warning.issues.front().kind == L"timingMismatch",
          "borderless ignores exclusive mode and warns about timing");
    auto missing = check_displays(corrected, {main});
    check(!missing.blocked && missing.issues.front().kind == L"missingDisplay", "missing touch warns");
    main.modes.complete = false;
    auto unknown = check_displays(corrected, {main, touch});
    check(!unknown.blocked && unknown.issues.front().kind == L"unknownModes", "failed enumeration warns");
    corrected.set(L"output.main.enabled", L"0");
    check(check_displays(corrected, {main}).blocked, "all disconnected prevents launch");
    corrected.set(L"output.touch.enabled", L"0");
    check(check_displays(corrected, {main, touch}).blocked, "all disabled prevents launch");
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
int main(int argc, char** argv) {
    // When copied to the fixture's spice64.exe, record the real argv and
    // working directory without loading Spice or any game modules.
    if (argc > 1 && std::string_view(argv[1]) == "-cmdoverride") {
        if (!std::filesystem::exists("launcher-test.marker"))
            return 2;
        std::ofstream out("launcher-test.argv", std::ios::binary);
        for (int i = 1; i < argc; ++i)
            out << argv[i] << '\n';
        return out ? 0 : 3;
    }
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
        {
            auto root = directory / L"game with spaces 模拟";
            std::filesystem::create_directories(root / L"modules");
            std::filesystem::create_directory(root / L"prop");
            check(studio_ini(root) == root / L"modules/gd-arena-fix.ini", "fixed config under launcher directory");
            auto game = Model::open(studio_ini(root));
            display_check_test(game);
            auto missing = plan_game(root, game, L"guitar");
            check(missing.error == L"launchMissing" && missing.detail == L"spice64.exe", "missing launcher");
            rejects([&] { plan_game(root, game, L"guitar -w"); }, "cabinet is an enum");
            check(plan_game(root, Model::open(directory / L"copy.ini"), L"drum").error == L"launchLocation",
                  "unrelated INI");
            wchar_t self[32768];
            GetModuleFileNameW(nullptr, self, 32768);
            check(studio_root() == Path(self).parent_path(), "use running executable directory");
            std::filesystem::copy_file(self, root / L"spice64.exe");
            write(root / L"launcher-test.marker", "");
            for (auto file : {L"ea3-config-gf.xml", L"app-config-jc.xml", L"avs-config-jc.xml", L"ea3-config-dm.xml",
                              L"app-config-jd.xml"})
                write(root / L"prop" / file, "");
            check(plan_game(root, game, L"drum").detail == L"prop/avs-config-jd.xml", "missing DM XML");
            check(plan_game(root, game, L"guitar").detail == L"modules/gd-arena-fix.dll",
                  "enabled plugin requires DLL");
            write(root / L"prop/avs-config-jd.xml", "");
            game.set(L"outputs.enabled", L"0");
            auto single = plan_game(root, game, L"drum");
            check(single.detail == L"modules/gd-arena-fix.dll" &&
                      single.command ==
                          L"spice64.exe -cmdoverride -e prop/ea3-config-dm.xml -a "
                          L"prop/app-config-jd.xml -v prop/avs-config-jd.xml -gdalayout 1 -k gd-arena-fix.dll",
                  "Studio always requires and loads the DLL");
            write(root / L"modules/gd-arena-fix.dll", "");
            game.set(L"outputs.customrouting", L"1");
            game.prepare_studio();
            check(game.on(L"outputs.enabled") && !game.on(L"outputs.customrouting") &&
                      plan_game(root, game, L"drum").command == single.command,
                  "default main uses Spice after upgrading old settings");
            for (auto role : {L"left", L"right", L"touch"}) {
                auto routed = game;
                routed.set(L"output." + std::wstring(role) + L".enabled", L"1");
                routed.prepare_studio();
                check(routed.on(L"outputs.customrouting") && plan_game(root, routed, L"drum").routed,
                      "independent output needs four logical sources");
            }
            for (auto key : {L"refresh", L"width", L"height", L"x", L"y"}) {
                auto placed = game;
                placed.set(L"output.main." + std::wstring(key), L"120");
                check(placed.needs_routing(), "main geometry or refresh requires routing");
            }
            game.set(L"output.main.monitor", LR"(\\.\DISPLAY2)");
            check(game.needs_routing(), "nonprimary main requires routing");
            game.set(L"output.main.monitor", L"primary");
            game.set(L"output.main.mode", L"borderless");
            game.prepare_studio();
            check(game.on(L"outputs.customrouting"), "borderless main requires routing");
            for (auto bad : {L"-e test", L"--A test", L"-V test", L"-w \"-gdalayout\" 1", L"-gdaonewindow",
                             L"-cmdoverride", L"-k \"modules\\GD-ARENA-FIX.dll\"", L"-z gd-arena-fix.dll", L"-k",
                             L"-k \"missing end", L"spice64.exe -w"}) {
                game.set(L"launcher.extraflags", bad);
                auto invalid = plan_game(root, game, L"drum");
                check(!invalid.error.empty() && !start_game(invalid), "reject conflicting or malformed flags");
            }
            const auto flags = L"-k \"extra hook.dll\" --layered-allowlist=Test -url https://example.invalid/?x=1&y=2";
            game.set(L"launcher.extraflags", flags);
            game.save();
            // A second complete installation must never take over this launch.
            const auto other = directory / L"other game";
            std::filesystem::copy(root, other, std::filesystem::copy_options::recursive);
            auto foreign = Model::open(studio_ini(other));
            check(plan_game(other, foreign, L"guitar").error.empty(), "other installation is valid on its own");
            auto mismatch = plan_game(root, foreign, L"guitar");
            check(mismatch.error == L"launchLocation" && mismatch.root == root && !start_game(mismatch),
                  "reject a valid configuration from a different installation");
            auto plan = plan_game(root, Model::open(game.path), L"guitar");
            check(plan.extra == flags && plan.error.empty(), "preserve extra flags");
            HANDLE child = start_game(plan);
            check(child != nullptr, "spawn isolated stub");
            DWORD code = 1;
            check(WaitForSingleObject(child, 10000) == WAIT_OBJECT_0 && GetExitCodeProcess(child, &code) && !code,
                  "stub exit");
            CloseHandle(child);
            check(bytes(root / L"launcher-test.argv") ==
                      "-cmdoverride\n-e\nprop/ea3-config-gf.xml\n-a\nprop/app-config-jc.xml\n-v\nprop/"
                      "avs-config-jc.xml\n-gdalayout\n4\n-k\ngd-arena-fix.dll\n-k\nextra "
                      "hook.dll\n--layered-allowlist=Test\n-url\nhttps://example.invalid/?x=1&y=2\n",
                  "exact arguments and working directory");
            std::filesystem::remove(root / L"spice64.exe");
        }
        {
            const std::wstring test_subkey = L"Software\\GITADORA Display Studio Test\\" +
                                             std::to_wstring(GetCurrentProcessId()) + L"-" +
                                             std::to_wstring(GetTickCount64());
            struct RegistryCleanup {
                std::wstring key;
                ~RegistryCleanup() {
                    RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str());
                    RegDeleteKeyW(HKEY_CURRENT_USER, L"Software\\GITADORA Display Studio Test");
                }
            } cleanup{test_subkey};
            const auto exe_a = directory / L"folder a 模拟" / L"gd-arena.exe";
            const auto exe_b = directory / L"folder b" / L"gd-arena.exe";
            check(auto_start_command(exe_a) == L"\"" + exe_a.lexically_normal().wstring() + L"\"",
                  "auto-start command quotes full executable path");
            auto initial = query_auto_start(exe_a, test_subkey.c_str());
            check(!initial.enabled && !initial.other_path && !initial.error, "absent auto-start key is off");
            auto enabled_a = set_auto_start(exe_a, true, test_subkey.c_str());
            check(enabled_a.enabled && !enabled_a.other_path && !enabled_a.error &&
                      enabled_a.registered == auto_start_command(exe_a),
                  "enabling auto-start writes quoted exe path");
            auto seen_by_b = query_auto_start(exe_b, test_subkey.c_str());
            check(!seen_by_b.enabled && seen_by_b.other_path && !seen_by_b.error,
                  "another installation detects existing registration");
            auto noop_disable_b = set_auto_start(exe_b, false, test_subkey.c_str());
            check(!noop_disable_b.enabled && noop_disable_b.other_path && !noop_disable_b.error &&
                      query_auto_start(exe_a, test_subkey.c_str()).enabled,
                  "disabling from another installation does not remove the registered copy");
            auto switched_b = set_auto_start(exe_b, true, test_subkey.c_str());
            check(switched_b.enabled && !switched_b.other_path && !switched_b.error &&
                      query_auto_start(exe_a, test_subkey.c_str()).other_path,
                  "enabling switches registration to the current installation");
            auto disabled_b = set_auto_start(exe_b, false, test_subkey.c_str());
            check(!disabled_b.enabled && !disabled_b.other_path && !disabled_b.error,
                  "disabling removes registration for the current installation");
            auto invalid_path = query_auto_start(Path(L"relative\\gd-arena.exe"), test_subkey.c_str());
            check(invalid_path.error && !invalid_path.enabled, "relative executable path rejected");
            check(studio_executable().parent_path() == studio_root(), "studio executable resides in studio root");
        }
        {
            auto auto_path = directory / L"autostart.ini";
            auto m = Model::open(auto_path);
            check(!m.on(L"launcher.autostartgame"), "auto-start game defaults off");
            m.set(L"launcher.autostartgame", L"2");
            check(errors(m), "auto-start game rejects non-boolean value");
            m.set(L"launcher.autostartgame", L"1");
            check(!errors(m), "auto-start game accepts 1");
            m.save();
            check(Model::open(auto_path).on(L"launcher.autostartgame"), "auto-start game roundtrip");
            check(profile(auto_path, L"launcher", L"AutoStartGame") == L"1", "Win32 INI readback for AutoStartGame");
        }
        {
            auto path = directory / L"backgrounds.ini";
            auto image = directory / L"\u80cc\u666f 1=2.PNG";
            auto clip = directory / L"movie.mp4";
            write(image, "placeholder");
            write(clip, "placeholder");
            auto m = Model::open(path);
            m.set(L"backgrounds.songselect", image.wstring());
            m.set(L"backgrounds.gameplay", clip.wstring());
            m.set(L"backgrounds.gameplayextreme", image.wstring());
            m.set(L"backgrounds.scoreresult", image.wstring());
            check(!errors(m), "background paths");
            m.save();
            auto saved = Model::open(path);
            check(saved.get(L"backgrounds.songselect") == image.wstring() &&
                      saved.get(L"backgrounds.gameplay") == clip.wstring() &&
                      saved.get(L"backgrounds.gameplayextreme") == image.wstring() &&
                      saved.get(L"backgrounds.scoreresult") == image.wstring(),
                  "Unicode backgrounds round trip");
            saved.set(L"backgrounds.gameplay", L"");
            saved.save();
            check(Model::open(path).get(L"backgrounds.gameplay").empty(), "restore original movie");
            std::filesystem::remove(image);
            auto existing = Model::open(path);
            check(!errors(existing), "offline background does not prevent unrelated edits");
            existing.set(L"backgrounds.gameplayrookieadvanced", image.wstring());
            check(errors(existing), "new missing chart background rejected");
            existing.set(L"backgrounds.gameplayrookieadvanced", L"");
            existing.set(L"backgrounds.gameplay", image.wstring());
            check(errors(existing), "new missing image rejected");
            existing.set(L"backgrounds.gameplay", path.wstring());
            check(errors(existing), "invalid media extension rejected");
        }
        {
            auto path = directory / L"models.ini";
            auto pmx = directory / L"モデル 1=2.pmx";
            auto json = directory / L"export.model3.json";
            write(pmx, "PMX ");
            write(json, "{}");
            auto m = Model::open(path);
            m.set(L"characters.rio", pmx.wstring());
            m.set(L"characters.kyoka", json.wstring());
            m.set(L"characters.rioscale", L"301");
            check(errors(m), "reject invalid size");
            m.set(L"characters.rioscale", L"125");
            m.set(L"characters.riox", L"-18");
            m.set(L"characters.kyokay", L"12");
            check(!errors(m), "model path validation");
            m.save();
            auto reopened = Model::open(path);
            check(reopened.get(L"characters.rio") == pmx.wstring() &&
                      reopened.get(L"characters.kyoka") == json.wstring(),
                  "Unicode character paths round trip");
            check(reopened.get(L"characters.rioscale") == L"125" && reopened.get(L"characters.riox") == L"-18" &&
                      reopened.get(L"characters.kyokay") == L"12" && reopened.get(L"characters.genscale") == L"100",
                  "placement values round trip independently");
            reopened.set(L"characters.rio", L"");
            reopened.save();
            check(Model::open(path).get(L"characters.rio").empty(), "restore original model");
            auto char_png = directory / L"\u7acb\u7ed8 1=2.PNG";
            auto char_webp = directory / L"cutout.webp";
            auto char_mp4 = directory / L"cutout.mp4";
            write(char_png, "PNG");
            write(char_webp, "RIFF");
            write(char_mp4, "MP4");
            reopened.set(L"characters.rio", char_png.wstring());
            reopened.set(L"characters.gen", char_webp.wstring());
            check(!errors(reopened), "static image character paths accepted");
            reopened.save();
            auto with_images = Model::open(path);
            check(with_images.get(L"characters.rio") == char_png.wstring() &&
                      with_images.get(L"characters.gen") == char_webp.wstring() &&
                      profile(path, L"characters", L"Rio") == char_png.wstring() &&
                      profile(path, L"characters", L"Gen") == char_webp.wstring(),
                  "static image character paths round trip");
            with_images.set(L"characters.rio", (directory / L"missing.png").wstring());
            check(errors(with_images), "missing static image character rejected");
            with_images.set(L"characters.rio", L"relative.png");
            check(errors(with_images), "relative static image character rejected");
            with_images.set(L"characters.rio", char_mp4.wstring());
            check(errors(with_images), "video rejected on characters");
            reopened.set(L"characters.gen", (directory / L"missing.pmx").wstring());
            check(errors(reopened), "missing file rejected");
            reopened.set(L"characters.gen", path.wstring());
            check(errors(reopened), "wrong extension rejected");
        }
        {
            auto notes_path = directory / L"notes.ini";
            auto note_png = directory / L"\u97f3\u7b26 Red 1=2.PNG";
            auto note_webp = directory / L"open_anim.webp";
            auto note_gif = directory / L"snare_loop.GIF";
            auto note_mp4 = directory / L"note_clip.mp4";
            write(note_png, "PNG");
            write(note_webp, "RIFF");
            write(note_gif, "GIF89a");
            write(note_mp4, "MP4");
            auto m = Model::open(notes_path);
            size_t note_count = 0;
            for (auto k : gd::notes::guitar_keys) {
                const auto id = L"notes." + lower(k);
                check(m.all_fields().contains(id) && m.get(id).empty(), "default guitar note field empty");
                ++note_count;
            }
            for (auto k : gd::notes::drum_keys) {
                const auto id = L"notes." + lower(k);
                check(m.all_fields().contains(id) && m.get(id).empty(), "default drum note field empty");
                ++note_count;
            }
            check(note_count == 15, "all 15 note lane fields registered");
            for (auto k : gd::notes::hit_effect_keys) {
                const auto id = L"notes." + lower(k);
                check(m.all_fields().contains(id) && m.get(id).empty(), "default hit effect field empty");
            }
            m.set(L"notes.guitarhiteffect", note_webp.wstring());
            m.set(L"notes.drumhiteffect", note_gif.wstring());
            m.set(L"notes.guitarred", note_png.wstring());
            m.set(L"notes.guitaropen", note_webp.wstring());
            m.set(L"notes.drumsnare", note_gif.wstring());
            m.set(L"notes.drumrightcymbal", note_png.wstring());
            check(!errors(m), "valid note image, WebP and GIF paths accepted");
            m.save();
            auto saved = Model::open(notes_path);
            check(saved.get(L"notes.guitarhiteffect") == note_webp.wstring() &&
                      saved.get(L"notes.drumhiteffect") == note_gif.wstring(),
                  "instrument hit effects round trip independently");
            check(saved.get(L"notes.guitarred") == note_png.wstring() &&
                      saved.get(L"notes.guitaropen") == note_webp.wstring() &&
                      saved.get(L"notes.drumsnare") == note_gif.wstring() &&
                      saved.get(L"notes.drumrightcymbal") == note_png.wstring() &&
                      saved.get(L"notes.guitargreen").empty(),
                  "note paths round trip");
            check(profile(notes_path, L"notes", L"GuitarRed") == note_png.wstring() &&
                      profile(notes_path, L"notes", L"GuitarOpen") == note_webp.wstring() &&
                      profile(notes_path, L"notes", L"DrumSnare") == note_gif.wstring() &&
                      profile(notes_path, L"notes", L"DrumRightCymbal") == note_png.wstring(),
                  "Win32 INI readback for [notes]");
            saved.set(L"notes.guitaropen", L"");
            saved.set(L"notes.guitarhiteffect", L"");
            saved.save();
            check(profile(notes_path, L"notes", L"GuitarHitEffect").empty() &&
                      profile(notes_path, L"notes", L"DrumHitEffect") == note_gif.wstring(),
                  "clearing the guitar effect preserves the drum effect");
            check(Model::open(notes_path).get(L"notes.guitaropen").empty(), "restore original note lane");
            std::filesystem::remove(note_gif);
            auto offline = Model::open(notes_path);
            check(!errors(offline), "unchanged missing note asset does not block unrelated edits");
            offline.set(L"notes.drumhihat", note_gif.wstring());
            check(errors(offline), "missing note file rejected");
            offline.set(L"notes.drumhihat", L"relative_note.png");
            check(errors(offline), "relative note path rejected");
            offline.set(L"notes.drumhihat", note_mp4.wstring());
            check(errors(offline), "video file rejected on notes");
        }
        {
            auto shutters_path = directory / L"shutters.ini";
            auto board_png = directory / L"\u6321\u677f 1=2.png";
            auto board_mp4 = directory / L"guitar_hidden.mp4";
            auto board_webm = directory / L"drum_sudden.webm";
            write(board_png, "PNG");
            write(board_mp4, "MP4");
            write(board_webm, "WEBM");
            auto m = Model::open(shutters_path);
            size_t shutter_count = 0;
            for (auto k : gd::shutters::keys) {
                const auto id = L"shutters." + lower(k);
                check(m.all_fields().contains(id) && m.get(id).empty(), "default shutter field empty");
                ++shutter_count;
            }
            check(shutter_count == 9, "all 9 shutter fields registered");
            m.set(L"shutters.board", board_png.wstring());
            m.set(L"shutters.guitarhidden", board_mp4.wstring());
            m.set(L"shutters.drumsudden", board_webm.wstring());
            check(!errors(m), "valid shutter image and video paths accepted");
            m.save();
            auto saved = Model::open(shutters_path);
            check(saved.get(L"shutters.board") == board_png.wstring() &&
                      saved.get(L"shutters.guitarhidden") == board_mp4.wstring() &&
                      saved.get(L"shutters.drumsudden") == board_webm.wstring() &&
                      saved.get(L"shutters.hidden").empty(),
                  "shutter paths round trip");
            check(profile(shutters_path, L"shutters", L"Board") == board_png.wstring() &&
                      profile(shutters_path, L"shutters", L"GuitarHidden") == board_mp4.wstring() &&
                      profile(shutters_path, L"shutters", L"DrumSudden") == board_webm.wstring(),
                  "Win32 INI readback for [shutters]");
            saved.set(L"shutters.board", L"");
            saved.save();
            check(Model::open(shutters_path).get(L"shutters.board").empty(), "restore original shutter board");
            std::filesystem::remove(board_webm);
            auto offline = Model::open(shutters_path);
            check(!errors(offline), "unchanged missing shutter asset does not block unrelated edits");
            offline.set(L"shutters.drumhidden", board_webm.wstring());
            check(errors(offline), "missing shutter file rejected");
            offline.set(L"shutters.drumhidden", L"relative_board.png");
            check(errors(offline), "relative shutter path rejected");
            offline.set(L"shutters.drumhidden", shutters_path.wstring());
            check(errors(offline), "unsupported shutter extension rejected");
        }
        auto path = directory / L"设置 with spaces.ini";
        {
            auto exclusive_path = directory / L"exclusive.ini";
            auto exclusive = Model::open(exclusive_path);
            exclusive.set(L"output.main.mode", L"exclusive");
            exclusive.set(L"output.main.refresh", L"144");
            exclusive.prepare_studio();
            check(!errors(exclusive), "exclusive output model accepts independent refresh");
            exclusive.save();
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
            check(!keys.on(L"display.autoplay") && !keys.on(L"display.experimentalguitar2p"),
                  "autoplay and two-player Guitar default off");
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
            check(!keys.on(L"display.handsync") && keys.get(L"display.handsyncms") == L"100", "Hand Sync defaults");
            for (auto id : {L"display.autoplay", L"display.experimentalguitar2p", L"display.handsync"}) {
                keys.set(id, L"2");
                check(errors(keys), "patch switches accept only 0 and 1");
                keys.set(id, L"1");
            }
            for (auto ms : {L"-1", L"101", L"1.5"}) {
                keys.set(L"display.handsyncms", ms);
                check(errors(keys), "Hand Sync requires whole milliseconds from 0 to 100");
            }
            keys.set(L"display.handsyncms", L"0");
            check(!errors(keys), "zero disables Hand Sync");
            keys.set(L"display.handsyncms", L"45");
            keys.save();
            auto saved = Model::open(keys_path);
            check(saved.on(L"display.handsync") && saved.get(L"display.handsyncms") == L"45", "Hand Sync roundtrip");
            check(saved.on(L"display.faststartup"), "fast startup roundtrip");
            check(saved.on(L"display.autoplay") && saved.on(L"display.experimentalguitar2p"),
                  "autoplay and two-player Guitar roundtrip");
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
        check(!model.on(L"outputs.forceresultlive2d"), "results override is opt-in");
        model.set(L"outputs.forceresultlive2d", L"1");
        check(!model.needs_routing(), "retaining the character alone does not change output ownership");
        model.set(L"output.left.renderlive2d", L"0");
        model.set(L"output.right.renderlive2d", L"0");
        model.save();
        check(profile(path, L"display", L"Width") == L"3840", "Win32 rendering defaults");
        check(profile(path, L"output.left", L"RenderLive2D") == L"0" &&
                  profile(path, L"output.left", L"Enabled") == L"0",
              "save side preference while off");
        check(profile(path, L"outputs", L"ForceResultLive2D") == L"1", "save results preference while left is off");
        model.set(L"outputs.enabled", L"0");
        model.save();
        model.set(L"outputs.enabled", L"1");
        check(!model.on(L"output.left.renderlive2d"), "mode preserves preference");
        model.set(L"outputs.customrouting", L"1");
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
        check(!model.on(L"outputs.forceresultlive2d"), "restore clears the results override");
        model.save();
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
        legacy.save();
        check(bytes(empty).empty(), "empty no-op save");
        legacy.prepare_studio();
        check(legacy.on(L"output.main.enabled") && !legacy.needs_routing() && legacy.on(L"outputs.enabled"),
              "pre-routing files open with a usable default main screen");

        // The last empty value and newly inserted keys can share the EOF offset.
        auto partial = directory / L"partial.ini";
        write(partial, "[display]\r\n; preserve\nRefresh=");
        auto edited = Model::open(partial);
        edited.set(L"outputs.enabled", L"1");
        edited.set(L"display.width", L"1280");
        edited.set(L"display.refresh", L"90");
        edited.set(L"display.refresh", L"144");
        auto serialized = edited.serialize();
        check(std::string(serialized.begin(), serialized.end()) ==
                  "[display]\r\n; preserve\nRefresh=144\r\nWidth=1280\r\n[outputs]\r\nEnabled=1\r\n",
              "replace and append at EOF in schema order");
        auto reverted = edited;
        reverted.set(L"display.width", L"1920");
        reverted.set(L"display.refresh", L"");
        reverted.set(L"outputs.enabled", L"0");
        check(!reverted.dirty() && reverted.serialize() == reverted.loaded.bytes && edited.dirty(),
              "copy and revert preserve independent pending edits");

        auto duplicate = directory / L"duplicates.ini";
        write(duplicate, "; keep\n[DISPLAY]\nWidth=1920\nHeight=1080\nRefresh=60\nrefresh=240\nUnknown=abc\n"
                         "[display]\nWidth=3840\nLaterOnly=retained\n[outputs]\nEnabled=1\nEnabled=0\n"
                         "[output.main]\nEnabled=1\nMonitor=primary\n[output.main]\nX=999\n"
                         "[unknown]\nA=one\nA=two\n");
        auto dup = Model::open(duplicate);
        check(dup.get(L"display.width") == L"1920" && dup.get(L"display.refresh") == L"60" &&
                  dup.get(L"output.main.x") == L"0",
              "first section and key win");
        dup.set(L"display.refresh", L"144");
        dup.save();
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
        for (const auto& entry : std::filesystem::directory_iterator(directory))
            check(!entry.path().filename().wstring().starts_with(L"duplicates.ini.bak-"), "save leaves no INI backup");
        auto unchanged = read_file(duplicate);
        dup.save();
        check(read_file(duplicate) == unchanged, "compatible no-op save");
        write(duplicate, bytes(duplicate) + "; external\n");
        auto external = read_file(duplicate);
        dup.set(L"display.refresh", L"120");
        rejects([&] { dup.save(); }, "external edit must reject");
        check(read_file(duplicate) == external, "external edit preserved");
        dup = Model::open(duplicate);
        dup.set(L"display.refresh", L"120");
        dup.save();
        check(profile(duplicate, L"display", L"Refresh") == L"120" &&
                  bytes(duplicate).find("; external") != std::string::npos,
              "reload resolves the conflict in the original file");
        auto raced = directory / L"created-later.ini";
        auto missing = Model::open(raced);
        write(raced, "; another process\n");
        rejects([&] { missing.save(); }, "created missing target is conflict");

        auto unicode = directory / L"unicode.ini";
        write(unicode, "\xef\xbb\xbf; \xe6\x97\xa5\xe6\x9c\xac\n[display]\nRefresh=60\n");
        auto utf = Model::open(unicode);
        check(!utf.encoding_warning.empty() && !utf.dirty(), "UTF8 conversion explicit warning");
        utf.save();
        auto encoded = read_file(unicode).bytes;
        check(encoded[0] == 0xff && encoded[1] == 0xfe, "UTF16LE conversion");
        check(profile(unicode, L"display", L"Refresh") == L"60", "Unicode Win32 readback");
        utf.set(L"display.refresh", L"144");
        utf.save();
        check(profile(unicode, L"display", L"Refresh") == L"144", "UTF16 edit readback");
        const std::vector<unsigned char> japanese{0xe5, 0x65, 0x2c, 0x67};
        check(std::search(encoded.begin(), encoded.end(), japanese.begin(), japanese.end()) != encoded.end(),
              "Unicode comment preserved");

        auto invalid = directory / L"invalid.ini";
        write(invalid, "[outputs]\nEnabled=1\n[output.left]\nEnabled=0\nRenderLive2D=broken\nWidth=bad\n");
        auto inert = Model::open(invalid);
        check(!errors(inert), "unchanged inactive invalid values preserved");
        inert.set(L"display.refresh", L"120");
        inert.save();
        check(profile(invalid, L"output.left", L"Width") == L"bad", "inactive invalid roundtrip");
        inert.set(L"output.left.width", L"newbad");
        check(errors(inert), "new invalid edits must block even if off");
        inert = Model::open(invalid);
        inert.set(L"output.left.enabled", L"1");
        check(errors(inert), "active invalid values must block");
        inert.set(L"outputs.customrouting", L"0");
        check(!errors(inert) && inert.on(L"outputs.enabled"), "Spice2x layout ignores saved routes");
        inert.save();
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
