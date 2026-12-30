/* Isolated opt-in diagnostic. Two BOP timestamps per existing render list.
 * No command submission, fence signal/wait, Present or guest-state operation. */
#include <errno.h>
#define RR7_GPU_CAP 128u
#define RR7_GPU_NONE UINT32_MAX
enum { RR7_G_BEGUN=1,RR7_G_ENDED,RR7_G_SUBMITTED,RR7_G_READ,RR7_G_ABANDONED };
typedef struct {
    u64 submission,begin,end,frame;
    u32 state,fi,barrier,draws,clears,invalid_close,valid;
} RR7GpuRecord;
typedef struct {
    int enabled,stopped,written,disabled;
    u32 cap,n,active,generation;
    volatile LONG owner,foreign;
    u64 start_ms,duration_ms,frequency,submitted,verified;
    u32 frequency_calls,heap_calls,buffer_calls,end_calls,resolve_calls,map_calls;
    u32 map_failures,unavailable,output_failures,resource_reason;
    ID3D12QueryHeap* heap;
    ID3D12Resource* readback;
    char output[1024],gate[1024];
    RR7GpuRecord record[RR7_GPU_CAP];
} RR7GpuTimestamp;
static RR7GpuTimestamp s_gpu_timestamp;
static u32 s_gpu_generation;
typedef struct { DWORD error;int eno; } RR7GpuHostState;
static RR7GpuHostState rr7_gpu_save(void)
{return(RR7GpuHostState){GetLastError(),errno};}
static void rr7_gpu_restore(RR7GpuHostState s)
{errno=s.eno;SetLastError(s.error);}
static int rr7_gpu_owner(void)
{
    const DWORD tid=GetCurrentThreadId();
    InterlockedCompareExchange(&s_gpu_timestamp.owner,(LONG)tid,0);
    if((DWORD)s_gpu_timestamp.owner==tid)return 1;
    InterlockedIncrement(&s_gpu_timestamp.foreign);return 0;
}
static u32 rr7_gpu_pending(void)
{
    u32 n=0;for(u32 i=0;i<s_gpu_timestamp.n;i++)
        if(s_gpu_timestamp.record[i].state==RR7_G_SUBMITTED)n++;
    return n;
}
static void rr7_gpu_release(void)
{
    if(s_gpu_timestamp.readback)s_gpu_timestamp.readback->lpVtbl->Release(s_gpu_timestamp.readback);
    if(s_gpu_timestamp.heap)s_gpu_timestamp.heap->lpVtbl->Release(s_gpu_timestamp.heap);
    s_gpu_timestamp.readback=NULL;s_gpu_timestamp.heap=NULL;
}
static void rr7_gpu_generation(void)
{
    /* A failed previous generation cannot donate unfinished query storage. */
    if(rr7_gpu_pending()) {s_gpu_timestamp.enabled=0;s_gpu_timestamp.disabled=1;return;}
    RR7GpuHostState save=rr7_gpu_save();rr7_gpu_release();
    memset(&s_gpu_timestamp,0,sizeof(s_gpu_timestamp));
    s_gpu_timestamp.generation=++s_gpu_generation;s_gpu_timestamp.active=RR7_GPU_NONE;
    const char*out=getenv("RR7_GPU_TIMESTAMP_OUT"),*gate=getenv("RR7_GPU_TIMESTAMP_GATE");
    if(out&&*out&&gate&&*gate&&strlen(out)<sizeof(s_gpu_timestamp.output)&&strlen(gate)<sizeof(s_gpu_timestamp.gate)) {
        memcpy(s_gpu_timestamp.output,out,strlen(out)+1);memcpy(s_gpu_timestamp.gate,gate,strlen(gate)+1);
        s_gpu_timestamp.cap=RR7_GPU_CAP;s_gpu_timestamp.duration_ms=5000;
        const char*c=getenv("RR7_GPU_TIMESTAMP_CAP"),*d=getenv("RR7_GPU_TIMESTAMP_MS");char*end=NULL;
        if(c) {unsigned long v=strtoul(c,&end,10);if(!*c||*end||v<1||v>RR7_GPU_CAP)goto invalid;s_gpu_timestamp.cap=(u32)v;}
        if(d) {unsigned long v=strtoul(d,&end,10);if(!*d||*end||v<1||v>60000)goto invalid;s_gpu_timestamp.duration_ms=v;}
        s_gpu_timestamp.enabled=1;
    }
invalid: rr7_gpu_restore(save);
}
static int rr7_gpu_resources(void)
{
    if(s_gpu_timestamp.heap&&s_gpu_timestamp.readback)return 1;
    s_gpu_timestamp.resource_reason=1;
    s_gpu_timestamp.frequency_calls++;
    if(FAILED(s_d3d.cmd_queue->lpVtbl->GetTimestampFrequency(s_d3d.cmd_queue,&s_gpu_timestamp.frequency)) || !s_gpu_timestamp.frequency)goto failed;
    D3D12_QUERY_HEAP_DESC q={0};q.Type=D3D12_QUERY_HEAP_TYPE_TIMESTAMP;q.Count=2*s_gpu_timestamp.cap;
    s_gpu_timestamp.resource_reason=2;
    s_gpu_timestamp.heap_calls++;
    if(FAILED(s_d3d.device->lpVtbl->CreateQueryHeap(s_d3d.device,&q,&IID_ID3D12QueryHeap,(void**)&s_gpu_timestamp.heap)))goto failed;
    D3D12_HEAP_PROPERTIES hp={0};hp.Type=D3D12_HEAP_TYPE_READBACK;
    s_gpu_timestamp.resource_reason=3;
    D3D12_RESOURCE_DESC rd={0};rd.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;rd.Width=16*s_gpu_timestamp.cap;
    rd.Height=1;rd.DepthOrArraySize=1;rd.MipLevels=1;rd.SampleDesc.Count=1;rd.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    s_gpu_timestamp.buffer_calls++;
    if(FAILED(s_d3d.device->lpVtbl->CreateCommittedResource(s_d3d.device,&hp,D3D12_HEAP_FLAG_NONE,&rd,D3D12_RESOURCE_STATE_COPY_DEST,NULL,
               &IID_ID3D12Resource,(void**)&s_gpu_timestamp.readback)))goto failed;
    s_gpu_timestamp.resource_reason=0;return 1;
failed: rr7_gpu_release();s_gpu_timestamp.disabled=1;s_gpu_timestamp.stopped=1;s_gpu_timestamp.unavailable++;return 0;
}
static u32 rr7_gpu_begin(int barrier)
{
    if(!s_gpu_timestamp.enabled)return RR7_GPU_NONE;
    RR7GpuHostState save=rr7_gpu_save();u32 ticket=RR7_GPU_NONE;
    if(!rr7_gpu_owner())goto done;
    if(s_gpu_timestamp.disabled)goto done;
    if(s_gpu_timestamp.active!=RR7_GPU_NONE) {
        RR7GpuRecord*r=&s_gpu_timestamp.record[s_gpu_timestamp.active];
        if(r->state==RR7_G_BEGUN||r->state==RR7_G_ENDED)r->state=RR7_G_ABANDONED;
        s_gpu_timestamp.active=RR7_GPU_NONE;
    }
    if(s_gpu_timestamp.stopped)goto done;
    if(!s_gpu_timestamp.start_ms) {
        if(GetFileAttributesA(s_gpu_timestamp.gate)==INVALID_FILE_ATTRIBUTES)goto done;
        s_gpu_timestamp.start_ms=GetTickCount64();
    }
    if(s_gpu_timestamp.n>=s_gpu_timestamp.cap || GetTickCount64()-s_gpu_timestamp.start_ms>=s_gpu_timestamp.duration_ms) {
        s_gpu_timestamp.stopped=1;goto done;
    }
    if(!rr7_gpu_resources())goto done;
    ticket=s_gpu_timestamp.n++;RR7GpuRecord*r=&s_gpu_timestamp.record[ticket];
    r->state=RR7_G_BEGUN;r->fi=s_d3d.frame_index;r->barrier=barrier!=0;r->frame=s_d3d.frame_count;r->draws=s_d3d.draw_count;
    for(u32 i=0;i<s_d3d.draw_count&&i<MAX_DRAWS;i++)r->clears+=s_d3d.draws[i].is_clear!=0;
    s_gpu_timestamp.active=ticket;s_gpu_timestamp.end_calls++;
    s_d3d.cmd_list->lpVtbl->EndQuery(s_d3d.cmd_list,s_gpu_timestamp.heap,D3D12_QUERY_TYPE_TIMESTAMP,2*ticket);
done: rr7_gpu_restore(save);return ticket;
}
static void rr7_gpu_end(u32 ticket)
{
    if(ticket==RR7_GPU_NONE||!s_gpu_timestamp.enabled)return;
    RR7GpuHostState save=rr7_gpu_save();
    if(rr7_gpu_owner()&&ticket<s_gpu_timestamp.n&&s_gpu_timestamp.record[ticket].state==RR7_G_BEGUN) {
        s_d3d.cmd_list->lpVtbl->EndQuery(s_d3d.cmd_list,s_gpu_timestamp.heap,D3D12_QUERY_TYPE_TIMESTAMP,2*ticket+1);
        s_gpu_timestamp.end_calls++;s_gpu_timestamp.resolve_calls++;
        s_d3d.cmd_list->lpVtbl->ResolveQueryData(s_d3d.cmd_list,s_gpu_timestamp.heap,D3D12_QUERY_TYPE_TIMESTAMP,2*ticket,2,s_gpu_timestamp.readback,16*ticket);
        s_gpu_timestamp.record[ticket].state=RR7_G_ENDED;
    }
    rr7_gpu_restore(save);
}
static void rr7_gpu_submitted(u32 ticket,HRESULT close_hr)
{
    if(ticket==RR7_GPU_NONE||!s_gpu_timestamp.enabled)return;
    RR7GpuHostState save=rr7_gpu_save();
    if(rr7_gpu_owner()&&ticket<s_gpu_timestamp.n&&s_gpu_timestamp.record[ticket].state==RR7_G_ENDED) {
        RR7GpuRecord*r=&s_gpu_timestamp.record[ticket];r->state=RR7_G_SUBMITTED;r->submission=++s_gpu_timestamp.submitted;
        r->invalid_close=FAILED(close_hr);s_gpu_timestamp.active=RR7_GPU_NONE;
        if(s_gpu_timestamp.n==s_gpu_timestamp.cap)s_gpu_timestamp.stopped=1;
    }
    rr7_gpu_restore(save);
}
static u64 rr7_gpu_prefix(void)
{
    if(!s_gpu_timestamp.enabled)return 0;
    RR7GpuHostState save=rr7_gpu_save();u64 prefix=rr7_gpu_owner()?s_gpu_timestamp.submitted:0;rr7_gpu_restore(save);return prefix;
}
static void rr7_gpu_verified(u64 prefix)
{
    if(!s_gpu_timestamp.enabled||!prefix)return;
    RR7GpuHostState save=rr7_gpu_save();
    if(!rr7_gpu_owner()||prefix<=s_gpu_timestamp.verified||prefix>s_gpu_timestamp.submitted)goto done;
    /* This hook is reached only after the existing queue completion succeeded.
     * Prefix captured before its real Signal covers these actual prior Executes. */
    const u64 old=s_gpu_timestamp.verified;s_gpu_timestamp.verified=prefix;
    void*map=NULL;D3D12_RANGE range={0,16*s_gpu_timestamp.n};s_gpu_timestamp.map_calls++;
    const HRESULT hr=s_gpu_timestamp.readback->lpVtbl->Map(s_gpu_timestamp.readback,0,&range,&map);
    for(u32 i=0;i<s_gpu_timestamp.n;i++) {
        RR7GpuRecord*r=&s_gpu_timestamp.record[i];
        if(r->state!=RR7_G_SUBMITTED||r->submission<=old||r->submission>prefix)continue;
        r->state=RR7_G_READ;
        if(SUCCEEDED(hr)&&map&&!r->invalid_close) {
            const u64*t=(const u64*)map+2*i;r->begin=t[0];r->end=t[1];r->valid=r->end>=r->begin;
        }
        if(!r->valid)s_gpu_timestamp.unavailable++;
    }
    if(SUCCEEDED(hr)&&map) {D3D12_RANGE none={0,0};s_gpu_timestamp.readback->lpVtbl->Unmap(s_gpu_timestamp.readback,0,&none);}
    else s_gpu_timestamp.map_failures++;
done: rr7_gpu_restore(save);
}
static void rr7_gpu_write(void)
{
    if(s_gpu_timestamp.written||!s_gpu_timestamp.output[0]||(!s_gpu_timestamp.start_ms&&!s_gpu_timestamp.disabled))return;
    s_gpu_timestamp.written=1;
    HANDLE h=CreateFileA(s_gpu_timestamp.output,GENERIC_WRITE,0,NULL,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);
    if(h==INVALID_HANDLE_VALUE){s_gpu_timestamp.output_failures++;return;}
    char data[65536];int used=snprintf(data,sizeof(data),"{\"schema\":1,\"coverage\":\"Existing render_frame command lists only; separately submitted copy/readback lists excluded. barrier=1 includes capacity and label submissions without distinguishing their cause; barrier=0 is normal render.\",\"frequency\":%llu,\"generation\":%u,\"owner\":%u,\"cap\":%u,\"recorded\":%u,\"submitted\":%llu,\"verified\":%llu,\"pending\":%u,\"disabled\":%u,\"foreign\":%ld,\"unavailable\":%u,\"map_failures\":%u,\"resource_reason\":%u,\"end_queries\":%u,\"resolves\":%u,\"map_calls\":%u,\"samples\":[",
        (unsigned long long)s_gpu_timestamp.frequency,s_gpu_timestamp.generation,(u32)s_gpu_timestamp.owner,s_gpu_timestamp.cap,s_gpu_timestamp.n,
        (unsigned long long)s_gpu_timestamp.submitted,(unsigned long long)s_gpu_timestamp.verified,rr7_gpu_pending(),s_gpu_timestamp.disabled,
        (long)s_gpu_timestamp.foreign,s_gpu_timestamp.unavailable,s_gpu_timestamp.map_failures,s_gpu_timestamp.resource_reason,
        s_gpu_timestamp.end_calls,s_gpu_timestamp.resolve_calls,s_gpu_timestamp.map_calls);
    for(u32 i=0;i<s_gpu_timestamp.n;i++) {
        RR7GpuRecord*r=&s_gpu_timestamp.record[i];char elapsed[48];
        if(r->valid)snprintf(elapsed,sizeof(elapsed),"%.9f",(r->end-r->begin)*1000.0/(double)s_gpu_timestamp.frequency);
        else memcpy(elapsed,"null",5);
        int n=snprintf(data+used,sizeof(data)-used,"%s{\"ticket\":%u,\"state\":%u,\"submission\":%llu,\"allocator\":%u,\"barrier\":%u,\"recording_frame\":%llu,\"draw_records\":%u,\"clear_records\":%u,\"begin\":%llu,\"end\":%llu,\"valid\":%u,\"ms\":%s}",i?",":"",i,r->state,
            (unsigned long long)r->submission,r->fi,r->barrier,(unsigned long long)r->frame,r->draws,r->clears,
            (unsigned long long)r->begin,(unsigned long long)r->end,r->valid,elapsed);
        if(n<0||n>=(int)sizeof(data)-used){s_gpu_timestamp.output_failures++;CloseHandle(h);return;}used+=n;
    }
    if(used+4>=(int)sizeof(data)){s_gpu_timestamp.output_failures++;CloseHandle(h);return;}
    memcpy(data+used,"]}\n",3);used+=3;DWORD written=0;
    if(!WriteFile(h,data,(DWORD)used,&written,NULL)||written!=(DWORD)used)s_gpu_timestamp.output_failures++;
    CloseHandle(h);
}
static void rr7_gpu_outer_end(void)
{
    if(!s_gpu_timestamp.enabled)return;
    RR7GpuHostState save=rr7_gpu_save();
    if(rr7_gpu_owner()&&s_gpu_timestamp.stopped&&!rr7_gpu_pending())rr7_gpu_write();
    rr7_gpu_restore(save);
}
static void rr7_gpu_shutdown(void)
{
    if(!s_gpu_timestamp.enabled)return;
    RR7GpuHostState save=rr7_gpu_save();
    /* Called after existing command-list teardown. No diagnostic wait added. */
    if(rr7_gpu_owner()) {
        if(s_gpu_timestamp.active!=RR7_GPU_NONE) {
            RR7GpuRecord*r=&s_gpu_timestamp.record[s_gpu_timestamp.active];
            if(r->state==RR7_G_BEGUN||r->state==RR7_G_ENDED)r->state=RR7_G_ABANDONED;
        }
        s_gpu_timestamp.stopped=1;rr7_gpu_write();if(!rr7_gpu_pending())rr7_gpu_release();
    }
    rr7_gpu_restore(save);
}
