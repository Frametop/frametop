"""Run the session's portal setup with private config and runtime directories."""
import configparser
import os
from pathlib import Path
import subprocess


SCRIPT = (Path(__file__).resolve().parents[1] / "frametop-session.sh").read_text()
BLOCK = SCRIPT[SCRIPT.index("write_portals()"):SCRIPT.index("export XDG_DESKTOP_PORTAL_DIR=$portals")]
SETTINGS = "org.freedesktop.impl.portal.Settings"
SECRET = "org.freedesktop.impl.portal.Secret"


def portals(tmp_path, user=None, desktop=None, system="[preferred]\ndefault=system\n"):
    home = tmp_path / ".config"
    runtime = tmp_path / "portals"
    runtime.mkdir()
    for root, text in [(tmp_path, system), (home, user), (home / "frametop", desktop)]:
        if text is not None:
            path = root / "xdg-desktop-portal/kde-portals.conf"
            path.parent.mkdir(parents=True)
            path.write_text(text)
    script = BLOCK.replace("/usr/share/xdg-desktop-portal", "$HOME/xdg-desktop-portal")
    subprocess.run(["bash", "-ec", "set -u\n" + script], check=True, timeout=5,
                   env=dict(os.environ, HOME=str(tmp_path), XDG_CONFIG_HOME=str(home / "frametop"), portals=str(runtime)))
    config = configparser.ConfigParser(interpolation=None)
    config.read(runtime / "kde-portals.conf")
    assert config["preferred"][SETTINGS] == "kde;frametop;"
    return config["preferred"]


def test_user_choice_and_indented_settings(tmp_path):
    user = f"  [preferred]\ndefault=kde\n  {SETTINGS} = gtk;\n{SECRET}=none\n"
    assert portals(tmp_path, user)[SECRET] == "none"


def test_desktop_wins(tmp_path):
    desktop = f"[preferred]\n{SECRET}=kwallet\n{SETTINGS}=gtk;\n"
    assert portals(tmp_path, f"[preferred]\n{SECRET}=none\n", desktop)[SECRET] == "kwallet"


def test_system_without_user_choice(tmp_path):
    assert portals(tmp_path)["default"] == "system"


def test_file_without_preferences_falls_through(tmp_path):
    assert portals(tmp_path, "[other]\nvalue=1\n")["default"] == "system"


def test_no_portal_files(tmp_path):
    assert portals(tmp_path, system=None)["default"] == "kde"
