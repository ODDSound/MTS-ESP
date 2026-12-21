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

#include "MtsEspSource.h"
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
#include <stdlib.h>
#include <unistd.h>
#endif
#endif
#include <stdio.h>
#include <string.h>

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

// Any function's address, cast to its real type once looked up. GCC accepts casts between this and
// any other function pointer type without a warning.
typedef void (*mts_esp_proc)(void);
typedef int (*mts_int__void)(void);
typedef int (*mts_int__bool)(bool);
typedef void (*mts_void__int_pConstInt_pInt)(int, const int *, int *);
typedef int (*mts_int__int_pChar_int_pInt)(int, char *, int, int *);
typedef void (*mts_void__int)(int);
typedef bool (*mts_bool__void)(void);
typedef void (*mts_void__void)(void);
typedef bool (*mts_bool__int)(int);
typedef bool (*mts_bool__bool_int)(bool, int);
typedef void (*mts_void__pConstChar_int)(const char *, int);
typedef void (*mts_void__pConstDouble_int)(const double *, int);
typedef void (*mts_void__double_char_int)(double, char, int);
typedef void (*mts_void__double_int)(double, int);
typedef void (*mts_void__schar_int)(signed char, int);
typedef void (*mts_void__int_int)(int, int);
typedef void (*mts_void__bool_char_schar_int)(bool, char, signed char, int);
typedef void (*mts_void__pConstInt32_int)(const int32_t *, int);
typedef void (*mts_void__bool_schar_int)(bool, signed char, int);
typedef void (*mts_void__pConstDouble_schar_int)(const double *, signed char, int);
typedef void (*mts_void__double_char_schar_int)(double, char, signed char, int);
typedef void (*mts_void__pConstInt32_schar_int)(const int32_t *, signed char, int);
typedef void (*mts_void__pVoid)(void *);
typedef void (*mts_void__pConstDouble)(const double *);
typedef void (*mts_void__double_char)(double, char);
typedef void (*mts_void__pConstChar)(const char *);
typedef void (*mts_void__double)(double);
typedef void (*mts_void__schar)(signed char);
typedef void (*mts_void__bool_char_schar)(bool, char, signed char);
typedef void (*mts_void__bool_schar)(bool, signed char);
typedef void (*mts_void__pConstInt32)(const int32_t *);
typedef void (*mts_void__pConstInt32_schar)(const int32_t *, signed char);
typedef void (*mts_void__pConstDouble_schar)(const double *, signed char);
typedef void (*mts_void__double_char_schar)(double, char, signed char);

struct MtsEspSourceGlobal
{
    MtsEspSourceGlobal()
    : GetVersionNumber(0)
    , RegisterSource(0)
    , DeregisterSource(0)
    , RegisterSourcesWithSavedIds(0)
    , HasIPC(0)
    , HasCrashDetection(0)
    , Reinitialize(0)
    , ReinitializeSource(0)
    , SetDefaultSource(0)
    , GetDefaultSourceId(0)
    , GetNumRegisteredSources(0)
    , SetSourceName(0)
    , GetNumClients(0)
    , GetClientNames(0)
    , GetClientChangeCount(0)
    , SetNoteTuningsWithId(0)
    , SetNoteTuningWithId(0)
    , SetScaleNameWithId(0)
    , SetPeriodRatioWithId(0)
    , SetMapSizeWithId(0)
    , SetMapStartKeyWithId(0)
    , SetRefKeyWithId(0)
    , SetSourceFlagsWithId(0)
    , SetSourceBypassedWithId(0)
    , FilterNoteWithId(0)
    , SetNoteFilterWithId(0)
    , ClearNoteFilterWithId(0)
    , SetMultiChannelWithId(0)
    , SetMultiChannelNoteTuningsWithId(0)
    , SetMultiChannelNoteTuningWithId(0)
    , FilterNoteMultiChannelWithId(0)
    , SetNoteFilterMultiChannelWithId(0)
    , ClearNoteFilterMultiChannelWithId(0)
    , HasMaster(0)
    , CanRegisterMaster(0)
    , RegisterMaster(0)
    , DeregisterMaster(0)
    , SetNoteTunings(0)
    , SetNoteTuning(0)
    , SetScaleName(0)
    , SetPeriodRatio(0)
    , SetMapSize(0)
    , SetMapStartKey(0)
    , SetRefKey(0)
    , FilterNote(0)
    , SetNoteFilter(0)
    , ClearNoteFilter(0)
    , SetMultiChannel(0)
    , SetMultiChannelNoteTunings(0)
    , SetMultiChannelNoteTuning(0)
    , FilterNoteMultiChannel(0)
    , SetNoteFilterMultiChannel(0)
    , ClearNoteFilterMultiChannel(0)
    , handle(0)
    {
        load_lib();
    }

