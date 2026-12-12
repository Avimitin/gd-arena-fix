#include "model.h"
#include "game_launch.h"
#include "character_preview.h"
#include "../key_bindings.h"
#include "diagnose.h"
#include <objbase.h>
#include <WebView2.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wrl.h>
#include <algorithm>
#include <future>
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
void launch_status(const LaunchPlan& plan, bool preview) {
    post(std::wstring(L"{\"type\":\"") + (preview ? L"preview" : L"launch") + L"\",\"command\":" +
         quote(plan.command) + L",\"error\":" + quote(plan.error) + L",\"detail\":" + quote(plan.detail) + L"}");
}
std::wstring display_list() {
    std::wstring list = L"[";
    for (const auto& m : monitors()) {
        if (list.size() > 1)
            list += L",";
        list += L"{\"id\":" + quote(m.selector()) + L",\"name\":" + quote(m.device + L" · " + m.name) + L"}";
    }
    return list + L"]";
}
void state(bool saved = false) {
    std::wstring bindings = L"[";
    for (const auto& spec : gd::navigation::bindings) {
        if (bindings.size() > 1)
            bindings += L",";
        bindings += L"[" + quote(lower(spec.name)) + L"," + quote(spec.fallback) + L"]";
    }
    std::wstring fields = L"{";
    for (const auto& [key, field] : model.fields) {
        if (fields.size() > 1)
            fields += L",";
        fields += quote(key) + L":" + quote(field.value());
    }
    std::wstring overrides;
    for (const auto& name : environment_overrides()) {
        if (!overrides.empty())
            overrides += L", ";
        overrides += name;
    }
    post(L"{\"type\":\"state\",\"fields\":" + fields + L"},\"bindings\":" + bindings + L"],\"monitors\":" +
         display_list() + L",\"path\":" + quote(model.path.wstring()) + L",\"overrides\":" + quote(overrides) +
         L",\"convert\":" + (model.encoding_warning.empty() ? L"false" : L"true") + L",\"saved\":" +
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
    try {
        if (command == L"load") {
            state();
            return;
        }
        if (command == L"reload") {
            model = Model::open(model.path);
            dirty = false;
            state();
            return;
        }
        if (command == L"dirty" || command == L"clean") {
            dirty = command == L"dirty";
            return;
        }
        if (command == L"language") {
            std::getline(input, language);
            return;
        }
        if (command == L"monitors") {
            post(L"{\"type\":\"monitors\",\"monitors\":" + display_list() + L"}");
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
        if (command == L"chooseCharacter" || command == L"chooseBackground") {
            std::getline(input, line);
            const bool bg = command == L"chooseBackground";
            if (!line.starts_with(bg ? L"backgrounds." : L"characters.") || !model.fields.contains(line))
                return;
            wchar_t name[32768]{};
            OPENFILENAMEW dialog{sizeof(dialog)};
            dialog.hwndOwner = window;
            dialog.lpstrFile = name;
            dialog.nMaxFile = std::size(name);
            dialog.lpstrFilter = bg ? L"Images and videos\0*.jpg;*.jpeg;*.png;*.bmp;*.gif;*.tif;*.tiff;*.webp;*.mp4;*.m4v;*.mov;*.wmv;*.avi;*.mkv;*.webm\0"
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
        const bool launch = command == L"start" || command == L"preview";
        if (!launch && command != L"save" && command != L"saveAs")
            return;
        std::wstring instrument;
        if (launch)
            std::getline(input, instrument);
        Model next = model;
        while (std::getline(input, line)) {
            auto sep = line.find(L'=');
            if (sep == std::wstring::npos)
                throw std::runtime_error("Invalid field.");
            auto id = line.substr(0, sep), value = line.substr(sep + 1);
            if (!next.fields.contains(id) || value.find_first_of(L"\r\n") != value.npos)
                throw std::runtime_error("Invalid field.");
            next.set(id, value);
        }
        LaunchPlan plan;
        if (launch) {
            plan = plan_game(next, instrument);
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
        for (const auto& issue : next.validate(monitors())) {
            if (issue.error) {
                post(L"{\"type\":\"invalid\",\"field\":" + quote(issue.field) + L",\"detail\":" + quote(issue.message) +
                     L"}");
                return;
            }
        }
        Path path = model.path;
        Snapshot expected = model.loaded;
        if (command == L"saveAs") {
            wchar_t filename[32768] = L"gd-arena-fix.ini";
            OPENFILENAMEW dialog{sizeof(dialog)};
            dialog.hwndOwner = window;
            dialog.lpstrFile = filename;
            dialog.nMaxFile = 32768;
            dialog.lpstrFilter = L"INI (*.ini)\0*.ini\0\0";
            dialog.lpstrDefExt = L"ini";
            dialog.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
            if (!GetSaveFileNameW(&dialog)) {
                post(L"{\"type\":\"cancel\"}");
                return;
            }
            path = filename;
            if (CompareStringOrdinal(filename, -1, model.path.c_str(), -1, TRUE) != CSTR_EQUAL) {
                expected = read_file(path);
                if (expected.exists && MessageBoxW(window, path.c_str(),
                                                   tr(L"Replace this file?", L"替换此文件？", L"取代此檔案？").c_str(),
                                                   MB_YESNO | MB_DEFBUTTON2) != IDYES) {
                    post(L"{\"type\":\"cancel\"}");
                    return;
                }
            }
        }
        if (!launch || next.dirty() || !expected.exists || !next.encoding_warning.empty())
            next.save(path, expected);
        else if (read_file(path) != expected)
            throw std::runtime_error("The file changed on disk. Reload or choose Save As.");
        if (path != model.path)
            selected_log.clear();
        model = std::move(next);
        dirty = false;
        if (!launch) {
            state(true);
            return;
        }
        state();
        clear_labels();
        game = start_game(plan);
        launch_status(plan, false);
        if (game) {
            SetTimer(window, 3, 1000, nullptr);
            ShowWindow(window, SW_MINIMIZE);
        }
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
                 std::to_wstring(result.nativeScale) + L",\"x\":" + std::to_wstring(result.nativeX) +
                 L",\"y\":" + std::to_wstring(result.nativeY) + L",\"png\":\"" + result.png + L"\"}");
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
    if (msg == WM_CLOSE && !discard())
        return 0;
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
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    auto sys = GetUserDefaultUILanguage();
    if (PRIMARYLANGID(sys) == LANG_CHINESE)
        language = (SUBLANGID(sys) == 2 || SUBLANGID(sys) == 4) ? L"zh-CN" : L"zh-TW";
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
        return 1;
    try {
        wchar_t exe[32768];
        GetModuleFileNameW(nullptr, exe, 32768);
        Path path = Path(exe).parent_path() / L"gd-arena-fix.ini";
        int argc;
        auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        for (int i = 1; i < argc; i++) {
            if ((std::wstring(argv[i]) == L"--config" || std::wstring(argv[i]) == L"-ConfigPath") && i + 1 < argc)
                path = argv[++i];
            else
                throw std::runtime_error("Usage: gd-arena-config.exe [--config path.ini]");
        }
        LocalFree(argv);
        model = Model::open(path);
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
