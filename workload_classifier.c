/*
// workload_classifier.c - Automatic workload classification and intent setting
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include <time.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include "intent_lib.h"

#define MAX_PROCESSES 128
#define SAMPLE_PERIOD_MS 500
#define CLASSIFICATION_PERIOD_SEC 5

// Volatile flag for clean termination
volatile sig_atomic_t keep_running = 1;

// Process statistics structure
typedef struct {
    pid_t pid;
    char comm[64];
    unsigned long prev_utime;
    unsigned long prev_stime;
    unsigned long prev_io_read;
    unsigned long prev_io_write;
    
    // Classification metrics
    double cpu_usage;         // 0-100%
    double io_rate;           // bytes per second
    unsigned int burst_count; // CPU burst count
    double avg_burst_time;    // Average time between CPU bursts (ms)
    double idle_time_pct;     // Percentage of time idle
    
    // Classification result
    enum intent_category current_intent;
    int intent_set;           // Whether intent has been applied
    
    // History data for detecting patterns
    unsigned long samples[10];
    int sample_idx;
    int consecutive_active;
    int consecutive_idle;
} process_stats_t;

// Global variables
process_stats_t processes[MAX_PROCESSES];
int process_count = 0;
pthread_mutex_t processes_mutex = PTHREAD_MUTEX_INITIALIZER;

// Signal handler
void sig_handler(int signo) {
    if (signo == SIGINT || signo == SIGTERM) {
        printf("\nReceived signal %d, cleaning up...\n", signo);
        keep_running = 0;
    }
}

// Helper function to read a line from a file
ssize_t read_line(int fd, char *buf, size_t buf_size) {
    ssize_t total_read = 0;
    ssize_t read_size;
    char ch;
    
    while (total_read < buf_size - 1) {
        read_size = read(fd, &ch, 1);
        if (read_size <= 0) {
            break;
        }
        
        buf[total_read++] = ch;
        if (ch == '\n') {
            break;
        }
    }
    
    buf[total_read] = '\0';
    return total_read;
}

// Read process statistics
int get_process_stats(pid_t pid, unsigned long *utime, unsigned long *stime, 
                      unsigned long *io_read, unsigned long *io_write, char *comm) {
    char path[64];
    char line[1024];
    int fd;
    
    // Read process name
    snprintf(path, sizeof(path), "/proc/%d/comm", pid);
    fd = open(path, O_RDONLY);
    if (fd >= 0) {
        read_line(fd, comm, 64);
        // Remove trailing newline
        char *nl = strchr(comm, '\n');
        if (nl) *nl = '\0';
        close(fd);
    } else {
        strcpy(comm, "unknown");
    }
    
    // Read CPU stats
    snprintf(path, sizeof(path), "/proc/%d/stat", pid);
    fd = open(path, O_RDONLY);
    if (fd < 0) {
        return -1; // Process may have terminated
    }
    
    read_line(fd, line, sizeof(line));
    close(fd);
    
    // Parse stat file for utime and stime (fields 14 and 15)
    char *token;
    char *saveptr;
    int field = 1;
    
    token = strtok_r(line, " ", &saveptr);
    while (token != NULL && field < 16) {
        if (field == 14) {
            *utime = strtoul(token, NULL, 10);
        } else if (field == 15) {
            *stime = strtoul(token, NULL, 10);
        }
        token = strtok_r(NULL, " ", &saveptr);
        field++;
    }
    
    // Read IO stats
    snprintf(path, sizeof(path), "/proc/%d/io", pid);
    fd = open(path, O_RDONLY);
    if (fd >= 0) {
        *io_read = 0;
        *io_write = 0;
        
        while (read_line(fd, line, sizeof(line)) > 0) {
            if (strncmp(line, "read_bytes:", 11) == 0) {
                *io_read = strtoul(line + 11, NULL, 10);
            } else if (strncmp(line, "write_bytes:", 12) == 0) {
                *io_write = strtoul(line + 12, NULL, 10);
            }
        }
        close(fd);
    }
    
    return 0;
}

// Analyze process behavior and classify workload type
enum intent_category classify_workload(process_stats_t *proc) {
    // Default to background for safety
    enum intent_category intent = INTENT_BACKGROUND;
    
    // Check for interactive pattern: short CPU bursts with idle periods
    if (proc->burst_count > 2 && 
        proc->avg_burst_time < 50 && 
        proc->idle_time_pct > 60 && 
        proc->cpu_usage < 30) {
        intent = INTENT_INTERACTIVE;
    }
    // Check for batch processing: high sustained CPU with minimal idle time
    else if (proc->cpu_usage > 70 && 
             proc->idle_time_pct < 20 && 
             proc->io_rate > 1024*10) {  // Some IO activity
        intent = INTENT_BATCH;
    }
    // Check for realtime: consistent CPU usage with predictable patterns
    else if (proc->cpu_usage > 20 && 
             proc->cpu_usage < 80 && 
             proc->burst_count > 0 && 
             proc->avg_burst_time < 100 && 
             proc->idle_time_pct < 40) {
        intent = INTENT_REALTIME;
    }
    // Otherwise it's likely background: low CPU or inconsistent usage
    
    return intent;
}

// Update process list
void update_process_list() {
    DIR *proc_dir;
    struct dirent *entry;
    
    proc_dir = opendir("/proc");
    if (!proc_dir) {
        perror("Failed to open /proc");
        return;
    }
    
    // Lock the process list
    pthread_mutex_lock(&processes_mutex);
    
    // Reset process count
    process_count = 0;
    
    // Scan /proc for processes
    while ((entry = readdir(proc_dir)) != NULL && process_count < MAX_PROCESSES) {
        pid_t pid;
        
        // Only look for directories with numeric names (PIDs)
        if (entry->d_type != DT_DIR) {
            continue;
        }
        
        pid = atoi(entry->d_name);
        if (pid <= 0) {
            continue;
        }
        
        // Skip kernel threads
        char path[64];
        snprintf(path, sizeof(path), "/proc/%d/cmdline", pid);
        int fd = open(path, O_RDONLY);
        if (fd < 0 || read(fd, path, 1) <= 0) {
            if (fd >= 0) close(fd);
            continue;
        }
        close(fd);
        
        // Add process to tracking list
        processes[process_count].pid = pid;
        processes[process_count].prev_utime = 0;
        processes[process_count].prev_stime = 0;
        processes[process_count].prev_io_read = 0;
        processes[process_count].prev_io_write = 0;
        processes[process_count].cpu_usage = 0;
        processes[process_count].io_rate = 0;
        processes[process_count].burst_count = 0;
        processes[process_count].avg_burst_time = 0;
        processes[process_count].idle_time_pct = 0;
        processes[process_count].current_intent = INTENT_BACKGROUND;
        processes[process_count].intent_set = 0;
        processes[process_count].sample_idx = 0;
        processes[process_count].consecutive_active = 0;
        processes[process_count].consecutive_idle = 0;
        
        for (int i = 0; i < 10; i++) {
            processes[process_count].samples[i] = 0;
        }
        
        // Get initial stats
        unsigned long utime, stime, io_read, io_write;
        if (get_process_stats(pid, &utime, &stime, &io_read, &io_write, 
                             processes[process_count].comm) == 0) {
            processes[process_count].prev_utime = utime;
            processes[process_count].prev_stime = stime;
            processes[process_count].prev_io_read = io_read;
            processes[process_count].prev_io_write = io_write;
            process_count++;
        }
    }
    
    closedir(proc_dir);
    
    // Unlock the process list
    pthread_mutex_unlock(&processes_mutex);
}

// Reset intents for processes that are no longer in our list
void clear_old_intents() {
    static pid_t old_pids[MAX_PROCESSES];
    static int old_count = 0;
    int i, j, found;
    
    // Create a temporary array for PIDs to clear
    pid_t to_clear[MAX_PROCESSES];
    int clear_count = 0;
    
    // Find old PIDs that are no longer present
    for (i = 0; i < old_count; i++) {
        found = 0;
        for (j = 0; j < process_count; j++) {
            if (old_pids[i] == processes[j].pid) {
                found = 1;
                break;
            }
        }
        
        if (!found) {
            to_clear[clear_count++] = old_pids[i];
        }
    }
    
    // Clear intents for PIDs that are no longer present
    for (i = 0; i < clear_count; i++) {
        clear_intention(to_clear[i]);
        printf("Cleared intent for exited process %d\n", to_clear[i]);
    }
    
    // Save current PIDs as old PIDs
    old_count = process_count;
    for (i = 0; i < process_count; i++) {
        old_pids[i] = processes[i].pid;
    }
}

// Apply classified intent to process
void apply_intent(process_stats_t *proc) {
    struct intent_declaration intent;
    
    // Don't reapply if intent hasn't changed
    if (proc->intent_set && proc->current_intent == classify_workload(proc)) {
        return;
    }
    
    // Set new intent
    proc->current_intent = classify_workload(proc);
    
    // Configure intent parameters based on classification
    intent.category = proc->current_intent;
    
    switch (proc->current_intent) {
        case INTENT_INTERACTIVE:
            intent.kpi.max_latency_us = 5000;  // 5ms maximum latency
            intent.kpi.deadline_us = 10000;    // 10ms deadline
            intent.kpi.priority_boost = 90;    // High priority boost
            break;
            
        case INTENT_BATCH:
            intent.kpi.max_latency_us = 1000000;  // 1s latency is fine
            intent.kpi.deadline_us = 10000000;    // 10s deadline
            intent.kpi.priority_boost = 40;       // Medium priority boost
            break;
            
        case INTENT_REALTIME:
            intent.kpi.max_latency_us = 1000;    // 1ms maximum latency
            intent.kpi.deadline_us = 5000;       // 5ms deadline
            intent.kpi.priority_boost = 100;     // Maximum priority boost
            break;
            
        case INTENT_BACKGROUND:
        default:
            intent.kpi.max_latency_us = 0;        // No specific latency requirement
            intent.kpi.deadline_us = 0;           // No specific deadline
            intent.kpi.priority_boost = 0;        // No priority boost
            break;
    }
    
    intent.flags = 0;  // No special flags for now
    
    // Apply the intent
    if (declare_intention(proc->pid, &intent) == 0) {
        proc->intent_set = 1;
        printf("Applied %s intent to process %d (%s)\n", 
               proc->current_intent == INTENT_INTERACTIVE ? "INTERACTIVE" :
               proc->current_intent == INTENT_BATCH ? "BATCH" :
               proc->current_intent == INTENT_REALTIME ? "REALTIME" : "BACKGROUND",
               proc->pid, proc->comm);
    }
}

// Main sampling thread
void *sampling_thread(void *arg) {
    struct timespec sleep_time = {0, SAMPLE_PERIOD_MS * 1000000};
    unsigned long jiffies_per_sec = sysconf(_SC_CLK_TCK);
    
    while (keep_running) {
        // Lock the process list
        pthread_mutex_lock(&processes_mutex);
        
        // Sample each process
        for (int i = 0; i < process_count; i++) {
            unsigned long utime, stime, io_read, io_write;
            char comm[64];
            
            if (get_process_stats(processes[i].pid, &utime, &stime, &io_read, &io_write, comm) == 0) {
                // Calculate CPU usage
                unsigned long total_time_diff = (utime + stime) - (processes[i].prev_utime + processes[i].prev_stime);
                double cpu_usage = 100.0 * total_time_diff / jiffies_per_sec / (SAMPLE_PERIOD_MS / 1000.0);
                
                // Calculate IO rate (bytes per second)
                unsigned long io_diff = (io_read + io_write) - (processes[i].prev_io_read + processes[i].prev_io_write);
                double io_rate = io_diff / (SAMPLE_PERIOD_MS / 1000.0);
                
                // Update metrics for classification
                // Consider CPU active if usage is above 5%
                unsigned long is_active = cpu_usage > 5.0 ? 1 : 0;
                
                // Store sample
                processes[i].samples[processes[i].sample_idx] = is_active;
                processes[i].sample_idx = (processes[i].sample_idx + 1) % 10;
                
                // Count bursts - transitions from idle to active
                int burst_count = 0;
                for (int j = 0; j < 9; j++) {
                    if (processes[i].samples[j] == 0 && processes[i].samples[j+1] == 1) {
                        burst_count++;
                    }
                }
                
                // Calculate idle time percentage
                int idle_samples = 0;
                for (int j = 0; j < 10; j++) {
                    if (processes[i].samples[j] == 0) {
                        idle_samples++;
                    }
                }
                
                double idle_time_pct = 100.0 * idle_samples / 10;
                
                // Calculate average burst time (if there are bursts)
                double avg_burst_time = 0;
                if (burst_count > 0) {
                    // Simplification: assume each burst lasts one sample period
                    avg_burst_time = SAMPLE_PERIOD_MS;
                }
                
                // Update process statistics
                processes[i].cpu_usage = cpu_usage;
                processes[i].io_rate = io_rate;
                processes[i].burst_count = burst_count;
                processes[i].avg_burst_time = avg_burst_time;
                processes[i].idle_time_pct = idle_time_pct;
                
                // Store current values for next iteration
                processes[i].prev_utime = utime;
                processes[i].prev_stime = stime;
                processes[i].prev_io_read = io_read;
                processes[i].prev_io_write = io_write;
                
                // Apply the appropriate intent based on classification
                apply_intent(&processes[i]);
            }
        }
        
        // Unlock the process list
        pthread_mutex_unlock(&processes_mutex);
        
        // Sleep until next sample period
        nanosleep(&sleep_time, NULL);
    }
    
    return NULL;
}

// Main function
int main(int argc, char **argv) {
    pthread_t sampler_thread;
    int update_interval = 10; // seconds
    int updates = 0;
    
    // Register signal handlers
    signal(SIGINT, sig_handler);
    signal(SIGTERM, sig_handler);
    
    printf("Workload Classifier starting...\n");
    printf("Press Ctrl+C to exit\n");
    
    // Initialize process list
    update_process_list();
    
    // Start the sampling thread
    pthread_create(&sampler_thread, NULL, sampling_thread, NULL);
    
    // Main loop - periodically refresh process list
    while (keep_running) {
        sleep(update_interval);
        
        if (!keep_running) break;
        
        // Update process list periodically
        update_process_list();
        
        // Clear intents for processes that are no longer in our list
        clear_old_intents();
        
        // Periodically print statistics
        if (++updates % 3 == 0) {
            printf("\n--- Process Classification Summary ---\n");
            pthread_mutex_lock(&processes_mutex);
            
            for (int i = 0; i < process_count; i++) {
                // Only show processes with active intents
                if (processes[i].intent_set) {
                    printf("PID %-6d %-20s Intent: %-12s CPU: %5.1f%% IO: %8.1f KB/s Bursts: %d\n",
                           processes[i].pid, processes[i].comm,
                           processes[i].current_intent == INTENT_INTERACTIVE ? "INTERACTIVE" :
                           processes[i].current_intent == INTENT_BATCH ? "BATCH" :
                           processes[i].current_intent == INTENT_REALTIME ? "REALTIME" : "BACKGROUND",
                           processes[i].cpu_usage,
                           processes[i].io_rate / 1024.0,
                           processes[i].burst_count);
                }
            }
            
            pthread_mutex_unlock(&processes_mutex);
            printf("--------------------------------------\n");
        }
    }
    
    // Wait for sampling thread to finish
    pthread_join(sampler_thread, NULL);
    
    // Clean up - clear all intents
    printf("Cleaning up - clearing all intents...\n");
    for (int i = 0; i < process_count; i++) {
        if (processes[i].intent_set) {
            clear_intention(processes[i].pid);
        }
    }
    
    printf("Workload Classifier terminated.\n");
    return 0;
}
    */

    // workload_classifier_sim.c - Automatic workload classification with simulation support
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include <time.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include "intent_lib.h"

