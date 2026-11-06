#include "model.h"
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <chrono>
#include <fstream>
#include <memory>
#include <stdexcept>

namespace {
using namespace editor;
constexpr int Save = 10, SaveAs = 11, Reload = 12, OpenIni = 13, Refresh = 14, Identify = 15, Restore = 16, Exit = 17,
              About = 18, Tabs = 19;
constexpr UINT ValidateTimer = 1, ExternalTimer = 2, IdentifyTimer = 3;
constexpr UINT RunUiTest = WM_APP + 1;
const wchar_t* role_names[] = {L"main", L"left", L"right", L"touch"};
const wchar_t* page_names[] = {L"Main", L"Left", L"Right", L"Touch", L"General"};
struct Choice {
    std::wstring label, value;
};
enum class Kind { Label, Edit, Check, Combo, Button, Group };
struct Control {
    HWND window{};
    int id{}, page{}, x{}, y{}, width{}, height{};
    Kind kind{};
    std::wstring field, tip;
    std::vector<Choice> choices;
};
LRESULT CALLBACK control_proc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
std::wstring error_text(const std::exception& error) {
    auto s = std::string(error.what());
    return std::wstring(s.begin(), s.end());
}
std::wstring window_text(HWND window) {
    std::wstring value(GetWindowTextLengthW(window) + 1, 0);
    int count = GetWindowTextW(window, value.data(), int(value.size()));
    value.resize(count);
    return value;
}
void require(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}
class App {
  public:
    Model model;
    HWND window{}, tabs{}, pages[5]{}, tooltip{}, status{}, path_label{};
    HFONT font{};
    HBRUSH background = CreateSolidBrush(RGB(248, 249, 251));
    std::vector<std::unique_ptr<Control>> controls;
    std::vector<Monitor> displays;
    std::vector<HWND> overlays;
    std::vector<Issue> issues;
    unsigned dpi = 96;
    int page = 0, scroll[5]{}, page_height[5]{}, page_view_height = 0;
    bool populating = false, laying_out = false, file_changed = false, external_check = false;
    bool test = false;
    Path test_directory;
    unsigned layout_count = 0, validation_count = 0;
    double validation_ms = 0;
    explicit App(const Path& path) : model(Model::open(path)), displays(monitors()) {}
    ~App() {
        if (font)
            DeleteObject(font);
        DeleteObject(background);
    }
    int px(int value) const {
        return MulDiv(value, int(dpi), 96);
    }
    Control* find(const std::wstring& field) {
        for (auto& c : controls)
            if (c->field == field)
                return c.get();
        return nullptr;
    }
    Control* by_id(int id) {
        for (auto& c : controls)
            if (c->id == id)
                return c.get();
        return nullptr;
    }
    Control& add(int p, Kind kind, const wchar_t* text, int x, int y, int w, int h, std::wstring field = {},
                 std::vector<Choice> choices = {}, int fixed_id = 0, std::wstring tip = {}) {
        auto c = std::make_unique<Control>();
        c->page = p;
        c->kind = kind;
        c->x = x;
        c->y = y;
        c->width = w;
        c->height = h;
        c->field = std::move(field);
        c->choices = std::move(choices);
        c->tip = std::move(tip);
        c->id = fixed_id ? fixed_id : 100 + int(controls.size());
        DWORD style = WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS;
        const wchar_t* cls = L"STATIC";
        DWORD ex = 0;
        switch (kind) {
        case Kind::Edit:
            cls = L"EDIT";
            style |= WS_TABSTOP | ES_AUTOHSCROLL;
            ex = WS_EX_CLIENTEDGE;
            break;
        case Kind::Check:
            cls = L"BUTTON";
            style |= WS_TABSTOP | BS_3STATE;
            break;
        case Kind::Combo:
            cls = WC_COMBOBOXW;
            style |= WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL;
            break;
        case Kind::Button:
            cls = L"BUTTON";
            style |= WS_TABSTOP | BS_PUSHBUTTON;
            break;
        case Kind::Group:
            cls = L"BUTTON";
            style |= BS_GROUPBOX;
            break;
        case Kind::Label:
            style |= SS_LEFT;
            break;
        }
        c->window = CreateWindowExW(ex, cls, text, style, 0, 0, 10, 10, p >= 0 ? pages[p] : window,
                                    reinterpret_cast<HMENU>(INT_PTR(c->id)), GetModuleHandleW(nullptr), nullptr);
        require(c->window != nullptr, "Could not create a Windows control.");
        if (kind == Kind::Edit || kind == Kind::Check || kind == Kind::Combo || kind == Kind::Button)
            SetWindowSubclass(c->window, control_proc, 1, reinterpret_cast<DWORD_PTR>(this));
        if (kind == Kind::Edit)
            SendMessageW(c->window, EM_SETLIMITTEXT, 2048, 0);
        auto& result = *c;
        controls.push_back(std::move(c));
        return result;
    }
    void label(int p, const wchar_t* text, int x, int y, int w = 146) {
        add(p, Kind::Label, text, x, y + 5, w, 20);
    }
    void row_combo(int p, const wchar_t* label_text, const std::wstring& field, int y, std::vector<Choice> choices,
                   const wchar_t* tip = L"") {
        label(p, label_text, 20, y);
        add(p, Kind::Combo, L"", 174, y, 370, 28, field, std::move(choices), 0, tip);
    }
    void create() {
        dpi = GetDpiForWindow(window);
        HMENU menu = CreateMenu(), file = CreatePopupMenu(), help = CreatePopupMenu();
        AppendMenuW(file, MF_STRING, Save, L"&Save\tCtrl+S");
        AppendMenuW(file, MF_STRING, SaveAs, L"Save &As...");
        AppendMenuW(file, MF_STRING, Reload, L"&Reload");
        AppendMenuW(file, MF_STRING, OpenIni, L"Open &INI");
        AppendMenuW(file, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(file, MF_STRING, Exit, L"E&xit");
        AppendMenuW(help, MF_STRING, About, L"&About");
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(file), L"&File");
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(help), L"&Help");
        SetMenu(window, menu);
        tabs = CreateWindowExW(0, WC_TABCONTROLW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS, 0, 0, 10,
                               10, window, reinterpret_cast<HMENU>(INT_PTR(Tabs)), nullptr, nullptr);
        for (int i = 0; i < 5; ++i) {
            TCITEMW item{};
            item.mask = TCIF_TEXT;
            item.pszText = const_cast<wchar_t*>(page_names[i]);
            TabCtrl_InsertItem(tabs, i, &item);
            pages[i] = CreateWindowExW(WS_EX_CONTROLPARENT, L"GdConfigPage", L"",
                                       WS_CHILD | WS_VSCROLL | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 10, 10, window,
                                       nullptr, GetModuleHandleW(nullptr), this);
            // The page and tab are overlapping siblings. Pages must be above
            // the tab in Z order so a tab/background paint cannot erase them.
            SetWindowPos(pages[i], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        tooltip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                                  CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, window, nullptr, nullptr,
                                  nullptr);
        SendMessageW(tooltip, TTM_SETMAXTIPWIDTH, 0, 460);
        label(-1, L"Monitor management", 16, 12, 145);
        add(-1, Kind::Combo, L"", 166, 12, 186, 28, L"outputs.enabled",
            {{L"Custom layout", L"1"}, {L"Game controlled", L"0"}}, 0,
            L"Custom layout assigns game outputs to your monitors. Game controlled uses the game's own windows.");
        add(-1, Kind::Button, L"Refresh displays", 366, 12, 120, 28, {}, {}, Refresh);
        add(-1, Kind::Button, L"Identify", 494, 12, 76, 28, {}, {}, Identify);
        for (int i = 0; i < 4; ++i) {
            std::wstring prefix = L"output." + std::wstring(role_names[i]) + L".";
            int y = 16;
            if (i == 0) {
                row_combo(i, L"Render resolution", L"resolution", y,
                          {{L"1280 x 720", L"1280x720"},
                           {L"1920 x 1080", L"1920x1080"},
                           {L"2560 x 1440", L"2560x1440"},
                           {L"3840 x 2160 (Game default)", L"3840x2160"}},
                          L"Main render size, independent of monitor size. Lower resolutions reduce GPU work.");
                y += 38;
                label(i, L"Refresh rate", 20, y);
                add(i, Kind::Edit, L"", 174, y, 90, 26, L"display.refresh", {}, 0,
                    L"Game default: 60 Hz. Controls game timing. Exclusive outputs have their own display refresh "
                    L"setting below; borderless outputs follow the desktop.");
                label(i, L"Hz", 274, y, 30);
                y += 38;
                row_combo(i, L"Animation timing", L"display.animationtiming", y,
                          {{L"Original timing (Game default)", L"0"},
                           {L"Correct animation speed", L"1"},
                           {L"Correct speed + smooth movement", L"2"}});
                y += 38;
                add(i, Kind::Check, L"Smooth note motion above 60 Hz", 174, y, 370, 26, L"display.notesmoothing", {}, 0,
                    L"Game default: off. Audio and hit judgment are unchanged.");
                y += 42;
            }
            add(i, Kind::Check, L"Enable output", 20, y, 170, 26, prefix + L"enabled");
            if (i == 1 || i == 2)
                add(i, Kind::Check, L"Render Live2D characters", 206, y, 338, 26, prefix + L"renderlive2d", {}, 0,
                    L"Save this preference even when the output is off. An off side already skips its character "
                    L"drawing.");
            y += 38;
            row_combo(i, L"Monitor", prefix + L"monitor", y, {});
            y += 38;
            row_combo(i, L"Presentation", prefix + L"mode", y,
                      {{L"Borderless window", L"borderless"}, {L"Exclusive fullscreen", L"exclusive"}},
                      L"Exclusive fullscreen claims only this monitor. Each enabled exclusive output needs a "
                      L"different monitor. Changes apply after restart.");
            y += 38;
            label(i, L"Display refresh", 20, y);
            add(i, Kind::Edit, L"", 174, y, 90, 26, prefix + L"refresh", {}, 0,
                L"Exclusive display refresh in Hz. 0 uses the current desktop refresh. The selected monitor must "
                L"support this rate at the output size. Game timing is configured separately.");
            label(i, L"Hz (0 = desktop)", 274, y, 260);
            y += 38;
            row_combo(i, L"Output size", prefix + L"placement", y,
                      {{L"Current monitor size", L"full"}, {L"Custom size", L"custom"}},
                      L"For exclusive fullscreen, custom size selects a supported display mode. For borderless, "
                      L"it sets the window size.");
            y += 38;
            label(i, L"Position", 20, y);
            label(i, L"X", 174, y, 20);
            add(i, Kind::Edit, L"", 198, y, 130, 26, prefix + L"x");
            label(i, L"Y", 354, y, 20);
            add(i, Kind::Edit, L"", 378, y, 166, 26, prefix + L"y");
            y += 38;
            label(i, L"Size", 20, y);
            label(i, L"W", 174, y, 20);
            add(i, Kind::Edit, L"", 198, y, 130, 26, prefix + L"width");
            label(i, L"H", 354, y, 20);
            add(i, Kind::Edit, L"", 378, y, 166, 26, prefix + L"height");
            y += 38;
            row_combo(i, L"Scaling", prefix + L"fit", y,
                      {{L"Keep aspect ratio", L"contain"}, {L"Stretch", L"stretch"}});
            page_height[i] = y + 52;
        }
        row_combo(4, L"Missing monitor", L"outputs.missingmonitor", 16,
                  {{L"Keep output off", L"disable"}, {L"Use primary monitor", L"primary"}});
        add(4, Kind::Check, L"Enable diagnostic logs and screenshots", 20, 66, 524, 26, L"display.diagnostics", {}, 0,
            L"Game default: off. Ctrl+Shift+F8 captures a game screenshot.");
        add(4, Kind::Button, L"Restore game rendering defaults", 20, 112, 280, 30, {}, {}, Restore,
            L"Restores rendering preferences only. Monitor assignments and output enablement are preserved. Save to "
            L"apply.");
        add(4, Kind::Group, L"Game-controlled windows", 12, 170, 544, 108, L"legacygroup");
        add(4, Kind::Check, L"Disable side Live2D characters", 28, 200, 510, 26, L"display.disablelive2d");
        add(4, Kind::Check, L"Disable side compositing and characters", 28, 236, 510, 26,
            L"display.disablesidecompositing");
        page_height[4] = 300;
        add(-1, Kind::Button, L"Open INI", 0, 0, 86, 30, {}, {}, OpenIni);
        add(-1, Kind::Button, L"Reload", 0, 0, 80, 30, {}, {}, Reload);
        add(-1, Kind::Button, L"Save As...", 0, 0, 90, 30, {}, {}, SaveAs);
        auto& save_button = add(-1, Kind::Button, L"Save", 0, 0, 86, 30, {}, {}, Save);
        SendMessageW(save_button.window, BM_SETSTYLE, BS_DEFPUSHBUTTON, TRUE);
        path_label = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_PATHELLIPSIS, 0, 0, 10, 10, window,
                                     nullptr, nullptr, nullptr);
        status = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 10, 10, window, nullptr,
                                 nullptr, nullptr);
        for (auto& c : controls)
            if (!c->tip.empty()) {
                TOOLINFOW info{};
                info.cbSize = sizeof(info);
                info.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
                info.hwnd = window;
                info.uId = reinterpret_cast<UINT_PTR>(c->window);
                info.lpszText = c->tip.data();
                SendMessageW(tooltip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
            }
        fonts();
        populate();
        layout();
        validate();
        // No polling, hashing, or monitor enumeration on each edit. Disk changes
        // are checked on activation and immediately before Save.
    }
    void fonts() {
        HFONT old = font;
        font = CreateFontW(-MulDiv(10, int(dpi), 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        for (auto& c : controls)
            SendMessageW(c->window, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        for (auto hwnd : {tabs, path_label, status})
            SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        if (old)
            DeleteObject(old);
    }
    std::wstring value(const Control& c) {
        if (c.field == L"resolution")
            return model.get(L"display.width") + L"x" + model.get(L"display.height");
        if (c.field.ends_with(L".placement")) {
            auto prefix = c.field.substr(0, c.field.size() - 9);
            long long w = -1, h = -1;
            number(model.get(prefix + L"width"), 0, 16384, w);
            number(model.get(prefix + L"height"), 0, 16384, h);
            return w == 0 && h == 0 ? L"full" : L"custom";
        }
        return model.get(c.field);
    }
    void fill(Control& c) {
        if (c.kind == Kind::Edit) {
            SetWindowTextW(c.window, value(c).c_str());
            return;
        }
        if (c.kind == Kind::Check) {
            auto raw = value(c);
            SendMessageW(c.window, BM_SETCHECK,
                         raw == L"1"   ? BST_CHECKED
                         : raw == L"0" ? BST_UNCHECKED
                                       : BST_INDETERMINATE,
                         0);
            return;
        }
        if (c.kind != Kind::Combo)
            return;
        if (c.field.ends_with(L".monitor")) {
            c.choices = {{L"Primary display (automatic)", L"primary"}};
            for (size_t i = 0; i < displays.size(); ++i) {
                const auto& m = displays[i];
                auto label = L"Display " + std::to_wstring(i + 1) + L" - " + m.name + L" (" +
                             std::to_wstring(m.bounds.right - m.bounds.left) + L" x " +
                             std::to_wstring(m.bounds.bottom - m.bounds.top) + L")";
                c.choices.push_back({label, m.selector()});
                // Existing DISPLAYn selections stay exact until explicitly changed.
                if (lower(value(c)) == lower(m.device) && m.selector() != m.device)
                    c.choices.push_back({label + L" [saved]", m.device});
            }
        }
        SendMessageW(c.window, WM_SETREDRAW, FALSE, 0);
        SendMessageW(c.window, CB_RESETCONTENT, 0, 0);
        int selected = -1;
        auto wanted = value(c);
        for (size_t i = 0; i < c.choices.size(); ++i) {
            SendMessageW(c.window, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(c.choices[i].label.c_str()));
            if (lower(c.choices[i].value) == lower(wanted))
                selected = int(i);
        }
        if (selected < 0) {
            std::wstring label =
                (c.field.ends_with(L".monitor") ? L"Saved / unavailable: " : L"Invalid saved value: ") +
                wanted.substr(0, 120);
            selected = int(SendMessageW(c.window, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str())));
        }
        SendMessageW(c.window, CB_SETCURSEL, selected, 0);
        SendMessageW(c.window, CB_SETDROPPEDWIDTH, px(480), 0);
        SendMessageW(c.window, WM_SETREDRAW, TRUE, 0);
        RedrawWindow(c.window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
    }
    void populate() {
        populating = true;
        for (auto& c : controls)
            if (c->kind == Kind::Check || c->kind == Kind::Edit || c->kind == Kind::Combo)
                fill(*c);
        populating = false;
        state();
        title();
    }
    void state() {
        bool custom = model.on(L"outputs.enabled");
        for (auto& c : controls) {
            bool enabled = true, visible = true;
            if (c->field.starts_with(L"output.")) {
                enabled = custom;
                auto prefix = c->field.substr(0, c->field.rfind(L'.') + 1);
                const bool exclusive = lower(model.get(prefix + L"mode")) == L"exclusive";
                if (c->field.ends_with(L".x") || c->field.ends_with(L".y"))
                    enabled = custom && !exclusive;
                if (c->field.ends_with(L".refresh"))
                    enabled = custom && exclusive;
                if (c->field.ends_with(L".width") || c->field.ends_with(L".height")) {
                    auto* placement = find(prefix + L"placement");
                    enabled = custom && placement && value(*placement) != L"full";
                }
            }
            if (c->field == L"outputs.missingmonitor")
                enabled = custom;
            if (c->field == L"legacygroup" || c->field == L"display.disablelive2d" ||
                c->field == L"display.disablesidecompositing")
                visible = !custom;
            EnableWindow(c->window, enabled);
            ShowWindow(c->window, visible ? SW_SHOW : SW_HIDE);
        }
    }
    void title() {
        auto caption = L"GITADORA Arena Fix - " + model.path.filename().wstring() + (model.dirty() ? L" *" : L"");
        SetWindowTextW(window, caption.c_str());
        SetWindowTextW(path_label, model.path.c_str());
    }
    void validate() {
        KillTimer(window, ValidateTimer);
        auto start = std::chrono::steady_clock::now();
        issues = model.validate(displays);
        ++validation_count;
        validation_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        std::wstring message;
        auto error = std::find_if(issues.begin(), issues.end(), [](const auto& i) { return i.error; });
        if (error != issues.end())
            message = error->message;
        else if (file_changed)
            message = L"The file changed on disk. Reload before saving.";
        else if (!model.encoding_warning.empty())
            message = model.encoding_warning;
        else if (!environment_overrides().empty())
            message = L"Environment overrides are active (Help > About for details).";
        else if (!issues.empty())
            message = issues.front().message;
        else if (!model.loaded.exists)
            message = L"New configuration. Save to create the file.";
        else if (model.on(L"outputs.enabled") &&
                 std::none_of(std::begin(role_names), std::end(role_names), [&](const auto* role) {
                     return model.on(L"output." + std::wstring(role) + L".enabled");
                 }))
            message = L"All outputs are off. Restart the game after saving.";
        else
            message = (model.dirty() ? L"Unsaved changes. " : L"") + std::wstring(L"Restart the game after saving.");
        SetWindowTextW(status, message.c_str());
        title();
    }
    void place(Control& c, int client_width, int client_height) {
        int x = c.x, y = c.y, w = c.width;
        if (c.page >= 0) {
            // Fixed, comfortably sized form rows; controls grow only to the
            // right. All dimensions are DIP, not ad hoc font measurements.
            int available = MulDiv(client_width, 96, int(dpi));
            if (c.x == 174 && c.width == 370)
                w = std::max(260, available - 194);
            if (c.x == 378)
                w = std::max(56, available - 398);
            if (c.kind == Kind::Group)
                w = std::max(420, available - 24);
            y -= scroll[c.page];
        } else if (c.id == Save || c.id == SaveAs || c.id == Reload || c.id == OpenIni) {
            int total = 86 + 8 + 90 + 8 + 80 + 8 + 86;
            int left = MulDiv(client_width, 96, int(dpi)) - total - 16;
            x = left + (c.id == OpenIni ? 0 : c.id == Reload ? 94 : c.id == SaveAs ? 182 : 280);
            y = MulDiv(client_height, 96, int(dpi)) - 44;
        }
        MoveWindow(c.window, px(x), px(y), px(w), px(c.kind == Kind::Combo ? 260 : c.height), TRUE);
    }
    void layout() {
        if (laying_out || !tabs)
            return;
        laying_out = true;
        ++layout_count;
        RECT client{};
        GetClientRect(window, &client);
        int width = client.right, height = client.bottom;
        MoveWindow(tabs, px(12), px(54), std::max(1, width - px(24)), std::max(1, height - px(150)), TRUE);
        RECT inner{};
        GetClientRect(tabs, &inner);
        TabCtrl_AdjustRect(tabs, FALSE, &inner);
        MapWindowPoints(tabs, window, reinterpret_cast<POINT*>(&inner), 2);
        page_view_height = MulDiv(inner.bottom - inner.top, 96, int(dpi));
        for (int i = 0; i < 5; ++i) {
            scroll[i] = std::clamp(scroll[i], 0, std::max(0, page_height[i] - page_view_height));
            MoveWindow(pages[i], inner.left, inner.top, inner.right - inner.left, inner.bottom - inner.top, TRUE);
            SCROLLINFO si{sizeof(si),
                          SIF_RANGE | SIF_PAGE | SIF_POS,
                          0,
                          page_height[i] - 1,
                          UINT(std::max(1, page_view_height)),
                          scroll[i],
                          0};
            SetScrollInfo(pages[i], SB_VERT, &si, TRUE);
            ShowWindow(pages[i], i == page ? SW_SHOW : SW_HIDE);
        }
        for (auto& c : controls) {
            // Group boxes decorate their sibling controls. Put them behind
            // those controls after all siblings have been created.
            if (c->kind == Kind::Group)
                SetWindowPos(c->window, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            RECT r{};
            GetClientRect(c->page >= 0 ? pages[c->page] : window, &r);
            place(*c, r.right, c->page >= 0 ? r.bottom : height);
        }
        MoveWindow(path_label, px(16), height - px(86), std::max(1, width - px(32)), px(20), TRUE);
        MoveWindow(status, px(16), height - px(64), std::max(1, width - px(32)), px(20), TRUE);
        laying_out = false;
    }
    void scroll_page(HWND hwnd, int delta, bool absolute = false) {
        int p = 0;
        for (; p < 5 && pages[p] != hwnd; ++p) {
        }
        if (p == 5)
            return;
        int next = std::clamp(absolute ? delta : scroll[p] + delta, 0, std::max(0, page_height[p] - page_view_height));
        if (next == scroll[p])
            return;
        scroll[p] = next;
        RECT r{};
        GetClientRect(hwnd, &r);
        // No model validation or sibling-page layout during scrolling.
        for (auto& c : controls)
            if (c->page == p)
                place(*c, r.right, r.bottom);
        SetScrollPos(hwnd, SB_VERT, next, TRUE);
        InvalidateRect(hwnd, nullptr, TRUE);
    }
    void select_page(int p) {
        page = p;
        TabCtrl_SetCurSel(tabs, p);
        layout();
    }
    void reveal(HWND hwnd) {
        for (auto& c : controls)
            if (c->window == hwnd && c->page == page && !laying_out) {
                int top = c->y, bottom = top + c->height;
                if (top < scroll[page])
                    scroll_page(pages[page], std::max(0, top - 8), true);
                else if (bottom > scroll[page] + page_view_height)
                    scroll_page(pages[page], bottom - page_view_height + 8, true);
                break;
            }
    }
    void focus_issue(const Issue& issue) {
        auto* control =
            find(issue.field == L"display.width" || issue.field == L"display.height" ? L"resolution" : issue.field);
        if (!control)
            return;
        if (control->page >= 0) {
            select_page(control->page);
            scroll_page(pages[page], std::max(0, control->y - 16), true);
        }
        SetFocus(control->window);
    }
    bool discard_changes() {
        if (!model.dirty())
            return true;
        int answer = MessageBoxW(window, L"Save your changes before continuing?", L"Unsaved changes",
                                 MB_YESNOCANCEL | MB_ICONQUESTION);
        if (answer == IDCANCEL)
            return false;
        return answer == IDNO || save(false);
    }
    bool save(bool as) {
        validate();
        auto error = std::find_if(issues.begin(), issues.end(), [](const auto& i) { return i.error; });
        if (error != issues.end()) {
            focus_issue(*error);
            if (!test)
                MessageBoxW(window, error->message.c_str(), L"Check settings", MB_OK | MB_ICONWARNING);
            return false;
        }
        Path destination = model.path;
        Snapshot expected = model.loaded;
        if (as) {
            wchar_t buffer[32768]{};
            wcsncpy_s(buffer, model.path.c_str(), _TRUNCATE);
            OPENFILENAMEW dialog{sizeof(dialog)};
            dialog.hwndOwner = window;
            dialog.lpstrFile = buffer;
            dialog.nMaxFile = DWORD(std::size(buffer));
            dialog.lpstrFilter = L"INI configuration\0*.ini\0All files\0*.*\0";
            dialog.lpstrDefExt = L"ini";
            dialog.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_OVERWRITEPROMPT;
            if (!GetSaveFileNameW(&dialog))
                return false;
            destination = buffer;
            expected = destination == model.path ? model.loaded : read_file(destination);
        }
        try {
            model.save(destination, expected);
            file_changed = false;
            populate();
            validate();
            return true;
        } catch (const std::exception& error) {
            if (!test)
                MessageBoxW(window, error_text(error).c_str(), L"Could not save", MB_OK | MB_ICONERROR);
            else
                throw;
            return false;
        }
    }
    void edit(Control& c, int notification) {
        if (populating)
            return;
        if (c.kind == Kind::Edit && notification == EN_CHANGE) {
            model.set(c.field, window_text(c.window));
            title();
            SetTimer(window, ValidateTimer, 180, nullptr);
            return;
        }
        if (c.kind == Kind::Check && notification == BN_CLICKED) {
            model.set(c.field, model.on(c.field) ? L"0" : L"1");
            fill(c);
            state();
            validate();
            return;
        }
        if (c.kind != Kind::Combo || notification != CBN_SELCHANGE)
            return;
        int index = int(SendMessageW(c.window, CB_GETCURSEL, 0, 0));
        if (index < 0 || size_t(index) >= c.choices.size())
            return; // Invalid/unavailable sentinel is inert.
        auto selected = c.choices[index].value;
        if (c.field == L"resolution") {
            auto split = selected.find(L'x');
            model.set(L"display.width", selected.substr(0, split));
            model.set(L"display.height", selected.substr(split + 1));
        } else if (c.field.ends_with(L".placement")) {
            auto prefix = c.field.substr(0, c.field.size() - 9);
            auto* monitor = match_monitor(displays, model.get(prefix + L"monitor"));
            model.set(prefix + L"width",
                      selected == L"full"
                          ? L"0"
                          : std::to_wstring(monitor ? monitor->bounds.right - monitor->bounds.left : 1920));
            model.set(prefix + L"height",
                      selected == L"full"
                          ? L"0"
                          : std::to_wstring(monitor ? monitor->bounds.bottom - monitor->bounds.top : 1080));
            populating = true;
            fill(*find(prefix + L"width"));
            fill(*find(prefix + L"height"));
            populating = false;
        } else if (c.field.ends_with(L".mode")) {
            model.set(c.field, selected);
            if (selected == L"exclusive") {
                auto prefix = c.field.substr(0, c.field.rfind(L'.') + 1);
                model.set(prefix + L"x", L"0");
                model.set(prefix + L"y", L"0");
                // Switching from a window rectangle to fullscreen starts with
                // the monitor's supported current size, not a tiny rectangle.
                model.set(prefix + L"width", L"0");
                model.set(prefix + L"height", L"0");
                populating = true;
                for (auto key : {L"x", L"y", L"width", L"height", L"placement"})
                    fill(*find(prefix + key));
                populating = false;
            }
        } else
            model.set(c.field, selected);
        state();
        validate(); // No layout or full population for normal changes.
    }
    void command(int id, int notification) {
        if (auto* c = by_id(id); c && c->kind != Kind::Button) {
            edit(*c, notification);
            return;
        }
        switch (id) {
        case Save:
            save(false);
            break;
        case SaveAs:
            save(true);
            break;
        case Reload:
            if (test || discard_changes()) {
                model = Model::open(model.path);
                file_changed = false;
                populate();
                validate();
            }
            break;
        case Restore:
            model.restore_rendering();
            populate();
            validate();
            break;
        case Refresh:
            displays = monitors();
            populating = true;
            for (auto& c : controls)
                if (c->field.ends_with(L".monitor"))
                    fill(*c);
            populating = false;
            validate();
            break;
        case Identify:
            identify();
            break;
        case OpenIni:
            if (model.loaded.exists)
                ShellExecuteW(window, L"open", L"notepad.exe", (L"\"" + model.path.wstring() + L"\"").c_str(), nullptr,
                              SW_SHOWNORMAL);
            else
                MessageBoxW(window, L"Save the new configuration first.", L"Open INI", MB_OK);
            break;
        case Exit:
            SendMessageW(window, WM_CLOSE, 0, 0);
            break;
        case About: {
            std::wstring text = L"GITADORA Arena Fix configuration editor\nNative C++ / Win32\n\nChanges apply after "
                                L"restarting the game.";
            for (const auto& item : environment_overrides())
                text += L"\n" + item;
            MessageBoxW(window, text.c_str(), L"About", MB_OK);
            break;
        }
        }
    }
    void close_overlays() {
        KillTimer(window, IdentifyTimer);
        for (auto overlay : overlays)
            DestroyWindow(overlay);
        overlays.clear();
    }
    void identify() {
        close_overlays();
        for (size_t i = 0; i < displays.size(); ++i) {
            const auto& m = displays[i];
            std::wstring title =
                L"Display " + std::to_wstring(i + 1) + (m.primary ? L" (primary)" : L"") + L"\n" + m.device;
            HWND overlay =
                CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
                                L"GdConfigIdentify", title.c_str(), WS_POPUP, m.bounds.left + 32, m.bounds.top + 32,
                                px(280), px(100), window, nullptr, GetModuleHandleW(nullptr), this);
            overlays.push_back(overlay);
            ShowWindow(overlay, SW_SHOWNOACTIVATE);
        }
        SetTimer(window, IdentifyTimer, 3000, nullptr);
    }
    void screenshot(const Path& file) {
        RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
        RECT r{};
        GetWindowRect(window, &r);
        HDC screen = GetDC(window), memory = CreateCompatibleDC(screen);
        HBITMAP bitmap = CreateCompatibleBitmap(screen, r.right - r.left, r.bottom - r.top);
        auto old = SelectObject(memory, bitmap);
        PrintWindow(window, memory, 0);
        SelectObject(memory, old);
        {
            Gdiplus::Bitmap image(bitmap, nullptr);
            CLSID png{0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
            require(image.Save(file.c_str(), &png, nullptr) == Gdiplus::Ok, "Could not save screenshot.");
        }
        DeleteObject(bitmap);
        DeleteDC(memory);
        ReleaseDC(window, screen);
    }
    void test_ui();
};
LRESULT CALLBACK control_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
    if (message == WM_SETFOCUS)
        reinterpret_cast<App*>(data)->reveal(hwnd);
    if (message == WM_NCDESTROY)
        RemoveWindowSubclass(hwnd, control_proc, id);
    return DefSubclassProc(hwnd, message, wp, lp);
}
LRESULT CALLBACK page_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        app = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    if (!app)
        return DefWindowProcW(hwnd, message, wp, lp);
    if (message == WM_COMMAND)
        return SendMessageW(app->window, message, wp, lp);
    if (message == WM_MOUSEWHEEL) {
        app->scroll_page(hwnd, -GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA * 50);
        return 0;
    }
    if (message == WM_VSCROLL) {
        SCROLLINFO si{sizeof(si), SIF_ALL};
        GetScrollInfo(hwnd, SB_VERT, &si);
        int next = si.nPos;
        switch (LOWORD(wp)) {
        case SB_LINEUP:
            next -= 28;
            break;
        case SB_LINEDOWN:
            next += 28;
            break;
        case SB_PAGEUP:
            next -= int(si.nPage);
            break;
        case SB_PAGEDOWN:
            next += int(si.nPage);
            break;
        case SB_THUMBTRACK:
            next = si.nTrackPos;
            break;
        case SB_TOP:
            next = 0;
            break;
        case SB_BOTTOM:
            next = si.nMax;
            break;
        }
        app->scroll_page(hwnd, next, true);
        return 0;
    }
    if (message == WM_CTLCOLORSTATIC || message == WM_CTLCOLORBTN) {
        SetBkMode(reinterpret_cast<HDC>(wp), TRANSPARENT);
        return reinterpret_cast<LRESULT>(app->background);
    }
    return DefWindowProcW(hwnd, message, wp, lp);
}
LRESULT CALLBACK identify_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        app = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    if (message == WM_NCHITTEST)
        return HTTRANSPARENT;
    if (message == WM_MOUSEACTIVATE)
        return MA_NOACTIVATE;
    if (message == WM_PAINT && app) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        RECT r{};
        GetClientRect(hwnd, &r);
        FillRect(dc, &r, reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        SetTextColor(dc, RGB(255, 255, 255));
        SetBkMode(dc, TRANSPARENT);
        auto old = SelectObject(dc, app->font);
        r.left += app->px(16);
        r.top += app->px(20);
        auto text = window_text(hwnd);
        DrawTextW(dc, text.c_str(), -1, &r, DT_LEFT | DT_WORDBREAK);
        SelectObject(dc, old);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wp, lp);
}
LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        app = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        app->window = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    if (!app)
        return DefWindowProcW(hwnd, message, wp, lp);
    try {
        switch (message) {
        case DM_GETDEFID:
            return MAKELRESULT(Save, DC_HASDEFID);
        case WM_CREATE:
            app->create();
            return 0;
        case WM_SIZE:
            app->layout();
            return 0;
        case WM_GETMINMAXINFO: {
            auto* info = reinterpret_cast<MINMAXINFO*>(lp);
            info->ptMinTrackSize = {app->px(620), app->px(430)};
            return 0;
        }
        case WM_DPICHANGED: {
            app->dpi = HIWORD(wp);
            app->fonts();
            auto* r = reinterpret_cast<RECT*>(lp);
            SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            app->layout();
            return 0;
        }
        case WM_COMMAND:
            app->command(LOWORD(wp), HIWORD(wp));
            return 0;
        case WM_NOTIFY:
            if (reinterpret_cast<NMHDR*>(lp)->hwndFrom == app->tabs &&
                reinterpret_cast<NMHDR*>(lp)->code == TCN_SELCHANGE)
                app->select_page(TabCtrl_GetCurSel(app->tabs));
            return 0;
        case WM_TIMER:
            if (wp == ValidateTimer)
                app->validate();
            if (wp == IdentifyTimer)
                app->close_overlays();
            if (wp == ExternalTimer) {
                KillTimer(hwnd, ExternalTimer);
                if (!app->external_check) {
                    app->external_check = true;
                    try {
                        app->file_changed = !(read_file(app->model.path) == app->model.loaded);
                    } catch (...) {
                        app->file_changed = true;
                    }
                    app->external_check = false;
                    app->validate();
                }
            }
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wp) != WA_INACTIVE)
                SetTimer(hwnd, ExternalTimer, 250, nullptr);
            return 0;
        case WM_CLOSE:
            if (app->test || app->discard_changes())
                DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            app->close_overlays();
            PostQuitMessage(0);
            return 0;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
            SetBkMode(reinterpret_cast<HDC>(wp), TRANSPARENT);
            return reinterpret_cast<LRESULT>(app->background);
        case RunUiTest:
            app->test_ui();
            return 0;
        }
    } catch (const std::exception& error) {
        if (app->test) {
            std::ofstream(app->test_directory / "FAILED.txt") << error.what() << "\n";
            PostQuitMessage(1);
        } else
            MessageBoxW(hwnd, error_text(error).c_str(), L"Configuration editor", MB_OK | MB_ICONERROR);
    }
    return DefWindowProcW(hwnd, message, wp, lp);
}
void App::test_ui() {
    auto choose = [&](const std::wstring& field, const std::wstring& wanted) {
        auto* c = find(field);
        require(c != nullptr, "Missing combo");
        auto it = std::find_if(c->choices.begin(), c->choices.end(), [&](const auto& v) { return v.value == wanted; });
        require(it != c->choices.end(), "Missing combo choice");
        SendMessageW(c->window, CB_SETCURSEL, it - c->choices.begin(), 0);
        SendMessageW(window, WM_COMMAND, MAKEWPARAM(c->id, CBN_SELCHANGE), reinterpret_cast<LPARAM>(c->window));
    };
    auto click = [&](const std::wstring& field) {
        auto* c = find(field);
        require(c && IsWindowEnabled(c->window), "Checkbox unavailable");
        SendMessageW(window, WM_COMMAND, MAKEWPARAM(c->id, BN_CLICKED), reinterpret_cast<LPARAM>(c->window));
    };
    require(model.get(L"display.width") == L"3840" && model.on(L"outputs.enabled"), "Fresh defaults");
    require(!model.loaded.exists && !model.dirty(), "New file state");
    auto initial_layouts = layout_count;
    auto* refresh = find(L"display.refresh");
    auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 200; ++i)
        SetWindowTextW(refresh->window, (i % 2) ? L"144" : L"120");
    auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    require(layout_count == initial_layouts, "Typing triggered layout");
    require(model.get(L"display.refresh") == L"144", "Typing model update");
    require(ms < 2000, "Editing is unexpectedly slow");
    choose(L"resolution", L"1920x1080");
    choose(L"display.animationtiming", L"2");
    click(L"display.notesmoothing");
    for (auto role : {L"left", L"right"}) {
        auto prefix = L"output." + std::wstring(role) + L".";
        require(!model.on(prefix + L"enabled"), "Side unexpectedly enabled");
        click(prefix + L"renderlive2d");
        require(!model.on(prefix + L"enabled"), "Character switch enabled side");
    }
    require(save(false), "Save failed");
    require(GetPrivateProfileIntW(L"output.left", L"RenderLive2D", 9, model.path.c_str()) == 0, "Side Win32 readback");
    command(Reload, 0);
    click(L"output.left.renderlive2d");
    click(L"output.left.renderlive2d");
    choose(L"outputs.enabled", L"0");
    require(!IsWindowEnabled(find(L"output.left.renderlive2d")->window), "Game controlled side should be inactive");
    require(IsWindowEnabled(refresh->window), "Main refresh disabled in game controlled mode");
    choose(L"outputs.enabled", L"1");
    require(!model.on(L"output.left.renderlive2d"), "Mode change reset preference");
    click(L"output.left.enabled");
    require(!model.on(L"output.left.renderlive2d"), "Enabling reset preference");
    click(L"output.left.enabled");
    command(Restore, 0);
    require(model.get(L"display.width") == L"3840" && model.get(L"display.refresh") == L"60", "Restore defaults");
    require(!model.on(L"output.left.enabled"), "Restore changed output layout");
    SetWindowTextW(refresh->window, L"bad");
    require(!save(false), "Invalid refresh accepted");
    require(page == 0, "Invalid value did not navigate to Main");
    SetWindowTextW(refresh->window, L"60");
    require(save(false), "Restored save failed");
    // A disk edit must refuse overwrite and leave its bytes intact.
    {
        std::ofstream file(model.path, std::ios::binary | std::ios::app);
        file << "\r\n; external edit\r\n";
    }
    auto external = read_file(model.path);
    model.set(L"display.refresh", L"120");
    bool conflict = false;
    try {
        save(false);
    } catch (...) {
        conflict = true;
    }
    require(conflict && read_file(model.path) == external, "External change lost");
    command(Reload, 0);
    for (int p = 0; p < 5; ++p) {
        select_page(p);
        screenshot(test_directory / (L"native-" + std::to_wstring(p) + L".png"));
    }
    choose(L"outputs.enabled", L"0");
    select_page(4);
    screenshot(test_directory / L"native-game-controlled.png");
    choose(L"outputs.enabled", L"1");
    select_page(0);
    SetWindowPos(window, nullptr, 0, 0, px(640), px(460), SWP_NOMOVE | SWP_NOZORDER);
    scroll_page(pages[0], 200, true);
    screenshot(test_directory / L"native-small.png");
    for (auto& c : controls) {
        if (c->page < 0 || c->kind == Kind::Label || c->kind == Kind::Group)
            continue;
        RECT r{}, parent{};
        GetWindowRect(c->window, &r);
        GetClientRect(pages[c->page], &parent);
        MapWindowPoints(nullptr, pages[c->page], reinterpret_cast<POINT*>(&r), 2);
        require(r.left >= 0 && r.right <= parent.right, "Control outside page width");
    }
    identify();
    require(overlays.size() == displays.size(), "Identify inventory mismatch");
    close_overlays();
    require(overlays.empty(), "Identify cleanup");
    SetFocus(find(L"output.main.fit")->window);
    SetFocus(refresh->window);
    require(scroll[0] <= refresh->y && scroll[0] + page_view_height >= refresh->y + refresh->height,
            "Keyboard focus is outside scroll viewport");
    std::ofstream report(test_directory / "ui-results.txt");
    report << "PASS: native controls, defaults, edit/save/Win32 readback/reload, side-off preferences,\n"
              "mode roundtrip, restore, validation navigation, external conflict, tabs, narrow layout, Identify.\n"
           << "200 edit notifications: " << ms << " ms; per edit: " << ms / 200 << " ms\n"
           << "Typing-triggered layout passes: 0\nValidation calls: " << validation_count
           << "; total validation time: " << validation_ms << " ms\n"
           << "Actual window DPI: " << dpi << "\n";
    report.close();
    DestroyWindow(window);
}
} // namespace
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    INITCOMMONCONTROLSEX common{sizeof(common), ICC_TAB_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&common);
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR gdiplus{};
    Gdiplus::GdiplusStartup(&gdiplus, &input, nullptr);
    int result = 1;
    try {
        wchar_t exe[32768]{};
        GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe)));
        Path path = Path(exe).parent_path() / L"gd-arena-fix.ini", test_directory;
        int argc = 0;
        auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        for (int i = 1; i < argc; ++i) {
            std::wstring arg = argv[i];
            if ((arg == L"--config" || arg == L"-ConfigPath") && i + 1 < argc)
                path = argv[++i];
            else if (arg == L"--test-ui" && i + 1 < argc) {
                test_directory = std::filesystem::absolute(argv[++i]);
                std::filesystem::create_directories(test_directory);
                path = test_directory / (L"ui-" + std::to_wstring(GetCurrentProcessId()) + L".ini");
            } else {
                LocalFree(argv);
                throw std::runtime_error("Usage: gd-arena-config.exe [--config path.ini]");
            }
        }
        LocalFree(argv);
        App app(path);
        app.test = !test_directory.empty();
        app.test_directory = test_directory;
        WNDCLASSEXW cls{sizeof(cls)};
        cls.hInstance = instance;
        cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        cls.hIcon = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(101), IMAGE_ICON,
                                                  GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_SHARED));
        cls.hIconSm =
            static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                          GetSystemMetrics(SM_CYSMICON), LR_SHARED));
        cls.hbrBackground = app.background;
        cls.lpszClassName = L"GdConfigNative";
        cls.lpfnWndProc = window_proc;
        RegisterClassExW(&cls);
        cls.lpszClassName = L"GdConfigPage";
        cls.lpfnWndProc = page_proc;
        RegisterClassExW(&cls);
        cls.lpszClassName = L"GdConfigIdentify";
        cls.lpfnWndProc = identify_proc;
        RegisterClassExW(&cls);
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        auto dpi = GetDpiForSystem();
        int w = std::min(MulDiv(760, dpi, 96), int(work.right - work.left - 32));
        int h = std::min(MulDiv(720, dpi, 96), int(work.bottom - work.top - 32));
        HWND window = CreateWindowExW(WS_EX_CONTROLPARENT, L"GdConfigNative", L"GITADORA Arena Fix",
                                      WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, work.left + 16, work.top + 16, w, h,
                                      nullptr, nullptr, instance, &app);
        require(window != nullptr, "Could not create the configuration window.");
        ShowWindow(window, show);
        UpdateWindow(window);
        if (app.test)
            PostMessageW(window, RunUiTest, 0, 0);
        ACCEL accelerator{FVIRTKEY | FCONTROL, 'S', Save};
        HACCEL shortcuts = CreateAcceleratorTableW(&accelerator, 1);
        MSG message{};
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE) {
                app.close_overlays();
                continue;
            }
            if (!TranslateAcceleratorW(window, shortcuts, &message) && !IsDialogMessageW(window, &message)) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        }
        DestroyAcceleratorTable(shortcuts);
        result = int(message.wParam);
        if (IsWindow(window))
            DestroyWindow(window);
    } catch (const std::exception& error) {
        MessageBoxW(nullptr, error_text(error).c_str(), L"Configuration editor", MB_OK | MB_ICONERROR);
    }
    Gdiplus::GdiplusShutdown(gdiplus);
    return result;
}
