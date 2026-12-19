# LDD Final Project - SBPipe
# Author: Nguyen Truong Giang
# Target: ARM64 Linux 5.15.163

ifneq ($(KERNELRELEASE),)

obj-m := sbpipe_bad.o

else

KDIR ?= $(HOME)/linux-5.15.163-arm64

ARCH := arm64
CROSS_COMPILE := aarch64-linux-gnu-
LOCALVERSION := -sbpipe

.RECIPEPREFIX := >

.PHONY: all clean

all:
>$(MAKE) -C $(KDIR) M=$(CURDIR) \
>ARCH=$(ARCH) \
>CROSS_COMPILE=$(CROSS_COMPILE) \
>LOCALVERSION=$(LOCALVERSION) modules

clean:
>$(MAKE) -C $(KDIR) M=$(CURDIR) ARCH=$(ARCH) clean

endif
