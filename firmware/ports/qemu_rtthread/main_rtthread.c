#include <stdint.h>
#include <stddef.h>
#include <rtthread.h>
#include <rthw.h>
#include "rt_trace/trace_core.h"

extern uint32_t _estack, _sidata, _sdata, _edata, _sbss, _ebss;
extern void PendSV_Handler(void);

/* Minimal freestanding memory intrinsics */
void *memset(void *s, int c, size_t n) {
    uint8_t *p = (uint8_t *)s;
    while (n--) *p++ = (uint8_t)c;
    return s;
}
void *memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
    return dst;
}

/* CMSDK APB UART0 on MPS2-AN385 */
#define UART0_DATA    (*(volatile uint32_t *)0x40004000u)
#define UART0_STATE   (*(volatile uint32_t *)0x40004004u)
#define UART0_CTRL    (*(volatile uint32_t *)0x40004008u)
#define UART0_BAUDDIV (*(volatile uint32_t *)0x40004010u)

/* Cortex-M3 SysTick & SCB */
#define SYST_CSR      (*(volatile uint32_t *)0xE000E010u)
#define SYST_RVR      (*(volatile uint32_t *)0xE000E014u)
#define SYST_CVR      (*(volatile uint32_t *)0xE000E018u)
#define SCB_ICSR      (*(volatile uint32_t *)0xE000ED04u)
#define ICSR_PENDSTSET (1u << 26)

static rt_trace_event_t g_rb_storage[1024];
static rt_trace_ctx_t   g_trace_ctx_inst;
static rt_trace_ctx_t  *g_rt_trace_ctx = NULL;
static volatile uint32_t g_tick_isr_count = 0;

static struct rt_thread g_ctrl_thread, g_low_thread, g_med_thread, g_high_thread;
static uint8_t g_ctrl_stack[1024] __attribute__((aligned(8)));
static uint8_t g_low_stack[1024]  __attribute__((aligned(8)));
static uint8_t g_med_stack[1024]  __attribute__((aligned(8)));
static uint8_t g_high_stack[1024] __attribute__((aligned(8)));

static struct rt_semaphore g_shared_sem;

/* Map RT-Thread thread pointer to stable numeric ID */
static uint32_t lookup_tid(rt_thread_t t) {
    if (t == &g_ctrl_thread) return 100u;
    if (t == &g_low_thread)  return 10u;
    if (t == &g_med_thread)  return 20u;
    if (t == &g_high_thread) return 30u;
    return 1u; /* tidle */
}

/* Convert RT-Thread priority (smaller = higher) to analyzer priority (larger = higher) */
static uint8_t norm_prio(rt_thread_t t) {
    if (!t) return 0u;
    uint8_t p = t->current_priority;
    return (p < 32u) ? (uint8_t)(31u - p) : 0u;
}

static void uart0_init(void) {
    UART0_BAUDDIV = 16u;
    UART0_CTRL = 1u;
}

static void uart0_write(const uint8_t *buf, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        while (UART0_STATE & 1u) {}
        UART0_DATA = buf[i];
    }
}

static void semihost_exit(int code) {
    uint32_t params[2] = { 0x20026u, (uint32_t)code };
    __asm__ volatile (
        "mov r0, #0x20\n"
        "mov r1, %0\n"
        "bkpt #0xAB\n"
        : : "r"(params) : "r0", "r1", "memory"
    );
    while (1) {}
}

static uint32_t rtt_ts_ns(void) {
    uint32_t t1, cvr, t2, rvr, pend;
    do {
        t1   = g_tick_isr_count;
        cvr  = SYST_CVR;
        rvr  = SYST_RVR;
        pend = SCB_ICSR & ICSR_PENDSTSET;
        t2   = g_tick_isr_count;
    } while (t1 != t2);
    uint32_t reload = (rvr > 0u) ? (rvr + 1u) : 25000u;
    if (pend && cvr > (reload / 2u)) {
        t1++;
    }
    uint32_t elapsed = (cvr <= reload) ? (reload - cvr) : 0u;
    return t1 * 1000000u + elapsed * 40u;
}

/* RT-Thread kernel hooks */
static void hook_sched(rt_thread_t from, rt_thread_t to) {
    if (!g_rt_trace_ctx) return;
    if (from) {
        rt_trace_emit(g_rt_trace_ctx, RT_EVT_TASK_SWITCH_OUT, 0u,
                      norm_prio(from), lookup_tid(from), lookup_tid(to));
    }
    if (to) {
        rt_trace_emit(g_rt_trace_ctx, RT_EVT_TASK_SWITCH_IN, 0u,
                      norm_prio(to), lookup_tid(to), lookup_tid(from));
    }
}

static void hook_isr_enter(void) {
    if (g_rt_trace_ctx) {
        rt_trace_emit(g_rt_trace_ctx, RT_EVT_ISR_ENTER, 0u, 255u, 15u, g_tick_isr_count);
    }
}

static void hook_isr_leave(void) {
    if (g_rt_trace_ctx) {
        rt_trace_emit(g_rt_trace_ctx, RT_EVT_ISR_EXIT, 0u, 255u, 15u, g_tick_isr_count);
    }
}

static void hook_obj_trytake(struct rt_object *obj) {
    if (!g_rt_trace_ctx || obj != &g_shared_sem.parent.parent) return;
    if (g_shared_sem.value == 0u) {
        rt_thread_t cur = rt_thread_self();
        rt_trace_emit(g_rt_trace_ctx, RT_EVT_MUTEX_BLOCK, 0u, norm_prio(cur), 77u, lookup_tid(cur));
    }
}

