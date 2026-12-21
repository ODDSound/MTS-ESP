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

#include "MtsEspLib.h"
#include "../../include/MtsEspGlobals.h"
#include <atomic>
#include <ctype.h>
#include <float.h>
#include <math.h>
#include <mutex>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(WIN32) || defined(_WIN32) || defined(__WIN32__) || defined(__NT__) || defined(__TOS_WIN__) || defined(_MSC_VER)
#define MTS_ESP_WIN
#ifdef WINAPI
#undef WINAPI
#endif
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
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/proc.h>
#include <sys/sysctl.h>
#else
#include <pwd.h>
#endif
#endif

#if !defined(MTS_ESP_WIN) && !defined(__APPLE__)
// Writes the user's home folder followed by subpath to buffer, returning false if the home folder
// can't be found or the result wouldn't fit. Uses HOME, or the password database if HOME isn't set.
// XDG_CONFIG_HOME and similar are ignored on purpose, as Flatpak points them into each app's own
// folder, and every process run by a user has to find the same files. Used here for the per-user
// config file, for systems without a writable /usr/local such as NixOS, or a DAW installed with
// Flatpak. The client and source files each have a copy of this too, which they also use to find a
// per-user library.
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

// Best-effort OS-level process-identity checks, used only by the crash recovery slot sweep further
// down, never on the process thread. A "not found" result and a start-time mismatch (pid recycled
// by an unrelated process) are both treated as "dead". Any ambiguous/unqueryable case is treated as
// "alive" to fail safe against stealing a live source's slot.
enum ProcessQueryResult
{
    kProcessNotFound,
    kProcessAliveKnownStart,
    kProcessAliveUnknownStart
};

#ifdef MTS_ESP_WIN
static uint32_t currentProcessId() { return static_cast<uint32_t>(GetCurrentProcessId()); }

static ProcessQueryResult queryProcess(uint32_t pid, uint64_t *outStartTime)
{
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (!h)
        return GetLastError() == ERROR_ACCESS_DENIED ? kProcessAliveUnknownStart : kProcessNotFound;
    DWORD exitCode = STILL_ACTIVE;
    if (GetExitCodeProcess(h, &exitCode) && exitCode != STILL_ACTIVE)
    {
        CloseHandle(h);
        return kProcessNotFound;
    }
    FILETIME creation, exit, kernelT, userT;
    ProcessQueryResult result = kProcessAliveUnknownStart;
    if (GetProcessTimes(h, &creation, &exit, &kernelT, &userT))
    {
        ULARGE_INTEGER t;
        t.LowPart = creation.dwLowDateTime;
        t.HighPart = creation.dwHighDateTime;
        if (outStartTime)
            *outStartTime = t.QuadPart;
        result = kProcessAliveKnownStart;
    }
    CloseHandle(h);
    return result;
}
#elif defined(__APPLE__)
static uint32_t currentProcessId() { return static_cast<uint32_t>(getpid()); }

static ProcessQueryResult queryProcess(uint32_t pid, uint64_t *outStartTime)
{
    if (kill(static_cast<pid_t>(pid), 0) != 0 && errno == ESRCH)
        return kProcessNotFound;
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast<int>(pid)};
    struct kinfo_proc info;
    size_t len = sizeof(info);
    if (sysctl(mib, 4, &info, &len, nullptr, 0) != 0 || len == 0)
        return kProcessAliveUnknownStart;
    if (info.kp_proc.p_stat == SZOMB) // crashed, its parent just hasn't reaped it yet
        return kProcessNotFound;
    if (outStartTime)
        *outStartTime = static_cast<uint64_t>(info.kp_proc.p_starttime.tv_sec) * 1000000ULL +
            static_cast<uint64_t>(info.kp_proc.p_starttime.tv_usec);
    return kProcessAliveKnownStart;
}
#elif defined(__gnu_linux__) || defined(__linux__)
static uint32_t currentProcessId() { return static_cast<uint32_t>(getpid()); }

// A zombie state only describes a process's main thread, which can exit while others carry on.
static bool hasOtherThreads(uint32_t pid)
{
    char path[64];
    snprintf(path, sizeof(path), "/proc/%u/status", pid);
    FILE *f = fopen(path, "r");
    if (!f)
        return false;
    int threads = 0;
    char line[128];
    while (fgets(line, sizeof(line), f) && sscanf(line, "Threads: %d", &threads) != 1)
    {
    }
    fclose(f);
    return threads > 1;
}

static ProcessQueryResult queryProcess(uint32_t pid, uint64_t *outStartTime)
{
    char path[64];
    snprintf(path, sizeof(path), "/proc/%u/stat", pid);
    FILE *f = fopen(path, "r");
    if (!f)
    {
        // ENOENT alone isn't enough, /proc may not be mounted at all in a chroot or sandbox
        const bool missing = errno == ENOENT && kill(static_cast<pid_t>(pid), 0) != 0 && errno == ESRCH;
        return missing ? kProcessNotFound : kProcessAliveUnknownStart;
    }
    char buf[512];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    // Format: "pid (comm) state ...". comm may itself contain spaces/parens, so resume parsing
    // after the LAST ')'. starttime is field 22 overall = the 20th whitespace-separated token after
    // that ')' (field 3 "state" is the 1st such token). See `man 5 proc`.
    char *c = strrchr(buf, ')');
    if (!c)
        return kProcessAliveUnknownStart;
    c++;
    while (*c == ' ')
        c++;
    if ((*c == 'Z' || *c == 'X') && !hasOtherThreads(pid)) // crashed, its parent just hasn't reaped it yet
        return kProcessNotFound;
    for (int skipped = 0; skipped < 19 && c; skipped++)
    {
        while (*c == ' ')
            c++;
        while (*c && *c != ' ')
            c++;
    }
    while (*c == ' ')
        c++;
    if (!*c)
        return kProcessAliveUnknownStart;
    if (outStartTime)
        *outStartTime = strtoull(c, nullptr, 10);
    return kProcessAliveKnownStart;
}
#else
static uint32_t currentProcessId() { return static_cast<uint32_t>(getpid()); }
static ProcessQueryResult queryProcess(uint32_t pid, uint64_t *)
{
    return (kill(static_cast<pid_t>(pid), 0) != 0 && errno == ESRCH) ? kProcessNotFound : kProcessAliveUnknownStart;
}
#endif

// Pids only mean something within a pid namespace, and a Flatpak or container can share shared
// memory with processes outside its own. Returns 0 where namespaces don't exist or can't be read.
static uint64_t currentPidNamespace()
{
#if defined(__gnu_linux__) || defined(__linux__)
    // Cached as this is called for every entry in a sweep while holding the cross-process lock.
    // Re-read if the pid changes, e.g. in a child process created with fork().
    static uint32_t cachedPid = 0;
    static uint64_t cachedNamespace = 0;
    if (cachedPid != currentProcessId())
    {
        cachedPid = currentProcessId();
        cachedNamespace = 0;
        char link[64];
        ssize_t length = readlink("/proc/self/ns/pid", link, sizeof(link) - 1); // "pid:[4026531836]"
        if (length > 0)
        {
            link[length] = '\0';
            const char *number = strchr(link, '[');
            if (number)
                cachedNamespace = strtoull(number + 1, nullptr, 10);
        }
    }
    return cachedNamespace;
#else
    return 0;
#endif
}

// What a process's liveness file says about it, see below
enum LivenessResult
{
    kLivenessAlive,
    kLivenessDead,
    kLivenessUnknown // no usable file, so the pid check decides
};

// The identity crash detection records for a process, matching MtsEspProcess and the owner fields
// of MtsEspSourceData.
struct ProcessIdentity
{
    uint32_t pid;
    uint64_t startTime;
    uint64_t pidNamespace;
};

// Recognising this process exactly matters, as it must never open its own liveness file, see below
static bool sameIdentity(const ProcessIdentity &a, const ProcessIdentity &b)
{
    return a.pid == b.pid && a.startTime == b.startTime && a.pidNamespace == b.pidNamespace;
}

// This process's identity. Cached since capturing the start time may need a syscall, and re-read if
// the pid changes, e.g. in a child process created with fork(). Callers must hold DataLock.
static const ProcessIdentity &currentIdentity()
{
    static ProcessIdentity identity = {0, 0, 0};
    if (identity.pid != currentProcessId())
    {
        identity.pid = currentProcessId();
        identity.pidNamespace = currentPidNamespace();
        if (queryProcess(identity.pid, &identity.startTime) != kProcessAliveKnownStart)
            identity.startTime = 0; // couldn't verify our own start time, isSlotOwnerAlive() skips comparison
    }
    return identity;
}

#ifndef MTS_ESP_WIN
// Liveness files, which tell whether a process is alive more reliably than its pid. Each process
// creates a file named after its identity in a folder beside the lock file, and holds a lock on it
// until it exits, when the OS releases the lock even after a crash. Another process finding the
// file unlocked knows its owner has gone. Where the file can't be used, for example in a sandbox
// that can't write to the folder or doesn't share it, the pid check below decides instead.
//
// A process must never open its own file. Closing any descriptor to a file releases every lock this
// process holds on it, and a process's own lock never shows as held to itself.
static int livenessFolderFd = -1; // -1 if there are no liveness files
static int livenessFd = -1; // this process's own file, held locked
static uint32_t livenessPid = 0; // the pid that created livenessFd, so a fork() child makes its own

static void livenessFileName(char *out, size_t size, const ProcessIdentity &id, const char *extension)
{
    snprintf(out, size, "%u-%llu-%llu%s", id.pid, static_cast<unsigned long long>(id.startTime), static_cast<unsigned long long>(id.pidNamespace), extension);
}

static void lockWholeFile(struct flock *lock)
{
    memset(lock, 0, sizeof(*lock));
    lock->l_type = F_WRLCK;
    lock->l_whence = SEEK_SET;
}

