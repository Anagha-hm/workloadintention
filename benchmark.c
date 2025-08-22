// intent_benchmark.c - Benchmark tool for evaluating intent-based scheduling
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/time.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <signal.h>
#include <time.h>
#include <errno.h>
#include <ctype.h>
#include "intent_lib.h"
#include <math.h>


// Benchmark configuration
#define MAX_WORKLOADS 64
#define MAX_CONCURRENT 16
#define MAX_RUNTIME_SEC 120
#define DEFAULT_ITERATIONS 5
#define WARMUP_ITERATIONS 1
#define RESULT_FILENAME "intent_benchmark_results.csv"

// Workload patterns
enum workload_type {
    WL_INTERACTIVE,    // Bursty, latency-sensitive
    WL_BATCH,          // CPU-intensive, throughput-oriented
    WL_REALTIME,       // Periodic, deadline-sensitive
    WL_BACKGROUND      // Low priority, resource-efficient
};

// Workload configuration
typedef struct {
    enum workload_type type;
    char name[64];
    int priority;
    int duration_ms;
    int iterations;
    int cpu_intensity;  // 0-100
    int io_intensity;   // 0-100
    int memory_usage_mb;
    int burst_frequency_ms;  // For interactive/realtime workloads
    int burst_duration_ms;   // For interactive/realtime workloads
} workload_config_t;

// Benchmark statistics
typedef struct {
    char workload_name[64];
    enum workload_type type;
    int with_intent;
    double avg_latency_us;
    double p95_latency_us;
    double p99_latency_us;
    double max_latency_us;
    double min_latency_us;
    double throughput_ops_sec;
    double cpu_usage_percent;
    double runtime_ms;
    int missed_deadlines;
    int total_operations;
} benchmark_result_t;

// Global variables
volatile sig_atomic_t keep_running = 1;
int verbose = 0;
int use_intents = 1;
int base_iterations = DEFAULT_ITERATIONS;
benchmark_result_t results[MAX_WORKLOADS * 2];  // With and without intents
int result_count = 0;

// Forward declarations
void run_benchmark(workload_config_t *configs, int count);
void *run_workload(void *arg);
void signal_handler(int sig);
void print_results();
void save_results_to_csv();
void generate_workload_configs(workload_config_t *configs, int *count);

// Helper function to get high-resolution time in microseconds
uint64_t get_time_us() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

// Set up the signal handler
void setup_signal_handler() {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = signal_handler;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
}

// Signal handler to terminate gracefully
void signal_handler(int sig) {
    printf("\nReceived signal %d, terminating benchmark...\n", sig);
    keep_running = 0;
}

// Parse command line arguments
void parse_args(int argc, char **argv) {
    int opt;
    
    while ((opt = getopt(argc, argv, "hvni:")) != -1) {
        switch (opt) {
            case 'h':
                printf("Usage: %s [options]\n", argv[0]);
                printf("Options:\n");
                printf("  -h    Show this help message\n");
                printf("  -v    Enable verbose output\n");
                printf("  -n    Don't use intents (baseline measurement)\n");
                printf("  -i N  Set number of iterations (default: %d)\n", DEFAULT_ITERATIONS);
                exit(0);
                break;
            case 'v':
                verbose = 1;
                break;
            case 'n':
                use_intents = 0;
                break;
            case 'i':
                base_iterations = atoi(optarg);
                if (base_iterations <= 0) {
                    base_iterations = DEFAULT_ITERATIONS;
                }
                break;
            default:
                fprintf(stderr, "Try '%s -h' for more information.\n", argv[0]);
                exit(1);
                break;
        }
    }
}

