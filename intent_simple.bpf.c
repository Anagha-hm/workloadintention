// intent_simple.bpf.c - Simplified BPF scheduler for demonstration
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>

// Intent categories 
#define INTENT_INTERACTIVE 0
#define INTENT_BATCH       1
#define INTENT_REALTIME    2
#define INTENT_BACKGROUND  3

// BPF map to store intent data
struct {
    __uint(type, BPF_MAP_TYPE_HASH);
    __uint(max_entries, 10240);
    __type(key, __u32);  // pid_t
    __type(value, int);
} intent_map SEC(".maps");

// A simple tracepoint program to demonstrate BPF functionality
SEC("tp/syscalls/sys_enter_execve")
int handle_exec(void *ctx) {
    __u64 pid_tgid = bpf_get_current_pid_tgid();
    __u32 pid = pid_tgid >> 32;
    __u32 tgid = (__u32)pid_tgid;
    
    bpf_printk("Execve called by PID %d (TGID %d)", pid, tgid);
    
    // Check if this process has a declared intent
    int *category = bpf_map_lookup_elem(&intent_map, &tgid);
    if (category) {
        switch (*category) {
            case INTENT_INTERACTIVE:
                bpf_printk("Process %d has INTERACTIVE intent", tgid);
                break;
            case INTENT_REALTIME:
                bpf_printk("Process %d has REALTIME intent", tgid);
                break;
            case INTENT_BATCH:
                bpf_printk("Process %d has BATCH intent", tgid);
                break;
            case INTENT_BACKGROUND:
                bpf_printk("Process %d has BACKGROUND intent", tgid);
                break;
        }
    }
    
    return 0;
}

char LICENSE[] SEC("license") = "GPL";