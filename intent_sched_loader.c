// intent_sched_loader.c - User-space program to load the BPF scheduler
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/resource.h>
#include <bpf/libbpf.h>
#include <bpf/bpf.h>
#include <sched.h>
#include <signal.h>
#include <time.h>
#include "intent_sched.skel.h"

struct intent_sched_bpf *skel = NULL;

static void cleanup(void) {
    if (skel) {
        // Disable our scheduler if it's active
        if (skel->links.scheduler_init) {
            system("echo 0 > /sys/kernel/sched_ext/enabled");
        }
        intent_sched_bpf__destroy(skel);
    }
}

static void sig_handler(int sig) {
    cleanup();
    exit(0);
}

int main(int argc, char **argv) {
    int err;
    
    // Set up signal handlers for graceful exit
    signal(SIGINT, sig_handler);
    signal(SIGTERM, sig_handler);
    
    // Increase resource limits for locked memory
    struct rlimit rlim = {
        .rlim_cur = RLIM_INFINITY,
        .rlim_max = RLIM_INFINITY,
    };
    
    err = setrlimit(RLIMIT_MEMLOCK, &rlim);
    if (err) {
        perror("Failed to increase RLIMIT_MEMLOCK");
        return 1;
    }
    
    // Load and verify BPF application
    skel = intent_sched_bpf__open_and_load();
    if (!skel) {
        fprintf(stderr, "Failed to open and load BPF skeleton\n");
        return 1;
    }
    
    // Ensure sched_ext module is loaded
    system("modprobe sched_ext");
    
    // Ensure we're not already running a scheduler
    system("echo 0 > /sys/kernel/sched_ext/enabled");
    
    // Attach the scheduler
    err = intent_sched_bpf__attach(skel);
    if (err) {
        fprintf(stderr, "Failed to attach BPF skeleton\n");
        cleanup();
        return 1;
    }
    
    // Enable our scheduler
    system("echo 1 > /sys/kernel/sched_ext/enabled");
    
    printf("Intent-based scheduler loaded and enabled.\n");
    printf("Press Ctrl+C to exit and disable the scheduler.\n");
    
    // Keep the program running
    while (1) {
        sleep(1);
    }
    
    return 0;
}