// CPU-bound workload (for batch intent)
void cpu_intensive_work(int intensity, int duration_ms) {
    uint64_t start_time = get_time_us();
    uint64_t end_time = start_time + (duration_ms * 1000);
    uint64_t spin_count = 0;
    uint64_t work_interval = 10000;  // 10ms of work
    uint64_t sleep_interval = work_interval * (100 - intensity) / intensity;
    
    if (intensity >= 100) {
        // Full CPU utilization, no sleep
        while (get_time_us() < end_time && keep_running) {
            // Busy-wait computation to consume CPU
            double result = 0.0;
            for (int i = 0; i < 10000 && keep_running; i++) {
                result += sqrt((double)i);
            }
            spin_count++;
        }
    } else {
        // Partial CPU utilization with sleep periods
        while (get_time_us() < end_time && keep_running) {
            uint64_t work_start = get_time_us();
            
            // Do some CPU-intensive computation
            double result = 0.0;
            while (get_time_us() - work_start < work_interval && keep_running) {
                for (int i = 0; i < 1000; i++) {
                    result += sqrt((double)i);
                }
                spin_count++;
            }
            
            // Sleep for the calculated interval if needed
            if (sleep_interval > 0 && keep_running) {
                usleep(sleep_interval);
            }
        }
    }
    
    if (verbose) {
        printf("CPU work completed: %llu iterations in %ld ms\n", 
               (unsigned long long)spin_count, 
               (long)((get_time_us() - start_time) / 1000));
    }
}

// I/O-bound workload
void io_intensive_work(int intensity, int duration_ms) {
    uint64_t start_time = get_time_us();
    uint64_t end_time = start_time + (duration_ms * 1000);
    char filename[64];
    
    snprintf(filename, sizeof(filename), "/tmp/intent_bench_io_%d.dat", getpid());
    
    while (get_time_us() < end_time && keep_running) {
        FILE *fp = fopen(filename, "w");
        if (fp) {
            // Write some data
            for (int i = 0; i < intensity * 100 && keep_running; i++) {
                fprintf(fp, "Benchmark I/O data line %d: This is some test data for I/O workload simulation.\n", i);
                if (i % 10 == 0) {
                    fflush(fp);  // Force some I/O
                }
            }
            fclose(fp);
            
            // Read it back
            fp = fopen(filename, "r");
            if (fp) {
                char buffer[1024];
                while (fgets(buffer, sizeof(buffer), fp) && keep_running) {
                    // Just reading the data
                }
                fclose(fp);
            }
        }
        
        // Sleep based on intensity
        if (intensity < 100) {
            usleep((100 - intensity) * 1000);
        }
    }
    
    // Clean up
    unlink(filename);
    
    if (verbose) {
        printf("I/O work completed in %ld ms\n", (long)((get_time_us() - start_time) / 1000));
    }
}

// Memory-intensive workload
void memory_intensive_work(int memory_mb, int duration_ms) {
    uint64_t start_time = get_time_us();
    uint64_t end_time = start_time + (duration_ms * 1000);
    
    // Allocate memory
    size_t size = (size_t)memory_mb * 1024 * 1024;
    char *buffer = malloc(size);
    
    if (!buffer) {
        fprintf(stderr, "Failed to allocate %d MB of memory\n", memory_mb);
        return;
    }
    
    // Use the memory by writing to it
    size_t block_size = 4096;
    size_t blocks = size / block_size;
    
    while (get_time_us() < end_time && keep_running) {
        // Write some patterns to memory
        for (size_t i = 0; i < blocks && keep_running; i++) {
            memset(buffer + (i * block_size), (i % 256), block_size);
        }
        
        // Read back and do something with the data to prevent optimization
        uint64_t checksum = 0;
        for (size_t i = 0; i < blocks && keep_running; i++) {
            for (size_t j = 0; j < block_size; j += 64) {
                checksum += buffer[i * block_size + j];
            }
        }
        
        // Prevent compiler optimization by using the result
        if (checksum == 0) {
            buffer[0] = 1;  // This will almost never happen
        }
        
        // Small sleep to not burn 100% CPU
        usleep(1000);
    }
    
    // Clean up
    free(buffer);
    
    if (verbose) {
        printf("Memory work completed in %ld ms\n", (long)((get_time_us() - start_time) / 1000));
    }
}

