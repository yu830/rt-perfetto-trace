#ifndef RT_TRACE_FREERTOS_H
#define RT_TRACE_FREERTOS_H

#include <stdint.h>
#include "rt_trace/trace_core.h"

/*
 * Drop-in FreeRTOSConfig.h trace hook bindings.
 * Define RT_TRACE_FREERTOS_CTX to your static rt_trace_ctx_t* before including,
 * or call rt_trace_freertos_bind(&ctx) during boot before vTaskStartScheduler().
 */
extern rt_trace_ctx_t *g_rt_trace_freertos_ctx;

static inline void rt_trace_freertos_bind(rt_trace_ctx_t *ctx) {
    g_rt_trace_freertos_ctx = ctx;
}

static inline uint32_t rt_trace_ptr_id(const void *p) {
    return (uint32_t)(uintptr_t)p;
}

#ifndef RT_TRACE_CORE_ID
#define RT_TRACE_CORE_ID() (0u)
#endif

#define traceTASK_SWITCHED_IN()                                                 \
    do {                                                                        \
        if (g_rt_trace_freertos_ctx) {                                          \
            rt_trace_emit(g_rt_trace_freertos_ctx, RT_EVT_TASK_SWITCH_IN,       \
                          (uint8_t)RT_TRACE_CORE_ID(),                          \
                          (uint8_t)pxCurrentTCB->uxPriority,                    \
                          rt_trace_ptr_id(pxCurrentTCB), 0u);                   \
        }                                                                       \
    } while (0)

#define traceTASK_SWITCHED_OUT()                                                \
    do {                                                                        \
        if (g_rt_trace_freertos_ctx) {                                          \
            rt_trace_emit(g_rt_trace_freertos_ctx, RT_EVT_TASK_SWITCH_OUT,      \
                          (uint8_t)RT_TRACE_CORE_ID(),                          \
                          (uint8_t)pxCurrentTCB->uxPriority,                    \
                          rt_trace_ptr_id(pxCurrentTCB), 0u);                   \
        }                                                                       \
    } while (0)

#define traceBLOCKING_ON_QUEUE_RECEIVE(pxQueue)                                 \
    do {                                                                        \
        if (g_rt_trace_freertos_ctx) {                                          \
            rt_trace_emit(g_rt_trace_freertos_ctx, RT_EVT_MUTEX_BLOCK,          \
                          (uint8_t)RT_TRACE_CORE_ID(),                          \
                          (uint8_t)pxCurrentTCB->uxPriority,                    \
                          rt_trace_ptr_id(pxQueue),                             \
                          rt_trace_ptr_id(pxCurrentTCB));                       \
        }                                                                       \
    } while (0)

#define RT_TRACE_FREERTOS_ISR_ENTER(irqn)                                       \
    do {                                                                        \
        if (g_rt_trace_freertos_ctx) {                                          \
            rt_trace_emit(g_rt_trace_freertos_ctx, RT_EVT_ISR_ENTER,            \
                          (uint8_t)RT_TRACE_CORE_ID(), 255u, (uint32_t)(irqn), 0u); \
        }                                                                       \
    } while (0)

#define RT_TRACE_FREERTOS_ISR_EXIT(irqn)                                        \
    do {                                                                        \
        if (g_rt_trace_freertos_ctx) {                                          \
            rt_trace_emit(g_rt_trace_freertos_ctx, RT_EVT_ISR_EXIT,             \
                          (uint8_t)RT_TRACE_CORE_ID(), 255u, (uint32_t)(irqn), 0u); \
        }                                                                       \
    } while (0)

#endif /* RT_TRACE_FREERTOS_H */
