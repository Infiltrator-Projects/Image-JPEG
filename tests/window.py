#!/usr/bin/python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the actual X11 window of the published viewer. No file decoding here."""
from pathlib import Path
from subprocess import CalledProcessError, Popen, check_output
import sys
import time
import gi
gi.require_version("Gdk", "3.0")
gi.require_version("Gtk", "3.0")
from gi.repository import Gdk, Gtk
Gtk.init([])


def window():
    ids = check_output(["xdotool", "search", "--onlyvisible", "--name", "^Image Viewer"], text=True)
    raw = check_output(["xdotool", "getwindowgeometry", "--shell", ids.splitlines()[0]], text=True)
    geo = dict(line.split("=") for line in raw.splitlines())
    area = [int(geo[k]) for k in ("X", "Y", "WIDTH", "HEIGHT")]
    return Gdk.pixbuf_get_from_window(Gdk.get_default_root_window(), *area)


def check(frame):
    data = frame.get_pixels()
    width, height = frame.get_width(), frame.get_height()
    stride, channels = frame.get_rowstride(), frame.get_n_channels()

    def rgb(x, y):
        i = int(y)*stride + int(x)*channels
        return data[i:i+3]

    if sys.argv[1] == "coast":
        # Check five separate features. Leave room for different frame extents.
        targets = [(50, 50, (139, 123, 154)), (445, 100, (255, 234, 148)),
                   (50, 280, (22, 104, 131)), (570, 280, (25, 42, 70)),
                   (494, 145, (207, 73, 69))]
        for w in range(560, min(width, 740)+1, 4):
            for offset in range(-16, 17, 4):
                for u, v, expected in targets:
                    seen = rgb(width/2+(u-320)*w/640, height/2+offset+(v-180)*w/640)
                    if len(seen) != 3 or max(abs(a-b) for a, b in zip(seen, expected)) > 10:
                        break
                else:
                    return True
        return False
    # Whole-photo 7 x 7 reference colour grid, with tolerance for display scaling.
    grid = bytes.fromhex("""
      33335a 3e3754 5f5463 7e7e89 657aa7 4268b1 466bb4
      353359 3d344b 3c2b27 7b594b 5a4137 4d71b0 5077bc
      3a3653 352a3b a6674d d08466 ba7256 6d89bd 668bc8
      2b2235 8a4a44 b16e44 bb6d50 a07367 6f92cb 6d8fca
      4c3a3e 291012 40383a 9e6c59 574d4d 24283c 47577d
      4e3d37 3e3a3e 1b1a1f 68636a 1d1921 372230 14131b
      311c1c 0f0d12 0f0e12 1d1819 21181e 2a1e27 120f15""")
    for h in range(352, min(461, height-32), 8):
        for offset in range(-12, 13, 6):
            err = 0
            for i in range(49):
                x = width/2+(i%7-3)*h*512/4200
                y = height/2+offset+(i//7-3)*h/7
                patch = [rgb(x+a*h*512/21000, y+b*h/35)
                         for a in range(-2, 3) for b in range(-2, 3)]
                err += sum(abs(sum(channel)/25-grid[3*i+j]) for j, channel in enumerate(zip(*patch)))
                if err > 147*10:
                    break
            else:
                print(f"Mean displayed photo grid error {err / 147:.2f}/255")
                return True
    return False


target = Path(sys.argv[3])
target.parent.mkdir(parents=True, exist_ok=True)
with Popen(["/Programs/image-viewer", sys.argv[2]]) as process:
    try:
        for attempt in range(50):
            if process.poll() is not None:
                raise RuntimeError("viewer exited before displaying the file")
            time.sleep(.1)
            try:
                frame = window()
            except CalledProcessError:
                continue
            if frame is not None and frame.get_width() >= 560 and frame.get_height() >= 400:
                if check(frame):
                    frame.savev(str(target), "png", [], [])
                    print("Verified displayed image", Path(sys.argv[2]).name, target)
                    break
        else:
            raise RuntimeError("viewer did not display the expected pixels")
    finally:
        process.terminate()