// Interactive workload simulation (short bursts with idle periods)
void interactive_workload(int burst_duration_ms, int burst_frequency_ms, int cpu_intensity, int duration_ms) {
    uint64_t start_time = get_time_us();
    uint64_t end_time = start_time + (duration_ms * 1000);
    int iterations = 0;
    
    // Calculate latencies for capturing metrics
    uint64_t *latencies = malloc(sizeof(uint64_t) * (duration_ms / burst_frequency_ms + 1));
    int latency_count = 0;
    
    while (get_time_us() < end_time && keep_running) {
        uint64_t request_time = get_time_us();
        
        // Simulate processing a user request (CPU burst)
        cpu_intensive_work(cpu_intensity, burst_duration_ms);
        
        uint64_t response_time = get_time_us();
        uint64_t latency = response_time - request_time;
        
        // Store latency for this iteration
        if (latency_count < (duration_ms / burst_frequency_ms + 1)) {
            latencies[latency_count++] = latency;
        }
        
        iterations++;
        
        // Calculate sleep time for next burst
        uint64_t elapsed = get_time_us() - request_time;
        if (elapsed < burst_frequency_ms * 1000) {
            usleep(burst_frequency_ms * 1000 - elapsed);
        }
    }
    
    // Calculate and print latency statistics
    if (latency_count > 0 && verbose) {
        uint64_t total_latency = 0;
        uint64_t max_latency = 0;
        
        for (int i = 0; i < latency_count; i++) {
            total_latency += latencies[i];
            if (latencies[i] > max_latency) {
                max_latency = latencies[i];
            }
        }
        
        printf("Interactive workload: %d iterations, avg latency: %.2f us, max latency: %llu us\n",
               iterations, 
               (double)total_latency / latency_count,
               (unsigned long long)max_latency);
    }
    
    free(latencies);
    
    if (verbose) {
        printf("Interactive workload completed: %d iterations in %ld ms\n", 
               iterations, (long)((get_time_us() - start_time) / 1000));
    }
}

// Real-time workload simulation (periodic with deadlines)
void realtime_workload(int period_ms, int computation_ms, int cpu_intensity, int duration_ms) {
    uint64_t start_time = get_time_us();
    uint64_t end_time = start_time + (duration_ms * 1000);
    int iterations = 0;
    int missed_deadlines = 0;
    
    // Calculate latencies for capturing metrics
    uint64_t *latencies = malloc(sizeof(uint64_t) * (duration_ms / period_ms + 1));
    int latency_count = 0;
    
    while (get_time_us() < end_time && keep_running) {
        uint64_t cycle_start = get_time_us();
        uint64_t deadline = cycle_start + (period_ms * 1000);
        
        // Do the real-time work
        cpu_intensive_work(cpu_intensity, computation_ms);
        
        uint64_t cycle_end = get_time_us();
        uint64_t latency = cycle_end - cycle_start;
        
        // Store latency for this iteration
        if (latency_count < (duration_ms / period_ms + 1)) {
            latencies[latency_count++] = latency;
        }
        
        // Check if we missed the deadline
        if (cycle_end > deadline) {
            missed_deadlines++;
            if (verbose) {
                printf("Missed deadline: %llu us late\n", 
                       (unsigned long long)(cycle_end - deadline));
            }
        } else {
            // Sleep until next period
            usleep(deadline - cycle_end);
        }
        
        iterations++;
    }
    
    // Calculate and print latency statistics
    if (latency_count > 0 && verbose) {
        uint64_t total_latency = 0;
        uint64_t max_latency = 0;
        
        for (int i = 0; i < latency_count; i++) {
            total_latency += latencies[i];
            if (latencies[i] > max_latency) {
                max_latency = latencies[i];
            }
        }
        
        printf("Realtime workload: %d iterations, %d missed deadlines, avg latency: %.2f us, max latency: %llu us\n",
               iterations, 
               missed_deadlines,
               (double)total_latency / latency_count,
               (unsigned long long)max_latency);
    }
    
    free(latencies);
    
    if (verbose) {
        printf("Realtime workload completed: %d iterations, %d missed deadlines in %ld ms\n", 
               iterations, missed_deadlines, (long)((get_time_us() - start_time) / 1000));
    }
}

