#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
typedef struct {
    void *ctx;
    uint32_t (*read32)(void *,uint32_t);
    void (*write32)(void *,uint32_t,uint32_t);
    bool (*now_ms)(void *,uint32_t *);
    bool (*dma_map)(void *,void *,size_t,uint32_t *);
    bool (*dma_prepare)(void *,void *,size_t,bool);
    bool (*dma_complete)(void *,void *,size_t,bool);
    void (*barrier)(void *);
    bool (*owned)(void *);
    void (*event)(void *,unsigned,uint32_t,uint32_t,uint32_t);
} bm_fotg210_hal_t;
