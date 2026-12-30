/* Opt-in, bounded native media diagnostics. Included only by the adapters;
 * no guest state, callback ordering, decoding or return values are changed. */
#pragma once
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
namespace rr7_media_diagnostics {
class Trace {
 const char* module;
 const bool enabled;
 std::array<std::atomic<unsigned>,64> counts{};
public:
 explicit Trace(const char* name):module(name),enabled([]{const char* e=std::getenv("RR7_MEDIA_TRACE");return e&&std::strcmp(e,"1")==0;}()){}
 template<unsigned Key>bool admit(){static_assert(Key<64);if(!enabled)return false;return counts[Key].fetch_add(1,std::memory_order_relaxed)<32;}
 template<class... Args>void line(const char* format,Args... args)const{
  char text[1200];std::snprintf(text,sizeof text,format,args...);
  std::fprintf(stderr,"[RR7-media-trace] module=%s hosttid=%lu %s\n",module,GetCurrentThreadId(),text);
 }
};
}