// Background workload simulation (low priority, opportunistic)
void background_workload(int cpu_intensity, int io_intensity, int duration_ms) {
    uint64_t start_time = get_time_us();
    uint64_t end_time = start_time + (duration_ms * 1000);
    int iterations = 0;
    
    while (get_time_us() < end_time && keep_running) {
        // Alternate between CPU and I/O work
        if (iterations % 2 == 0) {
            cpu_intensive_work(cpu_intensity, 100);  // 100ms of CPU work
        } else {
            io_intensive_work(io_intensity, 100);    // 100ms of I/O work
        }
        
        iterations++;
        
        // Sleep to be nice to the system
        usleep(10000);  // 10ms sleep
    }
    
    if (verbose) {
        printf("Background workload completed: %d iterations in %ld ms\n", 
               iterations, (long)((get_time_us() - start_time) / 1000));
    }
}

// Run the configured workload
void *run_workload(void *arg) {
    workload_config_t *config = (workload_config_t *)arg;
    uint64_t start_time, end_time;
    int i;
    uint64_t *latencies;
    int latency_idx = 0;
    int operations = 0;
    int missed_deadlines = 0;
    
    // Allocate latency tracking array
    latencies = (uint64_t *)malloc(sizeof(uint64_t) * config->iterations * 1000);
    if (!latencies) {
        fprintf(stderr, "Failed to allocate latency tracking array\n");
        return NULL;
    }
    
    // Declare intent if enabled
    if (use_intents) {
        struct intent_declaration intent;
        
        // Initialize intent structure based on workload type
        switch (config->type) {
            case WL_INTERACTIVE:
                intent.category = INTENT_INTERACTIVE;
                intent.kpi.max_latency_us = 5000;  // 5ms maximum latency
                intent.kpi.deadline_us = 10000;    // 10ms deadline
                intent.kpi.priority_boost = config->priority; 
                break;
                
            case WL_BATCH:
                intent.category = INTENT_BATCH;
                intent.kpi.max_latency_us = 1000000;  // 1s latency is fine
                intent.kpi.deadline_us = 10000000;    // 10s deadline
                intent.kpi.priority_boost = config->priority;
                break;
                
            case WL_REALTIME:
                intent.category = INTENT_REALTIME;
                intent.kpi.max_latency_us = 1000;    // 1ms maximum latency
                intent.kpi.deadline_us = 5000;       // 5ms deadline
                intent.kpi.priority_boost = config->priority;
                break;
                
            case WL_BACKGROUND:
            default:
                intent.category = INTENT_BACKGROUND;
                intent.kpi.max_latency_us = 0;
                intent.kpi.deadline_us = 0;
                intent.kpi.priority_boost = config->priority;
                break;
        }
        
        intent.flags = 0;
        
        // Declare the intent
        if (declare_intention(getpid(), &intent) < 0) {
            fprintf(stderr, "Failed to declare intention: %s\n", strerror(errno));
        } else if (verbose) {
            printf("[%s] Intent declared: category=%d, priority=%d\n", 
                   config->name, intent.category, intent.kpi.priority_boost);
        }
    }
    
    start_time = get_time_us();
    
    // Run the workload based on its type
    for (i = 0; i < config->iterations && keep_running; i++) {
        uint64_t iter_start = get_time_us();
        
        switch (config->type) {
            case WL_INTERACTIVE:
                interactive_workload(
                    config->burst_duration_ms,
                    config->burst_frequency_ms,
                    config->cpu_intensity,
                    config->duration_ms);
                operations += config->duration_ms / config->burst_frequency_ms;
                break;
                
            case WL_BATCH:
                cpu_intensive_work(config->cpu_intensity, config->duration_ms);
                if (config->io_intensity > 0) {
                    io_intensive_work(config->io_intensity, config->duration_ms / 5);
                }
                operations++;
                break;
                
            case WL_REALTIME: {
                uint64_t rt_start = get_time_us();
                int periods = config->duration_ms / config->burst_frequency_ms;
                int local_missed = 0;
                
                realtime_workload(
                    config->burst_frequency_ms,
                    config->burst_duration_ms,
                    config->cpu_intensity,
                    config->duration_ms);
                
                operations += periods;
                
                // Count missed deadlines (simplified)
                uint64_t rt_end = get_time_us();
                uint64_t ideal_time = periods * config->burst_frequency_ms * 1000;
                if (rt_end - rt_start > ideal_time + 10000) {  // 10ms grace period
                    local_missed = (rt_end - rt_start - ideal_time) / 
                                  (config->burst_frequency_ms * 1000) + 1;
                }
                
                missed_deadlines += local_missed;
                break;
            }
                
            case WL_BACKGROUND:
                background_workload(
                    config->cpu_intensity, 
                    config->io_intensity,
                    config->duration_ms);
                operations += config->duration_ms / 100;  // Roughly estimate operations
                break;
        }
        
        uint64_t iter_end = get_time_us();
        uint64_t latency = iter_end - iter_start;
        
        // Record the latency for this iteration
        if (latency_idx < config->iterations * 1000) {
            latencies[latency_idx++] = latency;
        }
    }
    
    end_time = get_time_us();
    
    // Calculate statistics if we have data
    if (latency_idx > 0) {
        // Sort latencies for percentile calculation
        for (i = 0; i < latency_idx - 1; i++) {
            for (int j = i + 1; j < latency_idx; j++) {
                if (latencies[i] > latencies[j]) {
                    uint64_t temp = latencies[i];
                    latencies[i] = latencies[j];
                    latencies[j] = temp;
                }
            }
        }
        
        // Calculate metrics
        double avg_latency = 0;
        for (i = 0; i < latency_idx; i++) {
            avg_latency += latencies[i];
        }
        avg_latency /= latency_idx;
        
        uint64_t min_latency = latencies[0];
        uint64_t max_latency = latencies[latency_idx - 1];
        uint64_t p95_latency = latencies[(int)(latency_idx * 0.95)];
        uint64_t p99_latency = latencies[(int)(latency_idx * 0.99)];
        
        double throughput = operations * 1000000.0 / (end_time - start_time);
        double runtime_ms = (end_time - start_time) / 1000.0;
        
        // Store the results
        if (result_count < MAX_WORKLOADS * 2) {
            benchmark_result_t *result = &results[result_count++];
            
            strncpy(result->workload_name, config->name, sizeof(result->workload_name) - 1);
            result->type = config->type;
            result->with_intent = use_intents;
            result->avg_latency_us = avg_latency;
            result->p95_latency_us = p95_latency;
            result->p99_latency_us = p99_latency;
            result->min_latency_us = min_latency;
            result->max_latency_us = max_latency;
            result->throughput_ops_sec = throughput;
            result->cpu_usage_percent = 0;  // Would need to collect this separately
            result->runtime_ms = runtime_ms;
            result->missed_deadlines = missed_deadlines;
            result->total_operations = operations;
            
            if (verbose) {
                printf("[%s] Results: avg=%.2f us, p95=%.2f us, p99=%.2f us, min=%.2f us, max=%.2f us, "
                       "throughput=%.2f ops/sec, runtime=%.2f ms, missed=%d, ops=%d\n",
                       config->name,
                       avg_latency, (double)p95_latency, (double)p99_latency,
                       (double)min_latency, (double)max_latency,
                       throughput, runtime_ms, missed_deadlines, operations);
            }
        }
    }
    
    // Clean up
    free(latencies);
    
    // Clear the intent
    if (use_intents) {
        clear_intention(getpid());
    }
    
    return NULL;
}

