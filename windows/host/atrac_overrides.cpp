/* Native RR7 cellAtrac RIFF/ATRAC3+ decoder. ABI: pinned RPCS3 cellAtrac.
 * RIFF fact/smpl coordinates: PPSSPP AtracTrack and vgmstream RIFF.
 * Guest streaming buffers are never read beyond bytes supplied by SetData,
 * AddStreamData, or the explicitly configured second buffer. Consumed encoded
 * bytes are retained in a native replay cache to reproduce loop overlap state.
 * Decode failures return ILLEGAL_DATA, never a successful silent substitute.
 */
#include "ppu_recomp.h"
#include "ffmpeg9_runtime.h"
#include "AtracSource.h"
#include <array>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
extern "C" { extern uint8_t* vm_base; void ps3_hle_register_ctx(uint32_t,const char*,void(*)(ppu_context*)); }
namespace {
constexpr uint32_t fail=0x80610301,over=0x80610311,format=0x80610312,small=0x80610313,rate_error=0x80610314,data_error=0x80610315;
constexpr uint32_t no_decoder=0x80610321,unset=0x80610322,created=0x80610323,done=0x80610331,no_data=0x80610332,unaligned=0x80610333,need_second=0x80610334;
constexpr uint32_t onmem=0x80610341,too_big=0x80610342,no_second=0x80610351,no_loop=0x80610361,ppu_priority=0x80610381,spu_priority=0x80610382;
constexpr uint32_t work_bytes=0x10000,frame_samples=2048,max_file=0x10000000;
bool range(uint64_t ea,uint64_t n) { return vm_base && ea && ea<UINT64_C(0x100000000) && n<=UINT64_C(0x100000000)-ea; }
uint32_t arg(ppu_context* c,unsigned n) {return uint32_t(c->gpr[n]);}
void result(ppu_context* c,uint32_t r){c->gpr[3]=uint64_t(int64_t(int32_t(r)));}
uint16_t le16(const uint8_t* p){return uint16_t(p[0]|unsigned(p[1])<<8);}
uint32_t le32(const uint8_t* p){return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;}
struct Track {
 uint32_t file_size{},data_off{},data_bytes{},channels{},rate{},block{};
 uint64_t first{},end{},loop_start{},loop_end{};bool has_loop=false;
};
uint32_t parse(const uint8_t* p,uint32_t read,Track& t) {
 if(read<12)return small;
 if(std::memcmp(p,"RIFF",4)||std::memcmp(p+8,"WAVE",4))return format;
 uint64_t sz=uint64_t(le32(p+4))+8;if(sz<12||sz>max_file)return data_error;t.file_size=uint32_t(sz);
 uint32_t audible=0,base_skip=0,loop_skip=0,ls=0,le=0;bool fmt=false,fact=false,loop=false;
 for(uint64_t at=12;at+8<=t.file_size;){
  if(at+8>read)return small;const uint8_t* h=p+at;uint32_t n=le32(h+4);uint64_t next=at+8+uint64_t(n)+(n&1);
  if(next>t.file_size)return data_error;
  if(!std::memcmp(h,"data",4)){t.data_off=uint32_t(at+8);t.data_bytes=n;break;}
  if(next>read)return small;const uint8_t* b=h+8;
  if(!std::memcmp(h,"fmt ",4)){
   const uint8_t guid[16]={0xbf,0xaa,0x23,0xe9,0x58,0xcb,0x71,0x44,0xa1,0x19,0xff,0xfa,1,0xe4,0xce,0x62};
   if(fmt||n<40||le16(b)!=0xfffe||le16(b+16)<22||std::memcmp(b+24,guid,16))return format;
   t.channels=le16(b+2);t.rate=le32(b+4);t.block=le16(b+12);fmt=true;
  }else if(!std::memcmp(h,"fact",4)){
   if(fact||n<8)return data_error;audible=le32(b);base_skip=le32(b+4);loop_skip=n>=12?le32(b+8):base_skip;fact=true;
  }else if(!std::memcmp(h,"smpl",4)){
   if(n<36)return data_error;uint32_t count=le32(b+28);if(count>(n-36)/24)return data_error;
   if(count){if(loop)return data_error;ls=le32(b+44);le=le32(b+48);loop=true;}
  }at=next;
 }
 if(!fmt||!fact||!t.data_off||!t.block||t.block>0x2000||t.data_bytes%t.block||!audible||!t.channels||t.channels>8)return data_error;
 // RR7 uses stereo SND0 and six-channel BGM. Do not accept a channel layout
 // whose SDK output order has not been established by the original consumer.
 if(t.channels!=1&&t.channels!=2&&t.channels!=6)return format;
 if(t.rate!=44100&&t.rate!=48000)return rate_error;
 // 12-byte PS3 fact stores base+184 in word2. Native raw codec delay is
 // another184: base+368, identical to PPSSPP's ATRAC3+ skip constant.
 t.first=uint64_t(base_skip)+0x170;t.end=t.first+audible;
 if(t.end>uint64_t(t.data_bytes/t.block)*frame_samples)return data_error;
 if(loop){if(le<ls||ls<loop_skip)return data_error;t.loop_start=t.first+uint64_t(ls-loop_skip);t.loop_end=t.first+uint64_t(le-loop_skip)+1;
  if(t.loop_start>=t.loop_end||t.loop_end>t.end)return data_error;t.has_loop=true;}
 return 0;
}
struct State {
 Track t;uint32_t handle{},buffer{},capacity{},read_pos{},write_pos{},queued{},writable{},second_ea{},second_size{},second_off{},internal{};
 uint64_t pos{};int32_t loops=0;int64_t next_frame=0,pcm_frame=-1;bool full=false,needs_second=false,fault=false;
 std::mutex mutex;AtracSource bytes;uint32_t valid_prefix{};
 AVCodecContext* codec=nullptr;AVPacket* packet=nullptr;AVFrame* frame=nullptr;
 std::array<float, 6 * frame_samples> pcm{};
 ~State(){auto& f=rr7_ffmpeg::api();if(codec)f.avcodec_free_context(&codec);if(packet)f.av_packet_free(&packet);if(frame)f.av_frame_free(&frame);}
 bool looping()const{return t.has_loop&&loops!=0;}
 uint64_t limit()const{return looping()?t.loop_end:t.end;}
 uint32_t frame_off(uint64_t k)const{return t.data_off+uint32_t(k)*t.block;}
 int32_t remaining()const{
  if(full)return -1;if(valid_prefix>=t.data_off+t.data_bytes)return t.has_loop?-3:-2;
  const uint64_t off=frame_off(pos/frame_samples);return off>=valid_prefix?0:int32_t((valid_prefix-off)/t.block);
 }
 void update_writable(){
  if(full||read_pos>=t.file_size){writable=0;return;}
  if(capacity>=t.file_size){write_pos=read_pos;writable=t.file_size-read_pos;return;}
  const uint32_t free=capacity-queued;writable=std::min({free,capacity-write_pos,t.file_size-read_pos});
 }
 void retire(uint64_t frame_end){
  if(full||capacity>=t.file_size)return;
  const uint32_t before=read_pos-queued,until=std::min<uint64_t>(frame_off(frame_end),read_pos);
  if(until>before)queued-=until-before;
 }
 bool copy_frame(uint32_t at, uint8_t* packet_data) {
  if(uint64_t(at)+t.block<=valid_prefix)return bytes.copy(at,packet_data,t.block);
  if(!second_ea || at<second_off || uint64_t(at-second_off)+t.block>second_size)return false;
  std::memcpy(packet_data,vm_base+second_ea+(at-second_off),t.block);
  return true;
 }
 int reset_codec(){
  auto& f=rr7_ffmpeg::api();if(codec)f.avcodec_free_context(&codec);
  const AVCodec* decoder=f.avcodec_find_decoder(AV_CODEC_ID_ATRAC3P);if(!decoder)return AVERROR_DECODER_NOT_FOUND;
  codec=f.avcodec_alloc_context3(decoder);if(!codec)return AVERROR(ENOMEM);
  codec->sample_rate=int(t.rate);codec->block_align=int(t.block);codec->ch_layout.nb_channels=int(t.channels);
  int rc=f.avcodec_open2(codec,decoder,nullptr);if(rc<0)f.avcodec_free_context(&codec);return rc;
 }
 uint32_t decode_frame(uint64_t k){
  if(pcm_frame==int64_t(k))return 0;auto& f=rr7_ffmpeg::api();
  if(next_frame>int64_t(k)){
   // ATRAC3+ has no FFmpeg flush callback: reopen to reset all history.
   // Two actual preceding frames restore overlap/tone/IPQF state. This
   // bounded preroll is compared byte-for-byte with a fresh full-prefix
   // decode in the native loop probe, avoiding a long stall on music loops.
   int rc=reset_codec();if(rc<0){internal=uint32_t(rc);fault=true;return fail;}
   next_frame=k>2?int64_t(k)-2:0;pcm_frame=-1;
  }
  while(next_frame<=int64_t(k)){
   const uint32_t at=frame_off(uint64_t(next_frame));
   f.av_packet_unref(packet);int rc=f.av_new_packet(packet,int(t.block));if(rc<0){internal=uint32_t(rc);return fail;}
   if(!copy_frame(at,packet->data))return no_data;
   rc=f.avcodec_send_packet(codec,packet);
   if(rc>=0){f.av_frame_unref(frame);rc=f.avcodec_receive_frame(codec,frame);}
   if(rc<0||frame->nb_samples!=int(frame_samples)||frame->format!=AV_SAMPLE_FMT_FLTP||frame->ch_layout.nb_channels!=int(t.channels)){
    internal=uint32_t(rc<0?rc:AVERROR_INVALIDDATA);fault=true;rr7_ffmpeg::log_error("cellAtrac native frame",int32_t(internal));return data_error;
   }
   for(unsigned c=0;c<t.channels;++c)std::memcpy(pcm.data()+c*frame_samples,frame->extended_data[c],frame_samples*sizeof(float));
   ++next_frame;retire(uint64_t(next_frame));
   if(!t.has_loop)bytes.retire(frame_off(uint64_t(next_frame)));
  }pcm_frame=int64_t(k);return 0;
 }
};
std::mutex registry_mutex;std::map<uint32_t,std::shared_ptr<State>> states;
std::shared_ptr<State> state(uint32_t ea){std::lock_guard<std::mutex> l(registry_mutex);auto i=states.find(ea);return i==states.end()?nullptr:i->second;}
void set_data(ppu_context* c) try {
 const uint32_t h=arg(c,3),b=arg(c,4),read=arg(c,5),cap=arg(c,6),out=arg(c,7);
 if(!range(h,512)||!range(b,cap)||!range(out,4)||!cap){result(c,fail);return;}if(read>cap){result(c,over);return;}
 if(auto old=state(h)){std::lock_guard<std::mutex> l(old->mutex);if(old->codec){result(c,created);return;}}
 Track t;uint32_t rc=parse(vm_base+b,read,t);if(rc){result(c,rc);return;}
 auto s=std::make_shared<State>();s->t=t;s->handle=h;s->buffer=b;s->capacity=cap;s->read_pos=std::min(read,t.file_size);s->valid_prefix=s->read_pos;
 s->full=s->read_pos==t.file_size;s->write_pos=s->read_pos%cap;s->queued=s->read_pos;s->pos=t.first;
 s->needs_second=cap<t.file_size&&t.has_loop&&t.loop_end<t.end;
 // Secondary tail begins after the codec frame containing inclusive loopEnd,
 // matching PPSSPP ComputeLoopEndFileOffset; that frame remains in primary.
 s->second_off=t.data_off+(uint32_t((t.loop_end-1)/frame_samples)+1)*t.block;
 if(!s->bytes.stream(t.file_size)||!s->bytes.append(vm_base+b,s->read_pos)){result(c,fail);return;}
 {std::lock_guard<std::mutex> l(registry_mutex);states[h]=s;}vm_write32(out,work_bytes);
 std::fprintf(stderr,"[RR7-atrac] SetData handle=%08x ch=%u rate=%u frame=%u read=%u capacity=%u file=%u skip=%llu samples=%llu loop=%llu..%llu second=%u\n",h,t.channels,t.rate,t.block,read,cap,t.file_size,(unsigned long long)t.first,(unsigned long long)(t.end-t.first),(unsigned long long)t.loop_start,(unsigned long long)t.loop_end,s->needs_second);
 result(c,0);
} catch (const std::bad_alloc&) {
 // Never unwind a failed allocation across a guest call boundary.
 result(c,fail);
}
void create_decoder(ppu_context* c){auto s=state(arg(c,3));if(!s){result(c,unset);return;}std::lock_guard<std::mutex> l(s->mutex);
 if(s->codec){result(c,created);return;}if(!range(arg(c,4),work_bytes)||arg(c,4)%128){result(c,fail);return;}
 if(arg(c,5)>3071){result(c,ppu_priority);return;}if(arg(c,6)>255){result(c,spu_priority);return;}
 auto& f=rr7_ffmpeg::api();if(!f.ready){result(c,fail);return;}
 if(!s->packet)s->packet=f.av_packet_alloc();if(!s->frame)s->frame=f.av_frame_alloc();if(!s->packet||!s->frame){result(c,fail);return;}
 int rc=s->reset_codec();if(rc<0){s->internal=uint32_t(rc);result(c,fail);return;}
 result(c,0);
}
void delete_decoder(ppu_context* c){std::shared_ptr<State> s;{std::lock_guard<std::mutex> l(registry_mutex);auto i=states.find(arg(c,3));if(i!=states.end()){s=i->second;states.erase(i);}}result(c,s?0:unset);}
void decode(ppu_context* c){auto s=state(arg(c,3));if(!s){result(c,unset);return;}std::lock_guard<std::mutex> l(s->mutex);
 const uint32_t out=arg(c,4),samples=arg(c,5),finish=arg(c,6),remain=arg(c,7);
 if(!range(samples,4)||!range(finish,4)||!range(remain,4)||!range(out,uint64_t(frame_samples)*s->t.channels*4)){result(c,fail);return;}
 vm_write32(samples,0);vm_write32(finish,0);vm_write32(remain,uint32_t(s->remaining()));
 if(out%16){result(c,unaligned);return;}if(!s->codec){result(c,no_decoder);return;}if(s->fault){result(c,data_error);return;}
 if(s->pos>=s->limit()){
  if(!s->looping()){vm_write32(finish,1);result(c,done);return;}
  s->pos=s->t.loop_start;if(s->loops>0)--s->loops;
 }
 if(s->needs_second&&!s->second_ea){result(c,need_second);return;}
 const uint64_t k=s->pos/frame_samples;uint32_t rc=s->decode_frame(k);if(rc){result(c,rc);return;}
 const unsigned begin=unsigned(s->pos%frame_samples),n=unsigned(std::min<uint64_t>(frame_samples-begin,s->limit()-s->pos));
 // RR7 bnusCore's original AT3P converter at LS0x568 reads input0,2,1,5,
 // then3,4 into cellAudio lanes FL,FR,C,LFE,SL,SR. Hence this API must
 // supply FL,C,FR,SL,SR,LFE; FFmpeg exposes FL,FR,C,LFE,SL,SR.
 const unsigned six[6]={0,2,1,4,5,3};
 for(unsigned i=0;i<n;++i)for(unsigned ch=0;ch<s->t.channels;++ch){unsigned plane=s->t.channels==6?six[ch]:ch;
  float value=s->pcm[plane*frame_samples+begin+i];uint32_t bits;std::memcpy(&bits,&value,4);vm_write32(out+4*(i*s->t.channels+ch),bits);}
 s->pos+=n;vm_write32(samples,n);vm_write32(finish,!s->looping()&&s->pos>=s->t.end);vm_write32(remain,uint32_t(s->remaining()));result(c,0);
}
void stream_info(ppu_context* c){auto s=state(arg(c,3));if(!s){result(c,unset);return;}std::lock_guard<std::mutex> l(s->mutex);
 for(unsigned i=4;i<=6;++i)if(!range(arg(c,i),4)){result(c,fail);return;}
 s->update_writable();vm_write32(arg(c,4),s->buffer+s->write_pos);vm_write32(arg(c,5),s->writable);vm_write32(arg(c,6),s->read_pos);result(c,0);
}
void add_data(ppu_context* c){auto s=state(arg(c,3));if(!s){result(c,unset);return;}std::lock_guard<std::mutex> l(s->mutex);const uint32_t n=arg(c,4);s->update_writable();
 if(s->full){result(c,onmem);return;}if(n>s->writable){result(c,too_big);return;}
 if(!s->bytes.append(vm_base+s->buffer+s->write_pos,n)){result(c,fail);return;}
 s->read_pos+=n;s->valid_prefix=s->read_pos;s->queued+=n;s->write_pos=(s->write_pos+n)%s->capacity;
 if(s->capacity>=s->t.file_size&&s->read_pos==s->t.file_size)s->full=true;s->writable=0;result(c,0);
}
void second_needed(ppu_context* c){auto s=state(arg(c,3));if(!s){result(c,unset);return;}std::lock_guard<std::mutex> l(s->mutex);result(c,s->needs_second?1:0);}
void second_info(ppu_context* c){auto s=state(arg(c,3));if(!s){result(c,unset);return;}std::lock_guard<std::mutex> l(s->mutex);
 if(!range(arg(c,4),4)||!range(arg(c,5),4)){result(c,fail);return;}vm_write32(arg(c,4),s->needs_second?s->second_off:0);vm_write32(arg(c,5),s->needs_second?s->t.file_size-s->second_off:0);result(c,s->needs_second?0:no_second);
}
void set_second(ppu_context* c){auto s=state(arg(c,3));if(!s){result(c,unset);return;}std::lock_guard<std::mutex> l(s->mutex);
 if(!s->needs_second){result(c,no_second);return;}if(!range(arg(c,4),arg(c,5))||arg(c,5)<std::min(s->t.block*3,s->t.file_size-s->second_off)){result(c,small);return;}
 s->second_ea=arg(c,4);s->second_size=std::min(arg(c,5),s->t.file_size-s->second_off);result(c,0);
}
template<unsigned kind>void query(ppu_context* c){auto s=state(arg(c,3));if(!s){result(c,unset);return;}std::lock_guard<std::mutex> l(s->mutex);
 if(!range(arg(c,4),4)){result(c,fail);return;}vm_write32(arg(c,4),kind==0?s->t.channels:kind==1?frame_samples:s->internal);result(c,0);
}
void loop_info(ppu_context* c){auto s=state(arg(c,3));if(!s){result(c,unset);return;}std::lock_guard<std::mutex> l(s->mutex);
 if(!range(arg(c,4),4)||!range(arg(c,5),4)){result(c,fail);return;}vm_write32(arg(c,4),uint32_t(s->loops));vm_write32(arg(c,5),s->t.has_loop?1:0);result(c,0);
}
void set_loop(ppu_context* c){auto s=state(arg(c,3));if(!s){result(c,unset);return;}std::lock_guard<std::mutex> l(s->mutex);int32_t n=int32_t(arg(c,4));
 if(n<-1){result(c,fail);return;}if(n&&!s->t.has_loop){result(c,no_loop);return;}s->loops=n;result(c,0);
}
}
extern "C" void rr7_register_atrac_overrides(void){
 struct Entry{uint32_t nid;const char* name;void(*fn)(ppu_context*);};const Entry entries[]={
  {0x06ddb53e,"cellAtracSetSecondBuffer",set_second},{0x0f9667b6,"cellAtracGetChannel",query<0>},{0x2bfff084,"cellAtracGetStreamDataInfo",stream_info},
  {0x46cfc013,"cellAtracAddStreamData",add_data},{0x5f62d546,"cellAtracGetMaxSample",query<1>},{0x66afc68e,"cellAtracSetDataAndGetMemSize",set_data},
  {0x761cb9be,"cellAtracDeleteDecoder",delete_decoder},{0x78ba5c41,"cellAtracSetLoopNum",set_loop},{0x8eb0e65f,"cellAtracDecode",decode},
  {0x99efe171,"cellAtracIsSecondBufferNeeded",second_needed},{0xab6b6dbf,"cellAtracGetLoopInfo",loop_info},{0xb5c11938,"cellAtracGetInternalErrorInfo",query<2>},
  {0xbe07f05e,"cellAtracGetSecondBufferInfo",second_info},{0xfa293e88,"cellAtracCreateDecoder",create_decoder}};
 for(const auto& e:entries)ps3_hle_register_ctx(e.nid,e.name,e.fn);
}
extern "C" void rr7_shutdown_atrac_overrides(void){std::map<uint32_t,std::shared_ptr<State>> old;{std::lock_guard<std::mutex> l(registry_mutex);old.swap(states);}}
