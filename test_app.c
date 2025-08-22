// test_app.c - Example application to demonstrate intent declaration
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include "intent_lib.h"

volatile sig_atomic_t keep_running = 1;

void sig_handler(int signo) {
    if (signo == SIGINT)
        keep_running = 0;
}

void interactive_workload() {
    printf("[%d] Running as an interactive workload\n", getpid());
    
    struct intent_declaration intent = {
        .category = INTENT_INTERACTIVE,
        .kpi = {
            .max_latency_us = 5000,  // 5ms maximum acceptable latency
            .priority_boost = 100
        }
    };
    
    if (declare_intention(getpid(), &intent) < 0) {
        perror("Failed to declare interactive intent");
        return;
    }
    
    // Simulate interactive workload with periodic bursts
    while (keep_running) {
        // Simulate user input processing
        usleep(10000);  // 10ms sleep (simulating waiting for input)
        
        // Process the "input" - short CPU burst
        for (volatile int i = 0; i < 1000000; i++);
    }
    
    clear_intention(getpid());
}

void background_workload() {
    printf("[%d] Running as a background workload\n", getpid());
    
    struct intent_declaration intent = {
        .category = INTENT_BACKGROUND,
        .kpi = {
            .priority_boost = 0  // No priority boost
        }
    };
    
    if (declare_intention(getpid(), &intent) < 0) {
        perror("Failed to declare background intent");
        return;
    }
    
    // Simulate continuous background processing
    while (keep_running) {
        // Continuous CPU work
        for (volatile int i = 0; i < 10000000; i++);
    }
    
    clear_intention(getpid());
}

void batch_workload() {
    printf("[%d] Running as a batch workload\n", getpid());
    
    struct intent_declaration intent = {
        .category = INTENT_BATCH,
        .kpi = {
            .deadline_us = 5000000,  // 5s deadline
            .priority_boost = 30
        }
    };
    
    if (declare_intention(getpid(), &intent) < 0) {
        perror("Failed to declare batch intent");
        return;
    }
    
    // Simulate batch processing
    while (keep_running) {
        // Heavy CPU work in batches
        for (volatile int i = 0; i < 100000000; i++);
        
        // Brief pause between batches
        usleep(100000);  // 100ms pause
    }
    
    clear_intention(getpid());
}

int main(int argc, char **argv) {
    if (argc != 2) {
        printf("Usage: %s <workload_type>\n", argv[0]);
        printf("  workload_type: interactive, background, batch\n");
        return 1;
    }
    
    signal(SIGINT, sig_handler);
    
    if (strcmp(argv[1], "interactive") == 0) {
        interactive_workload();
    } else if (strcmp(argv[1], "background") == 0) {
        background_workload();
    } else if (strcmp(argv[1], "batch") == 0) {
        batch_workload();
    } else {
        printf("Unknown workload type: %s\n", argv[1]);
        return 1;
    }
    
    return 0;
}