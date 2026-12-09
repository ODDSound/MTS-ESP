# Building libMTS

This builds the `libMTS` dynamic library (`MtsEspLib.cpp`/`.h`) required for Client and Source
plug-ins to connect. `cmake --build` alone does **not** copy the built library to the OS-specific
runtime install path documented in the top-level `README.md`
(`/Library/Application Support/MTS-ESP`, `/usr/local/lib`, `Program Files\Common Files\MTS-ESP`), 
see [Installing to the default location](#installing-to-the-default-location) below for the
separate step that does.

## Requirements

- CMake 3.21+
- **Windows**: Visual Studio 2022 with the "Desktop development with C++" workload. Building the
  installer also needs Inno Setup 6.3.0 or later, and Inno Setup 7 is used if both are installed.
- **macOS**: Xcode command line tools (`xcode-select --install`).
- **Linux, native (the preset matching the host)**: `build-essential` (or equivalent: `gcc`, `g++`,
  `make`).
- **Linux, any other combination (e.g. arm64 on x64, x64 on arm64)**: the toolchain packages noted
  per target below. Package names shown are Debian/Ubuntu; other distros
  name these differently.

## Quick start

```sh
cd libMTS
cmake --preset <name>
cmake --build --preset <name>
```

Only presets valid for the host you're running on are listed by `cmake --list-presets`.

| Preset         | Host      | Needs                                              | Output |
|----------------|-----------|----------------------------------------------------|--------|
| `macos`        | macOS     | Xcode CLT                                          | `libMTS/build/macos/libMTS.dylib` (universal x86_64+arm64) |
| `linux-x64`    | Linux x64, x86 or arm64 | native gcc/g++ (multilib on x86, see below, `g++-x86-64-linux-gnu` on arm64) | `libMTS/build/linux-x64/libMTS.so` |
| `linux-x86`    | Linux x64, x86 or arm64 | `g++-i686-linux-gnu` or `gcc-multilib g++-multilib` (native gcc/g++ on x86, only `g++-i686-linux-gnu` on arm64) | `libMTS/build/linux-x86/libMTS.so` |
| `linux-arm64`  | Linux x64, x86 or arm64 | `gcc-aarch64-linux-gnu g++-aarch64-linux-gnu` (`build-essential` on arm64) | `libMTS/build/linux-arm64/libMTS.so` |
| `linux-armhf`  | Linux x64, x86, arm64 or armhf | `gcc-arm-linux-gnueabihf g++-arm-linux-gnueabihf` (`build-essential` on armhf) | `libMTS/build/linux-armhf/libMTS.so` |
| `windows-x64`  | Windows   | Visual Studio 2022                                 | `libMTS/build/windows-x64/Release/LIBMTS.dll` |
| `windows-x86`  | Windows   | Visual Studio 2022                                 | `libMTS/build/windows-x86/Release/LIBMTS.dll` |
| `windows-arm64` | Windows  | Visual Studio 2022 with the MSVC ARM64 build tools | `libMTS/build/windows-arm64/Release/LIBMTS_arm64.dll` |

`CMAKE_BUILD_TYPE` is defaulted to `Release` for all presets. To get a Debug build on Mac/Linux,
reconfigure with the cache variable overridden, e.g. 
`cmake --preset macos -DCMAKE_BUILD_TYPE=Debug`.

The Visual Studio generator nests output under a config subfolder (`Release`/`Debug`). Pass
`--config Debug` (or `Release`) to `cmake --build` explicitly if you want a non-default
configuration, e.g.:

```sh
cmake --build --preset windows-x64 --config Debug
```

MSVC also emits `LIBMTS.lib`/`.exp` alongside `LIBMTS.dll`. Client and Source plug-ins load the
DLL dynamically at runtime so the import library isn't needed by consumers, only the `.dll` itself
matters. The C++ runtime is linked statically, so the DLL doesn't need the Visual C++
redistributable to be installed.

## Support status

- `macos`, `windows-x64`, `windows-x86` are straightforward native builds, as is each Linux preset
  on a host of the same architecture.
- Other Linux builds require the toolchain packages listed above to be installed before configuring,
  else `cmake --preset <name>` will fail to find the compiler.
- `linux-x64` builds natively on an x64 host. On any other host it uses `x86_64-linux-gnu-g++` if
  it's installed, and otherwise `-m64` via multilib on a 32-bit x86 host. `linux-x86` likewise only
  falls back to multilib on an x86 or x64 host. Elsewhere, without the cross compiler, configuring
  stops with an error naming the package to install, rather than building for the wrong architecture.
  `installers/linux/build.sh` also refuses to package a library whose architecture doesn't match its
  preset.
- macOS is built as a single universal (x86_64+arm64) `libMTS.dylib`. There's no per-arch macOS
  build or i386 support.

On Debian/Ubuntu, `gcc-multilib` conflicts with the arm64 and armhf cross compilers. The `linux-x86`
preset uses `i686-linux-gnu-g++` if it's installed and otherwise multilib, so to build all four on one
machine install `g++-i686-linux-gnu`. Where that package isn't available, build `linux-x86` separately
and copy its `libMTS.so` into `build/linux-x86/` before running the installer script.

On a 32-bit x86 host the same conflict affects `linux-x64`, which needs multilib's 64-bit libraries,
and Ubuntu 16.04 (used for official MTS-ESP releases) has no x86_64 cross compiler to use instead.
`gcc-multilib` is the package that conflicts, and the compiler-specific one (`g++-5-multilib` on
Ubuntu 16.04) provides the libraries without it. The one thing it leaves out is the
`/usr/include/asm` symlink `gcc-multilib` creates, without which the build fails with
`asm/errno.h: No such file or directory`, so create that by hand:

```sh
sudo ln -s i386-linux-gnu/asm /usr/include/asm
```

The x86 kernel headers it points at work for both 32-bit and 64-bit builds, and the arm cross compilers
don't look in `/usr/include`, so it doesn't affect the other presets.

An arm64 host has no multilib, so all four build there with cross compilers alongside the native one:

```sh
sudo apt-get install build-essential g++-x86-64-linux-gnu g++-i686-linux-gnu g++-arm-linux-gnueabihf
```

As on any build machine, the libraries need at least that distro's glibc, see
[Building a release](#building-a-release).

## Installing to the default location

After building, run `cmake --install` on the build directory to copy the library to the OS-specific
runtime path documented in the top-level `README.md`:

```sh
cmake --preset macos
cmake --build --preset macos
cmake --install build/macos
```

Windows, being multi-config, also needs `--config Release` on the install step to match whatever
configuration was built.

| Platform | Destination |
|---|---|
| macOS | `/Library/Application Support/MTS-ESP/libMTS.dylib` |
| Linux | `/usr/local/lib/libMTS.so` |
| Windows (x64 build) | `%ProgramW6432%\Common Files\MTS-ESP\LIBMTS.dll` |
| Windows (x86 build) | `%ProgramFiles(x86)%\Common Files\MTS-ESP\LIBMTS.dll` |

These are fixed, non-configurable paths used by Clients and Sources when calling
dlopen/LoadLibraryW. Not affected by `CMAKE_INSTALL_PREFIX`. On Linux, Clients and Sources fall back
to `MTS_ESP_LIB_PATH` and `~/.local/lib/libMTS.so` if `/usr/local/lib/libMTS.so` can't be loaded (see
the top-level README). `cmake --install` doesn't install to those, so copy the library there yourself.

**This needs elevated privileges.** All three destinations are protected system locations, so run
`cmake --install` with `sudo` (macOS/Linux) or from an elevated/Administrator shell (Windows), or
it will fail with a permission error. For this reason it's a separate, explicit step.
`cmake --build` doesn't require elevated privileges on its own.

**On Linux, installing a library built for another architecture stops with an error**, since it would
replace `/usr/local/lib/libMTS.so` with one this machine can't load. To install one anyway, for example
the `linux-x86` build for a 32-bit host on a 64-bit OS, reconfigure with
`-DMTS_ESP_ALLOW_FOREIGN_INSTALL=ON`. Setting `DESTDIR` to install into a sysroot skips the check.
The check goes by what the kernel reports, so a native `linux-armhf` or `linux-x86` build on a 32-bit
OS running a 64-bit kernel needs the same override.

## Building a release

The installer scripts in `installers/` package whatever is already in `build/`, they don't rebuild
it, and the version in an installer's name comes from `include/version.h` rather than from the
libraries inside. So a library left over from an earlier commit would ship under the new version
without any warning.

Before running an installer script for a release, delete `libMTS/build/` and rebuild every preset
the installer will include from the same commit. This applies on every machine involved if the
architectures are built on different machines.

Linux libraries only load on distros with at least the glibc and libstdc++ they need, which are set by
the machine that builds them (libstdc++ by its GCC version), and a failure just looks like the library
isn't installed, so build on the oldest distro you want to support. `installers/linux/build.sh`
reports what each library needs. The official MTS-ESP releases are built with glibc 2.23 (Ubuntu
16.04), but this isn't required. The library builds and runs there with its default GCC 5, though that
distro's CMake is too old, so install CMake 3.21 or later from cmake.org (there's no binary for 32-bit
x86, so on a 32-bit system build it from the source tarball with its `bootstrap` script).

