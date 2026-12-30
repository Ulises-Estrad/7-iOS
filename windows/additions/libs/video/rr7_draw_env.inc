/* RR7 launch-time renderer flags. Opt-in: RR7_RSX_ENV_CACHE=1.
 * The port does not mutate these host environment settings after startup.
 * Baseline keeps the original getenv expressions; the candidate caches only
 * their Boolean decisions. Guest constants, textures and shader bytes stay live. */
#ifndef RR7_DRAW_ENV_INC
#define RR7_DRAW_ENV_INC
#include <stdatomic.h>
#include <errno.h>
enum { RR7_ENV_NO_ALPHATEST, RR7_ENV_FIXPROJ, RR7_ENV_CONSTBUF_ZERO, RR7_ENV_FLAGS };
static int rr7_env_configured, rr7_env_flags[RR7_ENV_FLAGS];
static _Atomic int rr7_env_override=-1, rr7_env_measure;
static _Atomic unsigned long long rr7_env_entries[2][RR7_ENV_FLAGS];
#ifndef RR7_ENV_GETENV
#define RR7_ENV_GETENV getenv
#endif
static int rr7_env_original(unsigned kind)
{
    switch(kind) {
    case RR7_ENV_NO_ALPHATEST: return RR7_ENV_GETENV("NO_ALPHATEST") != NULL;
    case RR7_ENV_FIXPROJ: return RR7_ENV_GETENV("VP_FIXPROJ") != NULL;
    case RR7_ENV_CONSTBUF_ZERO:
        return RR7_ENV_GETENV("FP_CONSTBUF") && RR7_ENV_GETENV("FP_CONSTBUF")[0]=='0';
    default: return 0;
    }
}
#ifndef RR7_ENV_MANUAL_INIT
__attribute__((constructor))
#endif
static void rr7_env_init(void)
{
    const DWORD error=GetLastError();const int saved_errno=errno;
    const char* mode=RR7_ENV_GETENV("RR7_RSX_ENV_CACHE");
    rr7_env_configured=mode && mode[0]=='1' && !mode[1];
    for(unsigned i=0;i<RR7_ENV_FLAGS;i++)rr7_env_flags[i]=rr7_env_original(i);
    errno=saved_errno;SetLastError(error);
}
static inline int rr7_draw_env_flag(unsigned kind)
{
    int selected=atomic_load_explicit(&rr7_env_override,memory_order_acquire);
    if(selected<0)selected=rr7_env_configured;
    if(atomic_load_explicit(&rr7_env_measure,memory_order_relaxed))
        atomic_fetch_add_explicit(&rr7_env_entries[selected!=0][kind],1,memory_order_relaxed);
    return selected ? rr7_env_flags[kind] : rr7_env_original(kind);
}
#endif
