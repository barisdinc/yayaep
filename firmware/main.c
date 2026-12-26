/*
 * YAYAEP - Yet Another Yeniden Atolye EPROM Programmer
 * ATmega1284P @ 16 MHz. Line based serial protocol, see README.md.
 *
 * Address "lines" are numbered after the MCU wiring (line n = "ADDR n"):
 *   line 0..7 = PA7..PA0, 8..15 = PB0..PB7, 16..19 = PD4..PD7
 * Data D0..D7 = PC7..PC0.
 * On smaller chips some lines land on VPP, VCC, PGM or WE pins; the device
 * table says which, and those are never used as addresses for that chip.
 */
#include <avr/io.h>
#include <avr/pgmspace.h>
#include <avr/wdt.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <util/crc16.h>
#include <util/delay.h>
#include "config.h"

#define CE _BV(CE_BIT)
#define OE _BV(OE_BIT)
#define LN(n) (1UL << (n))
#define NOLINE 0xFF

enum { A_PGM,   /* CE low, active low pulse on a PGM pin        */
       A_CE,    /* active low pulse on CE                       */
       A_CEH,   /* active HIGH pulse on CE (2716)               */
       A_EE };  /* 5 V EEPROM, WE pulse and completion polling  */
#define F_OEVPP 1 /* VPP shares the OE pin: no verify while VPP is on */
#define F_A14L15 2 /* A14 sits on line 15 (28C256) */
#define F_PWR 4    /* 28 pin chip: line 17 (PD5) drives its VCC pin, ZIF 30.
                    * An AVR pin is specified to 20 mA and must stay below 40 mA. */

typedef struct {
    char name[8];
    uint32_t size;
    uint8_t algo, ctl;          /* ctl: line used as PGM / WE */
    uint8_t flags;
    uint16_t pulse;             /* x10 us */
    uint8_t tries, over;        /* over: overprogram factor */
    uint32_t vpp, nc;           /* lines on VPP; lines on VCC or unused pins */
} dev_t_;

static const dev_t_ devs[] PROGMEM = {
/*  name      size      algo   ctl     flags    pulse try ov vpp     vcc/nc */
  {"2716",   0x00800, A_CEH, NOLINE, 0,        5000, 1, 0, LN(11), LN(13)},
  {"2732",   0x01000, A_CE,  NOLINE, F_OEVPP,  5000, 1, 0, 0,      LN(13)},
  {"2764",   0x02000, A_PGM, 14, F_PWR,         100, 25, 3, LN(15), LN(17)|LN(13)},
  {"27128",  0x04000, A_PGM, 14, F_PWR,         100, 25, 3, LN(15), LN(17)},
  {"27256",  0x08000, A_CE,  NOLINE, F_PWR,         100, 25, 3, LN(15), LN(17)},
  {"27512",  0x10000, A_CE,  NOLINE, F_OEVPP|F_PWR,   100, 4, 0, 0,      LN(17)},
  {"27C64",  0x02000, A_PGM, 14, F_PWR,          10, 25, 0, LN(15), LN(17)|LN(13)},
  {"27C128", 0x04000, A_PGM, 14, F_PWR,          10, 25, 0, LN(15), LN(17)},
  {"27C256", 0x08000, A_CE,  NOLINE, F_PWR,          10, 25, 0, LN(15), LN(17)},
  {"27C512", 0x10000, A_CE,  NOLINE, F_OEVPP|F_PWR,    10, 10, 0, 0,      LN(17)},
  {"27C010", 0x20000, A_PGM, 18,     0,          10, 25, 0, LN(19), LN(17)},
  {"27C020", 0x40000, A_PGM, 18,     0,          10, 25, 0, LN(19), 0},
  {"27C040", 0x80000, A_CE,  NOLINE, 0,          10, 25, 0, LN(19), 0},
  {"27C080", 0x100000,A_CE,  NOLINE, F_OEVPP,     5, 10, 0, 0,      0},
  {"28C16",  0x00800, A_EE,  11,     0,           0, 0, 0, 0,      LN(13)},
  {"28C64",  0x02000, A_EE,  14, F_PWR,           0, 0, 0, 0,      LN(17)|LN(15)|LN(13)},
  {"28C256", 0x08000, A_EE,  14, F_A14L15|F_PWR,    0, 0, 0, 0,      LN(17)},
};
#define NDEV (sizeof devs / sizeof devs[0])

static dev_t_ dev;
static bool selected, armed;
static char line[540];          /* a 255 byte HEX record is 521 characters */
static uint32_t hex_base;

