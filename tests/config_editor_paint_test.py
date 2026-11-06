"""Interactive Windows paint regression: capture actual screen pixels, not PrintWindow.

Usage: python tests/config_editor_paint_test.py path/to/gd-arena-config.exe artifact-dir
Requires Pillow and an unlocked, unobscured desktop. Never moves the mouse.
"""
import ctypes as C
from ctypes import wintypes as W
from pathlib import Path
import json
import subprocess
import sys
import time
from PIL import ImageGrab, ImageChops

u = C.WinDLL("user32", use_last_error=True)
CALLBACK = C.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)
def api(name, result, *args):
    f = getattr(u, name)
    f.restype, f.argtypes = result, args
    return f

api("SetProcessDpiAwarenessContext", W.BOOL, W.HANDLE)(W.HANDLE(-4))
enum = api("EnumWindows", W.BOOL, CALLBACK, W.LPARAM)
children = api("EnumChildWindows", W.BOOL, W.HWND, CALLBACK, W.LPARAM)
pid_of = api("GetWindowThreadProcessId", W.DWORD, W.HWND, C.POINTER(W.DWORD))
visible = api("IsWindowVisible", W.BOOL, W.HWND)
enabled = api("IsWindowEnabled", W.BOOL, W.HWND)
rect_of = api("GetWindowRect", W.BOOL, W.HWND, C.POINTER(W.RECT))
get_text = api("GetWindowTextW", C.c_int, W.HWND, W.LPWSTR, C.c_int)
get_class = api("GetClassNameW", C.c_int, W.HWND, W.LPWSTR, C.c_int)
get_id = api("GetDlgCtrlID", C.c_int, W.HWND)
get_style = api("GetWindowLongW", W.LONG, W.HWND, C.c_int)
parent_of = api("GetParent", W.HWND, W.HWND)
menu_of = api("GetMenu", W.HMENU, W.HWND)
menu_rect = api("GetMenuItemRect", W.BOOL, W.HWND, W.HMENU, W.UINT, C.POINTER(W.RECT))
show = api("ShowWindow", W.BOOL, W.HWND, C.c_int)
position = api("SetWindowPos", W.BOOL, W.HWND, W.HWND, C.c_int, C.c_int, C.c_int, C.c_int, W.UINT)
at_point = api("WindowFromPoint", W.HWND, W.POINT)
ancestor = api("GetAncestor", W.HWND, W.HWND, W.UINT)
send = api("SendMessageW", C.c_ssize_t, W.HWND, W.UINT, W.WPARAM, W.LPARAM)
post = api("PostMessageW", W.BOOL, W.HWND, W.UINT, W.WPARAM, W.LPARAM)
redraw = api("RedrawWindow", W.BOOL, W.HWND, C.c_void_p, C.c_void_p, W.UINT)

def text(hwnd, cls=False):
    buffer = C.create_unicode_buffer(1024)
    (get_class if cls else get_text)(hwnd, buffer, len(buffer))
    return buffer.value

def rect(hwnd):
    r = W.RECT()
    assert rect_of(hwnd, C.byref(r))
    return r.left, r.top, r.right, r.bottom

