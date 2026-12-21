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

#ifndef MtsEspClient_h
#define MtsEspClient_h

#include "../include/MtsEspGlobals.h"

#ifdef __cplusplus
extern "C"
{
#endif

    /*
     Steps for using the MTS-ESP client API to add microtuning support to a plug-in. Steps 1 and 2
     are required, however it is recommended to include further steps when integrating:


     1. REQUIRED: Register and de-register a plug-in instance as a client with MTS-ESP. On startup
     in the plug-in constructor call:

        MTSClient *client = MTS_RegisterClient();

     Store the returned MTSClient pointer to supply when calling other MTS-ESP client API functions.
     On shutdown in the plug-in destructor call:

        MTS_DeregisterClient(client);

     It's also recommended to give the client a name, so that a source can show the user which
     clients are following it. Typically this is the name of your plug-in:

        MTS_SetClientName(client, "Plug-in Name");

     The name can be changed at any time, e.g. to add the name of the track the plug-in is on if the
     host supplies it. Names longer than kMtsEspClientNameSize - 1 bytes are truncated.

     NOTE: MTS_RegisterClient, MTS_DeregisterClient and MTS_SetClientName must not be called from
     the process thread as they may lock or make system calls.


     2. REQUIRED: Query retuning when a note-on message is received and adjust tuning accordingly.
     When given a note call:

        double freq = MTS_NoteToFrequency(client, midinote, midichannel);
     OR
        double retune_semitones = MTS_RetuningInSemitones(client, midinote, midichannel);
     OR
        double retune_ratio = MTS_RetuningAsRatio(client, midinote, midichannel);

     MIDI channel arguments should use the range [0,15] however if you don’t know the MIDI channel,
     use -1 (see step 6 for more on MIDI channels).


     3. RECOMMENDED: Continuously query retuning while a note is held, allowing tuning to change
     along the flight of a note. This can be done at the start of each process block.


     4. RECOMMENDED: Provide an option to the user to select whether tuning is queried at note-on
     only, as in step 2, or continuously, as in step 3. There are creative and practical advantages
     to both, depending on the use case, and offering an option to the user will provide the most
     useful MTS-ESP integration. If not offering such an option, continuous retuning should be
     preferred over note-on only retuning.


     5. RECOMMENDED: Query whether a note should be sounded when a note-on message is received. The
     Scala .kbm keyboard mapping format allows for MIDI keys to be unmapped, i.e. no frequency
     specified for them, and the MTS-ESP library supports this too. You can query whether a note is
     unmapped and should be ignored with:

        bool should_ignore_note = MTS_ShouldFilterNote(client, midinote, midichannel);

     If this returns true, ignore the note-on and don’t play anything. Calling this function is
     recommended but optional and a valid value for frequency/retuning will be returned for an
     unmapped note. MIDI channel arguments should use the range [0,15] however if you don’t know the
     MIDI channel, use -1.


     6. RECOMMENDED: Always supply a MIDI channel when querying retuning or note filtering. Doing so
     allows your plug-in to use multi-channel tuning tables, useful for microtonal MIDI controllers
     with more than 128 keys or working with large scales. Even if multi-channel tables are not in
     use, a source may still make use of channel-specific note filtering for functions such as key
     switches to change tuning. If your plug-in supports MPE and has a switch for enabling MPE
     support, it is recommended to NOT supply a MIDI channel if MPE is enabled. Likewise if the
     plug-in uses multiple channels for any other purpose e.g. multitimbrality.


     7. RECOMMENDED: If you are adding MTS-ESP support to a plug-in that already has some kind of
     microtuning support, e.g. loading .scl or .tun files, let the local tuning automatically
     override MTS-ESP, or provide an option for MTS-ESP retuning to be explicitly disabled. This
     affords a user the option to use a local tuning table for a specific plug-in instance.


     8. RECOMMENDED: Support multiple sources. MTS-ESP allows up to 16 sources. This may be a single
     plug-in which provides multiple tunings, or multiple source plug-in instances. One source is
     always set as the default and a client will transparently follow it once registered. The user
     may change which source is the default at any time.

     Provide the user with a list of active sources using:

        int ids[kMtsEspMaxSources];
        int num_registered_sources = MTS_GetRegisteredSourceIds(ids, kMtsEspMaxSources);
        for each id:
        {
            MTS_GetSourceName(id) can be used to display it;
            bool check_item = id == MTS_GetSourceId(client);
        }

     An option to follow the default source should also be added to a source picker, calling
     MTS_SetSourceId(-1). Only show a source picker when a choice is actually possible:

        bool show_picker = MTS_GetNumRegisteredSources() > 0 && !MTS_HasLegacySource();

     MTS_HasLegacySource returns true while a source built with, or registered using, the
     deprecated MTS-ESP 1.x API is connected. It blocks any other source from registering and
     doesn't supply a name.

     NOTE: MTS_GetRegisteredSourceIds must not be called from the process thread as it may lock
     or make system calls. MTS_GetNumRegisteredSources doesn't, so it can be polled. Both return 0
     on an older single-source version of the MTS-ESP dynamic library, even when a source is
     connected, as there are no ids to choose from. Use MTS_HasSource to check whether the client
     is connected to a source.

     If the user picks a specific source call

        MTS_SetSourceId(client, sourceId);

     Save the source id with your plug-in's state and recall it when the host sets state so that it
     connects to the correct source when re-loading a DAW session. Supply -1 to return to
     following the default source. All other client API calls work unchanged once a client is bound
     to a specific id. If that source isn't present in the current session, the client behaves as if
     disconnected (falling back to its local 12-TET/MTS SysEx table) until a source with that id
     registers. If the source a client is bound to subsequently de-registers, the client
     automatically reverts to following the default source and MTS_GetSourceId returns -1. A
     source moving to another id as a DAW session loads doesn't count as de-registering, so the
     client keeps waiting for a source with its id. Nor does a source left by a crash being cleared,
     either automatically or by the user re-initializing MTS-ESP, so the client reconnects when its
     source returns. A specific id can't be followed on an older single-source version of the
     MTS-ESP dynamic library, so MTS_GetSourceId also returns -1 there.


     9. RECOMMENDED: Offer an option to apply tuning to pitch expression where a plug-in supports
     per-note pitch bend (e.g. via MPE, or via VST3 or CLAP note expressions). Pitch bend is
     typically applied as a semitone offset, however this may not produce expected behavior when
     using alternative tunings with MPE controllers which use horizontal position to control pitch,
     or when editing pitch expression in a piano roll, where it may be preferable to use the
     intervals between keys when bending. A helper function is provided which returns a retuned
     pitch expression value:

        pitchExpressionSemitones = MTS_RetunePitchExpression(client, midinote, mpeEnabled ? -1 : midichannel, pitchExpressionSemitones);

     Update the pitch expression value with that returned before calculating pitch. midichannel
     should be set to -1 if using MPE, however it can be supplied if using VST3 or CLAP note
     expressions. This function respects note filtering so ideally the plug-in should also support
     it (see section 5). NOTE: this should only be implemented when a plug-in continuously queries
     tuning while notes are sounding (see section 3). If a plug-in only queries tuning at note-on,
     retuning pitch expression should be skipped.


     10. OPTIONAL: Add support for MIDI Tuning Standard (or MTS, from the MIDI specification) SysEx
     messages to your plug-in. When not connected to an MTS-ESP source plug-in, these can be used to
     retune it instead, providing microtuning support even when MTS-ESP is not in use. When a SysEx
     message is received, call:

        MTS_ParseMIDIData(client, buffer, len); // if buffer is signed char *
     OR
        MTS_ParseMIDIDataU(client, buffer, len); // if buffer is unsigned char *

     These will update a local tuning table which is used when querying retuning as in steps 2 and
     3. Check whether a valid MTS SysEx message has been received with:

        bool MTS_SysEx_received = MTS_HasReceivedMTSSysEx(client);


     11. OPTIONAL: If you want to display to the user whether the plug-in is "connected" to an
     MTS-ESP source plug-in, call:

        bool has_source = MTS_HasSource(client);

     To also show whether that source is bypassed, call:

        bool bypassed = MTS_SourceIsBypassed(client);

     While its source is bypassed, the client gets 12-TET, not its local tuning, and MTS_HasSource
     stays true.


     12. OPTIONAL: It is possible to query the name of the current scale. This function is
     necessarily supplied for the case where a client is sending MTS SysEx messages, however it can
     be used to display the current scale name to the user on your UI too:

        const char *name = MTS_GetScaleName(client);


     13. OPTIONAL: After registering, let the user know if they have an older version of the MTS-ESP
     dynamic library installed which may not support some features in this version of the API:

        bool should_update = MTS_Client_ShouldUpdateLibrary();

     The latest version of the MTS-ESP dynamic library will always be backward compatible with
     clients built with an older version of the API. Users can update with the installers at
     https://github.com/ODDSound/MTS-ESP/releases/latest.


     14. OPTIONAL: To avoid re-querying retuning for every sounding note on every processing block
     (see step 3), you can instead check once per block whether the tuning has changed at all since
     the last check, and only re-query per-note retuning when it has:

        bool tuning_changed = MTS_HasTuningChanged(client);

     This returns true if any of the following change: any entry in the tuning table (including
     multi-channel tables), period ratio, map start key, map size, reference key or multi-channel
     tables in use. It also returns true on the first call and whenever the client connects to or
     disconnects from a source. It will not return true if note filtering changes. When not
     connected to a source, this function can still be used to test whether the local tuning table
     has been updated via an MTS SysEx message.


     15. OPTIONAL: A source may optionally supply a bitfield of flags giving extra information about
     the current tuning. These may help optimize tuning implementation in a client, for example
     indicating whether continuously querying tuning while a note is sounding can be skipped, or
     whether the tuning table is sorted monotonically. Query it with:

        int flags = MTS_GetSourceFlags(client);

     The available flags are defined in the MtsEspSourceFlags enum in MtsEspGlobals.h. Check
     MTS_ESP_FLAGS_VALID is set before relying on any of the others as a source is not guaranteed
     to supply flags (in particular if it was built against an older version of this API).


     16. EXTRAS: Helper functions are available which return the MIDI note whose pitch is nearest a
     given frequency. The MIDI note returned is guaranteed to be mapped, unless the source has
     filtered every note, in which case the nearest note is returned anyway. If you intend to
     generate a note-on message using the returned note number, you may already know which MIDI
     channel it will be sent on, in which case you must specify this in the call, else the client
     library can prescribe a channel for you. This is done so that multi-channel mapping and note
     filtering can be respected. See below for further details.
     */

    // Opaque datatype for MTS-ESP client.
    typedef struct MTSClient MTSClient;

    // Register/de-register as a client. Typically called from the plug-in constructor and destructor.
    // NOTE: these functions must not be called from the process thread as they may lock or make
    // system calls.
    extern MTSClient *MTS_RegisterClient();
    extern void MTS_DeregisterClient(MTSClient *client);

    // Set a name to identify this client in a source's list of the clients following it, see
    // section 1 above. Names longer than kMtsEspClientNameSize - 1 bytes are truncated. NOTE: this
    // function must not be called from the process thread as it may lock or make system calls.
    extern void MTS_SetClientName(MTSClient *client, const char *name);

    // Check if the client is currently connected to a source plug-in.
    extern bool MTS_HasSource(MTSClient *client);
    extern bool MTS_HasMaster(MTSClient *client); // deprecated, provided for legacy MTS-ESP 1.x support, calls MTS_HasSource

    // Check if the source the client is connected to is bypassed, e.g. to show this to the user.
    // While it is, the client gets 12-TET from it, not its local tuning, and MTS_HasSource stays
    // true. Returns false with no source, or if the library doesn't support bypassing.
    extern bool MTS_SourceIsBypassed(MTSClient *client);

    // Check if the MTS-ESP dynamic library needs to be updated to use all features in this version
    // of the API.
    extern bool MTS_Client_ShouldUpdateLibrary();

    //----------------------------------------------------------------------------------------------

    // Client getters

    // Returns true if note should not be played. MIDI channel argument should be included if
    // possible (0-15), else set to -1.
    extern bool MTS_ShouldFilterNote(MTSClient *client, char midinote, signed char midichannel);

    // Retuning a midi note. Pick the version that makes your life easiest! MIDI channel argument
    // should be included if possible (0-15), else set to -1.
    extern double MTS_NoteToFrequency(MTSClient *client, char midinote, signed char midichannel);
    extern double MTS_RetuningInSemitones(MTSClient *client, char midinote, signed char midichannel);
    extern double MTS_RetuningAsRatio(MTSClient *client, char midinote, signed char midichannel);

    // Returns the name of the current scale.
    extern const char *MTS_GetScaleName(MTSClient *client);

    // Returns the period of the current scale, or 2.0 (12 semitones) if not supplied by a source or
    // if the value supplied is invalid (<= 0).
    extern double MTS_GetPeriodRatio(MTSClient *client);
    extern double MTS_GetPeriodSemitones(MTSClient *client);

    // Query information about keyboard mapping.
    // NOTE: these functions return -1 if the information has not been supplied by a source, or if
    // the value supplied is invalid. The return value must therefore be checked for -1 before being
    // used. They never return any other negative value, and map size is never 0.
    extern signed char MTS_GetMapSize(MTSClient *client);
    extern signed char MTS_GetMapStartKey(MTSClient *client);
    extern signed char MTS_GetRefKey(MTSClient *client);

    // Returns a bitfield of flags (MtsEspSourceFlags, see MtsEspGlobals.h) giving extra information
    // about the current tuning. When not connected to a source, they describe the local table. See
    // section 15 above for usage.
    extern int MTS_GetSourceFlags(MTSClient *client);

    //----------------------------------------------------------------------------------------------

    // Multi-source support: see section 8 above for usage.

    // Bind this client to a specific source id (range [0, 15]) or set to -1 to follow whichever
    // source is currently set as the default. If the bound source later de-registers, the client
    // reverts to following the default source.
    extern void MTS_SetSourceId(MTSClient *client, int sourceId);

    // Returns the id this client is currently bound to, or -1 if following the default source.
    extern int MTS_GetSourceId(MTSClient *client);

    // Returns the id of the currently resolved default source, or -1 if none is active.
    extern int MTS_GetDefaultSourceId();

    // Enumerate the sources currently registered for a source-picker UI. Returns the number of ids
    // written to outIds (up to maxCount). NOTE: MTS_GetRegisteredSourceIds must not be called from
    // the process thread as it may lock or make system calls. Both return 0 on an older
    // single-source version of the MTS-ESP dynamic library. Use MTS_HasSource to check for a
    // source.
    extern int MTS_GetNumRegisteredSources();
    extern int MTS_GetRegisteredSourceIds(int *outIds, int maxCount);

    // Returns the name for a specific source id, for display in a source picker. Pass -1 to
    // return the name of the currently resolved default source. Returns an empty string for a
    // source registered with the deprecated MTS-ESP 1.x API, as it cannot provide a name.
    extern const char *MTS_GetSourceName(int sourceId);

    // Returns true if a source registered with the deprecated MTS-ESP 1.x API is connected. It
    // blocks every other source, so don't offer a source picker while it's there. If an older
    // single-source version of the MTS-ESP dynamic library is installed, this returns true whenever
    // a source is connected. Safe to call from the process thread.
    extern bool MTS_HasLegacySource();

    // Returns the scale name for a specific source id, can also optionally be displayed in a
    // source picker.
    extern const char *MTS_GetScaleNameWithId(int sourceId);

    //----------------------------------------------------------------------------------------------

    // MTS SysEx Support: see section 10 above for usage.

    // Parse incoming MIDI data to update local tuning. All formats of MTS SysEx message accepted.
    // Returns true if MTS SysEx message successfully parsed.
    extern bool MTS_ParseMIDIDataU(MTSClient *client, const unsigned char *buffer, int len);
    extern bool MTS_ParseMIDIData(MTSClient *client, const signed char *buffer, int len);

    // Check if the client has received any valid MTS SysEx messages and will use local tuning if
    // not connected to a source plug-in.
    extern bool MTS_HasReceivedMTSSysEx(MTSClient *client);

    //----------------------------------------------------------------------------------------------

    // Helpers

    // Check if there have been any tuning changes since the last call to this function. See section
    // 14 above for usage.
    extern bool MTS_HasTuningChanged(MTSClient *client);

    // MTS_FrequencyToNote is a helper function returning the note number whose pitch is closest
    // to the supplied frequency. Two versions are provided. The first is for the simplest case:
    // supply a frequency and get a note number back. If you intend to use the returned note number
    // to generate a note-on message on a specific, pre-determined MIDI channel, set the midichannel
    // argument to the destination channel (0-15), else set to -1. If a MIDI channel is supplied,
    // the corresponding multi-channel tuning table will be queried if in use, else multi-channel
    // tables are ignored. Filtered notes are never returned, unless every note is filtered, in
    // which case the nearest note is returned regardless.
    extern char MTS_FrequencyToNote(MTSClient *client, double freq, signed char midichannel);
    // Use the second version if you intend to use the returned note number to generate a note-on
    // message and where you have the possibility to send it on any MIDI channel. The midichannel
    // argument is a pointer to a char which will receive the MIDI channel on which the note message
    // should be sent (0-15). Multi-channel tuning tables are queried if in use.
    extern char MTS_FrequencyToNoteAndChannel(MTSClient *client, double freq, signed char *midichannel);

    // Helper function to apply tuning to pitch bend. MIDI channel argument should only be
    // supplied if not using MPE (0-15), else set to -1. See section 9 above for usage.
    double MTS_RetunePitchExpression(MTSClient *client, char midinote, signed char midichannel, double semitonesIn);

#ifdef __cplusplus
}
#endif

#endif /* MtsEspClient_h */