/* ---------------------------------------------------------------- serial */
static void uart_init(void)
{
    UCSR0A = _BV(U2X0);
    UBRR0 = (F_CPU / 4 / BAUD_RATE - 1) / 2;
    UCSR0C = _BV(UCSZ01) | _BV(UCSZ00);
    UCSR0B = _BV(RXEN0) | _BV(TXEN0);
}
static void putch(char c) { while (!(UCSR0A & _BV(UDRE0))); UDR0 = c; }
static bool rx_ready(void) { return UCSR0A & _BV(RXC0); }
static char getch(void) { while (!rx_ready()); return UDR0; }
static void puts_p(const char *s) { char c; while ((c = pgm_read_byte(s++))) putch(c); }
#define P(s) puts_p(PSTR(s))
static void puts_r(const char *s) { while (*s) putch(*s++); }
static void nl(void) { P("\r\n"); }
static void nib(uint8_t n) { n &= 15; putch(n < 10 ? '0' + n : 'A' + n - 10); }
static void hex8(uint8_t b) { nib(b >> 4); nib(b); }
static void hex20(uint32_t v) { nib(v >> 16); hex8(v >> 8); hex8(v); }
static void hex24(uint32_t v) { hex8(v >> 16); hex8(v >> 8); hex8(v); }
static void dec(uint32_t v) { char b[11]; ultoa(v, b, 10); puts_r(b); }
static void ok(void) { P("OK\r\n"); }

static bool getline_(void)      /* false: line too long */
{
    uint16_t n = 0;
    bool fit = true;
    for (;;) {
        char c = getch();
        if (c == '\r' || c == '\n') {
            if (!n) continue;
            line[n] = 0;
            return fit;
        }
        if ((c == 8 || c == 127)) { if (n) n--; continue; }
        if (n < sizeof line - 1) line[n++] = c; else fit = false;
    }
}

/* ------------------------------------------------------------------- bus */
static uint8_t rev(uint8_t b)
{
    b = (b >> 4) | (b << 4);
    b = ((b & 0xCC) >> 2) | ((b & 0x33) << 2);
    return ((b & 0xAA) >> 1) | ((b & 0x55) << 1);
}
static void lines_out(uint32_t v)
{
    PORTA = rev(v);
    PORTB = v >> 8;
    PORTD = (PORTD & 0x0F) | ((uint8_t)(v >> 16) << 4);
}
static void lines_dir(uint32_t v)
{
    DDRA = rev(v);
    DDRB = v >> 8;
    DDRD = (DDRD & 0x0F) | ((uint8_t)(v >> 16) << 4);
}
static void data_in(void) { DDRC = 0; PORTC = 0; }
static void data_out(uint8_t d) { PORTC = rev(d); DDRC = 0xFF; }
static void ce(bool h) { if (h) PORTD |= CE; else PORTD &= ~CE; }
static void oe(bool h) { if (h) PORTD |= OE; else PORTD &= ~OE; }
static bool oe_is_vpp(void) { return dev.flags & F_OEVPP; }

/* Everything floating: power-up state, and what "Z" returns to. */
static void bus_off(void)
{
    DDRA = DDRB = DDRC = 0;
    PORTA = PORTB = PORTC = 0;
    DDRD = _BV(PD1);
    PORTD = _BV(PD0);           /* RXD pull-up */
    selected = armed = false;
}

/* 2716: CE high together with VPP *is* the programming condition, so its
 * inactive level is low. */
static void ce_idle(void) { ce(dev.algo != A_CEH); }

static uint32_t ctl_mask(void) { return dev.ctl == NOLINE ? 0 : LN(dev.ctl); }

static void set_addr(uint32_t a)
{
    if ((dev.flags & F_A14L15) && (a & LN(14))) a ^= LN(14) | LN(15);
    a |= ctl_mask();                    /* PGM / WE inactive = high */
    if (dev.flags & F_PWR) a |= LN(17);
    if (!armed) a |= dev.vpp;           /* VPP = 5 V while reading */
    lines_out(a);
}
/* Port and bit of the PGM/WE line, looked up before the pulse starts */
static volatile uint8_t *ctl_port(void) { return dev.ctl < 16 ? &PORTB : &PORTD; }
static uint8_t ctl_bit(void) { return _BV(dev.ctl < 16 ? dev.ctl - 8 : dev.ctl - 12); }

/* Idle bus for the selected chip. The VPP line is driven to 5 V for reading
 * and becomes an input before the host asks for the programming voltage. */