// Generate synthetic workload configurations
void generate_workload_configs(workload_config_t *configs, int *count) {
    int idx = 0;
    
    // Interactive workload - latency sensitive
    workload_config_t interactive = {
        .type = WL_INTERACTIVE,
        .name = "Interactive",
        .priority = 90,
        .duration_ms = 2000,        // 2 seconds per iteration
        .iterations = base_iterations,
        .cpu_intensity = 80,        // 80% CPU during bursts
        .io_intensity = 20,         // 20% I/O during bursts
        .memory_usage_mb = 50,      // 50MB memory
        .burst_frequency_ms = 100,  // 100ms between bursts
        .burst_duration_ms = 20     // 20ms per burst
    };
    configs[idx++] = interactive;
    
    // Batch workload - high throughput
    workload_config_t batch = {
        .type = WL_BATCH,
        .name = "Batch",
        .priority = 50,
        .duration_ms = 5000,        // 5 seconds per iteration
        .iterations = base_iterations,
        .cpu_intensity = 100,       // 100% CPU
        .io_intensity = 30,         // 30% I/O
        .memory_usage_mb = 200,     // 200MB memory
        .burst_frequency_ms = 0,    // N/A
        .burst_duration_ms = 0      // N/A
    };
    configs[idx++] = batch;
    
    // Realtime workload - deadline sensitive
    workload_config_t realtime = {
        .type = WL_REALTIME,
        .name = "Realtime",
        .priority = 99,
        .duration_ms = 3000,        // 3 seconds per iteration
        .iterations = base_iterations,
        .cpu_intensity = 60,        // 60% CPU during processing
        .io_intensity = 10,         // 10% I/O
        .memory_usage_mb = 100,     // 100MB memory
        .burst_frequency_ms = 50,   // 50ms between periodic tasks
        .burst_duration_ms = 10     // 10ms of work per period
    };
    configs[idx++] = realtime;
    
    // Background workload - low priority
    workload_config_t background = {
        .type = WL_BACKGROUND,
        .name = "Background",
        .priority = 10,
        .duration_ms = 4000,        // 4 seconds per iteration
        .iterations = base_iterations,
        .cpu_intensity = 30,        // 30% CPU utilization
        .io_intensity = 60,         // 60% I/O (more I/O focused)
        .memory_usage_mb = 150,     // 150MB memory
        .burst_frequency_ms = 500,  // 500ms between activities
        .burst_duration_ms = 100    // 100ms per activity
    };
    configs[idx++] = background;
    
    // Mixed workload - interactive + batch
    workload_config_t mixed_ib = {
        .type = WL_INTERACTIVE,
        .name = "Interactive+Batch",
        .priority = 70,
        .duration_ms = 3000,        // 3 seconds per iteration
        .iterations = base_iterations,
        .cpu_intensity = 90,        // 90% CPU during bursts
        .io_intensity = 40,         // 40% I/O
        .memory_usage_mb = 120,     // 120MB memory
        .burst_frequency_ms = 80,   // 80ms between bursts
        .burst_duration_ms = 30     // 30ms per burst
    };
    configs[idx++] = mixed_ib;
    
    // Mixed workload - realtime + background
    workload_config_t mixed_rb = {
        .type = WL_REALTIME,
        .name = "Realtime+Background",
        .priority = 80,
        .duration_ms = 2500,        // 2.5 seconds per iteration
        .iterations = base_iterations,
        .cpu_intensity = 50,        // 50% CPU during processing
        .io_intensity = 50,         // 50% I/O
        .memory_usage_mb = 120,     // 120MB memory
        .burst_frequency_ms = 60,   // 60ms between periodic tasks
        .burst_duration_ms = 15     // 15ms of work per period
    };
    configs[idx++] = mixed_rb;
    
    *count = idx;
}

