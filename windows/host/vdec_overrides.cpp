/* RR7 MPEG2 cellVdec. Guest ABI derives from RPCS3 db7d845e... cellVdec.h/.cpp;
 * native decoder/parser/conversion use validated official FFmpeg n9.0.1 ABI.
 * Decoding runs on a host worker. Only actual decoded frames generate PICOUT.
 * Guest callbacks use OPD dispatch; metadata contains no native pointers. */
#include "ppu_recomp.h"
#include "ffmpeg9_runtime.h"
#include "ps3emu/guest_call.h"
#include "media_trace.h"
#include <array>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <thread>
#include <vector>
#include <algorithm>

extern "C" {
extern uint8_t* vm_base;
extern uint32_t ppu_vm_size;
void vm_write32(uint64_t,uint32_t);
void vm_write64(uint64_t,uint64_t);
void ps3_hle_register_ctx(uint32_t,const char*,void(*)(ppu_context*));
}
namespace rr7_vdec {
rr7_media_diagnostics::Trace trace("vdec");
template<unsigned Key,uint32_t Nid,void(*Function)(ppu_context*)>void traced_api(ppu_context* c){
 const bool logged=trace.admit<Key>();
 if(logged)trace.line("API enter nid=%08x lr=%08x r3..r8=%llx/%llx/%llx/%llx/%llx/%llx",Nid,uint32_t(c->lr),(unsigned long long)c->gpr[3],(unsigned long long)c->gpr[4],(unsigned long long)c->gpr[5],(unsigned long long)c->gpr[6],(unsigned long long)c->gpr[7],(unsigned long long)c->gpr[8]);
 Function(c);
 if(logged)trace.line("API return nid=%08x r3=%016llx",Nid,(unsigned long long)c->gpr[3]);
}
enum : uint32_t {OK=0,ARG=0x80610101u,SEQ=0x80610102u,BUSY=0x80610103u,
    EMPTY=0x80610104u,AU=0x80610105u,PIC=0x80610106u,FATAL=0x80610180u};
constexpr uint64_t invalid=UINT64_MAX;
constexpr uint32_t required_memory[]={0x2a610b,0x47110b,0xb8f90b,0xeb990b}; // RR7 SDK1.02
constexpr uint32_t slot_size=512,slot_count=64,out_limit=16;
bool valid(uint32_t a,uint64_t size){return vm_base&&a&&uint64_t(a)+size<=UINT64_C(0x100000000)&&(!ppu_vm_size||uint64_t(a)+size<=ppu_vm_size);}
uint32_t be32(uint32_t a){const auto* p=vm_base+a;return uint32_t(p[0])<<24|uint32_t(p[1])<<16|uint32_t(p[2])<<8|p[3];}
uint64_t be64(uint32_t a){return uint64_t(be32(a))<<32|be32(a+4);}
void be16(uint32_t a,uint16_t v){vm_base[a]=uint8_t(v>>8);vm_base[a+1]=uint8_t(v);}
void ret(ppu_context* c,uint32_t r){c->gpr[3]=uint64_t(int64_t(int32_t(r)));}
// This reads the completed guest output only for the bounded opt-in trace.
uint32_t diagnostic_crc32(const uint8_t* bytes,uint64_t size){
    static const auto table=[](){std::array<uint32_t,256> values{};
        for(uint32_t i=0;i<256;++i){uint32_t value=i;for(unsigned bit=0;bit<8;++bit)value=(value>>1)^((value&1)?0xedb88320u:0);values[i]=value;}return values;}();
    uint32_t crc=UINT32_MAX;for(uint64_t i=0;i<size;++i)crc=table[(crc^bytes[i])&255]^(crc>>8);return crc^UINT32_MAX;
}
struct Header {
    uint16_t width=0,height=0,temporal=0,vbv=0,display_w=0,display_h=0;
    uint8_t aspect=0,rate=0,progressive=0,low_delay=0,video_format=5;
    uint8_t colour=0,primaries=2,transfer=2,matrix=2,picture_type=0,picture_structure=3;
    uint8_t top_first=0,repeat_first=0,progressive_frame=0,closed=0,broken=0;
    uint32_t timecode=0,flags=0;
};
struct Bits {
    const uint8_t* p;size_t bytes;size_t bit=0;bool okay=true;
    uint32_t get(unsigned n){if(bit+n>bytes*8){okay=false;return 0;}uint32_t v=0;while(n--){v=(v<<1)|((p[bit/8]>>(7-bit%8))&1);++bit;}return v;}
};
void parse_headers(Header& sequence,const uint8_t* bytes,size_t size) {
    sequence.flags=0;
    for(size_t i=0;i+4<size;++i) {
        if(bytes[i]||bytes[i+1]||bytes[i+2]!=1)continue;
        uint8_t id=bytes[i+3];Bits b{bytes+i+4,size-i-4};
        if(id==0xb3){sequence.width=b.get(12);sequence.height=b.get(12);sequence.aspect=b.get(4);sequence.rate=b.get(4);sequence.flags|=1;}
        else if(id==0xb7)sequence.flags|=0x10;
        else if(id==0xb8){sequence.timecode=b.get(25);sequence.closed=b.get(1);sequence.broken=b.get(1);sequence.flags|=0x20;}
        else if(id==0){sequence.temporal=b.get(10);sequence.picture_type=b.get(3);sequence.vbv=b.get(16);sequence.flags|=0x100;}
        else if(id==0xb5){
            unsigned ext=b.get(4);
            if(ext==1){b.get(8);sequence.progressive=b.get(1);b.get(2);b.get(2);b.get(2);b.get(12);b.get(1);b.get(8);sequence.low_delay=b.get(1);sequence.flags|=2;}
            else if(ext==2){sequence.video_format=b.get(3);sequence.colour=b.get(1);if(sequence.colour){sequence.primaries=b.get(8);sequence.transfer=b.get(8);sequence.matrix=b.get(8);}sequence.display_w=b.get(14);b.get(1);sequence.display_h=b.get(14);sequence.flags|=4;}
            else if(ext==8){b.get(16);b.get(2);sequence.picture_structure=b.get(2);sequence.top_first=b.get(1);b.get(1);b.get(1);b.get(1);b.get(1);b.get(1);sequence.repeat_first=b.get(1);b.get(1);sequence.progressive_frame=b.get(1);sequence.flags|=0x200;}
        }
    }
}
struct Tag {Header header;uint64_t userdata=0,pts=invalid,dts=invalid;uint32_t mode=0;};
struct Boundary {int64_t begin,end;uint64_t userdata;uint32_t mode;};
struct Picture {
    AVFrame* frame=nullptr;Tag tag;uint64_t pts=invalid,dts=invalid;bool described=false;int slot=-1;
    ~Picture(){if(frame)rr7_ffmpeg::api().av_frame_free(&frame);}
};
enum class State {dormant,ready,ending,failed,closed};
struct Command {enum Type{start,decode,end}type;uint64_t generation=0;uint32_t mode=0;uint64_t pts=invalid,dts=invalid,userdata=0;std::vector<uint8_t> bytes;size_t size=0;};
struct Decoder : std::enable_shared_from_this<Decoder> {
    uint32_t handle=0,profile=0,resource=0,resource_size=0,callback=0,callback_arg=0;
    std::mutex mutex;std::condition_variable changed;std::thread worker;State state=State::dormant;
    bool stopping=false;uint32_t outstanding=0;uint64_t generation=0;
    std::deque<Command> commands;std::deque<std::shared_ptr<Picture>> output;
    std::array<bool,slot_count> slots{};
    AVCodecContext* context=nullptr;AVCodecParserContext* parser=nullptr;AVPacket* packet=nullptr;
    Header sequence;std::deque<Boundary> boundaries;int64_t stream_position=0;uint64_t next_pts=invalid,next_dts=invalid;
    ~Decoder(){auto& f=rr7_ffmpeg::api();if(packet)f.av_packet_free(&packet);if(parser)f.av_parser_close(parser);if(context)f.avcodec_free_context(&context);}
    void message(uint32_t kind,uint32_t data=OK){
        const bool logged=kind==0?trace.admit<40>():kind==1?trace.admit<41>():kind==2?trace.admit<42>():trace.admit<43>();
        if(logged)trace.line("callback enter kind=%u opd=%08x handle=%08x status=%08x arg=%08x",kind,callback,handle,data,callback_arg);
        ps3_invoke_guest(callback,handle,kind,uint64_t(int64_t(int32_t(data))),callback_arg,0,0,0,0);
        if(logged)trace.line("callback return kind=%u handle=%08x",kind,handle);
    }
    bool initialize(){
        auto& f=rr7_ffmpeg::api();if(!f.ready){fprintf(stderr,"[RR7-vdec] %s\n",f.error);return false;}
        const AVCodec* codec=f.avcodec_find_decoder(AV_CODEC_ID_MPEG2VIDEO);if(!codec)return false;
        context=f.avcodec_alloc_context3(codec);parser=f.av_parser_init(AV_CODEC_ID_MPEG2VIDEO);packet=f.av_packet_alloc();
        if(!context||!parser||!packet)return false;
        context->pkt_timebase={1,90000};context->flags|=AV_CODEC_FLAG_COPY_OPAQUE;
        int e=f.avcodec_open2(context,codec,nullptr);if(e<0){rr7_ffmpeg::log_error("open MPEG2",e);return false;}return true;
    }
    bool receive(std::vector<std::shared_ptr<Picture>>& pictures){
        auto& f=rr7_ffmpeg::api();
        while(true){
            AVFrame* frame=f.av_frame_alloc();if(!frame)return false;
            int e=f.avcodec_receive_frame(context,frame);
            if(e==AVERROR(EAGAIN)||e==AVERROR_EOF){f.av_frame_free(&frame);return true;}
            if(e<0){rr7_ffmpeg::log_error("MPEG2 receive",e);f.av_frame_free(&frame);return false;}
            auto pic=std::make_shared<Picture>();pic->frame=frame;
            if(frame->opaque_ref&&frame->opaque_ref->size>=sizeof(Tag))memcpy(&pic->tag,frame->opaque_ref->data,sizeof(Tag));
            else {fprintf(stderr,"[RR7-vdec] decoder did not preserve required AU metadata\n");return false;}
            if(frame->width<=0||frame->height<=0||frame->width>1920||frame->height>1152)return false;
            if(frame->pts!=AV_NOPTS_VALUE)next_pts=uint64_t(frame->pts);
            if(frame->pkt_dts!=AV_NOPTS_VALUE)next_dts=uint64_t(frame->pkt_dts);
            pic->pts=next_pts;pic->dts=next_dts;
            // Advance missing timestamps only from the real bitstream's frequency.
            if(context->framerate.num>0&&context->framerate.den>0){
                uint64_t step=UINT64_C(90000)*context->framerate.den*(2+frame->repeat_pict)/(2*context->framerate.num);
                if(next_pts!=invalid)next_pts+=step;if(next_dts!=invalid)next_dts+=step;
            }
            pictures.push_back(std::move(pic));
        }
    }
    bool send(const uint8_t* bytes,int size,std::vector<std::shared_ptr<Picture>>& pictures){
        if(!size)return true;auto& f=rr7_ffmpeg::api();f.av_packet_unref(packet);
        if(f.av_new_packet(packet,size)<0)return false;memcpy(packet->data,bytes,size);
        packet->pts=parser->pts;packet->dts=parser->dts;
        Tag tag;parse_headers(sequence,bytes,size);tag.header=sequence;
        auto it=std::find_if(boundaries.begin(),boundaries.end(),[&](const Boundary& b){return parser->frame_offset>=b.begin&&parser->frame_offset<b.end;});
        if(it!=boundaries.end()){tag.userdata=it->userdata;tag.mode=it->mode;}
        if(packet->pts!=AV_NOPTS_VALUE)tag.pts=uint64_t(packet->pts);
        if(packet->dts!=AV_NOPTS_VALUE)tag.dts=uint64_t(packet->dts);
        packet->opaque_ref=f.av_buffer_alloc(sizeof(Tag));if(!packet->opaque_ref)return false;
        memcpy(packet->opaque_ref->data,&tag,sizeof(Tag));context->skip_frame=tag.mode==1?AVDISCARD_NONREF:AVDISCARD_DEFAULT;
        int e=f.avcodec_send_packet(context,packet);if(e==AVERROR(EAGAIN)){if(!receive(pictures))return false;e=f.avcodec_send_packet(context,packet);}
        if(e<0){rr7_ffmpeg::log_error("MPEG2 send",e);return false;}return receive(pictures);
    }
    bool process(Command& cmd,std::vector<std::shared_ptr<Picture>>& pictures){
        auto& f=rr7_ffmpeg::api();
        if(cmd.type==Command::start){
            f.avcodec_flush_buffers(context);f.av_parser_close(parser);parser=f.av_parser_init(AV_CODEC_ID_MPEG2VIDEO);
            sequence={};boundaries.clear();stream_position=0;next_pts=next_dts=invalid;return parser!=nullptr;
        }
        if(cmd.type==Command::decode){
            boundaries.push_back({stream_position,stream_position+int64_t(cmd.size),cmd.userdata,cmd.mode});
            if(next_pts==invalid&&cmd.pts!=invalid)next_pts=cmd.pts;if(next_dts==invalid&&cmd.dts!=invalid)next_dts=cmd.dts;
            size_t pos=0;bool first=true;
            while(pos<cmd.size){
                uint8_t* result=nullptr;int size=0;
                int consumed=f.av_parser_parse2(parser,context,&result,&size,cmd.bytes.data()+pos,int(cmd.size-pos),first&&cmd.pts!=invalid?int64_t(cmd.pts):AV_NOPTS_VALUE,first&&cmd.dts!=invalid?int64_t(cmd.dts):AV_NOPTS_VALUE,stream_position+pos);
                if(consumed<0||(!consumed&&!size))return false;
                first=false;pos+=consumed;if(!send(result,size,pictures))return false;
                while(boundaries.size()>2&&boundaries[1].end<parser->frame_offset)boundaries.pop_front();
            }
            stream_position+=cmd.size;return true;
        }
        uint8_t* bytes=nullptr;int size=0;
        f.av_parser_parse2(parser,context,&bytes,&size,nullptr,0,AV_NOPTS_VALUE,AV_NOPTS_VALUE,stream_position);
        if(!send(bytes,size,pictures))return false;
        int e=f.avcodec_send_packet(context,nullptr);
        if(e==AVERROR(EAGAIN)){if(!receive(pictures))return false;e=f.avcodec_send_packet(context,nullptr);}
        return (e>=0||e==AVERROR_EOF)&&receive(pictures);
    }
    void run(){
        while(true){
            Command cmd;
            {std::unique_lock lock(mutex);changed.wait(lock,[&]{return stopping||!commands.empty();});if(stopping)return;cmd=std::move(commands.front());commands.pop_front();}
            bool current;
            {std::lock_guard lock(mutex);current=cmd.generation==generation;}
            std::vector<std::shared_ptr<Picture>> pictures;
            bool okay=!current||process(cmd,pictures);
            if(cmd.type==Command::decode){
                {std::lock_guard lock(mutex);if(outstanding)--outstanding;}
                changed.notify_all();message(0,okay?OK:AU);
            }
            if(!okay){
                bool failed_current=false;
                {std::lock_guard lock(mutex);if(cmd.generation==generation){state=State::failed;failed_current=true;}}
                if(failed_current)message(3,FATAL);continue;
            }
            for(auto& pic:pictures){
                bool pushed=false;
                {std::unique_lock lock(mutex);changed.wait(lock,[&]{return stopping||cmd.generation!=generation||output.size()<out_limit;});
                    if(stopping)return;if(cmd.generation==generation){output.push_back(pic);pushed=true;
                        if(trace.admit<48>())trace.line("picture publish handle=%08x dimensions=%dx%d type=%d queued=%zu pts=%016llx dts=%016llx userdata=%016llx",handle,pic->frame->width,pic->frame->height,int(pic->frame->pict_type),output.size(),(unsigned long long)pic->pts,(unsigned long long)pic->dts,(unsigned long long)pic->tag.userdata);}}
                if(pushed)message(1);
            }
            if(current&&cmd.type==Command::end){
                bool finished=false;
                {std::lock_guard lock(mutex);if(cmd.generation==generation){state=State::dormant;finished=true;}}
                if(finished)message(2);
            }
        }
    }
};
std::mutex registry_mutex;std::map<uint32_t,std::shared_ptr<Decoder>> decoders;uint32_t next_handle=0x76300000;
std::shared_ptr<Decoder> find(uint32_t h){std::lock_guard lock(registry_mutex);auto it=decoders.find(h);return it==decoders.end()?nullptr:it->second;}
void query(ppu_context* c){
    uint32_t type=uint32_t(c->gpr[3]),out=uint32_t(c->gpr[4]);
    if(!valid(type,8)||!valid(out,16)||be32(type)!=0||be32(type+4)>3){ret(c,ARG);return;}
    auto& f=rr7_ffmpeg::api();if(!f.ready){ret(c,FATAL);return;}
    memset(vm_base+out,0,16);vm_write32(out,required_memory[be32(type+4)]);vm_base[out+4]=4;
    vm_write32(out+8,0x04890000);vm_write32(out+12,0x01030000);ret(c,OK);
}
void open(ppu_context* c){
    uint32_t type=uint32_t(c->gpr[3]),res=uint32_t(c->gpr[4]),cb=uint32_t(c->gpr[5]),out=uint32_t(c->gpr[6]);
    if(!valid(type,8)||!valid(res,24)||!valid(cb,8)||!valid(out,4)||be32(type)!=0||be32(type+4)>3||!be32(cb)||!g_ps3_guest_caller){ret(c,ARG);return;}
    uint32_t profile=be32(type+4),memory=be32(res),size=be32(res+4);
    if(!valid(memory,size)||size<required_memory[profile]||be32(res+8)>=3072||be32(res+12)<4096||be32(res+16)>=256){ret(c,ARG);return;}
    auto d=std::make_shared<Decoder>();d->profile=profile;d->resource=memory;d->resource_size=size;d->callback=be32(cb);d->callback_arg=be32(cb+4);
    if(!d->initialize()){ret(c,FATAL);return;}
    {std::lock_guard lock(registry_mutex);d->handle=next_handle++;decoders.emplace(d->handle,d);}
    d->worker=std::thread([d]{d->run();});vm_write32(out,d->handle);
    fprintf(stderr,"[RR7-vdec] Open MPEG2 profile=%u resource=0x%08X/%u callback=0x%08X handle=0x%08X\n",profile,memory,size,d->callback,d->handle);ret(c,OK);
}
void start(ppu_context* c){
    auto d=find(uint32_t(c->gpr[3]));if(!d){ret(c,ARG);return;}
    {std::lock_guard lock(d->mutex);if(d->state!=State::dormant&&d->state!=State::ready){ret(c,SEQ);return;}
        ++d->generation;d->output.clear();d->slots.fill(false);d->state=State::ready;Command cmd{};cmd.type=Command::start;cmd.generation=d->generation;d->commands.push_back(std::move(cmd));}
    d->changed.notify_all();ret(c,OK);
}
void decode(ppu_context* c){
    auto d=find(uint32_t(c->gpr[3]));uint32_t mode=uint32_t(c->gpr[4]),info=uint32_t(c->gpr[5]);
    if(!d||mode>1||!valid(info,40)){ret(c,ARG);return;}
    uint32_t bytes=be32(info),size=be32(info+4);if(!size||size>INT32_MAX||!valid(bytes,size)){ret(c,ARG);return;}
    Command cmd{};cmd.type=Command::decode;cmd.mode=mode;cmd.pts=be64(info+8);cmd.dts=be64(info+16);cmd.userdata=be64(info+24);cmd.size=size;
    if(trace.admit<49>())trace.line("AU offered handle=%08x info=%08x data=%08x bytes=%u mode=%u pts=%016llx dts=%016llx userdata=%016llx",d->handle,info,bytes,size,mode,(unsigned long long)cmd.pts,(unsigned long long)cmd.dts,(unsigned long long)cmd.userdata);
    {std::lock_guard lock(d->mutex);if(d->state!=State::ready){ret(c,SEQ);return;}if(d->outstanding>=4){ret(c,BUSY);return;}
        cmd.bytes.resize(size+AV_INPUT_BUFFER_PADDING_SIZE);memcpy(cmd.bytes.data(),vm_base+bytes,size);cmd.generation=d->generation;++d->outstanding;d->commands.push_back(std::move(cmd));}
    d->changed.notify_all();ret(c,OK);
}
void end(ppu_context* c){
    auto d=find(uint32_t(c->gpr[3]));if(!d){ret(c,ARG);return;}
    {std::lock_guard lock(d->mutex);if(d->state!=State::ready){ret(c,SEQ);return;}d->state=State::ending;Command cmd{};cmd.type=Command::end;cmd.generation=d->generation;d->commands.push_back(std::move(cmd));}
    d->changed.notify_all();ret(c,OK);
}
void write_item(const Decoder& d,const Picture& p,uint32_t a){
    memset(vm_base+a,0,slot_size);const AVFrame* frame=p.frame;const Header& h=p.tag.header;
    vm_write32(a,0);vm_write32(a+4,0);uint32_t pixels=frame->width*frame->height;vm_write32(a+8,(pixels+2*((frame->width+1)/2)*((frame->height+1)/2)+127)&~127u);
    vm_base[a+12]=1;vm_write64(a+16,p.pts);vm_write64(a+24,invalid);vm_write64(a+32,p.dts);vm_write64(a+40,invalid);
    vm_write64(a+48,p.tag.userdata);vm_write64(a+56,0);vm_write32(a+64,0);vm_write32(a+68,p.tag.mode?1:0);vm_write32(a+72,a+80);
    uint32_t b=a+80;be16(b,frame->width);be16(b+2,frame->height);vm_base[b+4]=h.aspect;vm_base[b+5]=h.rate;vm_base[b+6]=h.progressive;vm_base[b+7]=h.low_delay;
    vm_base[b+8]=h.video_format;vm_base[b+9]=h.colour;vm_base[b+10]=h.primaries;vm_base[b+11]=h.transfer;vm_base[b+12]=h.matrix;
    be16(b+14,h.temporal);vm_base[b+18]=uint8_t(frame->pict_type);vm_base[b+20]=h.picture_structure;vm_base[b+21]=3;vm_base[b+22]=h.top_first;vm_base[b+23]=h.repeat_first;vm_base[b+24]=h.progressive_frame;
    vm_write32(b+28,h.timecode);vm_base[b+32]=h.closed;vm_base[b+33]=h.broken;be16(b+34,h.vbv);be16(b+38,h.display_w);be16(b+40,h.display_h);vm_write32(b+68,h.flags);
}
void item(ppu_context* c){
    auto d=find(uint32_t(c->gpr[3]));uint32_t out=uint32_t(c->gpr[4]);if(!d||!valid(out,4)){ret(c,ARG);return;}
    std::lock_guard lock(d->mutex);if(d->state==State::failed||d->state==State::closed){ret(c,SEQ);return;}
    auto it=std::find_if(d->output.begin(),d->output.end(),[](const auto& p){return !p->described;});if(it==d->output.end()){ret(c,EMPTY);return;}
    auto free=std::find(d->slots.begin(),d->slots.end(),false);if(free==d->slots.end()){ret(c,BUSY);return;}
    auto& p=**it;p.slot=int(free-d->slots.begin());*free=true;p.described=true;uint32_t a=d->resource+p.slot*slot_size;write_item(*d,p,a);vm_write32(out,a);ret(c,OK);
}
void picture(ppu_context* c){
    auto d=find(uint32_t(c->gpr[3]));uint32_t format=uint32_t(c->gpr[4]),out=uint32_t(c->gpr[5]);
    if(!d||!valid(format,12)){ret(c,ARG);return;}uint32_t kind=be32(format),matrix=be32(format+4);uint8_t alpha=vm_base[format+8];
    if(kind>3||(kind<=1&&matrix>1)){ret(c,ARG);return;}
    std::unique_lock lock(d->mutex);if(d->state==State::failed||d->state==State::closed){ret(c,SEQ);return;}if(d->output.empty()){ret(c,EMPTY);return;}
    auto p=d->output.front();auto* frame=p->frame;int w=frame->width,h=frame->height;
    uint64_t size=kind<=1?uint64_t(w)*h*4:kind==2?uint64_t(w)*h*2:uint64_t(w)*h+2*((w+1)/2)*((h+1)/2);
    if(out&&!valid(out,size)){ret(c,ARG);return;}
    if(out){
        auto& f=rr7_ffmpeg::api();AVPixelFormat pf=kind==0?AV_PIX_FMT_ARGB:kind==1?AV_PIX_FMT_RGBA:kind==2?AV_PIX_FMT_UYVY422:AV_PIX_FMT_YUV420P;
        auto* sws=f.sws_getContext(w,h,AVPixelFormat(frame->format),w,h,pf,SWS_POINT,nullptr,nullptr,nullptr);if(!sws){ret(c,PIC);return;}
        if(kind<=1){const int* coeff=f.sws_getCoefficients(matrix==1?SWS_CS_ITU709:SWS_CS_ITU601);if(f.sws_setColorspaceDetails(sws,coeff,frame->color_range==AVCOL_RANGE_JPEG,coeff,1,0,1<<16,1<<16)<0){f.sws_freeContext(sws);ret(c,PIC);return;}}
        uint8_t* buffers[4]={vm_base+out,nullptr,nullptr,nullptr};int strides[4]={kind<=1?w*4:kind==2?w*2:w,0,0,0};
        if(kind==3){buffers[1]=buffers[0]+w*h;buffers[2]=buffers[1]+((w+1)/2)*((h+1)/2);strides[1]=strides[2]=(w+1)/2;}
        int converted=f.sws_scale(sws,frame->data,frame->linesize,0,h,buffers,strides);f.sws_freeContext(sws);if(converted!=h){ret(c,PIC);return;}
        if(kind<=1){for(uint64_t i=0;i<uint64_t(w)*h;++i)vm_base[out+i*4+(kind==0?0:3)]=alpha;}
    }
    if(trace.admit<50>()){
        int64_t rgb_nonzero=-1;
        if(out&&kind<=1){rgb_nonzero=0;const unsigned rgb=kind==0?1:0;
            for(uint64_t i=0;i<uint64_t(w)*h;++i){const auto* pixel=vm_base+out+i*4+rgb;if(pixel[0]||pixel[1]||pixel[2])++rgb_nonzero;}}
        trace.line("picture output handle=%08x kind=%u matrix=%u alpha=%u dimensions=%dx%d data=%08x bytes=%llu crc32=%08x rgb_nonzero=%lld",d->handle,kind,matrix,unsigned(alpha),w,h,out,(unsigned long long)(out?size:0),out?diagnostic_crc32(vm_base+out,size):0,(long long)rgb_nonzero);
    }
    d->output.pop_front();if(p->slot>=0)d->slots[p->slot]=false;lock.unlock();d->changed.notify_all();ret(c,OK);
}
void close(ppu_context* c){
    uint32_t handle=uint32_t(c->gpr[3]);std::shared_ptr<Decoder> d;
    {std::lock_guard lock(registry_mutex);auto it=decoders.find(handle);if(it==decoders.end()){ret(c,ARG);return;}d=it->second;decoders.erase(it);}
    {std::lock_guard lock(d->mutex);d->stopping=true;d->state=State::closed;}d->changed.notify_all();
    if(d->worker.joinable()){if(d->worker.get_id()==std::this_thread::get_id())d->worker.detach();else d->worker.join();}ret(c,OK);
}
}
extern "C" void rr7_register_vdec_overrides(void){
    using namespace rr7_vdec;
    const struct{uint32_t nid;const char* name;void(*fn)(ppu_context*);} list[]={
        {0xff6f6ebe,"cellVdecQueryAttr",traced_api<0,0xff6f6ebe,query>},{0xb6bbcd5d,"cellVdecOpen",traced_api<1,0xb6bbcd5d,open>},{0xc757c2aa,"cellVdecStartSeq",traced_api<2,0xc757c2aa,start>},
        {0x2bf4ddd2,"cellVdecDecodeAu",traced_api<3,0x2bf4ddd2,decode>},{0x17c702b9,"cellVdecGetPicItem",traced_api<4,0x17c702b9,item>},{0x807c861a,"cellVdecGetPicture",traced_api<5,0x807c861a,picture>},
        {0x16698e83,"cellVdecClose",traced_api<6,0x16698e83,close>},{0x824433f0,"cellVdecEndSeq",traced_api<7,0x824433f0,end>}};
    for(const auto& e:list)ps3_hle_register_ctx(e.nid,e.name,e.fn);
}
