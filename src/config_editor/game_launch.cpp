#include "game_launch.h"
#include <tlhelp32.h>
#include <shellapi.h>
#include <memory>
#include <stdexcept>

namespace editor {
namespace {
bool exists_file(const Path& file) {
    std::error_code ec;
    return std::filesystem::is_regular_file(file, ec);
}
} // namespace
// Spice compares every argument case-insensitively after stripping leading
// dashes. Check the decoded argv, including quoted options, before starting.
std::wstring extra_error(const std::wstring& flags) {
    if (flags.empty())
        return {};
    if (flags.front() != L'-' || flags.find_first_of(L"\r\n") != flags.npos)
        return L"launchSyntax";
    bool quoted = false;
    unsigned slashes = 0;
    for (auto c : flags) {
        if (c == L'"' && slashes % 2 == 0)
            quoted = !quoted;
        slashes = c == L'\\' ? slashes + 1 : 0;
    }
    if (quoted)
        return L"launchSyntax";
    int argc = 0;
    std::unique_ptr<LPWSTR, decltype(&LocalFree)> args(CommandLineToArgvW((L"spice64.exe " + flags).c_str(), &argc),
                                                       LocalFree);
    if (!args)
        return L"launchSyntax";
    for (int i = 1; i < argc; ++i) {
        auto flag = lower(args.get()[i]);
        flag.erase(0, flag.find_first_not_of(L'-'));
        flag = flag.substr(0, flag.find(L'='));
        if (flag.starts_with(L"sp2x-"))
            flag.erase(0, 5);
        if (flag == L"e" || flag == L"a" || flag == L"v" || flag == L"gdalayout" || flag == L"gdaonewindow" ||
            flag == L"cmdoverride")
            return L"launchConflict";
        if (flag == L"k" || flag == L"z") {
            if (i + 1 == argc || !*args.get()[i + 1] || *args.get()[i + 1] == L'-')
                return L"launchSyntax";
            if (lower(Path(args.get()[i + 1]).filename().wstring()) == L"gd-arena-fix.dll")
                return L"launchConflict";
        }
    }
    return {};
}
Path studio_root() {
    wchar_t exe[32768];
    const auto length = GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe)));
    if (!length || length >= std::size(exe))
        throw std::runtime_error("Cannot locate the running launcher.");
    return Path(exe).parent_path();
}

Path studio_ini(const Path& root) {
    return root / L"modules" / L"gd-arena-fix.ini";
}

LaunchPlan plan_game(const Path& root, const Model& model, const std::wstring& instrument) {
    if (instrument != L"drum" && instrument != L"guitar")
        throw std::invalid_argument("Invalid cabinet selection.");
    const bool guitar = instrument == L"guitar";
    const std::wstring ea3 = guitar ? L"prop/ea3-config-gf.xml" : L"prop/ea3-config-dm.xml";
    const std::wstring app = guitar ? L"prop/app-config-jc.xml" : L"prop/app-config-jd.xml";
    const std::wstring avs = guitar ? L"prop/avs-config-jc.xml" : L"prop/avs-config-jd.xml";
    LaunchPlan plan;
    plan.routed = model.needs_routing();
    plan.root = root;
    if (!root.is_absolute() || model.path != studio_ini(root)) {
        plan.error = L"launchLocation";
        return plan;
    }
    plan.command = L"spice64.exe -cmdoverride -e " + ea3 + L" -a " + app + L" -v " + avs +
                   (plan.routed ? L" -gdalayout 4" : L" -gdalayout 1") + L" -k gd-arena-fix.dll";
    plan.extra = trim(model.get(L"launcher.extraflags"));
    if (plan.command.size() + 1 + plan.extra.size() >= 32767) {
        plan.error = L"launchTooLong";
        return plan;
    }
    plan.error = extra_error(plan.extra);
    if (!plan.error.empty())
        return plan;
    const Path required[]{L"spice64.exe", ea3, app, avs, L"modules/gd-arena-fix.dll"};
    for (const auto& file : required) {
        if (!exists_file(plan.root / file)) {
            plan.error = L"launchMissing";
            plan.detail = file.generic_wstring();
            break;
        }
    }
    return plan;
}

bool game_running(const Path& root) {
    const auto exe = (root / L"spice64.exe").wstring();
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return false;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    bool found = false;
    for (BOOL ok = Process32FirstW(snapshot, &entry); ok; ok = Process32NextW(snapshot, &entry)) {
        if (_wcsicmp(entry.szExeFile, L"spice64.exe"))
            continue;
        HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
        if (!proc)
            continue;
        wchar_t image[32768];
        DWORD length = DWORD(std::size(image));
        found = QueryFullProcessImageNameW(proc, 0, image, &length) && !_wcsicmp(image, exe.c_str());
        CloseHandle(proc);
        if (found)
            break;
    }
    CloseHandle(snapshot);
    return found;
}

HANDLE start_game(LaunchPlan& plan) {
    if (!plan.error.empty())
        return nullptr;
    if (game_running(plan.root)) {
        plan.error = L"launchRunning";
        return nullptr;
    }
    const auto exe = plan.root / L"spice64.exe";
    auto command = plan.command;
    if (!plan.extra.empty())
        command += L" " + plan.extra;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, plan.root.c_str(), &startup,
                        &process)) {
        const auto code = GetLastError();
        plan.error = L"launchFailed";
        plan.detail = L"Win32 " + std::to_wstring(code);
        return nullptr;
    }
    CloseHandle(process.hThread);
    return process.hProcess;
}
} // namespace editor