    mts_int__void GetVersionNumber;

    mts_int__void RegisterSource;
    mts_void__int DeregisterSource;
    mts_void__int_pConstInt_pInt RegisterSourcesWithSavedIds;
    mts_bool__void HasIPC;
    mts_bool__void HasCrashDetection;
    mts_void__void Reinitialize;
    mts_void__int ReinitializeSource;
    mts_bool__int SetDefaultSource;
    mts_int__bool GetDefaultSourceId;
    mts_int__void GetNumRegisteredSources;
    mts_void__pConstChar_int SetSourceName;
    mts_int__void GetNumClients;
    mts_int__int_pChar_int_pInt GetClientNames;
    mts_int__void GetClientChangeCount;

    mts_void__pConstDouble_int SetNoteTuningsWithId;
    mts_void__double_char_int SetNoteTuningWithId;
    mts_void__pConstChar_int SetScaleNameWithId;
    mts_void__double_int SetPeriodRatioWithId;
    mts_void__schar_int SetMapSizeWithId;
    mts_void__schar_int SetMapStartKeyWithId;
    mts_void__schar_int SetRefKeyWithId;
    mts_void__int_int SetSourceFlagsWithId;
    mts_bool__bool_int SetSourceBypassedWithId;
    mts_void__bool_char_schar_int FilterNoteWithId;
    mts_void__pConstInt32_int SetNoteFilterWithId;
    mts_void__int ClearNoteFilterWithId;
    mts_void__bool_schar_int SetMultiChannelWithId;
    mts_void__pConstDouble_schar_int SetMultiChannelNoteTuningsWithId;
    mts_void__double_char_schar_int SetMultiChannelNoteTuningWithId;
    mts_void__bool_char_schar_int FilterNoteMultiChannelWithId;
    mts_void__pConstInt32_schar_int SetNoteFilterMultiChannelWithId;
    mts_void__schar_int ClearNoteFilterMultiChannelWithId;

    mts_bool__void HasMaster;
    mts_bool__void CanRegisterMaster;
    mts_void__pVoid RegisterMaster;
    mts_void__void DeregisterMaster;
    mts_void__pConstDouble SetNoteTunings;
    mts_void__double_char SetNoteTuning;
    mts_void__pConstChar SetScaleName;
    mts_void__double SetPeriodRatio;
    mts_void__schar SetMapSize;
    mts_void__schar SetMapStartKey;
    mts_void__schar SetRefKey;
    mts_void__bool_char_schar FilterNote;
    mts_void__pConstInt32 SetNoteFilter;
    mts_void__void ClearNoteFilter;
    mts_void__bool_schar SetMultiChannel;
    mts_void__pConstDouble_schar SetMultiChannelNoteTunings;
    mts_void__double_char_schar SetMultiChannelNoteTuning;
    mts_void__bool_char_schar FilterNoteMultiChannel;
    mts_void__pConstInt32_schar SetNoteFilterMultiChannel;
    mts_void__schar ClearNoteFilterMultiChannel;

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

    ~MtsEspSourceGlobal()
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

    ~MtsEspSourceGlobal()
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
        GetVersionNumber                   = (mts_int__void)                    symbol("MTS_GetVersionNumber");

