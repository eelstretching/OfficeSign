#pragma once
#include <stdint.h>
extern uint64_t gFakeUs;
static inline uint64_t time_us_64() { return gFakeUs; }
