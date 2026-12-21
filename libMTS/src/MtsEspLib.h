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

#ifndef MtsEspLib__H
#define MtsEspLib__H

#include <stdint.h>
#if defined(__GNUC__)
#define MTS_ESP_EXPORT extern "C" __attribute__((visibility("default")))
#define WINAPI
#else
#define MTS_ESP_EXPORT extern "C" __declspec(dllexport)
#ifdef _WIN64
#define WINAPI __stdcall
#else
#define WINAPI __cdecl
#endif
#endif

// clang-format off

MTS_ESP_EXPORT int MTS_GetVersionNumber();
MTS_ESP_EXPORT bool WINAPI MTS_HasSource();
MTS_ESP_EXPORT bool WINAPI MTS_HasMaster(); // legacy MTS-ESP 1.x support, calls MTS_HasSource()

// Source register/default
MTS_ESP_EXPORT int WINAPI MTS_RegisterSource();
MTS_ESP_EXPORT void WINAPI MTS_DeregisterSource(int sourceId);
MTS_ESP_EXPORT void WINAPI MTS_RegisterSourcesWithSavedIds(int count, const int *savedIds, int *assignedIds);
MTS_ESP_EXPORT bool WINAPI MTS_HasIPC();
MTS_ESP_EXPORT bool WINAPI MTS_HasCrashDetection();
MTS_ESP_EXPORT void WINAPI MTS_Reinitialize();
MTS_ESP_EXPORT void WINAPI MTS_ReinitializeSource(int sourceId);
MTS_ESP_EXPORT bool WINAPI MTS_SetDefaultSource(int sourceId);
MTS_ESP_EXPORT int WINAPI MTS_GetDefaultSourceId(bool resolveDefault);
MTS_ESP_EXPORT void WINAPI MTS_SetSourceName(const char *name, int sourceId);
MTS_ESP_EXPORT int WINAPI MTS_GetNumClients();
MTS_ESP_EXPORT int WINAPI MTS_GetClientNames(int sourceId, char *names, int maxNames, int *numUnnamed); // sourceId == -1 accepted here and resolves to the current default source
MTS_ESP_EXPORT int WINAPI MTS_GetClientChangeCount();

// Source setters, taking explicit valid source id in range [0, 15]
MTS_ESP_EXPORT void WINAPI MTS_SetNoteTuningsWithId(const double *freqs, int sourceId);
MTS_ESP_EXPORT void WINAPI MTS_SetNoteTuningWithId(double freq, char midinote, int sourceId);
MTS_ESP_EXPORT void WINAPI MTS_SetScaleNameWithId(const char *name, int sourceId);
MTS_ESP_EXPORT void WINAPI MTS_SetPeriodRatioWithId(double periodRatio, int sourceId);
MTS_ESP_EXPORT void WINAPI MTS_SetMapSizeWithId(signed char size, int sourceId);
MTS_ESP_EXPORT void WINAPI MTS_SetMapStartKeyWithId(signed char key, int sourceId);
MTS_ESP_EXPORT void WINAPI MTS_SetRefKeyWithId(signed char key, int sourceId);
MTS_ESP_EXPORT void WINAPI MTS_SetSourceFlagsWithId(int flags, int sourceId);
MTS_ESP_EXPORT void WINAPI MTS_FilterNoteWithId(bool doFilter, char midinote, signed char midichannel, int sourceId);
MTS_ESP_EXPORT void WINAPI MTS_SetNoteFilterWithId(const int32_t *filter, int sourceId);
MTS_ESP_EXPORT void WINAPI MTS_ClearNoteFilterWithId(int sourceId);
MTS_ESP_EXPORT void WINAPI MTS_SetMultiChannelWithId(bool set, signed char midichannel, int sourceId);
MTS_ESP_EXPORT void WINAPI MTS_SetMultiChannelNoteTuningsWithId(const double *freqs, signed char midichannel, int sourceId);
MTS_ESP_EXPORT void WINAPI MTS_SetMultiChannelNoteTuningWithId(double freq, char midinote, signed char midichannel, int sourceId);
MTS_ESP_EXPORT void WINAPI MTS_FilterNoteMultiChannelWithId(bool doFilter, char midinote, signed char midichannel, int sourceId);
MTS_ESP_EXPORT void WINAPI MTS_SetNoteFilterMultiChannelWithId(const int32_t *filter, signed char midichannel, int sourceId);
MTS_ESP_EXPORT void WINAPI MTS_ClearNoteFilterMultiChannelWithId(signed char midichannel, int sourceId);
MTS_ESP_EXPORT bool WINAPI MTS_SetSourceBypassedWithId(bool bypassed, int sourceId);

