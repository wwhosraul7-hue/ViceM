// Win64 macOS trial helper. Route only the NUI subcommand to the private relay.
// Other known plugin commands go verbatim to sibling vimp.exe, never through a shell.
#define _WIN32_WINNT 0x0601
#define main nui_shim_main
#include "nui_shim_impl.c"
#undef main
#include <wchar.h>
#include <stdint.h>
#include <stdlib.h>

static int forward_legacy(void) {
    wchar_t path[32768];
    DWORD n=GetModuleFileNameW(NULL,path,32768);
    if (!n || n>=32768) return 10;
    wchar_t *file=wcsrchr(path,L'\\');
    if (!file || (size_t)(file-path)+1+9>=32768 || !wcsicmp(file+1,L"vimp.exe")) return 10;
    wcscpy(file+1,L"vimp.exe");
    // argv[0] can be quoted or unquoted, and may contain quoted sections. Leave
    // the original raw argument tail untouched, including spaces/escaped quotes.
    const wchar_t *p=GetCommandLineW();
    int quoted=0;
    while (*p) {
       if (*p==L'"') quoted=!quoted;
       else if (!quoted && (*p==L' ' || *p==L'\t')) break;
       ++p;
    }
    if (quoted) return 11;
    size_t needed=2+wcslen(path)+wcslen(p)+1;
    if (needed>32767) return 11;
    wchar_t *cmd=calloc(needed,sizeof(*cmd));
    if (!cmd) return 12;
    swprintf(cmd,needed,L"\"%ls\"%ls",path,p);
    SetEnvironmentVariableW(L"VIMP_NUI_MAC_BROKER_TOKEN",NULL);
    SetEnvironmentVariableW(L"VIMP_NUI_MAC_BROKER_PORT",NULL);
    SetEnvironmentVariableW(L"VIMP_NUI_HOST",path);
    // Never inherit unrelated handles. Only pass stdin/stdout/stderr set by
    // the invoking launcher; lobby/stream-fetch consume stdout/exit status.
    STARTUPINFOEXW si={0}; PROCESS_INFORMATION pi={0}; DWORD exitCode=13;
    HANDLE pass[3]={0}, dup[3]={0}; SIZE_T used=0, bytes=0;
    const DWORD ids[3]={STD_INPUT_HANDLE,STD_OUTPUT_HANDLE,STD_ERROR_HANDLE};
    DWORD flags=CREATE_NO_WINDOW;
    si.StartupInfo.cb=sizeof(STARTUPINFOW);
    for (unsigned i=0;i<3;++i) {
      HANDLE h=GetStdHandle(ids[i]);
      if (!h || h==INVALID_HANDLE_VALUE) continue;
      if (!DuplicateHandle(GetCurrentProcess(),h,GetCurrentProcess(),&dup[i],0,TRUE,DUPLICATE_SAME_ACCESS)) goto done;
      pass[used++]=dup[i];
    }
    if (used) {
      InitializeProcThreadAttributeList(NULL,1,0,&bytes);
      si.lpAttributeList=HeapAlloc(GetProcessHeap(),0,bytes);
      if (!si.lpAttributeList) goto done;
      if (!InitializeProcThreadAttributeList(si.lpAttributeList,1,0,&bytes)) {
        HeapFree(GetProcessHeap(),0,si.lpAttributeList);si.lpAttributeList=NULL;goto done;
      }
      if (!UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
            pass,used*sizeof(HANDLE),NULL,NULL)) goto done;
      si.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
      si.StartupInfo.hStdInput=dup[0];si.StartupInfo.hStdOutput=dup[1];si.StartupInfo.hStdError=dup[2];
      si.StartupInfo.cb=sizeof(si);flags|=EXTENDED_STARTUPINFO_PRESENT;
    }
    if (!CreateProcessW(path,cmd,NULL,NULL,used!=0,flags,NULL,NULL,&si.StartupInfo,&pi)) goto done;
    if (WaitForSingleObject(pi.hProcess,INFINITE)==WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess,&exitCode);
    CloseHandle(pi.hThread);CloseHandle(pi.hProcess);
done:
    if (si.lpAttributeList) { DeleteProcThreadAttributeList(si.lpAttributeList); HeapFree(GetProcessHeap(),0,si.lpAttributeList); }
    for(unsigned i=0;i<3;++i) if (dup[i]) CloseHandle(dup[i]);
    free(cmd);return (int)exitCode;
}

int wmain(int argc,wchar_t **argv) {
    if(argc<2) return 2;
    if(!wcscmp(argv[1],L"nui")) {
      if(argc!=8 && argc!=9)return 2;
      char fields[9][48]={0}, *converted[9]={"vimp-nui-dispatch.exe"};
      for(int i=1;i<argc;i++){
        size_t len=wcslen(argv[i]);
        if(len>=sizeof fields[i]) return 2;
        for(size_t j=0;j<len;j++){
          if(argv[i][j]>0x7f)return 2;
          fields[i][j]=(char)argv[i][j];
        }
        converted[i]=fields[i];
      }
      return nui_shim_main(argc,converted);
    }
    if(!wcscmp(argv[1],L"servers")||!wcscmp(argv[1],L"play")||!wcscmp(argv[1],L"stream-fetch"))
      return forward_legacy();
    return 2;
}
