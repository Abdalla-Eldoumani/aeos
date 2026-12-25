# ============================================================================
# AEOS - Abdalla's Educational Operating System
# File: Makefile
# Description: Main build system for AEOS kernel
# ============================================================================

# Toolchain configuration
CROSS_COMPILE ?= aarch64-linux-gnu-
AS      = $(CROSS_COMPILE)as
CC      = $(CROSS_COMPILE)gcc
LD      = $(CROSS_COMPILE)ld
OBJCOPY = $(CROSS_COMPILE)objcopy
OBJDUMP = $(CROSS_COMPILE)objdump
M4      = m4

# Each configuration has its own objects, so switching between them never links
# a mix.
ifeq ($(TEST),1)
CONFIG = test$(if $(filter 1,$(DEBUG)),-debug)
else ifeq ($(DEBUG),1)
CONFIG = debug
else
CONFIG = release
endif
BUILD_DIR   = build/$(CONFIG)
INCLUDE_DIR = include

# Compiler flags
CFLAGS  = -Wall -Wextra -Werror -nostdlib -ffreestanding -fno-builtin
# C23, the default from GCC 15, reserves bool; types.h defines its own.
CFLAGS += -std=gnu17
CFLAGS += -mcpu=cortex-a57 -march=armv8-a
# Forbid FP/SIMD codegen. CPACR_EL1 is not configured to allow Q-register access
# at EL1, so any vectorized integer code (e.g. paired uint64_t increments) traps.
CFLAGS += -mgeneral-regs-only
CFLAGS += -O2 -g
CFLAGS += -MMD -MP
CFLAGS += -I$(INCLUDE_DIR)

# DEBUG=1 prints klog_debug lines.
ifeq ($(DEBUG),1)
CFLAGS += -DDEBUG_ENABLED
endif

# TEST=1 links the test runner in place of main.c.
ifeq ($(TEST),1)
CFLAGS += -DTEST_BUILD
KERNEL_ENTRY_C = src/kernel/test_runner.c
else
KERNEL_ENTRY_C = src/kernel/main.c
endif

# Assembler flags
ASFLAGS = -mcpu=cortex-a57 -g

# Linker flags
LDFLAGS = -T linker.ld -nostdlib

# Source files
ASM_SOURCES = src/boot/boot.asm \
              src/boot/secondary.asm \
              src/interrupts/vectors.asm \
              src/proc/context.asm
C_SOURCES   = $(KERNEL_ENTRY_C) \
              src/kernel/kprintf.c \
              src/kernel/shell.c \
              src/kernel/editor.c \
              src/kernel/bootscreen.c \
              src/kernel/notify.c \
              src/kernel/event.c \
              src/kernel/window.c \
              src/kernel/wm.c \
              src/kernel/desktop.c \
              src/kernel/gui.c \
              src/kernel/stack_guard.c \
              src/drivers/uart.c \
              src/drivers/pl031.c \
              src/drivers/virtio_input.c \
              src/drivers/framebuffer.c \
              src/drivers/dtb.c \
              src/drivers/ramfb.c \
              src/drivers/virtio_gpu.c \
              src/drivers/virtio_net.c \
              src/drivers/pflash.c \
              src/drivers/semihosting.c \
              src/mm/mm.c \
              src/mm/pmm.c \
              src/mm/heap.c \
              src/mm/vmm.c \
              src/interrupts/exceptions.c \
              src/interrupts/gic.c \
              src/interrupts/timer.c \
              src/proc/process.c \
              src/proc/scheduler.c \
              src/proc/usermode.c \
              src/proc/elf.c \
              src/proc/exec.c \
              src/proc/smp.c \
              src/syscall/syscall.c \
              src/fs/vfs.c \
              src/fs/ramfs.c \
              src/fs/fs_persist.c \
              src/net/net.c \
              src/lib/string.c \
              src/lib/anim.c \
              src/apps/terminal.c \
              src/apps/filemanager.c \
              src/apps/settings.c \
              src/apps/about.c \
              src/apps/calculator.c \
              src/apps/sysmon.c \
              src/apps/notes.c \
              src/apps/tetris.c \
              src/kernel/backtrace.c

# Object files
ASM_OBJECTS = $(patsubst src/%.asm,$(BUILD_DIR)/%.o,$(ASM_SOURCES))
C_OBJECTS   = $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(C_SOURCES))
ALL_OBJECTS = $(ASM_OBJECTS) $(C_OBJECTS)

# User programs. Each is built with its own link script into a one-segment ELF at
# 0x80000000 and embedded whole, so the kernel can write it into the ramfs.
USER_PROGRAMS = hello
USER_OBJECTS  = $(USER_PROGRAMS:%=$(BUILD_DIR)/user/%_elf.o)
ALL_OBJECTS  += $(USER_OBJECTS)

