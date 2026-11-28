/* RAM-resident page programmer for tools/swd_flash.py (both LCD8H chips: MM32F103 and the Cortex-M4 one).
 * The host erases the pages, unlocks the flash and loads up to 8 KB at 0x20001000; params at 0x20000F00:
 * [0]=dst [1]=halfwords -> [2]=program errors [3]=mismatches [4]=0x600DF00D when done. Waits for BSY after
 * every halfword (the Cortex-M4 chip doesn't stall the bus while busy: back-to-back writes corrupt). */
#define REG(a) (*(volatile unsigned *)(a))
#define FLASH_SR REG(0x4002200C)
#define FLASH_CR REG(0x40022010)
#define P ((volatile unsigned *)0x20000F00)

__attribute__((section(".entry"), used, noreturn)) void entry(void) {
    const unsigned short *src = (const unsigned short *)0x20001000;
    volatile unsigned short *dst = (volatile unsigned short *)P[0];
    unsigned n = P[1], err = 0, mis = 0;
    FLASH_SR = 0x34;
    FLASH_CR = 0x01;                                  /* PG */
    for (unsigned i = 0; i < n; i++) {
        if (src[i] == 0xFFFF) continue;
        dst[i] = src[i];
        while (FLASH_SR & 1) {}
        if (FLASH_SR & 0x14) { err++; FLASH_SR = 0x14; }
    }
    FLASH_CR = 0;
    for (unsigned i = 0; i < n; i++) if (dst[i] != src[i]) mis++;
    P[2] = err; P[3] = mis; P[4] = 0x600DF00D;
    for (;;) __asm volatile("bkpt #0");
}
