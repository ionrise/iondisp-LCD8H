/*
 * Minimal register definitions for MindMotion MM32F103RBT6
 * (Cortex-M3, 128 KB flash, 20 KB SRAM, LQFP64).
 *
 * GPIO / RCC / AFIO / FLASH / IWDG are register-compatible with STM32F103.
 * UART and ADC are NOT - they use MindMotion's own layout (below).
 * Everything marked VERIFY should be checked against the MM32F103
 * reference manual before trusting it on hardware.
 */
#ifndef MM32F103_H
#define MM32F103_H
#include <stdint.h>

#define __IO volatile

/* ---------------- GPIO (STM32F1 compatible) ---------------- */
typedef struct {
    __IO uint32_t CRL, CRH, IDR, ODR, BSRR, BRR, LCKR;
} GPIO_TypeDef;
#define GPIOA ((GPIO_TypeDef *)0x40010800UL)
#define GPIOB ((GPIO_TypeDef *)0x40010C00UL)
#define GPIOC ((GPIO_TypeDef *)0x40011000UL)
#define GPIOD ((GPIO_TypeDef *)0x40011400UL)

/* 4-bit CNF:MODE values for CRL/CRH */
#define GPIO_IN_ANALOG   0x0u
#define GPIO_IN_FLOAT    0x4u
#define GPIO_IN_PULL     0x8u   /* pull-up/down selected by ODR bit */
#define GPIO_OUT_PP      0x3u   /* push-pull, 50 MHz */
#define GPIO_OUT_OD      0x7u
#define GPIO_AF_PP       0xBu

/* ---------------- AFIO ---------------- */
typedef struct {
    __IO uint32_t EVCR, MAPR, EXTICR[4];
} AFIO_TypeDef;
#define AFIO ((AFIO_TypeDef *)0x40010000UL)

/* ---------------- RCC (STM32F1 compatible for what we use) ---------------- */
typedef struct {
    __IO uint32_t CR, CFGR, CIR, APB2RSTR, APB1RSTR, AHBENR, APB2ENR, APB1ENR, BDCR, CSR;
} RCC_TypeDef;
#define RCC ((RCC_TypeDef *)0x40021000UL)
#define RCC_APB2_AFIO   (1u << 0)
#define RCC_APB2_GPIOA  (1u << 2)
#define RCC_APB2_GPIOB  (1u << 3)
#define RCC_APB2_GPIOC  (1u << 4)
#define RCC_APB2_GPIOD  (1u << 5)
#define RCC_APB2_ADC1   (1u << 9)
#define RCC_APB2_TIM1   (1u << 11)
#define RCC_APB2_UART1  (1u << 14)
#define RCC_APB1_TIM3   (1u << 1)
#define RCC_APB1_UART2  (1u << 17)

/* ---------------- UART (MindMotion layout - VERIFY) ---------------- */
typedef struct {
    __IO uint32_t TDR;   /* 0x00 transmit data */
    __IO uint32_t RDR;   /* 0x04 receive data */
    __IO uint32_t CSR;   /* 0x08 status */
    __IO uint32_t ISR;   /* 0x0C interrupt status */
    __IO uint32_t IER;   /* 0x10 interrupt enable */
    __IO uint32_t ICR;   /* 0x14 interrupt clear */
    __IO uint32_t GCR;   /* 0x18 global control */
    __IO uint32_t CCR;   /* 0x1C config (char len, parity, stop) */
    __IO uint32_t BRR;   /* 0x20 baud integer part */
    __IO uint32_t FRA;   /* 0x24 baud fractional part (1/16) */
} UART_TypeDef;
#define UART1 ((UART_TypeDef *)0x40013800UL)
#define UART2 ((UART_TypeDef *)0x40004400UL)
#define UART_CSR_TXC      (1u << 0)
#define UART_CSR_RXAVL    (1u << 1)
#define UART_CSR_TXFULL   (1u << 2)
#define UART_INT_RX       (1u << 1)
#define UART_GCR_EN       (1u << 0)
#define UART_GCR_RXEN     (1u << 3)
#define UART_GCR_TXEN     (1u << 4)
#define UART_CCR_CHAR8    (3u << 4)

/* ---------------- ADC (MindMotion layout, checked against vendor SVD; channels 0-7 = PA0-PA7 only) ---------------- */
typedef struct {
    __IO uint32_t ADDATA;  /* 0x00 */
    __IO uint32_t ADCFG;   /* 0x04 */
    __IO uint32_t ADCR;    /* 0x08 */
    __IO uint32_t ADCHS;   /* 0x0C channel enable bits */
    __IO uint32_t ADCMPR;  /* 0x10 */
    __IO uint32_t ADSTA;   /* 0x14 */
    __IO uint32_t ADDR[16];/* 0x18.. per-channel results */
} ADC_TypeDef;
#define ADC1 ((ADC_TypeDef *)0x40012400UL)
#define ADC_CFG_EN        (1u << 0)
#define ADC_CFG_PRE_MAX   (7u << 4)   /* ADCPRE bits 4-6 (from vendor SVD) */
#define ADC_CFG_SAM_MAX   (7u << 10)  /* SAMCTL bits 10-12: longest sample time */
#define ADC_CR_START      (1u << 8)
#define ADC_STA_IF        (1u << 0)

