#define _POSIX_C_SOURCE 200809L
#include "rt_trace/timestamp.h"

static uint32_t g_cpu_hz = 1000000000u;

#if defined(__arm__) || defined(__thumb__)
/* ARMv7-M / ARMv8-M CoreDebug & DWT registers (CMSIS-independent) */
#define COREDEBUG_DEMCR (*(volatile uint32_t *)0xE000EDFCu)
#define DWT_CTRL        (*(volatile uint32_t *)0xE0001000u)
#define DWT_CYCCNT      (*(volatile uint32_t *)0xE0001004u)
#define DWT_LAR         (*(volatile uint32_t *)0xE0001FB0u)

#define DEMCR_TRCENA_BIT    (1u << 24)
#define DWT_CTRL_CYCCNTENA  (1u << 0)

void rt_trace_ts_init(uint32_t cpu_hz) {
    g_cpu_hz = cpu_hz ? cpu_hz : 168000000u;
    COREDEBUG_DEMCR |= DEMCR_TRCENA_BIT;
    /* Unlock DWT on Cortex-M7 / some M33 cores if LAR is implemented */
    DWT_LAR = 0xC5ACCE55u;
    DWT_CYCCNT = 0u;
    DWT_CTRL |= DWT_CTRL_CYCCNTENA;
}

uint32_t rt_trace_ts_now(void) {
    return DWT_CYCCNT;
}
#else
#include <time.h>

void rt_trace_ts_init(uint32_t cpu_hz) {
    g_cpu_hz = cpu_hz ? cpu_hz : 1000000000u;
}

uint32_t rt_trace_ts_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec);
}
#endif

uint32_t rt_trace_ts_freq_hz(void) {
    return g_cpu_hz;
}
