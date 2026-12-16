#include "rt_trace/ringbuf_spsc.h"

static inline bool is_power_of_two(uint32_t v) {
    return (v >= 2u) && ((v & (v - 1u)) == 0u);
}

bool rt_spsc_init(rt_spsc_rb_t *rb, rt_trace_event_t *storage, uint32_t capacity) {
    if (!rb || !storage || !is_power_of_two(capacity)) {
        return false;
    }
    rb->storage  = storage;
    rb->capacity = capacity;
    rb->mask     = capacity - 1u;
    atomic_init(&rb->head, 0u);
    atomic_init(&rb->tail, 0u);
    atomic_init(&rb->drop_count, 0u);
    atomic_init(&rb->high_watermark, 0u);
    return true;
}

bool rt_spsc_push(rt_spsc_rb_t *rb, const rt_trace_event_t *evt) {
    uint32_t head = atomic_load_explicit(&rb->head, memory_order_relaxed);
    uint32_t tail = atomic_load_explicit(&rb->tail, memory_order_acquire);
    uint32_t used = head - tail;

    if (used >= rb->capacity) {
        uint32_t d = atomic_load_explicit(&rb->drop_count, memory_order_relaxed);
        atomic_store_explicit(&rb->drop_count, d + 1u, memory_order_relaxed);
        return false;
    }

    rb->storage[head & rb->mask] = *evt;
    atomic_store_explicit(&rb->head, head + 1u, memory_order_release);

    uint32_t new_used = used + 1u;
    uint32_t wm = atomic_load_explicit(&rb->high_watermark, memory_order_relaxed);
    if (new_used > wm) {
        atomic_store_explicit(&rb->high_watermark, new_used, memory_order_relaxed);
    }
    return true;
}

size_t rt_spsc_pop_batch(rt_spsc_rb_t *rb, rt_trace_event_t *out, size_t max_events) {
    if (!rb || !out || max_events == 0u) {
        return 0u;
    }

    uint32_t tail = atomic_load_explicit(&rb->tail, memory_order_relaxed);
    uint32_t head = atomic_load_explicit(&rb->head, memory_order_acquire);
    uint32_t avail = head - tail;

    if (avail == 0u) {
        return 0u;
    }

    size_t count = (avail < max_events) ? (size_t)avail : max_events;
    for (size_t i = 0; i < count; ++i) {
        out[i] = rb->storage[(tail + (uint32_t)i) & rb->mask];
    }

    atomic_store_explicit(&rb->tail, tail + (uint32_t)count, memory_order_release);
    return count;
}

uint32_t rt_spsc_used(const rt_spsc_rb_t *rb) {
    uint32_t head = atomic_load_explicit(&rb->head, memory_order_acquire);
    uint32_t tail = atomic_load_explicit(&rb->tail, memory_order_acquire);
    return head - tail;
}

uint32_t rt_spsc_dropped(const rt_spsc_rb_t *rb) {
    return atomic_load_explicit(&rb->drop_count, memory_order_relaxed);
}

uint32_t rt_spsc_high_watermark(const rt_spsc_rb_t *rb) {
    return atomic_load_explicit(&rb->high_watermark, memory_order_relaxed);
}