        RegisterSource                     = (mts_int__void)                    symbol("MTS_RegisterSource");
        DeregisterSource                   = (mts_void__int)                    symbol("MTS_DeregisterSource");
        RegisterSourcesWithSavedIds        = (mts_void__int_pConstInt_pInt)     symbol("MTS_RegisterSourcesWithSavedIds");
        HasIPC                             = (mts_bool__void)                   symbol("MTS_HasIPC");
        HasCrashDetection                  = (mts_bool__void)                   symbol("MTS_HasCrashDetection");
        Reinitialize                       = (mts_void__void)                   symbol("MTS_Reinitialize");
        ReinitializeSource                 = (mts_void__int)                    symbol("MTS_ReinitializeSource");
        SetDefaultSource                   = (mts_bool__int)                    symbol("MTS_SetDefaultSource");
        GetDefaultSourceId                 = (mts_int__bool)                    symbol("MTS_GetDefaultSourceId");
        GetNumRegisteredSources            = (mts_int__void)                    symbol("MTS_GetNumRegisteredSources");
        SetSourceName                      = (mts_void__pConstChar_int)         symbol("MTS_SetSourceName");
        GetNumClients                      = (mts_int__void)                    symbol("MTS_GetNumClients");
        GetClientNames                     = (mts_int__int_pChar_int_pInt)      symbol("MTS_GetClientNames");
        GetClientChangeCount               = (mts_int__void)                    symbol("MTS_GetClientChangeCount");

        SetNoteTuningsWithId               = (mts_void__pConstDouble_int)       symbol("MTS_SetNoteTuningsWithId");
        SetNoteTuningWithId                = (mts_void__double_char_int)        symbol("MTS_SetNoteTuningWithId");
        SetScaleNameWithId                 = (mts_void__pConstChar_int)         symbol("MTS_SetScaleNameWithId");
        SetPeriodRatioWithId               = (mts_void__double_int)             symbol("MTS_SetPeriodRatioWithId");
        SetMapSizeWithId                   = (mts_void__schar_int)              symbol("MTS_SetMapSizeWithId");
        SetMapStartKeyWithId               = (mts_void__schar_int)              symbol("MTS_SetMapStartKeyWithId");
        SetRefKeyWithId                    = (mts_void__schar_int)              symbol("MTS_SetRefKeyWithId");
        SetSourceFlagsWithId               = (mts_void__int_int)                symbol("MTS_SetSourceFlagsWithId");
        SetSourceBypassedWithId            = (mts_bool__bool_int)               symbol("MTS_SetSourceBypassedWithId");
        FilterNoteWithId                   = (mts_void__bool_char_schar_int)    symbol("MTS_FilterNoteWithId");
        SetNoteFilterWithId                = (mts_void__pConstInt32_int)        symbol("MTS_SetNoteFilterWithId");
        ClearNoteFilterWithId              = (mts_void__int)                    symbol("MTS_ClearNoteFilterWithId");
        SetMultiChannelWithId              = (mts_void__bool_schar_int)         symbol("MTS_SetMultiChannelWithId");
        SetMultiChannelNoteTuningsWithId   = (mts_void__pConstDouble_schar_int) symbol("MTS_SetMultiChannelNoteTuningsWithId");
        SetMultiChannelNoteTuningWithId    = (mts_void__double_char_schar_int)  symbol("MTS_SetMultiChannelNoteTuningWithId");
        FilterNoteMultiChannelWithId       = (mts_void__bool_char_schar_int)    symbol("MTS_FilterNoteMultiChannelWithId");
        SetNoteFilterMultiChannelWithId    = (mts_void__pConstInt32_schar_int)  symbol("MTS_SetNoteFilterMultiChannelWithId");
        ClearNoteFilterMultiChannelWithId  = (mts_void__schar_int)              symbol("MTS_ClearNoteFilterMultiChannelWithId");
        
