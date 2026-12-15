#!/usr/bin/python3
"""Regression tests for iamfgui.

    QT_QPA_PLATFORM=offscreen /usr/bin/python3 test_gui.py

No framework: asserts only. Needs PySide6 (a system package, so /usr/bin/python3)
and a sample on disk for the close-while-playing check, which is skipped
otherwise.
"""
import os
import subprocess
import sys
from importlib.machinery import SourceFileLoader
from pathlib import Path

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

HERE = Path(__file__).resolve().parent
GUI = Path(os.environ.get("IAMFGUI_PATH", HERE / "iamfgui.py"))


def load():
    return SourceFileLoader("iamfgui", str(GUI)).load_module()


def first_sample(g):
    return next((p for _, p in g.SAMPLES if p.exists()), None)


def test_menu_and_state():
    g = load()
    from PySide6.QtWidgets import QApplication, QToolButton

    app = QApplication.instance() or QApplication([])  # noqa: F841
    w = g.Window()

    blank = g.Window()
    blank.toggle()                       # Space with no file must do nothing
    assert blank.proc is None
    assert blank.windowTitle() == "iamfplay"

    btn = next(b for b in w.findChildren(QToolButton) if b.text() == "Sample")
    acts = btn.menu().actions()
    assert len(acts) == len(g.SAMPLES), "one menu entry per sample"
    for act, (label, path) in zip(acts, g.SAMPLES):
        assert act.text() == label
        if path.exists():
            assert act.isEnabled()
            act.trigger()
            assert w.path.text() == str(path)
            assert w.play.isEnabled() and w.save.isEnabled()
            assert w.windowTitle().endswith(path.name)
        else:
            assert not act.isEnabled()


def close_while_playing():
    g = load()
    from PySide6.QtWidgets import QApplication

    app = QApplication.instance() or QApplication([])  # noqa: F841
    w = g.Window()
    w.show()
    w.set_file(str(first_sample(g)))
    w.play.click()
    assert w.proc is not None, "play should have spawned iamfplay"
    w.close()
    assert w.proc is None, "closeEvent must reap the process"


def test_close_is_quiet():
    g = load()
    if first_sample(g) is None:
        print("skip: no sample installed")
        return
    env = dict(os.environ, IAMF_CLOSE_TEST="1")
    r = subprocess.run([sys.executable, __file__], env=env,
                       capture_output=True, text=True, timeout=90)
    assert r.returncode == 0, r.stderr
    assert "Traceback" not in r.stderr, r.stderr
    assert "Destroyed while" not in r.stderr, r.stderr


if __name__ == "__main__":
    if os.environ.get("IAMF_CLOSE_TEST"):
        close_while_playing()
        sys.exit(0)
    test_menu_and_state()
    print("menu/state ok")
    test_close_is_quiet()
    print("PASS")
