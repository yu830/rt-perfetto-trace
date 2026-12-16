#ifndef RT_TRACE_TIMESTAMP_H
#define RT_TRACE_TIMESTAMP_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize hardware cycle counter (DWT->CYCCNT on Cortex-M, monotonic clock on host). */
void     rt_trace_ts_init(uint32_t cpu_hz);
uint32_t rt_trace_ts_now(void);
uint32_t rt_trace_ts_freq_hz(void);

#ifdef __cplusplus
}
#endif

#endif /* RT_TRACE_TIMESTAMP_H */
