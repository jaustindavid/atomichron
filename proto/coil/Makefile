# Build and burn the ATtiny85 coil test.
#
#   make            compile
#   make flash      compile and burn (chip in the Tiny AVR Programmer socket)
#   make fuses      read the chip's fuses (changes nothing)
#
# The compiler and programming tool come from Arduino's AVR package:
#   arduino-cli core install arduino:avr
# Override AVR_BIN / AVRDUDE_DIR if yours live elsewhere.
#
# This Makefile deliberately has NO target that writes fuses. The coil test
# runs on the factory clock; setting the watch-crystal fuse is a separate,
# later step, because a chip fused for the crystal can no longer be
# programmed in the socket on its own.

MCU         = attiny85
PROGRAMMER ?= usbtiny

ARDUINO_TOOLS ?= $(HOME)/Library/Arduino15/packages/arduino/tools
AVR_BIN       ?= $(firstword $(wildcard $(ARDUINO_TOOLS)/avr-gcc/*/bin))
AVRDUDE_DIR   ?= $(firstword $(wildcard $(ARDUINO_TOOLS)/avrdude/*))
AVRDUDE        = $(AVRDUDE_DIR)/bin/avrdude -C $(AVRDUDE_DIR)/etc/avrdude.conf -c $(PROGRAMMER) -p $(MCU)

OUT = ../../build/coil

.PHONY: all flash fuses clean

all: $(OUT)/coil.hex

$(OUT)/coil.hex: coil.c
	@mkdir -p $(OUT)
	$(AVR_BIN)/avr-gcc -mmcu=$(MCU) -Os -Wall -Wextra -std=gnu11 -o $(OUT)/coil.elf coil.c
	$(AVR_BIN)/avr-objcopy -O ihex -R .eeprom $(OUT)/coil.elf $(OUT)/coil.hex
	$(AVR_BIN)/avr-size $(OUT)/coil.elf

flash: $(OUT)/coil.hex
	$(AVRDUDE) -U flash:w:$(OUT)/coil.hex:i

fuses:
	$(AVRDUDE) -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h

clean:
	rm -rf $(OUT)
