#ifndef RT_TRACE_FREERTOS_HOOKS_H
#define RT_TRACE_FREERTOS_HOOKS_H

#include <stdint.h>
#include "rt_trace/trace_core.h"

extern rt_trace_ctx_t *g_rt_trace_ctx;
extern volatile uint8_t g_rt_trace_cur_prio;
extern uint32_t rt_trace_lookup_task_id(const void *tcb);
extern uint8_t  rt_trace_lookup_task_prio(const void *tcb);
extern uint32_t rt_trace_lookup_obj_id(const void *obj);

#define traceTASK_SWITCHED_IN()                                                 \
    do {                                                                        \
        if (g_rt_trace_ctx) {                                                   \
            uint8_t p = rt_trace_lookup_task_prio(pxCurrentTCB);                \
            g_rt_trace_cur_prio = p;                                            \
            rt_trace_emit(g_rt_trace_ctx, RT_EVT_TASK_SWITCH_IN, 0u,            \
                          p, rt_trace_lookup_task_id(pxCurrentTCB), 0u);        \
        }                                                                       \
    } while (0)

#define traceTASK_SWITCHED_OUT()                                                \
    do {                                                                        \
        if (g_rt_trace_ctx) {                                                   \
            rt_trace_emit(g_rt_trace_ctx, RT_EVT_TASK_SWITCH_OUT, 0u,           \
                          rt_trace_lookup_task_prio(pxCurrentTCB),              \
                          rt_trace_lookup_task_id(pxCurrentTCB), 0u);           \
        }                                                                       \
    } while (0)

#define traceBLOCKING_ON_QUEUE_RECEIVE(pxQueue)                                 \
    do {                                                                        \
        if (g_rt_trace_ctx) {                                                   \
            uint32_t oid = rt_trace_lookup_obj_id(pxQueue);                     \
            if (oid != 0u) {                                                    \
                rt_trace_emit(g_rt_trace_ctx, RT_EVT_MUTEX_BLOCK, 0u,           \
                              g_rt_trace_cur_prio, oid, 0u);                    \
            }                                                                   \
        }                                                                       \
    } while (0)

#define traceQUEUE_RECEIVE(pxQueue)                                             \
    do {                                                                        \
        if (g_rt_trace_ctx) {                                                   \
            uint32_t oid = rt_trace_lookup_obj_id(pxQueue);                     \
            if (oid != 0u) {                                                    \
                rt_trace_emit(g_rt_trace_ctx, RT_EVT_MUTEX_LOCK, 0u,            \
                              g_rt_trace_cur_prio, oid, 0u);                    \
            }                                                                   \
        }                                                                       \
    } while (0)

#define traceQUEUE_SEND(pxQueue)                                                \
    do {                                                                        \
        if (g_rt_trace_ctx) {                                                   \
            uint32_t oid = rt_trace_lookup_obj_id(pxQueue);                     \
            if (oid != 0u) {                                                    \
                rt_trace_emit(g_rt_trace_ctx, RT_EVT_MUTEX_UNLOCK, 0u,          \
                              g_rt_trace_cur_prio, oid, 0u);                    \
            }                                                                   \
        }                                                                       \
    } while (0)

#endif /* RT_TRACE_FREERTOS_HOOKS_H */
