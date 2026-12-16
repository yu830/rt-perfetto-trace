#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "rt_trace/trace_core.h"
#include "rt_trace/timestamp.h"
#include "rt_trace_freertos.h"
#include "rt_trace_rtthread.h"

rt_trace_ctx_t *g_rt_trace_freertos_ctx = NULL;

typedef struct { uint32_t uxPriority; } fake_tcb_t;
static fake_tcb_t *pxCurrentTCB = NULL;

static uint32_t g_ts = 0;
static uint32_t fake_ts(void) { return g_ts; }

static void test_spsc_edges(void) {
    rt_spsc_rb_t rb;
    rt_trace_event_t buf[8];
    assert(!rt_spsc_init(&rb, buf, 0));
    assert(!rt_spsc_init(&rb, buf, 1));
    assert(!rt_spsc_init(&rb, buf, 6)); /* non-power-of-two */
    assert(rt_spsc_init(&rb, buf, 8));

    /* Wrap-around test: push/pop 100 events through 8-slot ring */
    for (uint32_t i = 0; i < 100; ++i) {
        rt_trace_event_t in = { .ts = i, .type = RT_EVT_COUNTER, .obj_id = i, .arg = i * 3u };
        rt_trace_event_t out;
        assert(rt_spsc_push(&rb, &in));
        assert(rt_spsc_pop_batch(&rb, &out, 1) == 1);
        assert(out.obj_id == i && out.arg == i * 3u);
    }
    assert(rt_spsc_used(&rb) == 0);
    assert(rt_spsc_dropped(&rb) == 0);
}

static void test_freertos_and_rtthread_hooks(const char *dump_path) {
    static rt_trace_event_t stor[256];
    rt_trace_ctx_t ctx;
    assert(rt_trace_init(&ctx, stor, 256, fake_ts));

    /* 1. Exercise FreeRTOS hook macros */
    rt_trace_freertos_bind(&ctx);
    fake_tcb_t t_ctrl = { .uxPriority = 4 };
    pxCurrentTCB = &t_ctrl;
    uint32_t wake_ts[5] = { 100000, 200050, 300010, 399980, 500200 };
    for (int i = 0; i < 5; ++i) {
        g_ts = wake_ts[i];
        traceTASK_SWITCHED_IN();
        g_ts = wake_ts[i] + 5000;
        rt_trace_emit(&ctx, RT_EVT_COUNTER, 0, 4, 1, (uint32_t)(i + 1) * 10u);
        g_ts = wake_ts[i] + 8000;
        traceTASK_SWITCHED_OUT();
    }

    /* 2. Exercise RT-Thread hook callbacks + Priority Inversion */
    rt_trace_rtthread_bind(&ctx);
    rt_trace_rtt_thread_t t_low  = { .id = 10, .current_priority = 1 };
    rt_trace_rtt_thread_t t_med  = { .id = 20, .current_priority = 3 };
    rt_trace_rtt_thread_t t_high = { .id = 30, .current_priority = 5 };

    g_ts = 600000; rt_trace_rtthread_sched_hook(NULL, &t_low);
    g_ts = 600100; rt_trace_emit(&ctx, RT_EVT_MUTEX_LOCK, 0, 1, 77, 0);
    g_ts = 600500; rt_trace_rtthread_sched_hook(&t_low, &t_high);
    g_ts = 600600; rt_trace_emit(&ctx, RT_EVT_MUTEX_BLOCK, 0, 5, 77, 0);
    g_ts = 600700; rt_trace_rtthread_sched_hook(&t_high, &t_med);
    g_ts = 610000; rt_trace_rtthread_isr_enter(19);
    g_ts = 614200; rt_trace_rtthread_isr_leave(19);
    g_ts = 650700; rt_trace_rtthread_sched_hook(&t_med, &t_low);
    g_ts = 651000; rt_trace_emit(&ctx, RT_EVT_MUTEX_UNLOCK, 0, 1, 77, 0);
    g_ts = 651100; rt_trace_rtthread_sched_hook(&t_low, &t_high);
    g_ts = 652000; rt_trace_rtthread_sched_hook(&t_high, NULL);

    uint8_t pkt[4096];
    size_t len = rt_trace_flush_packet(&ctx, pkt, sizeof(pkt), 256);
    assert(len > sizeof(rt_trace_packet_hdr_t));

    if (dump_path) {
        FILE *fp = fopen(dump_path, "wb");
        assert(fp != NULL);
        assert(fwrite(pkt, 1, len, fp) == len);
        fclose(fp);
    }
}

int main(int argc, char **argv) {
    rt_trace_ts_init(168000000u);
    assert(rt_trace_ts_freq_hz() == 168000000u);
    test_spsc_edges();
    test_freertos_and_rtthread_hooks(argc > 1 ? argv[1] : NULL);
    printf("UNIT_CORE_AND_PORTS PASS\n");
    return 0;
}