// External functions from intent_simulator.c
extern void print_all_intents(void);

#define MAX_PROCESSES 128
#define SAMPLE_PERIOD_MS 500
#define CLASSIFICATION_PERIOD_SEC 5
#define DEBUG_OUTPUT 1
#define MAX_TEST_FILENAME 256

// Volatile flag for clean termination
volatile sig_atomic_t keep_running = 1;

// Process statistics structure
typedef struct {
    pid_t pid;
    char comm[64];
    unsigned long prev_utime;
    unsigned long prev_stime;
    unsigned long prev_io_read;
    unsigned long prev_io_write;
    
    // Classification metrics
    double cpu_usage;         // 0-100%
    double io_rate;           // bytes per second
    unsigned int burst_count; // CPU burst count
    double avg_burst_time;    // Average time between CPU bursts (ms)
    double idle_time_pct;     // Percentage of time idle
    
    // Classification result
    enum intent_category current_intent;
    int intent_set;           // Whether intent has been applied
    
    // History data for detecting patterns
    unsigned long samples[10];
    int sample_idx;
    int consecutive_active;
    int consecutive_idle;
} process_stats_t;

char test_filename[MAX_TEST_FILENAME] = {0};
process_stats_t test_process;

// Global variables
process_stats_t processes[MAX_PROCESSES];
int process_count = 0;
pthread_mutex_t processes_mutex = PTHREAD_MUTEX_INITIALIZER;

