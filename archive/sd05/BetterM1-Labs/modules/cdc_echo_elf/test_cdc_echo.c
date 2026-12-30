#include "echo.h"
#include <stdio.h>
#include <string.h>

typedef struct {
    uint8_t input[300], output[300];
    size_t in_len, in_pos, out_len;
    unsigned read_calls, write_calls;
} fixture_t;

static uint32_t rd(void *ctx, void *dst, uint32_t capacity)
{
    fixture_t *f = ctx;
    size_t left = f->in_len - f->in_pos;
    size_t n = left < capacity ? left : capacity;
    ++f->read_calls;
    memcpy(dst, f->input + f->in_pos, n);
    f->in_pos += n;
    return (uint32_t)n;
}

static uint32_t wr(void *ctx, const void *src, uint32_t length)
{
    fixture_t *f = ctx;
    static const uint8_t caps[] = { 0, 3, 1, 64, 2, 128 };
    size_t cap = caps[f->write_calls % (sizeof caps / sizeof caps[0])];
    size_t n = length < cap ? length : cap;
    ++f->write_calls;
    memcpy(f->output + f->out_len, src, n);
    f->out_len += n;
    return (uint32_t)n;
}

int main(void)
{
    fixture_t f = { 0 };
    cdc_echo_t echo;
    size_t i;
    for (i = 0; i < sizeof f.input; ++i) f.input[i] = (uint8_t)(i * 73u + 11u);
    f.in_len = sizeof f.input;
    cdc_echo_init(&echo);
    for (i = 0; i < 1000 && f.out_len < f.in_len; ++i)
        if (!cdc_echo_step(&echo, rd, wr, &f)) return 1;
    if (f.out_len != f.in_len || memcmp(f.input, f.output, f.in_len) != 0) return 2;
    if (f.read_calls < 3 || f.write_calls <= f.read_calls) return 3;
    puts("cdc_echo partial-read/write order: PASS");
    return 0;
}
