#ifndef RT_TRACE_CORE_H
#define RT_TRACE_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "rt_trace/ringbuf_spsc.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t (*rt_trace_ts_fn_t)(void);

typedef struct {
    rt_spsc_rb_t     rb;
    rt_trace_ts_fn_t ts_fn;
    uint32_t         pkt_seq;
} rt_trace_ctx_t;

bool   rt_trace_init(rt_trace_ctx_t *ctx, rt_trace_event_t *storage, uint32_t capacity, rt_trace_ts_fn_t ts_fn);
bool   rt_trace_emit(rt_trace_ctx_t *ctx, rt_trace_evt_type_t type, uint8_t core_id, uint8_t prio, uint32_t obj_id, uint32_t arg);
size_t rt_trace_flush_packet(rt_trace_ctx_t *ctx, uint8_t *pkt_buf, size_t pkt_buf_size, size_t max_events);

#ifdef __cplusplus
}
#endif

#endif /* RT_TRACE_CORE_H */
