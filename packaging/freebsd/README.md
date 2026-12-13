# FreeBSD ports

Two ports, `audio/libiamf` and `audio/iamfplay`. **Neither has been built on
FreeBSD.** They are structured correctly but the libiamf one has a known
blocker; treat this as a starting point.

## What is already handled

- **The oar submodule.** libiamf's renderer lives in a git submodule, which a
  release tarball does not contain. `GH_TUPLE` fetches it and `post-patch`
  moves it into `code/dep_external/src/oar`.
- **pffft.** Upstream fetches it from bitbucket, which no longer serves
  anonymous git. `GH_TUPLE` pulls the GitHub mirror at a commit that still has
  `pffft.c` at the repo root, and `FETCHCONTENT_SOURCE_DIR_PFFFT` points the
  build at it.
- **The MP4 reader.** libiamf does not install `test/tools/iamfdec`, so the
  iamfplay port pulls the libiamf tree for those four sources and passes
  `-DMP4DIR=`. iamfplay's CMake has `-DIAMF_USE_SYSTEM=ON` for exactly this:
  link the packaged lib, compile the reader from a checkout.
- **gcc 16 + `-fPIC`.** pffft's `always_inline` fails to inline; the ports
  pass `-DCMAKE_C_FLAGS=-fno-semantic-interposition`.

## dep_codecs: patched to use system codecs

`code/dep_codecs/CMakeLists.txt` used `ExternalProject_Add` to download opus,
fdk-aac and flac during the build, which ports policy forbids. The patch in
`audio/libiamf/files/` adds `USE_SYSTEM_CODECS`, which satisfies the same
target names (`opus`, `fdk-aac`, `FLAC`) from pkg-config instead, so nothing
downstream changes. `code/CMakeLists.txt` gets a guard so `add_dependencies`
is skipped in that mode.

Verified on Linux against system `libopus`/`libFLAC`/`libfdk-aac`: libiamf
builds 372/372 and decodes the AOMedia conformance vector bit-identically to
the reference render (SNR 999 dB, lag 0). Both patches apply cleanly with
`patch -p0`.

The port sets `-DENABLE_BUILD_CODECS=ON -DUSE_SYSTEM_CODECS=ON` and depends
on `audio/opus`, `audio/flac`, `audio/fdk-aac`.

## Untested assumptions

- `libiamf.so.2` in `pkg-plist` — the SONAME comes from the CMake project
  version; check it against a real build.
- `audio/pipewire` provides `libpipewire-0.3.so` and the headers
  `pkg-config` needs; verify the port's `pkgconfig` file is installed.
- `iamfgui` needs PySide6 (`devel/py-pyside6`); the CLI works without it, so
  it is not in `RUN_DEPENDS` yet.
