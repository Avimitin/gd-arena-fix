#include "model.h"
#include "game_launch.h"
#include "display_check.h"
#include "character_preview.h"
#include "../key_bindings.h"
#include "diagnose.h"
#include "video_codec.h"
#include <objbase.h>
#include <WebView2.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wrl.h>
#include <algorithm>
#include <future>
#include <fstream>
#include <sstream>
#include <stdexcept>

using namespace Microsoft::WRL;
using namespace editor;
namespace {
constexpr wchar_t origin[] = L"https://studio.invalid";
const std::wstring page = std::wstring(origin) + L"/index.html";
struct Asset {
    const wchar_t* path;
    int id;
    const wchar_t* mime;
};
const Asset assets[] = {
#include "studio_assets.inc"
};
HWND window;
ComPtr<ICoreWebView2Controller> controller;
ComPtr<ICoreWebView2> view;
Model model;
bool dirty = false;
std::wstring pending_save;
constexpr UINT_PTR save_timer = 5;
void cancel_autosave() {
    KillTimer(window, save_timer);
    pending_save.clear();
}
std::wstring language;
std::vector<HWND> labels;
std::future<DiagnosticFacts> report;
std::future<Portrait> portrait;
struct PreviewRequest {
    std::wstring id, path;
    unsigned slot;
};
std::optional<PreviewRequest> pending;
std::wstring rendering;
void start_preview() {
    if (!pending || portrait.valid())
        return;
    rendering = pending->id;
    portrait = std::async(std::launch::async, character_preview, Path(pending->path), pending->slot);
    pending.reset();
    SetTimer(window, 4, 30, nullptr);
}
// One metadata read at a time. Replacing a pending path bounds the queue
// to one entry per field even when the user pastes or undoes rapidly.
constexpr UINT_PTR video_timer = 6;
std::map<std::wstring, std::wstring> video_requests;
std::future<std::wstring> video_result;
std::wstring video_field, video_path;
void start_video_check() {
    if (video_result.valid() || video_requests.empty())
        return;
    auto next = video_requests.begin();
    video_field = next->first;
    video_path = std::move(next->second);
    video_requests.erase(next);
    video_result = std::async(std::launch::async, video_hint, video_path);
    SetTimer(window, video_timer, 80, nullptr);
}
Path selected_log;
HANDLE game = nullptr;
std::wstring tr(const wchar_t* en, const wchar_t* cn, const wchar_t* tw) {
    return language == L"zh-CN" ? cn : language == L"zh-TW" ? tw : en;
}
std::wstring quote(const std::wstring& s) {
    std::wstring out = L"\"";
    for (wchar_t c : s) {
        if (c == L'"' || c == L'\\')
            out += L'\\';
        if (c < 32) {
            wchar_t buf[8];
            swprintf_s(buf, L"\\u%04x", static_cast<unsigned>(c));
            out += buf;
        } else
            out += c;
    }
    return out + L"\"";
}
struct TaskString {
    LPWSTR p = nullptr;
    ~TaskString() {
        CoTaskMemFree(p);
    }
};
void check(HRESULT result) {
    if (FAILED(result))
        throw std::runtime_error("WebView2 initialization failed.");
}
void post(const std::wstring& json) {
    view->PostWebMessageAsJson(json.c_str());
}
// Only offer completed reports written by the plugin. Partial files may
// remain in the folder after an interrupted write.
Path latest_profile() {
    const auto directory = model.path.parent_path();
    WIN32_FIND_DATAW file{};
    const auto search = FindFirstFileW((directory / L"gd-arena-fix.profile-*-*.csv").c_str(), &file);
    if (search == INVALID_HANDLE_VALUE)
        return {};
    struct Search {
        HANDLE handle;
        ~Search() {
            FindClose(handle);
        }
    } guard{search};
    Path latest;
    FILETIME modified{};
    do {
        if ((file.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) || file.nFileSizeHigh ||
            file.nFileSizeLow < 64 || CompareFileTime(&file.ftLastWriteTime, &modified) <= 0)
            continue;
        std::wstring_view name(file.cFileName);
        constexpr std::wstring_view prefix = L"gd-arena-fix.profile-";
        if (!name.starts_with(prefix) || !name.ends_with(L".csv"))
            continue;
        name.remove_prefix(prefix.size());
        name.remove_suffix(4);
        const auto split = name.find_first_not_of(L"0123456789");
        if (!split || split == name.npos || name[split] != L'-' || split + 1 == name.size() ||
            name.find_first_not_of(L"0123456789", split + 1) != name.npos)
            continue;
        auto path = directory / file.cFileName;
        std::ifstream input(path, std::ios::binary);
        char tail[64]{};
        if (!input.seekg(-64, std::ios::end).read(tail, sizeof(tail)) ||
            std::string_view(tail, sizeof(tail)).find("\n0,0,0,End,") == std::string_view::npos || tail[63] != '\n')
            continue;
        modified = file.ftLastWriteTime;
        latest = path;
    } while (FindNextFileW(search, &file));
    return latest;
}
void profile_command(const std::wstring& command) {
    auto marker = model.path;
    marker.replace_extension(L".profile-once");
    bool ok = true;
    if (!game && command == L"profileArm") {
        const HANDLE file =
            CreateFileW(marker.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE)
            CloseHandle(file);
        else
            ok = GetLastError() == ERROR_FILE_EXISTS;
    }
    WIN32_FILE_ATTRIBUTE_DATA data{};
    bool exists = GetFileAttributesExW(marker.c_str(), GetFileExInfoStandard, &data) != FALSE;
    if ((!exists && GetLastError() != ERROR_FILE_NOT_FOUND) ||
        (exists && (data.nFileSizeHigh || data.nFileSizeLow ||
                    (data.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)))))
        ok = false;
    if (!game && exists && ok && command == L"profileCancel") {
        ok = DeleteFileW(marker.c_str()) != FALSE;
        exists = !ok;
    }
    const auto latest = latest_profile();
    bool reveal_error = false;
    if (command == L"profileFolder") {
        auto item = latest.empty() ? nullptr : ILCreateFromPathW(latest.c_str());
        reveal_error = !item || FAILED(SHOpenFolderAndSelectItems(item, 0, nullptr, 0));
        if (item)
            ILFree(item);
    }
    post(std::wstring(L"{\"type\":\"profileState\",\"armed\":") + (exists ? L"true" : L"false") + L",\"error\":" +
         (ok ? L"false" : L"true") + L",\"revealError\":" + (reveal_error ? L"true" : L"false") + L",\"latest\":" +
         quote(latest.filename().wstring()) + L"}");
}
void launch_status(const LaunchPlan& plan, bool preview) {
    post(std::wstring(L"{\"type\":\"") + (preview ? L"preview" : L"launch") + L"\",\"command\":" + quote(plan.command) +
         L",\"routed\":" + (plan.routed ? L"true" : L"false") + L",\"error\":" + quote(plan.error) + L",\"detail\":" +
         quote(plan.detail) + L"}");
}
std::wstring display_list(const std::vector<Monitor>& displays) {
    std::wstring list = L"[";
    for (const auto& m : displays) {
        if (list.size() > 1)
            list += L",";
        list += L"{\"id\":" + quote(m.selector()) + L",\"device\":" + quote(m.device) + L",\"name\":" +
                quote(m.device + L" · " + m.name) + L",\"primary\":" + (m.primary ? L"true" : L"false") +
                L",\"width\":" + std::to_wstring(m.bounds.right - m.bounds.left) + L",\"height\":" +
                std::to_wstring(m.bounds.bottom - m.bounds.top) + L",\"hz\":" +
                std::to_wstring(m.modes.desktop.RefreshRate) + L",\"modes\":";
        if (!m.modes.complete) {
            list += L"null}";
            continue;
        }
        list += L"[";
        for (const auto& mode : m.modes.progressive) {
            if (list.back() != L'[')
                list += L",";
            list += L"[" + std::to_wstring(mode.Width) + L"," + std::to_wstring(mode.Height) + L"," +
                    std::to_wstring(mode.RefreshRate) + L"]";
        }
        list += L"]}";
    }
    return list + L"]";
}
// Recheck after a correction or hot-plug. Only the same warnings may be acknowledged.
std::optional<DisplayCheck> pending_check;
bool confirm_displays(const Model& next, const std::vector<Monitor>& displays, bool proceed) {
    auto result = check_displays(next, displays);
    const bool accepted = proceed && !result.blocked && pending_check == result;
    pending_check.reset();
    if (result.issues.empty() || accepted)
        return true;
    std::wstring json = L"{\"type\":\"displayCheck\",\"monitors\":" + display_list(displays) + L",\"blocked\":" +
                        (result.blocked ? L"true" : L"false") + L",\"issues\":[";
    for (const auto& item : result.issues) {
        if (json.back() != L'[')
            json += L",";
        json += L"{\"kind\":" + quote(item.kind) + L",\"role\":" + quote(item.role) + L",\"device\":" +
                quote(item.device) + L",\"requested\":" + quote(item.requested) + L",\"suggested\":" +
                quote(item.suggested) + L",\"desktop\":" + quote(item.desktop) + L"}";
    }
    json += L"],\"changes\":{";
    if (result.fixable) {
        for (const auto& [field, value] : result.changes) {
            if (json.back() != L'{')
                json += L",";
            json += quote(field) + L":" + quote(value);
        }
    }
    pending_check = std::move(result);
    post(json + L"}}");
    return false;
}
void state(bool saved = false, bool automatic = false) {
    std::wstring fields = L"{";
    for (const auto& [key, field] : model.all_fields()) {
        if (key == L"outputs.enabled" || key == L"outputs.customrouting")
            continue;
        if (fields.size() > 1)
            fields += L",";
        fields += quote(key) + L":" + quote(field.value());
    }
    if (automatic) {
        post(L"{\"type\":\"autosaved\",\"fields\":" + fields + L"}}");
        return;
    }
    std::wstring bindings = L"[";
    for (const auto& spec : gd::navigation::bindings) {
        if (bindings.size() > 1)
            bindings += L",";
        bindings += L"[" + quote(lower(spec.name)) + L"," + quote(spec.fallback) + L"]";
    }
    std::wstring overrides;
    for (const auto& name : environment_overrides()) {
        if (!overrides.empty())
            overrides += L", ";
        overrides += name;
    }
    post(L"{\"type\":\"state\",\"fields\":" + fields + L"},\"bindings\":" + bindings + L"],\"monitors\":" +
         display_list(probe_displays()) + L",\"path\":" + quote(model.path.wstring()) + L",\"overrides\":" +
         quote(overrides) + L",\"convert\":" + (model.encoding_warning.empty() ? L"false" : L"true") + L",\"saved\":" +
         (saved ? L"true" : L"false") + L"}");
}
void clear_labels() {
    for (HWND label : labels)
        DestroyWindow(label);
    labels.clear();
    KillTimer(window, 1);
}
void identify() {
    clear_labels();
    for (const auto& m : monitors()) {
        auto text = m.device + L"\n" + m.name;
        HWND label = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", text.c_str(),
                                     WS_POPUP | WS_BORDER | SS_CENTER | WS_VISIBLE, m.bounds.left + 20,
                                     m.bounds.top + 20, 300, 60, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (label)
            labels.push_back(label);
    }
    SetTimer(window, 1, 3000, nullptr);
}
bool discard() {
    return !dirty ||
           MessageBoxW(window, tr(L"Discard unsaved changes?", L"放弃未保存的更改？", L"捨棄未儲存的變更？").c_str(),
                       L"GITADORA", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;
}
void message(const std::wstring& body) {
    std::wistringstream input(body);
    std::wstring command, line;
    std::getline(input, command);
    const bool automatic = command == L"autosave";
    try {
        if (command == L"load") {
            cancel_autosave();
            dirty = false;
            state();
            return;
        }
        if (command == L"reload") {
            cancel_autosave();
            model = Model::open(model.path);
            model.prepare_studio();
            dirty = false;
            state();
            return;
        }
        if (command == L"draft") {
            // Retain the newest draft so closing before the timer fires also saves it.
            pending_save = L"autosave" + body.substr(command.size());
            dirty = true;
            SetTimer(window, save_timer, 650, nullptr);
            return;
        }
        if (command == L"pauseSave") {
            KillTimer(window, save_timer);
            return;
        }
        if (command == L"resumeSave") {
            if (!pending_save.empty())
                SetTimer(window, save_timer, 650, nullptr);
            return;
        }
        if (command == L"language") {
            std::getline(input, language);
            return;
        }
        if (command == L"monitors") {
            post(L"{\"type\":\"monitors\",\"monitors\":" + display_list(probe_displays()) + L"}");
            return;
        }
        if (command == L"profileFolder" || command == L"profileStatus" || command == L"profileArm" ||
            command == L"profileCancel") {
            profile_command(command);
            return;
        }
        if (command == L"identify") {
            identify();
            return;
        }
        if (command == L"characterPreview") {
            PreviewRequest request;
            std::getline(input, request.id);
            std::getline(input, line);
            if (line.size() != 1 || line[0] < L'0' || line[0] > L'2')
                return;
            request.slot = line[0] - L'0';
            std::getline(input, request.path);
            if (request.id.size() > 16 || request.path.size() >= 32767)
                return;
            pending = std::move(request);
            start_preview();
            return;
        }
        if (command == L"checkVideo") {
            std::wstring path;
            std::getline(input, line);
            std::getline(input, path);
            if (line.starts_with(L"backgrounds.") && model.all_fields().contains(line) &&
                gd::backgrounds::kind(path) == gd::backgrounds::Kind::Video) {
                video_requests[line] = std::move(path);
                start_video_check();
            }
            return;
        }
        if (command == L"chooseCharacter" || command == L"chooseBackground") {
            std::getline(input, line);
            const bool bg = command == L"chooseBackground";
            if (!line.starts_with(bg ? L"backgrounds." : L"characters.") || !model.all_fields().contains(line))
                return;
            wchar_t name[32768]{};
            OPENFILENAMEW dialog{sizeof(dialog)};
            dialog.hwndOwner = window;
            dialog.lpstrFile = name;
            dialog.nMaxFile = std::size(name);
            dialog.lpstrFilter = bg ? L"Images and "
                                      L"videos\0*.jpg;*.jpeg;*.png;*.bmp;*.gif;*.tif;*.tiff;*.webp;*.mp4;*.m4v;*.mov;*."
                                      L"wmv;*.avi;*.mkv;*.webm\0"
                                      L"Images\0*.jpg;*.jpeg;*.png;*.bmp;*.gif;*.tif;*.tiff;*.webp\0"
                                      L"Videos\0*.mp4;*.m4v;*.mov;*.wmv;*.avi;*.mkv;*.webm\0\0"
                                    : L"Live2D / MMD (*.model3.json, *.pmx)\0*.model3.json;*.pmx\0"
                                      L"Live2D (*.model3.json)\0*.model3.json\0MMD (*.pmx)\0*.pmx\0\0";
            dialog.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;
            if (GetOpenFileNameW(&dialog))
                post(L"{\"type\":" + quote(bg ? L"background" : L"character") + L",\"field\":" + quote(line) +
                     L",\"path\":" + quote(name) + L"}");
            return;
        }
        if (command == L"diagnose" || command == L"chooseLog") {
            if (report.valid())
                return;
            if (command == L"chooseLog") {
                wchar_t name[32768]{};
                OPENFILENAMEW dialog{sizeof(dialog)};
                dialog.hwndOwner = window;
                dialog.lpstrFile = name;
                dialog.nMaxFile = std::size(name);
                dialog.lpstrFilter = L"spice2x (*.txt, *.log)\0*.txt;*.log\0\0";
                dialog.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
                if (!GetOpenFileNameW(&dialog)) {
                    post(L"{\"type\":\"diagnoseCancelled\"}");
                    return;
                }
                selected_log = name;
            }
            report = std::async(std::launch::async, diagnose, model.path, selected_log);
            SetTimer(window, 2, 80, nullptr);
            return;
        }
        if (command == L"open") {
            ShellExecuteW(window, L"open", L"notepad.exe", (L"\"" + model.path.wstring() + L"\"").c_str(), nullptr,
                          SW_SHOW);
            return;
        }
        const bool proceed = command == L"startAnyway";
        const bool launch = command == L"start" || proceed || command == L"preview";
        if (!launch && !automatic && command != L"save")
            return;
        if (automatic)
            cancel_autosave();
        std::wstring instrument;
        if (launch)
            std::getline(input, instrument);
        Model next = model;
        while (std::getline(input, line)) {
            auto sep = line.find(L'=');
            if (sep == std::wstring::npos)
                throw std::runtime_error("Invalid field.");
            auto id = line.substr(0, sep), value = line.substr(sep + 1);
            const auto field = next.all_fields().find(id);
            if (field == next.all_fields().end() || value.find_first_of(L"\r\n") != value.npos)
                throw std::runtime_error("Invalid field.");
            if (field->second.value() != value)
                next.set(id, value);
        }
        next.set(L"outputs.enabled", L"1");
        next.set(L"outputs.customrouting", next.needs_routing() ? L"1" : L"0");
        LaunchPlan plan;
        if (launch) {
            plan = plan_game(studio_root(), next, instrument);
            if (command == L"preview") {
                launch_status(plan, true);
                return;
            }
            if (plan.error.empty() && (game || game_running(plan.root)))
                plan.error = L"launchRunning";
            if (!plan.error.empty()) {
                launch_status(plan, false);
                return;
            }
        }
        if (next.all_fields().at(L"launcher.extraflags").changed()) {
            auto error = extra_error(trim(next.get(L"launcher.extraflags")));
            if (!error.empty()) {
                post(L"{\"type\":\"invalid\",\"field\":\"launcher.extraflags\",\"reason\":" + quote(error) +
                     L",\"detail\":\"\"}");
                return;
            }
        }
        const auto displays = launch ? probe_displays() : monitors();
        for (const auto& issue : next.validate(displays)) {
            if (issue.error) {
                post(L"{\"type\":\"invalid\",\"field\":" + quote(issue.field) + L",\"detail\":" + quote(issue.message) +
                     L"}");
                return;
            }
        }
        if (launch && !confirm_displays(next, displays, proceed))
            return;
        cancel_autosave();
        if (!launch || next.dirty() || !model.loaded.exists || !next.encoding_warning.empty()) {
            next.save();
        } else if (read_file(model.path) != model.loaded)
            throw std::runtime_error("The file changed on disk. Reload before launching.");
        model = std::move(next);
        dirty = false;
        if (!launch) {
            state(true, automatic);
            return;
        }
        state();
        clear_labels();
        game = start_game(plan);
        launch_status(plan, false);
        if (game)
            SetTimer(window, 3, 1000, nullptr);
    } catch (const std::exception& e) {
        const std::string why = e.what();
        post(L"{\"type\":\"error\",\"conflict\":" + std::wstring(why.find("changed") != why.npos ? L"true" : L"false") +
             L",\"detail\":" + quote(std::wstring(why.begin(), why.end())) + L"}");
    }
}
void fail_start() {
    MessageBoxW(window,
                tr(L"The editor could not start WebView2. Install or repair Microsoft Edge WebView2 Runtime.",
                   L"编辑器无法启动 WebView2。请安装或修复 Microsoft Edge WebView2 运行时。",
                   L"編輯器無法啟動 WebView2。請安裝或修復 Microsoft Edge WebView2 執行階段。")
                    .c_str(),
                L"GITADORA", MB_ICONERROR);
    PostQuitMessage(1);
}
void start() {
    TaskString data;
    check(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &data.p));
    auto profile = Path(data.p) / L"GITADORA Display Studio" / L"WebView2";
    check(CreateCoreWebView2EnvironmentWithOptions(
        nullptr, profile.c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([](HRESULT hr, ICoreWebView2Environment*
                                                                                                raw) -> HRESULT {
            if (FAILED(hr) || !raw) {
                fail_start();
                return S_OK;
            }
            ComPtr<ICoreWebView2Environment> env = raw;
            hr = env->CreateCoreWebView2Controller(
                window,
                Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>([env](HRESULT status,
                                                                                          ICoreWebView2Controller* c)
                                                                                        -> HRESULT {
                    if (FAILED(status) || !c) {
                        fail_start();
                        return S_OK;
                    }
                    try {
                        controller = c;
                        check(c->get_CoreWebView2(&view));
                        RECT bounds;
                        GetClientRect(window, &bounds);
                        c->put_Bounds(bounds);
                        ComPtr<ICoreWebView2Settings> settings;
                        check(view->get_Settings(&settings));
                        settings->put_AreDevToolsEnabled(FALSE);
                        settings->put_AreDefaultContextMenusEnabled(FALSE);
                        settings->put_IsStatusBarEnabled(FALSE);
                        settings->put_AreHostObjectsAllowed(FALSE);
                        EventRegistrationToken token{};
                        check(view->add_NavigationStarting(
                            Callback<ICoreWebView2NavigationStartingEventHandler>([](auto*, auto* e) -> HRESULT {
                                TaskString url;
                                e->get_Uri(&url.p);
                                e->put_Cancel(!url.p || url.p != page);
                                return S_OK;
                            }).Get(),
                            &token));
                        check(view->add_NewWindowRequested(
                            Callback<ICoreWebView2NewWindowRequestedEventHandler>([](auto*, auto* e) -> HRESULT {
                                e->put_Handled(TRUE);
                                return S_OK;
                            }).Get(),
                            &token));
                        check(view->AddWebResourceRequestedFilter(L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL));
                        check(view->add_WebResourceRequested(
                            Callback<ICoreWebView2WebResourceRequestedEventHandler>([env](auto*, auto* e) -> HRESULT {
                                ComPtr<ICoreWebView2WebResourceRequest> req;
                                e->get_Request(&req);
                                TaskString url;
                                req->get_Uri(&url.p);
                                ComPtr<IStream> stream;
                                std::wstring headers;
                                for (const auto& a : assets)
                                    if (url.p && std::wstring(origin) + a.path == url.p) {
                                        auto r = FindResourceW(nullptr, MAKEINTRESOURCEW(a.id), RT_RCDATA);
                                        if (r)
                                            stream.Attach(SHCreateMemStream(
                                                static_cast<const BYTE*>(LockResource(LoadResource(nullptr, r))),
                                                SizeofResource(nullptr, r)));
                                        headers = L"Content-Type: " + std::wstring(a.mime) +
                                                  L"\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff";
                                        break;
                                    }
                                ComPtr<ICoreWebView2WebResourceResponse> response;
                                HRESULT result = env->CreateWebResourceResponse(stream.Get(), stream ? 200 : 404,
                                                                                stream ? L"OK" : L"Not found",
                                                                                headers.c_str(), &response);
                                if (SUCCEEDED(result))
                                    result = e->put_Response(response.Get());
                                return result;
                            }).Get(),
                            &token));
                        check(view->add_WebMessageReceived(
                            Callback<ICoreWebView2WebMessageReceivedEventHandler>([](auto*, auto* e) -> HRESULT {
                                TaskString source, text;
                                e->get_Source(&source.p);
                                if (source.p && source.p == page && SUCCEEDED(e->TryGetWebMessageAsString(&text.p)) &&
                                    text.p)
                                    message(text.p);
                                return S_OK;
                            }).Get(),
                            &token));
                        check(view->Navigate(page.c_str()));
                    } catch (...) {
                        fail_start();
                    }
                    return S_OK;
                }).Get());
            if (FAILED(hr))
                fail_start();
            return S_OK;
        }).Get()));
}
LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_SIZE && controller) {
        controller->put_IsVisible(wp != SIZE_MINIMIZED);
        if (wp == SIZE_MINIMIZED)
            return 0;
        RECT r;
        GetClientRect(hwnd, &r);
        controller->put_Bounds(r);
        return 0;
    }
    if (msg == WM_DPICHANGED) {
        auto r = reinterpret_cast<RECT*>(lp);
        SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER);
        return 0;
    }
    if (msg == WM_TIMER && wp == 1) {
        clear_labels();
        return 0;
    }
    if (msg == WM_TIMER && wp == video_timer && video_result.valid() &&
        video_result.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        KillTimer(hwnd, video_timer);
        try {
            const auto codec = video_result.get();
            if (!codec.empty())
                post(L"{\"type\":\"videoHint\",\"field\":" + quote(video_field) + L",\"path\":" + quote(video_path) +
                     L",\"codec\":" + quote(codec) + L"}");
        } catch (...) {
            // Metadata is optional. A read error must not block autosave.
        }
        start_video_check();
        return 0;
    }
    if (msg == WM_TIMER && wp == 4 && portrait.valid() &&
        portrait.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        KillTimer(hwnd, 4);
        Portrait result;
        try {
            result = portrait.get();
        } catch (...) {
            // A broken package must leave the path editable.
        }
        if (!pending)
            post(L"{\"type\":\"portrait\",\"id\":" + quote(rendering) + L",\"scale\":" +
                 std::to_wstring(result.nativeScale) + L",\"x\":" + std::to_wstring(result.nativeX) + L",\"y\":" +
                 std::to_wstring(result.nativeY) + L",\"png\":\"" + result.png + L"\"}");
        start_preview();
        return 0;
    }
    if (msg == WM_TIMER && wp == 2 && report.valid() &&
        report.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        KillTimer(hwnd, 2);
        std::wstring data = L"{\"type\":\"diagnosis\",\"facts\":{";
        try {
            bool first = true;
            for (const auto& [key, value] : report.get()) {
                if (!first)
                    data += L",";
                first = false;
                data += quote(key) + L":" + quote(value);
            }
        } catch (const std::exception&) {
            data += L"\"failed\":\"1\"";
        }
        post(data + L"}}");
        return 0;
    }
    if (msg == WM_TIMER && wp == 3 && game && WaitForSingleObject(game, 0) == WAIT_OBJECT_0) {
        DWORD code = 0;
        GetExitCodeProcess(game, &code);
        KillTimer(hwnd, 3);
        CloseHandle(game);
        game = nullptr;
        post(L"{\"type\":\"gameExit\",\"code\":" + std::to_wstring(code) + L"}");
        return 0;
    }
    if ((msg == WM_TIMER && wp == save_timer) || msg == WM_CLOSE) {
        if (!pending_save.empty()) {
            auto body = std::move(pending_save);
            message(body);
        }
        if (msg == WM_TIMER || !discard())
            return 0;
    }
    if (msg == WM_DESTROY) {
        clear_labels();
        if (game)
            CloseHandle(game);
        if (controller)
            controller->Close();
        view.Reset();
        controller.Reset();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
} // namespace
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR arguments, int show) {
    auto sys = GetUserDefaultUILanguage();
    if (PRIMARYLANGID(sys) == LANG_CHINESE)
        language = (SUBLANGID(sys) == 2 || SUBLANGID(sys) == 4) ? L"zh-CN" : L"zh-TW";
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
        return 1;
    try {
        if (arguments && *arguments)
            throw std::runtime_error("Start gd-arena.exe without arguments. It uses modules/gd-arena-fix.ini.");
        model = Model::open(studio_ini(studio_root()));
        model.prepare_studio();
        WNDCLASSW wc{};
        wc.hInstance = instance;
        wc.lpfnWndProc = proc;
        wc.lpszClassName = L"GdArenaStudio";
        wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(101));
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        RegisterClassW(&wc);
        constexpr int defaultWidth = 1440;
        constexpr int defaultHeight = 960;
        window = CreateWindowW(wc.lpszClassName, L"GITADORA Display Studio", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                               CW_USEDEFAULT, defaultWidth, defaultHeight, nullptr, nullptr, instance, nullptr);
        if (!window)
            return 1;
        MONITORINFO monitor{sizeof(MONITORINFO)};
        if (GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor)) {
            const RECT& work = monitor.rcWork;
            const int dpi = GetDpiForWindow(window);
            const int width = std::min<int>(MulDiv(defaultWidth, dpi, 96), work.right - work.left);
            const int height = std::min<int>(MulDiv(defaultHeight, dpi, 96), work.bottom - work.top);
            SetWindowPos(window, nullptr, work.left + (work.right - work.left - width) / 2,
                         work.top + (work.bottom - work.top - height) / 2, width, height, SWP_NOZORDER);
        }
        const bool normalLaunch = show == SW_SHOWNORMAL || show == SW_SHOW || show == SW_SHOWDEFAULT;
        ShowWindow(window, normalLaunch ? SW_SHOWMAXIMIZED : show);
        try {
            start();
        } catch (const std::exception&) {
            fail_start();
        }
        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        CoUninitialize();
        return int(msg.wParam);
    } catch (const std::exception& e) {
        std::string detail = e.what();
        std::wstring text = tr(L"Unable to open the editor.", L"无法打开编辑器。", L"無法開啟編輯器。");
        text += L"\n" + std::wstring(detail.begin(), detail.end());
        MessageBoxW(window, text.c_str(), L"GITADORA", MB_ICONERROR);
        CoUninitialize();
        return 1;
    }
}
