#include "rt_trace_rtthread.h"

static rt_trace_ctx_t *g_rtt_ctx = NULL;

void rt_trace_rtthread_bind(rt_trace_ctx_t *ctx) {
    g_rtt_ctx = ctx;
}

void rt_trace_rtthread_sched_hook(const rt_trace_rtt_thread_t *from, const rt_trace_rtt_thread_t *to) {
    if (!g_rtt_ctx) {
        return;
    }
    if (from) {
        rt_trace_emit(g_rtt_ctx, RT_EVT_TASK_SWITCH_OUT, 0u,
                      from->current_priority, from->id, to ? to->id : 0u);
    }
    if (to) {
        rt_trace_emit(g_rtt_ctx, RT_EVT_TASK_SWITCH_IN, 0u,
                      to->current_priority, to->id, from ? from->id : 0u);
    }
}

void rt_trace_rtthread_isr_enter(uint32_t irqn) {
    if (g_rtt_ctx) {
        rt_trace_emit(g_rtt_ctx, RT_EVT_ISR_ENTER, 0u, 255u, irqn, 0u);
    }
}

void rt_trace_rtthread_isr_leave(uint32_t irqn) {
    if (g_rtt_ctx) {
        rt_trace_emit(g_rtt_ctx, RT_EVT_ISR_EXIT, 0u, 255u, irqn, 0u);
    }
}