enum intent_category classify_workload(process_stats_t *proc);

// Signal handler
void sig_handler(int signo) {
    if (signo == SIGINT || signo == SIGTERM) {
        printf("\nReceived signal %d, cleaning up...\n", signo);
        keep_running = 0;
    }
}

// Helper function to read a line from a file
ssize_t read_line(int fd, char *buf, size_t buf_size) {
    ssize_t total_read = 0;
    ssize_t read_size;
    char ch;
    
    while (total_read < buf_size - 1) {
        read_size = read(fd, &ch, 1);
        if (read_size <= 0) {
            break;
        }
        
        buf[total_read++] = ch;
        if (ch == '\n') {
            break;
        }
    }
    
    buf[total_read] = '\0';
    return total_read;
}

// Read process statistics
int get_process_stats(pid_t pid, unsigned long *utime, unsigned long *stime, 
                      unsigned long *io_read, unsigned long *io_write, char *comm) {
    char path[64];
    char line[1024];
    int fd;
    
    // Read process name
    snprintf(path, sizeof(path), "/proc/%d/comm", pid);
    fd = open(path, O_RDONLY);
    if (fd >= 0) {
        read_line(fd, comm, 64);
        // Remove trailing newline
        char *nl = strchr(comm, '\n');
        if (nl) *nl = '\0';
        close(fd);
    } else {
        strcpy(comm, "unknown");
    }
    
    // Read CPU stats
    snprintf(path, sizeof(path), "/proc/%d/stat", pid);
    fd = open(path, O_RDONLY);
    if (fd < 0) {
        return -1; // Process may have terminated
    }
    
    read_line(fd, line, sizeof(line));
    close(fd);
    
    // Parse stat file for utime and stime (fields 14 and 15)
    char *token;
    char *saveptr;
    int field = 1;
    
    token = strtok_r(line, " ", &saveptr);
    while (token != NULL && field < 16) {
        if (field == 14) {
            *utime = strtoul(token, NULL, 10);
        } else if (field == 15) {
            *stime = strtoul(token, NULL, 10);
        }
        token = strtok_r(NULL, " ", &saveptr);
        field++;
    }
    
    // Read IO stats
    snprintf(path, sizeof(path), "/proc/%d/io", pid);
    fd = open(path, O_RDONLY);
    if (fd >= 0) {
        *io_read = 0;
        *io_write = 0;
        
        while (read_line(fd, line, sizeof(line)) > 0) {
            if (strncmp(line, "read_bytes:", 11) == 0) {
                *io_read = strtoul(line + 11, NULL, 10);
            } else if (strncmp(line, "write_bytes:", 12) == 0) {
                *io_write = strtoul(line + 12, NULL, 10);
            }
        }
        close(fd);
    } else {
        // If we can't read I/O stats (due to permissions), just set to 0
        *io_read = 0;
        *io_write = 0;
    }
    
    return 0;
}

