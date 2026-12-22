#include "VIProcessIdentity.h"
#include <libproc.h>
#include <sys/proc_info.h>
#include <unistd.h>
#include <stdlib.h>
#include <stdbool.h>
#include <limits.h>
#include <string.h>
static bool snapshot(pid_t pid, struct proc_bsdinfo *v) {
    return pid > 1 && proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, v, (int)sizeof(*v)) == (int)sizeof(*v)
        && v->pbi_pid == (uint32_t)pid && v->pbi_uid == getuid() && v->pbi_ruid == getuid();
}
static uint64_t birth(const struct proc_bsdinfo *v) {
    return v->pbi_start_tvsec * UINT64_C(1000000) + v->pbi_start_tvusec;
}
uint64_t vi_process_birth(pid_t pid) {
    struct proc_bsdinfo v; return snapshot(pid,&v) ? birth(&v) : 0;
}
int vi_same_session_descendant(pid_t candidate,pid_t launcher,uint64_t launcher_birth,const char *expected_real_path) {
    if (candidate <= 1 || launcher <= 1 || candidate==launcher || launcher_birth==0 ||
        !expected_real_path || expected_real_path[0]!='/') return 0;
    const uint64_t original=vi_process_birth(candidate);
    if(!original || original<launcher_birth || vi_process_birth(launcher)!=launcher_birth) return 0;
    char exe[PROC_PIDPATHINFO_MAXSIZE], real_exe[PATH_MAX], real_expected[PATH_MAX];
    if(proc_pidpath(candidate,exe,sizeof(exe))<=0 || !realpath(exe,real_exe) ||
       !realpath(expected_real_path,real_expected) || strcmp(real_exe,real_expected)) return 0;
    pid_t cur=candidate;
    uint64_t child_birth=original;
    for(unsigned hops=0;hops<64;hops++){
        struct proc_bsdinfo v;
        if(!snapshot(cur,&v) || birth(&v)>child_birth) return 0;
        if(cur==launcher) return birth(&v)==launcher_birth && vi_process_birth(candidate)==original;
        child_birth=birth(&v);
        if(v.pbi_ppid<2 || v.pbi_ppid==v.pbi_pid) return 0;
        cur=(pid_t)v.pbi_ppid;
    }
    return 0;
}
