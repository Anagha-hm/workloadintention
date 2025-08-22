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