/* ---------------- FLASH (STM32F1 compatible) ---------------- */
typedef struct {
    __IO uint32_t ACR, KEYR, OPTKEYR, SR, CR, AR, RESERVED, OBR, WRPR;
} FLASH_TypeDef;
#define FLASH ((FLASH_TypeDef *)0x40022000UL)
#define FLASH_KEY1  0x45670123UL
#define FLASH_KEY2  0xCDEF89ABUL
#define FLASH_SR_BSY   (1u << 0)
#define FLASH_SR_EOP   (1u << 5)
#define FLASH_CR_PG    (1u << 0)
#define FLASH_CR_PER   (1u << 1)
#define FLASH_CR_STRT  (1u << 6)
#define FLASH_CR_LOCK  (1u << 7)

/* ---------------- TIM1 (STM32-compatible layout, per vendor SVD) ---------------- */
typedef struct {
    __IO uint32_t CR1, CR2, SMCR, DIER, SR, EGR, CCMR1, CCMR2, CCER, CNT, PSC, ARR, RCR,
                  CCR1, CCR2, CCR3, CCR4, BDTR, DCR, DMAR;
} TIM_TypeDef;
#define TIM1 ((TIM_TypeDef *)0x40012C00UL)
#define TIM3 ((TIM_TypeDef *)0x40000400UL)

/* ---------------- Debug freeze (MM32 location, per vendor SVD) ---------------- */
#define DBG_CR        (*(__IO uint32_t *)0x40007084UL)
#define DBG_IWDG_STOP (1u << 8)

/* ---------------- Second MCU found in KT-LCD8H displays ----------------
 * Some LCD8H boards carry a Cortex-M4 with 256 KB flash (DBG IDCODE 0x70030240, probably Artery
 * AT32F403) instead of the MM32F103. GPIO, TIM, IWDG, FLASH and SysTick are the same; RCC PLL,
 * UART and ADC use the STM32F1 layout. Detected at run time from the CPUID part number. */
#define SCB_CPUID (*(__IO uint32_t *)0xE000ED00UL)
static inline int chip_is_at32(void) { return ((SCB_CPUID >> 4) & 0xFFFu) == 0xC24u; }

typedef struct { __IO uint32_t SR, DR, BRR, CR1, CR2, CR3, GTPR; } USART_TypeDef;
#define USART_SR_ORE    (1u << 3)
#define USART_SR_RXNE   (1u << 5)
#define USART_SR_TXE    (1u << 7)
#define USART_CR1_RE    (1u << 2)
#define USART_CR1_TE    (1u << 3)
#define USART_CR1_RXNEIE (1u << 5)
#define USART_CR1_UE    (1u << 13)

typedef struct {
    __IO uint32_t SR, CR1, CR2, SMPR1, SMPR2, JOFR[4], HTR, LTR, SQR1, SQR2, SQR3, JSQR, JDR[4], DR;
} ADCF1_TypeDef;
#define ADCF1 ((ADCF1_TypeDef *)0x40012400UL)
#define DBGMCU_CR (*(__IO uint32_t *)0xE0042004UL)

/* ---------------- IWDG ---------------- */
typedef struct { __IO uint32_t KR, PR, RLR, SR; } IWDG_TypeDef;
#define IWDG ((IWDG_TypeDef *)0x40003000UL)

/* ---------------- Cortex-M3 core ---------------- */
typedef struct { __IO uint32_t CTRL, LOAD, VAL, CALIB; } SysTick_TypeDef;
#define SysTick ((SysTick_TypeDef *)0xE000E010UL)
#define NVIC_ISER ((__IO uint32_t *)0xE000E100UL)
#define SCB_AIRCR (*(__IO uint32_t *)0xE000ED0CUL)
#define SCB_VTOR  (*(__IO uint32_t *)0xE000ED08UL)

#define UART1_IRQn 37
#define UART2_IRQn 38

static inline void nvic_enable(int irq) { NVIC_ISER[irq >> 5] = 1u << (irq & 31); }
static inline void irq_disable(void) { __asm volatile("cpsid i" ::: "memory"); }
static inline void irq_enable(void)  { __asm volatile("cpsie i" ::: "memory"); }
static inline void system_reset(void) { SCB_AIRCR = 0x05FA0004UL; for (;;) {} }

#endif
