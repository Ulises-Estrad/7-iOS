/* Registered Win32 game-window keyboard: one atomic held/pending latch.
 * Only the owning window thread produces transitions. Pad API claims are
 * serialized separately; Info/poll only observe held state. */
#ifdef _WIN32
#define PAD_KB_HELD_MASK 0xFFFFull
#define PAD_KB_PENDING_MASK (0xFFFFull << 16)
#define PAD_KB_REGISTERED (1ull << 32)
#define PAD_KB_FOCUSED (1ull << 33)
#define PAD_KB_ELIGIBLE (1ull << 34)
#define PAD_KB_GEN_SHIFT 35
#define PAD_KB_GEN_MAX ((1ull << 29) - 1)
static DECLSPEC_ALIGN(8) volatile LONG64 s_keyboard_word;
static PVOID volatile s_keyboard_hwnd;
static volatile LONG s_keyboard_owner;
static u16 s_keyboard_physical[768]; /* scan+extended, then zero-scan per-VK identities */
static u64 s_keyboard_physical_generation = ~(u64)0;
static INIT_ONCE s_keyboard_config_once = INIT_ONCE_STATIC_INIT;
static int s_keyboard_disabled;
static int s_keyboard_legacy_overlay;
static BOOL CALLBACK pad_keyboard_config(PINIT_ONCE once, PVOID parameter, PVOID* context)
{
    (void)once; (void)parameter; (void)context;
    s_keyboard_disabled = getenv("PAD_NO_KEYBOARD") != NULL;
    /* Existing host-cache diagnostic overlays retain their original sampled
     * keyboard/report behavior instead of using a transient event report. */
    s_keyboard_legacy_overlay = getenv("YDKJ_INJECT_PAD") != NULL ||
        getenv("PAD_STICK") != NULL || getenv("PAD_SWEEP") != NULL;
    return TRUE;
}
static int pad_keyboard_off(void)
{
    InitOnceExecuteOnce(&s_keyboard_config_once, pad_keyboard_config, NULL, NULL);
    return s_keyboard_disabled;
}
static int pad_keyboard_legacy_host_overlay(void)
{
    InitOnceExecuteOnce(&s_keyboard_config_once, pad_keyboard_config, NULL, NULL);
    return s_keyboard_legacy_overlay;
}
static u64 pad_keyboard_load(void)
{ return (u64)InterlockedCompareExchange64(&s_keyboard_word, 0, 0); }
static u64 pad_keyboard_new_generation(u64 old, u64 flags)
{
    u64 generation = old >> PAD_KB_GEN_SHIFT;
    /* Exhaustion is truthful neutral/ineligible, never a wrapped old epoch. */
    if (generation == PAD_KB_GEN_MAX)
        return (old & ~(PAD_KB_HELD_MASK | PAD_KB_PENDING_MASK |
                        PAD_KB_FOCUSED | PAD_KB_ELIGIBLE));
    return ((generation + 1) << PAD_KB_GEN_SHIFT) | flags;
}
static void pad_keyboard_flags(u64 clear_flags, u64 set_flags, int force_reset)
{
    u64 old = pad_keyboard_load();
    for (;;) {
        u64 flags = (old & (PAD_KB_REGISTERED | PAD_KB_FOCUSED | PAD_KB_ELIGIBLE));
        u64 next_flags = (flags & ~clear_flags) | set_flags;
        if (!force_reset && flags == next_flags) return;
        u64 next = pad_keyboard_new_generation(old, next_flags);
        u64 actual = (u64)InterlockedCompareExchange64(&s_keyboard_word, (LONG64)next, (LONG64)old);
        if (actual == old) return;
        old = actual;
    }
}
static int pad_keyboard_registered(void)
{ return (pad_keyboard_load() & PAD_KB_REGISTERED) != 0; }
static void pad_keyboard_eligible(int eligible)
{
    eligible = eligible && !pad_keyboard_off() && !pad_keyboard_legacy_host_overlay();
    pad_keyboard_flags(PAD_KB_ELIGIBLE, eligible ? PAD_KB_ELIGIBLE : 0, 0);
}
static void pad_keyboard_lifecycle_reset(void)
{ pad_keyboard_flags(PAD_KB_ELIGIBLE, 0, 1); }
void ps3_pad_keyboard_attach(u64 window, int focused)
{
    if (!window) return;
    InterlockedExchange(&s_keyboard_owner, (LONG)GetCurrentThreadId());
    InterlockedExchangePointer(&s_keyboard_hwnd, (PVOID)(uintptr_t)window);
    pad_keyboard_flags(PAD_KB_REGISTERED | PAD_KB_FOCUSED,
        PAD_KB_REGISTERED | (focused ? PAD_KB_FOCUSED : 0), 1);
}
void ps3_pad_keyboard_detach(u64 window)
{
    if ((u64)(uintptr_t)InterlockedCompareExchangePointer(&s_keyboard_hwnd, NULL, NULL) != window) return;
    pad_keyboard_flags(PAD_KB_REGISTERED | PAD_KB_FOCUSED, 0, 1);
    InterlockedCompareExchangePointer(&s_keyboard_hwnd, NULL, (PVOID)(uintptr_t)window);
}
void ps3_pad_keyboard_focus(u64 window, int focused)
{
    if ((u64)(uintptr_t)InterlockedCompareExchangePointer(&s_keyboard_hwnd, NULL, NULL) != window) return;
    pad_keyboard_flags(PAD_KB_FOCUSED, focused ? PAD_KB_FOCUSED : 0, 0);
}
static u16 pad_keyboard_button(u32 key)
{
    switch (key) {
    case VK_UP: return CELL_PAD_CTRL_UP; case VK_DOWN: return CELL_PAD_CTRL_DOWN;
    case VK_LEFT: return CELL_PAD_CTRL_LEFT; case VK_RIGHT: return CELL_PAD_CTRL_RIGHT;
    case 'Z': return CELL_PAD_CTRL_CROSS; case 'X': return CELL_PAD_CTRL_CIRCLE;
    case 'A': return CELL_PAD_CTRL_SQUARE; case 'S': return CELL_PAD_CTRL_TRIANGLE;
    case 'Q': return CELL_PAD_CTRL_L1; case 'W': return CELL_PAD_CTRL_R1;
    case '1': return CELL_PAD_CTRL_L2; case '2': return CELL_PAD_CTRL_R2;
    case VK_RETURN: return CELL_PAD_CTRL_START; case VK_TAB: return CELL_PAD_CTRL_SELECT;
    default: return 0;
    }
}
void ps3_pad_keyboard_event(u64 window, u32 message, u32 key, u64 lparam)
{
    if (message != WM_KEYDOWN && message != WM_KEYUP) return;
    if ((DWORD)InterlockedCompareExchange(&s_keyboard_owner, 0, 0) != GetCurrentThreadId()) return;
    if ((u64)(uintptr_t)InterlockedCompareExchangePointer(&s_keyboard_hwnd, NULL, NULL) != window) return;
    if (message == WM_KEYDOWN && (lparam & (1ull << 30))) return; /* autorepeat */
    u16 button = pad_keyboard_button(key);
    unsigned scan = (unsigned)((lparam >> 16) & 0xFFu);
    /* WM messages with no scan identity still carry a virtual key. Keep those
     * identities separate from real scan/extended pairs, including slot zero. */
    if (!scan && key > 255u) return;
    unsigned slot = scan ? scan | (unsigned)(((lparam >> 24) & 1u) << 8) : 512u + key;
    u64 old = pad_keyboard_load();
    for (;;) {
        if ((old & (PAD_KB_REGISTERED | PAD_KB_FOCUSED | PAD_KB_ELIGIBLE)) !=
                   (PAD_KB_REGISTERED | PAD_KB_FOCUSED | PAD_KB_ELIGIBLE)) return;
        u64 generation = old >> PAD_KB_GEN_SHIFT;
        if (generation != s_keyboard_physical_generation) {
            memset(s_keyboard_physical, 0, sizeof(s_keyboard_physical));
            s_keyboard_physical_generation = generation;
        }
        if (message == WM_KEYDOWN) {
            if (!button || s_keyboard_physical[slot]) return;
            s_keyboard_physical[slot] = button;
        } else {
            if (!s_keyboard_physical[slot]) return;
            s_keyboard_physical[slot] = 0;
        }
        u16 held = 0;
        for (unsigned i = 0; i < 768; ++i) held |= s_keyboard_physical[i];
        u16 newly_down = (u16)(held & ~(u16)old);
        u64 next = (old & ~PAD_KB_HELD_MASK) | held | ((u64)newly_down << 16);
        u64 actual = (u64)InterlockedCompareExchange64(&s_keyboard_word, (LONG64)next, (LONG64)old);
        if (actual == old) return;
        /* Same-generation consumer only clears pending; do not apply event twice.
         * A reset requires clearing private identities before retrying this event. */
        if ((actual >> PAD_KB_GEN_SHIFT) == generation) {
            old = actual;
            for (;;) {
                next = (old & ~PAD_KB_HELD_MASK) | held | ((u64)(held & ~(u16)old) << 16);
                actual = (u64)InterlockedCompareExchange64(&s_keyboard_word, (LONG64)next, (LONG64)old);
                if (actual == old) return;
                if ((actual >> PAD_KB_GEN_SHIFT) != generation) break;
                old = actual;
            }
        }
        old = actual;
    }
}
static u16 pad_keyboard_mask(int claim)
{
    u64 old = pad_keyboard_load();
    HWND window = (HWND)InterlockedCompareExchangePointer(&s_keyboard_hwnd, NULL, NULL);
    if (window && GetForegroundWindow() != window) {
        /* This observation may predate a newly focused generation. Clear only
         * the exact sampled word; a stale background check cannot erase it. */
        u64 flags = old & (PAD_KB_REGISTERED | PAD_KB_ELIGIBLE);
        u64 next = pad_keyboard_new_generation(old, flags);
        InterlockedCompareExchange64(&s_keyboard_word, (LONG64)next, (LONG64)old);
        return 0;
    }
    for (;;) {
        if ((old & (PAD_KB_REGISTERED | PAD_KB_FOCUSED | PAD_KB_ELIGIBLE)) !=
                   (PAD_KB_REGISTERED | PAD_KB_FOCUSED | PAD_KB_ELIGIBLE)) return 0;
        u16 mask = (u16)old;
        if (!claim) return mask;
        mask |= (u16)(old >> 16);
        u64 next = old & ~PAD_KB_PENDING_MASK;
        u64 actual = (u64)InterlockedCompareExchange64(&s_keyboard_word, (LONG64)next, (LONG64)old);
        if (actual == old) return mask;
        old = actual;
    }
}
static void pad_keyboard_fill(PadHostState* hs, u16 mask)
{
    pad_reset_host_state(hs);
    hs->connected = 1; hs->buttons = mask;
    hs->analog_lx = (u8)((mask & CELL_PAD_CTRL_LEFT) ? 0 : (mask & CELL_PAD_CTRL_RIGHT) ? 255 : 128);
    hs->analog_ly = (u8)((mask & CELL_PAD_CTRL_UP) ? 0 : (mask & CELL_PAD_CTRL_DOWN) ? 255 : 128);
    hs->trigger_l2 = (u8)((mask & CELL_PAD_CTRL_L2) ? 255 : 0);
    hs->trigger_r2 = (u8)((mask & CELL_PAD_CTRL_R2) ? 255 : 0);
}
#else
void ps3_pad_keyboard_attach(u64 window, int focused) { (void)window; (void)focused; }
void ps3_pad_keyboard_detach(u64 window) { (void)window; }
void ps3_pad_keyboard_focus(u64 window, int focused) { (void)window; (void)focused; }
void ps3_pad_keyboard_event(u64 window, u32 message, u32 key, u64 lparam)
{ (void)window; (void)message; (void)key; (void)lparam; }
#endif
