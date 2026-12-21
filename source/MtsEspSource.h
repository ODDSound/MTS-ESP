// clang-format on

/*
Copyright (C) 2026 by ODDSound Ltd. info@oddsound.com

Permission to use, copy, modify, and/or distribute this software for any purpose with or without fee
is hereby granted.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH REGARD TO THIS
SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE
AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE
OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS
SOFTWARE.
*/

#ifndef MtsEspSource_h
#define MtsEspSource_h

#include "../include/MtsEspGlobals.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

    /*
     MTS-ESP source API for creating an MTS-ESP source plug-in.

     1. REGISTER AND DE-REGISTER

     MTS-ESP supports up to 16 simultaneous sources, each internally identified by an integer id in
     the range [0, 15]. An id is assigned on registering and should be saved with plug-in state so
     that clients re-connect to the correct source when a DAW session is loaded.

     On startup, typically in the plug-in constructor, register using:

        int assignedId = MTS_RegisterSource();
        if (assignedId >= 0 || assignedId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
            Store assignedId in the plug-in's state, this is now your source id;

     MTS_RegisterSource returns the assigned id (>=0) on success, or one of the negative error
     codes in the MtsEspErrorCode enum (MtsEspGlobals.h):
        MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB: an older single-source version of the MTS-ESP
            dynamic library is installed, however registration was successful as no other source
            is in use. This value is a valid sourceId and should be stored and recalled as
            described above.
        MTS_ESP_ERROR_LIBRARY_NOT_LOADED: the MTS-ESP dynamic library isn't loaded or installed.
        MTS_ESP_ERROR_NO_FREE_SLOT: every slot is already in use.
        MTS_ESP_ERROR_SINGLE_SOURCE_LIB_UNAVAILABLE: an older single-source version of the
            MTS-ESP dynamic library is installed and a source is already in use.
        MTS_ESP_ERROR_LEGACY_SOURCE_ACTIVE: a source built with an older version of this API, or
            which hasn't been updated to support multiple sources, is in use. It must be the only
            source (see section 11).
        MTS_ESP_ERROR_NOT_INITIALIZED: internal error, the library failed to initialize. Should
            not normally occur.

     A helper function, MTS_GetErrorMessage, is provided which returns an error message that can be
     displayed to a user if registration is unsuccessful.

     If successfully registered, always pass the assigned id to the setter functions below. Their
     sourceId parameter defaults to -1 only for compatibility with sources using older versions of
     this API pre-dating multi-source support.


     2. STORE AND RECALL SOURCE IDS

     A plug-in must save its source id in its state and connect back to it when the host sets
     plug-in state. This is not optional, as clients can be bound to a specific source id and must
     reconnect to the correct sources when a DAW session loads. A plug-in which only ever registers
     one source uses MTS_RegisterSourceWithSavedId for this. A plug-in may however register more
     than once, for example to share multiple tuning tables from a single instance. It must then
     save all its source ids and connect them all back in one call to
     MTS_RegisterSourcesWithSavedIds. These functions ensure clients correctly reconnect. See
     section 10 for full example code for both cases.

     A host may set plug-in state when not loading a session, e.g. when duplicating a plug-in
     instance or using the host's own preset system. In this case a saved id may already be in use.
     A source which is registered stays connected with its assigned id, and one which isn't
     registers with a free id instead. There is no need to tell the user about this unless crash
     detection is disabled (see section 10), which both functions take care of.

     By default a client will automatically follow a "default" source. This is the lowest-numbered
     active source, unless a source is explicitly set as the default using:

        MTS_SetDefaultSource(sourceId);

     When a plug-in saves state, it should check whether one of its sources is the explicit default
     and, if so, save it so that it can be recalled when the host sets state:

        int explicitDefaultId = MTS_Source_GetDefaultSourceId(false); // false ensures this returns -1 if no explicit default set
        savedDefaultId = (explicitDefaultId >= 0 && explicitDefaultId is one of this plug-in's assigned ids)
                         ? explicitDefaultId : -1;

     Calling MTS_SetDefaultSource with -1 will return to using the lowest-numbered active source. A
     client bound to a specific source id reverts to following the default source when that source
     de-registers.

     NOTE: MTS_RegisterSource, MTS_RegisterSourceWithSavedId, MTS_RegisterSourcesWithSavedIds,
     MTS_DeregisterSource and MTS_SetDefaultSource must not be called from the process thread as
     they may lock or make system calls. The same applies to the deprecated MTS_CanRegisterMaster,
     MTS_RegisterMaster and MTS_DeregisterMaster functions.

     See the IPC Support section below for complete registration code.


     3. CHECK MTS-ESP LIBRARY VERSION

     You may wish to let the user know if they have an older version of the MTS-ESP dynamic library
     installed, which may not support some features in this version of the API:

        bool should_update = MTS_Source_ShouldUpdateLibrary();

     The latest version of the MTS-ESP dynamic library will always be backward compatible with
     plug-ins built with an older version of the API. Users can update with the installers at
     https://github.com/ODDSound/MTS-ESP/releases/latest.


     4. SOURCE NAME AND CONNECTED CLIENTS

     Once registered, set a unique name for this source so that it can be identified by the user in
     a client-side source-picker. Defaults to "Source <id+1>" and can be changed at any time after
     registering.

     A source can show a count of clients following it along with the names of any that supply one
     with:

        char names[64][kMtsEspClientNameSize];
        int numUnnamed = 0;
        int numNamed = MTS_GetClientNames(names, 64, &numUnnamed, sourceId);

     The first numNamed names are filled in, up to the 64 passed. numUnnamed is the number of other
     clients following this source, which haven't supplied a name or were built with an older
     version of this API. Several instances of the same plug-in may share a name, so consider
     grouping them.

     NOTE: MTS_GetClientNames must not be called from the process thread as it may lock or make
     system calls. It shouldn't be polled either. Instead poll MTS_GetClientChangeCount and only
     call MTS_GetClientNames again when the value it returns changes.


     5. SET NOTE FREQUENCIES

     Once registered, set the frequency for all MIDI notes using:

        double frequencies_in_hz[128]; // fill this in
        MTS_SetNoteTunings(frequencies_in_hz, sourceId);

     or update the tuning of individual notes using:

        MTS_SetNoteTuning(frequency_in_hz, midinote, sourceId);


     6. PROVIDE EXTRA TUNING INFO

     Functions are provided to supply extra information about the tuning to clients including name,
     period ratio and keyboard mapping. It is recommended to use these where possible.
     MTS_SetSourceFlags sets a bitfield of flags which may help a client optimize its
     tuning implementation. The available flags are defined in the MtsEspSourceFlags enum in
     MtsEspGlobals.h:
        MTS_ESP_FLAGS_VALID: must always be set, along with any of the flags below that apply.
            Clients cannot rely on any of the other flags unless this one is set, since a source
            built against an older version of this API never sets any flags at all.
        MTS_ESP_FLAGS_IS_DYNAMIC: set if tuning may change in real-time and clients are expected to
            keep re-querying retuning while a note is already sounding, not just at note-on.
        MTS_ESP_FLAGS_IS_PERIODIC: set if the tuning is derived from a single repeating interval
            pattern, in which case MTS_SetMapSize/MTS_SetMapStartKey should also be used to
            supply valid values. Clients don't see this flag unless both are valid.
        MTS_ESP_FLAGS_IS_MONOTONIC: set if every frequency in the tuning table is greater than or
            equal to the one below it. This flag applies to any multi-channel tables in use too. If
            any table is not monotonic, this flag should not be set.
        MTS_ESP_FLAGS_IS_INVERTED: only set this alongside MTS_ESP_FLAGS_IS_MONOTONIC. Indicates
            that every frequency is less than or equal to the one below it, i.e. the tuning table is
            sorted in descending rather than ascending order.
        MTS_ESP_FLAGS_IS_MULTI_CHANNEL: set automatically when a source calls MTS_SetMultiChannel,
            no need to set explicitly via MTS_SetSourceFlags. Indicates to a client whether multi-
            channel tables are in use.


     7. NOTE FILTERING

     It is possible to tell clients to ignore specific note numbers and not play them. This may be
     useful for mapping a scale with a number of steps other than 12 to a standard piano keyboard,
     or for setting up keys to switch tuning on the fly instead of triggering notes. To set whether
     a note should be ignored call:

        MTS_FilterNote(should_ignore, midinote, midichannel, sourceId);

     Supply -1 for the midichannel argument if the note should be ignored on all MIDI channels. Note
     that it is optional for a client to provide a MIDI channel when querying whether a note should
     be ignored. If not provided, a client will filter any notes set via this function regardless of
     MIDI channel. Although encouraged, it is also optional for a client to check note filtering at
     all, so it is suggested to provide a frequency for all MIDI notes, even filtered ones. Ideally
     filtered notes should use the frequency of the next lowest unfiltered note, or next highest if
     none lower.

     The note filter is stored as a bitfield. You can maintain a local copy and update the whole
     filter in one call using:

        int32_t filter[kMtsEspNoteFilterSize]; // fill this in, see MTS_SetNoteFilter below
        MTS_SetNoteFilter(filter, sourceId);

     To reset filtered notes call:

        MTS_ClearNoteFilter(sourceId);


     8. MULTI-CHANNEL TUNING TABLES

     Some MIDI controllers designed for microtonal use have more than 128 keys, where the same note
     number may be mapped to different frequencies on different MIDI channels. To support these,
     first let clients know which MIDI channels are being used by calling:

        MTS_SetMultiChannel(is_part_of_the_multichannel_table, midichannel, sourceId);

     Frequencies and note filtering for a specific MIDI channel can then be set using these
     functions, which take a MIDI channel as an extra parameter:

        MTS_SetMultiChannelNoteTunings, MTS_SetMultiChannelNoteTuning
        MTS_FilterNoteMultiChannel, MTS_SetNoteFilterMultiChannel, MTS_ClearNoteFilterMultiChannel

     Multi-channel support will only work with clients that provide a MIDI channel when querying
     both tuning and note filtering. Clients that don't provide a MIDI channel will use the
     frequencies and note filtering provided using the equivalent non-multi-channel functions,
     therefore it is advised to always provide a general 128 note tuning table in addition to
     multi-channel ones.

     A common implementation for multi-channel support is to repeatedly transpose the 128 note
     tuning table by the period interval such that playing the same note on the next highest channel
     sounds one period higher, or one period lower on the next lowest channel.


     9. BYPASS

     When the plug-in is bypassed, call:

        MTS_SetSourceBypassed(true, sourceId);

     and when it's no longer bypassed:

        MTS_SetSourceBypassed(false, sourceId);

     While a source is bypassed, clients get the default 12-TET tuning and can show the user that
     the source is bypassed. There is no need to reset the tuning on bypassing, or set it again on
     un-bypassing, as clients get this source's tuning back when it's un-bypassed. Anything set while
     bypassed is kept, so a source can keep setting tuning as normal.

     The bypass state is cleared when the source registers, so set it again after registering
     if the plug-in is bypassed, e.g. when the host sets the plug-in's state.

     MTS_SetSourceBypassed returns false if the installed MTS-ESP library is an older 1.x verison
     and doesn't support bypassing. To handle that case the source needs set 12-TET tuning on 
     bypassing and update again on un-bypassing.


     10. IPC SUPPORT

     By default MTS-ESP uses IPC (inter-process communication) for sharing tuning data, to allow
     for hosts which run plug-ins in different processes. MTS_HasIPC returns true if the
     process in which a plug-in is running is using IPC. If a plug-in host crashes,
     MTS_DeregisterSource may not get called. If this happens when using IPC the shared
     memory will persist and MTS_RegisterSource may subsequently return an error code, even
     if no other source is in use. Additionally, if a client presents a list of sources to the user,
     stale sources may appear in the list.

     To help deal with this, MTS-ESP automatically detects and reclaims slots left behind by a
     crashed source process using OS-level process-liveness checks, performed only when the library
     loads or unloads, when a source or client registers, and when sources are enumerated (never in
     functions expected to be called in the process thread), so in most crash-then-relaunch cases no
     user action is needed at all. The same checks remove clients left behind by a crashed process
     from the count returned by MTS_GetNumClients.

     As a fallback for whatever automatic detection can't resolve, it may be possible to detect a
     crash using the registration error codes. Functions are provided with which a source plug-in
     can re-initialize the MTS-ESP library (or just a single source's slot) to its default state,
     after which it can attempt to register itself again. Therefore if registering fails and
     MTS_HasIPC returns true it may be advisable to provide an option to the user to re-initialize
     MTS-ESP. The return value from MTS_GetErrorMessage is set true when such an option should be
     provided. The re-initialize functions must not be called in the process thread as they may lock
     or make system calls.

     For a plug-in which only registers as a single source, keep its saved and assigned ids on
     registering, typically in the plug-in constructor:

        int assignedId = MTS_RegisterSource();
        int savedId = assignedId >= 0 ? assignedId : -1;

        if (assignedId >= 0 || assignedId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
        {
            Set tuning and name;
        }
        else
        {
            char errorMessage[kMtsEspErrorMessageBufferSize];
            unsigned int size = sizeof(errorMessage);
            bool provideOptionToReinitialize =
                MTS_GetErrorMessage(assignedId, -1, errorMessage, &size);
            display error message to user;

            if (provideOptionToReinitialize && user clicks to re-initialize MTS-ESP)
                reinitialize(); // (see below)
        }

     When the host sets state, recall savedId from the state, and savedDefaultId if the plug-in
     explicitly set itself as the default source (see section 2), then call:

        void connectSource()
        {
            int error;
            if (MTS_RegisterSourceWithSavedId(savedId, &assignedId, &error))
            {
                char errorMessage[kMtsEspErrorMessageBufferSize];
                unsigned int size = sizeof(errorMessage);
                bool provideOptionToReinitialize =
                    MTS_GetErrorMessage(error, savedId, errorMessage, &size);
                display error message to user;

                if (provideOptionToReinitialize && user clicks to re-initialize MTS-ESP)
                {
                    if (error == MTS_ESP_ERROR_ID_UNAVAILABLE)
                    {
                        // Only the slot holding the saved id.
                        MTS_ReinitializeSource(savedId);
                    }
                    else
                    {
                        // Everything, so the source registers again.
                        MTS_Reinitialize();
                        assignedId = kMtsEspNoId;
                    }
                    MTS_RegisterSourceWithSavedId(savedId, &assignedId, &error);
                }
            }

            if (assignedId >= 0 || assignedId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
                Set tuning and name from the plug-in's state;
            if (assignedId >= 0)
                savedId = assignedId;

            // Only if this source holds the saved default id, so a duplicated plug-in doesn't
            // take it. Re-initializing the whole library clears the default, so it's set again.
            if (savedDefaultId >= 0 && assignedId == savedDefaultId)
                MTS_SetDefaultSource(savedDefaultId);
        }

     NOTE: it is important to update the saved id as shown, only when the assigned id is >= 0. If an
     older single-source version of the MTS-ESP dynamic library was installed when the DAW session
     was created, the saved id is -1, and once the user updates the library the source keeps the id
     it was assigned. If a session saved with this version is loaded with an older single-source
     library, the source connects as MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB and keeps its saved
     id, so it gets that id back once the library is updated.

     To re-initialize MTS-ESP, from the startup code above or from an option offered by the plug-in
     (see the NOTE at the end of this section):

        void reinitialize()
        {
            // Check the default first, as when saving state (see section 2), so that
            // connectSource() only sets it again if this source still had it.
            int explicitDefaultId = MTS_Source_GetDefaultSourceId(false); // false ensures this returns -1 if no explicit default set
            bool mine = explicitDefaultId >= 0 && explicitDefaultId == assignedId;
            savedDefaultId = mine ? explicitDefaultId : -1;

            // Everything, so the source registers again.
            MTS_Reinitialize();
            assignedId = kMtsEspNoId;
            connectSource();
        }

     assignedId is the value returned by MTS_RegisterSource when registering and is supplied to
     MTS_RegisterSourceWithSavedId even if it is an error code, or kMtsEspNoId if no registration
     attempted yet (i.e. plug-in doesn't register at startup by default). It will be overwritten by
     a new error code on failing to connect.

     Three more codes are only given by MTS_RegisterSourceWithSavedId and
     MTS_RegisterSourcesWithSavedIds, through their error parameter:
        MTS_ESP_ERROR_ID_UNAVAILABLE: the saved id is already taken by another source.
        MTS_ESP_ERROR_INVALID_ID: the saved id is outside the accepted range [-1, 15].
        MTS_ESP_ERROR_SINGLE_SOURCE_LIB_IN_USE_BY_PLUGIN: an older single-source version of the
            MTS-ESP dynamic library is installed, and another of this plug-in's sources is using
            it. This one is also given in the source's assigned id.

     To de-register, typically in the plug-in destructor, use:

        if (assignedId >= 0 || assignedId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
            MTS_DeregisterSource(assignedId);

     The following patterns are for a plug-in which can register more than one source. A plug-in
     must keep the saved and assigned ids of every source it registers. The examples below use two
     arrays to hold savedIds and assignedIds, with count holding the number of sources. A source
     which failed to register is kept with its error code as its assigned id, so that it can connect
     later.

     To add a source, whether on startup or at any other time (except when the host sets state):

        void addSource()
        {
            int id = MTS_RegisterSource();
            if (id == MTS_ESP_ERROR_SINGLE_SOURCE_LIB_UNAVAILABLE
                && one of this plug-in's assignedIds is MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
                id = MTS_ESP_ERROR_SINGLE_SOURCE_LIB_IN_USE_BY_PLUGIN; // its own source has it

            // Kept even if registering failed, so that connectSources() can connect it later.
            savedIds[count] = id >= 0 ? id : -1;
            assignedIds[count] = id;
            count++;

            if (id >= 0 || id == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB) // registration successful
            {
                Set its tuning and name;
                return;
            }

            // registration failed
            char errorMessage[kMtsEspErrorMessageBufferSize];
            unsigned int size = sizeof(errorMessage);
            bool provideOptionToReinitialize = MTS_GetErrorMessage(id, -1, errorMessage, &size);
            display error message to user;

            if (provideOptionToReinitialize && user clicks to re-initialize MTS-ESP)
                reinitialize(); // (see below)
        }

     To re-initialize MTS-ESP, from addSource() or from an option offered by the plug-in (see the
     NOTE at the end of this section):

        void reinitialize()
        {
            // Reset everything, this plug-in's sources included, so they can all register again.

            // Check the default first, as when saving state, so that connectSources() only sets
            // it again if this plug-in still had it.
            int explicitDefaultId = MTS_Source_GetDefaultSourceId(false); // false ensures this returns -1 if no explicit default set
            bool mine = explicitDefaultId >= 0 && explicitDefaultId is one of this plug-in's assigned ids;
            savedDefaultId = mine ? explicitDefaultId : -1;

            MTS_Reinitialize();
            for each source i: assignedIds[i] = kMtsEspNoId;
            connectSources(); // (see below)
        }

     When the host sets state, and after re-initializing, connect every source with:

        void connectSources()
        {
            int index, error;
            if (MTS_RegisterSourcesWithSavedIds(count, savedIds, assignedIds, &index, &error))
            {
                char errorMessage[kMtsEspErrorMessageBufferSize];
                unsigned int size = sizeof(errorMessage);
                bool provideOptionToReinitialize =
                    MTS_GetErrorMessage(error, savedIds[index], errorMessage, &size);
                display error message to user;

                if (provideOptionToReinitialize && user clicks to re-initialize MTS-ESP)
                {
                    if (error == MTS_ESP_ERROR_ID_UNAVAILABLE)
                    {
                        // Only the slots holding saved ids these sources didn't get, as a crash
                        // may have left several. A slot one of them holds is left alone.
                        for each source i with savedIds[i] >= 0
                                && savedIds[i] isn't any of this plug-in's assignedIds:
                            MTS_ReinitializeSource(savedIds[i]);
                    }
                    else
                    {
                        // Everything, this plug-in's sources included, so they all register again.
                        MTS_Reinitialize();
                        for each source i: assignedIds[i] = kMtsEspNoId;
                    }
                    MTS_RegisterSourcesWithSavedIds(count, savedIds, assignedIds, &index, &error);
                }
            }

            for each source i:
            {
                bool connected = assignedIds[i] >= 0
                                 || assignedIds[i] == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB;
                if (connected)
                    Set tuning and name for source i from the plug-in's state;
                if (assignedIds[i] >= 0)
                    savedIds[i] = assignedIds[i];
            }

            // Restore the default saved in the state (see section 2), only if one of this
            // plug-in's sources holds that id. A duplicated plug-in's sources can't get their saved
            // ids, as the original holds them, so it leaves the default with the original.
            // Re-initializing the whole library clears the default, so it's set again here too.
            if (savedDefaultId >= 0 && one of this plug-in's assignedIds is savedDefaultId)
                MTS_SetDefaultSource(savedDefaultId);
        }

     When a host sets state, a plug-in technically only needs to de-register sources whose ids are
     not stored in the recalled state. Any unregistered ids in the state should be recalled with
     kMtsEspNoId as their counterpart assignedId before calling connectSources().

     To avoid multiple error messages displaying when setting state with more than one saved source
     id, MTS_RegisterSourcesWithSavedIds decides which problem, if any, to report. A source whose
     saved id was taken is only reported with crash detection disabled, as a crashed source may then
     be holding that id. Otherwise the source still has a connection, and a crashed source would
     have been reclaimed already. It never reports a saved id held by another of the plug-in's own
     sources.

     NOTE: these routines don't cover the case where a user loads a source plug-in which supports
     multiple sources and the process crashes before the DAW session is saved. On re-opening the
     DAW, default-following client plug-ins will connect to a stale source. Unfortunately this is
     difficult to detect without crash detection, unless it has happened 16 times and
     MTS_ESP_ERROR_NO_FREE_SLOT is returned. Therefore if crash detection is disabled it is
     advisable to provide an option to re-initialize MTS-ESP in a source plug-in even when no crash
     is detected via error codes (perhaps on a settings page/menu), which calls reinitialize()
     above.


     11. DEPRECATED MTS-ESP 1.X SUPPORT

     MTS_CanRegisterMaster, MTS_RegisterMaster, MTS_DeregisterMaster and
     MTS_Master_ShouldUpdateLibrary are kept for compatibility with plug-ins built with earlier
     versions of this API, pre-dating multi-source support, so that they still compile and run,
     however it is recommended to update your codebase to MTS_RegisterSource/MTS_DeregisterSource
     and MTS_Source_ShouldUpdateLibrary when building with this version.

     A source using the deprecated registration functions or built with an older version of this
     API keeps its single-source behavior. MTS_CanRegisterMaster returns false if any source is
     active and MTS_RegisterSource returns MTS_ESP_ERROR_LEGACY_SOURCE_ACTIVE while one is
     registered.

     Every setter below (MTS_SetNoteTunings, MTS_SetNoteTuning, MTS_SetScaleName,
     MTS_SetPeriodRatio, MTS_SetMapSize, MTS_SetMapStartKey, MTS_SetRefKey, MTS_FilterNote,
     MTS_ClearNoteFilter, MTS_SetMultiChannel, MTS_SetMultiChannelNoteTunings,
     MTS_SetMultiChannelNoteTuning, MTS_FilterNoteMultiChannel and MTS_ClearNoteFilterMultiChannel)
     shares its name with the equivalent function from earlier versions of this API but now takes
     an extra sourceId parameter that defaults to -1 when omitted, so a plug-in built against an
     earlier version of this API that called one of these functions still compiles unmodified and
     maintains its existing behavior.
     */

    // Register/de-register as a source. Registering claims the lowest free slot and returns the
    // assigned id (>=0) on success, or a negative MtsEspErrorCode (see section 1 above). NOTE:
    // these functions must not be called in the process thread as they may lock or make system
    // calls.
    extern int MTS_RegisterSource();
    extern void MTS_DeregisterSource(int sourceId);

    // Connect each of a plug-in's sources to its saved id, to be called when host sets state or
    // after the user manually re-initializes the MTS-ESP library. count must be in
    // [1, kMtsEspMaxSources]. savedIds holds each source's saved id, or -1 if it has none.
    // assignedIds holds each source's current state, which is the id it was assigned, an error code
    // if registration failed, or kMtsEspNoId if it hasn't attempted registering yet. It's updated
    // in place with each source's new id or an error code. Never pass -1 as an assignedId for a
    // source which isn't registered, as that's a registered id on an older single-source version of
    // the MTS-ESP dynamic library (MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB). Returns true if the
    // user should be told about a problem, in which case *sourceIndex and *error are set for
    // MTS_GetErrorMessage(*error, savedIds[*sourceIndex], ...).  See section 10 above for usage.
    extern bool MTS_RegisterSourcesWithSavedIds(int count, const int *savedIds, int *assignedIds,
                                                int *sourceIndex, int *error);

    // The same for a plug-in which only ever registers one source, see section 10 above. savedId is
    // the source's saved id, or -1 if it has none. *assignedId is its current state as above, and
    // is updated in place. Returns true if the user should be told about a problem, in which case
    // *error is set for MTS_GetErrorMessage(*error, savedId, ...).
    extern bool MTS_RegisterSourceWithSavedId(int savedId, int *assignedId, int *error);

    // Helper function for displaying an error message to the user if registration is unsuccessful.
    // Set savedSourceId to the saved id of the source the error is for, or -1 if it has none.
    // Output buffer size should be set to kMtsEspErrorMessageBufferSize. On return size is
    // set to the number of bytes written, including the terminating null byte, or 0 if nothing
    // written. The return value indicates whether the user should be offered the option to
    // re-initialize the MTS-ESP library when the error message is displayed. See section 10 above
    // for usage examples.
    extern bool MTS_GetErrorMessage(int errorCode, int savedSourceId, char *str, unsigned int *size);

    // Check if the process in which the source plug-in is running is using IPC for sharing MTS-ESP
    // tuning data.
    extern bool MTS_HasIPC();

    // Check if the MTS-ESP library is using IPC with crash detection enabled, the default, in which
    // case sources and clients left by a crashed process are reclaimed automatically. False if
    // disabled in MTS-ESP.conf, or if the installed library is too old to support it.
    extern bool MTS_HasCrashDetection();

    // Reset all source state in the MTS-ESP library, removing every source's connection. Clients in
    // live processes stay counted, unless crash detection is disabled in MTS-ESP.conf in which case
    // the client count is reset to zero. IMPORTANT: This is only intended to be called if IPC is in
    // use and only after the process in which the source plug-in is running crashes. NOTE: this
    // function must not be called in the process thread as it may lock or make system calls.
    extern void MTS_Reinitialize();

    // Scoped equivalent of MTS_Reinitialize(). Only resets the given source id, leaving any other
    // active sources untouched. Same crash-recovery and locking caveats as MTS_Reinitialize
    // apply. A sourceId of -1 means no specific slot, so does the same as MTS_Reinitialize.
    extern void MTS_ReinitializeSource(int sourceId);

    // Make this source the one that default-following or legacy non-id-aware clients follow. A
    // value of -1 will return MTS-ESP to its automatic choice of default, see section 2 above.
    // Returns false if sourceId is >= 0 but isn't currently a registered, active source. NOTE: this
    // function must not be called in the process thread as it may lock or make system calls.
    extern bool MTS_SetDefaultSource(int sourceId);

    // Returns the id of the default source. With resolveDefault true, this is the source that
    // default-following clients currently follow, or -1 if none is active. With it false, this is
    // the source explicitly set with MTS_SetDefaultSource, or -1 if the default is automatic, which
    // a plug-in uses to decide whether to save one of its own sources as the default (see section 10).
    extern int MTS_Source_GetDefaultSourceId(bool resolveDefault = true);

    // Returns the number of sources currently registered. Doesn't lock or make system calls, so it
    // can be polled. Returns 0 on an older single-source version of the MTS-ESP dynamic library,
    // even when a source is registered.
    extern int MTS_Source_GetNumRegisteredSources();

    // Check if the MTS-ESP dynamic library needs to be updated to use all features in this version
    // of the API.
    extern bool MTS_Source_ShouldUpdateLibrary();

    // Set a name to identify this source in a client-side source picker. Defaults to
    // "Source <id+1>" and can be changed at any time after registering. Name buffer size is 256.
    extern void MTS_SetSourceName(const char *name, int sourceId);

    // Returns the number of connected clients.
    extern int MTS_GetNumClients();

    // Lists the clients following a source. The names of up to maxNames named clients are copied to
    // names, and the number of named clients is returned, which may be more than maxNames.
    // *numUnnamed is set to the number of other clients following the source. NOTE: this function
    // must not be called in the process thread as it may lock or make system calls. See section 4
    // above for usage.
    extern int MTS_GetClientNames(char names[][kMtsEspClientNameSize], int maxNames, int *numUnnamed, int sourceId);

    // Returns a value which changes whenever the clients MTS_GetClientNames would list for any
    // source may have changed. Doesn't lock or make system calls, so it can be polled.
    extern int MTS_GetClientChangeCount();

    //----------------------------------------------------------------------------------------------

    // Source setters

    // Set the frequency for each MIDI note.
    extern void MTS_SetNoteTunings(const double *freqs, int sourceId = -1);
    extern void MTS_SetNoteTuning(double freq, char midinote, int sourceId = -1);

    // Set a scale name, so it can be displayed in clients or included in MTS sysex messages sent by
    // a client. Scale name buffer size is 1024.
    extern void MTS_SetScaleName(const char *name, int sourceId = -1);

    // Set the period ratio of the scale, e.g for a period of an octave supply 2.0. periodRatio must
    // be greater than 0.
    extern void MTS_SetPeriodRatio(double periodRatio, int sourceId = -1);

    // Supply information about how a scale is mapped to the MIDI note range.
    //  - Map size: the number of keys between each repetition of the mapped scale pattern, must be
    //    greater than 0.
    //  - Map start key: the key on which the map pattern starts. This could technically be any key
    //    at which the pattern repeats but would typically be the one at or nearest below the
    //    ref key.
    //  - Ref key: the key for which a frequency has been explicitly defined and from which the
    //    frequency of all other keys is established.
    // Negative values are invalid. If you do not wish to supply this information, or it is not
    // relevant for the current tuning, set -1 as the argument. This will indicate to client
    // plug-ins that they cannot use the queried values. Clients receive -1 in place of any invalid
    // value, including a map size of 0. Using these functions is optional and if you don't call
    // them at all clients will receive values of -1 by default.
    extern void MTS_SetMapSize(signed char size, int sourceId = -1);
    extern void MTS_SetMapStartKey(signed char key, int sourceId = -1);
    extern void MTS_SetRefKey(signed char key, int sourceId = -1);

    // Set a bitfield of flags (MtsEspSourceFlags, see MtsEspGlobals.h) giving clients extra
    // information about this source's tuning implementation: see section 6 above for usage.
    extern void MTS_SetSourceFlags(int flags, int sourceId);

    // Tell clients this source is bypassed, or no longer bypassed. While bypassed, clients get
    // the default 12-TET tuning, and get this source's tuning back when it's un-bypassed,
    // including anything set in the meantime. Returns false if the library doesn't support
    // bypassing, or sourceId isn't registered. See section 9 above for usage.
    extern bool MTS_SetSourceBypassed(bool bypassed, int sourceId);

    // Instruct clients to filter midi notes e.g. because they are not mapped to any scale steps.
    // Range for midichannel argument is [0-15], or -1 to apply filtering to all channels.
    extern void MTS_FilterNote(bool doFilter, char midinote, signed char midichannel, int sourceId = -1);

    // Set the whole note filter in one call. filter must point to an int32_t[kMtsEspNoteFilterSize]
    // array (see MtsEspGlobals.h): 64 ints representing 16 MIDI channels with 4 ints per channel
    // covering 128 notes (bit (midinote & 31) of int (midinote >> 5)).
    extern void MTS_SetNoteFilter(const int32_t *filter, int sourceId = -1);

    extern void MTS_ClearNoteFilter(int sourceId = -1);

    //----------------------------------------------------------------------------------------------

    // Multi-channel setters: optional set of functions for multi-channel tuning table. Range for
    // midichannel arguments is [0-15].

    // Set whether a specific MIDI channel is included in the multi-channel tuning table.
    extern void MTS_SetMultiChannel(bool set, signed char midichannel, int sourceId = -1);

    // Set the frequency for each MIDI note on a specific MIDI channel.
    extern void MTS_SetMultiChannelNoteTunings(const double *freqs, signed char midichannel, int sourceId = -1);
    extern void MTS_SetMultiChannelNoteTuning(double freq, char midinote, signed char midichannel, int sourceId = -1);

    // Instruct clients to filter midi notes on a specific MIDI channel.
    extern void MTS_FilterNoteMultiChannel(bool doFilter, char midinote, signed char midichannel, int sourceId = -1);

    // Set the whole note filter for a specific MIDI channel. filter must point to an
    // int32_t[kMtsEspNoteFilterChannelSize] array (see MtsEspGlobals.h): 4 ints representing 128
    // notes (bit (midinote & 31) of int (midinote >> 5)).
    extern void MTS_SetNoteFilterMultiChannel(const int32_t *filter, signed char midichannel, int sourceId = -1);

    extern void MTS_ClearNoteFilterMultiChannel(signed char midichannel, int sourceId = -1);

    //----------------------------------------------------------------------------------------------

    // Deprecated functions for MTS-ESP 1.x compatibility, see section 11 above.

    extern bool MTS_CanRegisterMaster();
    extern void MTS_RegisterMaster();
    extern void MTS_DeregisterMaster();
    extern bool MTS_Master_ShouldUpdateLibrary(); // calls MTS_Source_ShouldUpdateLibrary

#ifdef __cplusplus
}
#endif

#endif /* MtsEspSource_h */
