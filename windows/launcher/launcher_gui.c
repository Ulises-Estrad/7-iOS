/* Native GUI launcher. It does not contain game code.
 * --dry-run validates paths without creating directories or starting a child.
 * Relative bundle roots resolve beside this EXE; saves/logs use stable userdata.
 * Normal child launch has no helper console and no injected input.
 */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <stdint.h>
#include <stdio.h>
#include <wchar.h>

#define PATH_CAP 4096
static wchar_t launcher_dir[PATH_CAP], config_path[PATH_CAP], failure[8192];
static int dry_mode;
static void fail_message(const wchar_t* action,const wchar_t* path) {
    if(!failure[0])swprintf(failure,8192,L"%ls\n\n%ls",action,path);
}
static int fail_result(int result) {
    if(!failure[0])wcscpy(failure,L"The native launcher could not complete this operation.");
    if(dry_mode)fwprintf(stderr,L"%ls\n",failure);
    else MessageBoxW(NULL,failure,L"Ridge Racer 7 native launcher",MB_OK|MB_ICONERROR|MB_SETFOREGROUND);
    return result;
}
typedef struct RequiredAsset {const wchar_t* name;uint64_t bytes;} RequiredAsset;
#include "required_game_assets.inc"

static const wchar_t* payload[]={L"RidgeRacer7Recomp.exe",L"libc++.dll",L"libunwind.dll",
    L"avutil-61.dll",L"avcodec-63.dll",L"swresample-7.dll",L"swscale-10.dll"};

static int resolve_path(const wchar_t* key,const wchar_t* fallback,wchar_t* out) {
    wchar_t value[PATH_CAP], joined[PATH_CAP];
    DWORD n=GetPrivateProfileStringW(L"paths",key,fallback,value,PATH_CAP,config_path);
    if(!n || n>=PATH_CAP-1)return 0;
    if((n>1&&value[1]==L':') || (value[0]==L'\\'&&value[1]==L'\\')) {
        DWORD result=GetFullPathNameW(value,PATH_CAP,out,NULL);
        return result && result<PATH_CAP;
    }
    if(swprintf(joined,PATH_CAP,L"%ls\\%ls",launcher_dir,value)<0)return 0;
    DWORD result=GetFullPathNameW(joined,PATH_CAP,out,NULL);
    return result && result<PATH_CAP;
}
static int has_file(const wchar_t* directory,const wchar_t* filename) {
    wchar_t path[PATH_CAP]; if(swprintf(path,PATH_CAP,L"%ls\\%ls",directory,filename)<0)return 0;
    DWORD attr=GetFileAttributesW(path);
    if(attr==INVALID_FILE_ATTRIBUTES || (attr&FILE_ATTRIBUTE_DIRECTORY)) {
        fail_message(L"A required file is missing:",path);return 0;
    }
    return 1;
}
static int has_directory(const wchar_t* path) {
    DWORD attr=GetFileAttributesW(path);
    if(attr==INVALID_FILE_ATTRIBUTES || !(attr&FILE_ATTRIBUTE_DIRECTORY)) {
        fail_message(L"A required directory is missing:",path);return 0;
    }
    return 1;
}
static int ensure_directory(const wchar_t* path) {
    wchar_t copy[PATH_CAP]; if(wcslen(path)>=PATH_CAP)return 0;wcscpy(copy,path);
    for(wchar_t* at=copy+3;*at;at++)if(*at==L'\\'||*at==L'/') {
        wchar_t saved=*at;*at=0;
        if(!CreateDirectoryW(copy,NULL)&&GetLastError()!=ERROR_ALREADY_EXISTS)return 0;
        *at=saved;
    }
    return CreateDirectoryW(copy,NULL)||GetLastError()==ERROR_ALREADY_EXISTS;
}
static int exact_file_size(const wchar_t* path,uint64_t expected) {
    WIN32_FILE_ATTRIBUTE_DATA info;
    if(!GetFileAttributesExW(path,GetFileExInfoStandard,&info)||(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)) {
        fail_message(L"A required file is missing:",path);return 0;
    }
    uint64_t size=((uint64_t)info.nFileSizeHigh<<32)|info.nFileSizeLow;
    if(size!=expected){fail_message(L"A required game-data file has the wrong size:",path);return 0;}return 1;
}
static int within(const wchar_t* child,const wchar_t* base) {
    size_t n=wcslen(base);return _wcsnicmp(child,base,n)==0&&(child[n]==0||child[n]==L'\\'||child[n]==L'/');
}
static int matches_prefix(const wchar_t* name,const wchar_t* prefix) {
    return _wcsnicmp(name,prefix,wcslen(prefix))==0;
}
static int clear_task_environment(void) {
    /* Remove inherited bring-up switches before normal controls are enabled.
     * Copy of environment block is stable while the actual environment changes. */
    const wchar_t* prefixes[]={L"PAD_",L"RR7_",L"PS3_",L"SPU_",L"SPURS_",L"GCM_",L"AUDIO_",
        L"CELLMARK_",L"PPU_",L"RSX_",L"VP_",L"FP_",L"RTT_",L"TEX_",L"HLE_",L"FS_",L"FLIP_",L"D3D12_"};
    wchar_t* block=GetEnvironmentStringsW();if(!block)return 0;int okay=1;
    for(wchar_t* at=block;*at;at+=wcslen(at)+1) {
        wchar_t* eq=wcschr(at,L'=');if(!eq||eq==at)continue;
        wchar_t name[256];size_t len=(size_t)(eq-at);if(len>=256)continue;
        wmemcpy(name,at,len);name[len]=0;
        for(size_t i=0;i<sizeof(prefixes)/sizeof(prefixes[0]);i++)
            if(matches_prefix(name,prefixes[i])){if(!SetEnvironmentVariableW(name,NULL))okay=0;break;}
    }
    FreeEnvironmentStringsW(block);return okay;
}
static int set_child_environment(const wchar_t* name,const wchar_t* value) {
    if(SetEnvironmentVariableW(name,value))return 1;
    fail_message(L"Cannot set native child environment:",name);return 0;
}

