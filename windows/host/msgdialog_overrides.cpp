/* RR7 native Win32 message dialogs. Primary ABI: RPCS3 db7d845e cellMsgDialog.
 * UI threads never invoke PPU callbacks; sysutil delivers DRAWING_END followed
 * by the original signed result/userdata during a subsequent guest poll.
 * Default: real mouse/keyboard. RR7_DIALOG_TEST_RESPONSE is an explicit,
 * logged bring-up mode, and never guesses an answer from the message text. */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <cwchar>
#include "rsx_d3d12_backend.h"
#include "ppu_recomp.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
extern "C" {
extern uint8_t* vm_base;
void ps3_hle_register_ctx(uint32_t,const char*,void(*)(ppu_context*));
int32_t cellSysutilQueueSystemEvent(uint32_t,uint32_t);
int32_t cellSysutilQueueDialogCompletion(uint32_t,int32_t,uint64_t);
}
namespace rr7_dialog {
constexpr uint32_t param=0x8002b301,not_open=0x8002b302,busy=0x8002b105,no_memory=0x80010004;
constexpr UINT remove_msg=WM_APP+0x411,update_msg=WM_APP+0x412;
constexpr int first_button=1001,no_button=1002,cancel_button=1003;
struct Dialog {
 uint64_t generation{};uint32_t type{},callback{},userdata{};
 std::wstring message;std::wstring progress_message[2];uint32_t progress[2]{};
 std::atomic<HWND> hwnd{nullptr};std::atomic<bool> closed{false},done{false};
 std::atomic<uint64_t> close_at{0};int auto_response=-99;uint64_t auto_at{};
 int default_id{};HWND bars[2]{},labels[2]{};std::promise<uint32_t> created;
 unsigned buttons()const{return(type>>4)&3;}
 unsigned bar_count()const{return(type>>12)&3;}
 bool cancel_allowed()const{return !(type&0x80);}
};
struct Worker {std::shared_ptr<Dialog> dialog;std::thread thread;};
std::mutex mutex;std::shared_ptr<Dialog> active;std::vector<Worker> workers;uint64_t generation;
#ifdef RR7_MSGDIALOG_TESTING
bool hidden_fixture;
#endif
uint32_t arg(ppu_context* c,unsigned r){return uint32_t(c->gpr[r]);}
void result(ppu_context* c,uint32_t v){c->gpr[3]=uint64_t(int64_t(int32_t(v)));}
bool readable(uint32_t ea) {
 if(!vm_base||!ea)return false;
 MEMORY_BASIC_INFORMATION info{};
 if(!VirtualQuery(vm_base+ea,&info,sizeof info)||info.State!=MEM_COMMIT||
    (info.Protect&(PAGE_NOACCESS|PAGE_GUARD)))return false;
 return true;
}
bool guest_string(uint32_t ea,size_t limit,std::string& out){
 out.clear();if(!ea||uint64_t(ea)+limit>UINT64_C(0x100000000))return false;
 for(size_t i=0;i<limit;++i){if(!readable(ea+uint32_t(i)))return false;char ch=char(vm_read8(ea+i));if(!ch)return true;out.push_back(ch);}return false;
}
std::wstring wide(const std::string& text){
 if(text.empty())return{};
 UINT cp=CP_UTF8;DWORD flags=MB_ERR_INVALID_CHARS;
 int n=MultiByteToWideChar(cp,flags,text.data(),int(text.size()),nullptr,0);
 if(!n){cp=CP_ACP;flags=0;n=MultiByteToWideChar(cp,flags,text.data(),int(text.size()),nullptr,0);}
 std::wstring value(size_t(n),L'\0');if(n)MultiByteToWideChar(cp,flags,text.data(),int(text.size()),value.data(),n);return value;
}
bool valid_type(uint32_t type){
 if(type&~uint32_t(0x33f7))return false;
 unsigned button=(type>>4)&3,cursor=(type>>8)&3,bars=(type>>12)&3;
 if(button==0)return cursor==0&&bars<=2;
 if(button==1)return cursor<=1&&bars==0;
 return button==2&&cursor==0&&bars==0;
}
bool finish(const std::shared_ptr<Dialog>& d,int32_t value,bool aborting){
 std::lock_guard<std::mutex> guard(mutex);
 if(active!=d||d->closed.load())return false;
 int32_t rc=cellSysutilQueueDialogCompletion(aborting?0:d->callback,value,d->userdata);
 if(rc){std::fprintf(stderr,"[RR7-dialog] cannot queue close: %08x; UI remains open\n",uint32_t(rc));return false;}
 d->closed=true;d->close_at=0;active.reset();
 if(HWND window=d->hwnd.load())PostMessageW(window,remove_msg,WPARAM(d->generation),0);
 std::fprintf(stderr,"[RR7-dialog] close generation=%llu %s result=%d callback=%08x\n",(unsigned long long)d->generation,aborting?"Abort":"completion",value,aborting?0:d->callback);
 return true;
}
/* A failed UI or process teardown must still retire its host thread when the
 * guest notification queue cannot allocate. This path never invents a result
 * callback; normal user closes retain the UI so publication can be retried. */
void abandon(const std::shared_ptr<Dialog>& d){
 std::lock_guard<std::mutex> guard(mutex);
 if(active==d)active.reset();d->closed=true;d->close_at=0;
 if(HWND window=d->hwnd.load())PostMessageW(window,remove_msg,WPARAM(d->generation),0);
}
std::shared_ptr<Dialog> current(Dialog* raw){std::lock_guard<std::mutex> guard(mutex);return active&&active.get()==raw?active:std::shared_ptr<Dialog>{};}
void update_controls(Dialog* d){
 std::wstring messages[2];uint32_t values[2]{};
 {std::lock_guard<std::mutex> guard(mutex);for(unsigned i=0;i<d->bar_count();++i){messages[i]=d->progress_message[i];values[i]=d->progress[i];}}
 for(unsigned i=0;i<d->bar_count();++i){SetWindowTextW(d->labels[i],messages[i].c_str());SendMessageW(d->bars[i],PBM_SETPOS,values[i],0);}
}
/* Independent input queues are intentional: an owned popup on the GPU
 * thread would implicitly attach queues and could block notice input. Only
 * promote this notice while this process's published gameplay window is the
 * actual foreground window. Open-before-publish is retried by the existing
 * 15 ms timer; no window lookup, extra thread, wait or fake answer is needed. */
void foreground_notice(Dialog* d){
 if(d->closed.load())return;
 HWND notice=d->hwnd.load();
 HWND game=reinterpret_cast<HWND>(rsx_d3d12_backend_native_window());
 if(!notice||!game||!IsWindow(notice)||!IsWindowVisible(notice)||!IsWindow(game)||!IsWindowVisible(game))return;
 DWORD pid=0;
 if(!GetWindowThreadProcessId(game,&pid)||pid!=GetCurrentProcessId())return;
 wchar_t cls[64]{};
 if(!GetClassNameW(game,cls,64)||std::wcscmp(cls,L"ps3recomp_d3d12"))return;
 if(GetForegroundWindow()!=game||
    reinterpret_cast<HWND>(rsx_d3d12_backend_native_window())!=game||d->closed.load())return;
 if(!SetForegroundWindow(notice))return;
 if(d->default_id)if(HWND button=GetDlgItem(notice,d->default_id))SetFocus(button);
}
LRESULT CALLBACK window_proc(HWND window,UINT msg,WPARAM wp,LPARAM lp){
 Dialog* d=reinterpret_cast<Dialog*>(GetWindowLongPtrW(window,GWLP_USERDATA));
 if(msg==WM_NCCREATE){auto* cs=reinterpret_cast<CREATESTRUCTW*>(lp);d=static_cast<Dialog*>(cs->lpCreateParams);SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(d));}
 if(!d)return DefWindowProcW(window,msg,wp,lp);
 switch(msg){
 case DM_GETDEFID:return d->default_id?MAKELONG(d->default_id,DC_HASDEFID):0;
 case DM_SETDEFID:if(GetDlgItem(window,int(wp)))d->default_id=int(wp);return 1;
 case WM_COMMAND:{
   int id=LOWORD(wp);auto owned=current(d);if(!owned)return 0;
   if(id==first_button&&d->buttons()!=0)finish(owned,1,false);
   else if(id==no_button&&d->buttons()==1)finish(owned,2,false);
   else if((id==cancel_button||id==IDCANCEL)&&d->cancel_allowed())finish(owned,3,false);
   return 0;
 }
 case WM_CLOSE:if(d->cancel_allowed())if(auto owned=current(d))finish(owned,3,false);return 0;
 case WM_TIMER:{
   auto owned=current(d);if(!owned)return 0;uint64_t now=GetTickCount64(),deadline=d->close_at.load();
   if(deadline&&now>=deadline)finish(owned,-1,false);
   else if(d->auto_response!=-99&&now>=d->auto_at)finish(owned,d->auto_response,false);
   else foreground_notice(d);
   return 0;
 }
 case remove_msg:if(uint64_t(wp)==d->generation&&d->closed.load())DestroyWindow(window);return 0;
 case update_msg:if(uint64_t(wp)==d->generation&&!d->closed.load())update_controls(d);return 0;
 case WM_DESTROY:d->hwnd=nullptr;PostQuitMessage(0);return 0;
 default:return DefWindowProcW(window,msg,wp,lp);
 }
}
void collect_finished(){
 std::vector<std::thread> joins;
 {std::lock_guard<std::mutex> guard(mutex);for(auto it=workers.begin();it!=workers.end();){if(it->dialog->done.load()){joins.push_back(std::move(it->thread));it=workers.erase(it);}else ++it;}}
 for(auto& thread:joins)if(thread.joinable())thread.join();
}
void ui_thread(std::shared_ptr<Dialog> d){
 try {
 static std::once_flag once;static bool ready;
 std::call_once(once,[]{INITCOMMONCONTROLSEX ic{sizeof ic,ICC_PROGRESS_CLASS};bool controls=InitCommonControlsEx(&ic)!=0;WNDCLASSEXW wc{};wc.cbSize=sizeof wc;wc.lpfnWndProc=window_proc;wc.hInstance=GetModuleHandleW(nullptr);wc.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));wc.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_BTNFACE+1);wc.lpszClassName=L"RR7NativeMessageDialog";ready=controls&&(RegisterClassExW(&wc)!=0||GetLastError()==ERROR_CLASS_ALREADY_EXISTS);});
 if(d->closed.load()){d->created.set_value(0);d->done=true;return;}
 HWND window=nullptr;
 if(ready){
  const int height=290+int(d->bar_count())*66;
  DWORD style=WS_POPUP|WS_CAPTION|WS_SYSMENU;
  RECT bounds{0,0,600,height};AdjustWindowRectEx(&bounds,style,FALSE,WS_EX_DLGMODALFRAME);
  int width=bounds.right-bounds.left,h=bounds.bottom-bounds.top;
  window=CreateWindowExW(WS_EX_DLGMODALFRAME|WS_EX_CONTROLPARENT,L"RR7NativeMessageDialog",(d->type&1)?L"Ridge Racer 7":L"Ridge Racer 7 — Error",style,(GetSystemMetrics(SM_CXSCREEN)-width)/2,(GetSystemMetrics(SM_CYSCREEN)-h)/2,width,h,nullptr,nullptr,GetModuleHandleW(nullptr),d.get());
 }
 if(!window){if(!finish(d,-1,true))abandon(d);d->created.set_value(no_memory);d->done=true;return;}
 d->hwnd=window;
 HFONT font=static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
 auto control=[&](const wchar_t* cls,const wchar_t* label,DWORD style,int x,int y,int width,int h,int id){HWND child=CreateWindowExW(0,cls,label,WS_CHILD|WS_VISIBLE|style,x,y,width,h,window,reinterpret_cast<HMENU>(INT_PTR(id)),GetModuleHandleW(nullptr),nullptr);if(child)SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);return child;};
 bool controls=control(L"STATIC",d->message.c_str(),SS_LEFT,22,20,556,210,1100)!=nullptr;
 int y=230;
 for(unsigned i=0;i<d->bar_count();++i){d->labels[i]=control(L"STATIC",L"",SS_LEFT,22,y,556,24,1110+int(i));d->bars[i]=control(PROGRESS_CLASSW,L"",0,22,y+26,556,20,1120+int(i));controls=controls&&d->labels[i]&&d->bars[i];if(d->bars[i])SendMessageW(d->bars[i],PBM_SETRANGE32,0,100);y+=66;}
 int default_id=d->buttons()?((d->buttons()==1&&(d->type&0x100))?no_button:first_button):(d->cancel_allowed()?cancel_button:0);
 d->default_id=default_id;int button_count=(d->buttons()==1?2:d->buttons()==2?1:0)+(d->cancel_allowed()?1:0),x=578-button_count*100;
 auto button=[&](const wchar_t* label,int id){HWND child=control(L"BUTTON",label,WS_TABSTOP|(default_id==id?BS_DEFPUSHBUTTON:BS_PUSHBUTTON),x,y,90,30,id);x+=100;controls=controls&&child;};
 if(d->buttons())button(d->buttons()==1?L"Yes":L"OK",first_button);
 if(d->buttons()==1)button(L"No",no_button);
 if(d->cancel_allowed())button(L"Cancel",cancel_button);
 else EnableMenuItem(GetSystemMenu(window,FALSE),SC_CLOSE,MF_BYCOMMAND|MF_GRAYED);
 if(!controls){if(!finish(d,-1,true))abandon(d);DestroyWindow(window);d->created.set_value(no_memory);d->done=true;return;}
 update_controls(d.get());SetTimer(window,1,15,nullptr);
 bool hidden=false;