void run_benchmark(workload_config_t *configs, int count) {
    pthread_t threads[MAX_CONCURRENT];
    int active_threads = 0;

    printf("Starting benchmark with %d workload configurations\n", count);
    printf("Intent scheduling: %s\n\n", use_intents ? "ENABLED" : "DISABLED");

    for (int i = 0; i < count && keep_running; i++) {
        // If we’ve hit our max concurrency, wait for one to finish.
        while (active_threads >= MAX_CONCURRENT) {
            pthread_join(threads[--active_threads], NULL);
        }

        printf("Running workload: %s (%s) priority=%d\n",
               configs[i].name,
               configs[i].type == WL_INTERACTIVE ? "Interactive" :
               configs[i].type == WL_BATCH       ? "Batch" :
               configs[i].type == WL_REALTIME    ? "Realtime" : "Background",
               configs[i].priority);

        // Spawn a thread to run this workload
        pthread_create(&threads[active_threads++], NULL, run_workload, &configs[i]);
    }

    // Wait for any remaining threads to finish
    while (active_threads > 0) {
        pthread_join(threads[--active_threads], NULL);
    }

    printf("\nBenchmark with intents %s completed.\n\n",
           use_intents ? "ENABLED" : "DISABLED");
}

// Print the collected benchmark results
void print_results() {
    printf("\n-------------------- Benchmark Results --------------------\n");
    printf("%-30s %-10s %-10s %-12s %-12s %-12s %-12s %-12s %-15s %-10s %-10s %-10s\n",
           "Workload", "Type", "Intent", "Avg Lat (us)", "P95 Lat (us)", "P99 Lat (us)",
           "Min Lat (us)", "Max Lat (us)", "Throughput (ops/sec)", "Runtime (ms)",
           "Missed", "Operations");
    printf("----------------------------------------------------------"
           "----------------------------------------------------------\n");
    
    for (int i = 0; i < result_count; i++) {
        printf("%-30s %-10s %-10s %-12.2f %-12.2f %-12.2f %-12.2f %-12.2f %-15.2f %-10.2f %-10d %-10d\n",
               results[i].workload_name,
               results[i].type == WL_INTERACTIVE ? "Interactive" :
               results[i].type == WL_BATCH ? "Batch" :
               results[i].type == WL_REALTIME ? "Realtime" : "Background",
               results[i].with_intent ? "Yes" : "No",
               results[i].avg_latency_us,
               results[i].p95_latency_us,
               results[i].p99_latency_us,
               results[i].min_latency_us,
               results[i].max_latency_us,
               results[i].throughput_ops_sec,
               results[i].runtime_ms,
               results[i].missed_deadlines,
               results[i].total_operations);
    }
    printf("----------------------------------------------------------"
           "----------------------------------------------------------\n");
}

