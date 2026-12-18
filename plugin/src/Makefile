TARGET = btswitch
OBJS = main.o sctrl.o
BUILD_PRX = 1
PRX_EXPORTS = exports.exp
USE_KERNEL_LIBC = 1
USE_KERNEL_LIBS = 1
CFLAGS = -Os -G0 -Wall -fno-pic
ASFLAGS = $(CFLAGS)
LDFLAGS = -nostartfiles
LIBS = -lpspdebug
PSPSDK=$(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
