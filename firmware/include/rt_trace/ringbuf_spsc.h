#ifndef RT_TRACE_RINGBUF_SPSC_H
#define RT_TRACE_RINGBUF_SPSC_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "rt_trace/event_fmt.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef RT_TRACE_CACHELINE_BYTES
#define RT_TRACE_CACHELINE_BYTES 64
#endif

/*
 * Lock-free Single-Producer Single-Consumer (SPSC) ring buffer.
 * - Zero dynamic allocation: caller supplies static rt_trace_event_t storage.
 * - Capacity MUST be a power of two (>= 2).
 * - Producer owns head, drop_count, high_watermark.
 * - Consumer owns tail.
 * - Uses C11 acquire/release atomics (lowers to DMB/LDAR/STLR on ARM Cortex-M).
 */
typedef struct {
    rt_trace_event_t *storage;
    uint32_t          mask;
    uint32_t          capacity;

    _Alignas(RT_TRACE_CACHELINE_BYTES) _Atomic uint32_t head;
    _Atomic uint32_t drop_count;
    _Atomic uint32_t high_watermark;

    _Alignas(RT_TRACE_CACHELINE_BYTES) _Atomic uint32_t tail;
} rt_spsc_rb_t;

bool     rt_spsc_init(rt_spsc_rb_t *rb, rt_trace_event_t *storage, uint32_t capacity);
bool     rt_spsc_push(rt_spsc_rb_t *rb, const rt_trace_event_t *evt);
size_t   rt_spsc_pop_batch(rt_spsc_rb_t *rb, rt_trace_event_t *out, size_t max_events);
uint32_t rt_spsc_used(const rt_spsc_rb_t *rb);
uint32_t rt_spsc_dropped(const rt_spsc_rb_t *rb);
uint32_t rt_spsc_high_watermark(const rt_spsc_rb_t *rb);

#ifdef __cplusplus
}
#endif

#endif /* RT_TRACE_RINGBUF_SPSC_H */
