KERNEL_SRC ?= $(error 请指定 KERNEL_SRC，例如：make KERNEL_SRC=/path/to/kernel)
ARCH        := arm64
CROSS_COMPILE ?= aarch64-linux-android-

obj-m += verify_phase1.o

all:
	$(MAKE) -C $(KERNEL_SRC) M=$(PWD) ARCH=$(ARCH) \
	        CROSS_COMPILE=$(CROSS_COMPILE) modules

clean:
	$(MAKE) -C $(KERNEL_SRC) M=$(PWD) clean
