#!/usr/bin/env python3
"""Start krdpserver on one screen of the Frametop desktop (session/remote-desktop.sh runs this in
the container, with the desktop's Wayland socket and D-Bus in its environment).

  krdp_start.py NAME X Y SCALE PORT CREDENTIALS

NAME is the screen's output (WL-0), X and Y its place in the workspace in logical units, SCALE its
scale in thousandths (`ft-layout remote-view` prints them). CREDENTIALS is the folder with its
password and certificate; the password is read here, so that it is on krdpserver's command line
only, which takes it no other way. krdp takes a screen by its number in
Qt's list, and sends the pointer as if that screen sat at 0,0, so this looks the number up and
loads ft-krdp-pointer.so (krdp-pointer.c), which puts the pointer where the screen is."""
import getpass
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
POINTER = os.path.join(HERE, "build", "ft-krdp-pointer.so")


def command(name, x, y, scale, port, creds, screens, env, pointer=POINTER):
    """krdpserver's command line and environment. LookupError without that screen, OSError without
    the password, or without the pointer library on a screen that needs it."""
    if name not in screens:
        raise LookupError(f"the desktop has no screen {name} (it has {', '.join(screens) or 'none'})")
    env = dict(env)
    if os.path.exists(pointer):
        env["LD_PRELOAD"] = pointer
        env["FT_KRDP_POINTER"] = f"{int(x)} {int(y)} {int(scale)}"
    elif (int(x), int(y), int(scale)) != (0, 0, 1000):
        raise FileNotFoundError(f"{pointer} isn't built (remote/build.sh): clicks would miss {name}")
    with open(os.path.join(creds, "password"), encoding="ascii") as f:
        password = f.read().strip()
    return ["krdpserver", "--plasma", "--monitor", str(screens.index(name)),
            "--address", "127.0.0.1", "--port", str(int(port)), "-u", getpass.getuser(), "-p", password,
            "--certificate", os.path.join(creds, "cert.pem"),
            "--certificate-key", os.path.join(creds, "key.pem")], env


def screen_names():
    from PySide6.QtGui import QGuiApplication
    app = QGuiApplication([sys.argv[0]])
    return [s.name() for s in app.screens()]


def main(argv):
    if len(argv) != 7:
        print(__doc__, file=sys.stderr)
        return 2
    try:
        cmd, env = command(*argv[1:], screen_names(), os.environ)
    except (LookupError, OSError, ValueError) as e:
        print(f"krdp_start: {e}", file=sys.stderr)
        return 1
    os.execvpe(cmd[0], cmd, env)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
