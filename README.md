# tesserlang/libuv

A faithful Tesser port of [`libuv`](https://libuv.org/) (v1.50.0) exposing **204 drop-in stock `<uv.h>` C ABI symbols** (`libuv.a` and `libuv.dylib`) backed by a manifest-enforced pure-safe event-loop and I/O state-machine core.

## Architecture

`tesser.toml` enforces strict trust tiers audited by `tesser verify`:

- **`uv.core.*`** (`allow_unsafe = false`, `allow_extern = []`, `allow_effects = []`):
  - `src/core/types.tsr` — `libuv` v1.50.0 constants, error codes, 64-byte cache-line `HandleSlot`, 24-byte `TimerNode`, and `(timeout, start_id)` total ordering.
  - `src/core/timer_heap.tsr` — Pure safe indexed binary min-heap with hole-sifting and dense `Vec[I32]` back-index.
  - `src/core/io_state.tsr` — Pure safe O(1) fd-indexed I/O watcher table, deferred `kqueue` changelist batching, stream multi-buffer write queues, UDP send queues, signal/process watcher registries, `waitpid` status decoder, and `EAI_*` error translator.
  - `src/core/loop_state.tsr` — Pure safe `LoopCore` state machine (generational handle slab + free-list, ref/unref accounting, two-phase timer drain, idle/prepare/check/async queues, O(1) FIFO closing queue, and `uv__backend_timeout`).
- **`uv.c_types`, `uv.c_abi`, `uv.net_abi`, `uv.sys_ext_abi`** (`allow_effects = ["Unsafe"]`, `allow_unsafe = true`, `allow_extern = []`):
  - `src/c_abi/uv_types.tsr` — Exact Darwin `arm64` stock `<uv.h>` v1.50.0 struct definitions verified via compile-time `size_of` / `offset_of` unit tests.
  - `src/c_abi/uv_abi.tsr` — Event loop, timers, hooks, 3-state Dekker lock-free `uv_async_send`, persistent 4-worker POSIX threadpool (`uv_queue_work` with single-lock job handoff & `idle_workers` signal elision), and POSIX threading/sync (`mutex`, `rwlock`, `cond`, `sem`, `once`, `key`, `thread`).
  - `src/c_abi/uv_net_abi.tsr` — Streams (`uv_listen`, `uv_accept`, `uv_read_*`, `uv_write` with immediate `write`/`writev` scatter-gather fast path, `uv_try_write`, `uv_shutdown`), TCP, Unix domain Pipes, UDP, Poll, `uv_fileno`, and IPv4/IPv6 utilities.
  - `src/c_abi/uv_sys_ext_abi.tsr` — Signals (`uv_signal_*` via `EVFILT_SIGNAL`), Processes (`uv_spawn` via `posix_spawnp` + `EVFILT_PROC` `NOTE_EXIT`, `uv_process_kill`, `uv_kill`), Filesystem (sync + async `uv_fs_*`, `uv_cwd`, `uv_chdir`, `uv_os_tmpdir`, `uv_os_homedir`), DNS (`uv_getaddrinfo`, `uv_freeaddrinfo`, `uv_getnameinfo`), and TTY (`uv_tty_*`, `uv_guess_handle`).
- **`uv.sys_abi`** (`allow_effects = ["Unsafe"]`, `allow_unsafe = true`, `allow_extern = ["C"]`):
  - `src/sys_abi/posix.tsr` — **100% pure Tesser (zero `.c` files)**: native `.bss` `static mut` singleton storage for `uv_default_loop()`, zero-allocation/zero-memset (`uninit_array`) Darwin `kqueue` poller (`EVFILT_USER`, `EVFILT_READ/WRITE`, `EVFILT_SIGNAL`, `EVFILT_PROC` with reusable scratch buffers and 16-event small-loop fast path), `clock_gettime_nsec_np`, BSD sockets + `writev`, Mach semaphores, `posix_spawnp`, and direct POSIX libc/DNS/pthread declarations.

## Verification & Benchmarks (Apple Silicon ARM64, Tesser v0.9.1)

- **`tesser verify --human .`:** VERIFIED — **357/357 Tier-1 witnesses**, 4 pure core modules (0 `unsafe`, 0 `extern`, `{}` effects), **204 stock `<uv.h>` C ABI exports**, **0 `.c` files**.
- **`tesser inspect --checks`:** **0 unelided bounds checks, 0 unelided overflow checks, and 0 large copies** across `timer_heap`, `sys_poller_poll_io_into`, `uv_write`, `tesser_uv_work_worker`, and `uv_queue_work`.
- **Unmodified upstream `libuv` v1.50.0 tests:** **106 unmodified upstream test cases passing** (`43/43` Phase 1 core/timer/async/sync + `49/62` Phase 2 TCP/Pipe/UDP/Poll + `14/15` Phase 3 signals/DNS/fs/cwd/homedir/tmpdir).
- **Sanitizers & leaks:** Phase 1, Phase 2, and Phase 3 suites pass statically (`libuv.a`), dynamically (`libuv.dylib`), under `-fsanitize=address,undefined`, and `leaks --atExit` (**0 leaks, 0 bytes** across all 3 suites, including persistent threadpool teardown).
- **Artifacts:** `libuv.a` = 246 KB (built in ~453 ms), `libuv.dylib` = 213 KB (dead-stripped, built in ~430–570 ms).

| Benchmark (Apple Silicon ARM64) | Upstream C `libuv` v1.50.0 | `tesserlang/libuv` (v0.9.1) | Tesser vs C |
|---|---:|---:|---:|
| Pure-CPU 1M timers (total) | 219.1 ms | **130.7 ms** (best 129.5 ms) | **1.68× faster** |
| Pure-CPU 1M timers (dispatch) | 194.1 ms | **92.0 ms** | **2.09× faster** |
| Upstream `benchmark-async1` (1M, 1T) | 4.30 s (232.8k/s) | **4.17 s (239.9k/s)** | **1.03× faster** |
| Upstream `benchmark-async2` (1M, 2T) | 8.72 s (114.7k/s) | **8.43 s (118.7k/s)** | **1.03× faster** |
| Upstream `benchmark-async4` (1M, 4T) | 14.44 s (69.3k/s) | **13.46 s (74.3k/s)** | **1.07× faster** |
| `uv_queue_work` threadpool (10k jobs, 64 in-flight) | 5.55 ms (1,803k/s) | **5.68 ms (1,760k/s; peak 2,361k/s)** | **~0.98× parity (1.18× peak)** |
| TCP Ping-Pong (20k RTT, 64B, `NODELAY`) | 358.1 ms (55.8k rtt/s) | **365.4 ms (54.7k rtt/s)** | **~0.98× parity** |
| TCP 4-buf `writev` Ping-Pong (20k RTT, 4×16B) | 483.8 ms (41.3k rtt/s) | **458.6 ms (43.6k rtt/s)** | **1.05× faster** |
| TCP Bulk Stream (64 MiB loopback) | 8.0 ms (8,044 MiB/s) | **7.4 ms (8,664 MiB/s)** | **1.08× faster** |

## Building & Testing

```sh
make clean all
```
