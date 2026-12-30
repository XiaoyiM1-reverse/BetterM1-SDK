#pragma once
#include <stdint.h>
#include <stdbool.h>
bool logger_init(void);
void logger_reset(void);
void logger_step(uint32_t *rx, uint32_t *tx);