// Classify workload from a test file (new function)
enum intent_category classify_workload_from_file(const char *filename) {
    FILE *file;
    process_stats_t *proc = &test_process;
    
    // Open the test file
    file = fopen(filename, "r");
    if (!file) {
        perror("Failed to open test file");
        return INTENT_BACKGROUND;
    }
    
    // Reset process stats
    memset(proc, 0, sizeof(process_stats_t));
    
    // Parse file contents
    if (fscanf(file, "comm: %63[^\n]\n", proc->comm) != 1) {
        strcpy(proc->comm, "test_process");
    }
    
    // Read metrics from file
    if (fscanf(file, "cpu_usage: %lf\n", &proc->cpu_usage) != 1) {
        fclose(file);
        return INTENT_BACKGROUND;
    }
    
    // Optional fields, provide defaults if not found
    fscanf(file, "io_rate: %lf\n", &proc->io_rate);
    fscanf(file, "burst_count: %u\n", &proc->burst_count);
    fscanf(file, "avg_burst_time: %lf\n", &proc->avg_burst_time);
    fscanf(file, "idle_time_pct: %lf\n", &proc->idle_time_pct);
    
    fclose(file);
    
    // Classify workload using existing classification logic
    enum intent_category intent = classify_workload(proc);
    
    // Print detailed classification information
    printf("\n--- Workload Classification from File ---\n");
    printf("Process Name: %s\n", proc->comm);
    printf("CPU Usage: %.1f%%\n", proc->cpu_usage);
    printf("I/O Rate: %.1f KB/s\n", proc->io_rate / 1024.0);
    printf("Burst Count: %u\n", proc->burst_count);
    printf("Avg Burst Time: %.1f ms\n", proc->avg_burst_time);
    printf("Idle Time: %.1f%%\n", proc->idle_time_pct);
    printf("Classified Intent: %s\n", 
           intent == INTENT_INTERACTIVE ? "INTERACTIVE" :
           intent == INTENT_BATCH ? "BATCH" :
           intent == INTENT_REALTIME ? "REALTIME" : "BACKGROUND");
    