        HasMaster                          = (mts_bool__void)                   symbol("MTS_HasMaster");
        CanRegisterMaster                  = (mts_bool__void)                   symbol("MTS_CanRegisterMaster");
        RegisterMaster                     = (mts_void__pVoid)                  symbol("MTS_RegisterMaster");
        DeregisterMaster                   = (mts_void__void)                   symbol("MTS_DeregisterMaster");
        SetNoteTunings                     = (mts_void__pConstDouble)           symbol("MTS_SetNoteTunings");
        SetNoteTuning                      = (mts_void__double_char)            symbol("MTS_SetNoteTuning");
        SetScaleName                       = (mts_void__pConstChar)             symbol("MTS_SetScaleName");
        SetPeriodRatio                     = (mts_void__double)                 symbol("MTS_SetPeriodRatio");
        SetMapSize                         = (mts_void__schar)                  symbol("MTS_SetMapSize");
        SetMapStartKey                     = (mts_void__schar)                  symbol("MTS_SetMapStartKey");
        SetRefKey                          = (mts_void__schar)                  symbol("MTS_SetRefKey");
        FilterNote                         = (mts_void__bool_char_schar)        symbol("MTS_FilterNote");
        SetNoteFilter                      = (mts_void__pConstInt32)            symbol("MTS_SetNoteFilter");
        ClearNoteFilter                    = (mts_void__void)                   symbol("MTS_ClearNoteFilter");
        SetMultiChannel                    = (mts_void__bool_schar)             symbol("MTS_SetMultiChannel");
        SetMultiChannelNoteTunings         = (mts_void__pConstDouble_schar)     symbol("MTS_SetMultiChannelNoteTunings");
        SetMultiChannelNoteTuning          = (mts_void__double_char_schar)      symbol("MTS_SetMultiChannelNoteTuning");
        FilterNoteMultiChannel             = (mts_void__bool_char_schar)        symbol("MTS_FilterNoteMultiChannel");
        SetNoteFilterMultiChannel          = (mts_void__pConstInt32_schar)      symbol("MTS_SetNoteFilterMultiChannel");
        ClearNoteFilterMultiChannel        = (mts_void__schar)                  symbol("MTS_ClearNoteFilterMultiChannel");
        // clang-format on
    }
};

static MtsEspSourceGlobal global;

int MTS_RegisterSource()
{
    if (global.RegisterSource)
        return global.RegisterSource();
    if (global.RegisterMaster)
    {
        if (MTS_CanRegisterMaster())
        {
            global.RegisterMaster(0);
            return MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB;
        }
        return MTS_ESP_ERROR_SINGLE_SOURCE_LIB_UNAVAILABLE;
    }
    return MTS_ESP_ERROR_LIBRARY_NOT_LOADED;
}

