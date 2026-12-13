# Packaging

## Linux (Arch / CachyOS) — works

```
cd packaging && makepkg -si
```

Builds libiamf statically (with the pffft and `-fno-semantic-interposition`
workarounds baked in), then iamfplay, and installs `iamfplay`, `mkiamf`,
`iamfgui`, the launcher entry and the icon. One package, no shared libiamf.

## Windows — not a packaging problem

`iamfplay`'s sink is PipeWire (`src/sink.c`, `pw_stream_*`). Windows has no
PipeWire, so there is nothing to package until the audio backend exists:

1. `src/sink_wasapi.c` — a WASAPI render client behind the same `sink_t`
   struct (`sink_open` / `sink_write` / `sink_drain` / `sink_close`). The
   ring buffer and the decode loop are already backend-agnostic.
2. CMake: skip `pkg_check_modules(PW)`, add the WASAPI sources and
   `ole32 uuid`.
3. libiamf itself is portable C/C++ and builds with MSVC; the OAR renderer
   pulls absl/eigen through FetchContent, which works on Windows.

`mkiamf` needs ffmpeg + iamf-tools on Windows; iamf-tools' `build_cmake.sh`
is POSIX-only, so that side is a separate port.

## FreeBSD — closer, still untested

PipeWire exists in the ports tree (`audio/pipewire`), and libiamf's
dependencies (opus, flac, expat, eigen) are all packaged. What is missing:

1. A `devel/iamfplay` port: the same build steps as the PKGBUILD, with
   `USES=cmake ninja pkgconfig` and `LIB_DEPENDS=libpipewire-0.3.so:audio/pipewire`.
2. The pffft workaround still applies (bitbucket is gone) — fetch the
   mirror as a `DISTFILE` or a `GH_TUPLE`.
3. `iamfgui` needs PySide6, which FreeBSD packages as `devel/py-pyside6`;
   the CLI works without it.

None of this has been built or run on FreeBSD — treat it as a starting
point, not a package.
