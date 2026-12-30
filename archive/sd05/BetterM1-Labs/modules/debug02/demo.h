#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void demo_init(uint32_t session, uint32_t now);
bool demo_poll(uint32_t now, bool connected);
int debug_request(uint8_t type, const uint8_t *payload, size_t n,
                  uint8_t *out, size_t *out_n);
