#pragma once
/* Official FFmpeg n9.0.1 public ABI. DLLs are dynamically resolved, version
 * checked against these headers, and loaded from an explicit task-local dir. */
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
#include <libavutil/imgutils.h>
#include <libavutil/error.h>
#include <libavutil/avutil.h>
#include <libswscale/swscale.h>
}
#include <filesystem>
#include <cstdlib>
#include <cstdio>
#include <mutex>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace rr7_ffmpeg {
struct Api {
#define RR7_FF_DECL(name) decltype(&::name) name=nullptr;
    RR7_FF_DECL(avcodec_version) RR7_FF_DECL(avutil_version) RR7_FF_DECL(swscale_version)
    RR7_FF_DECL(av_version_info) RR7_FF_DECL(avcodec_find_decoder)
    RR7_FF_DECL(avcodec_alloc_context3) RR7_FF_DECL(avcodec_open2)
    RR7_FF_DECL(avcodec_free_context) RR7_FF_DECL(avcodec_flush_buffers)
    RR7_FF_DECL(avcodec_send_packet) RR7_FF_DECL(avcodec_receive_frame)
    RR7_FF_DECL(av_parser_init) RR7_FF_DECL(av_parser_parse2) RR7_FF_DECL(av_parser_close)
    RR7_FF_DECL(av_packet_alloc) RR7_FF_DECL(av_new_packet)
    RR7_FF_DECL(av_packet_free) RR7_FF_DECL(av_packet_unref)
    RR7_FF_DECL(av_frame_alloc) RR7_FF_DECL(av_frame_free)
    RR7_FF_DECL(av_frame_unref) RR7_FF_DECL(av_strerror)
    RR7_FF_DECL(av_buffer_alloc)
    RR7_FF_DECL(sws_getContext) RR7_FF_DECL(sws_freeContext)
    RR7_FF_DECL(sws_scale) RR7_FF_DECL(sws_setColorspaceDetails) RR7_FF_DECL(sws_getCoefficients)
#undef RR7_FF_DECL
    bool ready=false;
    const char* error="native FFmpeg unavailable";
    void load() {
#ifdef _WIN32
        std::filesystem::path folder;
        if(const char* configured=std::getenv("RR7_FFMPEG_DIR"))folder=configured;
        else {
            const char* choices[]={"work/toolkit/rpcs3","../toolkit/rpcs3","../../toolkit/rpcs3"};
            for(const char* candidate:choices)if(std::filesystem::exists(std::filesystem::path(candidate)/"avcodec-63.dll")){folder=candidate;break;}
        }
        if(folder.empty()){error="RR7_FFMPEG_DIR must name directory containing official RPCS3 FFmpeg9 DLLs";return;}
        folder=std::filesystem::absolute(folder);
        constexpr DWORD flags=LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS;
        HMODULE util=LoadLibraryExW((folder/"avutil-61.dll").c_str(),nullptr,flags);
        HMODULE codec=LoadLibraryExW((folder/"avcodec-63.dll").c_str(),nullptr,flags);
        HMODULE scale=LoadLibraryExW((folder/"swscale-10.dll").c_str(),nullptr,flags);
        if(!util||!codec||!scale){error="failed loading task-local FFmpeg DLL dependencies";return;}
#define RR7_FF_LOAD(module,name) name=reinterpret_cast<decltype(name)>(GetProcAddress(module,#name));if(!name){error="FFmpeg missing " #name;return;}
        RR7_FF_LOAD(codec,avcodec_version) RR7_FF_LOAD(util,avutil_version) RR7_FF_LOAD(scale,swscale_version)
        RR7_FF_LOAD(util,av_version_info) RR7_FF_LOAD(codec,avcodec_find_decoder)
        RR7_FF_LOAD(codec,avcodec_alloc_context3) RR7_FF_LOAD(codec,avcodec_open2)
        RR7_FF_LOAD(codec,avcodec_free_context) RR7_FF_LOAD(codec,avcodec_flush_buffers)
        RR7_FF_LOAD(codec,avcodec_send_packet) RR7_FF_LOAD(codec,avcodec_receive_frame)
        RR7_FF_LOAD(codec,av_parser_init) RR7_FF_LOAD(codec,av_parser_parse2) RR7_FF_LOAD(codec,av_parser_close)
        RR7_FF_LOAD(codec,av_packet_alloc) RR7_FF_LOAD(codec,av_new_packet)
        RR7_FF_LOAD(codec,av_packet_free) RR7_FF_LOAD(codec,av_packet_unref)
        RR7_FF_LOAD(util,av_frame_alloc) RR7_FF_LOAD(util,av_frame_free)
        RR7_FF_LOAD(util,av_frame_unref) RR7_FF_LOAD(util,av_strerror)
        RR7_FF_LOAD(util,av_buffer_alloc)
        RR7_FF_LOAD(scale,sws_getContext) RR7_FF_LOAD(scale,sws_freeContext)
        RR7_FF_LOAD(scale,sws_scale) RR7_FF_LOAD(scale,sws_setColorspaceDetails) RR7_FF_LOAD(scale,sws_getCoefficients)
#undef RR7_FF_LOAD
        if(avcodec_version()!=LIBAVCODEC_VERSION_INT||avutil_version()!=LIBAVUTIL_VERSION_INT||swscale_version()!=LIBSWSCALE_VERSION_INT){error="FFmpeg DLL/public-header version mismatch";return;}
        ready=true;error=nullptr;
        std::fprintf(stderr,"[RR7-media] native FFmpeg %s ABI %u/%u/%u from %s\n",av_version_info(),avcodec_version(),avutil_version(),swscale_version(),folder.string().c_str());
#else
        error="RR7 MPEG2 backend currently requires validated Windows FFmpeg9 DLLs";
#endif
    }
};
inline Api& api() {static Api instance;static std::once_flag flag;std::call_once(flag,[&]{instance.load();});return instance;}
inline void log_error(const char* operation,int code) {
    char text[256]={};auto& f=api();if(f.av_strerror)f.av_strerror(code,text,sizeof text);
    std::fprintf(stderr,"[RR7-media] %s failed: %d %s\n",operation,code,text);
}
}
