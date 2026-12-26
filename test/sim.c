/* Runs yayaep.elf in simavr with a virtual EPROM in the ZIF socket.
 * usage: sim yayaep.elf <chip|none> <image> <vppflag-file>
 * Prints the pty name; the image file is rewritten after every change.
 * The pinout here is written per ZIF pin, independently of the firmware. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#include <simavr/sim_avr.h>
#include <simavr/sim_elf.h>
#include <simavr/avr_ioport.h>
#include <simavr/avr_uart.h>

typedef struct { const char *n; int abits; int vpp, pgm, vcc; int kind; double min, max; int need; } chip_t;
/* kind: 0 PGM pin, 1 CE pulse, 2 CE high pulse, 3 OE/VPP, 4 EEPROM(pgm=WE) */
static const chip_t chips[] = {
    {"2716", 11, 25, 0, 28, 2, 45e3, 55e3, 1}, {"2732", 12, 24, 0, 28, 3, 45e3, 55e3, 1},
    {"2764", 13, 3, 29, 30, 0, 950, 80e3, 2},  {"27C64", 13, 3, 29, 30, 0, 95, 105, 3},
    {"27C128", 14, 3, 29, 30, 0, 95, 105, 3},
    {"27C256", 15, 3, 0, 30, 1, 95, 105, 3},   {"27C512", 16, 24, 0, 30, 3, 95, 105, 3},
    {"27C010", 17, 1, 31, 0, 0, 95, 105, 3},   {"27C020", 18, 1, 31, 0, 0, 95, 105, 3},
    {"27C040", 19, 1, 0, 0, 1, 95, 105, 3},    {"27C080", 20, 24, 0, 0, 3, 45, 55, 3},
    {"28C16", 11, 0, 25, 28, 4, .1, 1e3, 1},   {"28C64", 13, 0, 29, 30, 4, .1, 1e3, 1},
    {"28C256", 15, 0, 29, 30, 4, .1, 1e3, 1}, {0} };

static avr_t *avr; static int pty; static int xon = 1;
static void uout(avr_irq_t *i, uint32_t v, void *p) { char c = v; if (write(pty, &c, 1)) {} }
static void uon(avr_irq_t *i, uint32_t v, void *p) { xon = 1; }
static void uoff(avr_irq_t *i, uint32_t v, void *p) { xon = 0; }
static void die(const char *m) { fprintf(stderr, "SIM VIOLATION: %s @%llu\n", m, (unsigned long long)avr->cycle); exit(3); }

/* ZIF pin -> AVR port/bit, straight from the owner's wiring list */
static const char *zif[33] = {0,"D7","D4","B7","B4","A0","A1","A2","A3","A4","A5","A6","A7",
  "C7","C6","C5",0,"C4","C3","C2","C1","C0","D2","B2","D3","B3","B1","B0","B5","B6","D5","D6",0};
static avr_ioport_state_t st[4];
static int drv(int z) { return st[zif[z][0]-'A'].ddr >> (zif[z][1]-'0') & 1; }
static int lev(int z) { int b = zif[z][1]-'0'; return st[zif[z][0]-'A'].port >> b & 1; }

