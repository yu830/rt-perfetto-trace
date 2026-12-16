#include "rt_trace/trace_core.h"

uint16_t rt_trace_crc16_ccitt(const uint8_t *data, size_t len) {
    uint16_t crc = 0xFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= (uint16_t)data[i] << 8;
        for (int b = 0; b < 8; ++b) {
            if (crc & 0x8000u) {
                crc = (uint16_t)((crc << 1) ^ 0x1021u);
            } else {
                crc = (uint16_t)(crc << 1);
            }
        }
    }
    return crc;
}

bool rt_trace_init(rt_trace_ctx_t *ctx, rt_trace_event_t *storage, uint32_t capacity, rt_trace_ts_fn_t ts_fn) {
    if (!ctx || !ts_fn) {
        return false;
    }
    ctx->ts_fn = ts_fn;
    ctx->pkt_seq = 0u;
    return rt_spsc_init(&ctx->rb, storage, capacity);
}

bool rt_trace_emit(rt_trace_ctx_t *ctx, rt_trace_evt_type_t type, uint8_t core_id, uint8_t prio, uint32_t obj_id, uint32_t arg) {
    rt_trace_event_t evt;
    evt.ts      = ctx->ts_fn();
    evt.type    = (uint16_t)type;
    evt.core_id = core_id;
    evt.prio    = prio;
    evt.obj_id  = obj_id;
    evt.arg     = arg;
    return rt_spsc_push(&ctx->rb, &evt);
}

size_t rt_trace_flush_packet(rt_trace_ctx_t *ctx, uint8_t *pkt_buf, size_t pkt_buf_size, size_t max_events) {
    if (!ctx || !pkt_buf || pkt_buf_size < sizeof(rt_trace_packet_hdr_t) + sizeof(rt_trace_event_t)) {
        return 0u;
    }

    size_t fit = (pkt_buf_size - sizeof(rt_trace_packet_hdr_t)) / sizeof(rt_trace_event_t);
    if (max_events > fit) {
        max_events = fit;
    }

    rt_trace_event_t *payload = (rt_trace_event_t *)(pkt_buf + sizeof(rt_trace_packet_hdr_t));
    size_t n = rt_spsc_pop_batch(&ctx->rb, payload, max_events);
    if (n == 0u) {
        return 0u;
    }

    size_t payload_bytes = n * sizeof(rt_trace_event_t);
    rt_trace_packet_hdr_t hdr;
    hdr.magic         = RT_TRACE_PACKET_MAGIC;
    hdr.version       = RT_TRACE_FMT_VERSION;
    hdr.event_count   = (uint16_t)n;
    hdr.seq           = ctx->pkt_seq++;
    hdr.dropped_total = rt_spsc_dropped(&ctx->rb);
    hdr.crc16         = rt_trace_crc16_ccitt((const uint8_t *)payload, payload_bytes);
    hdr.reserved      = 0u;
    const uint8_t *hp = (const uint8_t *)&hdr;
    for (size_t i = 0; i < sizeof(hdr); ++i) { pkt_buf[i] = hp[i]; }
    return sizeof(hdr) + payload_bytes;
}
