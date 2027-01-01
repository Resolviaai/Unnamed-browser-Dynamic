"""Exercise the real frameless window on an isolated blank benchmark profile."""
import ctypes as ct
from ctypes import wintypes as wt
import json, subprocess, sys, tempfile, time
from pathlib import Path

user = ct.WinDLL("user32", use_last_error=True)
user.SetProcessDpiAwarenessContext(ct.c_void_p(-4))

class Monitor(ct.Structure):
    _fields_ = [("size", wt.DWORD), ("screen", wt.RECT), ("work", wt.RECT), ("flags", wt.DWORD)]

user.MonitorFromWindow.argtypes = (wt.HWND, wt.DWORD)
user.MonitorFromWindow.restype = wt.HANDLE
user.GetMonitorInfoW.argtypes = (wt.HANDLE, ct.POINTER(Monitor))
user.ShowWindowAsync.argtypes = (wt.HWND, ct.c_int)
user.GetWindowRect.argtypes = (wt.HWND, ct.POINTER(wt.RECT))
user.GetClientRect.argtypes = (wt.HWND, ct.POINTER(wt.RECT))
user.ClientToScreen.argtypes = (wt.HWND, ct.POINTER(wt.POINT))
user.IsZoomed.argtypes = (wt.HWND,)
user.GetWindowThreadProcessId.argtypes = (wt.HWND, ct.POINTER(wt.DWORD))
def coords(r):
    return (r.left, r.top, r.right, r.bottom)

def client_bounds(hwnd):
    rect, origin = wt.RECT(), wt.POINT()
    assert user.GetClientRect(hwnd, ct.byref(rect))
    assert user.ClientToScreen(hwnd, ct.byref(origin))
    return (origin.x, origin.y, origin.x + rect.right, origin.y + rect.bottom)

def run(exe, folder, layout):
    chrome=Path(folder)/'chrome.json'
    subprocess.run([exe,'--blank-bench',str(chrome),'--check-chrome','--hold-ms','200',*layout],check=True,timeout=20)
    checks=json.loads(chrome.read_text())['probe']
    print('Input and hover checks',checks)
    assert checks and all(checks.values()), checks
    found = []
    with subprocess.Popen([exe, "--blank-bench", str(Path(folder) / "result.json"), "--hold-ms", "2500", *layout]) as app:
        @ct.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
        def visit(hwnd, unused):
            proc = wt.DWORD()
            user.GetWindowThreadProcessId(hwnd, ct.byref(proc))
            if proc.value == app.pid and user.IsWindowVisible(wt.HWND(hwnd)):
                found.append(hwnd)
            return True
        for _ in range(80):
            user.EnumWindows(visit, 0)
            if found: break
            time.sleep(.025)
        assert found, "No visible benchmark window"
        hwnd = found[0]
        for action in (3, 9, 3):  # SW_MAXIMIZE, SW_RESTORE, SW_MAXIMIZE
            user.ShowWindowAsync(hwnd, action)
            for _ in range(40):
                time.sleep(.02)
                if bool(user.IsZoomed(hwnd)) == (action == 3): break
            assert bool(user.IsZoomed(hwnd)) == (action == 3), "Unexpected window state"
            if action == 9: continue
            time.sleep(.12)
            mon = Monitor(ct.sizeof(Monitor))
            rect = wt.RECT()
            assert user.GetMonitorInfoW(user.MonitorFromWindow(hwnd, 2), ct.byref(mon))
            assert user.GetWindowRect(hwnd, ct.byref(rect))
            client = client_bounds(hwnd)
            print("screen", coords(mon.screen), "work", coords(mon.work), "maximized", coords(rect), "client", client)
            assert coords(rect) == coords(mon.work), "Maximized bounds differ from work area"
            assert client == coords(mon.work), "Invisible resize frame leaves desktop exposed"
        assert app.wait(timeout=7) == 0

if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        for layout in ([], ["--top-layout"]):
            run(sys.argv[1], folder, layout)
