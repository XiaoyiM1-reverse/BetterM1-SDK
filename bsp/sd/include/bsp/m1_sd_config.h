#ifndef BSP_M1_SD_CONFIG_H
#define BSP_M1_SD_CONFIG_H

#define M1_SD_BASE 0x21a00000u
#define M1_SD_SOURCE_REG 0x30000a30u
#define M1_SD_SYS_REG 0x300a3000u
#define M1_SD_SOURCE_MASK 0xf1u
#define M1_SD_SRC_200 0x00u
#define M1_SD_SRC_100 0x20u
#define M1_SD_SRC_50  0x60u
#define M1_SD_SRC_24  0xf0u
#define M1_SD_MUX_REG 0x300a0000u
#define M1_SD_PAD_REG 0x300807b0u
#define M1_SD_GROUP_REG 0x300807c0u
#define M1_SD_GROUP_MASK 0x1fu
#define M1_SD_MUX_SPECIAL 0x9fu
#define M1_SD_MUX_OTHER 0xdfu
#define M1_SD_DIV_24 32u
#define M1_SD_TIMEOUT_24_FALLBACK 11u

/* Project policy, not hardware limits. */
#define M1_SD_MIN_HZ 100000u
#define M1_SD_IDENT_HZ 380000u
#define M1_SD_STABLE_SAMPLES 2u
#define M1_SD_REQUIRED_EVENTS 0x007f0023u

#endif