    return intent;
}

// Existing function for normal workload classification
enum intent_category classify_workload(process_stats_t *proc) {
    // Existing classification logic remains the same
    if (DEBUG_OUTPUT) {
        printf("Debug [%d-%s]: CPU: %.1f%% IO: %.1f KB/s Bursts: %d Burst Time: %.1fms Idle: %.1f%%\n",
               proc->pid, proc->comm,
               proc->cpu_usage, proc->io_rate / 1024.0, 
               proc->burst_count, proc->avg_burst_time, proc->idle_time_pct);
    }
    
    // Default to background for safety
    enum intent_category intent = INTENT_BACKGROUND;
    
    // Check for interactive pattern: short CPU bursts with idle periods
    if (proc->burst_count > 1 && 
        proc->avg_burst_time < 50 && 
        proc->idle_time_pct > 50 && 
        proc->cpu_usage < 30) {
        intent = INTENT_INTERACTIVE;
    }
    // Check for batch processing: high sustained CPU with minimal idle time
    else if (proc->cpu_usage > 60 && 
             proc->idle_time_pct < 30) {
        intent = INTENT_BATCH;
    }
    // Check for realtime: moderate consistent CPU usage with predictable patterns
    else if (proc->cpu_usage > 20 && 
             proc->cpu_usage < 80 && 
             proc->burst_count > 0 && 
             proc->avg_burst_time < 100 && 
             proc->idle_time_pct < 40) {
        intent = INTENT_REALTIME;
    }
    // Otherwise it's likely background: low CPU or inconsistent usage
    
    return intent;
}

