#ifndef VI_WIN_CLIENT_GEOMETRY_H
#define VI_WIN_CLIENT_GEOMETRY_H
#include <windows.h>
#include <stdint.h>
typedef struct { int width,height,left,top,right,bottom; } VIClientCrop;
static int vi_owner(HWND h,DWORD p) {
    DWORD actual=0;
    return h && p && IsWindow(h) && GetWindowThreadProcessId(h,&actual) && actual==p &&
           GetAncestor(h,GA_ROOT)==h && IsWindowVisible(h) && !IsIconic(h);
}
static int vi_measure_once(HWND h,DWORD p,VIClientCrop *out) {
    RECT a,b,c;
    if (!vi_owner(h,p) || !GetWindowRect(h,&a) || !GetClientRect(h,&c)) return 0;
    POINT tl={c.left,c.top}, br={c.right,c.bottom};
    if(!ClientToScreen(h,&tl) || !ClientToScreen(h,&br) || !GetWindowRect(h,&b) ||
       !EqualRect(&a,&b) || !vi_owner(h,p)) return 0;
    int64_t w=(int64_t)a.right-a.left, ht=(int64_t)a.bottom-a.top;
    int64_t l=(int64_t)tl.x-a.left,t=(int64_t)tl.y-a.top,r=(int64_t)a.right-br.x,d=(int64_t)a.bottom-br.y;
    if(w<64||ht<64||w>32768||ht>32768||l<0||r<0||d<0||t<0||w-l-r<64||ht-t-d<64) return 0;
    *out=(VIClientCrop){(int)w,(int)ht,(int)l,(int)t,(int)r,(int)d}; return 1;
}
static int vi_measure(HWND h,DWORD p,VIClientCrop *out) {
    VIClientCrop a,b;
    HMODULE user=GetModuleHandleW(L"user32.dll");
    /* A missing API means we cannot ensure that outer and client use the same DPI context. */
    typedef HANDLE (WINAPI *GetCtx)(HWND);
    typedef HANDLE (WINAPI *SetCtx)(HANDLE);
    GetCtx get=(GetCtx)(void *)GetProcAddress(user,"GetWindowDpiAwarenessContext");
    SetCtx set=(SetCtx)(void *)GetProcAddress(user,"SetThreadDpiAwarenessContext");
    if(!get||!set||!vi_owner(h,p)) return 0;
    HANDLE ctx=get(h), old=ctx ? set(ctx):NULL;
    if(!old) return 0;
    int ok=vi_measure_once(h,p,&a)&&vi_measure_once(h,p,&b)&&
           a.width==b.width&&a.height==b.height&&a.top==b.top&&a.bottom==b.bottom&&a.left==b.left&&a.right==b.right;
    if(!set(old)||!ok) return 0;
    *out=a; return 1;
}
#endif