void MTS_DeregisterSource(int sourceId)
{
    if (global.DeregisterSource)
        global.DeregisterSource(sourceId);
    else if (global.DeregisterMaster && sourceId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
        global.DeregisterMaster(); // only for an id from a successful registration, a failed one mustn't deregister whichever source holds the master
}

static bool sourceConnected(int id) { return id >= 0 || id == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB; }
static bool validSavedId(int id) { return id >= -1 && id < kMtsEspMaxSources; }

bool MTS_RegisterSourcesWithSavedIds(int count, const int *savedIds, int *assignedIds, int *sourceIndex, int *error)
{
    if (count <= 0 || count > kMtsEspMaxSources || !savedIds || !assignedIds)
        return false; // a developer error
    int saved[kMtsEspMaxSources];
    for (int i = 0; i < count; i++)
        saved[i] = validSavedId(savedIds[i]) ? savedIds[i] : -1; // reported below

    if (global.RegisterSourcesWithSavedIds)
    {
        global.RegisterSourcesWithSavedIds(count, saved, assignedIds);
    }
    else
    {
        // No library, or a single-source one, which ignores ids. A source already connected keeps
        // the only slot, otherwise the first source which isn't connected tries to take it.
        bool inUse = false;
        for (int i = 0; i < count; i++)
            if (assignedIds[i] == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
                inUse = true;
        for (int i = 0; i < count; i++)
        {
            if (sourceConnected(assignedIds[i]))
                continue;
            if (inUse && global.RegisterMaster)
                assignedIds[i] = MTS_ESP_ERROR_SINGLE_SOURCE_LIB_IN_USE_BY_PLUGIN;
            else
                inUse = (assignedIds[i] = MTS_RegisterSource()) == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB;
        }
    }

    // Pick the first problem to tell the user about: a source which isn't connected, then an
    // invalid saved id, then, with crash detection off, a source which didn't get its saved id, as
    // a crashed source may hold it. A source which can't connect comes first, as the user may be
    // able to fix it by re-initializing, which the message for an invalid id doesn't offer. A
    // saved id held by another of these sources isn't reported, as re-initializing that slot would
    // cut it off.
    int index = -1, code = 0;
    for (int i = 0; i < count && index < 0; i++)
        if (!sourceConnected(assignedIds[i]))
        {
            index = i;
            code = assignedIds[i];
        }
    for (int i = 0; i < count && index < 0; i++)
        if (!validSavedId(savedIds[i]))
        {
            index = i;
            code = MTS_ESP_ERROR_INVALID_ID;
        }
    if (index < 0 && MTS_HasIPC() && !MTS_HasCrashDetection())
    {
        for (int i = 0; i < count && index < 0; i++)
        {
            if (assignedIds[i] < 0 || saved[i] < 0 || assignedIds[i] == saved[i])
                continue;
            bool heldByList = false;
            for (int j = 0; j < count; j++)
                if (assignedIds[j] == saved[i])
                    heldByList = true;
            if (!heldByList)
            {
                index = i;
                code = MTS_ESP_ERROR_ID_UNAVAILABLE;
            }
        }
    }
    if (index < 0)
        return false;
    if (sourceIndex)
        *sourceIndex = index;
    if (error)
        *error = code;
    return true;
}

bool MTS_RegisterSourceWithSavedId(int savedId, int *assignedId, int *error)
{
    if (!assignedId)
        return false;
    return MTS_RegisterSourcesWithSavedIds(1, &savedId, assignedId, 0, error);
}

bool MTS_GetErrorMessage(int errorCode, int savedSourceId, char *str, unsigned int *size)
{
    const bool strValid = str && size && (*size > 0);
    bool canReinitializeMtsEsp = false;

    if (strValid)
        str[0] = '\0'; // an unrecognized error code writes no message

    if (errorCode == MTS_ESP_ERROR_LIBRARY_NOT_LOADED && strValid)
        snprintf(str, *size, "%s", "MTS-ESP library not installed or could not be loaded.");

    // MTS_ESP_ERROR_ID_UNAVAILABLE is never returned for an invalid saved id, so an invalid one here
    // means the wrong saved id was passed. Re-initialize mustn't be offered, as it would clear the
    // wrong slot, or the whole library for -1.
    const bool savedIdInvalid = savedSourceId < 0 || savedSourceId >= kMtsEspMaxSources;
    if (errorCode == MTS_ESP_ERROR_INVALID_ID || (errorCode == MTS_ESP_ERROR_ID_UNAVAILABLE && savedIdInvalid))
    {
        if (strValid)
            snprintf(str, *size, "Attempting to register with invalid source ID: %d.", savedSourceId + 1);
    }
    else if (errorCode == MTS_ESP_ERROR_ID_UNAVAILABLE)
    {
        if (MTS_HasIPC())
        {
            if (strValid)
                snprintf(str, *size, "Requested source ID: %d, already in use. A source may not have de-registered if it terminated abnormally. If you experienced a crash re-initialize the MTS-ESP library. It is advised to restart your DAW after this.", savedSourceId + 1);
            canReinitializeMtsEsp = true;
        }
        else if (strValid)
        {
            snprintf(str, *size, "Requested source ID: %d, already in use.", savedSourceId + 1);
        }
    }

    if (errorCode == MTS_ESP_ERROR_NO_FREE_SLOT)
    {
        if (MTS_HasIPC())
        {
            if (strValid)
                snprintf(str, *size, "%s", "Max number of MTS-ESP sources reached. No more than 16 sources may register. A source may not have de-registered if it terminated abnormally. If you experienced a crash re-initialize the MTS-ESP library. It is advised to restart your DAW after this.");
            canReinitializeMtsEsp = true;
        }
        else if (strValid)
        {
            snprintf(str, *size, "%s", "Max number of MTS-ESP sources reached. No more than 16 sources may register.");
        }
    }

    if (errorCode == MTS_ESP_ERROR_SINGLE_SOURCE_LIB_UNAVAILABLE)
    {
        if (MTS_HasIPC())
        {
            if (strValid)
                snprintf(str, *size, "%s", "Another MTS-ESP source plugin is already in use. The installed version of the MTS-ESP library only supports a single source. Update the installed MTS-ESP library to allow multiple sources. A source may not have de-registered if it terminated abnormally. If you experienced a crash re-initialize the MTS-ESP library. It is advised to restart your DAW after this.");
            canReinitializeMtsEsp = true;
        }
        else if (strValid)
        {
            snprintf(str, *size, "%s", "Another MTS-ESP source plugin is already in use. The installed version of the MTS-ESP library only supports a single source. Update the installed MTS-ESP library to allow multiple sources.");
        }
    }

    if (errorCode == MTS_ESP_ERROR_SINGLE_SOURCE_LIB_IN_USE_BY_PLUGIN && strValid) // re-initializing wouldn't help, this plug-in would take the slot again
        snprintf(str, *size, "%s", "The installed version of the MTS-ESP library only supports a single source, which this plugin is already using. Update the installed MTS-ESP library to allow multiple sources.");

    if (errorCode == MTS_ESP_ERROR_LEGACY_SOURCE_ACTIVE)
    {
        if (MTS_HasIPC() && !MTS_HasCrashDetection()) // with crash detection a crashed source is reclaimed on registering, so this one is live
        {
            if (strValid)
                snprintf(str, *size, "%s", "An MTS-ESP source plugin using an older version of MTS-ESP is in use. It can't be used alongside other sources, remove it or update it to a version which supports multiple sources. A source may not have de-registered if it terminated abnormally. If you experienced a crash re-initialize the MTS-ESP library. It is advised to restart your DAW after this.");
            canReinitializeMtsEsp = true;
        }
        else if (strValid)
        {
            snprintf(str, *size, "%s", "An MTS-ESP source plugin using an older version of MTS-ESP is in use. It can't be used alongside other sources, remove it or update it to a version which supports multiple sources.");
        }
    }

    if (errorCode == MTS_ESP_ERROR_NOT_INITIALIZED && strValid)
        snprintf(str, *size, "%s", "MTS-ESP library failed to initialize. Contact info@oddsound.com for support.");

    if (strValid && str[0])
    {
        str[*size - 1] = '\0';
        *size = static_cast<unsigned int>(strlen(str) + 1);
    }
    else if (size)
    {
        *size = 0;
    }

    return canReinitializeMtsEsp;
}

// clang-format off
bool MTS_HasIPC()                                                   { return global.HasIPC ? global.HasIPC() : false; }
bool MTS_HasCrashDetection()                                        { return global.HasCrashDetection ? global.HasCrashDetection() : false; }
void MTS_Reinitialize()                                             { MTS_ReinitializeSource(-1); }
void MTS_ReinitializeSource(int sourceId)                           { if (global.ReinitializeSource) global.ReinitializeSource(sourceId); else if (sourceId == -1 && global.Reinitialize) global.Reinitialize(); }
bool MTS_SetDefaultSource(int sourceId)                             { return global.SetDefaultSource ? global.SetDefaultSource(sourceId) : false; }
int  MTS_Source_GetDefaultSourceId(bool resolveDefault)             { return global.GetDefaultSourceId ? global.GetDefaultSourceId(resolveDefault) : -1; }
int  MTS_Source_GetNumRegisteredSources()                           { return global.GetNumRegisteredSources ? global.GetNumRegisteredSources() : 0; }
bool MTS_Source_ShouldUpdateLibrary()                               { return global.GetVersionNumber ? (global.GetVersionNumber() < MTS_ESP_LIB_VERSION_INT) : false; }
void MTS_SetSourceName(const char *name, int sourceId)              { if (global.SetSourceName) global.SetSourceName(name, sourceId); }
int  MTS_GetNumClients()                                            { return global.GetNumClients ? global.GetNumClients() : 0; }
// clang-format on

int MTS_GetClientNames(char names[][kMtsEspClientNameSize], int maxNames, int *numUnnamed, int sourceId)
{
    if (global.GetClientNames)
    {
        int unnamed = 0;
        int named = global.GetClientNames(sourceId, names ? names[0] : 0, maxNames, &unnamed);
        if (numUnnamed)
            *numUnnamed = unnamed;
        return named;
    }
    // A single-source library, on which every client follows the only source, or no library
    if (numUnnamed)
        *numUnnamed = sourceId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB ? MTS_GetNumClients() : 0;
    return 0;
}

// A single-source library can't list clients, so the count is all that can change
int MTS_GetClientChangeCount() { return global.GetClientChangeCount ? global.GetClientChangeCount() : MTS_GetNumClients(); }

// sourceId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB (i.e. -1, the default when omitted, see
// MtsEspSource.h section 11) is not a real registered source id, so it always routes through the
// no-id functions in the MTS-ESP dynamic library instead of the *WithId dylib symbols, regardless
// of whether that library is actually an older single-source version.

void MTS_SetNoteTunings(const double *freqs, int sourceId)
{
    if (sourceId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
    {
        if (global.SetNoteTunings)
            global.SetNoteTunings(freqs);
    }
    else if (global.SetNoteTuningsWithId)
        global.SetNoteTuningsWithId(freqs, sourceId);
}

void MTS_SetNoteTuning(double freq, char midinote, int sourceId)
{
    if (sourceId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
    {
        if (global.SetNoteTuning)
            global.SetNoteTuning(freq, midinote);
    }
    else if (global.SetNoteTuningWithId)
        global.SetNoteTuningWithId(freq, midinote, sourceId);
}

void MTS_SetScaleName(const char *name, int sourceId)
{
    if (sourceId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
    {
        if (global.SetScaleName)
            global.SetScaleName(name);
    }
    else if (global.SetScaleNameWithId)
        global.SetScaleNameWithId(name, sourceId);
}

void MTS_SetPeriodRatio(double periodRatio, int sourceId)
{
    if (sourceId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
    {
        if (global.SetPeriodRatio)
            global.SetPeriodRatio(periodRatio);
    }
    else if (global.SetPeriodRatioWithId)
        global.SetPeriodRatioWithId(periodRatio, sourceId);
}

void MTS_SetMapSize(signed char size, int sourceId)
{
    if (sourceId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
    {
        if (global.SetMapSize)
            global.SetMapSize(size);
    }
    else if (global.SetMapSizeWithId)
        global.SetMapSizeWithId(size, sourceId);
}

void MTS_SetMapStartKey(signed char key, int sourceId)
{
    if (sourceId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
    {
        if (global.SetMapStartKey)
            global.SetMapStartKey(key);
    }
    else if (global.SetMapStartKeyWithId)
        global.SetMapStartKeyWithId(key, sourceId);
}

void MTS_SetRefKey(signed char key, int sourceId)
{
    if (sourceId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
    {
        if (global.SetRefKey)
            global.SetRefKey(key);
    }
    else if (global.SetRefKeyWithId)
        global.SetRefKeyWithId(key, sourceId);
}

void MTS_SetSourceFlags(int flags, int sourceId)
{
    if (global.SetSourceFlagsWithId)
        global.SetSourceFlagsWithId(flags, sourceId);
}

bool MTS_SetSourceBypassed(bool bypassed, int sourceId)
{
    return global.SetSourceBypassedWithId ? global.SetSourceBypassedWithId(bypassed, sourceId) : false;
}

void MTS_FilterNote(bool doFilter, char midinote, signed char midichannel, int sourceId)
{
    if (sourceId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
    {
        if (global.FilterNote)
            global.FilterNote(doFilter, midinote, midichannel);
    }
    else if (global.FilterNoteWithId)
        global.FilterNoteWithId(doFilter, midinote, midichannel, sourceId);
}

void MTS_SetNoteFilter(const int32_t *filter, int sourceId)
{
    if (sourceId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
    {
        if (global.SetNoteFilter)
            global.SetNoteFilter(filter);
    }
    else if (global.SetNoteFilterWithId)
        global.SetNoteFilterWithId(filter, sourceId);
}

void MTS_ClearNoteFilter(int sourceId)
{
    if (sourceId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
    {
        if (global.ClearNoteFilter)
            global.ClearNoteFilter();
    }
    else if (global.ClearNoteFilterWithId)
        global.ClearNoteFilterWithId(sourceId);
}

void MTS_SetMultiChannel(bool set, signed char midichannel, int sourceId)
{
    if (sourceId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
    {
        if (global.SetMultiChannel)
            global.SetMultiChannel(set, midichannel);
    }
    else if (global.SetMultiChannelWithId)
        global.SetMultiChannelWithId(set, midichannel, sourceId);
}

void MTS_SetMultiChannelNoteTunings(const double *freqs, signed char midichannel, int sourceId)
{
    if (sourceId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
    {
        if (global.SetMultiChannelNoteTunings)
            global.SetMultiChannelNoteTunings(freqs, midichannel);
    }
    else if (global.SetMultiChannelNoteTuningsWithId)
        global.SetMultiChannelNoteTuningsWithId(freqs, midichannel, sourceId);
}

void MTS_SetMultiChannelNoteTuning(double freq, char midinote, signed char midichannel, int sourceId)
{
    if (sourceId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
    {
        if (global.SetMultiChannelNoteTuning)
            global.SetMultiChannelNoteTuning(freq, midinote, midichannel);
    }
    else if (global.SetMultiChannelNoteTuningWithId)
        global.SetMultiChannelNoteTuningWithId(freq, midinote, midichannel, sourceId);
}

void MTS_FilterNoteMultiChannel(bool doFilter, char midinote, signed char midichannel, int sourceId)
{
    if (sourceId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
    {
        if (global.FilterNoteMultiChannel)
            global.FilterNoteMultiChannel(doFilter, midinote, midichannel);
    }
    else if (global.FilterNoteMultiChannelWithId)
        global.FilterNoteMultiChannelWithId(doFilter, midinote, midichannel, sourceId);
}

void MTS_SetNoteFilterMultiChannel(const int32_t *filter, signed char midichannel, int sourceId)
{
    if (sourceId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
    {
        if (global.SetNoteFilterMultiChannel)
            global.SetNoteFilterMultiChannel(filter, midichannel);
    }
    else if (global.SetNoteFilterMultiChannelWithId)
        global.SetNoteFilterMultiChannelWithId(filter, midichannel, sourceId);
}

void MTS_ClearNoteFilterMultiChannel(signed char midichannel, int sourceId)
{
    if (sourceId == MTS_ESP_REGISTERED_WITH_SINGLE_SOURCE_LIB)
    {
        if (global.ClearNoteFilterMultiChannel)
            global.ClearNoteFilterMultiChannel(midichannel);
    }
    else if (global.ClearNoteFilterMultiChannelWithId)
        global.ClearNoteFilterMultiChannelWithId(midichannel, sourceId);
}

bool MTS_CanRegisterMaster()
{
    if (global.CanRegisterMaster) // this function is not provided by older single-source versions of the lib
        return global.CanRegisterMaster(); // use this code path if available
    return global.HasMaster ? !global.HasMaster() : false; // old way of checking whether a source can register
}

// clang-format off
void MTS_RegisterMaster()             { if (global.RegisterMaster) global.RegisterMaster(0); }
void MTS_DeregisterMaster()           { if (global.DeregisterMaster) global.DeregisterMaster(); }
bool MTS_Master_ShouldUpdateLibrary() { return MTS_Source_ShouldUpdateLibrary(); }
