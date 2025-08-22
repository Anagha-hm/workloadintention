// intent_lib.c - Implementation of the user-space intent library
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <errno.h>
#include "intent_lib.h"

#define INTENT_DEVICE "/dev/intentsched"
#define INTENT_DECLARE_CMD 0x1001
#define INTENT_CLEAR_CMD 0x1002

struct intent_ioctl_data {
    pid_t pid;
    struct intent_declaration intent;
};

int declare_intention(pid_t pid, struct intent_declaration *intent) {
    int fd, ret;
    struct intent_ioctl_data data;
    
    fd = open(INTENT_DEVICE, O_RDWR);
    if (fd < 0) {
        perror("Failed to open intent device");
        return -1;
    }
    
    data.pid = pid;
    memcpy(&data.intent, intent, sizeof(struct intent_declaration));
    
    ret = ioctl(fd, INTENT_DECLARE_CMD, &data);
    if (ret < 0) {
        perror("Failed to declare intention");
    }
    
    close(fd);
    return ret;
}

int clear_intention(pid_t pid) {
    int fd, ret;
    
    fd = open(INTENT_DEVICE, O_RDWR);
    if (fd < 0) {
        perror("Failed to open intent device");
        return -1;
    }
    
    ret = ioctl(fd, INTENT_CLEAR_CMD, &pid);
    if (ret < 0) {
        perror("Failed to clear intention");
    }
    
    close(fd);
    return ret;
}