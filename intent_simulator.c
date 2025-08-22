#include <dirent.h>  
// intent_simulator.c - Simulates the intent interface without kernel modifications
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <string.h>
#include <errno.h>
#include <pthread.h>
#include <sys/types.h>
#include <sys/stat.h>
#include "intent_lib.h"

// Simple implementation of intent storage using a file-based approach
#define INTENT_STORE_PATH "/tmp/intent_simulation"

// Structure to represent intention data for a process
typedef struct {
    pid_t pid;
    enum intent_category category;
    struct intent_kpi kpi;
    uint32_t flags;
} stored_intent_t;

// Mutex for thread safety when accessing intent store
static pthread_mutex_t store_mutex = PTHREAD_MUTEX_INITIALIZER;

// Initialize the intent simulation directory
static void init_intent_store() {
    struct stat st = {0};
    
    if (stat(INTENT_STORE_PATH, &st) == -1) {
        mkdir(INTENT_STORE_PATH, 0755);
        printf("[Simulator] Created intent simulation directory: %s\n", INTENT_STORE_PATH);
    }
}

// Save process intent to a file
static int save_intent(pid_t pid, struct intent_declaration *intent) {
    char path[128];
    FILE *fp;
    stored_intent_t stored;
    
    pthread_mutex_lock(&store_mutex);
    
    // Create simulation directory if it doesn't exist
    init_intent_store();
    
    // Create the intent file path
    snprintf(path, sizeof(path), "%s/%d", INTENT_STORE_PATH, pid);
    
    // Open the file for writing
    fp = fopen(path, "w");
    if (!fp) {
        pthread_mutex_unlock(&store_mutex);
        fprintf(stderr, "[Simulator] Failed to open intent file for writing: %s\n", strerror(errno));
        return -1;
    }
    
    // Prepare and write the intent data
    stored.pid = pid;
    stored.category = intent->category;
    memcpy(&stored.kpi, &intent->kpi, sizeof(struct intent_kpi));
    stored.flags = intent->flags;
    
    fwrite(&stored, sizeof(stored_intent_t), 1, fp);
    fclose(fp);
    
    pthread_mutex_unlock(&store_mutex);
    
    printf("[Simulator] Intent saved for PID %d (category: %d)\n", pid, intent->category);
    return 0;
}

// Load intent from a file
static int load_intent(pid_t pid, struct intent_declaration *intent) {
    char path[128];
    FILE *fp;
    stored_intent_t stored;
    size_t read_size;
    
    pthread_mutex_lock(&store_mutex);
    
    // Create the intent file path
    snprintf(path, sizeof(path), "%s/%d", INTENT_STORE_PATH, pid);
    
    // Open the file for reading
    fp = fopen(path, "r");
    if (!fp) {
        pthread_mutex_unlock(&store_mutex);
        return -1; // Not an error, intent simply doesn't exist
    }
    
    // Read the intent data
    read_size = fread(&stored, sizeof(stored_intent_t), 1, fp);
    fclose(fp);
    
    if (read_size != 1) {
        pthread_mutex_unlock(&store_mutex);
        fprintf(stderr, "[Simulator] Failed to read intent file: %s\n", strerror(errno));
        return -1;
    }
    
    // Populate the output intent
    intent->category = stored.category;
    memcpy(&intent->kpi, &stored.kpi, sizeof(struct intent_kpi));
    intent->flags = stored.flags;
    
    pthread_mutex_unlock(&store_mutex);
    
    return 0;
}

// Remove intent file
static int remove_intent(pid_t pid) {
    char path[128];
    int result;
    
    pthread_mutex_lock(&store_mutex);
    
    // Create the intent file path
    snprintf(path, sizeof(path), "%s/%d", INTENT_STORE_PATH, pid);
    
    // Remove the file
    result = unlink(path);
    if (result < 0 && errno != ENOENT) {
        pthread_mutex_unlock(&store_mutex);
        fprintf(stderr, "[Simulator] Failed to remove intent file: %s\n", strerror(errno));
        return -1;
    }
    
    pthread_mutex_unlock(&store_mutex);
    
    if (result == 0) {
        printf("[Simulator] Intent removed for PID %d\n", pid);
    }
    
    return 0;
}