static void bus_idle(void)
{
    data_in();
    ce_idle();
    if (armed && oe_is_vpp()) { DDRD &= ~OE; PORTD &= ~OE; }
    else { PORTD |= OE; DDRD |= OE; }
    DDRD |= CE;
    uint32_t dir = 0xFFFFFUL & ~dev.nc;
    if (dev.flags & F_PWR) dir |= LN(17);
    if (armed) {
        dir &= ~dev.vpp;
        lines_dir(dir);         /* release VPP before its level changes */
    }
    set_addr(0);
    lines_dir(dir);
}

/* Read a byte. The bus is precharged to `pre` first, so a floating bus
 * (empty socket) returns `pre` rather than a leftover or a fake 0xFF. */
static uint8_t rd(uint32_t a, uint8_t pre)
{
    uint8_t d;
    set_addr(a);
    data_out(pre);
    _delay_us(1);
    data_in();
    /* Program-verify on CE-pulsed chips is OE low with CE high */
    if (!(armed && dev.algo == A_CE)) ce(0);
    oe(0);
    _delay_us(2);
    d = rev(PINC);
    oe(1);
    ce_idle();
    _delay_us(1);               /* output float time */
    return d;
}

/* n x 10 us; the loop itself costs 6 cycles per turn. Must stay accurate:
 * CMOS EPROMs specify 95..105 us. Checked by test/. */
static void wait10(uint16_t n) { while (n--) _delay_us(10 - 6e6 / F_CPU); }

static void pulse(uint32_t a, uint8_t d, uint16_t w)
{
    bool pgm = dev.algo == A_PGM;
    volatile uint8_t *p = pgm ? ctl_port() : &PORTD;
    uint8_t m = pgm ? ctl_bit() : CE, on, off;

    set_addr(a);
    data_out(d);
    if (pgm) ce(0);
    _delay_us(4);               /* tAS, tDS, tCES >= 2 us */
    off = *p;
    on = off ^ m;               /* from inactive to active, either polarity */
    *p = on;
    wait10(w);
    *p = off;
    _delay_us(4);               /* tDH, tAH */
    data_in();
    ce_idle();
    _delay_us(1);
}

static void ee_write(uint32_t a, uint8_t d)
{
    volatile uint8_t *p = ctl_port();
    uint8_t m = ctl_bit();

    set_addr(a);
    ce(0);
    data_out(d);
    _delay_us(1);
    *p &= ~m;
    _delay_us(1);
    *p |= m;
    _delay_us(1);
    data_in();
    ce(1);
}

/* 0 = fine, 1 = not erased, 2 = did not take */
static uint8_t prog(uint32_t a, uint8_t d)
{
    if (dev.algo == A_EE) {
        if (rd(a, 0) == d) return 0;
        ee_write(a, d);
        for (uint8_t i = 0; i < 200; i++) {     /* up to 20 ms */
            _delay_us(100);
            if (rd(a, 0) == d && rd(a, 0xFF) == d) return 0;
        }
        return 2;
    }
    if (oe_is_vpp()) {          /* blind: host verifies once VPP is off */
        if (d != 0xFF)
            for (uint8_t i = 0; i < dev.tries; i++) pulse(a, d, dev.pulse);
        return 0;
    }
    uint8_t cur = rd(a, 0);
    if (cur == d) return 0;
    if ((cur & d) != d) return 1;
    for (uint8_t i = 1; i <= dev.tries; i++) {
        pulse(a, d, dev.pulse);
        if (rd(a, 0) == d) {
            if (dev.over) pulse(a, d, dev.pulse * dev.over * i);
            return 0;
        }
    }
    return 2;
}