int main(int c, char **v)
{
    const chip_t *ch = chips; while (ch->n && strcmp(ch->n, v[2])) ch++;
    if (!ch->n) ch = 0;
    int apin[20] = {12,11,10,9,8,7,6,5,27,26,23,25,4,28,29,3,2,30,31,1};
    if (ch && !strcmp(ch->n, "28C256")) apin[14] = 3;
    static const int dpin[8] = {13,14,15,17,18,19,20,21};
    size_t size = ch ? 1u << ch->abits : 1;
    unsigned char *mem = malloc(size), *cnt = calloc(size, 1);
    memset(mem, 0xFF, size);
    FILE *f = fopen(v[3], "rb"); if (f) { if (fread(mem, 1, size, f)) {} fclose(f); }

    elf_firmware_t fw = {{0}};
    if (elf_read_firmware(v[1], &fw)) return 1;
    avr = avr_make_mcu_by_name("atmega1284p"); avr_init(avr); fw.frequency = 16000000;
    avr_load_firmware(avr, &fw); avr->frequency = 16000000;
    uint32_t fl = 0; avr_ioctl(avr, AVR_IOCTL_UART_GET_FLAGS('0'), &fl); fl &= ~(AVR_UART_FLAG_STDIO|AVR_UART_FLAG_POOL_SLEEP);
    avr_ioctl(avr, AVR_IOCTL_UART_SET_FLAGS('0'), &fl);
    avr_irq_t *in = avr_io_getirq(avr, AVR_IOCTL_UART_GETIRQ('0'), UART_IRQ_INPUT);
    avr_irq_register_notify(avr_io_getirq(avr, AVR_IOCTL_UART_GETIRQ('0'), UART_IRQ_OUTPUT), uout, 0);
    avr_irq_register_notify(avr_io_getirq(avr, AVR_IOCTL_UART_GETIRQ('0'), UART_IRQ_OUT_XON), uon, 0);
    avr_irq_register_notify(avr_io_getirq(avr, AVR_IOCTL_UART_GETIRQ('0'), UART_IRQ_OUT_XOFF), uoff, 0);

    pty = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK); grantpt(pty); unlockpt(pty);
    int keep = open(ptsname(pty), O_RDWR | O_NOCTTY); struct termios t; tcgetattr(keep, &t); cfmakeraw(&t); tcsetattr(keep, 0, &t);
    printf("%s\n", ptsname(pty)); fflush(stdout);

    int bus = 0x5A, vpp = 0, pulse = 0, dirty = 0, last = -1; uint32_t pa = 0; int pd = 0; avr_cycle_count_t t0 = 0, busy = 0;
    for (unsigned long long n = 0;; n++) {
        int s = avr_run(avr); if (s == cpu_Done || s == cpu_Crashed) die("cpu stopped");
        if (!(n & 0x3FF)) { char b; if (xon && read(pty, &b, 1) == 1) avr_raise_irq(in, (unsigned char)b); }
        if (!(n & 0x3FFFF)) { vpp = !access(v[4], F_OK);
            if (dirty) { char tmp[512]; snprintf(tmp, sizeof tmp, "%s.t", v[3]); f = fopen(tmp, "wb"); fwrite(mem, 1, size, f); fclose(f); rename(tmp, v[3]); dirty = 0; } }
        /* PINx/DDRx/PORTx of A..D sit at 0x20..0x2B; nothing to evaluate until
         * a port, VPP or the EEPROM busy state changes. */
        static unsigned char seen[12]; static int seenvpp = -1, seenbusy;
        int isbusy = busy > avr->cycle;
        if (!memcmp(seen, avr->data + 0x20, 12) && seenvpp == vpp && seenbusy == isbusy) continue;
        memcpy(seen, avr->data + 0x20, 12); seenvpp = vpp; seenbusy = isbusy;
        for (int i = 0; i < 4; i++) { st[i].ddr = seen[i * 3 + 1]; st[i].port = seen[i * 3 + 2]; }
        int avrdrv = st[2].ddr == 0xFF;
        int drive = 0, out = 0;
        if (ch) {
            uint32_t a = 0; for (int i = 0; i < ch->abits; i++) a |= (uint32_t)lev(apin[i]) << i;
            int ced = drv(22), cel = ced && !lev(22), ceh = ced && lev(22);
            int oel = drv(24) && !lev(24), oeh = !oel;
            int on = vpp && ch->vpp;
            /* 28 pin chips live off PD5; 24 pin chips get VCC from outside */
            int pwr = ch->vcc != 30 || (drv(30) && lev(30));
            if (ch->vcc == 28 && drv(28)) die("AVR drives a VCC pin");
            if (ch->vcc == 30 && drv(30) && !lev(30)) die("AVR shorts VCC");
            if (vpp && ch->vpp && !pwr) die("VPP without VCC");
            if (ch->vpp && ch->vpp != 24 && drv(ch->vpp) && (vpp || !lev(ch->vpp))) die("AVR fights VPP");
            if (on && ch->vpp == 24 && drv(24)) die("AVR drives OE/VPP");
            int pg = ch->pgm ? drv(ch->pgm) && !lev(ch->pgm) : 0, p = 0;
            switch (ch->kind) {
            case 0: p = on && cel && pg; drive = cel && oel && !pg; break;
            case 1: p = on && cel; drive = oel && (on ? ceh : cel); break;
            case 2: p = on && ceh && oeh; drive = cel && oel; break;
            case 3: p = on && cel; drive = !on && cel && oel; break;
            case 4: p = cel && pg && oeh; drive = cel && oel && !pg; break; }
            drive = drive && pwr; p = p && pwr;
            /* reading needs a solid 5 V on a separate VPP pin */
            if (ch->vpp && ch->vpp != 24 && !vpp && !drv(ch->vpp)) drive = 0;
            int d = 0; for (int i = 0; i < 8; i++) d |= lev(dpin[i]) << i;
            if (p && oel) die("OE low during programming");
            if (p && !pulse) { pulse = 1; t0 = avr->cycle; pa = a; pd = d; if (!avrdrv) die("no data during pulse"); }
            else if (p && ((ch->kind != 4 && a != pa) || d != pd)) die("address/data changed in pulse");
            else if (!p && pulse) {
                double us = (avr->cycle - t0) / 16.0; pulse = 0;
                static int shown; if (!shown++) fprintf(stderr, "first pulse %.2f us\n", us);
                if (us < ch->min || us > ch->max) { fprintf(stderr, "pulse %.1f us\n", us); die("pulse width"); }
                if (a != pa || d != pd) die("hold time");
                if (ch->kind == 4) { mem[pa] = pd; busy = avr->cycle + 16 * 300; dirty = 1; }
                else if (++cnt[pa] >= ch->need) { mem[pa] &= pd; dirty = 1; }
            }
            out = mem[a & (size - 1)]; if (busy > avr->cycle) out ^= 0x80;
        }
        if (drive && st[2].ddr) die("data bus contention");
        if (avrdrv || drive) { int nb = 0;
            if (drive) for (int i = 0; i < 8; i++) nb |= (out >> i & 1) << (zif[dpin[i]][1]-'0');
            else nb = st[2].port;
            bus = nb; }
        if (st[2].ddr == 0 && bus != last) {
            for (int i = 0; i < 8; i++) avr_raise_irq(avr_io_getirq(avr, AVR_IOCTL_IOPORT_GETIRQ('C'), i), bus >> i & 1);
            last = bus; }
        if (avrdrv) last = -1;
    }
}
