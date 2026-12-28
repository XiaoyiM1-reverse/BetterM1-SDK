#ifndef BSP_SDHCI_H
#define BSP_SDHCI_H

/* Byte offsets for 32-bit host accesses. */
enum sdhci_reg {
    SDH_BLOCK=0x04, SDH_ARG=0x08, SDH_ISSUE=0x0c, SDH_RESP=0x10,
    SDH_RESP1=0x14, SDH_RESP3=0x1c,
    SDH_FIFO=0x20, SDH_PRESENT=0x24, SDH_HOST=0x28, SDH_CLOCK=0x2c,
    SDH_STATUS=0x30, SDH_ENABLE=0x34, SDH_SIGNAL=0x38, SDH_HOST2=0x3c,
    SDH_CAPS=0x40
};
#define SDH_CARD_STABLE 0x30000u
#define SDH_BUSY 0xb07u
#define SDH_NON_IDENT 0x3eu
#define SDH_NON_IDENT2 0xf0000u
#define SDH_RESET 0x07000000u
#define SDH_RESET_ALL 0x01000000u
#define SDH_POWER_MASK 0xf00u
#define SDH_POWER_33 0xf00u
#define SDH_CAP_33 0x01000000u
#define SDH_TIMEOUT_CAP 0x3fu
#define SDH_TIMEOUT_SHIFT 16u
#define SDH_INTERNAL 1u
#define SDH_LOCK 2u
#define SDH_CLOCK_ON 7u
#define SDH_DIV_MASK 0xffc0u
#define SDH_DIV_SHIFT 8u
#define SDH_MAX_SHIFT 8u
#define SDH_BASE_MHZ_MASK 0xff00u
#define SDH_BASE_MHZ_SHIFT 8u

#endif