// Replacement for declare_intention function
int declare_intention(pid_t pid, struct intent_declaration *intent) {
    if (!intent) {
        errno = EINVAL;
        return -1;
    }
    
    return save_intent(pid, intent);
}

// Replacement for clear_intention function
int clear_intention(pid_t pid) {
    return remove_intent(pid);
}

// Helper function to get current intent for a process
int get_current_intent(pid_t pid, struct intent_declaration *intent) {
    return load_intent(pid, intent);
}

// Print all currently declared intents
void print_all_intents() {
    DIR *dir;
    struct dirent *entry;
    
    pthread_mutex_lock(&store_mutex);
    
    // Create simulation directory if it doesn't exist
    init_intent_store();
    
    // Open the intent store directory
    dir = opendir(INTENT_STORE_PATH);
    if (!dir) {
        pthread_mutex_unlock(&store_mutex);
        fprintf(stderr, "[Simulator] Failed to open intent store directory: %s\n", strerror(errno));
        return;
    }
    
    printf("\n--- Current Intent Declarations ---\n");
    
    // Iterate through all files in the directory
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_type == DT_REG) {
            pid_t pid = atoi(entry->d_name);
            
            if (pid > 0) {
                struct intent_declaration intent;
                char path[128];
                FILE *fp;
                stored_intent_t stored;
                
                // Create the intent file path
                snprintf(path, sizeof(path), "%s/%s", INTENT_STORE_PATH, entry->d_name);
                
                // Open the file for reading
                fp = fopen(path, "r");
                if (fp) {
                    if (fread(&stored, sizeof(stored_intent_t), 1, fp) == 1) {
                        printf("PID %-6d Intent: %-12s Priority: %d Latency: %llu us Deadline: %llu us\n",
                               stored.pid,
                               stored.category == INTENT_INTERACTIVE ? "INTERACTIVE" :
                               stored.category == INTENT_BATCH ? "BATCH" :
                               stored.category == INTENT_REALTIME ? "REALTIME" : "BACKGROUND",
                               stored.kpi.priority_boost,
                               (unsigned long long)stored.kpi.max_latency_us,
                               (unsigned long long)stored.kpi.deadline_us);
                    }
                    fclose(fp);
                }
            }
        }
    }
    
    printf("--------------------------------\n");
    
    closedir(dir);
    pthread_mutex_unlock(&store_mutex);
}

// Simple test function
void test_simulator() {
    struct intent_declaration intent;
    
    // Clean up any previous test files
    system("rm -rf " INTENT_STORE_PATH);
    
    // Create a test intent
    intent.category = INTENT_INTERACTIVE;
    intent.kpi.max_latency_us = 5000;
    intent.kpi.deadline_us = 10000;
    intent.kpi.priority_boost = 90;
    intent.flags = 0;
    
    // Declare intent for current process
    if (declare_intention(getpid(), &intent) < 0) {
        fprintf(stderr, "Failed to declare intention: %s\n", strerror(errno));
        return;
    }
    
    // Clear the memory
    memset(&intent, 0, sizeof(intent));
    
    // Get the intent back
    if (get_current_intent(getpid(), &intent) < 0) {
        fprintf(stderr, "Failed to get current intent: %s\n", strerror(errno));
        return;
    }
    
    // Print the intent
    printf("Retrieved intent: category=%d, priority=%d\n",
           intent.category, intent.kpi.priority_boost);
    
    // Print all intents
    print_all_intents();
    
    // Clear the intent
    if (clear_intention(getpid()) < 0) {
        fprintf(stderr, "Failed to clear intention: %s\n", strerror(errno));
        return;
    }
    
    printf("Intent simulator test completed successfully.\n");
}

// If compiled as a standalone program, run the test
#ifdef INTENT_SIMULATOR_MAIN
int main() {
    printf("Testing intent simulator...\n");
    test_simulator();
    return 0;
}
#endif