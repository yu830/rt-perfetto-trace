#ifndef RT_TRACE_RTTHREAD_H
#define RT_TRACE_RTTHREAD_H

#include <stdint.h>
#include "rt_trace/trace_core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Minimal RT-Thread hook signatures (matches <rtthread.h> ABI) */
typedef struct rt_thread_stub {
    uint32_t id;
    uint8_t  current_priority;
} rt_trace_rtt_thread_t;

void rt_trace_rtthread_bind(rt_trace_ctx_t *ctx);
void rt_trace_rtthread_sched_hook(const rt_trace_rtt_thread_t *from, const rt_trace_rtt_thread_t *to);
void rt_trace_rtthread_isr_enter(uint32_t irqn);
void rt_trace_rtthread_isr_leave(uint32_t irqn);

#ifdef __cplusplus
}
#endif

#endif /* RT_TRACE_RTTHREAD_H */