// Save the benchmark results to a CSV file
void save_results_to_csv() {
    FILE *fp = fopen(RESULT_FILENAME, "w");
    if (!fp) {
        perror("Failed to open result file for writing");
        return;
    }
    
    fprintf(fp, "Workload,Type,Intent,Avg Latency (us),P95 Latency (us),P99 Latency (us),"
          "Min Latency (us),Max Latency (us),Throughput (ops/sec),Runtime (ms),"
          "Missed Deadlines,Total Operations\n");
    
    for (int i = 0; i < result_count; i++) {
        fprintf(fp, "%s,%s,%s,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%d,%d\n",
               results[i].workload_name,
               results[i].type == WL_INTERACTIVE ? "Interactive" :
               results[i].type == WL_BATCH ? "Batch" :
               results[i].type == WL_REALTIME ? "Realtime" : "Background",
               results[i].with_intent ? "Yes" : "No",
               results[i].avg_latency_us,
               results[i].p95_latency_us,
               results[i].p99_latency_us,
               results[i].min_latency_us,
               results[i].max_latency_us,
               results[i].throughput_ops_sec,
               results[i].runtime_ms,
               results[i].missed_deadlines,
               results[i].total_operations);
    }
    
    fclose(fp);
    printf("Results saved to %s\n", RESULT_FILENAME);
}

int main(int argc, char *argv[]) {
    parse_args(argc, argv);
    setup_signal_handler();
    
    workload_config_t workload_configs[MAX_WORKLOADS];
    int num_workloads;
    generate_workload_configs(workload_configs, &num_workloads);
    
    // Run benchmark with intents enabled
    use_intents = 1;
    result_count = 0;
    run_benchmark(workload_configs, num_workloads);
    
    // Run benchmark without intents (baseline)
    use_intents = 0;
    run_benchmark(workload_configs, num_workloads);
    
    print_results();
    save_results_to_csv();
    
    return 0;
}
