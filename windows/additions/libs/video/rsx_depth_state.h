#ifndef RSX_DEPTH_STATE_H
#define RSX_DEPTH_STATE_H

#include <stdint.h>

/* The existing command decoder stores GL comparison enums, with compact
 * 0..7 values retained for its reset defaults. Capture the state per draw:
 * later UI state changes must not change an earlier mesh's pipeline. */
static inline int rsx_depth_key(int enabled, int write_enabled,
                                uint32_t function, uint32_t* result)
{
    uint32_t comparison;
    if (!result) return 0;
    if (!enabled) {
        *result = 0; /* Disabled depth testing cannot write depth on RSX. */
        return 1;
    }
    if (function >= 0x0200u && function <= 0x0207u)
        comparison = function - 0x0200u;
    else if (function <= 7u)
        comparison = function;
    else
        return 0;
    *result = 1u | (write_enabled ? 2u : 0u) | (comparison << 2);
    return 1;
}

/* Values directly match BOOL, D3D12_DEPTH_WRITE_MASK, and
 * D3D12_COMPARISON_FUNC. Keep this helper independent of D3D headers so the
 * original RSX enum mapping can be tested separately from the GPU fixture. */
typedef struct rsx_depth_desc {
    uint32_t enabled;
    uint32_t write_mask;
    uint32_t comparison;
} rsx_depth_desc;

static inline rsx_depth_desc rsx_depth_decode(uint32_t key)
{
    rsx_depth_desc result;
    result.enabled = key & 1u;
    result.write_mask = result.enabled && (key & 2u) ? 1u : 0u;
    result.comparison = result.enabled ? ((key >> 2) & 7u) + 1u : 8u;
    return result;
}

#endif
