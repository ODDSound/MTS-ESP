# libMTS Changelog

## [Unreleased]

- Added client names, and listing the clients following each source
- Added source bypass, with clients getting 12-TET while their source is bypassed
- Added a per-user config file on Linux, `~/.config/MTS-ESP/MTS-ESP.conf`, read if `/usr/local/etc/MTS-ESP.conf` doesn't exist
- Added `--user` to the Linux installer, which installs to `~/.local/lib` and `~/.config/MTS-ESP` without root

## [2.00b1] - 2026-12-02

- Added automatic crash detection for clearing stale state in shared memory when using IPC
- Added error reporting for source registration
- Added installer scripts for Win, macOS and Linux
- Added Linux x86 support
- Added source code and CMake build presets (see BUILD.md)
- Added support for up to 16 simultaneous source plug-ins
- Added "tuning flags" data field which may help a client optimise its implementation
- Added Windows arm64 support
- Changed name of "master" to "source"
- Changed pre-built libraries and installers now deployed through GitHub releases
- Removed macOS i386 support

## [1.03] - 2025-09-04

- Changed map start key, map size and ref key default values to -1, to indicate they have not been supplied by a master
- Fixed tuning data not getting reset on de-registering master, so that old values don't linger when instancing a different master which doesn't support some MTS-ESP features

## [1.02] - 2021-12-22

- Fixed call to MTS_GetMultiChannelTuningTable so it does not return global table if the supplied channel is not in use
- Fixed Windows installer when running on 32-bit Windows


## [1.01] - 2021-11-11

- Fixed IPC on macOS
- Fixed multi-channel note filtering