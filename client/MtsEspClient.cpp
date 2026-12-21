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

#include "MtsEspClient.h"
#include <float.h>
#include <math.h>
#include <stdint.h>
#if defined(WIN32) || defined(_WIN32) || defined(__WIN32__) || defined(__NT__) || defined(__TOS_WIN__) || defined(_MSC_VER)
#define MTS_ESP_WIN
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
typedef HRESULT(WINAPI *SHGetKnownFolderPathFunc)(const GUID *, DWORD, HANDLE, PWSTR *);
typedef void(WINAPI *CoTaskMemFreeFunc)(LPVOID);
typedef LONG(WINAPI *RegOpenKeyExWFunc)(HKEY, LPCWSTR, DWORD, REGSAM, PHKEY);
typedef LONG(WINAPI *RegQueryValueExWFunc)(HKEY, LPCWSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
typedef LONG(WINAPI *RegCloseKeyFunc)(HKEY);

// Writes the Common Files folder this process should use to buffer, which holds MAX_PATH
// characters, returning false if it can't be found. Shell32 and Ole32 are only used if the host has
// already loaded them, as this runs while the plug-in is loading, so a host that hasn't falls back
// to the registry through Kernel32, which every process has loaded. A 32-bit process reads the
// 32-bit view of the registry, so like SHGetKnownFolderPath it gets the (x86) folder. The client,
// source and library files each have a copy of this.
static bool mtsEspGetCommonFilesFolder(WCHAR *buffer)
{
    buffer[0] = L'\0';
    SHGetKnownFolderPathFunc getKnownFolderPath = 0;
    CoTaskMemFreeFunc coTaskMemFree = 0;
    HMODULE shell32Module = GetModuleHandleW(L"Shell32.dll");
    HMODULE ole32Module = GetModuleHandleW(L"Ole32.dll");
    if (shell32Module)
        getKnownFolderPath = (SHGetKnownFolderPathFunc)GetProcAddress(shell32Module, "SHGetKnownFolderPath");
    if (ole32Module)
        coTaskMemFree = (CoTaskMemFreeFunc)GetProcAddress(ole32Module, "CoTaskMemFree");
    if (getKnownFolderPath && coTaskMemFree)
    {
        const GUID FOLDERID_ProgramFilesCommonGUID = {0xF7F1ED05, 0x9F6D, 0x47A2, 0xAA, 0xAE, 0x29, 0xD3, 0x17, 0xC6, 0xF0, 0x66};
        PWSTR cf = NULL;
        if (getKnownFolderPath(&FOLDERID_ProgramFilesCommonGUID, 0, 0, &cf) >= 0 && cf)
            lstrcpynW(buffer, cf, MAX_PATH); // always null terminates
        coTaskMemFree(cf);
        if (buffer[0])
            return true;
    }

    // Kernel32 has had the registry functions since Windows 7, Advapi32 is a fallback for older ones
    const WCHAR *registryModules[] = {L"Kernel32.dll", L"Advapi32.dll"};
    for (int i = 0; i < 2; i++)
    {
        HMODULE registryModule = GetModuleHandleW(registryModules[i]);
        if (!registryModule)
            continue;
        RegOpenKeyExWFunc regOpenKeyEx = (RegOpenKeyExWFunc)GetProcAddress(registryModule, "RegOpenKeyExW");
        RegQueryValueExWFunc regQueryValueEx = (RegQueryValueExWFunc)GetProcAddress(registryModule, "RegQueryValueExW");
        RegCloseKeyFunc regCloseKey = (RegCloseKeyFunc)GetProcAddress(registryModule, "RegCloseKey");
        if (!regOpenKeyEx || !regQueryValueEx || !regCloseKey)
            continue;
        HKEY key;
        if (regOpenKeyEx(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion", 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
            return false;
        DWORD type = 0;
        DWORD size = (MAX_PATH - 1) * sizeof(WCHAR);
        // The value isn't always null terminated, so leave room to add one
        if (regQueryValueEx(key, L"CommonFilesDir", NULL, &type, (LPBYTE)buffer, &size) == ERROR_SUCCESS && type == REG_SZ)
            buffer[size / sizeof(WCHAR)] = L'\0';
        else
            buffer[0] = L'\0';
        regCloseKey(key);
        return buffer[0] != L'\0';
    }
    return false;
}
#else
#include <dlfcn.h>
#ifndef __APPLE__
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#endif
#endif

#if !defined(MTS_ESP_WIN) && !defined(__APPLE__)
// Writes the user's home folder followed by subpath to buffer, returning false if the home folder
// can't be found or the result wouldn't fit. Uses HOME, or the password database if HOME isn't set.
// XDG_CONFIG_HOME and similar are ignored on purpose, as Flatpak points them into each app's own
// folder, and every process run by a user has to find the same files. Used for the per-user library
// and config file, for systems without a writable /usr/local such as NixOS, or a DAW installed with
// Flatpak. The client, source and library files each have a copy of this, and the
// library only uses it for the config file.
static bool mtsEspGetHomePath(char *buffer, size_t size, const char *subpath)
{
    const char *home = getenv("HOME");
    char passwdBuffer[4096];
    if (!home || home[0] != '/')
    {
        struct passwd entry;
        struct passwd *result = 0;
        if (getpwuid_r(getuid(), &entry, passwdBuffer, sizeof(passwdBuffer), &result) != 0 || !result ||
            !result->pw_dir || result->pw_dir[0] != '/')
            return false;
        home = result->pw_dir;
    }
    int length = snprintf(buffer, size, "%s%s", home, subpath);
    return length > 0 && static_cast<size_t>(length) < size;
}
#endif

static double mtsEspValidPeriodRatio(double ratio)
{
    return ratio > 0.0 && ratio <= DBL_MAX ? ratio : 2.0; // also false for NaN
}

static signed char mtsEspValidMapSize(signed char size)
{
    return size > 0 ? size : static_cast<signed char>(-1);
}

static signed char mtsEspValidKey(signed char key)
{
    return key >= 0 ? key : static_cast<signed char>(-1);
}

const static double kRatioToSemitones = 17.31234049066756088832; // 12.0 / log(2.0)

// Any function's address, cast to its real type once looked up. GCC accepts casts between this and
// any other function pointer type without a warning.
typedef void (*mts_esp_proc)(void);
typedef int (*mts_int__void)(void);
typedef int (*mts_int__bool)(bool);
typedef bool (*mts_bool__void)(void);
typedef void (*mts_void__void)(void);
typedef bool (*mts_bool__int)(int);
typedef int (*mts_int__pInt_int)(int *, int);
typedef const char *(*mts_pConstChar__int)(int);
typedef bool (*mts_bool__char_schar)(char, signed char);
typedef const double *(*mts_pConstDouble__void)(void);
typedef const double *(*mts_pConstDouble__schar)(signed char);
typedef bool (*mts_bool__schar)(signed char);
typedef const char *(*mts_pConstChar__void)(void);
typedef double (*mts_double__void)(void);
typedef signed char (*mts_schar__void)(void);
typedef bool (*mts_bool__char_schar_int)(char, signed char, int);
typedef const double *(*mts_pConstDouble__int)(int);
typedef const double *(*mts_pConstDouble__schar_int)(signed char, int);
typedef bool (*mts_bool__schar_int)(signed char, int);
typedef double (*mts_double__int)(int);
typedef signed char (*mts_schar__int)(int);
typedef int (*mts_int__int)(int);
typedef void (*mts_void__int)(int);
typedef void (*mts_void__int_pConstChar)(int, const char *);
typedef void (*mts_void__int_int_int)(int, int, int);

struct MtsEspClientGlobal
{
    MtsEspClientGlobal()
    : GetVersionNumber(0)
    , HasSource(0)
    , HasMaster(0)
    , RegisterClient(0)
    , DeregisterClient(0)
    , RegisterClientEntry(0)
    , DeregisterClientEntry(0)
    , SetClientName(0)
    , SetClientSourceId(0)
    , HasSourceWithId(0)
    , GetNumRegisteredSources(0)
    , GetRegisteredSourceIds(0)
    , GetDefaultSourceId(0)
    , GetSourceName(0)
    , HasLegacySource(0)
    , GetSourceDeregistrationCount(0)
    , ShouldFilterNote(0)
    , ShouldFilterNoteMultiChannel(0)
    , GetTuning(0)
    , GetMultiChannelTuning(0)
    , UseMultiChannelTuning(0)
    , GetScaleName(0)
    , GetPeriodRatio(0)
    , GetMapSize(0)
    , GetMapStartKey(0)
    , GetRefKey(0)
    , GetNotifyKeyForRetuning(0)
    , ShouldFilterNoteWithId(0)
    , ShouldFilterNoteMultiChannelWithId(0)
    , GetTuningWithId(0)
    , GetMultiChannelTuningWithId(0)
    , UseMultiChannelTuningWithId(0)
    , GetScaleNameWithId(0)
    , GetPeriodRatioWithId(0)
    , GetMapSizeWithId(0)
    , GetMapStartKeyWithId(0)
    , GetRefKeyWithId(0)
    , GetSourceFlagsWithId(0)
    , IsSourceBypassedWithId(0)
    , GetNotifyKeyForRetuningWithId(0)
    , handle(0)
    {
        for (int i = 0; i < 128; i++)
        {
            twelveTet[i] = 440.0 * pow(2.0, (i - 69.0) / 12.0);
            iet[i] = 1.0 / twelveTet[i];
        }

        load_lib();

        // Per-source table addresses are stable for the process lifetime (the shared-memory slot
        // array never resizes/moves), so unlike the legacy no-id path below, which must re-query
        // the lib on every access to track a dynamically changing default source, these are safe
        // to cache once here.
        for (int i = 0; i < kMtsEspMaxSources; i++)
        {
            source_esp_retuning[i] = GetTuningWithId ? GetTuningWithId(i) : 0;
            for (int c = 0; c < 16; c++)
                source_multi_channel_esp_retuning[i][c] =
                    GetMultiChannelTuningWithId ? GetMultiChannelTuningWithId(static_cast<signed char>(c), i) : 0;
        }
    }

    mts_int__void GetVersionNumber;
    mts_bool__void HasSource;
    mts_bool__void HasMaster; // legacy MTS-ESP 1.x support

    mts_void__void RegisterClient;
    mts_void__void DeregisterClient;
    mts_int__void RegisterClientEntry;
    mts_void__int DeregisterClientEntry;
    mts_void__int_pConstChar SetClientName;
    mts_void__int_int_int SetClientSourceId;

    mts_bool__int HasSourceWithId;
    mts_int__void GetNumRegisteredSources;
    mts_int__pInt_int GetRegisteredSourceIds;
    mts_int__bool GetDefaultSourceId;
    mts_pConstChar__int GetSourceName;
    mts_bool__void HasLegacySource;
    mts_int__int GetSourceDeregistrationCount;

    mts_bool__char_schar ShouldFilterNote;
    mts_bool__char_schar ShouldFilterNoteMultiChannel;
    mts_pConstDouble__void GetTuning;
    mts_pConstDouble__schar GetMultiChannelTuning;
    mts_bool__schar UseMultiChannelTuning;
    mts_pConstChar__void GetScaleName;
    mts_double__void GetPeriodRatio;
    mts_schar__void GetMapSize;
    mts_schar__void GetMapStartKey;
    mts_schar__void GetRefKey;
    mts_int__void GetNotifyKeyForRetuning;

    mts_bool__char_schar_int ShouldFilterNoteWithId;
    mts_bool__char_schar_int ShouldFilterNoteMultiChannelWithId;
    mts_pConstDouble__int GetTuningWithId;
    mts_pConstDouble__schar_int GetMultiChannelTuningWithId;
    mts_bool__schar_int UseMultiChannelTuningWithId;
    mts_pConstChar__int GetScaleNameWithId;
    mts_double__int GetPeriodRatioWithId;
    mts_schar__int GetMapSizeWithId;
    mts_schar__int GetMapStartKeyWithId;
    mts_schar__int GetRefKeyWithId;
    mts_int__int GetSourceFlagsWithId;
    mts_bool__int IsSourceBypassedWithId;
    mts_int__int GetNotifyKeyForRetuningWithId;

    // tuning tables
    double twelveTet[128]; // 12-TET with A4 at 440 Hz, the tuning with no source or SysEx
    double iet[128]; // 1 / twelveTet, for working out ratios
    const double *source_esp_retuning[kMtsEspMaxSources];
    const double *source_multi_channel_esp_retuning[kMtsEspMaxSources][16];

#ifdef MTS_ESP_WIN
    // Opens the library, leaving handle null if it isn't installed
    void open_lib()
    {
        WCHAR buffer[MAX_PATH];
        if (!mtsEspGetCommonFilesFolder(buffer))
            return;
        // Native arm64 needs its own file, as emulated x64 plug-ins use the same folder and
        // need LIBMTS.dll to be x64. ARM64EC builds count as x64 here.
#if defined(_M_ARM64) || (defined(__aarch64__) && !defined(__arm64ec__))
        const WCHAR *libpath = L"\\MTS-ESP\\LIBMTS_arm64.dll";
#else
        const WCHAR *libpath = L"\\MTS-ESP\\LIBMTS.dll";
#endif
        size_t cfLen = wcslen(buffer);
        lstrcpynW(buffer + cfLen, libpath, static_cast<int>(MAX_PATH - cfLen));
        handle = LoadLibraryW(buffer);
    }

    mts_esp_proc symbol(const char *name) { return (mts_esp_proc)GetProcAddress(handle, name); }

    ~MtsEspClientGlobal()
    {
        if (handle)
            FreeLibrary(handle);
    }

    HINSTANCE handle;
#else
    // Opens the library, leaving handle null if it isn't installed. Plug-ins built with MTS-ESP 1.x
    // only look in /usr/local/lib on Linux, so that comes first. If it's there, every plug-in in the
    // process uses the same library, whichever version it was built with. MTS_ESP_LIB_PATH and
    // ~/.local/lib are for systems without a writable /usr/local, such as NixOS, or a DAW installed
    // with Flatpak. MTS_ESP_LIB_PATH can be a full path, or a bare file name for the dynamic linker
    // to search for. A library built for another architecture fails to load, and the next is tried.
    void open_lib()
    {
        if ((handle = dlopen("/Library/Application Support/MTS-ESP/libMTS.dylib", RTLD_NOW)))
            return;
        if ((handle = dlopen("/usr/local/lib/libMTS.so", RTLD_NOW)))
            return;
#ifndef __APPLE__
        const char *path = getenv("MTS_ESP_LIB_PATH");
        if (path && *path && (handle = dlopen(path, RTLD_NOW)))
            return;
        char buffer[4096];
        if (mtsEspGetHomePath(buffer, sizeof(buffer), "/.local/lib/libMTS.so"))
            handle = dlopen(buffer, RTLD_NOW);
#endif
    }

    mts_esp_proc symbol(const char *name) { return (mts_esp_proc)dlsym(handle, name); }

    ~MtsEspClientGlobal()
    {
        if (handle)
            dlclose(handle);
    }

    void *handle;
#endif

    // Looks up the library's functions, the same on every platform. A function the installed
    // library doesn't have is left null.
    void load_lib()
    {
        open_lib();
        if (!handle)
            return;

        // clang-format off
        GetVersionNumber                    = (mts_int__void)               symbol("MTS_GetVersionNumber");
        HasSource                           = (mts_bool__void)              symbol("MTS_HasSource");
        HasMaster                           = (mts_bool__void)              symbol("MTS_HasMaster");
        
        RegisterClient                      = (mts_void__void)              symbol("MTS_RegisterClient");
        DeregisterClient                    = (mts_void__void)              symbol("MTS_DeregisterClient");
        RegisterClientEntry                 = (mts_int__void)               symbol("MTS_RegisterClientEntry");
        DeregisterClientEntry               = (mts_void__int)               symbol("MTS_DeregisterClientEntry");
        SetClientName                       = (mts_void__int_pConstChar)    symbol("MTS_SetClientName");
        SetClientSourceId                   = (mts_void__int_int_int)       symbol("MTS_SetClientSourceId");
        
        HasSourceWithId                     = (mts_bool__int)               symbol("MTS_HasSourceWithId");
        GetNumRegisteredSources             = (mts_int__void)               symbol("MTS_GetNumRegisteredSources");
        GetRegisteredSourceIds              = (mts_int__pInt_int)           symbol("MTS_GetRegisteredSourceIds");
        GetDefaultSourceId                  = (mts_int__bool)               symbol("MTS_GetDefaultSourceId");
        GetSourceName                       = (mts_pConstChar__int)         symbol("MTS_GetSourceName");
        HasLegacySource                     = (mts_bool__void)              symbol("MTS_HasLegacySource");
        GetSourceDeregistrationCount        = (mts_int__int)                symbol("MTS_GetSourceDeregistrationCount");

        ShouldFilterNote                    = (mts_bool__char_schar)        symbol("MTS_ShouldFilterNote");
        ShouldFilterNoteMultiChannel        = (mts_bool__char_schar)        symbol("MTS_ShouldFilterNoteMultiChannel");
        GetTuning                           = (mts_pConstDouble__void)      symbol("MTS_GetTuningTable");
        GetMultiChannelTuning               = (mts_pConstDouble__schar)     symbol("MTS_GetMultiChannelTuningTable");
        UseMultiChannelTuning               = (mts_bool__schar)             symbol("MTS_UseMultiChannelTuning");
        GetScaleName                        = (mts_pConstChar__void)        symbol("MTS_GetScaleName");
        GetPeriodRatio                      = (mts_double__void)            symbol("MTS_GetPeriodRatio");
        GetMapSize                          = (mts_schar__void)             symbol("MTS_GetMapSize");
        GetMapStartKey                      = (mts_schar__void)             symbol("MTS_GetMapStartKey");
        GetRefKey                           = (mts_schar__void)             symbol("MTS_GetRefKey");
        GetNotifyKeyForRetuning             = (mts_int__void)               symbol("MTS_GetNotifyKeyForRetuning");

        ShouldFilterNoteWithId              = (mts_bool__char_schar_int)    symbol("MTS_ShouldFilterNoteWithId");
        ShouldFilterNoteMultiChannelWithId  = (mts_bool__char_schar_int)    symbol("MTS_ShouldFilterNoteMultiChannelWithId");
        GetTuningWithId                     = (mts_pConstDouble__int)       symbol("MTS_GetTuningTableWithId");
        GetMultiChannelTuningWithId         = (mts_pConstDouble__schar_int) symbol("MTS_GetMultiChannelTuningTableWithId");
        UseMultiChannelTuningWithId         = (mts_bool__schar_int)         symbol("MTS_UseMultiChannelTuningWithId");
        GetScaleNameWithId                  = (mts_pConstChar__int)         symbol("MTS_GetScaleNameWithId");
        GetPeriodRatioWithId                = (mts_double__int)             symbol("MTS_GetPeriodRatioWithId");
        GetMapSizeWithId                    = (mts_schar__int)              symbol("MTS_GetMapSizeWithId");
        GetMapStartKeyWithId                = (mts_schar__int)              symbol("MTS_GetMapStartKeyWithId");
        GetRefKeyWithId                     = (mts_schar__int)              symbol("MTS_GetRefKeyWithId");
        GetSourceFlagsWithId                = (mts_int__int)                symbol("MTS_GetSourceFlagsWithId");
        IsSourceBypassedWithId              = (mts_bool__int)               symbol("MTS_IsSourceBypassedWithId");
        GetNotifyKeyForRetuningWithId       = (mts_int__int)                symbol("MTS_GetNotifyKeyForRetuningWithId");
        // clang-format on
    }
};

static MtsEspClientGlobal global;

// Atomic access to a 32-bit value with no ordering guarantees, without needing C++11 so that this
// file can still be built as C++98. Requires GCC 4.7 or later, Clang, or MSVC.
#if defined(_MSC_VER) && !defined(__clang__)
static inline uint32_t atomicLoad(const uint32_t *value) { return static_cast<uint32_t>(*reinterpret_cast<const volatile LONG *>(value)); }
static inline void atomicStore(uint32_t *value, uint32_t desired) { InterlockedExchange(reinterpret_cast<volatile LONG *>(value), static_cast<LONG>(desired)); }
static inline void atomicCompareExchange(uint32_t *value, uint32_t expected, uint32_t desired) { InterlockedCompareExchange(reinterpret_cast<volatile LONG *>(value), static_cast<LONG>(desired), static_cast<LONG>(expected)); }
#else
static inline uint32_t atomicLoad(const uint32_t *value) { return __atomic_load_n(value, __ATOMIC_RELAXED); }
static inline void atomicStore(uint32_t *value, uint32_t desired) { __atomic_store_n(value, desired, __ATOMIC_RELAXED); }
static inline void atomicCompareExchange(uint32_t *value, uint32_t expected, uint32_t desired) { __atomic_compare_exchange_n(value, &expected, desired, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED); }
#endif

struct MTSClient
{
    struct Tuning
    {
        enum
        {
            eRatioValid = 1,
            eSemitonesValid = 1 << 1
        };
        int flags;
        double freq; // always valid
        double ratio;
        double semitones;
    };

    MTSClient()
    : binding(packBinding(-1, 0))
    , entry(-1)
    , tuningName("12-TET")
    , periodRatioLocal(2.0)
    , periodSemitones(12.0)
    , mapSizeLocal(static_cast<signed char>(12))
    , mapStartKeyLocal(static_cast<signed char>(60))
    , refKeyLocal(static_cast<signed char>(69))
    , supportsNoteFiltering(false)
    , supportsMultiChannelNoteFiltering(false)
    , supportsMultiChannelTuning(false)
    , freqRequestReceived(false)
    , receivedMTSSysEx(false)
    , receivedSingleNoteSysEx(false)
    , ascendingViolations(0)
    , descendingViolations(127)
    , localTuningNotifyKey(0)
    , tuningChangeInitialized(false)
    , lastHadSourceForNotify(false)
    , lastNotifyKeyForRetuning(0)
    , lastFollowedSourceId(-1)
    {
        for (int i = 0; i < 128; i++)
        {
            localFreqs[i] = global.twelveTet[i];
            localTunings[i].flags = 0;
            localTunings[i].freq = localFreqs[i];
            globalTunings[i].flags = 0;
            globalTunings[i].freq = localFreqs[i];
            if (i < 127)
                pairSign[i] = 1; // default table is strictly ascending
        }

        for (int i = 0; i < 16; i++)
        {
            for (int j = 0; j < 128; j++)
            {
                globalMultichannelTunings[i][j].flags = 0;
                globalMultichannelTunings[i][j].freq = localFreqs[j];
            }
        }

        // An entry lets a source list this client. Libraries without them just count it.
        if (global.RegisterClientEntry)
            entry = global.RegisterClientEntry();
        else if (global.RegisterClient)
            global.RegisterClient();
    }

    ~MTSClient()
    {
        if (global.DeregisterClientEntry)
            global.DeregisterClientEntry(entry);
        else if (global.DeregisterClient)
            global.DeregisterClient();
    }

    inline void setName(const char *name)
    {
        if (name && entry >= 0 && global.SetClientName)
            global.SetClientName(entry, name);
    }

    // The bound source id (-1 = following the default source) and the slot's deregistration count
    // when it was bound are packed into one atomic value, so the UI thread can change the binding
    // while the process thread reads or reverts it without either seeing a mismatched pair.
    static inline uint32_t packBinding(int id, int deregistrationCount)
    {
        return (static_cast<uint32_t>(deregistrationCount) << 5) | static_cast<uint32_t>(id + 1);
    }

    inline int boundSourceId() const
    {
        return static_cast<int>(atomicLoad(&binding) & 31) - 1;
    }

    inline void setSourceId(int newSourceId)
    {
        // A specific source can't be followed if the id is out of range (e.g. from a corrupt saved
        // state) or if the installed library doesn't support multiple sources.
        if (newSourceId < 0 || newSourceId >= kMtsEspMaxSources || !global.HasSourceWithId)
            newSourceId = -1;
        int count = (newSourceId >= 0 && global.GetSourceDeregistrationCount) ? global.GetSourceDeregistrationCount(newSourceId) : 0;
        // Compares the count too, as the source bound to may have de-registered and registered
        // again since, without this client having noticed. Keeping that binding would revert it.
        const uint32_t newBinding = packBinding(newSourceId, count);
        if (newBinding == atomicLoad(&binding))
            return;
        atomicStore(&binding, newBinding);
        // Lets a source list this client. Reverting to the default below isn't reported, as the
        // library sees the de-registration itself.
        if (entry >= 0 && global.SetClientSourceId)
            global.SetClientSourceId(entry, newSourceId, count);
    }

    // Reverts to following the default source if the bound source has deregistered since binding.
    // The compare-exchange means a new binding set by another thread in the meantime is kept.
    inline void revertIfBoundSourceDeregistered()
    {
        const uint32_t current = atomicLoad(&binding);
        int id = static_cast<int>(current & 31) - 1;
        if (id >= 0 && global.GetSourceDeregistrationCount &&
            packBinding(id, global.GetSourceDeregistrationCount(id)) != current)
            atomicCompareExchange(&binding, current, packBinding(-1, 0));
    }

    inline int getSourceId()
    {
        revertIfBoundSourceDeregistered();
        return boundSourceId();
    }

    inline bool hasSource()
    {
        revertIfBoundSourceDeregistered();
        int id = boundSourceId();
        if (id == -1)
        {
            if (global.HasSource) // Returns true if there is at least one active source.
                return global.HasSource();
            return global.HasMaster ? global.HasMaster() : false; // legacy MTS-ESP 1.x support
        }
        return global.HasSourceWithId ? global.HasSourceWithId(id) : false;
    }

    // True if the source being followed is bypassed. Clients then get 12-TET from it.
    inline bool sourceIsBypassed()
    {
        return hasSource() && global.IsSourceBypassedWithId && global.IsSourceBypassedWithId(boundSourceId());
    }

    // The default source id can change identity at any moment so it's resolved on every call, and
    // the library's table for it holds 12-TET while it's bypassed. A specific source's table address
    // is stable for the process lifetime, so it's just a cached lookup, which can't follow bypassing.
    inline const double *retuningTable() const
    {
        int id = boundSourceId();
        if (id == -1)
            return global.GetTuning ? global.GetTuning() : 0;
        if (global.IsSourceBypassedWithId && global.IsSourceBypassedWithId(id))
            return global.twelveTet;
        return global.source_esp_retuning[id];
    }

    inline const double *multiChannelRetuningTable(int channel) const
    {
        int id = boundSourceId();
        if (id == -1)
            return global.GetMultiChannelTuning ? global.GetMultiChannelTuning(static_cast<signed char>(channel)) : 0;
        return global.source_multi_channel_esp_retuning[id][channel];
    }

    inline bool useMultiChannelTuning(signed char midichannel) const
    {
        if (global.UseMultiChannelTuningWithId)
            return global.UseMultiChannelTuningWithId(midichannel, boundSourceId());
        return (boundSourceId() == -1 && global.UseMultiChannelTuning) ? global.UseMultiChannelTuning(midichannel) : false;
    }

    inline bool shouldFilterNoteLib(char midinote, signed char midichannel) const
    {
        if (global.ShouldFilterNoteWithId)
            return global.ShouldFilterNoteWithId(midinote, midichannel, boundSourceId());
        return (boundSourceId() == -1 && global.ShouldFilterNote) ? global.ShouldFilterNote(midinote, midichannel) : false;
    }

    inline bool shouldFilterNoteMultiChannelLib(char midinote, signed char midichannel) const
    {
        if (global.ShouldFilterNoteMultiChannelWithId)
            return global.ShouldFilterNoteMultiChannelWithId(midinote, midichannel, boundSourceId());
        return (boundSourceId() == -1 && global.ShouldFilterNoteMultiChannel) ? global.ShouldFilterNoteMultiChannel(midinote, midichannel) : false;
    }

    inline double freq(char midinote, signed char midichannel)
    {
        int note = midinote & 127;
        int channel = midichannel & 15;

        freqRequestReceived = true;
        supportsMultiChannelTuning = !(midichannel & ~15);

        const double *table = hasSource() ? retuningTable() : 0;
        if (!table)
            return localTunings[note].freq;

        if ((!supportsNoteFiltering || supportsMultiChannelNoteFiltering) &&
            supportsMultiChannelTuning &&
            useMultiChannelTuning(midichannel))
        {
            const double *mcTable = multiChannelRetuningTable(channel);
            if (mcTable)
                return mcTable[note];
        }

        return table[note];
    }

    inline double ratio(char midinote, signed char midichannel)
    {
        int note = midinote & 127;
        int channel = midichannel & 15;

        freqRequestReceived = true;
        supportsMultiChannelTuning = !(midichannel & ~15);

        const double *table = hasSource() ? retuningTable() : 0;
        if (!table)
        {
            if (!receivedMTSSysEx)
                return 1.0;

            if (localTunings[note].flags & Tuning::eRatioValid)
                return localTunings[note].ratio;

            localTunings[note].ratio = localTunings[note].freq * global.iet[note];
            localTunings[note].flags |= Tuning::eRatioValid;
            return localTunings[note].ratio;
        }

        if ((!supportsNoteFiltering || supportsMultiChannelNoteFiltering) &&
            supportsMultiChannelTuning &&
            useMultiChannelTuning(midichannel))
        {
            const double *mcTable = multiChannelRetuningTable(channel);
            if (mcTable)
            {
                double freq = mcTable[note];

                if (globalMultichannelTunings[channel][note].freq == freq &&
                    (globalMultichannelTunings[channel][note].flags & Tuning::eRatioValid))
                {
                    return globalMultichannelTunings[channel][note].ratio;
                }

                globalMultichannelTunings[channel][note].freq = freq;
                globalMultichannelTunings[channel][note].ratio = freq * global.iet[note];
                globalMultichannelTunings[channel][note].flags = Tuning::eRatioValid;
                return globalMultichannelTunings[channel][note].ratio;
            }
        }

        double freq = table[note];

        if (globalTunings[note].freq == freq &&
            (globalTunings[note].flags & Tuning::eRatioValid))
        {
            return globalTunings[note].ratio;
        }

        globalTunings[note].freq = freq;
        globalTunings[note].ratio = globalTunings[note].freq * global.iet[note];
        globalTunings[note].flags = Tuning::eRatioValid;
        return globalTunings[note].ratio;
    }

    inline double semitones(char midinote, signed char midichannel)
    {
        int note = midinote & 127;
        int channel = midichannel & 15;

        freqRequestReceived = true;
        supportsMultiChannelTuning = !(midichannel & ~15);

        const double *table = hasSource() ? retuningTable() : 0;
        if (!table)
        {
            if (!receivedMTSSysEx)
                return 0.0;

            if (localTunings[note].flags & Tuning::eSemitonesValid)
                return localTunings[note].semitones;

            if (localTunings[note].flags & Tuning::eRatioValid)
            {
                localTunings[note].semitones = kRatioToSemitones * log(localTunings[note].ratio);
                localTunings[note].flags |= Tuning::eSemitonesValid;
                return localTunings[note].semitones;
            }

            localTunings[note].ratio = localTunings[note].freq * global.iet[note];
            localTunings[note].semitones = kRatioToSemitones * log(localTunings[note].ratio);
            localTunings[note].flags |= Tuning::eRatioValid | Tuning::eSemitonesValid;
            return localTunings[note].semitones;
        }

        if ((!supportsNoteFiltering || supportsMultiChannelNoteFiltering) &&
            supportsMultiChannelTuning &&
            useMultiChannelTuning(midichannel))
        {
            const double *mcTable = multiChannelRetuningTable(channel);
            if (mcTable)
            {
                double freq = mcTable[note];

                if (globalMultichannelTunings[channel][note].freq == freq)
                {
                    if (globalMultichannelTunings[channel][note].flags & Tuning::eSemitonesValid)
                        return globalMultichannelTunings[channel][note].semitones;

                    if (globalMultichannelTunings[channel][note].flags & Tuning::eRatioValid)
                    {
                        globalMultichannelTunings[channel][note].semitones = kRatioToSemitones * log(globalMultichannelTunings[channel][note].ratio);
                        globalMultichannelTunings[channel][note].flags |= Tuning::eSemitonesValid;
                        return globalMultichannelTunings[channel][note].semitones;
                    }
                }

                globalMultichannelTunings[channel][note].freq = freq;
                globalMultichannelTunings[channel][note].ratio = freq * global.iet[note];
                globalMultichannelTunings[channel][note].semitones = kRatioToSemitones * log(globalMultichannelTunings[channel][note].ratio);
                globalMultichannelTunings[channel][note].flags = Tuning::eRatioValid | Tuning::eSemitonesValid;
                return globalMultichannelTunings[channel][note].semitones;
            }
        }

        double freq = table[note];

        if (globalTunings[note].freq == freq)
        {
            if (globalTunings[note].flags & Tuning::eSemitonesValid)
                return globalTunings[note].semitones;

            if (globalTunings[note].flags & Tuning::eRatioValid)
            {
                globalTunings[note].semitones = kRatioToSemitones * log(globalTunings[note].ratio);
                globalTunings[note].flags |= Tuning::eSemitonesValid;
                return globalTunings[note].semitones;
            }
        }

        globalTunings[note].freq = freq;
        globalTunings[note].ratio = freq * global.iet[note];
        globalTunings[note].semitones = kRatioToSemitones * log(globalTunings[note].ratio);
        globalTunings[note].flags = Tuning::eRatioValid | Tuning::eSemitonesValid;
        return globalTunings[note].semitones;
    }

    inline bool shouldFilterNote(char midinote, signed char midichannel)
    {
        supportsNoteFiltering = true;
        supportsMultiChannelNoteFiltering = !(midichannel & ~15);

        if (!freqRequestReceived)
            supportsMultiChannelTuning = supportsMultiChannelNoteFiltering; // assume it supports multi channel tuning until a request is received for a frequency and can verify

        if (!hasSource())
            return false;

        if (supportsMultiChannelNoteFiltering &&
            supportsMultiChannelTuning &&
            useMultiChannelTuning(midichannel))
        {
            return shouldFilterNoteMultiChannelLib(midinote & 127, midichannel);
        }

        return shouldFilterNoteLib(midinote & 127, midichannel);
    }

    // As shouldFilterNote() but for internal use, without recording what the plug-in supports.
    inline bool noteIsFiltered(char midinote, signed char midichannel)
    {
        if (!hasSource())
            return false;
        // the same choice as the tuning queries make, so the filter matches the table in use
        if ((!supportsNoteFiltering || supportsMultiChannelNoteFiltering) &&
            supportsMultiChannelTuning &&
            useMultiChannelTuning(midichannel))
        {
            return shouldFilterNoteMultiChannelLib(midinote & 127, midichannel);
        }
        return shouldFilterNoteLib(midinote & 127, midichannel);
    }

    inline char freqToNote(double freq, signed char midichannel)
    {
        const double *table = hasSource() ? retuningTable() : 0;
        bool online = table != 0;
        bool multiChannel = false;
        const double *freqs = online ? table : localFreqs;

        if (online && !(midichannel & ~15))
        {
            const double *mcTable = multiChannelRetuningTable(midichannel & 15);
            if (useMultiChannelTuning(midichannel) && mcTable)
            {
                freqs = mcTable;
                multiChannel = true;
            }
        }

        int iLower = 0;
        int iUpper = 0;
        double dLower = 0.0;
        double dUpper = 0.0;

        // Filtered notes are skipped. Just in case every note is filtered and there's no mapped
        // note to give, a second pass finds the nearest note regardless, which is always in range.
        for (int pass = 0; pass < 2; pass++)
        {
            const bool filter = online && pass == 0;
            bool found = false;
            for (int i = 0; i < 128; i++)
            {
                if (filter)
                {
                    if (multiChannel && shouldFilterNoteMultiChannelLib(static_cast<char>(i), midichannel))
                        continue;

                    if (!multiChannel && shouldFilterNoteLib(static_cast<char>(i), midichannel))
                        continue;
                }
                found = true;

                double d = freqs[i] - freq;

                if (d == 0.0)
                    return static_cast<char>(i);

                if (d < 0.0)
                {
                    if (dLower == 0.0 || d > dLower)
                    {
                        dLower = d;
                        iLower = i;
                    }
                }
                else if (dUpper == 0.0 || d < dUpper)
                {
                    dUpper = d;
                    iUpper = i;
                }
            }
            if (found)
                break;
        }

        if (dLower == 0.0)
            return static_cast<char>(iUpper);

        if (dUpper == 0.0 || iLower == iUpper)
            return static_cast<char>(iLower);

        double fmid = sqrt(freqs[iLower] * freqs[iUpper]); // halfway in pitch
        return freq < fmid ? static_cast<char>(iLower) : static_cast<char>(iUpper);
    }

    inline char freqToNote(double freq, signed char *midichannel)
    {
        if (!midichannel)
            return freqToNote(freq, static_cast<signed char>(-1));

        if (hasSource())
        {
            int channelsInUse[16];
            const double *mcTables[16];
            int nMultiChannels = 0;
            for (int i = 0; i < 16; i++)
            {
                const double *mcTable = multiChannelRetuningTable(i);
                if (useMultiChannelTuning(static_cast<signed char>(i)) && mcTable)
                {
                    channelsInUse[nMultiChannels] = i;
                    mcTables[nMultiChannels] = mcTable;
                    nMultiChannels++;
                }
            }

            if (nMultiChannels > 0)
            {
                const int nFreqs = 128 * nMultiChannels;
                int iLower = 0;
                int iUpper = 0;
                int channel = 0;
                int note = 0;
                double dLower = 0.0;
                double dUpper = 0.0;

                // as in the single table version, ignore the filter if every note is filtered
                for (int pass = 0; pass < 2; pass++)
                {
                    bool found = false;
                    for (int i = 0; i < nFreqs; i++)
                    {
                        int idx = i >> 7;
                        channel = channelsInUse[idx];
                        note = i & 127;

                        if (pass == 0 && shouldFilterNoteMultiChannelLib(static_cast<char>(note), static_cast<signed char>(channel)))
                            continue;
                        found = true;

                        double d = mcTables[idx][note] - freq;

                        if (d == 0.0)
                        {
                            *midichannel = static_cast<signed char>(channel);
                            return static_cast<char>(note);
                        }

                        if (d < 0.0)
                        {
                            if (dLower == 0.0 || d > dLower)
                            {
                                dLower = d;
                                iLower = i;
                            }
                        }
                        else if (dUpper == 0.0 || d < dUpper)
                        {
                            dUpper = d;
                            iUpper = i;
                        }
                    }
                    if (found)
                        break;
                }

                if (dLower == 0.0)
                {
                    *midichannel = static_cast<signed char>(channelsInUse[iUpper >> 7]);
                    return static_cast<char>(iUpper & 127);
                }

                if (dUpper == 0.0 || iLower == iUpper)
                {
                    *midichannel = static_cast<signed char>(channelsInUse[iLower >> 7]);
                    return static_cast<char>(iLower & 127);
                }

                double fLower = mcTables[iLower >> 7][iLower & 127];
                double fUpper = mcTables[iUpper >> 7][iUpper & 127];
                double fmid = sqrt(fLower * fUpper); // halfway in pitch

                if (freq < fmid)
                {
                    *midichannel = static_cast<signed char>(channelsInUse[iLower >> 7]);
                    return static_cast<char>(iLower & 127);
                }

                *midichannel = static_cast<signed char>(channelsInUse[iUpper >> 7]);
                return static_cast<char>(iUpper & 127);
            }
        }

        *midichannel = static_cast<signed char>(0);
        return freqToNote(freq, static_cast<signed char>(0));
    }

    inline bool parseMIDIData(const unsigned char *buffer, int len)
    {
        const int kMtsNoChange = 0x1FFFFF; // 7F 7F 7F in a tuning's 3 data bytes means leave the note as is

        bool result = false;

        int sysex_ctr = 0;
        int sysex_value = 0;
        int note = 0;
        int numTunings = 0;
        /*int bank = -1, prog = 0, checksum = 0, deviceID = 0; short int channelBitmap = 0; bool realtime = false;*/ // unused for now

        eSysexState state = eIgnoring;
        eMTSFormat format = eBulk;
        for (int i = 0; i < len; i++)
        {
            unsigned char b = buffer[i];
            if (b == 0xF7)
            {
                state = eIgnoring;
                continue;
            }

            if (b == 0xF0) // always starts a new message, even if the previous one was truncated
            {
                state = eMatchingSysex;
                continue;
            }

            if (b > 0x7F)
                continue;

            switch (state)
            {
                case eIgnoring:
                    break;
                case eMatchingSysex:
                    sysex_ctr = 0;
                    if (b == 0x7E)
                        state = eSysexValid;
                    else if (b == 0x7F)
                    {
                        /*realtime = true;*/
                        state = eSysexValid;
                    }
                    else
                    {
                        state = eIgnoring;
                    }
                    break;
                case eSysexValid:
                    switch (sysex_ctr++) // handle device ID
                    {
                        case 0:
                            /*deviceID = b;*/
                            break;
                        case 1:
                            if (b == 0x08)
                                state = eMatchingMTS;
                            break;
                        default: // it's not an MTS message
                            state = eIgnoring;
                            break;
                    }
                    break;
                case eMatchingMTS:
                    sysex_ctr = 0;
                    sysex_value = 0;
                    note = 0;
                    switch (b)
                    {
                        case 0:
                            format = eRequest;
                            state = eMatchingProg;
                            break;
                        case 1:
                            format = eBulk;
                            state = eMatchingProg;
                            break;
                        case 2:
                            format = eSingle;
                            receivedSingleNoteSysEx = true;
                            state = eMatchingProg;
                            break;
                        case 3:
                            format = eRequest;
                            state = eMatchingBank;
                            break;
                        case 4:
                            format = eBulk;
                            state = eMatchingBank;
                            break;
                        case 5:
                            format = eScaleOctOneByte;
                            state = eMatchingBank;
                            break;
                        case 6:
                            format = eScaleOctTwoByte;
                            state = eMatchingBank;
                            break;
                        case 7:
                            format = eSingle;
                            receivedSingleNoteSysEx = true;
                            state = eMatchingBank;
                            break;
                        case 8:
                            format = eScaleOctOneByteExt;
                            state = eMatchingChannel;
                            break;
                        case 9:
                            format = eScaleOctTwoByteExt;
                            state = eMatchingChannel;
                            break;
                        default: // it's not a valid MTS format
                            state = eIgnoring;
                            break;
                    }
                    break;
                case eMatchingBank:
                    /*bank = b;*/
                    state = eMatchingProg;
                    break;
                case eMatchingProg:
                    /*prog = b;*/
                    if (format == eSingle)
                    {
                        state = eNumTunings;
                    }
                    else if (format == eRequest) // a request carries no name or tuning data
                    {
                        state = eIgnoring;
                    }
                    else
                    {
                        state = eTuningName;
                        tuningName[0] = '\0';
                    }
                    break;
                case eTuningName:
                    tuningName[sysex_ctr] = static_cast<char>(b);
                    if (++sysex_ctr >= 16)
                    {
                        tuningName[16] = '\0';
                        sysex_ctr = 0;
                        state = eTuningData;
                    }
                    break;
                case eNumTunings:
                    numTunings = b;
                    sysex_ctr = 0;
                    state = eTuningData;
                    break;
                case eMatchingChannel:
                    switch (sysex_ctr++)
                    {
                        case 0:
                            /*for (int j = 14; j < 16; j++) channelBitmap |= (1 << j);*/
                            break;
                        case 1:
                            /*for (int j = 7; j < 14; j++) channelBitmap |= (1 << j);*/
                            break;
                        case 2:
                            /*for (int j = 0; j < 7; j++) channelBitmap |= (1 << j);*/
                            sysex_ctr = 0;
                            state = eTuningData;
                            break;
                    }
                    break;
                case eTuningData:
                    switch (format)
                    {
                        case eBulk:
                            sysex_value = (sysex_value << 7) | b;
                            sysex_ctr++;
                            if ((sysex_ctr & 3) == 3)
                            {
                                if (sysex_value != kMtsNoChange)
                                    result |= updateLocalTuning(note, (sysex_value >> 14) & 127, (sysex_value & 16383) / 16383.0);
                                sysex_value = 0;
                                sysex_ctr++;
                                if (++note >= 128)
                                    state = eCheckSum;
                            }
                            break;
                        case eSingle:
                            sysex_value = (sysex_value << 7) | b;
                            sysex_ctr++;
                            if (!(sysex_ctr & 3))
                            {
                                if ((sysex_value & kMtsNoChange) != kMtsNoChange)
                                    result |= updateLocalTuning((sysex_value >> 21) & 127, (sysex_value >> 14) & 127, (sysex_value & 16383) / 16383.0);
                                sysex_value = 0;
                                if (++note >= numTunings)
                                    state = eIgnoring;
                            }
                            break;
                        case eScaleOctOneByte:
                        case eScaleOctOneByteExt:
                            for (int j = sysex_ctr; j < 128; j += 12)
                                result |= updateLocalTuning(j, j, (static_cast<double>(b) - 64.0) * 0.01);
                            if (++sysex_ctr >= 12)
                                state = format == eScaleOctOneByte ? eCheckSum : eIgnoring;
                            break;
                        case eScaleOctTwoByte:
                        case eScaleOctTwoByteExt:
                            sysex_value = (sysex_value << 7) | b;
                            sysex_ctr++;
                            if (!(sysex_ctr & 1))
                            {
                                double detune = (static_cast<double>(sysex_value & 16383) - 8192.0) / (sysex_value > 8192 ? 8191.0 : 8192.0);
                                for (int j = note; j < 128; j += 12)
                                    result |= updateLocalTuning(j, j, detune);
                                sysex_value = 0;
                                if (++note >= 12)
                                    state = format == eScaleOctTwoByte ? eCheckSum : eIgnoring;
                            }
                            break;
                        default:
                            state = eIgnoring;
                            break;
                    }
                    break;
                case eCheckSum:
                    /*checksum = b;*/
                    state = eIgnoring;
                    break;
            }
        }

        if (!result) // no tuning message found, leave the keyboard map alone
            return false;

        signed char newMapSizeLocal;
        signed char newMapStartKeyLocal;
        signed char newRefKeyLocal;
        if (format == eScaleOctOneByte || format == eScaleOctTwoByte || format == eScaleOctOneByteExt || format == eScaleOctTwoByteExt)
        {
            newMapSizeLocal = static_cast<signed char>(12);
            newMapStartKeyLocal = static_cast<signed char>(60);
            newRefKeyLocal = static_cast<signed char>(69);
        }
        else
        {
            newMapSizeLocal = static_cast<signed char>(-1);
            newMapStartKeyLocal = static_cast<signed char>(-1);
            newRefKeyLocal = static_cast<signed char>(-1);
        }

        if (newMapSizeLocal != mapSizeLocal || newMapStartKeyLocal != mapStartKeyLocal || newRefKeyLocal != refKeyLocal)
        {
            mapSizeLocal = newMapSizeLocal;
            mapStartKeyLocal = newMapStartKeyLocal;
            refKeyLocal = newRefKeyLocal;
            localTuningNotifyKey++;
        }

        return true;
    }

    inline bool updateLocalTuning(int note, int retuneNote, double detune)
    {
        if (note < 0 || note > 127 || retuneNote < 0 || retuneNote > 127)
            return false;
        receivedMTSSysEx = true;
        localFreqs[note] = 440.0 * pow(2.0, ((retuneNote + detune) - 69.0) / 12.0);
        if (localFreqs[note] != localTunings[note].freq)
        {
            localTunings[note].freq = localFreqs[note];
            localTunings[note].flags = 0;
            localTuningNotifyKey++;
            updateLocalMonotonicity(note);
        }
        return true;
    }

    // Re-evaluates the (at most two) adjacent pairs touching `note` against its now-current
    // frequency, keeping ascendingViolations/descendingViolations correct in O(1) without
    // rescanning the whole table.
    inline void updatePairSign(int pairIndex)
    {
        signed char newSign = 0;
        if (localFreqs[pairIndex + 1] < localFreqs[pairIndex])
            newSign = -1;
        else if (localFreqs[pairIndex + 1] > localFreqs[pairIndex])
            newSign = 1;

        signed char oldSign = pairSign[pairIndex];
        if (oldSign == newSign)
            return;

        if (oldSign == -1)
            ascendingViolations--;
        else if (oldSign == 1)
            descendingViolations--;

        if (newSign == -1)
            ascendingViolations++;
        else if (newSign == 1)
            descendingViolations++;

        pairSign[pairIndex] = newSign;
    }

    inline void updateLocalMonotonicity(int note)
    {
        if (note > 0)
            updatePairSign(note - 1);
        if (note < 127)
            updatePairSign(note);
    }

    inline bool hasReceivedMTSSysEx() { return receivedMTSSysEx; }

    const char *getScaleName()
    {
        if (!hasSource())
            return tuningName;
        if (global.GetScaleNameWithId)
            return global.GetScaleNameWithId(boundSourceId());
        return (boundSourceId() == -1 && global.GetScaleName) ? global.GetScaleName() : tuningName;
    }

    double getPeriodRatio()
    {
        if (!hasSource())
            return 2.0;
        if (global.GetPeriodRatioWithId)
            return mtsEspValidPeriodRatio(global.GetPeriodRatioWithId(boundSourceId()));
        return (boundSourceId() == -1 && global.GetPeriodRatio) ? mtsEspValidPeriodRatio(global.GetPeriodRatio()) : 2.0;
    }

    double getPeriodSemitones()
    {
        double periodRatio = getPeriodRatio();
        if (periodRatio != periodRatioLocal)
        {
            periodSemitones = kRatioToSemitones * log(periodRatio);
            periodRatioLocal = periodRatio;
        }
        return periodSemitones;
    }

    signed char getMapSize()
    {
        if (!hasSource())
            return mapSizeLocal;
        if (global.GetMapSizeWithId)
            return mtsEspValidMapSize(global.GetMapSizeWithId(boundSourceId()));
        return (boundSourceId() == -1 && global.GetMapSize) ? mtsEspValidMapSize(global.GetMapSize()) : mapSizeLocal;
    }

    signed char getMapStartKey()
    {
        if (!hasSource())
            return mapStartKeyLocal;
        if (global.GetMapStartKeyWithId)
            return mtsEspValidKey(global.GetMapStartKeyWithId(boundSourceId()));
        return (boundSourceId() == -1 && global.GetMapStartKey) ? mtsEspValidKey(global.GetMapStartKey()) : mapStartKeyLocal;
    }

    signed char getRefKey()
    {
        if (!hasSource())
            return refKeyLocal;
        if (global.GetRefKeyWithId)
            return mtsEspValidKey(global.GetRefKeyWithId(boundSourceId()));
        return (boundSourceId() == -1 && global.GetRefKey) ? mtsEspValidKey(global.GetRefKey()) : refKeyLocal;
    }

    int getSourceFlags()
    {
        if (hasSource())
        {
            int flags = global.GetSourceFlagsWithId ? global.GetSourceFlagsWithId(boundSourceId()) : 0;
            // periodic is only reported with a usable map, as a client may rely on it
            if ((flags & MTS_ESP_FLAGS_IS_PERIODIC) && (getMapSize() == -1 || getMapStartKey() == -1))
                flags &= ~MTS_ESP_FLAGS_IS_PERIODIC;
            return flags;
        }

        // Not connected to a source: the client returns valid flags for the local tuning table.
        int flags = MTS_ESP_FLAGS_VALID;
        if (receivedSingleNoteSysEx)
            flags |= MTS_ESP_FLAGS_IS_DYNAMIC;
        if (mapSizeLocal != -1)
            flags |= MTS_ESP_FLAGS_IS_PERIODIC;
        if (ascendingViolations == 0)
            flags |= MTS_ESP_FLAGS_IS_MONOTONIC;
        if (descendingViolations == 0)
            flags |= MTS_ESP_FLAGS_IS_MONOTONIC | MTS_ESP_FLAGS_IS_INVERTED;
        return flags;
    }

    int notifyKeyForRetuning()
    {
        if (global.GetNotifyKeyForRetuningWithId)
            return global.GetNotifyKeyForRetuningWithId(boundSourceId());
        return (boundSourceId() == -1 && global.GetNotifyKeyForRetuning) ? global.GetNotifyKeyForRetuning() : 0;
    }

    // The id of the source actually being followed, resolving the default source if not bound.
    int followedSourceId() const
    {
        int id = boundSourceId();
        return (id == -1 && global.GetDefaultSourceId) ? global.GetDefaultSourceId(true) : id;
    }

    // Returns true if the effective tuning has changed since the last call: either the source's
    // notify key (when connected) or the local tuning table's notify key (when not), the connection
    // state itself (connecting/disconnecting from a source), or which source is being followed
    // (notify keys are per source, so two sources' keys can coincide).
    bool hasTuningChanged()
    {
        bool src = hasSource();
        int key = src ? notifyKeyForRetuning() : localTuningNotifyKey;
        int followed = src ? followedSourceId() : -1;

        bool changed = !tuningChangeInitialized || src != lastHadSourceForNotify || key != lastNotifyKeyForRetuning || followed != lastFollowedSourceId;

        tuningChangeInitialized = true;
        lastHadSourceForNotify = src;
        lastNotifyKeyForRetuning = key;
        lastFollowedSourceId = followed;

        return changed;
    }

    enum eSysexState
    {
        eIgnoring = 0,
        eMatchingSysex,
        eSysexValid,
        eMatchingMTS,
        eMatchingBank,
        eMatchingProg,
        eMatchingChannel,
        eTuningName,
        eNumTunings,
        eTuningData,
        eCheckSum
    };

    enum eMTSFormat
    {
        eRequest = 0,
        eBulk,
        eSingle,
        eScaleOctOneByte,
        eScaleOctTwoByte,
        eScaleOctOneByteExt,
        eScaleOctTwoByteExt
    };

    uint32_t binding; // see packBinding(), only accessed through the atomic functions above
    int entry; // handle for this client's entry in the library, which lets a source list it, or -1 if it has none

    double localFreqs[128];
    Tuning localTunings[128];
    Tuning globalTunings[128];
    Tuning globalMultichannelTunings[16][128];

    char tuningName[17];

    double periodRatioLocal;
    double periodSemitones;

    signed char mapSizeLocal;
    signed char mapStartKeyLocal;
    signed char refKeyLocal;

    bool supportsNoteFiltering;
    bool supportsMultiChannelNoteFiltering;
    bool supportsMultiChannelTuning;
    bool freqRequestReceived;
    bool receivedMTSSysEx;
    bool receivedSingleNoteSysEx;

    // Sign of (localFreqs[i+1] - localFreqs[i]) for each adjacent pair, maintained incrementally by
    // updateLocalMonotonicity() as notes are retuned: -1 (descending step), 0 (equal), 1 (ascending
    // step).
    signed char pairSign[127];
    int ascendingViolations; // monotonic increasing if this == 0
    int descendingViolations; // monotonic decreasing if this == 0

    int localTuningNotifyKey; // bumped whenever an MTS SysEx message actually changes local note frequencies or keyboard mapping
    bool tuningChangeInitialized;
    bool lastHadSourceForNotify;
    int lastNotifyKeyForRetuning;
    int lastFollowedSourceId;
};

static char freqToNoteET(double freq)
{
    if (isnan(freq))
        return static_cast<char>(60);

    // filter out frequencies that are almost exactly at MIDI boundaries
    if (freq < 8.3) // corresponds to 0 < n < 0.5
        return static_cast<char>(0);
    if (freq > 12400.0) // corresponds to 126.5 < n < 127
        return static_cast<char>(127);

    static const double kInv440 = 1.0 / 440.0;
    long n = 69 + lround(12.0 * log2(freq * kInv440));
    return static_cast<char>(n);
}

// clang-format off
MTSClient* MTS_RegisterClient()                                                         { return new MTSClient; }
void MTS_DeregisterClient(MTSClient *c)                                                 { delete c; }
bool MTS_HasSource(MTSClient *c)                                                        { return c ? c->hasSource() : false; }
bool MTS_HasMaster(MTSClient *c)                                                        { return MTS_HasSource(c); }
bool MTS_SourceIsBypassed(MTSClient *c)                                                 { return c ? c->sourceIsBypassed() : false; }
bool MTS_Client_ShouldUpdateLibrary()                                                   { return global.GetVersionNumber ? (global.GetVersionNumber() < MTS_ESP_LIB_VERSION_INT) : false; }

bool MTS_ShouldFilterNote(MTSClient *c, char midinote, signed char midichannel)         { return c ? c->shouldFilterNote(midinote & 127, midichannel) : false; }
double MTS_NoteToFrequency(MTSClient *c, char midinote, signed char midichannel)        { return c ? c->freq(midinote, midichannel) : global.twelveTet[midinote & 127]; }
double MTS_RetuningAsRatio(MTSClient *c, char midinote, signed char midichannel)        { return c ? c->ratio(midinote, midichannel) : 1.0; }
double MTS_RetuningInSemitones(MTSClient *c, char midinote, signed char midichannel)    { return c ? c->semitones(midinote, midichannel) : 0.0; }
const char *MTS_GetScaleName(MTSClient *c)                                              { return c ? c->getScaleName() : ""; }
double MTS_GetPeriodRatio(MTSClient *c)                                                 { return c ? c->getPeriodRatio() : 2.0; }
double MTS_GetPeriodSemitones(MTSClient *c)                                             { return c ? c->getPeriodSemitones() : 12.0; }
signed char MTS_GetMapSize(MTSClient *c)                                                { return c ? c->getMapSize() : static_cast<signed char>(12); }
signed char MTS_GetMapStartKey(MTSClient *c)                                            { return c ? c->getMapStartKey() : static_cast<signed char>(60); }
signed char MTS_GetRefKey(MTSClient *c)                                                 { return c ? c->getRefKey() : static_cast<signed char>(69); }
int MTS_GetSourceFlags(MTSClient *c)                                                    { return c ? c->getSourceFlags() : MTS_ESP_FLAGS_VALID | MTS_ESP_FLAGS_IS_PERIODIC | MTS_ESP_FLAGS_IS_MONOTONIC; }

void MTS_SetClientName(MTSClient *c, const char *name)                                  { if (c) c->setName(name); }
void MTS_SetSourceId(MTSClient *c, int sourceId)                                        { if (c) c->setSourceId(sourceId); }
int MTS_GetSourceId(MTSClient *c)                                                       { return c ? c->getSourceId() : -1; }
int MTS_GetNumRegisteredSources()                                                       { return global.GetNumRegisteredSources ? global.GetNumRegisteredSources() : 0; }
int MTS_GetRegisteredSourceIds(int *outIds, int maxCount)                               { return global.GetRegisteredSourceIds ? global.GetRegisteredSourceIds(outIds, maxCount) : 0; }
int MTS_GetDefaultSourceId()                                                            { return global.GetDefaultSourceId ? global.GetDefaultSourceId(true) : -1; }
const char *MTS_GetSourceName(int sourceId)                                             { return global.GetSourceName ? global.GetSourceName(sourceId) : ""; }
bool MTS_HasLegacySource()                                                              { return global.HasLegacySource ? global.HasLegacySource() : (global.HasMaster ? global.HasMaster() : false); }
const char *MTS_GetScaleNameWithId(int sourceId)                                        { return global.GetScaleNameWithId ? global.GetScaleNameWithId(sourceId) : ""; }

bool MTS_ParseMIDIDataU(MTSClient *c, const unsigned char *buffer, int len)             { return c ? c->parseMIDIData(buffer, len) : false; }
bool MTS_ParseMIDIData(MTSClient *c, const signed char *buffer, int len)                { return c ? c->parseMIDIData(reinterpret_cast<const unsigned char *>(buffer), len) : false; }
bool MTS_HasReceivedMTSSysEx(MTSClient *c)                                              { return c ? c->hasReceivedMTSSysEx() : false; }

bool MTS_HasTuningChanged(MTSClient *c)                                                 { return c ? c->hasTuningChanged() : false; }
char MTS_FrequencyToNote(MTSClient *c, double freq, signed char midichannel)            { return c ? c->freqToNote(freq, midichannel) : freqToNoteET(freq); }
char MTS_FrequencyToNoteAndChannel(MTSClient *c, double freq, signed char *midichannel) { if (c) return c->freqToNote(freq, midichannel); if (midichannel) *midichannel = 0; return freqToNoteET(freq); }

// clang-format on
double MTS_RetunePitchExpression(MTSClient *c, char midinote, signed char midichannel, double semitonesIn)
{
    if (!c)
        return semitonesIn;

    double noteTuning = MTS_RetuningInSemitones(c, midinote, midichannel);
    double pitch = midinote + semitonesIn;
    int iPitch = static_cast<int>(floor(pitch));

    // Lowest key of the pair the pitch lies between, kept within the keyboard
    const int clampedKey = iPitch < 0 ? 0 : (iPitch > 126 ? 126 : iPitch);
    int loKey = clampedKey;
    int hiKey = loKey + 1;

    while (loKey >= 0 && c->noteIsFiltered(static_cast<char>(loKey), midichannel)) // find next lowest key that isn't filtered
        loKey--;
    if (loKey < 0) // negative bend and all notes filtered below
    {
        loKey = hiKey;
        while (loKey < midinote && c->noteIsFiltered(static_cast<char>(loKey), midichannel))
            loKey++;
        return semitonesIn + MTS_RetuningInSemitones(c, static_cast<char>(loKey), midichannel) - noteTuning;
    }

    while (hiKey <= 127 && c->noteIsFiltered(static_cast<char>(hiKey), midichannel)) // find next highest key that isn't filtered
        hiKey++;
    if (hiKey > 127) // positive bend and all notes filtered above
    {
        hiKey = clampedKey;
        while (hiKey > midinote && c->noteIsFiltered(static_cast<char>(hiKey), midichannel))
            hiKey--;
        return semitonesIn + MTS_RetuningInSemitones(c, static_cast<char>(hiKey), midichannel) - noteTuning;
    }

    double diff = static_cast<double>(hiKey - loKey);
    double frac = fmin(fmax(pitch - static_cast<double>(loKey), 0.0), diff) / diff;
    double loRetune = MTS_RetuningInSemitones(c, static_cast<char>(loKey), midichannel);
    double hiRetune = MTS_RetuningInSemitones(c, static_cast<char>(hiKey), midichannel);
    double expressionTuning = ((1.0 - frac) * loRetune) + (frac * hiRetune);
    return semitonesIn + expressionTuning - noteTuning;
}