// Update process list
void update_process_list() {
    DIR *proc_dir;
    struct dirent *entry;
    
    proc_dir = opendir("/proc");
    if (!proc_dir) {
        perror("Failed to open /proc");
        return;
    }
    
    // Lock the process list
    pthread_mutex_lock(&processes_mutex);
    
    // Create a temporary map of existing processes
    int existing_map[MAX_PROCESSES] = {0};
    int existing_pids[MAX_PROCESSES] = {0};
    int existing_count = 0;
    
    for (int i = 0; i < process_count; i++) {
        existing_pids[i] = processes[i].pid;
        existing_count++;
    }
    
    // Reset process count
    process_count = 0;
    
    // Scan /proc for processes
    while ((entry = readdir(proc_dir)) != NULL && process_count < MAX_PROCESSES) {
        pid_t pid;
        
        // Only look for directories with numeric names (PIDs)
        if (entry->d_type != DT_DIR) {
            continue;
        }
        
        pid = atoi(entry->d_name);
        if (pid <= 0) {
            continue;
        }
        
        // Skip kernel threads
        char path[64];
        snprintf(path, sizeof(path), "/proc/%d/cmdline", pid);
        int fd = open(path, O_RDONLY);
        if (fd < 0 || read(fd, path, 1) <= 0) {
            if (fd >= 0) close(fd);
            continue;
        }
        close(fd);
        
        // Check if process already exists in our tracking list
        int found_idx = -1;
        for (int i = 0; i < existing_count; i++) {
            if (existing_pids[i] == pid) {
                found_idx = i;
                break;
            }
        }
        
        if (found_idx >= 0) {
            // Process already exists, reuse the entry
            existing_map[found_idx] = 1;
            
            // Copy to the current position
            if (found_idx != process_count) {
                memcpy(&processes[process_count], &processes[found_idx], sizeof(process_stats_t));
            }
        } else {
            // New process, initialize entry
            processes[process_count].pid = pid;
            processes[process_count].prev_utime = 0;
            processes[process_count].prev_stime = 0;
            processes[process_count].prev_io_read = 0;
            processes[process_count].prev_io_write = 0;
            processes[process_count].cpu_usage = 0;
            processes[process_count].io_rate = 0;
            processes[process_count].burst_count = 0;
            processes[process_count].avg_burst_time = 0;
            processes[process_count].idle_time_pct = 0;
            processes[process_count].current_intent = INTENT_BACKGROUND;
            processes[process_count].intent_set = 0;
            processes[process_count].sample_idx = 0;
            processes[process_count].consecutive_active = 0;
            processes[process_count].consecutive_idle = 0;
            
            for (int i = 0; i < 10; i++) {
                processes[process_count].samples[i] = 0;
            }
            
            // Get initial stats
            unsigned long utime, stime, io_read, io_write;
            if (get_process_stats(pid, &utime, &stime, &io_read, &io_write, 
                                processes[process_count].comm) == 0) {
                processes[process_count].prev_utime = utime;
                processes[process_count].prev_stime = stime;
                processes[process_count].prev_io_read = io_read;
                processes[process_count].prev_io_write = io_write;
            }
        }
        
        process_count++;
    }
    
    closedir(proc_dir);
    
    // Unlock the process list
    pthread_mutex_unlock(&processes_mutex);
}

// Reset intents for processes that are no longer in our list
void clear_old_intents() {
    static pid_t old_pids[MAX_PROCESSES];
    static int old_count = 0;
    int i, j, found;
    
    // Create a temporary array for PIDs to clear
    pid_t to_clear[MAX_PROCESSES];
    int clear_count = 0;
    
    // Find old PIDs that are no longer present
    for (i = 0; i < old_count; i++) {
        found = 0;
        for (j = 0; j < process_count; j++) {
            if (old_pids[i] == processes[j].pid) {
                found = 1;
                break;
            }
        }
        
        if (!found) {
            to_clear[clear_count++] = old_pids[i];
        }
    }
    
    // Clear intents for PIDs that are no longer present
    for (i = 0; i < clear_count; i++) {
        if (clear_intention(to_clear[i]) == 0) {
            printf("Cleared intent for exited process %d\n", to_clear[i]);
        }
    }
    
    // Save current PIDs as old PIDs
    old_count = process_count;
    for (i = 0; i < process_count; i++) {
        old_pids[i] = processes[i].pid;
    }
}

// Apply classified intent to process
void apply_intent(process_stats_t *proc) {
    struct intent_declaration intent;
    enum intent_category new_intent;
    
    // Get new classification
    new_intent = classify_workload(proc);
    
    // Don't reapply if intent hasn't changed
    if (proc->intent_set && proc->current_intent == new_intent) {
        return;
    }
    
    // Set new intent
    proc->current_intent = new_intent;
    
    // Configure intent parameters based on classification
    intent.category = proc->current_intent;
    
    switch (proc->current_intent) {
        case INTENT_INTERACTIVE:
            intent.kpi.max_latency_us = 5000;  // 5ms maximum latency
            intent.kpi.deadline_us = 10000;    // 10ms deadline
            intent.kpi.priority_boost = 90;    // High priority boost
            break;
            
        case INTENT_BATCH:
            intent.kpi.max_latency_us = 1000000;  // 1s latency is fine
            intent.kpi.deadline_us = 10000000;    // 10s deadline
            intent.kpi.priority_boost = 40;       // Medium priority boost
            break;
            
        case INTENT_REALTIME:
            intent.kpi.max_latency_us = 1000;    // 1ms maximum latency
            intent.kpi.deadline_us = 5000;       // 5ms deadline
            intent.kpi.priority_boost = 100;     // Maximum priority boost
            break;
            
        case INTENT_BACKGROUND:
        default:
            intent.kpi.max_latency_us = 0;        // No specific latency requirement
            intent.kpi.deadline_us = 0;           // No specific deadline
            intent.kpi.priority_boost = 0;        // No priority boost
            break;
    }
    
    intent.flags = 0;  // No special flags for now
    
    // Apply the intent
    if (declare_intention(proc->pid, &intent) == 0) {
        proc->intent_set = 1;
        printf("Applied %s intent to process %d (%s)\n", 
               proc->current_intent == INTENT_INTERACTIVE ? "INTERACTIVE" :
               proc->current_intent == INTENT_BATCH ? "BATCH" :
               proc->current_intent == INTENT_REALTIME ? "REALTIME" : "BACKGROUND",
               proc->pid, proc->comm);
    } else {
        if (errno != EACCES) {  // Don't print errors for permission issues
            printf("Failed to apply intent to process %d (%s): %s\n", 
                   proc->pid, proc->comm, strerror(errno));
        }
    }
}