# Generated symbol table for the in-kernel backtrace. See the "Symbol table
# two-pass build" comment near the link rules.
SYMBOLS_C       = $(BUILD_DIR)/kernel/symbol_data.c
SYMBOLS_STUB_C  = $(BUILD_DIR)/kernel/symbol_data_stub.c
SYMBOLS_OBJ     = $(BUILD_DIR)/kernel/symbol_data.o
SYMBOLS_STUB_O  = $(BUILD_DIR)/kernel/symbol_data_stub.o
KERNEL_STAGE1   = $(BUILD_DIR)/kernel-stage1.elf

# Generated addr->file:line table for the in-kernel backtrace, the line sibling
# of the symbol table. It rides the SAME two-pass: generated from
# kernel-stage1.elf and linked into kernel.elf in pass 2.
LINES_C         = $(BUILD_DIR)/kernel/line_data.c
LINES_STUB_C    = $(BUILD_DIR)/kernel/line_data_stub.c
LINES_OBJ       = $(BUILD_DIR)/kernel/line_data.o
LINES_STUB_O    = $(BUILD_DIR)/kernel/line_data_stub.o

KERNEL_ELF = $(BUILD_DIR)/kernel.elf

.PHONY: all clean run run-gui debug test boot-test dump help

all: $(KERNEL_ELF)

# ----------------------------------------------------------------------------
# Symbol table two-pass build
#
# The in-kernel backtrace prints "<name>+0x<offset>" for each saved LR, which
# requires linking a sorted address-to-name table into the kernel itself.
# Linking that table changes the kernel image (the table lives in .rodata),
# so we cannot generate it from the same ELF we want to ship. The pipeline:
#
#   1. Link kernel-stage1.elf with an empty stub symbol table, just to get
#      stable addresses for every function.
#   2. Run scripts/gen-symbols.sh on kernel-stage1.elf to emit the real
#      symbol_data.c.
#   3. Compile symbol_data.c and re-link kernel.elf with the real table.
#
# Function addresses are stable across the two passes because the symbol
# table lives in .rodata, which sits AFTER .text in linker.ld; growing it
# does not shift any code.
#
# The addr->file:line table (line_data.c, scripts/gen-lines.py) rides the same
# two-pass for the same reason: it is also a .rodata table generated from
# kernel-stage1.elf, so it does not move a function address either.
# ----------------------------------------------------------------------------

$(KERNEL_ELF): $(ALL_OBJECTS) $(SYMBOLS_OBJ) $(LINES_OBJ)
	@echo "Linking kernel (pass 2 - with symbol and line tables)..."
	$(LD) $(LDFLAGS) $(ALL_OBJECTS) $(SYMBOLS_OBJ) $(LINES_OBJ) -o $@
	@echo "Kernel linked successfully: $@"

$(KERNEL_STAGE1): $(ALL_OBJECTS) $(SYMBOLS_STUB_O) $(LINES_STUB_O)
	@echo "Linking kernel (pass 1 - empty symbol and line tables)..."
	$(LD) $(LDFLAGS) $(ALL_OBJECTS) $(SYMBOLS_STUB_O) $(LINES_STUB_O) -o $@

$(SYMBOLS_C): $(KERNEL_STAGE1) scripts/gen-symbols.sh
	@echo "Generating symbol table from $<..."
	@NM=$(CROSS_COMPILE)nm bash scripts/gen-symbols.sh $< $@

$(SYMBOLS_STUB_C):
	@mkdir -p $(dir $@)
	@printf '/* Auto-generated stub used only for the stage-1 link. */\n#include <aeos/symbols.h>\nconst symbol_entry_t aeos_symbols[1] = { { 0, "" } };\nconst uint32_t aeos_symbols_count = 0u;\n' > $@

$(SYMBOLS_OBJ): $(SYMBOLS_C)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(SYMBOLS_STUB_O): $(SYMBOLS_STUB_C)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(LINES_C): $(KERNEL_STAGE1) scripts/gen-lines.py
	@echo "Generating line table from $<..."
	@READELF=$(CROSS_COMPILE)readelf python3 scripts/gen-lines.py $< $@

$(LINES_STUB_C):
	@mkdir -p $(dir $@)
	@printf '/* Auto-generated stub used only for the stage-1 link. */\n#include <aeos/lines.h>\nconst aeos_line_entry_t aeos_lines[1] = { {0,0,0} };\nconst uint32_t aeos_lines_count = 0u;\nconst char aeos_line_files[1] = {0};\n' > $@

