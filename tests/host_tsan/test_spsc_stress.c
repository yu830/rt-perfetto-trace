#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "rt_trace/trace_core.h"

#define RB_CAP 4096u
#define TOTAL_EVENTS 2000000u

static rt_trace_event_t g_storage[RB_CAP];
static rt_spsc_rb_t g_rb;
static _Atomic bool g_done = false;

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void *producer_fn(void *arg) {
    (void)arg;
    for (uint32_t i = 0; i < TOTAL_EVENTS; ++i) {
        rt_trace_event_t evt = {
            .ts = i * 10u,
            .type = (uint16_t)((i % 10u) + 1u),
            .core_id = 0u,
            .prio = (uint8_t)(i & 0x1Fu),
            .obj_id = i,
            .arg = i ^ 0xA5A55A5Au
        };
        while (!rt_spsc_push(&g_rb, &evt)) {
            /* Busy-spin backpressure test: verify zero corruption under contention */
        }
    }
    atomic_store_explicit(&g_done, true, memory_order_release);
    return NULL;
}

static void *consumer_fn(void *arg) {
    uint32_t *received_out = (uint32_t *)arg;
    rt_trace_event_t batch[64];
    uint32_t expected = 0;

    while (expected < TOTAL_EVENTS) {
        size_t n = rt_spsc_pop_batch(&g_rb, batch, 64);
        for (size_t i = 0; i < n; ++i) {
            assert(batch[i].obj_id == expected);
            assert(batch[i].arg == (expected ^ 0xA5A55A5Au));
            assert(batch[i].ts == expected * 10u);
            expected++;
        }
    }
    *received_out = expected;
    return NULL;
}

static uint32_t g_fake_ts = 0;
static uint32_t fake_ts_fn(void) { return g_fake_ts; }

static void test_drop_accounting_and_scenario_dump(const char *dump_path) {
    static rt_trace_event_t small_buf[16];
    rt_trace_ctx_t ctx;
    assert(rt_trace_init(&ctx, small_buf, 16, fake_ts_fn));

    /* Fill 16 slots then force 5 drops */
    for (uint32_t i = 0; i < 21; ++i) {
        g_fake_ts = i * 100u;
        bool ok = rt_trace_emit(&ctx, RT_EVT_COUNTER, 0, 1, 100, i);
        assert(ok == (i < 16));
    }
    assert(rt_spsc_dropped(&ctx.rb) == 5u);
    assert(rt_spsc_high_watermark(&ctx.rb) == 16u);

    /* Now generate a realistic RTOS scenario with ISR bursts + Priority Inversion */
    static rt_trace_event_t scen_buf[256];
    assert(rt_trace_init(&ctx, scen_buf, 256, fake_ts_fn));

    /* Priorities: higher number = higher priority (FreeRTOS style) */
    /* Task 1 (low=1) locks Mutex 99 at t=1000ns */
    g_fake_ts = 1000; rt_trace_emit(&ctx, RT_EVT_TASK_SWITCH_IN, 0, 1, 1, 0);
    g_fake_ts = 1200; rt_trace_emit(&ctx, RT_EVT_MUTEX_LOCK,     0, 1, 99, 1);
    /* Task 3 (high=5) wakes up, tries Mutex 99, blocks at t=2000ns */
    g_fake_ts = 1800; rt_trace_emit(&ctx, RT_EVT_TASK_SWITCH_OUT, 0, 1, 1, 3);
    g_fake_ts = 1850; rt_trace_emit(&ctx, RT_EVT_TASK_SWITCH_IN,  0, 5, 3, 0);
    g_fake_ts = 2000; rt_trace_emit(&ctx, RT_EVT_MUTEX_BLOCK,     0, 5, 99, 1);
    g_fake_ts = 2050; rt_trace_emit(&ctx, RT_EVT_TASK_SWITCH_OUT, 0, 5, 3, 2);
    /* Task 2 (medium=3) preempts low-prio owner Task 1 for 50us -> Priority Inversion! */
    g_fake_ts = 2100; rt_trace_emit(&ctx, RT_EVT_TASK_SWITCH_IN,  0, 3, 2, 0);
    /* Inject 3 ISR bursts during Task 2 */
    uint32_t isr_starts[3] = {10000, 25000, 40000};
    uint32_t isr_durs[3]   = {1200,  3500,  8900};
    for (int k = 0; k < 3; ++k) {
        g_fake_ts = isr_starts[k];              rt_trace_emit(&ctx, RT_EVT_ISR_ENTER, 0, 255, 16, 0);
        g_fake_ts = isr_starts[k] + isr_durs[k]; rt_trace_emit(&ctx, RT_EVT_ISR_EXIT,  0, 255, 16, 0);
    }
    g_fake_ts = 52100; rt_trace_emit(&ctx, RT_EVT_TASK_SWITCH_OUT, 0, 3, 2, 1);
    /* Task 1 resumes and unlocks Mutex 99 */
    g_fake_ts = 52200; rt_trace_emit(&ctx, RT_EVT_TASK_SWITCH_IN,  0, 1, 1, 0);
    g_fake_ts = 53000; rt_trace_emit(&ctx, RT_EVT_MUTEX_UNLOCK,    0, 1, 99, 1);
    g_fake_ts = 53100; rt_trace_emit(&ctx, RT_EVT_TASK_SWITCH_OUT, 0, 1, 1, 3);
    /* Task 3 finally runs */
    g_fake_ts = 53200; rt_trace_emit(&ctx, RT_EVT_TASK_SWITCH_IN,  0, 5, 3, 0);
    g_fake_ts = 53300; rt_trace_emit(&ctx, RT_EVT_MUTEX_LOCK,      0, 5, 99, 3);
    g_fake_ts = 55000; rt_trace_emit(&ctx, RT_EVT_TASK_SWITCH_OUT, 0, 5, 3, 0);

    uint8_t pkt[4096];
    size_t pkt_len = rt_trace_flush_packet(&ctx, pkt, sizeof(pkt), 256);
    assert(pkt_len > sizeof(rt_trace_packet_hdr_t));

    if (dump_path) {
        FILE *fp = fopen(dump_path, "wb");
        assert(fp != NULL);
        assert(fwrite(pkt, 1, pkt_len, fp) == pkt_len);
        fclose(fp);
    }
}

int main(int argc, char **argv) {
    const char *dump_path = (argc > 1) ? argv[1] : NULL;
    test_drop_accounting_and_scenario_dump(dump_path);

    assert(rt_spsc_init(&g_rb, g_storage, RB_CAP));
    pthread_t pt, ct;
    uint32_t received = 0;

    uint64_t t0 = now_ns();
    assert(pthread_create(&ct, NULL, consumer_fn, &received) == 0);
    assert(pthread_create(&pt, NULL, producer_fn, NULL) == 0);
    pthread_join(pt, NULL);
    pthread_join(ct, NULL);
    uint64_t t1 = now_ns();

    assert(received == TOTAL_EVENTS);
    double sec = (double)(t1 - t0) / 1e9;
    double rate = (double)TOTAL_EVENTS / sec;
    printf("SPSC PASS: %u events in %.4f s (%.2f M events/s, %.1f ns/event, high_wm=%u, busy_retries_dropped=%u)\n",
           received, sec, rate / 1e6, (sec * 1e9) / (double)TOTAL_EVENTS,
           rt_spsc_high_watermark(&g_rb), rt_spsc_dropped(&g_rb));
    return 0;
}
