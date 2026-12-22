// Beta prototype: shell-free, no command dispatch, prints no session credential.
#include <winsock2.h>
#include <windows.h>
#include <stdio.h>
#include "WinClientGeometry.h"
#include <string.h>

static unsigned number(const char *t, unsigned long long max, unsigned long long *out) {
    if (!t || !*t || strlen(t) > 20) return 0;
    unsigned long long n=0;
    for (; *t; ++t) {
        unsigned char d = (unsigned char) *t;
        if (d < '0' || d > '9') return 0;
        unsigned val = d - '0';
        if (n > (max - val) / 10) return 0;
        n = n*10 + val;
    }
    *out=n;
    return 1;
}

int main(int argc, char **argv) {
    unsigned long long game, port, pid, hwnd;
    if ((argc != 8 && argc != 9) || strcmp(argv[1],"nui") || strcmp(argv[2],"--port") ||
        strcmp(argv[4],"--hwnd") || strcmp(argv[6],"--pid") ||
        (argc == 9 && strcmp(argv[8], "--surface")) ||
        !number(argv[3],65535,&game) || !game ||
        !number(argv[5],~0ULL,&hwnd) || !number(argv[7],0xffffffffULL,&pid) || !pid) return 2;
    char token[65], control[6];
    DWORD port_len=GetEnvironmentVariableA("VIMP_NUI_MAC_BROKER_PORT",control,sizeof control);
    if (GetEnvironmentVariableA("VIMP_NUI_MAC_BROKER_TOKEN",token,sizeof token)!=64 ||
        strspn(token,"0123456789abcdef")!=64 ||
        (!port_len || port_len>=sizeof control) ||
        !number(control,65535,&port) || !port) return 3;
    WSADATA w;
    if (WSAStartup(MAKEWORD(2,2),&w)) return 4;
    SOCKET s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    struct sockaddr_in a={0};
    a.sin_family=AF_INET; a.sin_port=htons((u_short)port); a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    int code=5;
    if (s!=INVALID_SOCKET && !connect(s,(void*)&a,sizeof a)) {
        char req[144], opt[3];
        VIClientCrop crop;
        int len=snprintf(req,sizeof req,"%s %u\n",token,(unsigned)game);
        if (GetEnvironmentVariableA("VIMP_NUI_MAC_GEOMETRY_V1",opt,sizeof opt)==1 && opt[0]=='1' &&
            vi_measure((HWND)(uintptr_t)hwnd,(DWORD)pid,&crop))
            len=snprintf(req,sizeof req,"%s %u G1 %d %d %d %d %d %d\n",token,(unsigned)game,
                         crop.width,crop.height,crop.left,crop.top,crop.right,crop.bottom);
        SecureZeroMemory(token,sizeof token);
        int off=0;
        for (; off<len;) {
            int n=send(s,req+off,len-off,0);
            if(n<=0) break;
            off+=n;
        }
        SecureZeroMemory(req,sizeof req);
        if (off==len) {
            char ack;
            code=(recv(s,&ack,1,0)==1 && ack==1 && recv(s,&ack,1,0)==0) ? 0 : 6;
        }
    }
    if (s!=INVALID_SOCKET) closesocket(s);
    WSACleanup();
    return code;
}
