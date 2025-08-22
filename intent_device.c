// intent_device.c - Kernel module for intent device driver
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/device.h>
#include <linux/mutex.h>
#include <linux/hashtable.h>

#define DEVICE_NAME "intentsched"
#define CLASS_NAME "intent"

#define INTENT_DECLARE_CMD 0x1001
#define INTENT_CLEAR_CMD 0x1002

// Intent categories (must match user-space definitions)
enum intent_category {
    INTENT_INTERACTIVE = 0,
    INTENT_BATCH = 1,
    INTENT_REALTIME = 2,
    INTENT_BACKGROUND = 3
};

// KPI structure
struct intent_kpi {
    uint64_t max_latency_us;
    uint64_t deadline_us;
    uint32_t priority_boost;
};

// Main intent declaration structure
struct intent_declaration {
    enum intent_category category;
    struct intent_kpi kpi;
    uint32_t flags;
};

struct intent_ioctl_data {
    pid_t pid;
    struct intent_declaration intent;
};

// Hash table entry for storing intent data
struct intent_entry {
    pid_t pid;
    struct intent_declaration intent;
    struct hlist_node node;
};

static DEFINE_HASHTABLE(intent_table, 10); // 2^10 buckets
static DEFINE_MUTEX(intent_lock);

static int major_number;
static struct class *intent_class = NULL;
static struct device *intent_device = NULL;

// Device operations
static int intent_open(struct inode *inode, struct file *file);
static int intent_release(struct inode *inode, struct file *file);
static long intent_ioctl(struct file *file, unsigned int cmd, unsigned long arg);

static struct file_operations fops = {
    .open = intent_open,
    .release = intent_release,
    .unlocked_ioctl = intent_ioctl,
};

static int __init intent_device_init(void) {
    // Allocate a major number for the device
    major_number = register_chrdev(0, DEVICE_NAME, &fops);
    if (major_number < 0) {
        printk(KERN_ALERT "Intent device failed to register a major number\n");
        return major_number;
    }
    printk(KERN_INFO "Intent device registered with major number %d\n", major_number);

    // Register the device class
    //intent_class = class_create(THIS_MODULE, CLASS_NAME);
    intent_class = class_create(CLASS_NAME);
    if (IS_ERR(intent_class)) {
        unregister_chrdev(major_number, DEVICE_NAME);
        printk(KERN_ALERT "Failed to register device class\n");
        return PTR_ERR(intent_class);
    }

    // Register the device driver
    intent_device = device_create(intent_class, NULL, MKDEV(major_number, 0), NULL, DEVICE_NAME);
    if (IS_ERR(intent_device)) {
        class_destroy(intent_class);
        unregister_chrdev(major_number, DEVICE_NAME);
        printk(KERN_ALERT "Failed to create the device\n");
        return PTR_ERR(intent_device);
    }

    // Initialize the hash table
    hash_init(intent_table);
    
    printk(KERN_INFO "Intent device initialized\n");
    return 0;
}

static void __exit intent_device_exit(void) {
    struct intent_entry *entry;
    struct hlist_node *tmp;
    int i;
    
    // Clean up the hash table
    mutex_lock(&intent_lock);
    hash_for_each_safe(intent_table, i, tmp, entry, node) {
        hash_del(&entry->node);
        kfree(entry);
    }
    mutex_unlock(&intent_lock);
    
    device_destroy(intent_class, MKDEV(major_number, 0));
    class_unregister(intent_class);
    class_destroy(intent_class);
    unregister_chrdev(major_number, DEVICE_NAME);
    printk(KERN_INFO "Intent device unloaded\n");
}

static int intent_open(struct inode *inode, struct file *file) {
    return 0;
}

static int intent_release(struct inode *inode, struct file *file) {
    return 0;
}

static long intent_ioctl(struct file *file, unsigned int cmd, unsigned long arg) {
    int ret = 0;
    struct intent_ioctl_data data;
    struct intent_entry *entry, *new_entry;
    
    switch (cmd) {
        case INTENT_DECLARE_CMD:
            if (copy_from_user(&data, (struct intent_ioctl_data *)arg, sizeof(data))) {
                return -EFAULT;
            }
            
            mutex_lock(&intent_lock);
            
            // Check if the entry already exists
            hash_for_each_possible(intent_table, entry, node, (u32)data.pid) {
                if (entry->pid == data.pid) {
                    // Update existing entry
                    memcpy(&entry->intent, &data.intent, sizeof(struct intent_declaration));
                    mutex_unlock(&intent_lock);
                    return 0;
                }
            }
            
            // Create a new entry
            new_entry = kmalloc(sizeof(struct intent_entry), GFP_KERNEL);
            if (!new_entry) {
                mutex_unlock(&intent_lock);
                return -ENOMEM;
            }
            
            new_entry->pid = data.pid;
            memcpy(&new_entry->intent, &data.intent, sizeof(struct intent_declaration));
            hash_add(intent_table, &new_entry->node, (u32)data.pid);
            
            mutex_unlock(&intent_lock);
            printk(KERN_INFO "Intent declared for PID %d: category=%d\n", 
                   data.pid, data.intent.category);
            break;
            
        case INTENT_CLEAR_CMD:
            if (copy_from_user(&data.pid, (pid_t *)arg, sizeof(pid_t))) {
                return -EFAULT;
            }
            
            mutex_lock(&intent_lock);
            
            // Find and remove the entry
            hash_for_each_possible(intent_table, entry, node, (u32)data.pid) {
                if (entry->pid == data.pid) {
                    hash_del(&entry->node);
                    kfree(entry);
                    printk(KERN_INFO "Intent cleared for PID %d\n", data.pid);
                    break;
                }
            }
            
            mutex_unlock(&intent_lock);
            break;
            
        default:
            ret = -EINVAL;
    }
    
    return ret;
}

// Export intent information to BPF
int intent_get_category(pid_t pid) {
    struct intent_entry *entry;
    int category = -1; // Default: no intent declared
    
    mutex_lock(&intent_lock);
    
    hash_for_each_possible(intent_table, entry, node, (u32)pid) {
        if (entry->pid == pid) {
            category = entry->intent.category;
            break;
        }
    }
    
    mutex_unlock(&intent_lock);
    return category;
}
EXPORT_SYMBOL(intent_get_category);

uint64_t intent_get_max_latency(pid_t pid) {
    struct intent_entry *entry;
    uint64_t max_latency = 0;
    
    mutex_lock(&intent_lock);
    
    hash_for_each_possible(intent_table, entry, node, (u32)pid) {
        if (entry->pid == pid) {
            max_latency = entry->intent.kpi.max_latency_us;
            break;
        }
    }
    
    mutex_unlock(&intent_lock);
    return max_latency;
}
EXPORT_SYMBOL(intent_get_max_latency);

module_init(intent_device_init);
module_exit(intent_device_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Intent Scheduler");
MODULE_DESCRIPTION("Intent-Based Scheduling Device Driver");
MODULE_VERSION("0.1");