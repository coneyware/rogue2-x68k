# src/common.mk -- 各 src/<名前>/Makefile から include する共通ルール
#
#   src/<名前>/*.c, *.S  ->  build/obj/<名前>/*.o  ->  build/<名前>.x (+ .x.elf)
#
# 使い方 (src/<名前>/Makefile):
#   include ../common.mk
# 個別に足したい場合は include の後に CFLAGS += ... / LDLIBS += ... 等を書く。

CC      := m68k-xelf-gcc
CFLAGS  := -O2 -Wall
ASFLAGS :=
LDFLAGS := -s
LDLIBS  := -lsocket

TOPDIR  := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))..)
NAME    := $(notdir $(CURDIR))
BUILD   := $(TOPDIR)/build
OBJDIR  := $(BUILD)/obj/$(NAME)
TARGET  := $(BUILD)/$(NAME).x

# .S を先に並べる (リンク順で head.o 等が .c より前に来る)
SRCS    := $(wildcard *.S) $(wildcard *.c)
OBJS    := $(patsubst %,$(OBJDIR)/%.o,$(basename $(SRCS)))
DEPS    := $(OBJS:.o=.d)

.PHONY: all clean
all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(OBJDIR)/%.o: %.c | $(OBJDIR)
	$(CC) $(CFLAGS) -MMD -MP -c -o $@ $<

$(OBJDIR)/%.o: %.S | $(OBJDIR)
	$(CC) $(ASFLAGS) -MMD -MP -c -o $@ $<

$(OBJDIR):
	mkdir -p $@

clean:
	rm -f $(OBJS) $(DEPS) $(TARGET) $(TARGET).elf

-include $(DEPS)
