#!/usr/bin/env python3
"""
rt-perfetto-trace host pipeline:
1. Parses CRC16-verified .rtbin binary event packets from firmware.
2. Computes ISR latency (P50/P95/P99/Max), periodic task wakeup Jitter, and
   Priority Inversion alerts (tracking high_waiter from current_task[core_id]).
3. Exports standard Perfetto protobuf (.pftrace) with Task/ISR slices and
   CounterTracks (e.g. RingBuffer watermark) loadable in ui.perfetto.dev.
"""
import argparse
import json
import statistics
import struct
import sys
from pathlib import Path

PACKET_MAGIC = 0x52545452
HDR_FMT = "<IHHIIHH"
HDR_SIZE = struct.calcsize(HDR_FMT)
EVT_FMT = "<IHBBII"
EVT_SIZE = struct.calcsize(EVT_FMT)

EVT_TASK_IN    = 1
EVT_TASK_OUT   = 2
EVT_ISR_ENTER  = 3
EVT_ISR_EXIT   = 4
EVT_MTX_LOCK   = 5
EVT_MTX_UNLOCK = 6
EVT_MTX_BLOCK  = 7
EVT_COUNTER    = 10

def crc16_ccitt(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if (crc & 0x8000) else (crc << 1) & 0xFFFF
    return crc

def parse_rtbin(path: Path):
    raw = path.read_bytes()
    off = 0
    events = []
    wrap_hi = 0
    last_ts = 0
    total_dropped = 0
    packets = 0

    while off + HDR_SIZE <= len(raw):
        magic, ver, count, seq, dropped, crc_exp, _ = struct.unpack_from(HDR_FMT, raw, off)
        assert magic == PACKET_MAGIC, f"Bad magic 0x{magic:08x} at offset {off}"
        assert ver == 1, f"Unsupported version {ver}"
        off += HDR_SIZE
        payload_len = count * EVT_SIZE
        payload = raw[off:off + payload_len]
        assert len(payload) == payload_len, "Truncated packet payload"
        crc_got = crc16_ccitt(payload)
        assert crc_got == crc_exp, f"CRC mismatch seq={seq}: got 0x{crc_got:04x}, exp 0x{crc_exp:04x}"
        off += payload_len
        total_dropped = max(total_dropped, dropped)
        packets += 1

        for i in range(count):
            ts32, etype, core_id, prio, obj_id, arg = struct.unpack_from(EVT_FMT, payload, i * EVT_SIZE)
            if ts32 < last_ts and (last_ts - ts32) > (1 << 31):
                wrap_hi += (1 << 32)
            if ts32 > last_ts or (last_ts - ts32) > (1 << 31):
                last_ts = ts32
            events.append({
                "ts_ns": wrap_hi + ts32,
                "type": etype,
                "core_id": core_id,
                "prio": prio,
                "obj_id": obj_id,
                "arg": arg,
            })
    return packets, total_dropped, events

def percentile(vals, p):
    if not vals:
        return 0.0
    s = sorted(vals)
    idx = min(len(s) - 1, max(0, int(round((p / 100.0) * (len(s) - 1)))))
    return s[idx]

def analyze_events(events):
    isr_open = {}
    isr_latencies = []
    current_task = {}      # core_id -> (task_id, prio)
    task_wakeups = {}      # task_id -> list[ts_ns]
    mutex_owner = {}       # mutex_id -> (owner_task_id, owner_prio)
    blocked_waiters = {}   # mutex_id -> list of (waiter_task_id, waiter_prio, block_ts)
    pi_alerts = []
    active_pi = {}

    for e in events:
        t = e["type"]
        ts = e["ts_ns"]
        obj = e["obj_id"]
        prio = e["prio"]
        core = e["core_id"]

        if t == EVT_ISR_ENTER:
            isr_open[obj] = ts
        elif t == EVT_ISR_EXIT:
            if obj in isr_open:
                isr_latencies.append(ts - isr_open.pop(obj))
        elif t == EVT_MTX_LOCK:
            owner_id = current_task[core][0] if core in current_task else e["arg"]
            mutex_owner[obj] = (owner_id, prio)
        elif t == EVT_MTX_BLOCK:
            waiter_id = current_task[core][0] if core in current_task else e["arg"]
            blocked_waiters.setdefault(obj, []).append((waiter_id, prio, ts))
        elif t == EVT_MTX_UNLOCK:
            mutex_owner.pop(obj, None)
            blocked_waiters.pop(obj, None)
        elif t == EVT_TASK_IN:
            current_task[core] = (obj, prio)
            task_wakeups.setdefault(obj, []).append(ts)
            for mtx_id, (owner_id, owner_prio) in mutex_owner.items():
                for waiter_id, waiter_prio, _ in blocked_waiters.get(mtx_id, []):
                    if obj != owner_id and owner_prio < prio < waiter_prio:
                        active_pi[obj] = (ts, obj, prio, waiter_id, owner_id, mtx_id)
        elif t == EVT_TASK_OUT:
            if current_task.get(core, (None,))[0] == obj:
                current_task.pop(core, None)
            if obj in active_pi:
                st, mt, mp, wt, ot, mtx_id = active_pi.pop(obj)
                pi_alerts.append({
                    "mutex_id": mtx_id,
                    "low_owner": ot,
                    "medium_preemptor": mt,
                    "medium_prio": mp,
                    "high_waiter": wt,
                    "duration_ns": ts - st,
                })

    task_jitter = {}
    for tid, stamps in task_wakeups.items():
        if len(stamps) >= 3:
            deltas = [stamps[i] - stamps[i - 1] for i in range(1, len(stamps))]
            med = statistics.median(deltas)
            jitters = [abs(d - med) for d in deltas]
            task_jitter[str(tid)] = {
                "activations": len(stamps),
                "median_period_ns": med,
                "jitter_p50_ns": percentile(jitters, 50),
                "jitter_p99_ns": percentile(jitters, 99),
                "jitter_max_ns": max(jitters),
            }

    return {
        "isr_count": len(isr_latencies),
        "isr_p50_ns": percentile(isr_latencies, 50),
        "isr_p95_ns": percentile(isr_latencies, 95),
        "isr_p99_ns": percentile(isr_latencies, 99),
        "isr_max_ns": max(isr_latencies) if isr_latencies else 0,
        "task_jitter": task_jitter,
        "priority_inversions": pi_alerts,
    }

def _varint(v: int) -> bytes:
    out = bytearray()
    while True:
        b = v & 0x7F
        v >>= 7
        if v:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)

