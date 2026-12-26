# YAYAEP

[Türkçe](README.md) | **English**

**Yet Another Yeniden Atölye EPROM Programmer**: a parallel EPROM/EEPROM reader and writer based on the
ATmega1284P and used over a serial port.

## Why?

Every now and then we need to read or write a parallel EPROM, and we can never find the old programmers
lying around the house. So we are building one more.

The ATmega1284P was not picked for any special reason: we had one sitting unused, and this keeps it from going
to waste.

This time the real goal was to read the 27C256 EPROM on the control board of the ELMER SS-400/E 400 W HF
power amplifier. That worked; the dump, a commented C translation, an emulator and the serial protocol are in
a separate project: [ELMER_SS-400_PA](https://github.com/barisdinc/ELMER_SS-400_PA).

<img src="yayaep.jpeg" alt="YAYAEP board" width="500">

Under construction: the ATmega1284P and ZIF socket on perfboard. The handwritten notes on the paper are an early
draft; the wiring that counts is in the table below.

Inspired by [Eric Klaus, ATmega32 EPROM Programmer](https://sites.google.com/site/ericmklaus/projects-1/atmega32epromprogrammer).
The code was written from scratch.

## Wiring

ATmega1284P, 16 MHz crystal, 32 pin ZIF socket.

| ZIF | Signal | AVR | | ZIF | Signal | AVR |
|---|---|---|---|---|---|---|
| 1 | A19 / VPP | PD7 | | 32 | VCC | - |
| 2 | A16 | PD4 | | 31 | A18 / PGM | PD6 |
| 3 | A15 / VPP | PB7 | | 30 | A17 / VCC | PD5 |
| 4 | A12 | PB4 | | 29 | A14 (PGM, WE) | PB6 |
| 5 | A7 | PA0 | | 28 | A13 / VCC | PB5 |
| 6 | A6 | PA1 | | 27 | A8 | PB0 |
| 7 | A5 | PA2 | | 26 | A9 | PB1 |
| 8 | A4 | PA3 | | 25 | A11 / VPP | PB3 |
| 9 | A3 | PA4 | | 24 | OE / VPP | PD3 |
| 10 | A2 | PA5 | | 23 | A10 | PB2 |
| 11 | A1 | PA6 | | 22 | CE | PD2 |
| 12 | A0 | PA7 | | 21 | D7 | PC0 |
| 13 | D0 | PC7 | | 20 | D6 | PC1 |
| 14 | D1 | PC6 | | 19 | D5 | PC2 |
| 15 | D2 | PC5 | | 18 | D4 | PC3 |
| 16 | GND | - | | 17 | D3 | PC4 |

Serial port: PD0 = RXD, PD1 = TXD, 115200 8N1, 5 V TTL.

CE and OE were confirmed on the board with the wire test. For a board wired differently they can be changed in
`firmware/config.h`.

24 and 28 pin chips sit at the **bottom** of the socket: pin 1 of a 28 pin chip goes to ZIF 3, pin 1 of a
24 pin chip to ZIF 5.

## VPP and VCC: read this first

* The AVR has no free pins left, so VPP and VCC are selected **by hand** (jumper/switch); the software cannot
  turn them on or off.
* VCC of 28 pin chips (ZIF 30) comes from PD5 and is on only during an operation. An AVR pin is specified to
  20 mA, with 40 mA as the absolute limit. This is meant for **reading** 27C series CMOS chips. NMOS
  2764/27128/27256/27512, and 28C64/28C256 while writing, can draw more; if the voltage sags, a 28C may refuse
  the write.
* For those chips, and for any writing, **disconnect** ZIF 30 from PD5 and wire it to 5 V, with 100 nF close to
  the socket. Never leave both connected. On 32 pin chips PD5 is A17, so a jumper is a good idea.
* If ZIF 30 is permanently at 5 V, insert and remove chips with the power off. For 28C chips, 10 kΩ pull-ups to
  5 V on CE (ZIF 22) and WE (ZIF 29) prevent accidental writes while the AVR is in reset.
* The 28C series is written with 5 V only; **do not apply VPP**.
* The ZIF pin that receives VPP **must be disconnected** from the AVR (A19, A15, A11, OE). The software makes
  that pin an input, but an AVR input cannot survive 12-25 V either.
* Apply VPP only when the program asks for it, and remove it when asked.
* The VPP voltage depends on the manufacturer; always check the chip's datasheet.

| Chip | VPP pin (ZIF) | VCC (ZIF) | Typical VPP | Pulse |
|---|---|---|---|---|
| 2716 | 25 | 28 | 25 V | 50 ms |
| 2732 | 24 (OE) | 28 | 25 V, 2732A: 21 V | 50 ms |
| 2764, 27128 | 3 | 30 | 21 V, A series: 12.5 V | 1 ms |
| 27256 | 3 | 30 | 12.5 V | 1 ms |
| 27512 | 24 (OE) | 30 | 12.5 V | 4 x 1 ms |
| 27C64, 27C128, 27C256 | 3 | 30 | 12.75 V | 100 µs |
| 27C512 | 24 (OE) | 30 | 12.75 V | 10 x 100 µs |
| 27C010, 27C020, 27C040 | 1 | 32 | 12.75 V | 100 µs |
| 27C080 | 24 (OE) | 32 | 12.75 V | 10 x 50 µs |
| 28C16 | none | 28 | none | EEPROM |
| 28C64, 28C256 | none | 30 | none | EEPROM |

* Chips with VPP on the OE pin cannot be read back while VPP is applied. They get a fixed number of pulses and
  are verified after VPP is removed.
* While reading, the AVR drives a separate VPP pin to 5 V; in write mode (`P`) it releases it. So do not apply
  the programming voltage before `P`, and remove it before `Q`.
* Fast algorithms usually want 6-6.5 V on VCC while writing. Writing at 5 V works most of the time, but the
  datasheet does not guarantee it.

## Building and loading the AVR

    sudo apt install gcc-avr avr-libc avrdude
    cd firmware
    make            # yayaep.hex
    make probe      # read only: signature, Vtarget
    make fuses      # once: 16 MHz crystal, JTAG off, BOD 2.7 V
    make flash

The AVRISP mkII does not power the board; supply it with 5 V separately. The ISP lines are shared with PB5-PB7
(A13-A15): keep the socket **empty** and VPP **off** while loading. If you get a USB permission error, run with
`sudo` or add a udev rule.

## Usage

    pip install pyserial
    host/yayaep.py -p /dev/ttyUSB0 list
    host/yayaep.py -p /dev/ttyUSB0 read   27C256 backup.bin
    host/yayaep.py -p /dev/ttyUSB0 blank  27C256
    host/yayaep.py -p /dev/ttyUSB0 write  27C256 rom.hex
    host/yayaep.py -p /dev/ttyUSB0 verify 27C256 rom.hex
    host/yayaep.py -p /dev/ttyUSB0 write  27C256 rom.bin --pulse 100,25 --offset 0x4000
    host/yayaep.py -p /dev/ttyUSB0 unlock 28C256     # removes write protection

`.hex` is taken as Intel HEX, any other extension as plain binary. Writing goes: blank check, VPP prompt, write,
prompt to remove VPP, full verify. The tool's messages are in Turkish.

### First run: wire test

With the socket empty and VPP off, `host/yayaep.py test 22 1` sets ZIF 22 to 5 V and every other signal pin to
0 V. Check with a multimeter; swapped CE/OE shows up at once. Finish with `off`.

### Serial protocol

It can also be used from a terminal. Lines end with CR or LF; every command ends with `OK` or `ERR ...`.

| Command | Action |
|---|---|
| `?` `I` `L` | help, identity, chip list |
| `T 27C256` / `S` | select chip / status |
| `R [address [length]]` | read as Intel HEX (numbers in hex) |
| `B` `C` `K` | blank check, CRC-16/XMODEM and sum, is there a chip in the socket |
| `P` / `Q` | enter / leave write mode |
| `:...` | Intel HEX record; written to the chip in write mode |
| `W us count` | pulse length and count |
| `U` | remove 28C64/28C256 software protection |
| `X zif 0/1` / `Z` | wire test / release all lines |

Send HEX records one at a time and wait for `OK` after each (that is the flow control).
VPP order: `P`, apply VPP, records, remove VPP, `Q`.

## Tests

`make -C test -j8 test` runs the real firmware in simavr against virtual EPROMs, end to end with the PC tool.
Pulse length, driving a VPP/VCC pin and data bus conflicts are checked too. On the 27C020/040/080 only writing
is tested, not a full read.
