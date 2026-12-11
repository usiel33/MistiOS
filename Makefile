# =============================================================================
#  MistiOS - Makefile (compilar dentro de Linux o WSL/Ubuntu)
#    make            -> compila la imagen de disco build/os.img
#    make run        -> ejecuta en QEMU (ventana + consola serie en la terminal)
#    make run-nox    -> ejecuta en QEMU solo en la terminal (sin ventana)
#    make test       -> ejecuta las pruebas automaticas
#    make clean      -> borra los archivos generados
# =============================================================================
CC      := gcc
LD      := ld
AS      := nasm
OBJCOPY := objcopy
QEMU    := qemu-system-i386

CFLAGS  := -m32 -std=gnu99 -ffreestanding -fno-pie -fno-pic -fno-stack-protector \
           -fno-builtin -fno-asynchronous-unwind-tables \
           -fno-tree-loop-distribute-patterns -nostdlib -O2 -Wall \
           -Wno-unused-function -Ikernel
LDFLAGS := -m elf_i386 -T kernel/linker.ld -nostdlib --no-warn-rwx-segments

BUILD   := build
C_SRCS  := $(wildcard kernel/*.c)
HEADERS := $(wildcard kernel/*.h)
OBJS    := $(BUILD)/entry.o $(patsubst kernel/%.c,$(BUILD)/%.o,$(C_SRCS))

QFLAGS  := -drive format=raw,file=$(BUILD)/os.img -m 32 -rtc base=localtime -no-reboot

.PHONY: all run run-nox test clean

all: $(BUILD)/os.img

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/%.o: kernel/%.c $(HEADERS) | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/entry.o: kernel/entry.asm | $(BUILD)
	$(AS) -f elf32 $< -o $@

$(BUILD)/kernel.elf: $(OBJS) kernel/linker.ld
	$(LD) $(LDFLAGS) -o $@ $(OBJS)

$(BUILD)/kernel.bin: $(BUILD)/kernel.elf
	$(OBJCOPY) -O binary $< $@

# El bootloader necesita saber cuantos sectores ocupa el kernel
$(BUILD)/boot.bin: boot/boot.asm $(BUILD)/kernel.bin
	$(AS) -f bin -DKERNEL_SECTORS=$$(( ($$(stat -c %s $(BUILD)/kernel.bin) + 511) / 512 )) $< -o $@

$(BUILD)/os.img: $(BUILD)/boot.bin $(BUILD)/kernel.bin
	cat $(BUILD)/boot.bin $(BUILD)/kernel.bin > $@
	truncate -s 1M $@
	@echo "Imagen lista: $@ (kernel: $$(stat -c %s $(BUILD)/kernel.bin) bytes)"

run: all
	$(QEMU) $(QFLAGS) -serial stdio

run-nox: all
	$(QEMU) $(QFLAGS) -nographic

test: all
	bash tests/run_tests.sh

clean:
	rm -rf $(BUILD)
