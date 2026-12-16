
#include <stdint.h>
#include <stddef.h>
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "rt_trace/trace_core.h"

extern uint32_t _estack, _sidata, _sdata, _edata, _sbss, _ebss;
extern void vPortSVCHandler(void);
extern void xPortPendSVHandler(void);
extern void xPortSysTickHandler(void);

/* Minimal freestanding memory intrinsics for FreeRTOS */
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

#define SYST_RVR      (*(volatile uint32_t *)0xE000E014u)
#define SYST_CVR      (*(volatile uint32_t *)0xE000E018u)
#define SCB_ICSR      (*(volatile uint32_t *)0xE000ED04u)
#define ICSR_PENDSTSET (1u << 26)

static rt_trace_event_t g_rb_storage[1024];
static rt_trace_ctx_t   g_trace_ctx_inst;
rt_trace_ctx_t         *g_rt_trace_ctx = NULL;
volatile uint8_t        g_rt_trace_cur_prio = 0;

static StaticTask_t g_idle_tcb;
static StackType_t  g_idle_stack[configMINIMAL_STACK_SIZE];

static StaticTask_t g_ctrl_tcb, g_low_tcb, g_med_tcb, g_high_tcb;
static StackType_t  g_ctrl_stack[256], g_low_stack[256], g_med_stack[256], g_high_stack[256];
static TaskHandle_t g_h_ctrl, g_h_low, g_h_med, g_h_high;

static StaticSemaphore_t g_sem_buf;
static SemaphoreHandle_t g_shared_sem;

static volatile uint32_t g_tick_isr_count = 0;

void vApplicationGetIdleTaskMemory(StaticTask_t **ppxIdleTaskTCBBuffer,
                                   StackType_t **ppxIdleTaskStackBuffer,
                                   uint32_t *pulIdleTaskStackSize) {
    *ppxIdleTaskTCBBuffer   = &g_idle_tcb;
    *ppxIdleTaskStackBuffer = g_idle_stack;
    *pulIdleTaskStackSize   = configMINIMAL_STACK_SIZE;
}

uint32_t rt_trace_lookup_task_id(const void *tcb) {
    if (tcb == g_h_ctrl) return 100u;
    if (tcb == g_h_low)  return 10u;
    if (tcb == g_h_med)  return 20u;
    if (tcb == g_h_high) return 30u;
    return 1u; /* Idle */
}

uint8_t rt_trace_lookup_task_prio(const void *tcb) {
    if (tcb == g_h_ctrl) return 4u;
    if (tcb == g_h_low)  return 1u;
    if (tcb == g_h_med)  return 3u;
    if (tcb == g_h_high) return 5u;
    return 0u; /* Idle */
}

uint32_t rt_trace_lookup_obj_id(const void *obj) {
    return (obj == (const void *)g_shared_sem) ? 77u : 0u;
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

static uint32_t freertos_ts_ns(void) {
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

static void busy_loops(uint32_t n) {
    for (volatile uint32_t i = 0; i < n; ++i) {
        __asm__ volatile ("nop");
    }
}

/* Wrap xPortSysTickHandler to trace real SysTick ISR entry/exit */
void SysTick_Wrapper_Handler(void) {
    g_tick_isr_count++;
    if (g_rt_trace_ctx) {
        rt_trace_emit(g_rt_trace_ctx, RT_EVT_ISR_ENTER, 0u, 255u, 15u, g_tick_isr_count);
    }
    xPortSysTickHandler();
    if (g_rt_trace_ctx) {
        rt_trace_emit(g_rt_trace_ctx, RT_EVT_ISR_EXIT, 0u, 255u, 15u, g_tick_isr_count);
    }
}

static void finish_and_flush(void) {
    taskDISABLE_INTERRUPTS();
    g_rt_trace_ctx = NULL; /* stop emitting during UART drain */

    static uint8_t pkt_buf[1024];
    size_t n;
    while ((n = rt_trace_flush_packet(&g_trace_ctx_inst, pkt_buf, sizeof(pkt_buf), 60u)) > 0u) {
        uart0_write(pkt_buf, n);
    }
    semihost_exit(0);
}

/* Periodic 5ms control task -> measures real FreeRTOS vTaskDelayUntil wakeup jitter */
static void ctrl_task(void *arg) {
    (void)arg;
    TickType_t last_wake = xTaskGetTickCount();
    for (int i = 0; i < 6; ++i) {
        busy_loops(1500u);
        rt_trace_emit(&g_trace_ctx_inst, RT_EVT_COUNTER, 0u, 4u, 1u, rt_spsc_used(&g_trace_ctx_inst.rb));
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(5));
    }
    vTaskSuspend(NULL);
}

/* Low priority (1): grabs binary semaphore at t=0, holds it across High/Med wakeups */
static void low_task(void *arg) {
    (void)arg;
    xSemaphoreTake(g_shared_sem, portMAX_DELAY);
    /* Hold semaphore until tick >= 12 so High (t=4ms) blocks and Med (t=6..12ms) preempts */
    while (xTaskGetTickCount() < pdMS_TO_TICKS(12)) { __asm__ volatile ("nop"); }
    xSemaphoreGive(g_shared_sem);
    vTaskSuspend(NULL);
}

/* Medium priority (3): wakes at t=6ms and hogs CPU while High is blocked on Low -> Priority Inversion! */
static void med_task(void *arg) {
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(6));
    TickType_t end_t = xTaskGetTickCount() + pdMS_TO_TICKS(6);
    while (xTaskGetTickCount() < end_t) { __asm__ volatile ("nop"); }
    vTaskSuspend(NULL);
}

/* High priority (5): wakes at t=4ms, blocks on g_shared_sem -> finishes trace after acquiring */
static void high_task(void *arg) {
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(4));
    xSemaphoreTake(g_shared_sem, portMAX_DELAY);
    busy_loops(2000u);
    xSemaphoreGive(g_shared_sem);
    /* Wait briefly for periodic task ticks then flush & exit */
    vTaskDelay(pdMS_TO_TICKS(25));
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

    uart0_init();
    rt_trace_init(&g_trace_ctx_inst, g_rb_storage, 1024u, freertos_ts_ns);

    g_shared_sem = xSemaphoreCreateBinaryStatic(&g_sem_buf);
    xSemaphoreGive(g_shared_sem); /* start available */

    g_h_ctrl = xTaskCreateStatic(ctrl_task, "ctrl", 256, NULL, 4, g_ctrl_stack, &g_ctrl_tcb);
    g_h_low  = xTaskCreateStatic(low_task,  "low",  256, NULL, 1, g_low_stack,  &g_low_tcb);
    g_h_med  = xTaskCreateStatic(med_task,  "med",  256, NULL, 3, g_med_stack,  &g_med_tcb);
    g_h_high = xTaskCreateStatic(high_task, "high", 256, NULL, 5, g_high_stack, &g_high_tcb);

    /* Enable tracing right before starting FreeRTOS scheduler */
    g_rt_trace_ctx = &g_trace_ctx_inst;
    vTaskStartScheduler();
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
    vPortSVCHandler,
    Default_Handler,
    0,
    xPortPendSVHandler,
    SysTick_Wrapper_Handler
};
