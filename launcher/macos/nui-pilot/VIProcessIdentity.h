#ifndef VI_PROCESS_IDENTITY_H
#define VI_PROCESS_IDENTITY_H
#include <stdint.h>
#include <sys/types.h>
// Capture the trusted process's birth stamp immediately after launcher starts it.
// 0 always means unavailable. Never accept a future PID reuse as part of this run.
uint64_t vi_process_birth(pid_t pid);
int vi_same_session_descendant(pid_t candidate, pid_t launcher, uint64_t launcher_birth, const char *expected_real_path);
#endif