// Opens the folder for liveness files (named using the lock file's path without ".lock" and with
// the shared data's size), creating it if needed. Processes using a segment with another layout,
// such as 32-bit ones on Linux, share the lock file but not the segment, so they get their own
// folder and a sweep only removes files whose slots it has reclaimed. Like the lock file it's in a
// folder every user can write to, so it's only used if it's a real folder owned by this user that
// no one else can open. Returns -1 if there's no usable folder.
static int openLivenessFolder(const char *lockPath, size_t dataSize)
{
    char path[256];
    const size_t length = strlen(lockPath);
    if (length < 5 || strcmp(lockPath + length - 5, ".lock") != 0)
        return -1;
    const int written = snprintf(path, sizeof(path), "%.*s-%u", static_cast<int>(length - 5), lockPath, static_cast<unsigned int>(dataSize));
    if (written < 0 || static_cast<size_t>(written) >= sizeof(path))
        return -1;
    if (mkdir(path, 0700) != 0 && errno != EEXIST)
        return -1;
    const int folderFd = open(path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (folderFd == -1)
        return -1;
    struct stat info;
    if (fstat(folderFd, &info) != 0 || !S_ISDIR(info.st_mode) || info.st_uid != geteuid() || (info.st_mode & 077) != 0)
    {
        close(folderFd);
        return -1;
    }
    return folderFd;
}

// Creates and locks this process's liveness file, once for each pid. It's locked under a temporary
// name and then renamed, so no other process can see it unlocked while this one is alive. If any
// step fails there's no file and other processes use the pid check. Callers must hold DataLock.
static void ensureLivenessFile()
{
    const ProcessIdentity &self = currentIdentity();
    if (livenessFolderFd == -1 || livenessPid == self.pid)
        return;
    if (livenessFd != -1)
        close(livenessFd); // inherited from the parent, which keeps its own lock
    livenessFd = -1;
    livenessPid = self.pid;
    char name[80], temporary[80];
    livenessFileName(name, sizeof(name), self, ".alive");
    livenessFileName(temporary, sizeof(temporary), self, ".new");
    const int fd = openat(livenessFolderFd, temporary, O_CREAT | O_TRUNC | O_RDWR | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd == -1)
        return;
    struct flock lock;
    lockWholeFile(&lock);
    if (fcntl(fd, F_SETLK, &lock) != 0 || renameat(livenessFolderFd, temporary, livenessFolderFd, name) != 0)
    {
        unlinkat(livenessFolderFd, temporary, 0);
        close(fd);
        return;
    }
    livenessFd = fd;
}

// Checks the liveness file of a process other than this one. With remove, a file that isn't locked
// is removed, as long as it's still the one that was checked, since a process reloading the library
// makes a new file with the same name. A sweep doesn't remove them, as a process may own several
// slots and a process table entry, and each must find the file. Callers must hold DataLock.
static LivenessResult checkLivenessFile(const ProcessIdentity &id, bool remove)
{
    if (livenessFolderFd == -1)
        return kLivenessUnknown;
    char name[80];
    livenessFileName(name, sizeof(name), id, ".alive");
    const int fd = openat(livenessFolderFd, name, O_RDWR | O_NOFOLLOW | O_CLOEXEC);
    if (fd == -1)
        return kLivenessUnknown;
    LivenessResult result = kLivenessUnknown;
    struct stat opened, atPath;
    struct flock lock;
    lockWholeFile(&lock);
    if (fstat(fd, &opened) == 0 && S_ISREG(opened.st_mode) && fcntl(fd, F_GETLK, &lock) == 0)
    {
        if (lock.l_type != F_UNLCK)
            result = kLivenessAlive;
        else
        {
            result = kLivenessDead;
            if (remove && fstatat(livenessFolderFd, name, &atPath, AT_SYMLINK_NOFOLLOW) == 0 && atPath.st_dev == opened.st_dev && atPath.st_ino == opened.st_ino)
                unlinkat(livenessFolderFd, name, 0);
        }
    }
    close(fd);
    return result;
}

// Removes this process's liveness file when the library unloads, and closes the folder. A fork()
// child that never made its own file only closes the descriptor it inherited.
static void removeOwnLivenessFile()
{
    if (livenessFd != -1 && livenessPid == currentProcessId())
    {
        char name[80];
        livenessFileName(name, sizeof(name), currentIdentity(), ".alive");
        unlinkat(livenessFolderFd, name, 0);
    }
    if (livenessFd != -1)
        close(livenessFd);
    livenessFd = -1;
    livenessPid = 0;
    if (livenessFolderFd != -1)
        close(livenessFolderFd);
    livenessFolderFd = -1;
}
#else
static void ensureLivenessFile() {}
static LivenessResult checkLivenessFile(const ProcessIdentity &, bool) { return kLivenessUnknown; }
#endif

// Whether a process looks alive from its pid, for when there's no liveness file to tell.
// expectedStartTime == 0 means "not recorded / unverifiable at claim time", so a process with that
// pid is trusted to be the owner. An owner in another pid namespace can't be checked at all, so is
// always trusted (fail safe: never worse than not having this check at all).
static bool processLooksAlive(uint32_t pid, uint64_t expectedStartTime, uint64_t pidNamespace)
{
    if (pidNamespace != currentPidNamespace())
        return true;
    uint64_t actualStartTime = 0;
    switch (queryProcess(pid, &actualStartTime))
    {
        case kProcessNotFound:
            return false;
        case kProcessAliveUnknownStart:
            return true;
        case kProcessAliveKnownStart:
            return expectedStartTime == 0 || actualStartTime == expectedStartTime;
    }
    return true;
}

// Whether the process recorded as owning a slot or process table entry is alive. Always true for
// this process, and its own liveness file must never be opened, see above.
static bool isSlotOwnerAlive(uint32_t pid, uint64_t expectedStartTime, uint64_t pidNamespace)
{
    if (pid == 0)
        return false;
    const ProcessIdentity owner = {pid, expectedStartTime, pidNamespace};
    if (sameIdentity(owner, currentIdentity()))
        return true;
    switch (checkLivenessFile(owner, false))
    {
        case kLivenessAlive:
            return true;
        case kLivenessDead:
            return false;
        case kLivenessUnknown:
            break;
    }
    return processLooksAlive(pid, expectedStartTime, pidNamespace);
}

#ifndef MTS_ESP_WIN
// Removes liveness files left by processes that have gone, when the library loads. That includes
// processes no longer in the process table, for example after re-initializing. A ".new" file is
// only there while a process creates its file, so it's removed if the pid check says its process
// has gone. Any other name is left alone. Callers should hold DataLock.
static void removeStaleLivenessFiles()
{
    if (livenessFolderFd == -1)
        return;
    const int listFd = fcntl(livenessFolderFd, F_DUPFD_CLOEXEC, 0); // closedir() closes it
    DIR *folder = listFd == -1 ? nullptr : fdopendir(listFd);
    if (!folder)
    {
        if (listFd != -1)
            close(listFd);
        return;
    }
    rewinddir(folder); // the duplicate shares its read position with livenessFolderFd
    const ProcessIdentity &self = currentIdentity();
    while (struct dirent *entry = readdir(folder))
    {
        unsigned int pid = 0;
        unsigned long long startTime = 0, pidNamespace = 0;
        if (sscanf(entry->d_name, "%u-%llu-%llu.", &pid, &startTime, &pidNamespace) != 3)
            continue;
        const ProcessIdentity id = {pid, startTime, pidNamespace};
        if (sameIdentity(id, self))
            continue;
        char alive[80], creating[80];
        livenessFileName(alive, sizeof(alive), id, ".alive");
        livenessFileName(creating, sizeof(creating), id, ".new");
        if (!strcmp(entry->d_name, alive))
            checkLivenessFile(id, true); // removes it if its owner has gone
        else if (!strcmp(entry->d_name, creating) && !processLooksAlive(id.pid, id.startTime, id.pidNamespace))
            unlinkat(livenessFolderFd, creating, 0);
    }
    closedir(folder);
}
#endif

// Called when a slot is claimed to record who owns it for the crash recovery sweep. Callers must
// hold DataLock.
static void captureOwnerIdentity(uint32_t *outPid, uint64_t *outStartTime, uint64_t *outPidNamespace)
{
    const ProcessIdentity &self = currentIdentity();
    *outPid = self.pid;
    *outStartTime = self.startTime;
    *outPidNamespace = self.pidNamespace;
    ensureLivenessFile();
}

// Number of processes tracked individually for crash recovery. Any further processes are counted
// in MtsEspData::numUntrackedProcesses, and their clients in MtsEspData::numClients, but are never
// crash-corrected.
static const int kMtsEspMaxProcesses = 256;

// A process attached to the shared data and/or hosting clients. Lets a crashed process's clients be
// removed from MtsEspData::numClients, and lets an attaching process tell whether every process
// previously attached has since died, in which case the shared data is stale and is reset.
struct MtsEspProcess
{
    uint32_t pid; // 0 = free entry
    uint32_t attached; // 1 if this process attached via MtsEspGlobal, 0 if only hosting clients (e.g. a fork() child)
    uint64_t startTime; // same meaning as MtsEspSourceData::ownerStartTime
    uint64_t pidNamespace; // same meaning as MtsEspSourceData::ownerPidNamespace
    int count; // number of clients currently registered from this process
};

// Atomics in the shared data must work between processes and keep the layout of a plain int or bool
static_assert(ATOMIC_INT_LOCK_FREE == 2 && sizeof(std::atomic<int>) == sizeof(int), "std::atomic<int> must be lock-free and int sized");
static_assert(ATOMIC_BOOL_LOCK_FREE == 2 && sizeof(std::atomic<bool>) == sizeof(bool), "std::atomic<bool> must be lock-free and bool sized");

// Number of clients which can be listed by a source. Clients beyond this are still counted in
// MtsEspData::numClients, and are listed as unnamed clients of the default source.
static const int kMtsEspMaxClientEntries = 1024;

// A handle for a client entry is its index in the low bits and its serial in the rest, so a handle
// left from before the entry was cleared is ignored.
static const int kMtsEspClientIndexBits = 10;
static const int kMtsEspClientSerialMask = 0xFFFFF;
static_assert(kMtsEspMaxClientEntries == 1 << kMtsEspClientIndexBits, "client entry handles need an index bit for each entry");

// A client registered with MTS_RegisterClientEntry(), letting a source list the clients following it.
struct MtsEspClientEntry
{
    int process; // index + 1 of the owning process in MtsEspData::processes, 0 = free entry, modified under DataLock
    std::atomic<int> serial; // changed each time the entry is claimed or cleared, modified under DataLock
    std::atomic<int> binding; // the client's source id and deregistration count, packed by packClientBinding()
    char name[kMtsEspClientNameSize]; // empty if the client hasn't supplied one, modified under DataLock
};

// Tuning state for a single source.
struct MtsEspSourceData
{
    bool active;
    double table[128];
    char scaleName[1024];
    char sourceName[256];
    double periodRatio;
    signed char mapSize, mapStartKey, refKey;
    int32_t noteFilter[kMtsEspNoteFilterSize]; // bitfield representing each note on each MIDI channel
    uint16_t channelsInUse; // bitfield for which channels have been flagged for multi-channel use by the source
    double channelTables[16][128];
    int32_t channelNoteFilters[16][kMtsEspNoteFilterChannelSize];
    std::atomic<int> notifyKeyForRetuning; // bumped after every tuning change
    int flags;
    uint32_t ownerPid; // OS pid that claimed this slot, used only by deactivateStaleSlots()
    uint64_t ownerStartTime; // opaque, platform-specific start-time token for ownerPid, used to detect pid reuse, 0 = not recorded/unverifiable
    uint64_t ownerPidNamespace; // pid namespace ownerPid belongs to, 0 = none or unknown
    std::atomic<bool> bypassed; // clients see a reset slot while set, see sourceToFollow()
};

// The shared data. Never constructed: it's shared memory mapped by MtsEspGlobal, or memory from
// calloc() without IPC, both filled with zeros when first created. initData() sets the defaults
// when the first process attaches, and when it's re-initialized.
// The slot a source registered via the deprecated MTS_RegisterMaster() path holds. It must be the
// only source, so it always gets the first slot.
static const int kMtsEspLegacySourceId = 0;

struct MtsEspData
{
    std::atomic<int> numClients; // total number of currently registered clients, modified under DataLock, read lock-free
    int defaultSourceId; // -1 = auto (the lowest-index active slot), >=0 = explicit via MTS_SetDefaultSource()
    int lowestActiveSourceId; // cached lowest-index active slot, or -1 if none
    bool hasLegacySource; // a source registered via the deprecated MTS_RegisterMaster() path holds
                          // slot kMtsEspLegacySourceId. It must be the only source, so while it's
                          // set no other source can register.
    MtsEspSourceData sources[kMtsEspMaxSources];
    int numUntrackedProcesses; // attached processes with no entry in processes (table full), modified under DataLock

    // Address-stable mirror of the current default source's tables, kept in sync by
    // syncLegacyDefaultTable() below. Clients built with an older version of the API resolve
    // MTS_GetTuningTable()/MTS_GetMultiChannelTuningTable() once at startup and cache the raw
    // pointer forever, so they need a fixed address whose contents we push updates into.
    double legacyTable[128];
    double legacyChannelTables[16][128];

    // Per-slot count of how many times an active source has been deactivated so a client bound to a
    // specific source id can detect if that source de-registers.
    uint32_t sourceDeregistrationCount[kMtsEspMaxSources];

    // Attached processes and their client counts, swept by deactivateStaleSlots() to correct
    // numClients after a crash and to detect shared data left behind by crashed processes.
    MtsEspProcess processes[kMtsEspMaxProcesses];
    int numUntrackedClients; // clients counted in numClients with no entry in processes (table full), modified under DataLock

    // Clients a source can list. A client which registered with MTS_RegisterClient() instead,
    // which includes every client built with the 1.x API, has no entry but is counted in numClients.
    MtsEspClientEntry clients[kMtsEspMaxClientEntries];

    // Bumped whenever the clients a source would list might have changed, so a source can poll this
    // without locking and only list them again when it changes.
    std::atomic<int> clientChangeCount;
};

static MtsEspData *data = nullptr;
static bool crashDetectionEnabled = true; // enabled by default, incl. missing conf file/entry

// Default 12-TET tuning that clients get with no source.
static const double *twelveTetTable()
{
    struct Table
    {
        Table()
        {
            for (int i = 0; i < 128; i++)
                freqs[i] = 440.0 * pow(2.0, (i - 69.0) / 12.0);
        }
        double freqs[128];
    };
    static const Table table;
    return table.freqs;
}

static int resolveDefaultSourceId(MtsEspData *d)
{
    if (!d)
        return -1;
    if (d->defaultSourceId >= 0 && d->defaultSourceId < kMtsEspMaxSources && d->sources[d->defaultSourceId].active)
        return d->defaultSourceId;
    return d->lowestActiveSourceId;
}

static inline void clientsChanged(MtsEspData *d) { d->clientChangeCount++; }

// A client entry's binding: the bound source id + 1 in the low 5 bits, and the slot's deregistration
// count when the client bound to it in the rest. Packed as MTSClient::packBinding() in the client
// API does, so the count is compared with the same number of bits as the client compares it.
static inline int packClientBinding(int sourceId, uint32_t deregistrationCount)
{
    return static_cast<int>((deregistrationCount << 5) | static_cast<uint32_t>(sourceId + 1));
}

// The source a client entry follows, given the default source's id. A client bound to a source
// which has since de-registered follows the default source, as the client reverts its own binding
// when it next reads it, which it doesn't report.
static int followedSourceId(MtsEspData *d, const MtsEspClientEntry &e, int defaultId)
{
    const int binding = e.binding.load(std::memory_order_relaxed);
    const int id = (binding & 31) - 1;
    if (id < 0 || id >= kMtsEspMaxSources || packClientBinding(id, d->sourceDeregistrationCount[id]) != binding)
        return defaultId;
    return id;
}

// Frees a client entry, changing its serial so the client's handle is no longer accepted.
static void clearClientEntry(MtsEspClientEntry *e)
{
    e->process = 0;
    e->serial = (e->serial + 1) & kMtsEspClientSerialMask;
    e->binding = 0;
    memset(e->name, 0, sizeof(e->name));
}

// Frees every client entry owned by a process, given as its index + 1 in processes, or every
// entry if process is 0. Callers must hold DataLock.
static void clearClientEntries(MtsEspData *d, int process)
{
    for (int i = 0; i < kMtsEspMaxClientEntries; i++)
        if (d->clients[i].process && (!process || d->clients[i].process == process))
            clearClientEntry(&d->clients[i]);
    clientsChanged(d);
}

// The entry a handle from MTS_RegisterClientEntry() refers to, or nullptr if it's no longer valid.
// Doesn't lock, so the entry can be cleared and claimed again straight after.
static MtsEspClientEntry *clientEntry(MtsEspData *d, int handle)
{
    if (!d || handle < 0)
        return nullptr;
    MtsEspClientEntry *e = &d->clients[handle & (kMtsEspMaxClientEntries - 1)];
    if (e->serial.load(std::memory_order_relaxed) != handle >> kMtsEspClientIndexBits)
        return nullptr;
    return e;
}

// Keeps MtsEspData::legacyTable/legacyChannelTables in sync with whichever source currently
// resolves as the default. Must be called by every path that can change the resolved default
// source's identity (registration/deregistration, MTS_SetDefaultSource()). Targeted versions below
// for functions which change tuning (the Set*Tuning* setters). See MTS_GetTuningTable() for why
// this mirror exists.
static void syncLegacyDefaultTable(MtsEspData *d)
{
    if (!d)
        return;
    int id;
    bool bypassed;
    do
    {
        std::atomic_thread_fence(std::memory_order_seq_cst); // pairs with repairLegacyDefaultTables()
        id = resolveDefaultSourceId(d);
        bypassed = id >= 0 && d->sources[id].bypassed;
        if (id >= 0 && !bypassed)
        {
            memcpy(d->legacyTable, d->sources[id].table, 128 * sizeof(double));
            for (int c = 0; c < 16; c++)
                memcpy(d->legacyChannelTables[c], d->sources[id].channelTables[c], 128 * sizeof(double));
        }
        else
        {
            memcpy(d->legacyTable, twelveTetTable(), sizeof(d->legacyTable));
            for (int c = 0; c < 16; c++)
                memcpy(d->legacyChannelTables[c], twelveTetTable(), 128 * sizeof(double));
        }
        // Another thread can change the default or bypass the source, and finish its own sync,
        // while this one is copying. Copying again then means the last copy to finish is right.
        std::atomic_thread_fence(std::memory_order_seq_cst);
    } while (resolveDefaultSourceId(d) != id || (id >= 0 && d->sources[id].bypassed != bypassed));
}

// The setters below run on the process thread without the lock, so the default can change, or the
// source can be bypassed or un-bypassed, between one checking and writing to the mirror. Without
// this, that write would leave the mirror holding the wrong tuning until the source next set one.
// The fences in here and syncLegacyDefaultTable() mean that either this sees the change and repairs
// the mirror, or the sync's write lands after the setter's. Without them, a weakly ordered CPU can
// do neither. wasBypassed is the bypass state the setter saw.
static inline void repairLegacyDefaultTables(MtsEspData *d, int sourceId, bool wasBypassed)
{
    std::atomic_thread_fence(std::memory_order_seq_cst);
    if (sourceId != resolveDefaultSourceId(d) || d->sources[sourceId].bypassed != wasBypassed)
        syncLegacyDefaultTable(d);
}

// The mirror holds 12-TET while the default source is bypassed, so these skip writing it then.
static void syncLegacyDefaultNoteTunings(MtsEspData *d, int sourceId, const double *freqs)
{
    if (sourceId == resolveDefaultSourceId(d))
    {
        bool bypassed = d->sources[sourceId].bypassed;
        if (!bypassed)
            memcpy(d->legacyTable, freqs, 128 * sizeof(double));
        repairLegacyDefaultTables(d, sourceId, bypassed);
    }
}

static void syncLegacyDefaultNoteTuning(MtsEspData *d, int sourceId, char midinote, double freq)
{
    if (sourceId == resolveDefaultSourceId(d))
    {
        bool bypassed = d->sources[sourceId].bypassed;
        if (!bypassed)
            d->legacyTable[midinote & 127] = freq;
        repairLegacyDefaultTables(d, sourceId, bypassed);
    }
}

static void syncLegacyDefaultMultiChannelNoteTunings(MtsEspData *d, int sourceId, signed char midichannel, const double *freqs)
{
    if (sourceId == resolveDefaultSourceId(d))
    {
        bool bypassed = d->sources[sourceId].bypassed;
        if (!bypassed)
            memcpy(d->legacyChannelTables[midichannel], freqs, 128 * sizeof(double));
        repairLegacyDefaultTables(d, sourceId, bypassed);
    }
}

static void syncLegacyDefaultMultiChannelNoteTuning(MtsEspData *d, int sourceId, signed char midichannel, char midinote, double freq)
{
    if (sourceId == resolveDefaultSourceId(d))
    {
        bool bypassed = d->sources[sourceId].bypassed;
        if (!bypassed)
            d->legacyChannelTables[midichannel][midinote & 127] = freq;
        repairLegacyDefaultTables(d, sourceId, bypassed);
    }
}

// Bounds-only check for getters. A slot's address is stable for the process lifetime regardless of
// whether a source currently occupies it.
static inline bool validSourceId(int sourceId) { return data && sourceId >= 0 && sourceId < kMtsEspMaxSources; }

// Bounds + currently registered check for setters and registration. Writes and slot claims require
// an actual owner.
static inline bool validSourceSlot(int sourceId) { return validSourceId(sourceId) && data->sources[sourceId].active; }

// Resets the tuning-related fields of a single source, including its default name (which is
// id-dependent, hence the id parameter). Does not touch active, which is managed by the
// registration functions.
static void resetSourceSlot(MtsEspSourceData *s, int id)
{
    if (!s)
        return;
    memcpy(s->table, twelveTetTable(), sizeof(s->table));
    strncpy(s->scaleName, "12-TET", 1024);
    memset(s->sourceName, 0, sizeof(s->sourceName)); // ensure no stale bytes past null terminator after snprintf()
    snprintf(s->sourceName, sizeof(s->sourceName), "Source %d", id + 1);
    s->periodRatio = 2.0;
    s->mapSize = -1;
    s->mapStartKey = -1;
    s->refKey = -1;
    memset(s->noteFilter, 0, kMtsEspNoteFilterSize * sizeof(int32_t));
    s->channelsInUse = 0;
    s->flags = 0;
    for (int i = 0; i < 16; i++)
        memcpy(s->channelTables[i], s->table, 128 * sizeof(double));
    for (int i = 0; i < 16; i++)
        memset(s->channelNoteFilters[i], 0, kMtsEspNoteFilterChannelSize * sizeof(int32_t));
    s->bypassed = false;
    s->notifyKeyForRetuning++;
}

// What clients see of a bypassed source: a freshly reset slot. First called when the library loads,
// see MtsEspGlobal(), so it's never built on the process thread.
static const MtsEspSourceData *resetSourceState()
{
    struct State
    {
        State() { resetSourceSlot(&slot, 0); }
        MtsEspSourceData slot;
    };
    static State state;
    return &state.slot;
}

// Bumps a source's notify key after a setter changes its tuning, except while it's bypassed, when
// clients see none of it. Un-bypassing bumps the key. The fence means that if this sees the source
// still bypassed, the setter's change is visible to the un-bypass that bumps the key.
static inline void tuningChanged(MtsEspSourceData &s)
{
    std::atomic_thread_fence(std::memory_order_seq_cst);
    if (!s.bypassed)
        s.notifyKeyForRetuning++;
}

// Claims a free (or specific) source slot. syncMirror can be false when several slots change
// together, with one syncLegacyDefaultTable() call after them all.
static int registerSource(MtsEspData *d, int requestedId, bool syncMirror = true)
{
    if (d->hasLegacySource)
        return MTS_ESP_ERROR_LEGACY_SOURCE_ACTIVE;
    int id = requestedId;
    if (id == -1)
    {
        for (int i = 0; i < kMtsEspMaxSources && id == -1; i++)
            if (!d->sources[i].active)
                id = i;
        if (id == -1)
            return MTS_ESP_ERROR_NO_FREE_SLOT;
    }
    else if (id < 0 || id >= kMtsEspMaxSources)
        return MTS_ESP_ERROR_INVALID_ID;
    else if (d->sources[id].active)
        return MTS_ESP_ERROR_ID_UNAVAILABLE;
    resetSourceSlot(&d->sources[id], id);
    d->sources[id].active = true;
    captureOwnerIdentity(&d->sources[id].ownerPid, &d->sources[id].ownerStartTime, &d->sources[id].ownerPidNamespace);
    if (d->lowestActiveSourceId == -1 || id < d->lowestActiveSourceId)
        d->lowestActiveSourceId = id;
    clientsChanged(d); // can change the default source
    if (syncMirror)
        syncLegacyDefaultTable(d);
    return id;
}

// Marks a slot free without resetting it or syncing the legacy mirror, for a source about to claim
// another slot. Not a deregistration, so clients bound to it keep waiting.
static void vacateSlot(MtsEspData *d, int id)
{
    clientsChanged(d); // can change the default source
    d->sources[id].active = false;
    d->sources[id].ownerPid = 0;
    d->sources[id].ownerStartTime = 0;
    d->sources[id].ownerPidNamespace = 0;
    if (d->defaultSourceId == id)
        d->defaultSourceId = -1;
    if (id == kMtsEspLegacySourceId)
        d->hasLegacySource = false;
    if (d->lowestActiveSourceId == id)
    {
        d->lowestActiveSourceId = -1;
        for (int i = id + 1; i < kMtsEspMaxSources; i++)
            if (d->sources[i].active)
            {
                d->lowestActiveSourceId = i;
                break;
            }
    }
}

// Frees a slot without counting as a deregistration, so clients bound to it keep waiting.
static void releaseSlot(MtsEspData *d, int id)
{
    resetSourceSlot(&d->sources[id], id);
    vacateSlot(d, id);
    syncLegacyDefaultTable(d);
}

// Clears a slot. Only a source going away for good, by de-registering or by its plug-in unloading
// without doing so, counts as a deregistration, which makes clients bound to it revert to the
// default source. A slot cleared by crash detection or by re-initializing doesn't, so bound clients
// keep waiting for the source to return, as it usually does when the session is reloaded.
static void deactivateSource(MtsEspData *d, int id, bool countAsDeregistration)
{
    if (!d || id < 0 || id >= kMtsEspMaxSources)
        return;
    if (countAsDeregistration && d->sources[id].active)
        d->sourceDeregistrationCount[id]++; // releaseSlot() reports the change to clients following it
    releaseSlot(d, id);
}

// Recomputes numClients from the per-process client counts.
static void recountClients(MtsEspData *d)
{
    int n = d->numUntrackedClients;
    for (int i = 0; i < kMtsEspMaxProcesses; i++)
        if (d->processes[i].pid)
            n += d->processes[i].count;
    d->numClients = n;
}

// For first attach and MTS_Reinitialize(). Resets all source state. The process table and client
// counts are only cleared on first attach, when no other live process is attached.
// MTS_Reinitialize() keeps them, since clients in other processes are unaffected by a source crash.
static void initData(MtsEspData *d, bool firstAttach)
{
    if (!d)
        return;
    for (int i = 0; i < kMtsEspMaxSources; i++)
    {
        resetSourceSlot(&d->sources[i], i); // not a deregistration, see deactivateSource()
        d->sources[i].active = false;
        d->sources[i].ownerPid = 0;
        d->sources[i].ownerStartTime = 0;
        d->sources[i].ownerPidNamespace = 0;
        d->sources[i].notifyKeyForRetuning = 0;
    }
    if (firstAttach)
    {
        memset(d->processes, 0, sizeof(d->processes));
        d->numUntrackedClients = 0;
        clearClientEntries(d, 0);
    }
    recountClients(d);
    d->defaultSourceId = -1;
    d->lowestActiveSourceId = -1;
    d->hasLegacySource = false;
    clientsChanged(d);
    syncLegacyDefaultTable(d);
}

#ifndef MTS_ESP_WIN
// Path for the advisory file lock guarding MtsEspData's registration/bookkeeping fields across
// processes (see MtsEspGlobal::lockData()/unlockData() below). %u is the effective user id, so each
// user has their own file. Only the user who created the shared memory segment can open it, so
// the lock only needs to cover one user, and another user's file can't block it.
#ifdef __APPLE__
// macOS has no real equivalent of Linux's /var/lock convention, /var/spool/lock is gated by a
// device-lock group, not world-writable. /private/tmp is guaranteed mode 1777 on every install
// (the same guarantee /var/lock provides on Linux) so we use that.
static const char *kLockFilePath = "/private/tmp/MTS-ESP-%u.lock";
#else
// /var/lock is the FHS-standard location for lock files and is typically world-writable
// (mode 1777) out of the box on most distros. It's commonly just a symlink to /run/lock (tmpfs)
// and losing the file on reboot is harmless.
static const char *kLockFilePath = "/var/lock/MTS-ESP-%u.lock";
// Some distros make /var/lock root-only (e.g. a mode 0755 /run/lock). /tmp is always available.
static const char *kFallbackLockFilePath = "/tmp/MTS-ESP-%u.lock";
#endif

// Opens the lock file at path, creating it if it doesn't exist. The folder is writable by every
// user, so a symlink isn't followed, and the file is only used if it's a plain file owned by this
// user with no other links. Returns -1 if there's no usable file.
static int openLockFile(const char *path)
{
    // Close-on-exec, so programs the host starts don't inherit it
    int lockFd = open(path, O_RDWR | O_NOFOLLOW | O_CLOEXEC);
    if (lockFd == -1 && errno == ENOENT)
        lockFd = open(path, O_CREAT | O_RDWR | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (lockFd == -1)
        return -1;
    struct stat info;
    if (fstat(lockFd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_uid != geteuid() || info.st_nlink != 1)
    {
        close(lockFd);
        return -1;
    }
    return lockFd;
}

// The segment's name is in a namespace shared by every user, so another user could create it
// first with open permissions. It's only used if this user owns it.
static bool segmentOwnedByThisUser(int fd)
{
    struct stat info;
    return fstat(fd, &info) == 0 && info.st_uid == geteuid();
}

// "/libMTSShared-<uid>-<size>" must fit macOS's 31 character limit, with a 10 digit user id
static_assert(sizeof(MtsEspData) < 1000000, "the shared memory segment name would be too long for macOS");

// Makes sure a shared memory segment is large enough to map, since touching a mapped page beyond
// its end raises SIGBUS. Checks the size rather than relying on ftruncate(), because macOS can only
// size a segment once so ftruncate() fails on any segment which already has a size, which may also
// be rounded up to a whole page.
static bool ensureSegmentSize(int fd, size_t size)
{
    const off_t required = static_cast<off_t>(size);
    struct stat info;
    if (fstat(fd, &info) != 0)
        return false;
    if (info.st_size >= required)
        return true;
    if (ftruncate(fd, required) == 0)
        return true;
    // without the lock, another process may have sized the segment since the check above
    return fstat(fd, &info) == 0 && info.st_size >= required;
}
#endif

// How long loading or unloading the library waits for the cross-process lock. These run under the
// OS loader lock, so a process stopped while holding the lock (e.g. in a debugger) must not be able
// to freeze the host indefinitely. Proceeding without it only relaxes the race protection.
static const int kLoadLockTimeoutMs = 2000;

class MtsEspGlobal
{
public:
    MtsEspGlobal()
    : islocal(false)
    {
        resetSourceState(); // built now, not on the process thread when a client first needs it
        FILE *confFile = nullptr;
#ifdef MTS_ESP_WIN
        WCHAR buffer[MAX_PATH];
        if (mtsEspGetCommonFilesFolder(buffer))
        {
            const WCHAR *confpath = L"\\MTS-ESP\\MTS-ESP.conf";
            size_t cfLen = wcslen(buffer);
            lstrcpynW(buffer + cfLen, confpath, static_cast<int>(MAX_PATH - cfLen));
            confFile = _wfopen(buffer, L"r");
        }
#else
        if (!(confFile = fopen("/Library/Application Support/MTS-ESP/MTS-ESP.conf", "r")))
            confFile = fopen("/usr/local/etc/MTS-ESP.conf", "r");
#ifndef __APPLE__
        char homeConfPath[4096];
        if (!confFile && mtsEspGetHomePath(homeConfPath, sizeof(homeConfPath), "/.config/MTS-ESP/MTS-ESP.conf"))
            confFile = fopen(homeConfPath, "r");
#endif
#endif
        bool useIPC = true; // use IPC by default
        if (confFile)
        {
            char line[256];
            line[0] = '\0';
            while (fgets(line, sizeof(line), confFile))
            {
                char *c = line;
                while (isspace(*c))
                    c++;
                if (*c == '#' || *c == '\0')
                    continue;
                if (!strncmp(c, "ipc_support", 11))
                {
                    c += 11;
                    while (*c)
                    {
                        if (*c == '0')
                        {
                            useIPC = false;
                            break;
                        }
                        if (*c == '1')
                        {
                            useIPC = true;
                            break;
                        }
                        c++;
                    }
                }
                if (!strncmp(c, "ipc_crash_detection", 19))
                {
                    c += 19;
                    while (*c)
                    {
                        if (*c == '0')
                        {
                            crashDetectionEnabled = false;
                            break;
                        }
                        if (*c == '1')
                        {
                            crashDetectionEnabled = true;
                            break;
                        }
                        c++;
                    }
                }
            }
            fclose(confFile);
        }

        // Lock guarding the registration/bookkeeping fields in MtsEspData (active flags,
        // default/legacy source ids, the process table and client counts). NOT used to guard
        // tuning data reads and writes on the process thread. numClients is only modified under
        // this lock but stays atomic so MTS_GetNumClients() can read it lock-free. When IPC is in
        // use, this is a cross-process lock (lockHandle/lockFd), additionally paired with
        // localMutex on POSIX since lockf() only serializes across processes, not threads within
        // this one (see lockData()). When IPC isn't in use, localMutex alone provides the
        // equivalent intra-process exclusion.
#ifdef MTS_ESP_WIN
        handle = NULL;
        lockHandle = useIPC ? CreateMutexA(NULL, FALSE, "/libMTSSharedMutex") : NULL;
#else
        fd = -1;
        lockFd = -1;
        lockPath[0] = '\0';
        if (useIPC)
        {
            const unsigned int uid = static_cast<unsigned int>(geteuid());
            snprintf(lockPath, sizeof(lockPath), kLockFilePath, uid);
            lockFd = openLockFile(lockPath);
#ifndef __APPLE__
            if (lockFd == -1)
            {
                snprintf(lockPath, sizeof(lockPath), kFallbackLockFilePath, uid);
                lockFd = openLockFile(lockPath);
            }
#endif
            // If this still fails, lockFd stays -1 and lockData() below provides only intra-process
            // exclusion. A locking failure only relaxes the race protection, it never blocks
            // functionality.
            if (lockFd != -1 && crashDetectionEnabled)
                livenessFolderFd = openLivenessFolder(lockPath, sizeof(MtsEspData));
        }
#endif

        // Held across mapping and attach(), and in the destructor across detach() and removing the
        // segment, so a process can never attach to a segment that's about to be removed.
        const bool locked = lockDataForLoad();

        if (useIPC)
        {
            // The segment name includes the struct's size so a segment with a different layout
            // (e.g. left by an earlier version of this library) is never mapped: on macOS it can't
            // be resized so mapping fails and elsewhere it would be misinterpreted.
#ifdef MTS_ESP_WIN
            // Windows keeps named objects separate for each login session already
            snprintf(segmentName, sizeof(segmentName), "/libMTSShared-%u", static_cast<unsigned int>(sizeof(MtsEspData)));
#else
            // Includes the effective user id in the name. Only the user who creates a segment can
            // open it: without a unique name another user's would block this one and one created by
            // another user with open permissions could feed it any data.
            snprintf(segmentName, sizeof(segmentName), "/libMTSShared-%u-%u", static_cast<unsigned int>(geteuid()), static_cast<unsigned int>(sizeof(MtsEspData)));
#endif
#ifdef MTS_ESP_WIN
            handle = CreateFileMappingA(INVALID_HANDLE_VALUE, 0, PAGE_READWRITE, 0, sizeof(MtsEspData), segmentName);
            if (handle)
                data = (MtsEspData *)MapViewOfFile(handle, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(MtsEspData));
#else
            fd = shm_open(segmentName, O_CREAT | O_RDWR /* open flags */, S_IRUSR | S_IWUSR /* mode */);
            if (fd != -1 && !segmentOwnedByThisUser(fd)) // left untouched, IPC just isn't used
            {
                close(fd);
                fd = -1;
            }
            if (fd != -1 && ensureSegmentSize(fd, sizeof(MtsEspData)))
            {
                data = (MtsEspData *)mmap(NULL, sizeof(MtsEspData), PROT_READ | PROT_WRITE /*protection*/, MAP_SHARED /*flags*/, fd, 0);
                if (data == MAP_FAILED)
                    data = 0;
            }
#endif
        }

        if (!data) // if allocating shared memory failed or IPC explicitly disabled in config file...
        {
            data = (MtsEspData *)calloc(1, sizeof(MtsEspData));
            islocal = true;
#ifndef MTS_ESP_WIN
            removeOwnLivenessFile(); // nothing to tell other processes
#endif
        }

        attach();

        if (locked)
            unlockData();

        if (islocal) // IPC isn't in use after all, so there's no shared memory or lock to keep open
        {
#ifdef MTS_ESP_WIN
            if (handle)
                CloseHandle(handle);
            handle = NULL;
            if (lockHandle)
                CloseHandle(lockHandle);
            lockHandle = NULL;
#else
            if (fd != -1)
                close(fd);
            fd = -1;
            if (lockFd != -1)
                close(lockFd);
            lockFd = -1;
#endif
        }
    }

    ~MtsEspGlobal()
    {
        const bool locked = lockDataForLoad();
        const bool shouldremove = detach();
        if (islocal)
        {
            if (data)
                free(data);
            if (locked)
                unlockData();
            return;
        }
#ifdef MTS_ESP_WIN
        (void)shouldremove; // only POSIX has a segment to remove
        if (data)
            UnmapViewOfFile(data);
        CloseHandle(handle);
        if (locked)
            unlockData();
        if (lockHandle)
            CloseHandle(lockHandle);
#else
        removeOwnLivenessFile();
        if (data)
            munmap(data, sizeof(MtsEspData));
        close(fd);
        // Without the lock another process may be attaching right now, so leave the segment. The
        // next process to attach resets it if every process attached to it has gone.
        if (locked && shouldremove)
            shm_unlink(segmentName);
        if (locked)
            unlockData();
        // Never unlink lockPath here. lockf()/fcntl() locks are tied to the inode reached
        // via this path at open() time. Unlinking and letting another process recreate it while
        // this lock is still logically "held" would let two processes lock two different inodes
        // for the same path, silently defeating mutual exclusion. The (empty) file is intended
        // to persist, unlike the shm segment unlinked just above.
        // Not closed if the lock wasn't acquired, since another thread may be waiting on this
        // descriptor in lockData() and on macOS close() then blocks uninterruptibly until it's
        // done.
        if (lockFd != -1 && locked)
            close(lockFd);
#endif
    }

    // Acquires the lock guarding MtsEspData's registration/bookkeeping fields, cross-process via
    // lockHandle/lockFd when IPC is in use, or intra-process via localMutex otherwise (including
    // when the cross-process lock is unavailable). Returns false if the lock could not be acquired
    // in which case callers must not unlock.
    bool lockData()
    {
#ifdef MTS_ESP_WIN
        if (!lockHandle)
        {
            localMutex.lock();
            return true;
        }
        // A Windows named mutex handle already serializes threads within this process the same
        // way it does across processes, so no extra localMutex use is needed here. It's also
        // inherently recursive per-thread and, if the previous owner's process died while holding
        // it, WaitForSingleObject returns WAIT_ABANDONED but still grants ownership here.
        return WaitForSingleObject(lockHandle, INFINITE) != WAIT_FAILED;
#else
        // lockf()/fcntl() locks are associated with the process (and open file description), not
        // the calling thread. localMutex serializes this process's threads against each other
        // before contending for the real cross-process lock below.
        localMutex.lock();
        // Blocking acquire. If the previous holder's process dies (crashes) while holding
        // this lock, the OS releases all of its open file locks automatically, so this is
        // guaranteed to succeed once every still-live holder releases it, never stuck
        // waiting on a dead one.
        for (int reopened = 0; lockFd != -1;)
        {
            if (lockf(lockFd, F_LOCK, 0) != 0)
            {
                if (errno == EINTR)
                    continue;
                break; // proceed with only intra-process exclusion
            }
            if (lockFileIsCurrent() || reopened++ == kMaxLockFileReopens)
                break;
            reopenLockFile();
        }
        return true;
#endif
    }

    void unlockData()
    {
#ifdef MTS_ESP_WIN
        if (lockHandle)
            ReleaseMutex(lockHandle);
        else
            localMutex.unlock();
#else
        // same EINTR handling as lockData(), any other failure leaves nothing useful to do
        while (lockFd != -1 && lockf(lockFd, F_ULOCK, 0) != 0 && errno == EINTR)
        {
        }
        localMutex.unlock();
#endif
    }

    // Used while loading and unloading the library in place of lockData(), see kLoadLockTimeoutMs.
    // Returns true only if the cross-process lock is held, in which case callers must unlock.
    bool lockDataForLoad()
    {
#ifdef MTS_ESP_WIN
        if (!lockHandle)
            return false;
        DWORD result = WaitForSingleObject(lockHandle, kLoadLockTimeoutMs);
        return result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
#else
        if (lockFd == -1)
            return false;
        // localMutex is covered by the timeout too, as another thread can hold it indefinitely
        // while waiting in lockData() for a process which has stopped.
        int reopened = 0;
        for (int waitedMs = 0; waitedMs < kLoadLockTimeoutMs; waitedMs += 10)
        {
            if (localMutex.try_lock())
            {
                if (lockFd == -1) // reopening it below failed
                {
                    localMutex.unlock();
                    return false;
                }
                if (lockf(lockFd, F_TLOCK, 0) == 0)
                {
                    if (lockFileIsCurrent() || reopened++ == kMaxLockFileReopens)
                        return true;
                    reopenLockFile();
                    localMutex.unlock();
                    continue;
                }
                const int error = errno;
                localMutex.unlock();
                if (error != EACCES && error != EAGAIN && error != EINTR)
                    return false;
            }
            usleep(10000);
        }
        return false;
#endif
    }

    bool islocal;

protected:
#ifndef MTS_ESP_WIN
    // The lock file can be deleted while processes have it open, for example by a clean-up of old
    // files in /tmp, which locking doesn't count as using. A process opening the path then gets a
    // new file, and processes locking the old and new files don't exclude each other. So after
    // taking the lock, each process checks the path still leads to its file, and if not moves to
    // the file now there. Called with localMutex held.
    static const int kMaxLockFileReopens = 3; // only another process of this user could keep replacing it

    bool lockFileIsCurrent() const
    {
        struct stat atPath, opened;
        return lstat(lockPath, &atPath) == 0 && fstat(lockFd, &opened) == 0 && atPath.st_dev == opened.st_dev && atPath.st_ino == opened.st_ino;
    }

    // Releases and closes the old file and opens the one at lockPath, leaving lockFd -1 if that
    // fails, in which case only intra-process exclusion remains.
    void reopenLockFile()
    {
        while (lockf(lockFd, F_ULOCK, 0) != 0 && errno == EINTR)
        {
        }
        close(lockFd);
        lockFd = openLockFile(lockPath);
    }
#endif

    // Registers this process in MtsEspData::processes, first resetting the shared data if no
    // other live process is attached. Defined below, after the helpers it uses. Callers should hold
    // the lock, see lockDataForLoad().
    void attach();
    // Removes this process from MtsEspData::processes. Returns true if no other live process is
    // still attached, in which case the shared memory segment should be removed. Callers should
    // hold the lock, see lockDataForLoad().
    bool detach();
    uint32_t attachedPid; // pid that called attach(), 0 if not attached, used to ignore detach() in fork() children
    bool attachedUntracked; // true if attach() found the process table full
    char segmentName[32]; // name of the shared memory segment, see the constructor

#ifdef MTS_ESP_WIN
    HANDLE handle;
    HANDLE lockHandle;
#else
    int fd;
    int lockFd;
    char lockPath[256]; // the lock file lockFd was opened from, empty if IPC isn't in use
#endif
    // Intra-process equivalent of lockHandle/lockFd when IPC isn't in use. On POSIX, also paired
    // with lockFd when IPC is in use, since lockf() alone doesn't serialize this process's own
    // threads against each other (see lockData()).
    std::mutex localMutex;
};

static MtsEspGlobal global;

// RAII guard serializing access to the registration/bookkeeping fields in MtsEspData (active
// flags, default/legacy source ids, the process table and client counts), across processes when
// IPC is in use and, via MtsEspGlobal::localMutex, within a process otherwise. Never used in
// functions expected to be called in the process thread.
struct DataLock
{
    DataLock() : acquired(global.lockData()) {}
    ~DataLock()
    {
        if (acquired)
            global.unlockData();
    }
    bool acquired;
};

// Frees a process table entry, removing any clients it still has from numClients.
static void freeProcess(MtsEspData *d, MtsEspProcess *p)
{
    int n = d->numClients - p->count;
    d->numClients = n > 0 ? n : 0;
    clearClientEntries(d, static_cast<int>(p - d->processes) + 1);
    memset(p, 0, sizeof(*p));
}

static bool hasLiveProcesses(MtsEspData *d)
{
    if (d->numUntrackedProcesses > 0)
        return true;
    for (int i = 0; i < kMtsEspMaxProcesses; i++)
        if (d->processes[i].pid)
            return true;
    return false;
}

// Best-effort crash recovery: reclaims any source slot whose owning process is confirmed dead (or
// whose pid has been reused by a different process, detected via start-time mismatch), and removes
// the clients of any such process from numClients. Called only from the registration entry points
// below (source/client plug-in load, state restore, source enumeration), never from
// resolveDefaultSourceId() or any other function expected to be called from the process thread,
// since isSlotOwnerAlive() may perform a syscall. No-ops entirely if ipc_crash_detection is
// disabled in MTS-ESP.conf, or if IPC isn't in use (global.islocal). Callers must hold DataLock
// first, same as any other mutation of these fields.
static void deactivateStaleSlots(MtsEspData *d)
{
    if (!d || !crashDetectionEnabled || global.islocal)
        return;
    for (int i = 0; i < kMtsEspMaxSources; i++)
        if (d->sources[i].active && !isSlotOwnerAlive(d->sources[i].ownerPid, d->sources[i].ownerStartTime, d->sources[i].ownerPidNamespace))
            deactivateSource(d, i, false); // crashed
    for (int i = 0; i < kMtsEspMaxProcesses; i++)
    {
        MtsEspProcess *p = &d->processes[i];
        if (p->pid && !isSlotOwnerAlive(p->pid, p->startTime, p->pidNamespace))
            freeProcess(d, p);
    }
}

// Returns this process's entry in processes, claiming a free one if create is true. Returns nullptr
// if there is none (or the table is full). Callers must hold DataLock.
static MtsEspProcess *findProcess(MtsEspData *d, bool create)
{
    const ProcessIdentity &self = currentIdentity();
    // Even if this process's entry is already there. A program started with exec() keeps the pid
    // and start time, and so the entry, of the one before it, whose liveness file exec() unlocked.
    if (create)
        ensureLivenessFile();
    MtsEspProcess *freeEntry = nullptr;
    for (int i = 0; i < kMtsEspMaxProcesses; i++)
    {
        MtsEspProcess *p = &d->processes[i];
        const ProcessIdentity entry = {p->pid, p->startTime, p->pidNamespace};
        if (sameIdentity(entry, self))
            return p;
        if (!p->pid && !freeEntry)
            freeEntry = p;
    }
    if (!create || !freeEntry)
        return nullptr;
    memset(freeEntry, 0, sizeof(*freeEntry));
    freeEntry->pid = self.pid;
    freeEntry->startTime = self.startTime;
    freeEntry->pidNamespace = self.pidNamespace;
    return freeEntry;
}

// On POSIX a crashed process never detaches, so its entry stays in the process table and the
// shared memory segment is never removed. Sweeping dead processes first means the shared data is
// still reset once every process attached to it has died.
void MtsEspGlobal::attach()
{
    attachedPid = 0;
    attachedUntracked = false;
    if (!data)
        return;
    deactivateStaleSlots(data);
#ifndef MTS_ESP_WIN
    if (crashDetectionEnabled && !islocal)
        removeStaleLivenessFiles();
#endif
    if (!hasLiveProcesses(data))
        initData(data, true);
    if (MtsEspProcess *p = findProcess(data, true))
        p->attached = 1;
    else
    {
        data->numUntrackedProcesses++;
        attachedUntracked = true;
    }
    attachedPid = currentProcessId();
}

bool MtsEspGlobal::detach()
{
    if (!data || attachedPid != currentProcessId())
        return false;
    if (attachedUntracked)
    {
        if (data->numUntrackedProcesses > 0)
            data->numUntrackedProcesses--;
    }
    else if (MtsEspProcess *p = findProcess(data, false))
        freeProcess(data, p);
    // The library is being unloaded, so any source this process hasn't de-registered has gone. It
    // can't be left to crash detection, as the process may carry on running.
    for (int i = 0; i < kMtsEspMaxSources; i++)
        if (data->sources[i].active && data->sources[i].ownerPid == attachedPid && data->sources[i].ownerPidNamespace == currentPidNamespace())
            deactivateSource(data, i, true);
    deactivateStaleSlots(data);
    return !hasLiveProcesses(data);
}

int MTS_GetVersionNumber() { return MTS_ESP_LIB_VERSION_INT; }

bool MTS_HasSource() { return data && resolveDefaultSourceId(data) >= 0; } // Returns true if there is at least one active source.

// Plug-ins built with the 1.x API call this both as a client, to decide whether to follow a source,
// and as a source, as MTS_CanRegisterMaster() is !MTS_HasMaster() in that API. A 1.x source can
// only register when no other source is active, so the same answer is right for both. Called on the
// process thread by 1.x clients, so must never lock or make system calls.
bool MTS_HasMaster() { return resolveDefaultSourceId(data) >= 0; }

// Source register/default

int MTS_RegisterSource()
{
    if (!data)
        return MTS_ESP_ERROR_NOT_INITIALIZED;
    DataLock lk;
    deactivateStaleSlots(data);
    return registerSource(data, -1);
}

void MTS_DeregisterSource(int sourceId)
{
    if (!data)
        return;
    DataLock lk;
    deactivateSource(data, sourceId, true);
}

// Connects each of a plug-in's sources to its saved slot, all under one lock, as used when the host
// sets state. Every source in the list is reset, including those which stay where they are, and the
// plug-in is expected to set them all again from its state. Registered sources move to their saved
// slots, which may be held by others in the list that are moving too, so swaps and longer cycles
// resolve. A move isn't a deregistration, so clients bound to the old slot keep waiting for a
// source with that id. A source whose saved slot is held by anything else keeps its current slot.
// Sources which aren't registered then claim their saved slots and those left over, whose saved
// slot was taken or who have none, claim the lowest free slots last so they can't take a slot saved
// by another source in the list. A source which can't connect gets an error code.
void MTS_RegisterSourcesWithSavedIds(int count, const int *savedIds, int *assignedIds)
{
    if (count <= 0 || count > kMtsEspMaxSources || !savedIds || !assignedIds)
        return; // invalid arguments
    if (!data)
    {
        for (int i = 0; i < count; i++)
            assignedIds[i] = MTS_ESP_ERROR_NOT_INITIALIZED;
        return;
    }
    DataLock lk;
    deactivateStaleSlots(data);

    int saved[kMtsEspMaxSources];
    bool registered[kMtsEspMaxSources];
    bool moving[kMtsEspMaxSources];
    int entryInSlot[kMtsEspMaxSources]; // the entry in this list holding each slot, or -1
    for (int slot = 0; slot < kMtsEspMaxSources; slot++)
        entryInSlot[slot] = -1;
    for (int i = 0; i < count; i++)
    {
        saved[i] = (savedIds[i] >= -1 && savedIds[i] < kMtsEspMaxSources) ? savedIds[i] : -1;
        registered[i] = validSourceSlot(assignedIds[i]) && entryInSlot[assignedIds[i]] == -1; // a repeated id counts once
        if (registered[i])
            entryInSlot[assignedIds[i]] = i;
    }

    // Registered sources not on their saved slot are candidates to move, the first to want a slot
    // taking it. A candidate drops out if its slot is held by anything other than a source which is
    // itself moving, repeating until nothing changes, since one dropping out can block another.
    bool wanted[kMtsEspMaxSources] = {};
    for (int i = 0; i < count; i++)
    {
        moving[i] = registered[i] && saved[i] != -1 && saved[i] != assignedIds[i] && !wanted[saved[i]];
        if (moving[i])
            wanted[saved[i]] = true;
    }
    for (bool changed = true; changed;)
    {
        changed = false;
        for (int i = 0; i < count; i++)
        {
            if (!moving[i] || !data->sources[saved[i]].active)
                continue;
            const int holder = entryInSlot[saved[i]];
            if (holder == -1 || !moving[holder])
            {
                moving[i] = false;
                changed = true;
            }
        }
    }

    // Release every moving source's slot before claiming any, so that cycles work. Each slot is
    // reset once, when it's claimed, and the legacy mirror is synced once at the end. An explicit
    // default follows its source.
    const int oldDefault = data->defaultSourceId;
    int newDefault = oldDefault;
    for (int i = 0; i < count; i++)
        if (moving[i])
        {
            if (oldDefault == assignedIds[i])
                newDefault = saved[i];
            vacateSlot(data, assignedIds[i]);
        }
    for (int i = 0; i < count; i++)
        if (moving[i])
            assignedIds[i] = registerSource(data, saved[i], false);
    if (newDefault != oldDefault)
        data->defaultSourceId = newDefault;

    // Sources staying where they are are reset too, so every source starts from its initial state.
    for (int i = 0; i < count; i++)
        if (registered[i] && !moving[i])
            resetSourceSlot(&data->sources[assignedIds[i]], assignedIds[i]);

    // Sources which aren't registered claim their saved slots, then any left over claim free ones.
    for (int i = 0; i < count; i++)
        if (!registered[i])
            assignedIds[i] = saved[i] >= 0 ? registerSource(data, saved[i], false) : MTS_ESP_ERROR_ID_UNAVAILABLE;
    for (int i = 0; i < count; i++)
        if (!registered[i] && assignedIds[i] == MTS_ESP_ERROR_ID_UNAVAILABLE)
            assignedIds[i] = registerSource(data, -1, false);
    syncLegacyDefaultTable(data);
}

bool MTS_HasIPC() { return !global.islocal; }

bool MTS_HasCrashDetection() { return crashDetectionEnabled && !global.islocal; }

// A full reset, reached from the source API through MTS_ReinitializeSource(-1).
static void reinitializeAll()
{
    if (!data)
        return;
    DataLock lk;
    deactivateStaleSlots(data);
    // Without crash detection there's no telling which clients are still alive, and this is the
    // only way left to clear a count made stale by a crash.
    if (!crashDetectionEnabled)
    {
        for (int i = 0; i < kMtsEspMaxProcesses; i++)
            data->processes[i].count = 0;
        data->numUntrackedClients = 0;
        clearClientEntries(data, 0);
    }
    initData(data, false);
}

// Only reached by source plug-ins built with the 1.x API, which offer this to the user whenever
// another source is active. With crash detection enabled, stale slots are already reclaimed, so
// this only clears a live legacy source. Live sources registered with the current API are left
// alone, and the 1.x source stays blocked by them. Without crash detection nothing else can clear
// a stale source, so it's a full reset.
void MTS_Reinitialize()
{
    if (!data)
        return;
    if (!crashDetectionEnabled)
    {
        reinitializeAll();
        return;
    }
    DataLock lk;
    deactivateStaleSlots(data);
    if (data->hasLegacySource)
        deactivateSource(data, kMtsEspLegacySourceId, false);
}

void MTS_ReinitializeSource(int sourceId)
{
    if (!data)
        return;
    if (sourceId == -1)
    {
        reinitializeAll();
        return;
    }
    DataLock lk;
    deactivateSource(data, sourceId, false);
}

bool MTS_SetDefaultSource(int sourceId)
{
    if (!data || sourceId < -1 || sourceId >= kMtsEspMaxSources)
        return false;
    DataLock lk;
    if (sourceId >= 0 && !data->sources[sourceId].active)
        return false;
    data->defaultSourceId = sourceId;
    clientsChanged(data);
    syncLegacyDefaultTable(data);
    return true;
}

// With resolveDefault, the source default-following clients follow. Otherwise the default set with
// MTS_SetDefaultSource(), or -1 if the default is automatic.
int MTS_GetDefaultSourceId(bool resolveDefault)
{
    if (resolveDefault)
        return resolveDefaultSourceId(data);
    if (!data)
        return -1;
    const int id = data->defaultSourceId;
    return (id >= 0 && id < kMtsEspMaxSources && data->sources[id].active) ? id : -1;
}

void MTS_SetSourceName(const char *name, int sourceId)
{
    if (name && validSourceSlot(sourceId))
        strncpy(data->sources[sourceId].sourceName, name, 255);
}

int MTS_GetNumClients() { return data ? data->numClients.load(std::memory_order_relaxed) : 0; }

// Multi-source: source setters with explicit source id

void MTS_SetNoteTuningsWithId(const double *freqs, int sourceId)
{
    if (freqs && validSourceSlot(sourceId))
    {
        memcpy(data->sources[sourceId].table, freqs, 128 * sizeof(double));
        syncLegacyDefaultNoteTunings(data, sourceId, freqs);
        tuningChanged(data->sources[sourceId]);
    }
}

void MTS_SetNoteTuningWithId(double freq, char midinote, int sourceId)
{
    if (!(midinote & ~127) && validSourceSlot(sourceId))
    {
        data->sources[sourceId].table[midinote & 127] = freq;
        syncLegacyDefaultNoteTuning(data, sourceId, midinote, freq);
        tuningChanged(data->sources[sourceId]);
    }
}

void MTS_SetScaleNameWithId(const char *name, int sourceId)
{
    if (name && validSourceSlot(sourceId))
        strncpy(data->sources[sourceId].scaleName, name, 1023);
}

void MTS_SetPeriodRatioWithId(double periodRatio, int sourceId)
{
    if (validSourceSlot(sourceId))
    {
        data->sources[sourceId].periodRatio = periodRatio;
        tuningChanged(data->sources[sourceId]);
    }
}

void MTS_SetMapSizeWithId(signed char size, int sourceId)
{
    if (validSourceSlot(sourceId))
    {
        data->sources[sourceId].mapSize = size;
        tuningChanged(data->sources[sourceId]);
    }
}

void MTS_SetMapStartKeyWithId(signed char key, int sourceId)
{
    if (validSourceSlot(sourceId))
    {
        data->sources[sourceId].mapStartKey = key;
        tuningChanged(data->sources[sourceId]);
    }
}

void MTS_SetRefKeyWithId(signed char key, int sourceId)
{
    if (validSourceSlot(sourceId))
    {
        data->sources[sourceId].refKey = key;
        tuningChanged(data->sources[sourceId]);
    }
}

void MTS_SetSourceFlagsWithId(int flags, int sourceId)
{
    if (validSourceSlot(sourceId))
        data->sources[sourceId].flags = flags;
}

void MTS_FilterNoteWithId(bool doFilter, char midinote, signed char midichannel, int sourceId)
{
    if (midinote & ~127 || !validSourceSlot(sourceId))
        return;
    MtsEspSourceData &s = data->sources[sourceId];
    if (doFilter)
    {
        if (!(midichannel & ~15))
        {
            s.noteFilter[((midichannel) << 2) + (midinote >> 5)] |= 1 << (midinote & 31);
        }
        else
        {
            for (int j = 0; j < 64; j += 4)
                s.noteFilter[j + (midinote >> 5)] |= 1 << (midinote & 31);
        }
    }
    else
    {
        if (!(midichannel & ~15))
        {
            s.noteFilter[((midichannel) << 2) + (midinote >> 5)] &= ~(1 << (midinote & 31));
        }
        else
        {
            for (int j = 0; j < 64; j += 4)
                s.noteFilter[j + (midinote >> 5)] &= ~(1 << (midinote & 31));
        }
    }
}

void MTS_SetNoteFilterWithId(const int32_t *filter, int sourceId)
{
    if (filter && validSourceSlot(sourceId))
        memcpy(data->sources[sourceId].noteFilter, filter, kMtsEspNoteFilterSize * sizeof(int32_t));
}

void MTS_ClearNoteFilterWithId(int sourceId)
{
    if (validSourceSlot(sourceId))
        memset(data->sources[sourceId].noteFilter, 0, kMtsEspNoteFilterSize * sizeof(int32_t));
}

void MTS_SetMultiChannelWithId(bool set, signed char midichannel, int sourceId)
{
    if (midichannel & ~15 || !validSourceSlot(sourceId))
        return;

    const unsigned int mask = 1u << midichannel;
    uint16_t &channels = data->sources[sourceId].channelsInUse;
    channels = static_cast<uint16_t>(set ? channels | mask : channels & ~mask);
    tuningChanged(data->sources[sourceId]);
}

void MTS_SetMultiChannelNoteTuningsWithId(const double *freqs, signed char midichannel, int sourceId)
{
    if (!(midichannel & ~15) && freqs && validSourceSlot(sourceId))
    {
        memcpy(data->sources[sourceId].channelTables[midichannel], freqs, 128 * sizeof(double));
        syncLegacyDefaultMultiChannelNoteTunings(data, sourceId, midichannel, freqs);
        tuningChanged(data->sources[sourceId]);
    }
}

void MTS_SetMultiChannelNoteTuningWithId(double freq, char midinote, signed char midichannel, int sourceId)
{
    if (!(midichannel & ~15) && !(midinote & ~127) && validSourceSlot(sourceId))
    {
        data->sources[sourceId].channelTables[midichannel][midinote & 127] = freq;
        syncLegacyDefaultMultiChannelNoteTuning(data, sourceId, midichannel, midinote, freq);
        tuningChanged(data->sources[sourceId]);
    }
}

void MTS_FilterNoteMultiChannelWithId(bool doFilter, char midinote, signed char midichannel, int sourceId)
{
    if (!(midichannel & ~15) && !(midinote & ~127) && validSourceSlot(sourceId))
    {
        MtsEspSourceData &s = data->sources[sourceId];
        if (doFilter)
            s.channelNoteFilters[midichannel][midinote >> 5] |= 1 << (midinote & 31);
        else
            s.channelNoteFilters[midichannel][midinote >> 5] &= ~(1 << (midinote & 31));
    }
}

void MTS_SetNoteFilterMultiChannelWithId(const int32_t *filter, signed char midichannel, int sourceId)
{
    if (!(midichannel & ~15) && filter && validSourceSlot(sourceId))
        memcpy(data->sources[sourceId].channelNoteFilters[midichannel], filter, kMtsEspNoteFilterChannelSize * sizeof(int32_t));
}

void MTS_ClearNoteFilterMultiChannelWithId(signed char midichannel, int sourceId)
{
    if (!(midichannel & ~15) && validSourceSlot(sourceId))
        memset(data->sources[sourceId].channelNoteFilters[midichannel], 0, kMtsEspNoteFilterChannelSize * sizeof(int32_t));
}

// Source legacy MTS-ESP 1.x support

// A source using the deprecated no-id path keeps its 1.x behavior, it can only register as the sole
// source and nothing else can register alongside it. Sources of both kinds can't be used together,
// so that a session in which every source registered loads the same way in any order. Note that
// source plug-ins built with the 1.x API don't call this, they use !MTS_HasMaster(), see above.
bool MTS_CanRegisterMaster()
{
    if (!data)
        return false;
    DataLock lk;
    deactivateStaleSlots(data);
    return data->lowestActiveSourceId == -1;
}

void MTS_RegisterMaster(void *unused)
{
    (void)unused;
    if (!data)
        return;
    DataLock lk;
    deactivateStaleSlots(data);
    if (data->lowestActiveSourceId == -1) // checked again here as 1.x sources check before calling this, not atomically
        data->hasLegacySource = registerSource(data, kMtsEspLegacySourceId) == kMtsEspLegacySourceId;
    // otherwise silently no-op, a 1.x source has no way to be told
}

void MTS_DeregisterMaster()
{
    if (!data)
        return;
    DataLock lk;
    if (data->hasLegacySource)
        deactivateSource(data, kMtsEspLegacySourceId, true);
    // hasLegacySource is cleared by deactivateSource() as a side effect of the call above.
}

// Reads the id once, it can become -1 at any moment if another thread or process resets the slot.
// The WithId setters then only need to check the value they were given.
static inline int legacySourceId() { return data && data->hasLegacySource ? kMtsEspLegacySourceId : -1; }

// clang-format off
void MTS_SetNoteTunings(const double *freqs)                                                { MTS_SetNoteTuningsWithId(freqs, legacySourceId()); }
void MTS_SetNoteTuning(double freq, char midinote)                                          { MTS_SetNoteTuningWithId(freq, midinote, legacySourceId()); }
void MTS_SetScaleName(const char *name)                                                     { MTS_SetScaleNameWithId(name, legacySourceId()); }
void MTS_SetPeriodRatio(double periodRatio)                                                 { MTS_SetPeriodRatioWithId(periodRatio, legacySourceId()); }
void MTS_SetMapSize(signed char size)                                                       { MTS_SetMapSizeWithId(size, legacySourceId()); }
void MTS_SetMapStartKey(signed char key)                                                    { MTS_SetMapStartKeyWithId(key, legacySourceId()); }
void MTS_SetRefKey(signed char key)                                                         { MTS_SetRefKeyWithId(key, legacySourceId()); }
void MTS_FilterNote(bool doFilter, char midinote, signed char midichannel)                  { MTS_FilterNoteWithId(doFilter, midinote, midichannel, legacySourceId()); }
void MTS_SetNoteFilter(const int32_t *filter)                                               { MTS_SetNoteFilterWithId(filter, legacySourceId()); }
void MTS_ClearNoteFilter()                                                                  { MTS_ClearNoteFilterWithId(legacySourceId()); }
void MTS_SetMultiChannel(bool set, signed char midichannel)                                 { MTS_SetMultiChannelWithId(set, midichannel, legacySourceId()); }
void MTS_SetMultiChannelNoteTunings(const double *freqs, signed char midichannel)           { MTS_SetMultiChannelNoteTuningsWithId(freqs, midichannel, legacySourceId()); }
void MTS_SetMultiChannelNoteTuning(double freq, char midinote, signed char midichannel)     { MTS_SetMultiChannelNoteTuningWithId(freq, midinote, midichannel, legacySourceId()); }
void MTS_FilterNoteMultiChannel(bool doFilter, char midinote, signed char midichannel)      { MTS_FilterNoteMultiChannelWithId(doFilter, midinote, midichannel, legacySourceId()); }
void MTS_SetNoteFilterMultiChannel(const int32_t *filter, signed char midichannel)          { MTS_SetNoteFilterMultiChannelWithId(filter, midichannel, legacySourceId()); }
void MTS_ClearNoteFilterMultiChannel(signed char midichannel)                               { MTS_ClearNoteFilterMultiChannelWithId(midichannel, legacySourceId()); }
// clang-format on

// Clients see a bypassed source as a reset slot, see sourceToFollow(), so the source needn't reset
// its tuning and set it again. -1 means the legacy slot, as for the setters above. Returns false if
// the slot isn't registered.
bool MTS_SetSourceBypassedWithId(bool bypassed, int sourceId)
{
    if (sourceId == -1)
        sourceId = legacySourceId();
    if (!validSourceSlot(sourceId))
        return false;
    MtsEspSourceData &s = data->sources[sourceId];
    if (s.bypassed.exchange(bypassed) != bypassed)
    {
        syncLegacyDefaultTable(data);
        s.notifyKeyForRetuning++; // after the mirror, so a client seeing the new key sees its tuning
    }
    return true;
}

// Legacy MTS-ESP 1.x support. Bypasses the legacy source, and does nothing without one.
void MTS_SetMasterBypassed(bool bypassed) { MTS_SetSourceBypassedWithId(bypassed, legacySourceId()); }

// Client

// Counts a client, and with withEntry claims an entry for it so that a source can list it. Returns
// a handle for the entry, or -1 if there isn't one. Callers must hold DataLock.
static int registerClient(bool withEntry)
{
    deactivateStaleSlots(data);
    int handle = -1;
    if (MtsEspProcess *p = findProcess(data, true))
    {
        p->count++;
        for (int i = 0; i < kMtsEspMaxClientEntries && withEntry && handle == -1; i++)
        {
            MtsEspClientEntry *e = &data->clients[i];
            if (e->process)
                continue;
            clearClientEntry(e); // gives it a new serial
            e->process = static_cast<int>(p - data->processes) + 1;
            handle = (e->serial << kMtsEspClientIndexBits) | i;
        }
    }
    else
    {
        data->numUntrackedClients++; // still counted if the table is full, just never crash-corrected
    }
    data->numClients++;
    clientsChanged(data);
    return handle;
}

void MTS_RegisterClient()
{
    if (!data)
        return;
    DataLock lk;
    registerClient(false);
}

int MTS_RegisterClientEntry()
{
    if (!data)
        return -1;
    DataLock lk;
    return registerClient(true);
}

// Removes a client from the count, and its entry if it has one. A handle of -1 means none.
static void deregisterClient(int handle)
{
    MtsEspProcess *p = findProcess(data, false);
    // A fork() child tearing down a client inherited from its parent finds no entry of its own
    MtsEspClientEntry *e = clientEntry(data, handle);
    if (p && e && e->process == static_cast<int>(p - data->processes) + 1)
        clearClientEntry(e);
    if (p && p->count > 0)
    {
        p->count--;
        if (!p->count && !p->attached)
        {
            clearClientEntries(data, static_cast<int>(p - data->processes) + 1); // none should be left, but none may outlive its process entry
            memset(p, 0, sizeof(*p));
        }
    }
    else if (data->numUntrackedClients > 0)
    {
        data->numUntrackedClients--;
    }
    else
    {
        return; // not one of ours, e.g. a fork() child tearing down clients inherited from its parent
    }
    if (data->numClients > 0)
        data->numClients--;
    clientsChanged(data);
}

void MTS_DeregisterClient()
{
    if (!data)
        return;
    DataLock lk;
    deregisterClient(-1);
}

void MTS_DeregisterClientEntry(int handle)
{
    if (!data)
        return;
    DataLock lk;
    deregisterClient(handle);
}

void MTS_SetClientName(int handle, const char *name)
{
    if (!data || !name)
        return;
    DataLock lk;
    MtsEspClientEntry *e = clientEntry(data, handle);
    if (!e || !e->process)
        return;
    // Copies whole UTF-8 characters only, so a source never shows half of one. The last byte stays
    // null, see clearClientEntry().
    size_t n = strlen(name);
    if (n > sizeof(e->name) - 1)
    {
        n = sizeof(e->name) - 1;
        size_t lead = n;
        while (lead > 0 && (static_cast<unsigned char>(name[lead]) & 0xC0) == 0x80)
            lead--;
        n = lead; // name[n] is the first byte not copied, so cut before the character it's in
    }
    memset(e->name, 0, sizeof(e->name));
    memcpy(e->name, name, n);
    clientsChanged(data);
}

// Called whenever the client's binding changes, which may be on the process thread, so never locks.
// A full reset in between finding the entry and storing to it could leave the binding in another
// client's entry. That client is then listed under the wrong source until it binds again, which a
// user re-initializing after a crash can accept.
void MTS_SetClientSourceId(int handle, int sourceId, int deregistrationCount)
{
    MtsEspClientEntry *e = clientEntry(data, handle);
    if (!e || sourceId < -1 || sourceId >= kMtsEspMaxSources)
        return;
    e->binding.store(packClientBinding(sourceId, sourceId >= 0 ? static_cast<uint32_t>(deregistrationCount) : 0), std::memory_order_relaxed);
    clientsChanged(data);
}

// Reads only the active flags, without locking or sweeping for crashed processes, so it's cheap
// enough for a UI to poll. A source left by a crashed process is counted until the next sweep.
int MTS_GetNumRegisteredSources()
{
    if (!data)
        return 0;
    int n = 0;
    for (int i = 0; i < kMtsEspMaxSources; i++)
        if (data->sources[i].active)
            n++;
    return n;
}

int MTS_GetRegisteredSourceIds(int *outIds, int maxCount)
{
    if (!data || !outIds || maxCount <= 0)
        return 0;
    DataLock lk;
    deactivateStaleSlots(data);
    int n = 0;
    for (int i = 0; i < kMtsEspMaxSources && n < maxCount; i++)
        if (data->sources[i].active)
            outIds[n++] = i;
    return n;
}

int MTS_GetClientNames(int sourceId, char *names, int maxNames, int *numUnnamed)
{
    if (numUnnamed)
        *numUnnamed = 0;
    if (!data)
        return 0;
    DataLock lk;
    deactivateStaleSlots(data);
    const int defaultId = resolveDefaultSourceId(data);
    if (sourceId == -1)
        sourceId = defaultId;
    if (!validSourceSlot(sourceId))
        return 0;
    int named = 0, unnamed = 0, entries = 0;
    for (int i = 0; i < kMtsEspMaxClientEntries; i++)
    {
        const MtsEspClientEntry &e = data->clients[i];
        if (!e.process)
            continue;
        entries++;
        if (followedSourceId(data, e, defaultId) != sourceId)
            continue;
        if (!e.name[0])
        {
            unnamed++;
            continue;
        }
        if (names && named < maxNames)
            memcpy(names + named * kMtsEspClientNameSize, e.name, kMtsEspClientNameSize);
        named++;
    }
    // Clients without an entry registered with MTS_RegisterClient(), so were built with the 1.x API
    // and can only follow the default source, or are beyond the entry or process table.
    const int numClients = data->numClients;
    if (sourceId == defaultId && numClients > entries)
        unnamed += numClients - entries;
    if (numUnnamed)
        *numUnnamed = unnamed;
    return named;
}

int MTS_GetClientChangeCount() { return data ? data->clientChangeCount.load(std::memory_order_relaxed) : 0; }

const char *MTS_GetSourceName(int sourceId)
{
    if (sourceId == -1)
        sourceId = resolveDefaultSourceId(data);
    // A legacy source can't provide a name, so it has none rather than the default "Source 1".
    if (!validSourceId(sourceId) || (data->hasLegacySource && sourceId == kMtsEspLegacySourceId))
        return "";
    return data->sources[sourceId].sourceName;
}

// True while a source registered via the deprecated MTS_RegisterMaster() path holds a slot, which
// blocks every other source, so a client can hide its source picker.
bool MTS_HasLegacySource() { return data && data->hasLegacySource; }

// MTS_HasSourceWithId is the one true "is a source really here" check (bounds + active). Every
// other WithId getter below is bounds-only. A slot's address is stable for the process lifetime
// so client-side code can cache pointers once and rely on MTS_HasSourceWithId() to know whether to
// trust them.
bool MTS_HasSourceWithId(int sourceId) { return validSourceSlot(sourceId); }

int MTS_GetSourceDeregistrationCount(int sourceId) { return validSourceId(sourceId) ? static_cast<int>(data->sourceDeregistrationCount[sourceId]) : 0; }

// Legacy client getters: delegate straight through to the WithId equivalents using source id -1
// (the current default source).

// clang-format off
const char *MTS_GetScaleName()                                                  { return MTS_GetScaleNameWithId(-1); }
double MTS_GetPeriodRatio()                                                     { return MTS_GetPeriodRatioWithId(-1); }
signed char MTS_GetMapSize()                                                    { return MTS_GetMapSizeWithId(-1); }
signed char MTS_GetMapStartKey()                                                { return MTS_GetMapStartKeyWithId(-1); }
signed char MTS_GetRefKey()                                                     { return MTS_GetRefKeyWithId(-1); }
bool MTS_ShouldFilterNote(char midinote, signed char midichannel)               { return MTS_ShouldFilterNoteWithId(midinote, midichannel, -1); }
bool MTS_UseMultiChannelTuning(signed char midichannel)                         { return MTS_UseMultiChannelTuningWithId(midichannel, -1); }
bool MTS_ShouldFilterNoteMultiChannel(char midinote, signed char midichannel)   { return MTS_ShouldFilterNoteMultiChannelWithId(midinote, midichannel, -1); }
int MTS_GetNotifyKeyForRetuning()                                               { return MTS_GetNotifyKeyForRetuningWithId(-1); }

// Pre-multi-source clients call these two functions once at startup and cache the raw pointer
// forever instead of calling through the library again so, unlike the rest of the legacy getters
// above, these can't just delegate to the WithId(-1) equivalents. Returning the address of the
// mirror that syncLegacyDefaultTable() keeps up to date gives old clients one fixed and permanently
// valid address whose contents transparently follow the current default source.
const double *MTS_GetTuningTable()                                              { return data ? data->legacyTable : nullptr; }
const double *MTS_GetMultiChannelTuningTable(signed char midichannel)           { return data && !(midichannel & ~15) ? data->legacyChannelTables[midichannel] : nullptr; }
// clang-format on

// Multi-source client getters, taking an explicit source id in range [0, 15], or -1 to resolve to
// the current default source.

// The slot a client getter reads, -1 meaning the current default source, or nullptr if there's
// none. A bypassed source reads as a reset slot. Called on the process thread, so never locks.
static const MtsEspSourceData *sourceToFollow(int sourceId)
{
    if (sourceId == -1)
        sourceId = resolveDefaultSourceId(data);
    if (!validSourceId(sourceId))
        return nullptr;
    return data->sources[sourceId].bypassed ? resetSourceState() : &data->sources[sourceId];
}

// The slot itself, even while bypassed. Clients cache the table addresses these give them when
// they load, so they must stay the slot's own. A current client gives 12-TET itself while its
// source is bypassed.
static const MtsEspSourceData *sourceSlot(int sourceId)
{
    if (sourceId == -1)
        sourceId = resolveDefaultSourceId(data);
    return validSourceId(sourceId) ? &data->sources[sourceId] : nullptr;
}

bool MTS_IsSourceBypassedWithId(int sourceId)
{
    if (sourceId == -1)
        sourceId = resolveDefaultSourceId(data);
    return validSourceSlot(sourceId) && data->sources[sourceId].bypassed;
}

// Legacy MTS-ESP 1.x support, reports the default source, which 1.x clients follow.
bool MTS_MasterIsBypassed() { return MTS_IsSourceBypassedWithId(-1); }

const double *MTS_GetTuningTableWithId(int sourceId)
{
    const MtsEspSourceData *s = sourceSlot(sourceId);
    return s ? s->table : nullptr;
}

const char *MTS_GetScaleNameWithId(int sourceId)
{
    const MtsEspSourceData *s = sourceToFollow(sourceId);
    return s ? s->scaleName : "";
}

// Sources can set any value, so the getters only return usable ones, or what clients would get if
// none was set. This also protects clients built with older versions of the API.
static double validPeriodRatio(double ratio)
{
    return ratio > 0.0 && ratio <= DBL_MAX ? ratio : 2.0; // also false for NaN
}

static signed char validMapSize(signed char size)
{
    return size > 0 ? size : static_cast<signed char>(-1);
}

static signed char validKey(signed char key)
{
    return key >= 0 ? key : static_cast<signed char>(-1);
}

double MTS_GetPeriodRatioWithId(int sourceId)
{
    const MtsEspSourceData *s = sourceToFollow(sourceId);
    return s ? validPeriodRatio(s->periodRatio) : 2.0;
}

signed char MTS_GetMapSizeWithId(int sourceId)
{
    const MtsEspSourceData *s = sourceToFollow(sourceId);
    return s ? validMapSize(s->mapSize) : static_cast<signed char>(-1);
}

signed char MTS_GetMapStartKeyWithId(int sourceId)
{
    const MtsEspSourceData *s = sourceToFollow(sourceId);
    return s ? validKey(s->mapStartKey) : static_cast<signed char>(-1);
}

signed char MTS_GetRefKeyWithId(int sourceId)
{
    const MtsEspSourceData *s = sourceToFollow(sourceId);
    return s ? validKey(s->refKey) : static_cast<signed char>(-1);
}

bool MTS_ShouldFilterNoteWithId(char midinote, signed char midichannel, int sourceId)
{
    const MtsEspSourceData *s = sourceToFollow(sourceId);
    if (!s || midinote & ~127)
        return false;
    if (!(midichannel & ~15))
        return s->noteFilter[(midichannel << 2) + (midinote >> 5)] & 1 << (midinote & 31);
    for (int i = 0; i < 64; i += 4)
        if (s->noteFilter[i + (midinote >> 5)] & 1 << (midinote & 31))
            return true;
    return false;
}

bool MTS_UseMultiChannelTuningWithId(signed char midichannel, int sourceId)
{
    const MtsEspSourceData *s = sourceToFollow(sourceId);
    return s && !(midichannel & ~15) && (s->channelsInUse & 1 << midichannel) != 0;
}

const double *MTS_GetMultiChannelTuningTableWithId(signed char midichannel, int sourceId)
{
    const MtsEspSourceData *s = sourceSlot(sourceId);
    return s && !(midichannel & ~15) ? s->channelTables[midichannel] : nullptr; // no table for -1 or any other channel out of range
}

bool MTS_ShouldFilterNoteMultiChannelWithId(char midinote, signed char midichannel, int sourceId)
{
    const MtsEspSourceData *s = sourceToFollow(sourceId);
    return s && !(midichannel & ~15 || midinote & ~127) && (s->channelNoteFilters[midichannel][midinote >> 5] & 1 << (midinote & 31)) != 0;
}

// Reads the real slot even while bypassed, as bypassing and un-bypassing bump its key.
int MTS_GetNotifyKeyForRetuningWithId(int sourceId)
{
    const MtsEspSourceData *s = sourceSlot(sourceId);
    return s ? s->notifyKeyForRetuning.load() : 0;
}

int MTS_GetSourceFlagsWithId(int sourceId)
{
    const MtsEspSourceData *s = sourceToFollow(sourceId);
    if (!s)
        return 0;
    int flags = s->flags;
    if (s->channelsInUse)
        flags |= MTS_ESP_FLAGS_IS_MULTI_CHANNEL;
    // periodic is only reported with a usable map, so clients can rely on it
    if (validMapSize(s->mapSize) == -1 || validKey(s->mapStartKey) == -1)
        flags &= ~MTS_ESP_FLAGS_IS_PERIODIC;
    return flags;
}
