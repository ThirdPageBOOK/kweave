KERNEL_SRC ?= $(error 请指定 KERNEL_SRC，例如：make KERNEL_SRC=/path/to/kernel)
ARCH        := arm64
CROSS_COMPILE ?= aarch64-linux-android-

obj-m += kweave.o

kweave-objs := \
    kernel/sym_resolver.o  \
    kernel/hook_engine.o   \
    kernel/uid_table.o     \
    kernel/hide_path.o     \
    kernel/fs_hooks.o      \
    kernel/proc_hooks.o    \
    kernel/comm.o          \
    kernel/prop_spoof.o    \
    kernel/main.o

ccflags-y := -I$(src)/include \
             -Wno-unused-function

all:
	$(MAKE) -C $(KERNEL_SRC) M=$(PWD) ARCH=$(ARCH) \
	        CROSS_COMPILE=$(CROSS_COMPILE) modules

clean:
	$(MAKE) -C $(KERNEL_SRC) M=$(PWD) clean