$(LINES_OBJ): $(LINES_C)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(LINES_STUB_O): $(LINES_STUB_C)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# Assembly goes through m4 first.
$(BUILD_DIR)/%.o: src/%.asm src/boot/macros.m4
	@echo "Assembling $<..."
	@mkdir -p $(dir $@)
	$(M4) $< > $(BUILD_DIR)/$*.s
	$(AS) $(ASFLAGS) $(BUILD_DIR)/$*.s -o $@

$(BUILD_DIR)/%.o: src/%.c
	@echo "Compiling $<..."
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

-include $(C_OBJECTS:.o=.d)

# --build-id=none and the script's /DISCARD/ keep the image to one segment. gcc
# would otherwise add a build-id note at 0x400000, outside the user window.
$(BUILD_DIR)/user/%.elf: tests/user/%.S tests/user/user.ld
	@mkdir -p $(dir $@)
	$(CC) -nostdlib -static -mgeneral-regs-only -ffreestanding \
	    -Wl,-T,tests/user/user.ld -Wl,-z,max-page-size=0x1000 -Wl,--build-id=none \
	    -o $@ $<

# objcopy names the symbols after the path it is given, so it runs in the folder
# to get _binary_hello_elf_start.
$(BUILD_DIR)/user/%_elf.o: $(BUILD_DIR)/user/%.elf
	cd $(dir $@) && $(OBJCOPY) -I binary -O elf64-littleaarch64 -B aarch64 \
	    $*.elf $*_elf.o

.SECONDARY:

clean:
	rm -rf build

# ----------------------------------------------------------------------------
# Running it
# ----------------------------------------------------------------------------

QEMU ?= qemu-system-aarch64

# slirp gives the guest 10.0.2.15 and answers on 10.0.2.2. Semihosting is what
# lets `save` write a file next to you. The clock follows the host's timezone.
QEMU_FLAGS = -M virt -cpu cortex-a57 -m 256M -smp 4 \
             -netdev user,id=net0 -device virtio-net-device,netdev=net0 \
             -semihosting-config enable=on,target=native -rtc base=localtime
QEMU_GUI   = -device virtio-gpu-device -device virtio-keyboard-device \
             -device virtio-tablet-device -serial stdio

run: all
	$(QEMU) $(QEMU_FLAGS) -nographic -kernel $(KERNEL_ELF)

run-gui: all
	$(QEMU) $(QEMU_FLAGS) $(QEMU_GUI) -kernel $(KERNEL_ELF)

debug: all
	@echo "Waiting for gdb: aarch64-linux-gnu-gdb $(KERNEL_ELF) -ex 'target remote :1234'"
	$(QEMU) $(QEMU_FLAGS) -nographic -kernel $(KERNEL_ELF) -S -s

# ----------------------------------------------------------------------------
# Tests
#
# The test kernel runs its scenarios and exits through semihosting. A hang is a
# failure too: the 30 second limit kills QEMU before the RESULTS line is written.
# It runs in its own folder because the scenarios save files on the host. grep -a
# because a user program can print any byte.
# ----------------------------------------------------------------------------
test:
	@$(MAKE) --no-print-directory TEST=1 boot-test

boot-test: $(KERNEL_ELF)
	@cd $(BUILD_DIR) && timeout 30 $(QEMU) $(QEMU_FLAGS) -nographic -kernel kernel.elf \
		> test.log 2>&1 < /dev/null; cat test.log
	@if ! grep -aq 'TEST RESULTS:' $(BUILD_DIR)/test.log; then \
		echo "The test kernel stopped before the end"; exit 1; fi
	@grep -aq 'TEST RESULTS: [1-9][0-9]* PASSED, 0 FAILED' $(BUILD_DIR)/test.log

dump: $(KERNEL_ELF)
	$(OBJDUMP) -d $(KERNEL_ELF) > $(BUILD_DIR)/kernel.asm
	@echo "Wrote $(BUILD_DIR)/kernel.asm"

help:
	@echo "make           build $(KERNEL_ELF)"
	@echo "make run-gui   boot to the desktop in a window"
	@echo "make run       boot to the shell in this terminal (Ctrl+A X quits QEMU)"
	@echo "make test      build the test kernel and run its scenarios"
	@echo "make debug     boot and wait for gdb on port 1234"
	@echo "make dump      disassemble the kernel"
	@echo "make clean     delete build/"
	@echo ""
	@echo "DEBUG=1 prints the debug log. CROSS_COMPILE sets the toolchain prefix"
	@echo "(it is $(CROSS_COMPILE) now)."

# ============================================================================
# End of Makefile
# ============================================================================
