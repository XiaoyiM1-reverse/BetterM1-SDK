#pragma once
#include <stdint.h>
void telemetry_reset(void);
void telemetry_step(uint32_t *rx, uint32_t *tx);
