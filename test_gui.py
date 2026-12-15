#!/usr/bin/python3
"""Regression tests for iamfgui.

    QT_QPA_PLATFORM=offscreen /usr/bin/python3 test_gui.py

Needs PySide6 (a system package, so /usr/bin/python3) and a sample on disk for
the playback checks, which skip otherwise. Point IAMFGUI_PATH at an older build
to see the suite fail.
"""
import os
import subprocess
import sys
import unittest
from importlib.machinery import SourceFileLoader
from importlib.util import module_from_spec, spec_from_file_location
from pathlib import Path

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

HERE = Path(__file__).resolve().parent
GUI = Path(os.environ.get("IAMFGUI_PATH", HERE / "iamfgui.py"))


def load():
    # Explicit loader: the installed GUI has no .py suffix.
    spec = spec_from_file_location(
        "iamfgui", str(GUI), loader=SourceFileLoader("iamfgui", str(GUI)))
    mod = module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def first_sample(g):
    return next((p for _, p in g.SAMPLES if p.exists()), None)


def qapp():
    """One QApplication per process - Qt refuses a second one."""
    from PySide6.QtWidgets import QApplication
    return QApplication.instance() or QApplication([])


class WindowFixture(unittest.TestCase):
    """Fresh window per test; torn down so nothing leaks between them."""

    @classmethod
    def setUpClass(cls):
        cls.app = qapp()
        cls.g = load()

    def setUp(self):
        self.win = self.g.Window()
        self.win.show()

    def tearDown(self):
        self.win.close()                 # closeEvent reaps any child process
        self.win.deleteLater()
        self.app.processEvents()
        self.assertIsNone(self.win.proc, "process leaked out of the test")


class MenuTests(WindowFixture):
    def test_one_entry_per_sample(self):
        from PySide6.QtWidgets import QToolButton
        btn = next(b for b in self.win.findChildren(QToolButton)
                   if b.text() == "Sample")
        acts = btn.menu().actions()
        self.assertEqual([a.text() for a in acts],
                         [label for label, _ in self.g.SAMPLES])

    def test_entry_state_follows_the_file(self):
        from PySide6.QtWidgets import QToolButton
        btn = next(b for b in self.win.findChildren(QToolButton)
                   if b.text() == "Sample")
        for act, (_, path) in zip(btn.menu().actions(), self.g.SAMPLES):
            self.assertEqual(act.isEnabled(), path.exists(), act.text())

    def test_bundled_entries_are_enabled(self):
        from PySide6.QtWidgets import QToolButton
        btn = next(b for b in self.win.findChildren(QToolButton)
                   if b.text() == "Sample")
        acts = {a.text(): a for a in btn.menu().actions()}
        for label in ("Object (1OA)", "Object duet (1OA)",
                      "Object chimes (3OA)", "7.1.4 immersive",
                      "5.1 surround", "Stereo conformance"):
            with self.subTest(label=label):
                self.assertTrue(acts[label].isEnabled(),
                                f"{label} entry disabled: sample missing")

    def test_repeat_restarts_playback(self):
        from PySide6.QtCore import QProcess
        sample = first_sample(self.g)
        if sample is None:
            self.skipTest("no sample installed")
        self.win.set_file(str(sample))
        self.win.loop.setChecked(True)
        self.win.done(0, QProcess.NormalExit)   # a clean end
        self.assertIsNotNone(self.win.proc, "Repeat should restart playback")

    def test_no_repeat_stays_stopped(self):
        from PySide6.QtCore import QProcess
        sample = first_sample(self.g)
        if sample is None:
            self.skipTest("no sample installed")
        self.win.set_file(str(sample))
        self.win.done(0, QProcess.NormalExit)
        self.assertIsNone(self.win.proc)

    def test_picking_a_sample_loads_it(self):
        from PySide6.QtWidgets import QToolButton
        btn = next(b for b in self.win.findChildren(QToolButton)
                   if b.text() == "Sample")
        picked = False
        for act, (_, path) in zip(btn.menu().actions(), self.g.SAMPLES):
            if not path.exists():
                continue
            act.trigger()
            self.assertEqual(self.win.path.text(), str(path))
            self.assertTrue(self.win.play.isEnabled())
            self.assertTrue(self.win.save.isEnabled())
            self.assertTrue(self.win.windowTitle().endswith(path.name))
            picked = True
        if not picked:
            self.skipTest("no sample installed")

    def test_space_with_no_file_does_nothing(self):
        self.win.toggle()
        self.assertIsNone(self.win.proc, "toggle spawned a process with no file")
        self.assertEqual(self.win.windowTitle(), "iamfplay")


class CloseWhilePlaying(unittest.TestCase):
    """Run in its own process: the crash was a stderr traceback at teardown."""

    @classmethod
    def setUpClass(cls):
        cls.app = qapp()
        cls.g = load()

    def test_close_reaps_the_process(self):
        sample = first_sample(self.g)
        if sample is None:
            self.skipTest("no sample installed")
        w = self.g.Window()
        w.show()
        w.set_file(str(sample))
        w.play.click()
        self.assertIsNotNone(w.proc, "play should have spawned iamfplay")
        w.close()
        self.assertIsNone(w.proc, "closeEvent must reap the process")


class QuietTeardownTests(unittest.TestCase):
    def test_close_is_quiet(self):
        if first_sample(load()) is None:
            self.skipTest("no sample installed")
        r = subprocess.run(
            [sys.executable, __file__, "CloseWhilePlaying"],
            capture_output=True, text=True, timeout=90)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertNotIn("Traceback", r.stderr, r.stderr)
        self.assertNotIn("Destroyed while", r.stderr, r.stderr)


if __name__ == "__main__":
    unittest.main()
