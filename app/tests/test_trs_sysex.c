/* SPDX-License-Identifier: MPL-2.0 */
/* SysEx at the TRS jack: fm1-base's reader with patches/base-trs-sysex.patch, fed a DX7's 32-voice bank (4104 bytes)
 * and one voice (163 bytes) as the UART leaves them (in reads of every size, clocks between the bytes), gives SysEx
 * packets that put together are the bytes sent; the notes around them still come through. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
#include "fm1_time.h"
#include "usb.c"
#include "fm1_uart.h"
static uint32_t rx_take(void) { return 0; }
#define fm1_uart1_midi_init(ring, len) ((void)(ring), (void)(len))
#define fm1_uart1_rx_take rx_take
#include "midi_uart.c"

static uint8_t got[8192];
static uint32_t ngot, nrt, nnote;
static int fails;

static void drain(void)                  /* as the app does: SysEx packets to bytes, the rest counted */
{
    while (mi_r != mi_w) {
        uint32_t p = midi_in_q[mi_r++ % MQ], cin = p & 15u, k, i;
        if ((p >> 4 & 15u) != 1u)
            fails++, printf("  FAIL a packet not on cable 1: %08X\n", p);
        if (cin >= 4u && cin <= 7u) {
            k = cin == 4u || cin == 7u ? 3u : cin - 4u;
            for (i = 0; i < k && ngot < sizeof got; i++)
                got[ngot++] = (uint8_t)(p >> (8u + 8u * i));
        } else if (cin == 15u) {
            nrt++;
        } else {
            nnote++;
        }
    }
}

static void feed(const uint8_t *b, uint32_t n, uint32_t step)   /* n bytes, `step` to a read (0: sizes that vary) */
{
    uint32_t at = 0, k = 1;
    while (at < n) {
        uint32_t m = step ? step : 1u + (k = k * 1103515245u + 12345u) % 37u, i, w;
        if (m > n - at)
            m = n - at;
        w = (um.rd + um.pend) & (UM_RING - 1u);
        for (i = 0; i < m; i++)
            um_ring[(w + i) & (UM_RING - 1u)] = b[at + i];
        uart_midi_take(m);
        drain();
        at += m;
    }
}

static uint32_t frame(uint8_t *f, const uint8_t *head, uint32_t body)   /* F0 head[5] body.. sum F7 */
{
    uint32_t i, sum = 0, n = 0;
    f[n++] = 0xF0;
    for (i = 0; i < 5; i++)
        f[n++] = head[i];
    for (i = 0; i < body; i++) {
        f[n] = (uint8_t)((i * 31u + 7u) & 0x7Fu);
        sum += f[n++];
    }
    f[n++] = (uint8_t)(-(int32_t)sum & 0x7F);
    f[n++] = 0xF7;
    return n;
}

static void check(const char *what, const uint8_t *f, uint32_t n, uint32_t rt, uint32_t notes)
{
    int ok = ngot == n && !memcmp(got, f, n) && nrt == rt && nnote == notes && !um.drops;
    printf("  %s %s (%u bytes, %u clocks, %u notes)\n", ok ? "ok  " : "FAIL", what, ngot, nrt, nnote);
    fails += !ok;
    ngot = nrt = nnote = 0;
}

int main(void)
{
    static const uint8_t BANK[5] = {0x43, 0x00, 0x09, 0x20, 0x00}, VOICE[5] = {0x43, 0x00, 0x00, 0x01, 0x1B};
    static uint8_t f[4200], mix[8400];
    uint32_t n, i, m, rt, step;
    uart_midi_init();
    n = frame(f, BANK, 4096);
    if (n != 4104u)
        fails++, printf("  FAIL the bank is %u bytes\n", n);
    for (step = 0; step <= 3u; step++) {
        feed(f, n, step);
        check(step ? "a bank, a few bytes to a read" : "a bank, reads of every size", f, n, 0, 0);
    }
    feed(f, n, 64);
    check("a bank, 64 bytes to a read", f, n, 0, 0);
    for (m = rt = i = 0; i < n; i++) {   /* a clock after every fifth byte, and in the middle of each packet in turn */
        mix[m++] = f[i];
        if (i % 5u == 4u)
            mix[m++] = 0xF8, rt++;
    }
    feed(mix, m, 0);
    check("a bank with clocks between its bytes", f, n, rt, 0);
    n = frame(f, VOICE, 155);
    if (n != 163u)
        fails++, printf("  FAIL the voice is %u bytes\n", n);
    for (step = 0; step <= 3u; step++) {
        feed(f, n, step);
        check("one voice", f, n, 0, 0);
    }
    {   /* notes before and after, by running status; a frame cut short by a note gives no end, and the next is whole */
        static const uint8_t a[] = {0x90, 60, 100, 62, 100}, cut[] = {0xF0, 0x43, 0x00, 0x00, 0x01, 0x90, 64, 1};
        feed(a, sizeof a, 1);
        feed(f, n, 0);
        feed(a, sizeof a, 2);
        check("notes around a voice", f, n, 0, 4);
        feed(cut, sizeof cut, 0);
        if (ngot != 3u || got[0] != 0xF0 || nnote != 1u)
            fails++, printf("  FAIL a frame cut short: %u bytes, %u notes\n", ngot, nnote);
        ngot = nnote = 0;
        feed(f, n, 0);
        check("the voice after a frame cut short", f, n, 0, 0);
    }
    printf("trs sysex: %d failures\n", fails);
    return fails != 0;
}
