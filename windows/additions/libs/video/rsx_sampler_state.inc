/* RSX fragment sampler state: primary register layout from pinned RPCS3
 * db7d845e RSXTexture.cpp. Immutable banks fit D3D12's 2048-sampler heap cap.
 * One heap per physical command allocator. Neither heap descriptors nor bank
 * identities are reused until its actual submission fence permits reuse. */
#define VP_SAMPLER_BANKS (2048u / FRAGMENT_TEXTURE_UNITS)
typedef struct { u32 address, control0, filter, border; } VPSamplerWords;
typedef struct { VPSamplerWords unit[FRAGMENT_TEXTURE_UNITS]; } VPSamplerBank;
static ID3D12DescriptorHeap* s_sampler_heaps[FRAME_COUNT];
static VPSamplerBank s_sampler_banks[FRAME_COUNT][VP_SAMPLER_BANKS];
static u32 s_sampler_count[FRAME_COUNT], s_sampler_inc;
static u64 s_sampler_submitted_fence[FRAME_COUNT];
static int s_barrier_failed;
static int d3d12_sync(void* ud);

static int vp_sampler_address(u32 wrap, D3D12_TEXTURE_ADDRESS_MODE* result)
{
    switch(wrap) {
    case 1: *result=D3D12_TEXTURE_ADDRESS_MODE_WRAP; return 1;
    case 2: *result=D3D12_TEXTURE_ADDRESS_MODE_MIRROR; return 1;
    case 3: *result=D3D12_TEXTURE_ADDRESS_MODE_CLAMP; return 1;
    case 4: *result=D3D12_TEXTURE_ADDRESS_MODE_BORDER; return 1;
    case 6: *result=D3D12_TEXTURE_ADDRESS_MODE_MIRROR_ONCE; return 1;
    default: return 0; /* Legacy GL clamp and mirror-border need shader support. */
    }
}
static int vp_sampler_descriptor(const VPSamplerWords* raw, D3D12_SAMPLER_DESC* desc)
{
    memset(desc,0,sizeof(*desc));
    desc->AddressU=desc->AddressV=desc->AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    desc->Filter=D3D12_FILTER_MIN_MAG_MIP_POINT;
    desc->ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER;
    desc->MaxAnisotropy=1;
    if (!(raw->control0 & 0x80000000u)) return 1; /* Disabled unit: valid inert descriptor. */
    if (!vp_sampler_address(raw->address&15,&desc->AddressU) ||
        !vp_sampler_address((raw->address>>8)&15,&desc->AddressV) ||
        !vp_sampler_address((raw->address>>16)&15,&desc->AddressW)) return 0;
    const u32 min=(raw->filter>>16)&7,mag=(raw->filter>>24)&7;
    if (min<1 || min>6 || mag<1 || mag>2) return 0; /* Convolution is not ordinary filtering. */
    const int min_linear=min==2 || min==4 || min==6;
    const int mip_linear=min==5 || min==6;
    desc->Filter=(D3D12_FILTER)((min_linear?0x10:0)|(mag==2?4:0)|(mip_linear?1:0));
    int bias=(int)(raw->filter&0x1fff);if(bias&0x1000)bias-=0x2000;
    desc->MipLODBias=(float)bias/256.0f;
    if(min>=3) {
        desc->MinLOD=(float)((raw->control0>>19)&0xfff)/256.0f;
        desc->MaxLOD=(float)((raw->control0>>7)&0xfff)/256.0f;
        if(desc->MinLOD>desc->MaxLOD)return 0;
    } /* NEAREST/LINEAR without mipmaps sample base level only. */
    static const u32 anisotropy[8]={1,2,4,6,8,10,12,16};
    desc->MaxAnisotropy=anisotropy[(raw->control0>>4)&7];
    if(desc->MaxAnisotropy>1 && min_linear && mag==2 && min>=3)
        desc->Filter=D3D12_FILTER_ANISOTROPIC;
    desc->BorderColor[0]=(float)((raw->border>>16)&255)/255.0f;
    desc->BorderColor[1]=(float)((raw->border>>8)&255)/255.0f;
    desc->BorderColor[2]=(float)(raw->border&255)/255.0f;
    desc->BorderColor[3]=(float)((raw->border>>24)&255)/255.0f;
    return 1;
}
static VPSamplerBank vp_sampler_key(const rsx_state* state)
{
    VPSamplerBank bank;memset(&bank,0,sizeof(bank));
    if(state)for(u32 u=0;u<FRAGMENT_TEXTURE_UNITS;u++) {
        const rsx_texture_state* t=&state->textures[u];
        bank.unit[u]=(VPSamplerWords){t->address,t->control0,t->filter,t->border_color};
    }
    return bank;
}
static int vp_sampler_find(u32 fi,const VPSamplerBank* bank)
{
    if(fi>=FRAME_COUNT || s_sampler_count[fi]>VP_SAMPLER_BANKS)return -1;
    for(u32 b=0;b<s_sampler_count[fi];b++)
        if(!memcmp(bank,&s_sampler_banks[fi][b],sizeof(*bank)))return (int)b;
    return -1;
}
static void vp_sampler_retire(u32 fi)
{ if(fi<FRAME_COUNT){s_sampler_count[fi]=0;s_sampler_submitted_fence[fi]=0;} }
static int vp_sampler_submitted(u32 fi,int normal)
{
    if(!normal)return 1; /* Submit-only path verifies its own post-Execute fence. */
    if(fi>=FRAME_COUNT || !s_d3d.cmd_queue || !s_d3d.fence)return 0;
    /* The normal pre-Execute wait has already signaled the previous value.
     * A fresh signal strictly after Execute owns this physical sampler heap. */
    const u64 value=++s_d3d.fence_values[fi];
    if(!value || value==UINT64_MAX || FAILED(s_d3d.cmd_queue->lpVtbl->Signal(
            s_d3d.cmd_queue,s_d3d.fence,value))) {
        s_sampler_submitted_fence[fi]=UINT64_MAX;s_barrier_failed=1;
        fprintf(stderr,"[D3D12] sampler heap post-Execute signal failed; label withheld\n");return 0;
    }
    s_sampler_submitted_fence[fi]=value;return 1;
}
static int vp_sampler_heap_ready(u32 fi)
{
    if(fi>=FRAME_COUNT || !s_sampler_heaps[fi] || s_barrier_failed)return 0;
    const u64 value=s_sampler_submitted_fence[fi];
    if(value) {
        const u64 done=s_d3d.fence->lpVtbl->GetCompletedValue(s_d3d.fence);
        /* The legacy normal move can report a timeout and continue. A new
         * descriptor write needs actual completion, regardless of that path. */
        if(done==UINT64_MAX || (done<value && !d3d12_verified_queue_completion())) {
            s_barrier_failed=1;fprintf(stderr,"[D3D12] sampler heap normal submission is not completed; label withheld\n");return 0;
        }
        s_sampler_submitted_fence[fi]=0;
    }
    return 1;
}
static int vp_sampler_init(void)
{
    memset(s_sampler_count,0,sizeof(s_sampler_count));
    memset(s_sampler_submitted_fence,0,sizeof(s_sampler_submitted_fence));
    s_sampler_inc=s_d3d.device->lpVtbl->GetDescriptorHandleIncrementSize(s_d3d.device,D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
    D3D12_DESCRIPTOR_HEAP_DESC hd={0};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
    hd.NumDescriptors=VP_SAMPLER_BANKS*FRAGMENT_TEXTURE_UNITS;hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    for(u32 fi=0;fi<FRAME_COUNT;fi++)
        if(FAILED(s_d3d.device->lpVtbl->CreateDescriptorHeap(s_d3d.device,&hd,&IID_ID3D12DescriptorHeap,(void**)&s_sampler_heaps[fi]))) {
            vp_sampler_shutdown();return 0;
        }
    return 1;
}
static void vp_sampler_shutdown(void)
{
    for(u32 fi=0;fi<FRAME_COUNT;fi++) {
        if(s_sampler_heaps[fi])s_sampler_heaps[fi]->lpVtbl->Release(s_sampler_heaps[fi]);
        s_sampler_heaps[fi]=NULL;s_sampler_count[fi]=0;s_sampler_submitted_fence[fi]=0;
    }
}
static int vp_sampler_reserve(const rsx_state* state)
{
    const VPSamplerBank bank=vp_sampler_key(state);const u32 fi=s_d3d.frame_index;
    if(!vp_sampler_heap_ready(fi))return 0;
    D3D12_SAMPLER_DESC desc;
    for(u32 u=0;u<FRAGMENT_TEXTURE_UNITS;u++)if(!vp_sampler_descriptor(&bank.unit[u],&desc)) {
        s_barrier_failed=1;fprintf(stderr,"[D3D12] unsupported RSX sampler unit=%u address=%08X filter=%08X control0=%08X; label withheld\n",
            u,bank.unit[u].address,bank.unit[u].filter,bank.unit[u].control0);return 0;
    }
    if(vp_sampler_find(fi,&bank)>=0)return 1;
    if(s_sampler_count[fi]>=VP_SAMPLER_BANKS) {
        /* No descriptor overwrite, Present, guest label/GET or synthetic flip.
         * The same incoming draw is retried after real completion of prior ops. */
        if(!s_d3d.draw_count || d3d12_sync(NULL)<0 || s_sampler_count[fi]>=VP_SAMPLER_BANKS) {
            s_barrier_failed=1;fprintf(stderr,"[D3D12] sampler capacity submission failed; label withheld\n");return 0;
        }
    }
    return 1;
}
static u32 vp_sampler_snapshot(const rsx_state* state)
{
    const VPSamplerBank bank=vp_sampler_key(state);const u32 fi=s_d3d.frame_index;
    if(!vp_sampler_heap_ready(fi))return UINT32_MAX;
    int found=vp_sampler_find(fi,&bank);if(found>=0)return (u32)found;
    if(fi>=FRAME_COUNT || s_sampler_count[fi]>=VP_SAMPLER_BANKS || !s_sampler_heaps[fi]) {
        s_barrier_failed=1;return UINT32_MAX;
    }
    const u32 b=s_sampler_count[fi];D3D12_CPU_DESCRIPTOR_HANDLE handle;
    s_sampler_heaps[fi]->lpVtbl->GetCPUDescriptorHandleForHeapStart(s_sampler_heaps[fi],&handle);
    handle.ptr+=(SIZE_T)b*FRAGMENT_TEXTURE_UNITS*s_sampler_inc;
    for(u32 u=0;u<FRAGMENT_TEXTURE_UNITS;u++) {
        D3D12_SAMPLER_DESC desc;
        if(!vp_sampler_descriptor(&bank.unit[u],&desc)) {s_barrier_failed=1;return UINT32_MAX;}
        s_d3d.device->lpVtbl->CreateSampler(s_d3d.device,&desc,handle);handle.ptr+=s_sampler_inc;
    }
    s_sampler_banks[fi][b]=bank;s_sampler_count[fi]++;return b;
}
static int vp_sampler_matches(const D3D12DrawRecord* dr,const rsx_state* state)
{
    const VPSamplerBank bank=vp_sampler_key(state);const u32 fi=s_d3d.frame_index;
    return fi<FRAME_COUNT && dr->sampler_bank<s_sampler_count[fi] &&
        !memcmp(&bank,&s_sampler_banks[fi][dr->sampler_bank],sizeof(bank));
}
static int vp_sampler_bind(const D3D12DrawRecord* dr,u32 fi)
{
    if(fi>=FRAME_COUNT || dr->sampler_bank>=s_sampler_count[fi] || !s_sampler_heaps[fi]) {
        s_barrier_failed=1;fprintf(stderr,"[D3D12] invalid queued sampler identity; label withheld\n");return 0;
    }
    D3D12_GPU_DESCRIPTOR_HANDLE handle;
    s_sampler_heaps[fi]->lpVtbl->GetGPUDescriptorHandleForHeapStart(s_sampler_heaps[fi],&handle);
    handle.ptr+=(u64)dr->sampler_bank*FRAGMENT_TEXTURE_UNITS*s_sampler_inc;
    s_d3d.cmd_list->lpVtbl->SetGraphicsRootDescriptorTable(s_d3d.cmd_list,3,handle);return 1;
}
