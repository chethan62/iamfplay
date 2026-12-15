#!/usr/bin/python3
"""iamfgui - a small Qt front-end for iamfplay.

Pick a file, pick a layout and a sink, press Play. Everything else is
iamfplay's job; this only spawns it and reads its stderr.

Uses /usr/bin/python3 on purpose: PySide6 is a system package, and a venv
python3 earlier on PATH will not have it.
"""
import configparser
import shutil
import subprocess
import sys
from pathlib import Path

from PySide6.QtCore import QProcess, Qt, QTimer
from PySide6.QtGui import QColor, QKeySequence, QPalette, QShortcut
from PySide6.QtWidgets import (
    QApplication, QCheckBox, QComboBox, QFileDialog, QHBoxLayout, QLabel,
    QLineEdit, QMainWindow, QMenu, QPlainTextEdit, QProgressBar, QPushButton,
    QSlider, QToolButton, QVBoxLayout, QWidget,
)

LAYOUTS = ["Binaural", "Stereo", "5.1", "5.1.2", "5.1.4", "7.1.4"]
BITS = ["16", "24", "32"]
FILTER = "Audio (*.iamf *.mp4 *.m4a *.mov);;All files (*)"
SAMPLES = [
    ("Object (1OA)", Path("/usr/share/iamfplay/sample-object.iamf")),
    ("Object duet (1OA)", Path("/usr/share/iamfplay/sample-object-duet.iamf")),
    ("Object chimes (3OA)", Path("/usr/share/iamfplay/sample-object-3oa.iamf")),
    ("Object waltz (1OA)", Path("/usr/share/iamfplay/sample-object-waltz.iamf")),
    ("Object rain (3OA)", Path("/usr/share/iamfplay/sample-object-rain.iamf")),
    ("7.1.4 immersive", Path("/usr/share/iamfplay/sample-7.1.4.iamf")),
    ("5.1 surround", Path("/usr/share/iamfplay/sample-5.1.iamf")),
    ("Movie trailer (5.1)", Path("/usr/share/iamfplay/sample-trailer.iamf")),
    ("Stereo conformance", Path("/usr/share/iamfplay/sample.iamf")),
]


def kde_palette():
    """KDE's colour scheme, applied by hand.

    The pip PySide6 bundles a Qt whose plugin dir has no KDE platform theme,
    so Qt falls back to a light palette on a dark desktop. Read the scheme
    straight out of kdeglobals instead of depending on that plugin.
    """
    path = Path.home() / ".config" / "kdeglobals"
    if not path.exists():
        return None
    cfg = configparser.ConfigParser(strict=False)
    cfg.optionxform = str
    try:
        cfg.read(path)
    except configparser.Error:
        return None

    def col(section, key, fallback):
        try:
            r, g, b = (int(v) for v in cfg[section][key].split(",")[:3])
            return QColor(r, g, b)
        except (KeyError, ValueError):
            return QColor(fallback)

    pal = QPalette()
    win, win_txt = col("Colors:Window", "BackgroundNormal", "#202326"), \
        col("Colors:Window", "ForegroundNormal", "#eff0f1")
    view, view_txt = col("Colors:View", "BackgroundNormal", "#202326"), \
        col("Colors:View", "ForegroundNormal", "#eff0f1")
    btn, btn_txt = col("Colors:Button", "BackgroundNormal", "#2b2e32"), \
        col("Colors:Button", "ForegroundNormal", "#eff0f1")
    sel, sel_txt = col("Colors:Selection", "BackgroundNormal", "#3daee9"), \
        col("Colors:Selection", "ForegroundNormal", "#ffffff")
    pal.setColor(QPalette.Window, win)
    pal.setColor(QPalette.WindowText, win_txt)
    pal.setColor(QPalette.Base, view)
    pal.setColor(QPalette.Text, view_txt)
    pal.setColor(QPalette.Button, btn)
    pal.setColor(QPalette.ButtonText, btn_txt)
    pal.setColor(QPalette.Highlight, sel)
    pal.setColor(QPalette.HighlightedText, sel_txt)
    pal.setColor(QPalette.ToolTipBase, view)
    pal.setColor(QPalette.ToolTipText, view_txt)
    pal.setColor(QPalette.AlternateBase,
                 col("Colors:View", "BackgroundAlternate", "#292c30"))
    return pal


def sinks():
    try:
        out = subprocess.run(["pactl", "list", "short", "sinks"],
                             capture_output=True, text=True, timeout=5).stdout
    except (OSError, subprocess.SubprocessError):
        return []
    return [line.split("\t")[1] for line in out.splitlines() if "\t" in line]


