// simple_loader.c - Basic loader for the simplified BPF program
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include <sys/resource.h>
#include <bpf/libbpf.h>
#include <bpf/bpf.h>
#include "intent_simple.skel.h"

#define INTENT_INTERACTIVE 0
#define INTENT_BATCH       1
#define INTENT_REALTIME    2
#define INTENT_BACKGROUND  3

static struct intent_simple_bpf *skel = NULL;

void cleanup(void) {
    printf("Cleaning up...\n");
    if (skel)
        intent_simple_bpf__destroy(skel);
}

void sig_handler(int sig) {
    cleanup();
    exit(0);
}

// Helper function to set the intent for a process in the BPF map
int set_intent(int pid, int category) {
    int map_fd;
    int ret;
    
    if (!skel || !skel->maps.intent_map) {
        fprintf(stderr, "BPF program not loaded\n");
        return -1;
    }
    
    map_fd = bpf_map__fd(skel->maps.intent_map);
    if (map_fd < 0) {
        fprintf(stderr, "Failed to get map fd\n");
        return -1;
    }
    
    ret = bpf_map_update_elem(map_fd, &pid, &category, BPF_ANY);
    if (ret < 0) {
        perror("Failed to update map");
        return -1;
    }
    
    printf("Set intent for PID %d to category %d\n", pid, category);
    return 0;
}

int main(int argc, char **argv) {
    int err;
    
    // Register signal handlers for clean exit
    signal(SIGINT, sig_handler);
    signal(SIGTERM, sig_handler);
    
    // Increase rlimit for locked memory
    struct rlimit rlim = {
        .rlim_cur = RLIM_INFINITY,
        .rlim_max = RLIM_INFINITY,
    };
    
    err = setrlimit(RLIMIT_MEMLOCK, &rlim);
    if (err) {
        perror("Failed to increase RLIMIT_MEMLOCK");
        return 1;
    }
    
    // Load and verify BPF program
    skel = intent_simple_bpf__open_and_load();
    if (!skel) {
        fprintf(stderr, "Failed to open and load BPF skeleton\n");
        return 1;
    }
    
    // Attach the BPF program
    err = intent_simple_bpf__attach(skel);
    if (err) {
        fprintf(stderr, "Failed to attach BPF program: %d\n", err);
        cleanup();
        return 1;
    }
    
    printf("BPF program loaded and attached successfully!\n");
    printf("Run processes with declared intents and watch kernel logs.\n");
    printf("Press Ctrl+C to exit.\n");
    
    // For demo, set intent for our own PID
    int my_pid = getpid();
    int my_intent = INTENT_BATCH;
    set_intent(my_pid, my_intent);
    
    // Keep the program running
    while (1) {
        sleep(10);
        printf("Still monitoring... (PID %d)\n", getpid());
    }
    
    return 0;
}