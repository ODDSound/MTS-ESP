# MTS-ESP Library

The MTS-ESP library is a simple but versatile C/C++ library for adding microtuning support to audio and MIDI plug-ins. It allows a source plug-in to simultaneously control the tuning of any number of connected client plug-ins across a DAW session. Up to 16 simultaneous sources are supported. Connection between sources and clients is automatic and invisible.

A free source plug-in, [ODDSound MTS-ESP Mini](https://oddsound.com/mtsespmini.php), supports loading of .scl, .kbm and .tun tuning files as well as parsing of all MTS SysEx message formats, providing a simple, no-cost way for anyone to start using MTS-ESP.

We maintain a list of plug-ins which support MTS-ESP [here](https://oddsound.com/usingmtsesp.php). After adding MTS-ESP support to a plug-in, it can be submitted to this list using [this form](https://oddsound.com/mtsespsubmit.php).

**Most developers will have no reason to read further than the [Client](#Client) section below, the rest is not essential unless you plan to build a source plug-in.**


## Client

Any plug-in that receives and processes MIDI note data can be made compatible with MTS-ESP using the Client API. All it takes is to include `MtsEspClient.h` and `MtsEspClient.cpp` from the 'client' folder in your build, along with `version.h` and `MtsEspGlobals.h` from the 'include' folder.

A client can query the tuning of a given MIDI note number either as an absolute frequency value or as the difference from the standard 12-TET tuning (i.e. 440 * 2^((midinote-69) / 12)). **NOTE:** Ideally it should be able to do this while a note is held, not just when a note-on is received, so that note frequencies can update in real-time (along the flight of a note) if tuning is changed or automated from a source plug-in.

When not connected to a source, a client will automatically revert to a local tuning table, set to 12-TET by default. As a bonus, this local tuning table can be updated with [MIDI Tuning Standard](https://midi.org/midi-tuning-updated-specification) (MTS) SysEx messages. The Client API includes a function that parses incoming MIDI data and identifies all message formats defined in the MTS spec. Therefore even without using the MTS-ESP system, the Client API can still add microtuning support to a plug-in.

Some other useful optional implementation suggestions include:

* When a note-on message is received, a client can check to see if the note should be filtered out and ignored. This allows a source to define a keyboard map that includes unmapped keys.
* Allow users the choice of applying retuning only at note-on, or continuously whilst notes are playing.
* Display the MTS-ESP connection status on your UI, including whether the source is bypassed. While its source is bypassed, a client gets 12-TET, not its local tuning table.
* Give the client a name, so that a source can show the user which clients are following it.

See the notes in `MtsEspClient.h` for a full list of required, recommended and and optional steps for implementation.

### CMake

If your plug-in project uses CMake, add this folder as a subdirectory and link against it:

    add_subdirectory(path/to/MTS-ESP-2/client)
    target_link_libraries(YourPluginTarget PRIVATE MTSESP::Client)

`MtsEspClient.h`'s directory is added to `YourPluginTarget`'s include path automatically.

## Max Package

A [Max Package](http://github.com/ODDSound/MTS-ESP-Max-Package) is available which includes objects that allow Max for Live devices to support MTS-ESP as a client. Source code for the Max objects is included.


## Source

A source provides the tuning and keyboard mapping that connected clients adhere to.

MTS-ESP supports up to 16 simultaneous sources. A source registers with `MTS_RegisterSource()` and is assigned an id which it must store and connect back to when a host restores plug-in state, so that clients connect to the correct source when a DAW session loads. A source built with an earlier version of the API, or still using the deprecated `MTS_RegisterMaster()`, must be the only source, it can't be used alongside other sources.

A source can list the clients following it with `MTS_GetClientNames()`, giving the names of clients that supply one and a count of the rest.

When a source plug-in is bypassed, it can call `MTS_SetSourceBypassed()`. Clients then get 12-TET until it's un-bypassed, when they get its tuning back, so the source doesn't need to reset its tuning and set it again.

See the notes in `MtsEspSource.h` for a detailed explanation of all features of the Source API.

### CMake

If your plug-in project uses CMake, add this folder as a subdirectory and link against it:

    add_subdirectory(path/to/MTS-ESP-2/source)
    target_link_libraries(YourPluginTarget PRIVATE MTSESP::Source)

`MtsEspSource.h`'s directory is added to `YourPluginTarget`'s include path automatically.


## Multi-Channel Tuning Tables

The MTS-ESP library includes support for multi-channel tuning tables, typically used with MIDI controllers designed for microtonal music and having more than 128 keys. There are essentially 17 tuning 128-note tables that a source can write to, one for each MIDI channel plus a default non-channel-specific one.

It is optional for a client to provide a MIDI channel when querying tuning or note filtering, as some plug-ins may be channel agnostic or use MIDI channels for other purposes (e.g. MPE or multitimbrality). For a client to support multi-channel tuning tables it must supply a MIDI channel wherever possible. The code in the Client API handles querying the correct tuning table. Since client multi-channel support is not guaranteed, any source that implements multi-channel tuning must also provide a non-channel-specific tuning as a fallback.


## libMTS

This is the dynamic library through which a source connects to clients. If you are building a source plug-in, this should be placed at:

| Platform | Destination |
|---|---|
| macOS | `/Library/Application Support/MTS-ESP/libMTS.dylib` |
| Linux | `/usr/local/lib/libMTS.so` |
| Windows (x64 build) | `%ProgramW6432%\Common Files\MTS-ESP\LIBMTS.dll` |
| Windows (x86 build) | `%ProgramFiles(x86)%\Common Files\MTS-ESP\LIBMTS.dll` |
| Windows (arm64 build) | `%ProgramW6432%\Common Files\MTS-ESP\LIBMTS_arm64.dll` |
  
On Linux systems without a writable `/usr/local`, or where the DAW is installed with Flatpak and can't see it, plug-ins built with MTS-ESP 2.0 or later also look for the library in two more places, in this order, if `/usr/local/lib/libMTS.so` can't be loaded:

1. The path in the `MTS_ESP_LIB_PATH` environment variable. A full path is loaded as it is. A bare file name, such as `libMTS.so`, is looked for wherever the system's dynamic linker looks, which includes the folders in `LD_LIBRARY_PATH` and any set up with `ldconfig`
2. `~/.local/lib/libMTS.so`, which the Linux installer uses with `--user`

Plug-ins built with earlier versions only look in `/usr/local/lib`. On NixOS, a symlink there to the library in the Nix store works for those too, for example `systemd.tmpfiles.rules = [ "L+ /usr/local/lib/libMTS.so - - - - ${libmts}/lib/libMTS.so" ];`.

On Windows on Arm, native arm64 plug-ins must be built with MTS-ESP 2.0 or later. x64 plug-ins running under emulation use the x64 library as usual and can connect to native arm64 plug-ins.

Windows, Mac and Linux installers are available on the [releases page](https://github.com/ODDSound/MTS-ESP/releases/latest), which you can bundle into your own installer or, if you prefer, just include the library files and install to the above locations. The Mac installer is notarized and compatible with macOS 10.15+. Standalone source or client apps on macOS may need extra entitlements, see [macOS Entitlements](#macos-entitlements) below. The Linux installer is a `.tar.gz` containing `install.sh`. Extract it and run `sudo ./install.sh` (add `--uninstall` to remove).


### macOS Entitlements

These apply to standalone apps, and to an AUv3 plug-in's extension and its app. A plug-in loaded into a host has the host's entitlements and can't add its own.

* **Hardened runtime.** An app using the hardened runtime, which notarization requires, needs the [Disable Library Validation Entitlement](https://developer.apple.com/documentation/BundleResources/Entitlements/com.apple.security.cs.disable-library-validation), `com.apple.security.cs.disable-library-validation`. The library is signed by a different team, so without it the library doesn't load and the app runs as if MTS-ESP isn't installed.
* **App Sandbox.** A sandboxed app, which includes every AUv3 plug-in's extension and app, can load the library but gets no IPC, so it only shares tuning within its own process. An app distributed outside the Mac App Store can allow IPC with this entitlement. An AUv3 plug-in needs it in both its extension and its app. The Mac App Store doesn't accept temporary exceptions.

```xml
<key>com.apple.security.temporary-exception.sbpl</key>
<array>
  <string>(allow ipc-posix-shm* (ipc-posix-name-prefix "/libMTSShared"))</string>
  <string>(allow file-read* file-write* (regex #"^/private/tmp/MTS-ESP-"))</string>
</array>
```


## Upgrading from MTS-ESP 1.x

Plug-ins built with 1.x keep working with the 2.0 library, and the 2.0 Client and Source APIs connect to a 1.x library too, with only a single source available. The APIs still build as C++98.

### Clients

Replace `libMTSClient.h` and `libMTSClient.cpp` with `MtsEspClient.h` and `MtsEspClient.cpp`, and add the 'include' folder to your include path. No other code changes are needed, and the client follows the default source as before. To let users choose a source, add a source picker and save the chosen source id in your plug-in's state, see section 8 of `MtsEspClient.h`. A 1.x client follows the default source and can't be bound to a specific one.

### Sources

A 1.x source keeps working unchanged, but must be the only source in a session. It can't register while any other source is active, and while it's registered no other source can. To use it alongside other sources, update it as follows, see sections 1, 2 and 10 of `MtsEspSource.h`:

* Replace `libMTSMaster.h` and `libMTSMaster.cpp` with `MtsEspSource.h` and `MtsEspSource.cpp`, and add the 'include' folder to your include path.
* Replace `MTS_RegisterMaster()` and `MTS_DeregisterMaster()` with `MTS_RegisterSource()` and `MTS_DeregisterSource()`, and pass the returned id to every setter. The setters' id parameter defaults to -1 only so that 1.x code compiles.
* **Save the source id in your plug-in's state.** This is required, as clients can be bound to a specific id. When the host sets state, connect back with `MTS_RegisterSourceWithSavedId()`, or with `MTS_RegisterSourcesWithSavedIds()` if the plug-in registers more than one source, passing all of them in one call. These handle ids that are already taken, for example when a track is duplicated.
* If one of the plug-in's sources is the explicit default set with `MTS_SetDefaultSource()`, save that too and call `MTS_SetDefaultSource()` again after reconnecting.
* Registration can now fail with a negative error code. `MTS_GetErrorMessage()` returns a message to show the user, and says when to offer to re-initialize MTS-ESP.
* `MTS_Master_ShouldUpdateLibrary()` is deprecated in favour of `MTS_Source_ShouldUpdateLibrary()`, which reports when an older single-source library is installed. Registration then only succeeds while no other source is active, returning `MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB`, which is a valid id to store.



## IPC Support

MTS-ESP supports inter-process communication, to allow for hosts which can run plug-ins in separate processes.  

On macOS and Linux, `libMTS` creates (or expects to find) a lock file for each user, used internally to synchronize source registration across processes. It lives at `/private/tmp/MTS-ESP-<uid>.lock` on macOS and `/var/lock/MTS-ESP-<uid>.lock` on Linux, or `/tmp/MTS-ESP-<uid>.lock` if `/var/lock` isn't writable, where `<uid>` is the user id. These folders are typically world-writable by default, hence not including the file in the installers. Beside it, `libMTS` creates a folder with the same name, without `.lock` and ending in the size of its shared memory, only open to that user, holding a small locked file for each process using MTS-ESP, which tells other processes that it's still running. Each user also has their own shared memory, so plug-ins only share tuning with others run by the same user.

If the process in which a source plug-in is running crashes, it will not have a chance to de-register itself and clear the `active` flag for its slot in shared memory. MTS-ESP automatically detects and reclaims slots left behind by a crashed source process using OS-level process-liveness checks, performed only when the library loads or unloads, when a source or client registers, and when sources are enumerated (never in functions expected to be called in the process thread), so in most crash-then-relaunch cases no user action is needed at all. The same checks remove clients left behind by a crashed process from the count returned by `MTS_GetNumClients()` and the clients listed by `MTS_GetClientNames()`, without affecting clients in other processes. As a fallback for whatever automatic detection can't resolve, functions are also provided with which a source can re-initialize the MTS-ESP library (or just a single source's slot) to its default state, after which it can attempt to register itself again.

It is possible to disable IPC support entirely, or to disable just the automatic crash detection, by editing the config file in this repo, MTS-ESP.conf, and placing it at:

| Platform | Destination |
|---|---|
| macOS | `/Library/Application Support/MTS-ESP/MTS-ESP.conf` |
| Linux | `/usr/local/etc/MTS-ESP.conf` |
| Windows (x64 build) | `%ProgramW6432%\Common Files\MTS-ESP\MTS-ESP.conf` |
| Windows (x86 build) | `%ProgramFiles(x86)%\Common Files\MTS-ESP\MTS-ESP.conf` |

On Linux, `~/.config/MTS-ESP/MTS-ESP.conf` is read instead if `/usr/local/etc/MTS-ESP.conf` doesn't exist. Changing it only affects plug-ins run by that user.

If the file or entries in it are not found, IPC support and automatic crash detection will both be enabled by default. It is important that the functions to re-initialize MTS-ESP are only called if IPC is enabled. A further function is provided so a source plug-in can check if this is the case.


For any queries, assistance or bug reports contact [tech@oddsound.com](mailto:tech@oddsound.com).

An MTS-ESP python wrapper can be found at [mtsespy](https://github.com/narenratan/mtsespy), with thanks to [narenratan](https://github.com/narenratan).
