#!/bin/bash
# setup.sh - Script to set up the intent-based scheduler project

# Exit on any error
set -e

echo "Setting up intent-based scheduler project..."

# Create necessary files
echo "Creating helper header file..."
cat > helpers_header.h << 'EOF'
/* BPF scheduler extension helpers */
#ifndef __BPF_SCHED_EXT_HELPERS_H
#define __BPF_SCHED_EXT_HELPERS_H

#include <linux/sched.h>
#include <linux/types.h>

/* Scheduler initialization context */
struct sched_ext_init {
    __u32 nr_cpus;
    __u32 pad;
};

/* Scheduler task selection context */
struct sched_ext_select_ctx {
    __u64 cur_deadline;
    __u64 flags;
};

/* Task data structure */
struct sched_ext_task_data {
    __u32 weight;
    __u32 flags;
    __u64 deadline;
    __u64 enqueue_time;
};

/* BPF helper function signatures */
static __always_inline int
bpf_sched_ext_enqueue(struct task_struct *task, 
                      struct sched_ext_task_data *task_data, 
                      unsigned int flags)
{
    return 0;
}

static __always_inline int
bpf_sched_ext_dequeue(struct task_struct *task)
{
    return 0;
}

static __always_inline struct task_struct *
bpf_sched_ext_get_task(unsigned int flags)
{
    return NULL;
}

#endif /* __BPF_SCHED_EXT_HELPERS_H */
EOF

echo "Creating Kbuild file..."
cat > Kbuild << 'EOF'
# Kbuild file for kernel module
obj-m := intent_device.o
EOF

echo "Creating simplified BPF file..."
cat > intent_simple.bpf.c << 'EOF'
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
EOF

echo "Generating vmlinux.h file for BPF CO-RE..."
sudo bpftool btf dump file /sys/kernel/btf/vmlinux format c > vmlinux.h

echo "Building BPF program..."
clang -O2 -g -Wall -I. -I/usr/include/bpf -include vmlinux.h -target bpf -D__TARGET_ARCH_x86_64 -c intent_simple.bpf.c -o intent_simple.bpf.o
bpftool gen skeleton intent_simple.bpf.o > intent_simple.skel.h

echo "Creating simple loader file..."
cat > simple_loader.c << 'EOF'
// simple_loader.c - Basic loader for the simplified BPF program
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include <sys/resource.h>
#include <bpf/libbpf.h>
#include <bpf/bpf.h>
#include "intent_simple.skel.h"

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
    int my_intent = INTENT_INTERACTIVE;
    set_intent(my_pid, my_intent);
    
    // Keep the program running
    while (1) {
        sleep(10);
        printf("Still monitoring... (PID %d)\n", getpid());
    }
    
    return 0;
}
EOF

echo "Building simple loader..."
gcc -Wall -g -I. -o simple_loader simple_loader.c -lbpf

echo "Creating copy of Makefile..."
cat > Makefile.new << 'EOF'
# Makefile for intent-based scheduler

CC = gcc
CLANG = clang
CFLAGS = -Wall -g -I.
BPF_CFLAGS = -O2 -g -Wall

# BPF build flags
BPF_INCLUDES = -I. -I/usr/include/bpf -include vmlinux.h

# User space targets
all: modules libintent.so test_app bpf

# BPF targets - we'll build two versions for flexibility
bpf: bpf_sched_ext_helpers.h intent_simple.bpf.o intent_simple.skel.h simple_loader

# User library
libintent.so: intent_lib.c intent_lib.h
	$(CC) $(CFLAGS) -shared -fPIC -o $@ $<

test_app: test_app.c libintent.so
	$(CC) $(CFLAGS) -o $@ $< -L. -lintent -Wl,-rpath,.

# BPF helpers
bpf_sched_ext_helpers.h:
	cp -f helpers_header.h bpf_sched_ext_helpers.h

# VMLinux header for BPF CO-RE
vmlinux.h:
	sudo bpftool btf dump file /sys/kernel/btf/vmlinux format c > $@

# Build the simplified BPF program
intent_simple.bpf.o: intent_simple.bpf.c vmlinux.h
	$(CLANG) $(BPF_CFLAGS) $(BPF_INCLUDES) -target bpf -D__TARGET_ARCH_x86_64 -c $< -o $@

# Generate skeleton header
intent_simple.skel.h: intent_simple.bpf.o
	bpftool gen skeleton $< > $@

# Build the BPF loader
simple_loader: simple_loader.c intent_simple.skel.h
	$(CC) $(CFLAGS) -o $@ $< -lbpf

# Kernel module
modules:
	$(MAKE) -C /lib/modules/$(shell uname -r)/build M=$(PWD) modules

clean:
	rm -f *.o *.so test_app simple_loader vmlinux.h *.skel.h
	$(MAKE) -C /lib/modules/$(shell uname -r)/build M=$(PWD) clean

# Test run
test_run: all
	@echo "Loading kernel module..."
	sudo insmod intent_device.ko
	sudo chmod 666 /dev/intentsched
	@echo "Running test application..."
	./test_app interactive &
	@sleep 5
	@echo "Cleaning up..."
	sudo rmmod intent_device
	pkill -f test_app

.PHONY: all clean bpf modules test_run
EOF

echo "Setup complete. You can now use the following commands:"
echo "  - To use the updated Makefile: mv Makefile.new Makefile"
echo "  - To build the user library: make libintent.so"
echo "  - To build the test application: make test_app"
echo "  - To build the kernel module: make modules"
echo "  - To build the BPF program: make bpf"
echo "  - To run the simple BPF loader: sudo ./simple_loader"