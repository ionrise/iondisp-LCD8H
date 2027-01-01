# Build: make            (needs arm-none-eabi-gcc in PATH)
#   build/lcd8h.bin       application with CRC trailer: update over the cable (tools/uart_flash.py)
#   build/lcd8h_full.bin  bootloader + application: first install over SWD (tools/swd_flash.py)
# Flash: make flash      (pyOCD + MindMotion pack, see README)
TARGET  = lcd8h
FW_VER := $(shell git describe --always --dirty 2>/dev/null || echo dev)
CC      = arm-none-eabi-gcc
OBJCOPY = arm-none-eabi-objcopy
SIZE    = arm-none-eabi-size
CFLAGS  = -mcpu=cortex-m3 -mthumb -Os -g -Wall -Wextra -std=gnu11 \
          -ffunction-sections -fdata-sections -Isrc -Iprotocol -DFW_VER=\"$(FW_VER)\" $(EXTRA_CFLAGS)
LDFLAGS = -mcpu=cortex-m3 -mthumb -T mm32f103rb.ld -nostartfiles \
          -Wl,--gc-sections -specs=nano.specs -specs=nosys.specs
SRC     = $(wildcard src/*.c)
OBJ     = $(SRC:src/%.c=build/%.o) build/ionproto.o

BOOT_SRC = boot/boot.c src/startup.c src/board.c src/lcd.c src/system.c
BOOT_OBJ = $(BOOT_SRC:%.c=build/boot/%.o)
BOOT_LDFLAGS = $(subst mm32f103rb.ld,boot/boot.ld,$(LDFLAGS))

all: build/$(TARGET).bin build/$(TARGET)_full.bin

build/%.o: src/%.c src/*.h protocol/ionproto.h | build
	$(CC) $(CFLAGS) -c $< -o $@
build/ionproto.o: protocol/ionproto.c protocol/ionproto.h | build
	$(CC) $(CFLAGS) -c $< -o $@
build/$(TARGET).elf: $(OBJ) mm32f103rb.ld
	$(CC) $(LDFLAGS) $(OBJ) -o $@
	$(SIZE) $@
build/$(TARGET).bin: build/$(TARGET).elf tools/mkimage.py
	$(OBJCOPY) -O binary $< build/$(TARGET).raw
	python tools/mkimage.py app build/$(TARGET).raw $@

build/boot/%.o: %.c src/*.h | build
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@
build/boot.elf: $(BOOT_OBJ) boot/boot.ld
	$(CC) $(BOOT_LDFLAGS) $(BOOT_OBJ) -o $@
	$(SIZE) $@
build/boot.bin: build/boot.elf
	$(OBJCOPY) -O binary $< $@
build/$(TARGET)_full.bin: build/boot.bin build/$(TARGET).bin
	python tools/mkimage.py full build/boot.bin build/$(TARGET).bin $@
build:
	mkdir -p build

flash: build/$(TARGET)_full.bin
	python -m pyocd cmd -t mm32f103rbt -f 1000000 -x tools/pyocd_flash.txt

clean:
	rm -rf build
# update over the cable's TX/RX with a USB-UART adapter: make uflash PORT=COM5
uflash: build/$(TARGET).bin
	python tools/uart_flash.py $(PORT) build/$(TARGET).bin
.PHONY: all flash uflash clean

# ---- PC simulation of the IONRISE link (real protocol code, simulated cable) ----
# needs a host C compiler: zig (winget install zig.zig) or gcc
HOSTCC  ?= zig cc
SIM_SRC  = sim/sim.c src/ionlink.c src/ion_desc.c protocol/ionproto.c protocol/controller/ionctrl.c
SIM_FLAGS = -O1 -g -Wall -Wextra -Iprotocol -Iprotocol/controller -Isrc
sim: | build
	$(HOSTCC) $(SIM_FLAGS) $(SIM_SRC) -o build/sim.exe
	./build/sim.exe
sim-kt: | build
	$(HOSTCC) $(SIM_FLAGS) -DSIM_KT $(SIM_SRC) -o build/sim_kt.exe
	./build/sim_kt.exe
sim-19: | build
	$(HOSTCC) $(SIM_FLAGS) -DSIM_V19 $(SIM_SRC) -o build/sim_19.exe
	./build/sim_19.exe
.PHONY: sim sim-kt sim-19
# ---- screens rendered on the PC (real ui.c / menu.c / fonts) -> build/ui_*.png ----
UISIM_SRC = sim/uisim.c src/ui.c src/menu.c src/font.c src/ring.c src/lang.c src/ride.c src/ion_desc.c
uisim: | build
	$(HOSTCC) -O1 -w -DUISIM -Iprotocol -Isrc $(UISIM_SRC) -o build/uisim.exe
	./build/uisim.exe
	python tools/ppm2png.py build
.PHONY: uisim