// Main sampling thread
void *sampling_thread(void *arg) {
    struct timespec sleep_time = {0, SAMPLE_PERIOD_MS * 1000000};
    unsigned long jiffies_per_sec = sysconf(_SC_CLK_TCK);
    
    while (keep_running) {
        // Lock the process list
        pthread_mutex_lock(&processes_mutex);
        
        // Sample each process
        for (int i = 0; i < process_count; i++) {
            unsigned long utime, stime, io_read, io_write;
            char comm[64];
            
            if (get_process_stats(processes[i].pid, &utime, &stime, &io_read, &io_write, comm) == 0) {
                // Calculate CPU usage
                unsigned long total_time_diff = (utime + stime) - (processes[i].prev_utime + processes[i].prev_stime);
                double cpu_usage = 100.0 * total_time_diff / jiffies_per_sec / (SAMPLE_PERIOD_MS / 1000.0);
                
                // Clamp CPU usage to 100% per core
                int cpu_count = (int)sysconf(_SC_NPROCESSORS_ONLN);
                if (cpu_usage > 100.0 * cpu_count) {
                    cpu_usage = 100.0 * cpu_count;
                }
                
                // Calculate IO rate (bytes per second)
                unsigned long io_diff = (io_read + io_write) - (processes[i].prev_io_read + processes[i].prev_io_write);
                double io_rate = io_diff / (SAMPLE_PERIOD_MS / 1000.0);
                
                // Update metrics for classification
                // Consider CPU active if usage is above 5%
                unsigned long is_active = cpu_usage > 5.0 ? 1 : 0;
                
                // Store sample
                processes[i].samples[processes[i].sample_idx] = is_active;
                processes[i].sample_idx = (processes[i].sample_idx + 1) % 10;
                
                // Count bursts - transitions from idle to active
                int burst_count = 0;
                for (int j = 0; j < 9; j++) {
                    int idx = (processes[i].sample_idx + j) % 10;
                    int next_idx = (processes[i].sample_idx + j + 1) % 10;
                    if (processes[i].samples[idx] == 0 && processes[i].samples[next_idx] == 1) {
                        burst_count++;
                    }
                }
                
                // Calculate idle time percentage
                int idle_samples = 0;
                for (int j = 0; j < 10; j++) {
                    if (processes[i].samples[j] == 0) {
                        idle_samples++;
                    }
                }
                
                double idle_time_pct = 100.0 * idle_samples / 10;
                
                // Calculate average burst time (if there are bursts)
                double avg_burst_time = 0;
                if (burst_count > 0) {
                    // Simplification: assume each burst lasts one sample period
                    avg_burst_time = SAMPLE_PERIOD_MS;
                }
                
                // Update process statistics
                processes[i].cpu_usage = cpu_usage;
                processes[i].io_rate = io_rate;
                processes[i].burst_count = burst_count;
                processes[i].avg_burst_time = avg_burst_time;
                processes[i].idle_time_pct = idle_time_pct;
                
                // Store current values for next iteration
                processes[i].prev_utime = utime;
                processes[i].prev_stime = stime;
                processes[i].prev_io_read = io_read;
                processes[i].prev_io_write = io_write;
                
                // Apply the appropriate intent based on classification
                apply_intent(&processes[i]);
            }
        }
        
        // Unlock the process list
        pthread_mutex_unlock(&processes_mutex);
        
        // Sleep until next sample period
        nanosleep(&sleep_time, NULL);
    }
    
    return NULL;
}
void print_process_summary() {
    printf("\n--- Process Classification Summary ---\n");
    pthread_mutex_lock(&processes_mutex);

    int intent_counts[4] = {0};
    for (int i = 0; i < process_count; i++) {
        if (processes[i].intent_set) {
            const char *label = 
                processes[i].current_intent == INTENT_INTERACTIVE ? "INTERACTIVE" :
                processes[i].current_intent == INTENT_BATCH ? "BATCH" :
                processes[i].current_intent == INTENT_REALTIME ? "REALTIME" : "BACKGROUND";
            printf("PID %-6d %-20s Intent: %-12s CPU: %5.1f%% IO: %8.1f KB/s Bursts: %d\n",
                   processes[i].pid, processes[i].comm,
                   label,
                   processes[i].cpu_usage,
                   processes[i].io_rate / 1024.0,
                   processes[i].burst_count);
            intent_counts[processes[i].current_intent]++;
        }
    }

    printf("\nIntent summary: Interactive: %d, Batch: %d, Real-time: %d, Background: %d\n",
           intent_counts[INTENT_INTERACTIVE],
           intent_counts[INTENT_BATCH],
           intent_counts[INTENT_REALTIME],
           intent_counts[INTENT_BACKGROUND]);
    pthread_mutex_unlock(&processes_mutex);

    // Show the simulated intent store contents
    print_all_intents();
}

// void *sampling_thread(void *arg) {
//     struct timespec sleep_time = {0, SAMPLE_PERIOD_MS * 1000000};
//     unsigned long jiffies_per_sec = sysconf(_SC_CLK_TCK);