exe, artifacts = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
artifacts.mkdir(parents=True, exist_ok=True)
config = artifacts / f"untouched-{time.time_ns()}.ini"
process = subprocess.Popen([str(exe), "--config", str(config)])
hwnd = None
try:
    found = []
    @CALLBACK
    def find(window, _):
        pid = W.DWORD()
        pid_of(window, C.byref(pid))
        if pid.value == process.pid and text(window, True) == "GdConfigNative" and visible(window):
            found.append(window)
        return True
    deadline = time.monotonic() + 10
    while not found and time.monotonic() < deadline:
        enum(find, 0)
        time.sleep(0.05)
    assert found, "Editor did not open"
    hwnd = found[0]
    # Keep only this short-lived test window unobscured. Do not activate it,
    # move the pointer, or force any control to paint before the first capture.
    position(hwnd, W.HWND(-1), 0, 0, 0, 0, 0x1 | 0x2 | 0x10)
    time.sleep(0.8)  # Let normal queued paints run, with no forced redraw or hover.
    controls = []
    @CALLBACK
    def collect(window, _):
        controls.append(dict(hwnd=window, id=get_id(window), cls=text(window, True),
                             text=text(window), visible=bool(visible(window)),
                             rect=rect(window), style=hex(get_style(window, -16) & 0xffffffff)))
        return True
    children(hwnd, collect, 0)
    (artifacts / "controls.json").write_text(json.dumps(controls, indent=2), encoding="utf-8")
    bounds = rect(hwnd)
    failures, checks = [], []
    def capture(name):
        center = W.POINT((bounds[0] + bounds[2]) // 2, (bounds[1] + bounds[3]) // 2)
        assert ancestor(at_point(center), 2) == hwnd, "Test window obscured: cannot assess screen pixels"
        image = ImageGrab.grab(bbox=bounds, all_screens=True)
        image.save(artifacts / f"{name}.png")
        return image
    def ink(image, region, description, threshold=100):
        x, y, right, bottom = region
        crop = image.crop((x - bounds[0] + 2, y - bounds[1] + 2,
                           right - bounds[0] - 2, bottom - bounds[1] - 2))
        count = sum(crop.convert("L").histogram()[:threshold])
        checks.append(f"{description}: {count} dark pixels")
        if count < 12:
            failures.append(f"{description} is blank")
    def check_controls(image, stage):
        for c in controls:
            if visible(c["hwnd"]) and c["cls"] in ("ComboBox", "Button"):
                region = rect(c["hwnd"])
                ancestor_window = parent_of(c["hwnd"])
                clipped = False
                while ancestor_window:
                    ax, ay, ar, ab = rect(ancestor_window)
                    if region[0] < ax or region[1] < ay or region[2] > ar or region[3] > ab:
                        clipped = True
                        break
                    if ancestor_window == hwnd:
                        break
                    ancestor_window = parent_of(ancestor_window)
                # IsWindowVisible includes controls clipped below a scrollable
                # page. Those are checked after scrolling them into view below.
                if clipped:
                    continue
                ink(image, region, f"{stage}: {c['cls']} {c['id']} {c['text']}",
                    100 if enabled(c["hwnd"]) else 180)
        for i in range(2):
            r = W.RECT()
            assert menu_rect(hwnd, menu_of(hwnd), i, C.byref(r))
            ink(image, (r.left, r.top, r.right, r.bottom), f"{stage}: menu {i}")
    initial = capture("first-launch")
    check_controls(initial, "launch without hover")
    def choices(control):
        result = []
        for index in range(send(control, 0x146, 0, 0)):  # CB_GETCOUNT
            buffer = C.create_unicode_buffer(1024)
            send(control, 0x148, index, C.cast(buffer, C.c_void_p).value)  # CB_GETLBTEXT
            result.append(buffer.value)
        return result
    presentation = next(c for c in controls if c["cls"] == "ComboBox" and visible(c["hwnd"])
                        and "Exclusive fullscreen" in choices(c["hwnd"]))
    original_presentation = send(presentation["hwnd"], 0x147, 0, 0)  # CB_GETCURSEL
    assert original_presentation == 1, "New configurations must default to exclusive fullscreen"
    send(presentation["hwnd"], 0x14E, 0, 0)
    send(hwnd, 0x111, presentation["id"] | (1 << 16), presentation["hwnd"])
    time.sleep(0.2)
    edit_states = {c["hwnd"]: bool(enabled(c["hwnd"])) for c in controls
                   if c["cls"] == "Edit" and visible(c["hwnd"])}
    send(presentation["hwnd"], 0x14E, 1, 0)
    send(hwnd, 0x111, presentation["id"] | (1 << 16), presentation["hwnd"])
    time.sleep(0.2)
    assert sum(not was and bool(enabled(control)) for control, was in edit_states.items()) == 1, \
        "Exclusive mode must enable display refresh"
    assert sum(was and not enabled(control) for control, was in edit_states.items()) == 2, \
        "Exclusive mode must disable X and Y"
    check_controls(capture("exclusive-mode"), "exclusive mode")
    send(presentation["hwnd"], 0x14E, original_presentation, 0)
    send(hwnd, 0x111, presentation["id"] | (1 << 16), presentation["hwnd"])
    time.sleep(0.2)
    # Compare the naturally painted interface against a complete repaint.
    redraw(hwnd, None, None, 0x1 | 0x4 | 0x80 | 0x100 | 0x400)
    time.sleep(0.25)
    complete = capture("complete-repaint")
    ImageChops.difference(initial, complete).save(artifacts / "launch-difference.png")
    tabs = next(c["hwnd"] for c in controls if c["cls"] == "SysTabControl32")
    # A tab strip repaint must not erase its overlaid page.
    redraw(tabs, None, None, 0x1 | 0x4 | 0x100 | 0x40)
    time.sleep(0.25)
    tab_paint = capture("tab-repaint")
    check_controls(tab_paint, "tab background repaint")
    ImageChops.difference(complete, tab_paint).save(artifacts / "tab-difference.png")
    # The whole page must remain intact even if only its tab background repaints.
    page = next(c for c in controls if c["cls"] == "GdConfigPage" and visible(c["hwnd"]))
    x, y, right, bottom = rect(page["hwnd"])
    region = (x - bounds[0], y - bounds[1], right - bounds[0], bottom - bounds[1])
    # Compare ink, not theme shading: the user's mouse may independently move
    # over a control while this script runs, changing its hover border/color.
    before_ink = complete.crop(region).convert("L").point(lambda p: 255 if p < 100 else 0)
    after_ink = tab_paint.crop(region).convert("L").point(lambda p: 255 if p < 100 else 0)
    changed = ImageChops.difference(before_ink, after_ink).histogram()[255]
    checks.append(f"Tab repaint changed {changed} page ink pixels")
    if changed > 100:
        failures.append("Tab repaint erased or altered its settings page")

    # Exercise real tab notifications through keyboard messages, without hover.
    for expected in range(1, 5):
        send(tabs, 0x100, 0x27, 0)  # WM_KEYDOWN / VK_RIGHT
        send(tabs, 0x101, 0x27, 0)
        time.sleep(0.15)
        assert send(tabs, 0x130B, 0, 0) == expected, "Tab keyboard navigation failed"
        check_controls(capture(f"tab-{expected}"), f"tab {expected}")
    mode = next(c for c in controls if c["cls"] == "ComboBox" and parent_of(c["hwnd"]) == hwnd)
    send(mode["hwnd"], 0x14E, 1, 0)  # CB_SETCURSEL: Game controlled.
    send(hwnd, 0x111, mode["id"] | (1 << 16), mode["hwnd"])
    time.sleep(0.2)
    check_controls(capture("game-controlled"), "game controlled")
    group = next(c for c in controls if c["cls"] == "Button" and c["text"] == "Game-controlled windows")
    redraw(group["hwnd"], None, None, 0x1 | 0x4 | 0x100)
    time.sleep(0.15)
    check_controls(capture("group-repaint"), "group background repaint")
    send(mode["hwnd"], 0x14E, 0, 0)
    send(hwnd, 0x111, mode["id"] | (1 << 16), mode["hwnd"])
    for _ in range(4):
        send(tabs, 0x100, 0x25, 0)
        send(tabs, 0x101, 0x25, 0)
    time.sleep(0.15)
    show(hwnd, 6)  # Minimize / restore to exercise re-exposure.
    time.sleep(0.15)
    show(hwnd, 9)
    time.sleep(0.3)
    check_controls(capture("restored"), "restored")
    position(hwnd, None, 0, 0, bounds[2] - bounds[0] - 80, bounds[3] - bounds[1] - 80, 0x2 | 0x4 | 0x10)
    time.sleep(0.25)
    bounds = rect(hwnd)
    check_controls(capture("resized"), "resized")
    send(page["hwnd"], 0x115, 7, 0)  # WM_VSCROLL / SB_BOTTOM
    time.sleep(0.2)
    check_controls(capture("scrolled-bottom"), "scrolled bottom")
    report = "\n".join(checks + failures) + "\n"
    (artifacts / "paint-results.txt").write_text(report, encoding="utf-8")
    assert not failures, "\n".join(failures)
    print(f"PASS: {len(checks)} screen-pixel checks, no mouse movement; artifacts: {artifacts}")
finally:
    if hwnd:
        post(hwnd, 0x10, 0, 0)
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        process.terminate()  # Only this test's own child process.
        process.wait(timeout=5)
    assert not config.exists(), "Paint-only test unexpectedly wrote configuration"