## Symbol files

Every build writes a symbol file beside the library, holding the debug info for reading crash reports
and debugging: `libMTS.dylib.dSYM` on macOS, `libMTS.so.debug` on Linux and `LIBMTS.pdb` (or
`LIBMTS_arm64.pdb`) on Windows. On macOS and Linux it's also built with frame pointers.

## Without presets

Each preset corresponds to a plain `cmake -B build/<name> -S .` invocation with the same
`toolchainFile`/`CMAKE_OSX_ARCHITECTURES`/generator options set via `-D`/`-A`/`-G` flags instead.
See `CMakePresets.json` for the exact settings each preset uses.

## Publishing a release

Each installer script collects its release files in `libMTS/dist/<platform>/`, which git ignores:
the installer, an archive of the bare libraries for developers who bundle them directly, and an
archive of the matching [symbol files](#symbol-files). Pass `--no-dist` to skip this. On Linux, a
build missing some architectures stops with an error unless you pass `--allow-partial-dist`.

Run each platform's script on the machine that signs it, then bring the files together and publish them:

```
gh release create v<version> --repo ODDSound/MTS-ESP --title "MTS-ESP <version>" --notes "..." libMTS/dist/*/*
```

Add `--draft` to check the release before publishing it. The headers, README and `libMTS/README.md`
link to `releases/latest`, so they don't need updating for each release.
