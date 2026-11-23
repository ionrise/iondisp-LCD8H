/* RAM-resident MM32F103 flash loader. Run by OpenOCD; params at 0x20000F00,
 * image at 0x20001000. Mass-erases, programs with CPU STRH, verifies with CPU reads,
 * stores results, then hits BKPT. */
#define REG(a) (*(volatile unsigned *)(a))
#define FLASH_KEYR REG(0x40022004)
#define FLASH_SR   REG(0x4002200C)
#define FLASH_CR   REG(0x40022010)
#define P ((volatile unsigned *)0x20000F00)  /* [0]=dst [1]=halfwords [2]=pgerr [3]=mismatch [4]=done [5]=first bad */

static void wait_bsy(void) { while (FLASH_SR & 1) {} }

__attribute__((section(".entry"), used, noreturn)) void entry(void) {
    const unsigned short *src = (const unsigned short *)0x20001000;
    volatile unsigned short *dst = (volatile unsigned short *)P[0];
    unsigned n = P[1], err = 0, mis = 0;
    P[5] = 0xFFFFFFFF;
    FLASH_KEYR = 0x45670123; FLASH_KEYR = 0xCDEF89AB;
    FLASH_SR = 0x34;
    FLASH_CR = 0x04; FLASH_CR = 0x44; wait_bsy(); FLASH_CR = 0;   /* mass erase */
    FLASH_SR = 0x34;
    FLASH_CR = 0x01;                                              /* PG */
    for (unsigned i = 0; i < n; i++) {
        if (src[i] == 0xFFFF) continue;
        dst[i] = src[i];
        wait_bsy();
        if (FLASH_SR & 0x14) { err++; FLASH_SR = 0x14; }
    }
    FLASH_CR = 0x80;                                              /* LOCK */
    for (unsigned i = 0; i < n; i++)
        if (dst[i] != src[i]) { if (!mis) P[5] = i * 2; mis++; }
    P[2] = err; P[3] = mis; P[4] = 0x600DF00D;
    for (;;) __asm volatile("bkpt #0");
}