def _field_varint(fn: int, v: int) -> bytes:
    return _varint((fn << 3) | 0) + _varint(v)

def _field_bytes(fn: int, data: bytes) -> bytes:
    return _varint((fn << 3) | 2) + _varint(len(data)) + data

def export_perfetto(events, out_path: Path):
    packets = []
    seen_tracks = set()

    def ensure_track(uuid: int, name: str, is_counter: bool = False):
        if uuid in seen_tracks:
            return
        seen_tracks.add(uuid)
        td = _field_varint(1, uuid) + _field_bytes(2, name.encode("utf-8"))
        if is_counter:
            td += _field_bytes(8, b"")  # TrackDescriptor.counter = 8 (empty CounterDescriptor)
        tp = _field_bytes(60, td)
        packets.append(_field_bytes(1, tp))

    for e in events:
        t = e["type"]
        ts = e["ts_ns"]
        obj = e["obj_id"]
        if t in (EVT_TASK_IN, EVT_TASK_OUT):
            uuid = 1000 + obj
            ensure_track(uuid, f"Task_{obj} (prio={e['prio']})")
            ev_type = 1 if t == EVT_TASK_IN else 2
            te = _field_varint(9, ev_type) + _field_varint(11, uuid)
            if ev_type == 1:
                te += _field_bytes(23, f"Task_{obj}".encode("utf-8"))
            tp = _field_varint(8, ts) + _field_varint(10, 1) + _field_bytes(11, te)
            packets.append(_field_bytes(1, tp))
        elif t in (EVT_ISR_ENTER, EVT_ISR_EXIT):
            uuid = 2000 + obj
            ensure_track(uuid, f"ISR_{obj}")
            ev_type = 1 if t == EVT_ISR_ENTER else 2
            te = _field_varint(9, ev_type) + _field_varint(11, uuid)
            if ev_type == 1:
                te += _field_bytes(23, f"IRQ_{obj}".encode("utf-8"))
            tp = _field_varint(8, ts) + _field_varint(10, 1) + _field_bytes(11, te)
            packets.append(_field_bytes(1, tp))
        elif t == EVT_COUNTER:
            uuid = 3000 + obj
            ensure_track(uuid, f"Counter_{obj}", is_counter=True)
            # TYPE_COUNTER = 4, counter_value (field 30, int64)
            te = _field_varint(9, 4) + _field_varint(11, uuid) + _field_varint(30, e["arg"])
            tp = _field_varint(8, ts) + _field_varint(10, 1) + _field_bytes(11, te)
            packets.append(_field_bytes(1, tp))

    out_path.write_bytes(b"".join(packets))
    return len(packets)

if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("rtbin", type=Path)
    ap.add_argument("pftrace", type=Path)
    ap.add_argument("--json-report", type=Path, default=None)
    args = ap.parse_args()

    pkts, dropped, evts = parse_rtbin(args.rtbin)
    metrics = analyze_events(evts)
    pf_pkts = export_perfetto(evts, args.pftrace)

    if args.json_report:
        args.json_report.write_text(json.dumps(metrics, indent=2))

    print(f"Parsed {pkts} packets, {len(evts)} events (dropped={dropped})")
    print(f"ISR metrics: count={metrics['isr_count']}, P50={metrics['isr_p50_ns']}ns, P99={metrics['isr_p99_ns']}ns, Max={metrics['isr_max_ns']}ns")
    print(f"Task jitter: {metrics['task_jitter']}")
    print(f"Priority inversions: {metrics['priority_inversions']}")
    print(f"Exported Perfetto trace: {args.pftrace} ({pf_pkts} packets, {args.pftrace.stat().st_size} bytes)")
