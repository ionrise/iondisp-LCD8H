# Build: make            (needs arm-none-eabi-gcc in PATH)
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

all: build/$(TARGET).bin

build/%.o: src/%.c src/*.h protocol/ionproto.h | build
	$(CC) $(CFLAGS) -c $< -o $@
build/ionproto.o: protocol/ionproto.c protocol/ionproto.h | build
	$(CC) $(CFLAGS) -c $< -o $@
build/$(TARGET).elf: $(OBJ)
	$(CC) $(LDFLAGS) $^ -o $@
	$(SIZE) $@
build/$(TARGET).bin: build/$(TARGET).elf
	$(OBJCOPY) -O binary $< $@
build:
	mkdir -p build

flash: build/$(TARGET).bin
	python -m pyocd cmd -t mm32f103rbt -f 1000000 -x tools/pyocd_flash.txt

clean:
	rm -rf build
.PHONY: all flash clean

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
.PHONY: sim sim-kt
# ---- screens rendered on the PC (real ui.c / menu.c / fonts) -> build/ui_*.png ----
UISIM_SRC = sim/uisim.c src/ui.c src/menu.c src/font.c src/ring.c src/lang.c src/ride.c src/ion_desc.c
uisim: | build
	$(HOSTCC) -O1 -w -Iprotocol -Isrc $(UISIM_SRC) -o build/uisim.exe
	./build/uisim.exe
	python tools/ppm2png.py build
.PHONY: uisim
