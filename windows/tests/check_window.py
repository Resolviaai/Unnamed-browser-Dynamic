"""Exercise the real frameless window on an isolated blank benchmark profile."""
import ctypes as ct
from ctypes import wintypes as wt
import subprocess, sys, tempfile, time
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
user.IsZoomed.argtypes = (wt.HWND,)
user.GetWindowThreadProcessId.argtypes = (wt.HWND, ct.POINTER(wt.DWORD))
def coords(r):
    return (r.left, r.top, r.right, r.bottom)

def run(exe, folder):
    found = []
    with subprocess.Popen([exe, "--blank-bench", str(Path(folder) / "result.json"), "--hold-ms", "3500"]) as app:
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
            print("screen", coords(mon.screen), "work", coords(mon.work), "maximized", coords(rect))
            assert coords(rect) == coords(mon.work), "Maximized bounds differ from work area"
        assert app.wait(timeout=7) == 0

if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        run(sys.argv[1], folder)
