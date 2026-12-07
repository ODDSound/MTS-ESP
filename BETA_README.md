# MTS-ESP 2.0 Beta

This branch contains work so far on the next update to the MTS-ESP library. We would love to hear any feedback, suggestions and feature requests. Feel free to create issues or pull requests on this repo or join our [Discord server](https://discord.gg/wUGrbJ33kj) for discussion.

Pre-built beta versions of the library and installers can be found on the [ODDSound public beta page](https://oddsound.com/publicbeta/) along with builds of ODDSound MTS-ESP Suite and MTS-ESP Mini which use the updated source and client APIs for testing.

## Changes

The foremost change is that the dynamic library code is now open source. Pre-built versions no longer live in the repo but will be published via GitHub releases. See BUILD.md for instructions on building from source.

The principal change to functionality so far is allowing multiple sources, up to a maximum of 16 (a fixed maximum makes things much easier for IPC).

### libMTS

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

### Client API

- Added helper function for retuning pitch expression
- Added helper function which can be polled to check if tuning has changed

## Backward Compatibility

Full backward compatibility has been maintained with plug-ins built with previous versions of MTS-ESP and with older versions of the dynamic library. Plug-ins already supporting MTS-ESP will need to update the files included in the build as their names have changed, but otherwise they will compile and function exactly as before with no other changes required.

That said, it is very much encouraged to update to using the new API functions, in particular for source registration to support multiple sources. A source plug-in which doesn't update will behave as a legacy 1.x source, failing to register if another source is preset or blocking other sources from registering if it is the only source.

Client plug-ins can now offer a source picker to users. Those that don't will follow a default source if multiple sources are in use. This defaults to the lowest numbered source slot however it is possible for any source to set itself as the default, giving the user control over default-following behaviour.

The shared memory segment name has changed so the updated dynamic library can be installed in place of the old one without requiring a computer restart, however your DAW will need restarting if it was open.

## Feature Requests

Some potential feature requests not yet implemented include the following:

### Display Data

A segment of memory for data that is not intended to be used in the process thread. This could include a tuning description or note names for displaying on a piano roll. A concern would be the need to allocate a segment with a pre-defined size, owing to IPC. What should that size be, and what should happen if more is required? It might need to allocate a larger shared memory segment and swap over if required.

### Ratio Table

A table of ratios that can be supplied by a source if the tuning table is derived from a repeating interval pattern. This could be used to apply tuning to pitch modulation. Questions are whether the interval pattern should be allowed to differ from the tuning table, for example if the keyboard map is a subset of a larger tuning, and what the upper limit on the table size should be (ODDSound MTS-ESP Master has max 2048, largest file in Scala archive has 612).

### Sample Accurate Tuning Changes

The basic idea would be that a source could share a sample time value via MTS-ESP in each processing block. A client would then wait until the sample time is reached in it's own internal processing loop before updating tuning. This would allow for e.g. automating a scale switch on a bar line at the same time as note ons. Of course it would need the host to process the source plug-in first, and so require a way to identify a plug-in as a tuning source and bump it to the top of it's processing queue. I can't see major adoption any time soon but it might be nice to provide it for anyone wishing to experiment.

Please do send us any others you have!
