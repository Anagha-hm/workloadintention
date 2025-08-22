// // intent_sched.bpf.c - BPF scheduler for the sched_ext framework
// #include "vmlinux.h"            // your dumped BTF types
// #include <bpf/bpf_helpers.h>    // libbpf helper macros
// #include <bpf/bpf_core_read.h>  // CO-RE helpers
// #include "bpf_sched_ext_helpers.h"


// // Intent categories (must match user-space and kernel module definitions)
// #define INTENT_INTERACTIVE 0
// #define INTENT_BATCH       1
// #define INTENT_REALTIME    2
// #define INTENT_BACKGROUND  3
// #define INTENT_NONE        -1

// // BPF map to store intent data
// struct {
//     __uint(type, BPF_MAP_TYPE_HASH);
//     __uint(max_entries, 10240);
//     __type(key, pid_t);
//     __type(value, int);
// } intent_map SEC(".maps");

// struct {
//     __uint(type, BPF_MAP_TYPE_HASH);
//     __uint(max_entries, 10240);
//     __type(key, pid_t);
//     __type(value, u64);
// } latency_map SEC(".maps");

// // Called when the scheduler is initialized
// SEC("sched_ext/init")
// int scheduler_init(struct sched_ext_init *ctx)
// {
//     bpf_printk("Intent-based scheduler initialized");
//     return 0;
// }

// // Called when a task is newly created
// SEC("sched_ext/task_new")
// int handle_task_new(struct task_struct *task, u64 flags)
// {
//     // Initially enqueue the task with default weight
//     struct sched_ext_task_data local_data = {};
    
//     // Check if the task has declared intent
//     int *category = bpf_map_lookup_elem(&intent_map, &task->pid);
    
//     if (category) {
//         // Adjust weight based on declared intent
//         switch (*category) {
//             case INTENT_INTERACTIVE:
//                 // Lower weight = higher priority in CFS
//                 local_data.weight = 1;  
//                 bpf_printk("Task %d: Interactive (weight=1)", task->pid);
//                 break;
//             case INTENT_REALTIME:
//                 local_data.weight = 2;
//                 bpf_printk("Task %d: Real-time (weight=2)", task->pid);
//                 break;
//             case INTENT_BATCH:
//                 local_data.weight = 5;
//                 bpf_printk("Task %d: Batch (weight=5)", task->pid);
//                 break;
//             case INTENT_BACKGROUND:
//                 local_data.weight = 10;
//                 bpf_printk("Task %d: Background (weight=10)", task->pid);
//                 break;
//             default:
//                 local_data.weight = 3;  // Default weight
//         }
//     } else {
//         // No intent declared, use default weight
//         local_data.weight = 3;
//     }
    
//     bpf_sched_ext_enqueue(task, &local_data, 0);
//     return 0;
// }

// // Called when we need to select the next task to run
// SEC("sched_ext/select_task")
// struct task_struct *select_task(struct sched_ext_select_ctx *ctx)
// {
//     struct task_struct *task;
    
//     task = bpf_sched_ext_get_task(0);
//     if (!task)
//         return NULL;
    
//     // Update stats for interactive tasks to track latency
//     int *category = bpf_map_lookup_elem(&intent_map, &task->pid);
//     if (category && *category == INTENT_INTERACTIVE) {
//         u64 now = bpf_ktime_get_ns();
//         u64 *last_run = bpf_map_lookup_elem(&latency_map, &task->pid);
        
//         if (last_run) {
//             u64 latency = now - *last_run;
//             // Convert to microseconds
//             latency /= 1000;
            
//             // Log if latency exceeds threshold (e.g., 10ms)
//             if (latency > 10000) {
//                 bpf_printk("High latency for task %d: %llu us", task->pid, latency);
//             }
//         }
        
//         // Update last run time
//         bpf_map_update_elem(&latency_map, &task->pid, &now, BPF_ANY);
//     }
    
//     return task;
// }

// // Called when a task becomes runnable
// SEC("sched_ext/enqueue")
// int handle_enqueue(struct task_struct *task, u64 enq_flags)
// {
//     struct sched_ext_task_data local_data = {};
    
//     // Check if the task has declared intent
//     int *category = bpf_map_lookup_elem(&intent_map, &task->pid);
    
//     if (category) {
//         // Adjust weight based on declared intent
//         switch (*category) {
//             case INTENT_INTERACTIVE:
//                 local_data.weight = 1;  // Lower weight = higher priority in CFS
//                 break;
//             case INTENT_REALTIME:
//                 local_data.weight = 2;
//                 break;
//             case INTENT_BATCH:
//                 local_data.weight = 5;
//                 break;
//             case INTENT_BACKGROUND:
//                 local_data.weight = 10;
//                 break;
//             default:
//                 local_data.weight = 3;  // Default weight
//         }
//     } else {
//         // No intent declared, use default weight
//         local_data.weight = 3;
//     }
    
//     bpf_sched_ext_enqueue(task, &local_data, 0);
//     return 0;
// }

// // Called when a task is no longer runnable
// SEC("sched_ext/dequeue")
// int handle_dequeue(struct task_struct *task, u64 deq_flags)
// {
//     bpf_sched_ext_dequeue(task);
//     return 0;
// }

