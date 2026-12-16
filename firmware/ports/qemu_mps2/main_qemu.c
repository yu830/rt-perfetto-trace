
#include <stdint.h>
#include <stddef.h>
#include "rt_trace/trace_core.h"

extern uint32_t _estack, _sidata, _sdata, _edata, _sbss, _ebss;

/* CMSDK APB UART0 on MPS2-AN385 */
#define UART0_DATA    (*(volatile uint32_t *)0x40004000u)
#define UART0_STATE   (*(volatile uint32_t *)0x40004004u)
#define UART0_CTRL    (*(volatile uint32_t *)0x40004008u)
#define UART0_BAUDDIV (*(volatile uint32_t *)0x40004010u)

/* Cortex-M SysTick */
#define SYST_CSR      (*(volatile uint32_t *)0xE000E010u)
#define SYST_RVR      (*(volatile uint32_t *)0xE000E014u)
#define SYST_CVR      (*(volatile uint32_t *)0xE000E018u)

#define SYSTICK_RELOAD 25000u /* 1 ms @ 25 MHz */

static volatile uint32_t g_tick_ms = 0;
static volatile uint32_t g_isr_count = 0;
static rt_trace_event_t  g_rb_storage[512];
static rt_trace_ctx_t    g_trace_ctx;

static void uart0_init(void) {
    UART0_BAUDDIV = 16u;
    UART0_CTRL = 1u; /* TX enable */
}

static void uart0_write(const uint8_t *buf, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        while (UART0_STATE & 1u) { /* TX buffer full */ }
        UART0_DATA = buf[i];
    }
}

static uint32_t qemu_ts_ns(void) {
    /* Monotonic timestamp from SysTick ms + sub-ms downcounter (40 ns/tick @ 25 MHz) */
    uint32_t ms1, cvr, ms2;
    do {
        ms1 = g_tick_ms;
        cvr = SYST_CVR;
        ms2 = g_tick_ms;
    } while (ms1 != ms2);
    uint32_t elapsed_ticks = (SYSTICK_RELOAD - cvr);
    return ms1 * 1000000u + elapsed_ticks * 40u;
}

static void busy_delay(uint32_t loops) {
    for (volatile uint32_t i = 0; i < loops; ++i) {
        __asm__ volatile ("nop");
    }
}

void SysTick_Handler(void) {
    g_tick_ms++;
    rt_trace_emit(&g_trace_ctx, RT_EVT_ISR_ENTER, 0u, 255u, 15u, g_tick_ms);
    /* Simulate short ISR work */
    busy_delay(200u + (g_tick_ms & 3u) * 150u);
    g_isr_count++;
    rt_trace_emit(&g_trace_ctx, RT_EVT_ISR_EXIT, 0u, 255u, 15u, g_tick_ms);
}

static void semihost_exit(int code) {
    uint32_t params[2] = { 0x20026u /* ADP_Stopped_ApplicationExit */, (uint32_t)code };
    __asm__ volatile (
        "mov r0, #0x20\n"
        "mov r1, %0\n"
        "bkpt #0xAB\n"
        : : "r"(params) : "r0", "r1", "memory"
    );
    while (1) {}
}

void Default_Handler(void) {
    semihost_exit(1);
}