// Source legacy MTS-ESP 1.x support
MTS_ESP_EXPORT bool WINAPI MTS_CanRegisterMaster();
MTS_ESP_EXPORT void WINAPI MTS_RegisterMaster(void *unused = 0);
MTS_ESP_EXPORT void WINAPI MTS_DeregisterMaster();
MTS_ESP_EXPORT void WINAPI MTS_SetNoteTunings(const double *freqs);
MTS_ESP_EXPORT void WINAPI MTS_SetNoteTuning(double freq, char midinote);
MTS_ESP_EXPORT void WINAPI MTS_SetScaleName(const char *name);
MTS_ESP_EXPORT void WINAPI MTS_SetPeriodRatio(double periodRatio);
MTS_ESP_EXPORT void WINAPI MTS_SetMapSize(signed char size);
MTS_ESP_EXPORT void WINAPI MTS_SetMapStartKey(signed char key);
MTS_ESP_EXPORT void WINAPI MTS_SetRefKey(signed char key);
MTS_ESP_EXPORT void WINAPI MTS_FilterNote(bool doFilter, char midinote, signed char midichannel = -1);
MTS_ESP_EXPORT void WINAPI MTS_SetNoteFilter(const int32_t *filter);
MTS_ESP_EXPORT void WINAPI MTS_ClearNoteFilter();
MTS_ESP_EXPORT void WINAPI MTS_SetMultiChannel(bool set, signed char midichannel);
MTS_ESP_EXPORT void WINAPI MTS_SetMultiChannelNoteTunings(const double *freqs, signed char midichannel);
MTS_ESP_EXPORT void WINAPI MTS_SetMultiChannelNoteTuning(double freq, char midinote, signed char midichannel);
MTS_ESP_EXPORT void WINAPI MTS_FilterNoteMultiChannel(bool doFilter, char midinote, signed char midichannel);
MTS_ESP_EXPORT void WINAPI MTS_SetNoteFilterMultiChannel(const int32_t *filter, signed char midichannel);
MTS_ESP_EXPORT void WINAPI MTS_ClearNoteFilterMultiChannel(signed char midichannel);
MTS_ESP_EXPORT void WINAPI MTS_SetMasterBypassed(bool bypassed);
// Client
MTS_ESP_EXPORT void WINAPI MTS_RegisterClient();
MTS_ESP_EXPORT void WINAPI MTS_DeregisterClient();
MTS_ESP_EXPORT int WINAPI MTS_RegisterClientEntry();
MTS_ESP_EXPORT void WINAPI MTS_DeregisterClientEntry(int handle);
MTS_ESP_EXPORT void WINAPI MTS_SetClientName(int handle, const char *name);
MTS_ESP_EXPORT void WINAPI MTS_SetClientSourceId(int handle, int sourceId, int deregistrationCount);
MTS_ESP_EXPORT int WINAPI MTS_GetNumRegisteredSources();
MTS_ESP_EXPORT int WINAPI MTS_GetRegisteredSourceIds(int *outIds, int maxCount);
MTS_ESP_EXPORT const char * WINAPI MTS_GetSourceName(int sourceId); // sourceId == -1 accepted here and resolves to the current default source
MTS_ESP_EXPORT bool WINAPI MTS_HasLegacySource();
MTS_ESP_EXPORT bool WINAPI MTS_HasSourceWithId(int sourceId);
MTS_ESP_EXPORT int WINAPI MTS_GetSourceDeregistrationCount(int sourceId);

// Client getters, query default source, provide legacy MTS-ESP 1.x support
MTS_ESP_EXPORT const double * WINAPI MTS_GetTuningTable();
MTS_ESP_EXPORT const char * WINAPI MTS_GetScaleName();
MTS_ESP_EXPORT double WINAPI MTS_GetPeriodRatio();
MTS_ESP_EXPORT signed char WINAPI MTS_GetMapSize();
MTS_ESP_EXPORT signed char WINAPI MTS_GetMapStartKey();
MTS_ESP_EXPORT signed char WINAPI MTS_GetRefKey();
MTS_ESP_EXPORT bool WINAPI MTS_ShouldFilterNote(char midinote, signed char midichannel);
MTS_ESP_EXPORT bool WINAPI MTS_UseMultiChannelTuning(signed char midichannel);
MTS_ESP_EXPORT const double * WINAPI MTS_GetMultiChannelTuningTable(signed char midichannel);
MTS_ESP_EXPORT bool WINAPI MTS_ShouldFilterNoteMultiChannel(char midinote, signed char midichannel);
MTS_ESP_EXPORT int WINAPI MTS_GetNotifyKeyForRetuning();
MTS_ESP_EXPORT bool WINAPI MTS_MasterIsBypassed();

// Multi-source client getters, taking an explicit source id in range [0, 15], or -1 to resolve to
// the current default source
MTS_ESP_EXPORT const double * WINAPI MTS_GetTuningTableWithId(int sourceId);
MTS_ESP_EXPORT const char * WINAPI MTS_GetScaleNameWithId(int sourceId);
MTS_ESP_EXPORT double WINAPI MTS_GetPeriodRatioWithId(int sourceId);
MTS_ESP_EXPORT signed char WINAPI MTS_GetMapSizeWithId(int sourceId);
MTS_ESP_EXPORT signed char WINAPI MTS_GetMapStartKeyWithId(int sourceId);
MTS_ESP_EXPORT signed char WINAPI MTS_GetRefKeyWithId(int sourceId);
MTS_ESP_EXPORT bool WINAPI MTS_ShouldFilterNoteWithId(char midinote, signed char midichannel, int sourceId);
MTS_ESP_EXPORT bool WINAPI MTS_UseMultiChannelTuningWithId(signed char midichannel, int sourceId);
MTS_ESP_EXPORT const double * WINAPI MTS_GetMultiChannelTuningTableWithId(signed char midichannel, int sourceId);
MTS_ESP_EXPORT bool WINAPI MTS_ShouldFilterNoteMultiChannelWithId(char midinote, signed char midichannel, int sourceId);
MTS_ESP_EXPORT int WINAPI MTS_GetNotifyKeyForRetuningWithId(int sourceId);
MTS_ESP_EXPORT int WINAPI MTS_GetSourceFlagsWithId(int sourceId);
MTS_ESP_EXPORT bool WINAPI MTS_IsSourceBypassedWithId(int sourceId);

#endif /* MtsEspLib__H */