#ifdef RR7_MSGDIALOG_TESTING
 hidden=hidden_fixture;
#endif
 if(!hidden&&!d->closed.load()){SetWindowPos(window,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_SHOWWINDOW);UpdateWindow(window);foreground_notice(d.get());}
 d->created.set_value(0);
 if(d->closed.load())PostMessageW(window,remove_msg,WPARAM(d->generation),0);
 MSG message{};
 while(GetMessageW(&message,nullptr,0,0)>0){
  if(message.message==WM_KEYDOWN&&(message.wParam==VK_RETURN||message.wParam==VK_ESCAPE)){
   if(message.wParam==VK_ESCAPE){if(d->cancel_allowed())PostMessageW(window,WM_COMMAND,cancel_button,0);}
   else {int id=GetDlgCtrlID(GetFocus());if(id!=first_button&&id!=no_button&&id!=cancel_button)id=d->default_id;if(id)PostMessageW(window,WM_COMMAND,WPARAM(id),0);}
   continue;
  }
  if(!IsDialogMessageW(window,&message)){TranslateMessage(&message);DispatchMessageW(&message);}
 }
 d->done=true;
 } catch(...) {
  if(!finish(d,-1,true))abandon(d);
  if(HWND window=d->hwnd.load())DestroyWindow(window);
  try {d->created.set_value(no_memory);}catch(...){}
  d->done=true;
 }
}
int test_response(uint32_t type){
 const char* value=std::getenv("RR7_DIALOG_TEST_RESPONSE");if(!value||!*value)return -99;
 unsigned buttons=(type>>4)&3;int answer=-98;
 if(std::string(value)=="none")answer=-1;
 else if(std::string(value)=="yes"&&buttons==1)answer=1;
 else if(std::string(value)=="no"&&buttons==1)answer=2;
 else if(std::string(value)=="ok"&&buttons==2)answer=1;
 else if(std::string(value)=="escape"&&!(type&0x80))answer=3;
 std::fprintf(stderr,"[RR7-dialog] AUDITED TEST RESPONSE '%s', type=%08x, result=%d (real input is default)\n",value,type,answer);
 return answer;
}
uint32_t open(uint32_t type,const std::string& message,uint32_t callback,uint32_t userdata){
 if(!valid_type(type))return param;int response=test_response(type);if(response==-98)return param;
 collect_finished();auto d=std::make_shared<Dialog>();d->type=type;d->message=wide(message);d->callback=callback;d->userdata=userdata;d->auto_response=response;
 unsigned delay=50;if(const char* e=std::getenv("RR7_DIALOG_TEST_DELAY_MS")){char* end=nullptr;unsigned long n=std::strtoul(e,&end,10);if(!*e||*end||!n||n>60000)return param;delay=unsigned(n);}
 d->auto_at=GetTickCount64()+delay;auto created=d->created.get_future();
 {std::lock_guard<std::mutex> guard(mutex);if(active)return busy;
  try{workers.reserve(workers.size()+1);}catch(...){return no_memory;}
  d->generation=++generation;
  int32_t rc=cellSysutilQueueSystemEvent(0x121,0);if(rc)return uint32_t(rc);active=d;
  try{workers.push_back({d,std::thread(ui_thread,d)});}catch(...){active.reset();cellSysutilQueueDialogCompletion(0,-1,userdata);return no_memory;}}
 uint32_t rc=created.get();
 std::fprintf(stderr,"[RR7-dialog] Open generation=%llu type=%08x callback=%08x userdata=%08x nativeUI=%s\n",(unsigned long long)d->generation,type,callback,userdata,rc?"failed":"created");return rc;
}
void open_api(ppu_context* c){try{std::string text;if(!guest_string(arg(c,4),512,text)){result(c,param);return;}result(c,open(arg(c,3),text,arg(c,5),arg(c,6)));}catch(...){result(c,no_memory);}}
const char* error_description(uint32_t code){switch(code){case 0x80010001:return "The resource is temporarily unavailable.";case 0x80010002:return "Invalid argument or flag.";case 0x80010003:return "The feature is not implemented.";case 0x80010004:return "Memory allocation failed.";case 0x80010006:return "The file does not exist.";case 0x8001000a:return "The device or resource is busy.";case 0x8001000b:return "The operation timed out.";case 0x8001000c:return "The operation was aborted.";case 0x8001000d:return "Invalid memory access.";case 0x80010020:return "File too large.";case 0x80010021:return "Not enough disk space.";case 0x80010037:return "The operation is not supported.";default:return "An error has occurred.";}}
void error_api(ppu_context* c){try{char text[256];std::snprintf(text,sizeof text,"%s\n\nRidge Racer 7 error: 0x%08X",error_description(arg(c,3)),arg(c,3));result(c,open(0x20,text,arg(c,4),arg(c,5)));}catch(...){result(c,no_memory);}}
void abort_api(ppu_context* c){std::shared_ptr<Dialog> d;{std::lock_guard<std::mutex> guard(mutex);d=active;}if(d&&!finish(d,-1,true)){result(c,busy);return;}result(c,0);}
void close_api(ppu_context* c){float delay=float(c->fpr[1]);if(!std::isfinite(delay)){result(c,param);return;}std::shared_ptr<Dialog> d;{std::lock_guard<std::mutex> guard(mutex);d=active;}if(!d){result(c,not_open);return;}
 uint64_t now=GetTickCount64();long double ms=std::max<long double>(0,delay);uint64_t deadline=ms>=UINT64_MAX-now?UINT64_MAX:now+uint64_t(std::ceil(ms));d->close_at=deadline?deadline:1;result(c,0);}
