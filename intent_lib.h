// intent_lib.h - User-space API for declaring intentions
#ifndef INTENT_LIB_H
#define INTENT_LIB_H

#include <stdint.h>

// Intention categories
enum intent_category {
    INTENT_INTERACTIVE = 0,
    INTENT_BATCH = 1,
    INTENT_REALTIME = 2,
    INTENT_BACKGROUND = 3
};

// KPI structure
struct intent_kpi {
    uint64_t max_latency_us;     // Maximum acceptable input latency (microseconds)
    uint64_t deadline_us;        // Execution deadline (microseconds)
    uint32_t priority_boost;     // Priority boost factor (0-100)
};

// Main intent declaration structure
struct intent_declaration {
    enum intent_category category;
    struct intent_kpi kpi;
    uint32_t flags;              // Additional flags for future extensions
};

// Main API function
int declare_intention(pid_t pid, struct intent_declaration *intent);

// Clear intention
int clear_intention(pid_t pid);

#endif /* INTENT_LIB_H */