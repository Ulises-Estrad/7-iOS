"""Keep transient RR7 SPURS tasks isolated while avoiding host setup per effect."""
from pathlib import Path


def replace(s, old, new):
    if s.count(old) != 1:
        raise ValueError(f"Unexpected SPU SDK source for {old[:60]}")
    return s.replace(old, new)


def context_kernel(s):
    # Keep the ordinary stack wrapper for callers with a persistent LS,
    # registered SPU thread, or raw mailbox. The task path loads its ELF
    # directly into a fresh context's built-in LS. Both use the same kernel.
    start = s.index('static inline int32_t spu_run_lifted_job_abi(')
    brace = s.index('\n{', start)
    end = s.index('\n}', brace) + 2
    signature, body = s[start:brace], s[brace:end]
    split = body.index('    { static int s_cl')
    wrapper = signature + body[:split] + '''    return seven_job_abi(&ctx,entry,local_store,args_ea,image_id,spurs_task_abi,r3_override,opts);
}'''
    kernel = signature.replace('spu_run_lifted_job_abi(', 'seven_job_abi(spu_context *ctx,')
    body = body[split:].replace('&ctx,', 'ctx,').replace('&ctx)', 'ctx)').replace('ctx.', 'ctx->')
    body = body.replace('ctx is a stack local', 'the context is job-local')
    assert 'spu_coh_unregister(ctx);' in body and 'spu_run_with_halt(entry, ctx)' in body
    assert body.count('if (local_store) memcpy(') == 2
    return s[:start] + kernel + '\n{\n    if (!entry) return -1;\n' + body + '\n\n' + wrapper + s[end:]


def prepare(directory):
    header = directory / 'spu_lifted_job.h'
    worker = directory / 'spu_workload.c'
    (directory / 'SevenWorkers.h').write_bytes(Path(__file__).with_name('SevenWorkers.h').read_bytes())
    (directory / 'SevenProgram.h').write_bytes(Path(__file__).with_name('SevenProgram.h').read_bytes())
    if 'int32_t seven_job_abi(' not in header.read_text():
        header.write_text(context_kernel(header.read_text()))
    s = worker.read_text()
    if '#include "SevenWorkers.h"' in s:
        return
    s = replace(s, 'static void spu_async_run(spu_async_job* j)', '''// RR7 frame effects are images 1..23. Image 24 is the gain task.
static int seven_short_task(const spu_async_job *j) {
    return j->taskset_ea && j->image_id>=1 && j->image_id<=24;
}
static void spu_async_run(spu_async_job* j, spu_context *scratch)''')
    s = replace(s, '    uint8_t* ls;\n    if (ts_slot) {',
                '    spu_context *owned=NULL;\n    uint8_t* ls;\n    if (ts_slot) {')
    s = replace(s, '''    } else {
        ls = (uint8_t*)calloc(1, SPU_LS_SIZE);
    }
    if (ls) {''', '''    } else {
        if (seven_short_task(j)) owned=scratch;
        if (owned) {
            spu_context_init(owned,0);
            ls=owned->ls_store;
        } else ls=(uint8_t*)calloc(1,SPU_LS_SIZE);
    }
    if (ls) {''')
    s = replace(s, 'int32_t rc = spu_run_lifted_job_abi(j->fn, ls, j->args_ea, j->image_id,',
                '''int32_t rc = owned ?
                seven_job_abi(owned,j->fn,NULL,j->args_ea,j->image_id,1,j->have_r3 ? j->r3 : 0,0) :
                spu_run_lifted_job_abi(j->fn, ls, j->args_ea, j->image_id,''')
    s = replace(s, '        if (!ts_slot) free(ls);',
                '        if (!owned && !ts_slot) free(ls);')
    s = replace(s, 'free(ls); free(j); return;', 'if (!owned && !ts_slot) free(ls); free(j); return;')
    s = replace(s, '''static void* spu_async_thread(void* p) {
    pthread_cleanup_push(seven_worker_exit, NULL);
    spu_async_run((spu_async_job*)p);
    pthread_cleanup_pop(1);
    return NULL;
}''', '''#include "SevenWorkers.h"
static void* spu_async_thread(void* p) {
    // Reuse only the allocation, never the context contents. Each task
    // runs spu_context_init, then loads its own program and arguments.
    spu_context *scratch=seven_short_task((spu_async_job*)p)
        ? (spu_context*)malloc(sizeof(spu_context)) : NULL;
    pthread_cleanup_push(free, scratch);
    while (p) {
        int reusable=seven_short_task((spu_async_job*)p);
        pthread_cleanup_push(seven_worker_exit, NULL);
        spu_async_run((spu_async_job*)p, scratch);
        pthread_cleanup_pop(1);
        if (!reusable) break;
        g_spu_trampoline_fn=NULL;
        g_spu_pch_n=0;
        p=seven_next_task(500000000L);
    }
    pthread_cleanup_pop(1);
    return NULL;
}''')
    s = replace(s, '    /* Same 256 MB reservation,', '''    if (seven_short_task(j)) {
        static atomic_uint arrivals, transfers;
        int sent=seven_handoff(j);
        if (sent) atomic_fetch_add_explicit(&transfers,1,memory_order_relaxed);
        unsigned n=atomic_fetch_add_explicit(&arrivals,1,memory_order_relaxed)+1;
        if (n==256 || !(n%4096)) {
            extern void SevenLog(const char*,...);
            SevenLog("SPU tasks=%u reused=%u",n,atomic_load_explicit(&transfers,memory_order_relaxed));
        }
        if (sent) return 1;
    }
    /* Same 256 MB reservation,''')
    # Non-Darwin entry point in the shared SDK.
    s = replace(s, 'spu_async_run((spu_async_job*)p);', 'spu_async_run((spu_async_job*)p, NULL);')
    # Only cache the small task images. Keep the source comparison exact
    # and never cache the task's arguments or writable local store.
    begin = s.index('static int spu_workload_start_async(spu_async_job* j)')
    s = s[:begin] + '#include "SevenProgram.h"\n' + replace(s[begin:],
        'uint64_t fp = spu_workload_fingerprint(image, image_size);', """
    static rr7_image_table programs;
    int hit=0;
    uint64_t fp = j->taskset_ea && image_size<=20*1024 ?
        rr7_cached_fingerprint(&programs,image,image_size,&hit) :
        spu_workload_fingerprint(image,image_size);""".strip())
    worker.write_text(s)