// // Called when a task exits
// SEC("sched_ext/task_dead")
// int handle_task_dead(struct task_struct *task)
// {
//     // Clean up any task-specific data
//     bpf_map_delete_elem(&intent_map, &task->pid);
//     bpf_map_delete_elem(&latency_map, &task->pid);
//     return 0;
// }

// char LICENSE[] SEC("license") = "GPL";

// intent_sched.bpf.c - BPF scheduler for the sched_ext framework
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>
#include "bpf_sched_ext_helpers.h"

// Intent categories (must match user-space and kernel module definitions)
#define INTENT_INTERACTIVE 0
#define INTENT_BATCH       1
#define INTENT_REALTIME    2
#define INTENT_BACKGROUND  3
#define INTENT_NONE        -1

// BPF map to store intent data
struct {
    __uint(type, BPF_MAP_TYPE_HASH);
    __uint(max_entries, 10240);
    __type(key, __u32);  // pid_t
    __type(value, int);
} intent_map SEC(".maps");

struct {
    __uint(type, BPF_MAP_TYPE_HASH);
    __uint(max_entries, 10240);
    __type(key, __u32);  // pid_t
    __type(value, __u64);
} latency_map SEC(".maps");

// Called when the scheduler is initialized
SEC("sched_ext/init")
int scheduler_init(struct sched_ext_init *ctx)
{
    bpf_printk("Intent-based scheduler initialized");
    return 0;
}

// Called when a task is newly created
SEC("sched_ext/task_new")
int handle_task_new(struct task_struct *task, u64 flags)
{
    // Initially enqueue the task with default weight
    struct sched_ext_task_data local_data = {};
    __u32 pid = (__u32)task->pid;
    
    // Check if the task has declared intent
    int *category = bpf_map_lookup_elem(&intent_map, &pid);
    
    if (category) {
        // Adjust weight based on declared intent
        switch (*category) {
            case INTENT_INTERACTIVE:
                // Lower weight = higher priority in CFS
                local_data.weight = 1;  
                bpf_printk("Task %d: Interactive (weight=1)", pid);
                break;
            case INTENT_REALTIME:
                local_data.weight = 2;
                bpf_printk("Task %d: Real-time (weight=2)", pid);
                break;
            case INTENT_BATCH:
                local_data.weight = 5;
                bpf_printk("Task %d: Batch (weight=5)", pid);
                break;
            case INTENT_BACKGROUND:
                local_data.weight = 10;
                bpf_printk("Task %d: Background (weight=10)", pid);
                break;
            default:
                local_data.weight = 3;  // Default weight
        }
    } else {
        // No intent declared, use default weight
        local_data.weight = 3;
    }
    
    bpf_sched_ext_enqueue(task, &local_data, 0);
    return 0;
}

// Called when we need to select the next task to run
SEC("sched_ext/select_task")
struct task_struct *select_task(struct sched_ext_select_ctx *ctx)
{
    struct task_struct *task;
    
    task = bpf_sched_ext_get_task(0);
    if (!task)
        return NULL;
    
    // Update stats for interactive tasks to track latency
    __u32 pid = (__u32)task->pid;
    int *category = bpf_map_lookup_elem(&intent_map, &pid);
    if (category && *category == INTENT_INTERACTIVE) {
        __u64 now = bpf_ktime_get_ns();
        __u64 *last_run = bpf_map_lookup_elem(&latency_map, &pid);
        
        if (last_run) {
            __u64 latency = now - *last_run;
            // Convert to microseconds
            latency /= 1000;
            
            // Log if latency exceeds threshold (e.g., 10ms)
            if (latency > 10000) {
                bpf_printk("High latency for task %d: %llu us", pid, latency);
            }
        }
        
        // Update last run time
        bpf_map_update_elem(&latency_map, &pid, &now, BPF_ANY);
    }
    
    return task;
}

// Called when a task becomes runnable
SEC("sched_ext/enqueue")
int handle_enqueue(struct task_struct *task, u64 enq_flags)
{
    struct sched_ext_task_data local_data = {};
    __u32 pid = (__u32)task->pid;
    
    // Check if the task has declared intent
    int *category = bpf_map_lookup_elem(&intent_map, &pid);
    
    if (category) {
        // Adjust weight based on declared intent
        switch (*category) {
            case INTENT_INTERACTIVE:
                local_data.weight = 1;  // Lower weight = higher priority in CFS
                break;
            case INTENT_REALTIME:
                local_data.weight = 2;
                break;
            case INTENT_BATCH:
                local_data.weight = 5;
                break;
            case INTENT_BACKGROUND:
                local_data.weight = 10;
                break;
            default:
                local_data.weight = 3;  // Default weight
        }
    } else {
        // No intent declared, use default weight
        local_data.weight = 3;
    }
    
    bpf_sched_ext_enqueue(task, &local_data, 0);
    return 0;
}

// Called when a task is no longer runnable
SEC("sched_ext/dequeue")
int handle_dequeue(struct task_struct *task, u64 deq_flags)
{
    bpf_sched_ext_dequeue(task);
    return 0;
}

// Called when a task exits
SEC("sched_ext/task_dead")
int handle_task_dead(struct task_struct *task)
{
    // Clean up any task-specific data
    __u32 pid = (__u32)task->pid;
    bpf_map_delete_elem(&intent_map, &pid);
    bpf_map_delete_elem(&latency_map, &pid);
    return 0;
}

char LICENSE[] SEC("license") = "GPL";