/* -------------------------------------------------------------- commands */
static int8_t hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c |= 0x20;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static void hex_record(void)
{
    uint8_t *b = (uint8_t *)line, sum = 0;      /* decoded in place */
    uint16_t n = 0;
    for (char *p = line + 1; *p; p += 2) {
        int8_t h = hexval(p[0]), l = p[0] ? hexval(p[1]) : -1;
        if (h < 0 || l < 0) { P("ERR hex\r\n"); return; }
        b[n] = (h << 4) | l;
        sum += b[n++];
    }
    if (n < 5 || n != b[0] + 5U) { P("ERR length\r\n"); return; }
    if (sum) { P("ERR checksum\r\n"); return; }

    uint16_t off = ((uint16_t)b[1] << 8) | b[2];
    uint16_t arg = ((uint16_t)b[4] << 8) | b[5];
    switch (b[3]) {
    case 0: break;
    case 1: hex_base = 0; ok(); return;
    case 2: if (b[0] != 2) break; hex_base = (uint32_t)arg << 4; ok(); return;
    case 4: if (b[0] != 2) break; hex_base = (uint32_t)arg << 16; ok(); return;
    case 3: case 5: ok(); return;
    }
    if (b[3]) { P("ERR record type\r\n"); return; }
    if (!armed) { P("ERR not armed\r\n"); return; }
    uint32_t a = hex_base + off;
    if (a >= dev.size || b[0] > dev.size - a) { P("ERR range\r\n"); return; }
    for (uint8_t i = 0; i < b[0]; i++) {
        uint8_t e = prog(a + i, b[4 + i]);
        if (e) {
            if (e == 1) P("ERR not blank at "); else P("ERR program at ");
            hex20(a + i); P(" want "); hex8(b[4 + i]);
            P(" got "); hex8(rd(a + i, 0)); nl();
            return;
        }
    }
    ok();
}

static void show(void)
{
    puts_r(dev.name); P(" size="); hex24(dev.size);
    P(" pulse="); dec(dev.pulse * 10UL); P(" tries="); dec(dev.tries);
    P(" vpp=");                             /* ZIF pin that takes VPP */
    dec(oe_is_vpp() ? 24 : dev.vpp == LN(11) ? 25 : dev.vpp == LN(15) ? 3
        : dev.vpp == LN(19) ? 1 : 0);
    P(" armed="); dec(armed); nl();
}

static void hexrec(uint8_t type, uint16_t off, const uint8_t *d, uint8_t n)
{
    uint8_t s = n + (off >> 8) + off + type;
    putch(':'); hex8(n); hex8(off >> 8); hex8(off); hex8(type);
    while (n--) { s += *d; hex8(*d++); }
    hex8(-s); nl();
}

static void cmd_read(char *arg)
{
    uint8_t buf[32];
    char *e;
    uint32_t a = strtoul(arg, &e, 16), n = strtoul(e, NULL, 16);
    if (a >= dev.size) { P("ERR range\r\n"); return; }
    if (!n || n > dev.size - a) n = dev.size - a;
    uint16_t bank = 0;
    while (n) {
        if ((a >> 16) != bank) {
            bank = a >> 16;
            uint8_t x[2] = {0, bank};
            hexrec(4, 0, x, 2);
        }
        uint8_t k = 32 - (a & 31);
        if (k > n) k = n;
        for (uint8_t i = 0; i < k; i++) buf[i] = rd(a + i, 0);
        hexrec(0, a, buf, k);
        a += k; n -= k;
        if (rx_ready()) { getch(); P("ERR aborted\r\n"); return; }
    }
    P(":00000001FF\r\n");
    ok();
}

static void cmd_blank(void)
{
    for (uint32_t a = 0; a < dev.size; a++) {
        uint8_t d = rd(a, 0);
        if (d != 0xFF) {
            P("ERR not blank at "); hex20(a); P(" got "); hex8(d); nl();
            return;
        }
    }
    ok();
}

static void cmd_crc(void)       /* CRC-16/XMODEM and 16 bit byte sum */
{
    uint16_t crc = 0, sum = 0;
    for (uint32_t a = 0; a < dev.size; a++) {
        uint8_t d = rd(a, 0);
        crc = _crc_xmodem_update(crc, d);
        sum += d;
    }
    P("CRC="); hex8(crc >> 8); hex8(crc);
    P(" SUM="); hex8(sum >> 8); hex8(sum); nl();
    ok();
}

/* Does something drive the data bus? */
static void cmd_contact(void)
{
    uint8_t fl = 0;
    for (uint8_t i = 0; i < 16; i++)
        fl |= rd(i, 0) ^ rd(i, 0xFF);
    if (!fl) { ok(); return; }
    P("ERR floating data bits "); hex8(fl); nl();
}

