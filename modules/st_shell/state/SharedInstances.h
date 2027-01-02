#pragma once

#include <cstdint>
#if ! defined (_WIN32)
 #include <pthread.h>
#endif

/*  Process-wide registry shared by every ST plug-in binary (ST EQ, ST Sat...).

    Each plug-in is its own binary with its own copy of JUCE and of this shell, so instances of different
    plug-ins can't see each other through C++ statics. This is the meeting point: one plain-C structure per
    process, found by name (see getSharedRegistry), that every binary adds its instances to.

    Everything that crosses a binary boundary is plain C: integers, C strings filled into caller buffers, raw
    32-bit premultiplied ARGB pixels and function pointers into the binary that owns the instance. Never pass
    JUCE objects across. The layout is frozen: a different layout needs a new version / registry name.

    Rules
      - An instance's api functions live in its owner's binary: never call them after the instance has been
        removed (InstanceRegistry tells every binary synchronously, and the owner invalidates its views first).
      - Views are ids, not pointers; unknown ids are ignored, so a stale id is harmless.
      - Everything runs on the message thread except add / remove, which may happen on any thread. */

namespace st::shared
{

constexpr uint32_t kMagic = 0x53545231;   // 'STR1'
constexpr uint32_t kVersion = 1;
constexpr int kMaxInstances = 256, kMaxListeners = 32;

/** The lock inside the shared structures: recursive, and usable by every binary of the process. Part of the frozen
    layout: a pthread mutex on macOS / Linux, room for a CRITICAL_SECTION on Windows (windows.h stays out of here). */
#if defined (_WIN32)
struct SharedMutex { uint64_t storage[8]; };
#else
using SharedMutex = pthread_mutex_t;
#endif
void initSharedMutex (SharedMutex&);
void lockSharedMutex (SharedMutex&);
void unlockSharedMutex (SharedMutex&);

/** Mouse events forwarded to a remote view. */
enum MouseType : int { mouseMove = 0, mouseDown, mouseDrag, mouseUp, mouseExit, mouseDoubleClick, mouseWheel };
/** Modifier bits for MouseType events, and what kind of wheel event it is: a trackpad's, and one that comes after the fingers have
    left it. (Those two came later: an older plug-in doesn't send them, and doesn't look at them.) */
enum ModifierBits : uint32_t { modShift = 1, modCtrl = 2, modAlt = 4, modCmd = 8, modLeft = 16, modRight = 32, modSmooth = 64, modInertial = 128 };
/** What InstanceApi::mouse returns for a press or a drag on a control that wants the pointer held, hidden and brought back (st::HeldPointer).
    An older plug-in only looks whether it is 0. */
constexpr int kHoldPointer = 2;

/** Implemented by the binary that owns an instance. */
struct InstanceApi
{
    uint32_t size;
    /** Kind ("ST EQ"), host track name (may be empty), track colour (0 = none), instance number (per kind). */
    void (*getInfo) (void* ctx, char* kind, int kindSize, char* track, int trackSize, uint32_t* trackArgb, int* number);
    /** A compact module view of the instance for the multiview; 0 = the plug-in has none. */
    uint64_t (*createView) (void* ctx);
    void (*destroyView) (uint64_t view);
    /** Width the module wants at a given height. */
    int (*preferredWidth) (uint64_t view, int height);
    void (*setViewSize) (uint64_t view, int width, int height);
    /** Renders the view into premultiplied ARGB pixels (pixelW x pixelH = size * scale). 1 = rendered. */
    int (*render) (uint64_t view, uint32_t* pixels, int pixelW, int pixelH, int strideBytes, float scale);
    /** Forwards a mouse event (view coordinates). Returns 1 (or kHoldPointer) if consumed, 0 for a wheel the view didn't use. */
    int (*mouse) (uint64_t view, int type, float x, float y, uint32_t mods, float wheelX, float wheelY, int clicks);

    // Appended later, so an owner built before them doesn't have them: only through supportsCards (api).
    /** The instance's card in the multiview: short name ("EQ"), glyph (SVG path in an 18 x 18 box), words the search finds. */
    void (*getCard) (void* ctx, char* name, int nameSize, char* glyph, int glyphSize, char* words, int wordsSize);
    /** Bypass: set 1 / 0 turns it on / off, -1 only asks. Returns 1 = bypassed, 0 = working, -1 = the plug-in has none. */
    int (*bypass) (void* ctx, int set);
};

/** The owner's binary knows getCard and bypass. */
inline bool supportsCards (const InstanceApi* api) noexcept
{
    return api != nullptr && api->size >= sizeof (InstanceApi) && api->getCard != nullptr && api->bypass != nullptr;
}

struct Instance
{
    uint64_t uid;
    void* ctx;
    const InstanceApi* api;
};

/** event: 1 = added, 2 = removed, 3 = changed (track name / colour), 4 = multiview pins changed (see Pins).
    May be called on any thread. */
using ListenerFn = void (*) (void* userData, int event, uint64_t uid);

struct Registry
{
    uint32_t magic, version, size;
    SharedMutex lock;
    int count;
    Instance instances[kMaxInstances];
    int numListeners;
    ListenerFn listeners[kMaxListeners];
    void* listenerData[kMaxListeners];
    uint64_t nextUid;
};

/** The registry of this process (created by whichever ST binary asks first). */
Registry& getSharedRegistry();

//==============================================================================
/*  Multiview pins, shared by every ST plug-in binary (pin a track in any ST plug-in: it's pinned in all of them).
    A set of row keys (MultiView's: "t:<track name>" or "u:<uid>"), NUL-terminated UTF-8. Separate from Registry
    so the registry layout (and older binaries using it) stay as they are. Changes are announced through the
    registry's listeners with event kEventPinsChanged (older binaries treat it as a plain "changed"). */

constexpr uint32_t kPinsMagic = 0x53545031;   // 'STP1'
constexpr uint32_t kPinsVersion = 1;
constexpr int kMaxPins = 128, kPinKeySize = 256;
constexpr int kEventPinsChanged = 4;

struct Pins
{
    uint32_t magic, version, size;
    SharedMutex lock;
    int count;
    char keys[kMaxPins][kPinKeySize];
};

/** The pins of this process (created by whichever ST binary asks first). */
Pins& getSharedPins();

} // namespace st::shared