//     while (keep_running) {
//         pthread_mutex_lock(&processes_mutex);
//         for (int i = 0; i < process_count; i++) {
//             unsigned long utime, stime, io_read, io_write;
//             char comm[64];
//             if (get_process_stats(processes[i].pid,
//                                   &utime, &stime,
//                                   &io_read, &io_write,
//                                   comm) == 0) {
//                 unsigned long total_diff = (utime + stime) -
//                                            (processes[i].prev_utime + processes[i].prev_stime);
//                 double cpu_usage = 100.0 * total_diff / jiffies_per_sec / (SAMPLE_PERIOD_MS/1000.0);
//                 int cores = (int)sysconf(_SC_NPROCESSORS_ONLN);
//                 if (cpu_usage > 100.0 * cores)
//                     cpu_usage = 100.0 * cores;

//                 unsigned long io_diff = (io_read + io_write) -
//                                         (processes[i].prev_io_read + processes[i].prev_io_write);
//                 double io_rate = io_diff / (SAMPLE_PERIOD_MS/1000.0);

//                 unsigned long active = cpu_usage > 5.0 ? 1 : 0;
//                 processes[i].samples[processes[i].sample_idx] = active;
//                 processes[i].sample_idx = (processes[i].sample_idx + 1) % 10;

//                 int burst = 0;
//                 for (int j = 0; j < 9; j++) {
//                     int idx = (processes[i].sample_idx + j) % 10;
//                     int next = (processes[i].sample_idx + j + 1) % 10;
//                     if (processes[i].samples[idx] == 0 && processes[i].samples[next] == 1)
//                         burst++;
//                 }
//                 int idle_samples = 0;
//                 for (int j = 0; j < 10; j++)
//                     if (processes[i].samples[j] == 0)
//                         idle_samples++;
//                 double idle_pct = 100.0 * idle_samples / 10;
//                 double avg_burst = burst ? (double)SAMPLE_PERIOD_MS : 0;

//                 processes[i].cpu_usage = cpu_usage;
//                 processes[i].io_rate = io_rate;
//                 processes[i].burst_count = burst;
//                 processes[i].avg_burst_time = avg_burst;
//                 processes[i].idle_time_pct = idle_pct;

//                 processes[i].prev_utime = utime;
//                 processes[i].prev_stime = stime;
//                 processes[i].prev_io_read = io_read;
//                 processes[i].prev_io_write = io_write;

//                 apply_intent(&processes[i]);
//             }
//         }
//         pthread_mutex_unlock(&processes_mutex);
//         nanosleep(&sleep_time, NULL);
//     }
//     return NULL;
// }

int main(int argc, char **argv) {
    pthread_t tid;

    signal(SIGINT, sig_handler);
    signal(SIGTERM, sig_handler);

    printf("Workload Classifier Simulator starting...\n");

    // Check for test file input
    if (argc > 1) {
        // Use the first argument as the test file
        strncpy(test_filename, argv[1], MAX_TEST_FILENAME - 1);
        test_filename[MAX_TEST_FILENAME - 1] = '\0';
        
        // Classify the test file
        enum intent_category test_intent = classify_workload_from_file(test_filename);
        
        // Optionally apply the intent to a dummy process
        struct intent_declaration intent;
        intent.category = test_intent;
        
        switch (test_intent) {
            case INTENT_INTERACTIVE:
                intent.kpi.max_latency_us = 5000;  // 5ms maximum latency
                intent.kpi.deadline_us = 10000;    // 10ms deadline
                intent.kpi.priority_boost = 90;    // High priority boost
                break;
                
            case INTENT_BATCH:
                intent.kpi.max_latency_us = 1000000;  // 1s latency is fine
                intent.kpi.deadline_us = 10000000;    // 10s deadline
                intent.kpi.priority_boost = 40;       // Medium priority boost
                break;
                
            case INTENT_REALTIME:
                intent.kpi.max_latency_us = 1000;    // 1ms maximum latency
                intent.kpi.deadline_us = 5000;       // 5ms deadline
                intent.kpi.priority_boost = 100;     // Maximum priority boost
                break;
                
            case INTENT_BACKGROUND:
            default:
                intent.kpi.max_latency_us = 0;        // No specific latency requirement
                intent.kpi.deadline_us = 0;           // No specific deadline
                intent.kpi.priority_boost = 0;        // No priority boost
                break;
        }
        
        intent.flags = 0;
        
        // Simulate declaring intent for a dummy process
        declare_intention(getpid(), &intent);
        
        return 0;
    }

    // Existing process monitoring code
    update_process_list();
    pthread_create(&tid, NULL, sampling_thread, NULL);

    while (keep_running) {
        sleep(CLASSIFICATION_PERIOD_SEC);
        if (!keep_running) break;
        update_process_list();
        clear_old_intents();
        print_process_summary();
    }

    pthread_join(tid, NULL);

    // Clear any remaining intents
    pthread_mutex_lock(&processes_mutex);
    for (int i = 0; i < process_count; i++) {
        if (processes[i].intent_set)
            clear_intention(processes[i].pid);
    }
    pthread_mutex_unlock(&processes_mutex);

    printf("Workload Classifier Simulator terminated.\n");
    return 0;
}