void Reset_Handler(void) {
    uint32_t *src = &_sidata, *dst = &_sdata;
    while (dst < &_edata) *dst++ = *src++;
    dst = &_sbss;
    while (dst < &_ebss) *dst++ = 0u;

    uart0_init();
    rt_trace_init(&g_trace_ctx, g_rb_storage, 512u, qemu_ts_ns);

    /* Start real Cortex-M SysTick IRQ */
    SYST_RVR = SYSTICK_RELOAD - 1u;
    SYST_CVR = 0u;
    SYST_CSR = 0x7u; /* ENABLE | TICKINT | CLKSOURCE */

    /* Simulate 4 periodic control task activations + 1 Priority Inversion */
    for (uint32_t iter = 0; iter < 4u; ++iter) {
        rt_trace_emit(&g_trace_ctx, RT_EVT_TASK_SWITCH_IN,  0u, 4u, 100u, 0u);
        busy_delay(4000u);
        rt_trace_emit(&g_trace_ctx, RT_EVT_COUNTER,         0u, 4u, 1u, rt_spsc_used(&g_trace_ctx.rb));
        rt_trace_emit(&g_trace_ctx, RT_EVT_TASK_SWITCH_OUT, 0u, 4u, 100u, 0u);
        busy_delay(8000u);
    }

    /* Priority Inversion: low(10, prio=1) locks mutex 77 -> high(30, prio=5) blocks -> med(20, prio=3) runs */
    rt_trace_emit(&g_trace_ctx, RT_EVT_TASK_SWITCH_IN,  0u, 1u, 10u, 0u);
    rt_trace_emit(&g_trace_ctx, RT_EVT_MUTEX_LOCK,      0u, 1u, 77u, 0u);
    busy_delay(1000u);
    rt_trace_emit(&g_trace_ctx, RT_EVT_TASK_SWITCH_OUT, 0u, 1u, 10u, 30u);
    rt_trace_emit(&g_trace_ctx, RT_EVT_TASK_SWITCH_IN,  0u, 5u, 30u, 0u);
    rt_trace_emit(&g_trace_ctx, RT_EVT_MUTEX_BLOCK,     0u, 5u, 77u, 0u);
    rt_trace_emit(&g_trace_ctx, RT_EVT_TASK_SWITCH_OUT, 0u, 5u, 30u, 20u);
    rt_trace_emit(&g_trace_ctx, RT_EVT_TASK_SWITCH_IN,  0u, 3u, 20u, 0u);
    busy_delay(15000u);
    rt_trace_emit(&g_trace_ctx, RT_EVT_TASK_SWITCH_OUT, 0u, 3u, 20u, 10u);
    rt_trace_emit(&g_trace_ctx, RT_EVT_TASK_SWITCH_IN,  0u, 1u, 10u, 0u);
    rt_trace_emit(&g_trace_ctx, RT_EVT_MUTEX_UNLOCK,    0u, 1u, 77u, 0u);
    rt_trace_emit(&g_trace_ctx, RT_EVT_TASK_SWITCH_OUT, 0u, 1u, 10u, 30u);
    rt_trace_emit(&g_trace_ctx, RT_EVT_TASK_SWITCH_IN,  0u, 5u, 30u, 0u);
    busy_delay(1000u);
    rt_trace_emit(&g_trace_ctx, RT_EVT_TASK_SWITCH_OUT, 0u, 5u, 30u, 0u);

    /* Ensure at least 3 real SysTick IRQs fired */
    while (g_isr_count < 3u) {
        __asm__ volatile ("wfi");
    }

    /* Disable SysTick before final drain */
    SYST_CSR = 0u;

    /* Flush all buffered trace packets over CMSDK UART0 */
    static uint8_t pkt_buf[1024];
    size_t n;
    while ((n = rt_trace_flush_packet(&g_trace_ctx, pkt_buf, sizeof(pkt_buf), 60u)) > 0u) {
        uart0_write(pkt_buf, n);
    }

    semihost_exit(0);
}

__attribute__((section(".isr_vector"), used))
void (*const g_vectors[])(void) = {
    (void (*)(void))(&_estack),
    Reset_Handler,
    Default_Handler, /* NMI */
    Default_Handler, /* HardFault */
    Default_Handler, /* MemManage */
    Default_Handler, /* BusFault */
    Default_Handler, /* UsageFault */
    0, 0, 0, 0,
    Default_Handler, /* SVCall */
    Default_Handler, /* DebugMon */
    0,
    Default_Handler, /* PendSV */
    SysTick_Handler
};
