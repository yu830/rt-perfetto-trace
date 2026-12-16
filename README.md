# rt-perfetto-trace

Zero-allocation, lock-free real-time execution tracer for ARM Cortex-M RTOS targets (FreeRTOS / RT-Thread) with a zero-dependency Perfetto (`.pftrace`) exporter and automated latency, jitter, and priority-inversion analyzer.

## Architecture

- **Lock-free SPSC RingBuffer (`firmware/src/ringbuf_spsc.c`)**: Power-of-two static buffer, 64-byte cache-line separated `head`/`tail`, C11 `acquire`/`release` atomics (lowers to `dmb ish` on ARM Cortex-M), exact overflow `drop_count` and `high_watermark` tracking.
- **Compact Binary Wire Format (`firmware/include/rt_trace/event_fmt.h`)**: 16-byte zero-padding event records + 20-byte CRC16-CCITT packet header, 100% freestanding (zero libc, zero `malloc`).
- **RTOS Hooks & Cortex-M Timestamps**:
  - `firmware/ports/freertos/` & `firmware/ports/qemu_freertos/`: Real FreeRTOS kernel hooks (`traceTASK_SWITCHED_IN/OUT`, `traceBLOCKING_ON_QUEUE_RECEIVE`, `traceQUEUE_RECEIVE/SEND`).
  - `firmware/ports/rtthread/`: RT-Thread scheduler & ISR hook bindings.
  - `firmware/src/timestamp_dwt.c`: ARM Cortex-M `DWT->CYCCNT` cycle counter driver (`DEMCR.TRCENA` + `DWT->LAR` unlock).
- **Host Analyzer & Perfetto Exporter (`host/analyzer/perfetto_pipeline.py`)**: Zero-dependency Python 3 decoder + Perfetto Protobuf wire encoder (`.pftrace` loadable directly in `ui.perfetto.dev`) + automated ISR P50/P95/P99/Max latency, periodic task wakeup jitter, and Priority Inversion detector.

## Verified Benchmarks & Test Results

- **Host Concurrency (`tests/host_tsan/test_spsc_stress.c`, 2,000,000 events)**:
  - `TSan` (`setarch x86_64 -R`): 0 data races (`4.16 M events/s`)
  - `ASan + UBSan`: 0 errors (`66.93 M events/s`, `14.9 ns/event`)
  - `-O2`: `61.06 M events/s` (`16.4 ns/event`)
- **ARM Cortex-M3 Bare-Metal Footprint (`arm-none-eabi-gcc -mcpu=cortex-m3 -mthumb -O2 -ffreestanding -nostdlib`)**:
  - `rt_trace_emit`: `52 B`; `rt_spsc_push`: `88 B` (verified `dmb ish` in Thumb-2 disassembly); total bare-metal demo `.text`: `1,532 B`, `.data`: `0 B`.
- **Real FreeRTOS Kernel on QEMU `mps2-an385` (`firmware/ports/qemu_freertos/`)**:
  - 100% static allocation (`configSUPPORT_DYNAMIC_ALLOCATION = 0`), real `SVC`/`PendSV`/`SysTick` preemption, streamed over CMSDK UART0, CRC16 verified, auto-detects injected Priority Inversion and periodic `vTaskDelayUntil` wakeup jitter, exports `.pftrace`.

## Hardware Boundary (`NOT_RUN`)

- Physical STM32/RP2350 `DWT->CYCCNT` hardware timing and SEGGER RTT / USB-CDC DMA streaming have not been measured on physical silicon yet; all firmware execution tests above ran on `qemu-system-arm -M mps2-an385` and Linux x86_64 host.

## Quick Start

```bash
cmake -S . -B build_cmake -G Ninja && cmake --build build_cmake
ctest --test-dir build_cmake --output-on-failure -V
```
