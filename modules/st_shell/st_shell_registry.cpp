// The process-wide ST registry and multiview pins off macOS (there st_shell_registry.mm is compiled instead).
//
// Windows: every ST plug-in DLL finds the same structures through a tiny named section ("...<process id>") holding
// their address. The first DLL that asks creates the structure and publishes it, under a named mutex so two DLLs
// loading at once agree. Handles and memory belong to the process, not the DLL, and are never released: the
// structures must outlive every DLL that might use them. They go away with the process.
// Linux: the same idea with an unnamed file in memory (memfd): its label is the name, its content the address, and
// /proc/self/fd lists the ones this process has. Never closed, gone with the process, not passed on to other programs.
// Elsewhere: structures for this binary only.
#include "st_shell.h"

#include <cstdlib>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX 1
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN 1
 #endif
 #include <windows.h>
 #include <cwchar>
 #define ST_SHARED_NAME(name) L##name
#else
 #define ST_SHARED_NAME(name) name
#endif

#if JUCE_LINUX
 #include <cerrno>
 #include <cstdio>
 #include <cstring>
 #include <dirent.h>
 #include <fcntl.h>
 #include <sys/file.h>
 #include <sys/mman.h>
 #include <unistd.h>
#endif

namespace st::shared
{

#if JUCE_WINDOWS

static_assert (sizeof (CRITICAL_SECTION) <= sizeof (SharedMutex) && alignof (CRITICAL_SECTION) <= alignof (SharedMutex));

static CRITICAL_SECTION* section (SharedMutex& m) { return reinterpret_cast<CRITICAL_SECTION*> (m.storage); }

void initSharedMutex (SharedMutex& m)   { InitializeCriticalSection (section (m)); }
void lockSharedMutex (SharedMutex& m)   { EnterCriticalSection (section (m)); }
void unlockSharedMutex (SharedMutex& m) { LeaveCriticalSection (section (m)); }

/** Zeroed memory from the process heap (every DLL has its own C runtime). */
static void* allocate (size_t size) { return HeapAlloc (GetProcessHeap(), HEAP_ZERO_MEMORY, size); }

/** The process-wide object published under `name` (created with `create` by the first DLL that asks), or nullptr. */
static void* findOrPublish (const wchar_t* name, void* (*create)())
{
    wchar_t sectionName[96], mutexName[96];
    std::swprintf (sectionName, 96, L"Local\\%ls-%lu", name, (unsigned long) GetCurrentProcessId());
    std::swprintf (mutexName, 96, L"Local\\%ls-lock-%lu", name, (unsigned long) GetCurrentProcessId());

    HANDLE mutex = CreateMutexW (nullptr, FALSE, mutexName);
    if (mutex == nullptr) return nullptr;
    const auto wait = WaitForSingleObject (mutex, 2000);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) { CloseHandle (mutex); return nullptr; }

    void* result = nullptr;
    HANDLE mapping = CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof (void*), sectionName);
    const bool existed = GetLastError() == ERROR_ALREADY_EXISTS;
    if (mapping != nullptr)
    {
        if (auto* slot = static_cast<void**> (MapViewOfFile (mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof (void*))))
        {
            if (*slot == nullptr) *slot = create();
            result = *slot;
            UnmapViewOfFile (slot);
        }
        // The DLL that published keeps its handle open for the life of the process: the section lives on it.
        if (existed || result == nullptr) CloseHandle (mapping);
    }

    ReleaseMutex (mutex);
    CloseHandle (mutex);
    return result;
}

#else

void initSharedMutex (SharedMutex& m)
{
    pthread_mutexattr_t attr;
    pthread_mutexattr_init (&attr);
    pthread_mutexattr_settype (&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init (&m, &attr);
    pthread_mutexattr_destroy (&attr);
}
void lockSharedMutex (SharedMutex& m)   { pthread_mutex_lock (&m); }
void unlockSharedMutex (SharedMutex& m) { pthread_mutex_unlock (&m); }

static void* allocate (size_t size) { return std::calloc (1, size); }

#if JUCE_LINUX

/** This process's memfd labelled `name`, or -1. */
static int findPublished (const char* name)
{
    char wanted[128];
    std::snprintf (wanted, sizeof (wanted), "/memfd:%s (deleted)", name);

    int found = -1;
    if (auto* dir = opendir ("/proc/self/fd"))
    {
        while (const auto* entry = readdir (dir))
        {
            char target[128];
            const auto length = readlinkat (dirfd (dir), entry->d_name, target, sizeof (target) - 1);
            if (length <= 0) continue;
            target[length] = 0;
            if (std::strcmp (target, wanted) == 0) { found = std::atoi (entry->d_name); break; }
        }
        closedir (dir);
    }
    return found;
}

/** The process-wide object published under `name` (created with `create` by the first binary that asks), or nullptr. */
static void* findOrPublish (const char* name, void* (*create)())
{
    // Two binaries loading at once must agree on one structure. A lock on the process's own /proc folder is seen by every
    // binary in the process and by nobody else, and closing the folder releases it.
    const int process = open ("/proc/self", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (process < 0) return nullptr;
    int locked;
    do { locked = flock (process, LOCK_EX); } while (locked != 0 && errno == EINTR);
    if (locked != 0) { close (process); return nullptr; }

    void* result = nullptr;
    if (const int published = findPublished (name); published >= 0)
    {
        if (pread (published, &result, sizeof (result), 0) != (ssize_t) sizeof (result)) result = nullptr;
    }
    else if (const int slot = memfd_create (name, MFD_CLOEXEC); slot >= 0)
    {
        result = create();
        if (pwrite (slot, &result, sizeof (result), 0) != (ssize_t) sizeof (result))
        {
            std::free (result);
            result = nullptr;
            close (slot);
        }
    }
    close (process);
    return result;
}

#else

static void* findOrPublish (const char*, void* (*create)()) { return create(); }

#endif
#endif

static void* createRegistry()
{
    auto* r = static_cast<Registry*> (allocate (sizeof (Registry)));
    r->magic = kMagic;
    r->version = kVersion;
    r->size = (uint32_t) sizeof (Registry);
    initSharedMutex (r->lock);
    r->nextUid = 1;
    return r;
}

static void* createPins()
{
    auto* p = static_cast<Pins*> (allocate (sizeof (Pins)));
    p->magic = kPinsMagic;
    p->version = kPinsVersion;
    p->size = (uint32_t) sizeof (Pins);
    initSharedMutex (p->lock);
    return p;
}

Registry& getSharedRegistry()
{
    static Registry* shared = []
    {
        auto* r = static_cast<Registry*> (findOrPublish (ST_SHARED_NAME ("STShellSharedRegistryV1"), &createRegistry));
        // Not ours (or a different layout): a private registry rather than corrupting a foreign one.
        if (r == nullptr || r->magic != kMagic || r->version != kVersion || r->size != (uint32_t) sizeof (Registry))
            r = static_cast<Registry*> (createRegistry());
        return r;
    }();
    return *shared;
}

Pins& getSharedPins()
{
    static Pins* shared = []
    {
        auto* p = static_cast<Pins*> (findOrPublish (ST_SHARED_NAME ("STShellSharedPinsV1"), &createPins));
        if (p == nullptr || p->magic != kPinsMagic || p->version != kPinsVersion || p->size != (uint32_t) sizeof (Pins))
            p = static_cast<Pins*> (createPins());
        return p;
    }();
    return *shared;
}

} // namespace st::shared