static void hook_obj_take(struct rt_object *obj) {
    if (!g_rt_trace_ctx || obj != &g_shared_sem.parent.parent) return;
    rt_thread_t cur = rt_thread_self();
    rt_trace_emit(g_rt_trace_ctx, RT_EVT_MUTEX_LOCK, 0u, norm_prio(cur), 77u, lookup_tid(cur));
}

static void hook_obj_put(struct rt_object *obj) {
    if (!g_rt_trace_ctx || obj != &g_shared_sem.parent.parent) return;
    rt_thread_t cur = rt_thread_self();
    rt_trace_emit(g_rt_trace_ctx, RT_EVT_MUTEX_UNLOCK, 0u, norm_prio(cur), 77u, lookup_tid(cur));
}

static void busy_loops(uint32_t n) {
    for (volatile uint32_t i = 0; i < n; ++i) {
        __asm__ volatile ("nop");
    }
}

void SysTick_Handler(void) {
    g_tick_isr_count++;
    rt_interrupt_enter();
    rt_tick_increase();
    rt_interrupt_leave();
}

static void finish_and_flush(void) {
    (void)rt_hw_interrupt_disable();
    g_rt_trace_ctx = NULL;

    static uint8_t pkt_buf[1024];
    size_t n;
    while ((n = rt_trace_flush_packet(&g_trace_ctx_inst, pkt_buf, sizeof(pkt_buf), 60u)) > 0u) {
        uart0_write(pkt_buf, n);
    }
    semihost_exit(0);
}

/* Periodic 5ms control thread (RT-Thread prio 12 -> norm_prio 19) */
static void ctrl_entry(void *arg) {
    (void)arg;
    for (int i = 0; i < 6; ++i) {
        busy_loops(1500u);
        rt_trace_emit(&g_trace_ctx_inst, RT_EVT_COUNTER, 0u, 19u, 1u, rt_spsc_used(&g_trace_ctx_inst.rb));
        rt_thread_delay(5);
    }
    while (1) { rt_thread_delay(100); }
}

/* Low priority (RT-Thread prio 25 -> norm_prio 6): grabs binary sem at t=0, holds across High/Med */
static void low_entry(void *arg) {
    (void)arg;
    rt_sem_take(&g_shared_sem, RT_WAITING_FOREVER);
    while (rt_tick_get() < 12u) { __asm__ volatile ("nop"); }
    rt_sem_release(&g_shared_sem);
    while (1) { rt_thread_delay(100); }
}

/* Medium priority (RT-Thread prio 18 -> norm_prio 13): wakes at t=6ms and hogs CPU -> Priority Inversion! */
static void med_entry(void *arg) {
    (void)arg;
    rt_thread_delay(6);
    rt_tick_t end_t = rt_tick_get() + 6u;
    while (rt_tick_get() < end_t) { __asm__ volatile ("nop"); }
    while (1) { rt_thread_delay(100); }
}

/* High priority (RT-Thread prio 8 -> norm_prio 23): wakes at t=4ms, blocks on g_shared_sem */
static void high_entry(void *arg) {
    (void)arg;
    rt_thread_delay(4);
    rt_sem_take(&g_shared_sem, RT_WAITING_FOREVER);
    busy_loops(2000u);
    rt_sem_release(&g_shared_sem);
    rt_thread_delay(25);
    finish_and_flush();
}

void Default_Handler(void) {
    semihost_exit(2);
}

void Reset_Handler(void) {
    uint32_t *src = &_sidata, *dst = &_sdata;
    while (dst < &_edata) *dst++ = *src++;
    dst = &_sbss;
    while (dst < &_ebss) *dst++ = 0u;

    (void)rt_hw_interrupt_disable();
    uart0_init();
    rt_trace_init(&g_trace_ctx_inst, g_rb_storage, 1024u, rtt_ts_ns);

    /* Configure SysTick for 1kHz @ 25MHz MPS2-AN385 clock */
    SYST_RVR = 25000u - 1u;
    SYST_CVR = 0u;
    SYST_CSR = 0x07u;

    rt_system_timer_init();
    rt_system_scheduler_init();
    rt_thread_idle_init();

    rt_scheduler_sethook(hook_sched);
    rt_interrupt_enter_sethook(hook_isr_enter);
    rt_interrupt_leave_sethook(hook_isr_leave);
    rt_object_trytake_sethook(hook_obj_trytake);
    rt_object_take_sethook(hook_obj_take);
    rt_object_put_sethook(hook_obj_put);

    rt_sem_init(&g_shared_sem, "shsem", 1u, RT_IPC_FLAG_PRIO);

    rt_thread_init(&g_ctrl_thread, "ctrl", ctrl_entry, RT_NULL, g_ctrl_stack, sizeof(g_ctrl_stack), 12, 10);
    rt_thread_init(&g_low_thread,  "low",  low_entry,  RT_NULL, g_low_stack,  sizeof(g_low_stack),  25, 10);
    rt_thread_init(&g_med_thread,  "med",  med_entry,  RT_NULL, g_med_stack,  sizeof(g_med_stack),  18, 10);
    rt_thread_init(&g_high_thread, "high", high_entry, RT_NULL, g_high_stack, sizeof(g_high_stack), 8,  10);

    rt_thread_startup(&g_ctrl_thread);
    rt_thread_startup(&g_low_thread);
    rt_thread_startup(&g_med_thread);
    rt_thread_startup(&g_high_thread);

    g_rt_trace_ctx = &g_trace_ctx_inst;
    rt_system_scheduler_start();
    semihost_exit(3);
}

__attribute__((section(".isr_vector"), used))
void (*const g_vectors[])(void) = {
    (void (*)(void))(&_estack),
    Reset_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    0, 0, 0, 0,
    Default_Handler,
    Default_Handler,
    0,
    PendSV_Handler,
    SysTick_Handler
};
