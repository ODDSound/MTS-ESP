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

#ifndef MtsEspGlobals_h
#define MtsEspGlobals_h

#include "version.h"

static const int kMtsEspMaxSources = 16;

// The assigned id to pass to MTS_RegisterSourcesWithSavedIds in the source API for a source which
// hasn't already attempted registration.
static const int kMtsEspNoId = -1000;

// Size of string buffer that should be passed to MTS_GetErrorMessage in the source API.
static const unsigned int kMtsEspErrorMessageBufferSize = 512;

// Size of a client name, including the terminating null byte. A longer name given to
// MTS_SetClientName in the client API is truncated. MTS_GetClientNames in the source API fills
// buffers of this size.
static const int kMtsEspClientNameSize = 128;

// Number of int32_t values expected by MTS_SetNoteFilter in the source API. Note filter is stored
// as a 16 x 4 array of 32-bit bitfields, one 4-int row per MIDI channel, 128 notes per row
// (bit (midinote & 31) of int (midinote >> 5)).
static const int kMtsEspNoteFilterSize = 64;

// Number of int32_t values expected by MTS_SetNoteFilterMultiChannel in the source API.
static const int kMtsEspNoteFilterChannelSize = 4;

// Bitfield flags that a source can set (via MTS_SetSourceFlags) to give clients extra
// information about the current tuning, potentially helping it to optimize its own implementation.
enum MtsEspSourceFlags
{
    // Must be set by a source for a client to rely on any of the other flags below. A client will
    // see 0 if a source doesn't implement this or was built with an older version of the API.
    MTS_ESP_FLAGS_VALID = 1 << 0,

    // Set if tuning may change in real-time and clients are expected to keep re-querying retuning
    // while a note is sounding, not just at note-on.
    MTS_ESP_FLAGS_IS_DYNAMIC = 1 << 1,

    // Set if the tuning is derived from a single repeating interval pattern. Clients only see this
    // flag if valid values for map size and start key have been provided. Otherwise it's
    // automatically cleared. A source can change these values between calls, so clients should
    // always check values returned by MTS_GetMapSize and MTS_GetMapStartKey regardless of whether
    // this is set.
    MTS_ESP_FLAGS_IS_PERIODIC = 1 << 2,

    // Set if every frequency in the tuning table is greater than or equal to the one below it. This
    // flag applies to any multi-channel tables in use too. If any table is not monotonic, this flag
    // should not be set.
    MTS_ESP_FLAGS_IS_MONOTONIC = 1 << 3,

    // Should only be set alongside MTS_ESP_FLAGS_IS_MONOTONIC. Indicates that every frequency is
    // less than or equal to the one below it, i.e. the tuning table is sorted in descending rather
    // than ascending order.
    MTS_ESP_FLAGS_IS_INVERTED = 1 << 4,

    // Set automatically when a source calls MTS_SetMultiChannel, no need to set it explicitly
    // when calling MTS_SetSourceFlags. Indicates to a client whether multi-channel tables are in
    // use.
    MTS_ESP_FLAGS_IS_MULTI_CHANNEL = 1 << 5
};

// Negative values returned by the source registration API calls (MTS_RegisterSource,
// MTS_RegisterSourceWithSavedId and MTS_RegisterSourcesWithSavedIds). A successful registration
// gives a non-negative source id in [0, 15], so callers should compare against these constants only
// when it's negative. NOTE: a value of -1 is also valid (see below).
enum MtsEspErrorCode
{
    // Registration successful however an older version of the MTS-ESP dynamic library is installed
    // which doesn't support multiple sources, no further sources may register. This source id (-1)
    // should still be stored with plug-in state, recalled when the host sets state and supplied
    // when setting tuning data.
    MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB = -1,

    // The MTS-ESP dynamic library isn't loaded or installed, symbols could not be resolved.
    MTS_ESP_ERROR_LIBRARY_NOT_LOADED = -2,

    // Every slot is already in use.
    MTS_ESP_ERROR_NO_FREE_SLOT = -3,

    // An older version of the MTS-ESP dynamic library is installed which doesn't support multiple
    // sources and another source is already in use.
    MTS_ESP_ERROR_SINGLE_SOURCE_LIB_UNAVAILABLE = -4,

    // Internal error: the library's shared data segment isn't available. Should not normally occur
    // as it would mean the library failed to initialize (shared memory setup failed and the local
    // fallback allocation also failed).
    MTS_ESP_ERROR_NOT_INITIALIZED = -5,

    // A source built with an older version of this API, or registered using the deprecated
    // MTS_RegisterMaster function, is in use. It must be the only source, so no other may register.
    MTS_ESP_ERROR_LEGACY_SOURCE_ACTIVE = -6,

    // The codes below relate to restoring saved ids and are never returned by MTS_RegisterSource.

    // The saved source id is already claimed by another source. Only reported to the user when
    // crash detection is disabled, as the source is still connected with a different id.
    MTS_ESP_ERROR_ID_UNAVAILABLE = -7,

    // The saved source id is outside the accepted range [-1, 15].
    MTS_ESP_ERROR_INVALID_ID = -8,

    // An older version of the MTS-ESP dynamic library is installed which doesn't support multiple
    // sources, and another of this plug-in's sources is using it. Given by
    // MTS_RegisterSourcesWithSavedIds. A plug-in adding a source with MTS_RegisterSource should
    // use it in place of MTS_ESP_ERROR_SINGLE_SOURCE_LIB_UNAVAILABLE when one of its own sources
    // has the id MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB, see section 10 in the source API.
    MTS_ESP_ERROR_SINGLE_SOURCE_LIB_IN_USE_BY_PLUGIN = -9
};

#endif /* MtsEspGlobals_h */
