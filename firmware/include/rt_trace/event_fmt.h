#ifndef RT_TRACE_EVENT_FMT_H
#define RT_TRACE_EVENT_FMT_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RT_TRACE_PACKET_MAGIC   0x52545452u /* "RTTR" */
#define RT_TRACE_FMT_VERSION    1u

typedef enum {
    RT_EVT_NOP             = 0,
    RT_EVT_TASK_SWITCH_IN  = 1,
    RT_EVT_TASK_SWITCH_OUT = 2,
    RT_EVT_ISR_ENTER       = 3,
    RT_EVT_ISR_EXIT        = 4,
    RT_EVT_MUTEX_LOCK      = 5,
    RT_EVT_MUTEX_UNLOCK    = 6,
    RT_EVT_MUTEX_BLOCK     = 7,
    RT_EVT_DMA_START       = 8,
    RT_EVT_DMA_DONE        = 9,
    RT_EVT_COUNTER         = 10,
    RT_EVT_SYNC_WRAP       = 11
} rt_trace_evt_type_t;

/* Compact 16-byte little-endian binary event record (zero padding) */
typedef struct {
    uint32_t ts;      /* 32-bit monotonic timestamp (cycles or ns; host extends wrap) */
    uint16_t type;    /* rt_trace_evt_type_t */
    uint8_t  core_id; /* CPU core index */
    uint8_t  prio;    /* Current task priority (lower or higher per RTOS convention) */
    uint32_t obj_id;  /* Task ID / IRQ number / Mutex ID / DMA channel */
    uint32_t arg;     /* Aux payload: next_task, owner_id, counter value, etc. */
} rt_trace_event_t;

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t event_count;
    uint32_t seq;
    uint32_t dropped_total;
    uint16_t crc16;
    uint16_t reserved;
} rt_trace_packet_hdr_t;

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(rt_trace_event_t) == 16, "rt_trace_event_t must be 16 bytes");
_Static_assert(sizeof(rt_trace_packet_hdr_t) == 20, "rt_trace_packet_hdr_t must be 20 bytes");
#endif

uint16_t rt_trace_crc16_ccitt(const uint8_t *data, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* RT_TRACE_EVENT_FMT_H */
