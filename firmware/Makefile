MCU     = atmega1284p
F_CPU   = 16000000UL
AVRDUDE = avrdude
ISP     = -c avrisp2 -P usb -p m1284p
# External full swing 16 MHz crystal, no CKDIV8; JTAG off; BOD 2.7 V
LFUSE = 0xF7
HFUSE = 0xD9
EFUSE = 0xFD
CFLAGS = -mmcu=$(MCU) -DF_CPU=$(F_CPU) -Os -std=gnu11 -Wall -Wextra -Wno-type-limits \
         -ffunction-sections -Wl,--gc-sections $(EXTRA)

all: yayaep.hex
yayaep.elf: main.c config.h Makefile
	avr-gcc $(CFLAGS) -o $@ main.c
	avr-size $@
yayaep.hex: yayaep.elf
	avr-objcopy -O ihex -R .eeprom $< $@
probe:
	$(AVRDUDE) $(ISP) -B 10 -v
fuses:
	$(AVRDUDE) $(ISP) -B 10 -U lfuse:w:$(LFUSE):m -U hfuse:w:$(HFUSE):m -U efuse:w:$(EFUSE):m
flash: yayaep.hex
	$(AVRDUDE) $(ISP) -B 10 -U flash:w:yayaep.hex:i
clean:
	rm -f yayaep.elf yayaep.hex
.PHONY: all probe fuses flash clean
