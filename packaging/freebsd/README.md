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

## The blocker: dep_codecs fetches at build time

`code/dep_codecs/CMakeLists.txt` uses `ExternalProject_Add` to download opus,
fdk-aac and flac from the network during the build. Ports policy forbids
network access in the build phase, so this must be patched to use the system
libraries:

1. Replace the three `ExternalProject_Add` blocks with `find_library` /
   `find_path` against `${LOCALBASE}`.
2. In `code/CMakeLists.txt`, the `ENABLE_BUILD_CODECS=OFF` branch looks for
   the codecs with `NO_DEFAULT_PATH` inside `dep_codecs/lib` — drop that so
   it finds the system ones.
3. `fdk-aac` is `audio/fdk-aac` in ports; add it to `LIB_DEPENDS`.

Until that patch exists, `make` will fail at configure time (no network) or
silently build without codec support.

## Untested assumptions

- `libiamf.so.2` in `pkg-plist` — the SONAME comes from the CMake project
  version; check it against a real build.
- `audio/pipewire` provides `libpipewire-0.3.so` and the headers
  `pkg-config` needs; verify the port's `pkgconfig` file is installed.
- `iamfgui` needs PySide6 (`devel/py-pyside6`); the CLI works without it, so
  it is not in `RUN_DEPENDS` yet.