class Window(QMainWindow):
    def __init__(self):
        super().__init__()
        self.setWindowTitle("iamfplay")
        self.resize(720, 420)
        self.setAcceptDrops(True)
        self.proc = None

        self.path = QLineEdit()
        self.path.setReadOnly(True)
        self.path.setPlaceholderText("no file selected — drop one here")
        browse = QPushButton("Open…")
        browse.clicked.connect(self.browse)
        sample = QToolButton()
        sample.setText("Sample")
        sample.setToolTip("Load a bundled stream")
        sample.setPopupMode(QToolButton.InstantPopup)
        menu = QMenu(sample)
        for label, path in SAMPLES:
            act = menu.addAction(label)
            act.setEnabled(path.exists())
            act.triggered.connect(lambda _=False, p=path: self.set_file(str(p)))
        sample.setMenu(menu)
        sample.setEnabled(any(p.exists() for _, p in SAMPLES))

        self.layout_box = QComboBox()
        self.layout_box.addItems(LAYOUTS)
        self.bits_box = QComboBox()
        self.bits_box.addItems(BITS)
        self.bits_box.setCurrentText("16")
        self.sink_box = QComboBox()
        self.sink_box.addItem("Default output", "")
        for s in sinks():
            self.sink_box.addItem(s, s)

        self.play = QPushButton("Play")
        self.play.setEnabled(False)
        self.play.clicked.connect(self.toggle)
        self.pause = QPushButton("Pause")
        self.pause.setEnabled(False)
        self.pause.clicked.connect(self.toggle_pause)
        self.save = QPushButton("Save WAV…")
        self.save.setEnabled(False)
        self.save.clicked.connect(self.save_wav)
        self.elapsed = QLabel("0:00")
        self.elapsed.setMinimumWidth(48)
        self.elapsed.setAlignment(Qt.AlignRight | Qt.AlignVCenter)

        self.bar = QProgressBar()
        self.bar.setTextVisible(False)
        self.bar.setRange(0, 0)
        self.bar.hide()

        # Seek is only usable once iamfplay reports DUR (raw streams are
        # indexed on the fly); the slider is a 0..1000 position within it.
        self.total = None
        self.dragging = False
        self.seek = QSlider(Qt.Horizontal)
        self.seek.setRange(0, 1000)
        self.seek.setEnabled(False)
        self.seek.setToolTip("Seek")
        self.seek.sliderPressed.connect(self.seek_down)
        self.seek.sliderReleased.connect(self.seek_up)
        self.seek.valueChanged.connect(self.seek_preview)

        self.log = QPlainTextEdit()
        self.log.setReadOnly(True)

        file_row = QHBoxLayout()
        file_row.addWidget(self.path, 1)
        file_row.addWidget(sample)
        file_row.addWidget(browse)

        opt_row = QHBoxLayout()
        opt_row.addWidget(QLabel("Layout"))
        opt_row.addWidget(self.layout_box)
        opt_row.addSpacing(12)
        opt_row.addWidget(QLabel("Bits"))
        opt_row.addWidget(self.bits_box)
        opt_row.addSpacing(12)
        opt_row.addWidget(QLabel("Output"))
        opt_row.addWidget(self.sink_box, 1)

        self.loop = QCheckBox("Repeat")
        self.loop.setToolTip("Play again when it ends")
        play_row = QHBoxLayout()
        play_row.addWidget(self.play)
        play_row.addWidget(self.pause)
        play_row.addWidget(self.bar, 1)
        play_row.addWidget(self.elapsed)
        play_row.addWidget(self.loop)
        play_row.addWidget(self.save)

        central = QWidget()
        box = QVBoxLayout(central)
        box.setContentsMargins(12, 12, 12, 12)
        box.setSpacing(10)
        box.addLayout(file_row)
        box.addLayout(opt_row)
        box.addLayout(play_row)
        box.addWidget(self.seek)
        box.addWidget(self.log, 1)
        self.setCentralWidget(central)

        QShortcut(QKeySequence(Qt.Key_Space), self, activated=self.toggle)
        QShortcut(QKeySequence.Open, self, activated=self.browse)
        QShortcut(QKeySequence.Save, self, activated=self.save_wav)

    def closeEvent(self, event):
        # Playback outliving the window makes Qt destroy a live QProcess and
        # fire signals at deleted widgets. Kill it while the widgets still exist.
        if self.proc:
            self.proc.blockSignals(True)
            self.proc.kill()
            self.proc.waitForFinished(1000)
            self.proc = None
        event.accept()

    def browse(self):
        name, _ = QFileDialog.getOpenFileName(self, "Open IAMF or MP4", "", FILTER)
        if name:
            self.set_file(name)

    def set_file(self, name):
        self.path.setText(name)
        self.setWindowTitle(f"iamfplay — {Path(name).name}")
        self.play.setEnabled(True)
        self.save.setEnabled(True)
        self.total = None
        self.seek.setEnabled(False)
        self.seek.blockSignals(True)
        self.seek.setValue(0)
        self.seek.blockSignals(False)
        self.elapsed.setText("0:00")

    def dragEnterEvent(self, event):
        if event.mimeData().hasUrls():
            event.acceptProposedAction()

    def dropEvent(self, event):
        urls = event.mimeData().urls()
        if urls:
            self.set_file(urls[0].toLocalFile())
            event.acceptProposedAction()

    def save_wav(self):
        name, _ = QFileDialog.getSaveFileName(
            self, "Save as WAV", str(Path.home() / "iamf.wav"), "WAV (*.wav)")
        if not name:
            return
        cmd = ["iamfplay", self.path.text(), "--out", name,
               "--bits", self.bits_box.currentText()]
        layout = self.layout_box.currentText()
        if layout != "Binaural":
            cmd += ["--layout", layout]
        self.log.clear()
        self.log.appendPlainText("$ " + " ".join(cmd))
        self.save.setEnabled(False)
        self.proc = QProcess(self)
        self.proc.setProcessChannelMode(QProcess.MergedChannels)
        self.proc.readyReadStandardOutput.connect(self.read)
        self.proc.finished.connect(self.done)
        self.proc.start(cmd[0], cmd[1:])

    def toggle(self):
        if self.proc:
            self.stop()
        elif self.play.isEnabled():
            self.start()

    def start(self):
        cmd = ["iamfplay", self.path.text(), "--progress",
               "--bits", self.bits_box.currentText()]
        layout = self.layout_box.currentText()
        if layout != "Binaural":
            cmd += ["--layout", layout]
        target = self.sink_box.currentData()
        if target:
            cmd += ["--target", target]

        self.log.clear()
        self.log.appendPlainText("$ " + " ".join(cmd))
        self.proc = QProcess(self)
        self.proc.setProcessChannelMode(QProcess.MergedChannels)
        self.proc.readyReadStandardOutput.connect(self.read)
        self.proc.finished.connect(self.done)
        self.proc.errorOccurred.connect(
            lambda e: self.log.appendPlainText(f"failed to start: {e}"))
        self.proc.start(cmd[0], cmd[1:])

        self.play.setText("Stop")
        self.bar.show()
        self.elapsed.setText("0:00")
        self.total = None
        self.seek.setEnabled(False)
        self.seek.blockSignals(True)
        self.seek.setValue(0)
        self.seek.blockSignals(False)
        self.pause.setEnabled(True)
        self.pause.setText("Pause")

    def fmt(self, secs):
        s = f"{int(secs) // 60}:{int(secs) % 60:02d}"
        if self.total:
            s += f" / {int(self.total) // 60}:{int(self.total) % 60:02d}"
        return s

    def on_line(self, line):
        if line.startswith("POS "):
            secs = float(line[4:])
            if not self.dragging:
                self.elapsed.setText(self.fmt(secs))
                if self.total:
                    self.seek.blockSignals(True)
                    self.seek.setValue(int(secs / self.total * 1000))
                    self.seek.blockSignals(False)
        elif line.startswith("DUR "):
            self.total = float(line[4:])
            self.seek.setEnabled(self.total > 0 and self.proc is not None)
            self.elapsed.setText(self.fmt(0))
        elif line.strip():
            self.log.appendPlainText(line)

    def read(self):
        text = bytes(self.proc.readAllStandardOutput()).decode(errors="replace")
        for line in text.splitlines():
            self.on_line(line)

    def toggle_pause(self):
        if not self.proc:
            return
        self.proc.write(b"pause\n")
        paused = self.pause.text() == "Pause"
        self.pause.setText("Resume" if paused else "Pause")

    def seek_down(self):
        self.dragging = True

    def seek_preview(self, value):
        if self.dragging and self.total:
            self.elapsed.setText(self.fmt(value / 1000 * self.total))

    def seek_up(self):
        self.dragging = False
        if self.proc and self.total:
            t = self.seek.value() / 1000 * self.total
            self.proc.write(f"seek {t:.3f}\n".encode())

    def stop(self):
        p = self.proc
        if p:
            p.terminate()
            # Only kill this process: a quick stop-then-play would otherwise
            # let the timer kill the process that replaced it.
            QTimer.singleShot(1500, lambda: p is self.proc and p.kill())

    def done(self, code, _status):
        self.log.appendPlainText(f"exit {code}")
        self.proc = None
        if (self.loop.isChecked() and code == 0
                and _status == QProcess.NormalExit and self.path.text()):
            self.start()             # Repeat: start the next pass
            return
        self.play.setText("Play")
        self.bar.hide()
        self.save.setEnabled(bool(self.path.text()))
        self.pause.setEnabled(False)
        self.pause.setText("Pause")
        self.seek.setEnabled(False)


def main():
    if not shutil.which("iamfplay"):
        sys.exit("iamfplay not on PATH - see the README")
    app = QApplication(sys.argv)
    app.setApplicationName("iamfplay")
    # Wayland app_id, so the launcher entry (StartupWMClass) matches the window.
    app.setDesktopFileName("iamfplay")
    pal = kde_palette()
    if pal:
        app.setStyle("Fusion")
        app.setPalette(pal)
    win = Window()
    if len(sys.argv) > 1:
        win.set_file(sys.argv[1])
    win.show()
    sys.exit(app.exec())


if __name__ == "__main__":
    main()
