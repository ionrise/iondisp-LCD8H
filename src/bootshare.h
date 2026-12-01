/*
 * bootshare.h - what the UART bootloader (boot/boot.c) and the application agree on.
 *
 * Flash layout (both chips):
 *   0x08000000  bootloader, 8 KB (only ever written over SWD)
 *   0x08002000  application, up to 116 KB: vector table, header at +0x140, code, CRC-32 trailer
 *   0x0801F000  data pages (error log, profile, settings, odometer) - MM32; the AT32 keeps them
 *               at 0x0803E000 (see settings.c), the application area is the same on both.
 *
 * The bootloader starts the application only when the header is valid and the CRC-32 (zlib) of
 * [APP_START, header.end) matches the word stored at header.end, so an interrupted update never
 * runs. It stays in the bootloader when the application asks for it (BOOT_REQ in RAM + reset),
 * when UP is held while switching on, or when there is no valid application.
 */
#ifndef BOOTSHARE_H
#define BOOTSHARE_H
#include <stdint.h>

#define BOOT_SIZE       0x2000u
#define APP_START       (0x08000000u + BOOT_SIZE)
#define APP_MAX         (116u * 1024u)
#define APP_HDR_OFF     0x140u                 /* after the 76-word vector table */
#define APP_MAGIC       0x50504149u            /* "IAPP" */

#define BOOT_REQ_ADDR   0x20004FF0u            /* above the stack (_estack), survives a reset */
#define BOOT_REQ_MAGIC  0xB0070AD5u
#define BOOT_REQ        (*(volatile uint32_t *)BOOT_REQ_ADDR)

typedef struct {
    uint32_t magic;          /* APP_MAGIC */
    uint32_t end;            /* address of the CRC-32 trailer = end of the image */
    char     ver[24];        /* firmware version, 0-terminated */
} app_header_t;
#define APP_HEADER ((const app_header_t *)(APP_START + APP_HDR_OFF))

/* sent by the PC to the running application (9600 baud, or 1200 in Bafang mode): reboot into
 * the bootloader */
#define BOOT_ENTER_SEQ  "\x7EIONBOOT"
#define BOOT_ENTER_LEN  8u

/* bootloader link: 9600 8N1 at the start (the PC may switch the speed with CMD_BAUD).
 * PC -> display:  A5 cmd lenL lenH payload[len] crcL crcH
 * display -> PC:  5A status lenL lenH payload[len] crcL crcH
 * crc = CRC-16/CCITT-FALSE (init 0xFFFF, poly 0x1021) over everything after the first byte. */
#define BL_SOF_CMD      0xA5u
#define BL_SOF_REPLY    0x5Au
#define BL_MAX_DATA     256u
enum {
    CMD_INFO  = 0x01,        /* -> ver, chip (0 MM32 / 1 AT32), page size u16, app start u32, app max u32,
                                   app ok, app version[24] */
    CMD_BAUD  = 0x02,        /* baud u32: answered at the old speed, then switched; back to 9600 when
                                nothing valid arrives within 1.5 s */
    CMD_ERASE = 0x03,        /* offset u32, length u32 (relative to APP_START) */
    CMD_WRITE = 0x04,        /* offset u32, data[n <= 256], n even */
    CMD_CHECK = 0x05,        /* -> app ok, crc u32, end u32 */
    CMD_RUN   = 0x06,        /* start the new application (MM32: reset; AT32: power off - this chip
                                only loads a new image after a power cycle) */
};
enum { ST_OK = 0, ST_BAD_CMD = 1, ST_BAD_ARG = 2, ST_FLASH = 3, ST_VERIFY = 4 };
#define BOOT_VERSION    1u

#endif