template<unsigned kind>void progress_api(ppu_context* c){try{std::wstring message;if(kind==0){std::string text;if(!guest_string(arg(c,4),64,text)){result(c,param);return;}message=wide(text);}
 std::lock_guard<std::mutex> guard(mutex);if(!active){result(c,not_open);return;}unsigned index=arg(c,3);if(index>=active->bar_count()){result(c,param);return;}
 if(kind==0)active->progress_message[index]=message;else if(kind==1)active->progress[index]=0;else active->progress[index]=uint32_t(std::min<uint64_t>(100,uint64_t(active->progress[index])+arg(c,4)));
 if(HWND window=active->hwnd.load())PostMessageW(window,update_msg,WPARAM(active->generation),0);result(c,0);}catch(...){result(c,no_memory);}}
}
extern "C" void rr7_register_msgdialog_overrides(void){
 using namespace rr7_dialog;struct Export{uint32_t nid;const char* name;void(*fn)(ppu_context*);};
 const Export exports[]={{0xf81eca25,"cellMsgDialogOpen",open_api},{0x7603d3db,"cellMsgDialogOpen2",open_api},{0x3e22cb4b,"cellMsgDialogOpenErrorCode",error_api},{0x62b0f803,"cellMsgDialogAbort",abort_api},{0x20543730,"cellMsgDialogClose",close_api},{0x9d6af72a,"cellMsgDialogProgressBarSetMsg",progress_api<0>},{0x7bc2c8a8,"cellMsgDialogProgressBarReset",progress_api<1>},{0x94862702,"cellMsgDialogProgressBarInc",progress_api<2>}};
 for(const auto& x:exports)ps3_hle_register_ctx(x.nid,x.name,x.fn);
 std::fprintf(stderr,"[RR7-dialog] Native Win32 UI registered; default real mouse/keyboard, no automatic answer\n");
}
extern "C" void rr7_shutdown_msgdialog_overrides(void){
 using namespace rr7_dialog;std::shared_ptr<Dialog> d;{std::lock_guard<std::mutex> guard(mutex);d=active;}if(d&&!finish(d,-1,true))abandon(d);
 std::vector<Worker> joins;{std::lock_guard<std::mutex> guard(mutex);joins.swap(workers);}for(auto& worker:joins)if(worker.thread.joinable())worker.thread.join();
}
