# Build: make            (needs arm-none-eabi-gcc in PATH)
# Flash: make flash      (pyOCD + MindMotion pack, see README)
TARGET  = lcd8h
CC      = arm-none-eabi-gcc
OBJCOPY = arm-none-eabi-objcopy
SIZE    = arm-none-eabi-size
CFLAGS  = -mcpu=cortex-m3 -mthumb -Os -g -Wall -Wextra -std=gnu11 \
          -ffunction-sections -fdata-sections -Isrc -Iprotocol $(EXTRA_CFLAGS)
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
	python -m pyocd flash -t mm32f103rbt build/$(TARGET).bin --base-address 0x08000000

clean:
	rm -rf build
.PHONY: all flash clean
