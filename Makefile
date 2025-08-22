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

# Output file list for the kernel module build system
modules:
	$(MAKE) -C /lib/modules/$(shell uname -r)/build M=$(PWD) modules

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