static int launcher_main(int argc,wchar_t** argv) {
    int dry_run=argc==2&&wcscmp(argv[1],L"--dry-run")==0;dry_mode=dry_run;
    if(argc>1&&!dry_run){wcscpy(failure,L"Usage: RidgeRacer7Launcher.exe [--dry-run]");return fail_result(2);}
    DWORD n=GetModuleFileNameW(NULL,launcher_dir,PATH_CAP);
    if(!n||n>=PATH_CAP)return fail_result(2);
    wchar_t* slash=wcsrchr(launcher_dir,L'\\');if(!slash)return fail_result(2);*slash=0;
    if(swprintf(config_path,PATH_CAP,L"%ls\\rr7-launcher.ini",launcher_dir)<0)return fail_result(2);
    wchar_t bin[PATH_CAP],game[PATH_CAP],elf[PATH_CAP],font[PATH_CAP],flash[PATH_CAP],userdata[PATH_CAP];
    if(!resolve_path(L"bin",L"bin",bin)||!resolve_path(L"game_root",L"data",game)
        ||!resolve_path(L"elf",L"data\\EBOOT.elf",elf)
        ||!resolve_path(L"font_root",L"data\\dev_flash\\data\\font",font)
        ||!resolve_path(L"flash_root",L"data\\dev_flash",flash)
        ||!resolve_path(L"user_data",L"userdata",userdata))return fail_result(2);
    int valid=has_directory(bin)&has_directory(game)&has_directory(font)&has_directory(flash);
    for(size_t i=0;i<sizeof(payload)/sizeof(payload[0]);i++)valid&=has_file(bin,payload[i]);
    for(size_t i=0;i<sizeof(game_assets)/sizeof(game_assets[0]);i++) {
        wchar_t path[PATH_CAP];swprintf(path,PATH_CAP,L"%ls\\%ls",game,game_assets[i].name);
        valid&=exact_file_size(path,game_assets[i].bytes);
    }
    wchar_t font_file[PATH_CAP];
    swprintf(font_file,PATH_CAP,L"%ls\\SCE-PS3-RD-R-LATIN.TTF",font);valid&=exact_file_size(font_file,38388);
    swprintf(font_file,PATH_CAP,L"%ls\\SCE-PS3-NR-R-JPN.TTF",font);valid&=exact_file_size(font_file,3103800);
    valid&=exact_file_size(elf,7818800);
    if(within(userdata,game)||within(userdata,bin)||within(userdata,flash)) {
        fail_message(L"User-data directory must be separate from game and runtime files:",userdata);valid=0;
    }
    valid&=has_file(font,L"SCE-PS3-RD-R-LATIN.TTF")&has_file(font,L"SCE-PS3-NR-R-JPN.TTF");
    DWORD elf_attr=GetFileAttributesW(elf);
    if(elf_attr==INVALID_FILE_ATTRIBUTES || (elf_attr&FILE_ATTRIBUTE_DIRECTORY)) {
        fail_message(L"A required PPU data ELF is missing:",elf);valid=0;
    }
    if(dry_run)wprintf(L"Native payload: %ls\nGame root: %ls\nPPU data: %ls\nPersistent user data: %ls\n",bin,game,elf,userdata);
    if(!valid)return fail_result(3);
    if(dry_run){wprintf(L"Preflight passed; no game was started or user-data directory created.\n");return 0;}
    if(!ensure_directory(userdata)){fail_message(L"Cannot create persistent user-data directory:",userdata);return fail_result(4);}
    int env_ready=clear_task_environment();
    env_ready&=set_child_environment(L"PS3_VFS_ROOT",game);
    env_ready&=set_child_environment(L"PS3_DEV_FLASH",flash);
    env_ready&=set_child_environment(L"PS3_TITLE",L"Ridge Racer 7");
    env_ready&=set_child_environment(L"RR7_FONT_DIR",font);
    env_ready&=set_child_environment(L"RR7_FFMPEG_DIR",bin);
    env_ready&=set_child_environment(L"SPU_INTERP_STRICT",L"1");
    env_ready&=set_child_environment(L"GCM_FIFO_STRICT",L"1");
    env_ready&=set_child_environment(L"GCM_FIFO_PREPARED",L"1");
    env_ready&=set_child_environment(L"PS3_HLE_UNRESOLVED",L"fail");
    wchar_t hdd[PATH_CAP];swprintf(hdd,PATH_CAP,L"%ls\\gamedata\\dev_hdd0",userdata);
    env_ready&=set_child_environment(L"PS3_HDD0_ROOT",hdd);
    /* Only Windows locations enter child PATH. Non-system DLLs sit beside EXE. */
    wchar_t windows[PATH_CAP],system[PATH_CAP],path[PATH_CAP*2];
    DWORD wn=GetWindowsDirectoryW(windows,PATH_CAP),sn=GetSystemDirectoryW(system,PATH_CAP);
    if(!wn||wn>=PATH_CAP||!sn||sn>=PATH_CAP)env_ready=0;
    else{swprintf(path,PATH_CAP*2,L"%ls;%ls",system,windows);env_ready&=set_child_environment(L"PATH",path);}
    if(!env_ready){fail_message(L"Cannot prepare the native child environment.",L"");return fail_result(5);}
    wchar_t exe[PATH_CAP],command[PATH_CAP*2];
    swprintf(exe,PATH_CAP,L"%ls\\RidgeRacer7Recomp.exe",bin);
    swprintf(command,PATH_CAP*2,L"\"%ls\" \"%ls\"",exe,elf);
    wchar_t logs[PATH_CAP],run_logs[PATH_CAP],out_path[PATH_CAP],err_path[PATH_CAP];
    swprintf(logs,PATH_CAP,L"%ls\\logs",userdata);
    if(!ensure_directory(logs)){fail_message(L"Cannot create logs directory:",logs);return fail_result(4);}
    SYSTEMTIME time;GetSystemTime(&time);
    if(swprintf(run_logs,PATH_CAP,L"%ls\\%04u%02u%02u-%02u%02u%02u-%03u-%lu",logs,
        time.wYear,time.wMonth,time.wDay,time.wHour,time.wMinute,time.wSecond,time.wMilliseconds,GetCurrentProcessId())<0
        ||!CreateDirectoryW(run_logs,NULL)) {
        fail_message(L"Cannot create a new per-run log directory:",logs);return fail_result(4);
    }
    swprintf(out_path,PATH_CAP,L"%ls\\stdout.log",run_logs);swprintf(err_path,PATH_CAP,L"%ls\\stderr.log",run_logs);
    SECURITY_ATTRIBUTES security={sizeof(security),NULL,TRUE};
    HANDLE out=CreateFileW(out_path,GENERIC_WRITE,FILE_SHARE_READ,&security,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);
    HANDLE err=CreateFileW(err_path,GENERIC_WRITE,FILE_SHARE_READ,&security,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);
    HANDLE input=CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&security,OPEN_EXISTING,0,NULL);
    STARTUPINFOEXW startup={0};startup.StartupInfo.cb=sizeof(startup);
    startup.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdOutput=out;startup.StartupInfo.hStdError=err;startup.StartupInfo.hStdInput=input;
    SIZE_T bytes=0;InitializeProcThreadAttributeList(NULL,1,0,&bytes);
    startup.lpAttributeList=(LPPROC_THREAD_ATTRIBUTE_LIST)HeapAlloc(GetProcessHeap(),0,bytes);
    int ready=out!=INVALID_HANDLE_VALUE&&err!=INVALID_HANDLE_VALUE&&input!=INVALID_HANDLE_VALUE;
    int initialized=0;HANDLE inherited[]={input,out,err};
    if(!startup.lpAttributeList)ready=0;
    else if(!InitializeProcThreadAttributeList(startup.lpAttributeList,1,0,&bytes))ready=0;
    else {initialized=1;if(!UpdateProcThreadAttribute(startup.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
        inherited,sizeof(inherited),NULL,NULL))ready=0;}
    PROCESS_INFORMATION process={0};DWORD launch_error=0;
    if(ready&&!CreateProcessW(exe,command,NULL,NULL,TRUE,CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,
        NULL,userdata,&startup.StartupInfo,&process))launch_error=GetLastError();
    if(initialized)DeleteProcThreadAttributeList(startup.lpAttributeList);
    if(startup.lpAttributeList)HeapFree(GetProcessHeap(),0,startup.lpAttributeList);
    if(input!=INVALID_HANDLE_VALUE)CloseHandle(input);if(out!=INVALID_HANDLE_VALUE)CloseHandle(out);
    if(err!=INVALID_HANDLE_VALUE)CloseHandle(err);
    if(!ready||launch_error) {
        swprintf(failure,8192,L"Could not start the native game (Windows error %lu).\n\nLogs: %ls",launch_error,run_logs);
        return fail_result(5);
    }
    CloseHandle(process.hThread);DWORD wait=WaitForSingleObject(process.hProcess,INFINITE),code=1;
    if(wait!=WAIT_OBJECT_0||!GetExitCodeProcess(process.hProcess,&code))code=1;
    CloseHandle(process.hProcess);
    if(code){swprintf(failure,8192,L"The native game exited with code %lu (0x%08lX).\n\nRun logs: %ls",code,code,run_logs);return fail_result((int)code);}
    return 0;
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE previous,PWSTR command,int show) {
    (void)instance;(void)previous;(void)command;(void)show;
    int argc=0;wchar_t** argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(!argv)return fail_result(2);int result=launcher_main(argc,argv);LocalFree(argv);return result;
}