/* Wiring test with an EMPTY socket: X <zif> <0|1> */
static void cmd_test(char *arg)
{
    static const uint8_t zif[33] PROGMEM = { /* line, or 32+data bit, 64=CE, 65=OE */
        99, 19,16,15,12,7,6,5,4,3,2,1,0, 32,33,34, 99, 35,36,37,38,39,
        64, 10, 65, 11,9,8,13,14,17,18, 99 };
    char *e;
    uint8_t pin = strtoul(arg, &e, 10), h = strtoul(e, NULL, 10);
    uint8_t l = pin <= 32 ? pgm_read_byte(&zif[pin]) : 99;
    if (l == 99 || h > 1) { P("ERR pin\r\n"); return; }
    /* that one pin gets the level, all others the opposite */
    bus_off();
    lines_out(l < 20 ? (h ? LN(l) : ~LN(l)) : (h ? 0 : ~0UL));
    lines_dir(~0UL);
    uint8_t inv = h ? 0 : 0xFF;
    data_out(l >= 32 && l < 40 ? inv ^ _BV(l - 32) : inv);
    ce((l == 64) == h); oe((l == 65) == h);
    DDRD |= CE | OE;
    ok();
}

static void command(void)
{
    char c = line[0] & 0xDF, *arg = line + 1;
    if (line[0] == ':') { hex_record(); return; }
    if (line[0] == '?') {
        P("I ident | L list | T <chip> select | S status | R [addr [len]] read (hex)\r\n"
          "B blank | C crc | K contact | P arm | Q disarm | :.. HEX record writes\r\n"
          "W <us> <tries> pulse | U 28C unprotect | X <zif> <0|1> wire test | Z off\r\n");
        ok(); return;
    }
    while (*arg == ' ') arg++;
    switch (c) {
    case 'I': P("YAYAEP 1.0\r\n"); ok(); return;
    case 'L':
        for (uint8_t i = 0; i < NDEV; i++) {
            puts_p(devs[i].name); putch(' '); hex24(pgm_read_dword(&devs[i].size)); nl();
        }
        ok(); return;
    case 'Z': bus_off(); ok(); return;
    case 'X':
        if (armed) { P("ERR armed\r\n"); return; }
        cmd_test(arg); return;
    case 'T':
        if (armed) { P("ERR armed\r\n"); return; }
        for (uint8_t i = 0; i < NDEV; i++)
            if (!strcasecmp_P(arg, devs[i].name)) {
                bus_off();
                memcpy_P(&dev, &devs[i], sizeof dev);
                selected = true;
                hex_base = 0;
                if (dev.flags & F_PWR) {        /* supply before signals */
                    PORTD |= _BV(PD5);
                    DDRD |= _BV(PD5);
                    _delay_ms(20);
                }
                bus_idle();
                show(); ok(); return;
            }
        P("ERR unknown chip\r\n"); return;
    }
    if (!c || !strchr_P(PSTR("SRBCKPQWU"), c)) { P("ERR command\r\n"); return; }
    if (!selected) { P("ERR no chip selected\r\n"); return; }
    switch (c) {
    case 'S': show(); ok(); return;
    case 'Q': armed = false; bus_idle(); ok(); return;
    case 'W': {
        char *e;
        uint32_t us = strtoul(arg, &e, 10), t = strtoul(e, NULL, 10);
        if (dev.algo == A_EE || us < 10 || us > 50000 || t < 1 || t > 25 ||
            us * t > 100000UL) { P("ERR value\r\n"); return; }
        dev.pulse = us / 10; dev.tries = t;
        if (us > 1000) dev.over = 0;
        show(); ok(); return;
    }
    }
    if (armed) { P("ERR armed\r\n"); return; }
    switch (c) {
    case 'R': cmd_read(arg); break;
    case 'B': cmd_blank(); break;
    case 'C': cmd_crc(); break;
    case 'K': cmd_contact(); break;
    case 'P': armed = true; hex_base = 0; bus_idle(); ok(); break;
    case 'U':
        if (dev.algo != A_EE || dev.size < 0x2000) { P("ERR chip\r\n"); break; }
        { static const uint16_t a[6] PROGMEM = {0x5555,0x2AAA,0x5555,0x5555,0x2AAA,0x5555};
          static const uint8_t d[6] PROGMEM = {0xAA,0x55,0x80,0xAA,0x55,0x20};
          for (uint8_t i = 0; i < 6; i++)
              ee_write(pgm_read_word(&a[i]) & (dev.size - 1), pgm_read_byte(&d[i])); }
        _delay_ms(20);
        ok(); break;
    }
}

int main(void)
{
    MCUSR = 0;
    wdt_disable();
    MCUCR = _BV(JTD);           /* PC2..PC5 are data lines: JTAG off, */
    MCUCR = _BV(JTD);           /* must be written twice in 4 cycles  */
    bus_off();
    uart_init();
    P("\r\nYAYAEP 1.0 ready, ? for help\r\n");
    for (;;) {
        if (getline_()) command(); else P("ERR line too long\r\n");
    }
}
