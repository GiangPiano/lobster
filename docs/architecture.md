# LOBSTER System Architecture

This document details the internal architecture, memory and threading models, data structures, invariants, and design trade-offs of **LOBSTER** (**L**ow-latency **O**rder **B**ook & **S**trategy **T**rading **E**ngine **R**untime).

---

## 1. Architectural Philosophy & Design Invariants

LOBSTER is built around a single core invariant: **the trading decision path (`lobster_engine`) is identical across offline simulation, live canary shadow execution, and production deployment.**

To achieve deterministic, low-latency execution without sacrificing testability or code reuse, the system enforces five strict architectural rules:

1. **Environment Decoupling via Static Polymorphism:** The engine core is parameterized at compile time over the strategy and order gateway (`Engine<Strategy, Gateway>`). Environment-specific behavior (simulated network delay, shadow dark-order logging, or live socket egress) lives behind the `OrderGateway` concept—never inside strategy or risk logic.
2. **Zero Heap Allocation on the Hot Path:** Every data structure touched during event processing (SPSC queue slots, order node pools, open-addressing hash tables, price-level arrays, sliding-window throttle rings, and simulator event heaps) pre-allocates its full capacity at startup.
3. **Zero-Copy View Semantics:** Raw market-data frames are never copied into intermediate message objects. Parsers return lightweight `std::span`-backed views bound to the lifetime of the underlying buffer/slot; only the subset of fields required by the order book is copied into the pre-allocated order pool.
4. **Deterministic Fixed-Point Core:** All price, quantity, notional, and risk threshold calculations operate on strong integer fixed-point types (`Price_t`, `Qty_t`). Floating-point arithmetic is isolated strictly to strategy quote-skew math and post-run analytics.
5. **Single-Threaded Core Execution:** All order book mutations, strategy callbacks, and risk state updates execute sequentially on a single thread. Concurrency is confined exclusively to the lock-free SPSC boundary between the I/O feed reader and the engine thread.

---

## 2. Layered Module Dependency Architecture

The codebase is decomposed into self-contained CMake libraries under `libs/`, enforcing a strict directed acyclic dependency graph (DAG). Lower layers have zero knowledge of upper layers.

```mermaid
flowchart BT
    CORE["Layer 1: lobster::core<br/>(Types · Fixed-Point · Clock · SPSC)"]
    MD["Layer 2a: lobster::md<br/>(Sources · ITCH/SBE Parsers)"]
    BOOK["Layer 2b: lobster::book<br/>(Pool · Index · L3 Levels · BBO)"]
    GW["Layer 4: lobster::gateway<br/>(Commands/Events · Gateway Concept)"]
    RISK["Layer 3a: lobster::risk<br/>(Notional · Throttle · Kill Switch)"]
    STRAT["Layer 3b: lobster::strategy<br/>(CRTP Base · Market Maker)"]
    ENG["Core Aggregate: lobster::engine<br/>(Engine&lt;Strategy, Gateway&gt;)"]
    SIM["Layer 5: lobster::sim<br/>(Dual-Clock Heap · Queue Tracker · SimGateway)"]

    MD --> CORE
    BOOK --> CORE
    GW --> CORE
    RISK --> CORE
    RISK --> GW
    STRAT --> CORE
    STRAT --> BOOK
    STRAT --> GW
    ENG --> CORE
    ENG --> MD
    ENG --> BOOK
    ENG --> RISK
    ENG --> STRAT
    ENG --> GW
    SIM --> CORE
    SIM --> BOOK
    SIM --> GW
    SIM --> ENG
```

| Layer                  | Target                                  | Header-Only / Compiled    | Responsibility                                                                                                                      |
| :--------------------- | :-------------------------------------- | :------------------------ | :---------------------------------------------------------------------------------------------------------------------------------- |
| **1. Core & IPC**      | `lobster::core`                         | `INTERFACE` (Header-only) | Strong scalar types, overflow-safe fixed-point math, hardware cycle clock, cache-line utilities, lock-free SPSC ring buffer.        |
| **2a. Market Data**    | `lobster::md`                           | `STATIC`                  | `MarketDataSource` concept, `mmap` `FileSource`, optional `PcapSource`, zero-copy ITCH 5.0 parser, SBE header decoder.              |
| **2b. Order Book**     | `lobster::book`                         | `STATIC`                  | Pre-allocated order pool, open-addressing hash map, intrusive FIFO price levels, incremental BBO tracker, invariant verifier.       |
| **3. Strategy & Risk** | `lobster::strategy`<br/>`lobster::risk` | `INTERFACE` / `STATIC`    | CRTP `StrategyBase`, inventory-skewed market maker, pre-trade notional cap, sliding-window rate limiter, latching kill switch.      |
| **4. Gateway**         | `lobster::gateway`                      | `INTERFACE`               | Order command/event value types, `OrderGateway` concept/CRTP base, `NullGateway`, `ShadowGateway`, `LiveGateway` skeleton.          |
| **Engine Core**        | `lobster::engine`                       | `STATIC`                  | Wires `Parser -> OrderBook -> Strategy -> RiskEngine -> Gateway` into a single inlined event-processing pipeline.                   |
| **5. Simulator**       | `lobster::sim`                          | `STATIC`                  | Dual-clock priority queue, seeded log-normal latency model, virtual FIFO queue-position tracker, `SimGateway`, run metrics/hashing. |

---

## 3. Execution & Threading Models

LOBSTER supports two runtime topologies depending on whether the runner is operating in online (live/shadow) or offline (backtest) mode.

### 3.1 Online Topology (`live_runner` & `shadow_runner`)

```text
┌───────────────────────────┐         Lock-Free SPSC Ring         ┌─────────────────────────────────────────────────────┐
│   Feed Reader Thread      │       (alignas(64) slots, zero-     │        Engine Thread (Pinned Isolated Core)         │
│   (NIC / PCAP / Socket)   │        copy byte frames)            │                                                     │
│                           │                                     │  ┌────────┐   ┌──────┐   ┌──────────┐   ┌──────┐  │
│  recv/poll ──► frame msg ─┼──► [ Slot 0 | Slot 1 | ... | N ] ───┼─►│ Parser │──►│ Book │──►│ Strategy │──►│ Risk │  │
│                           │     tail (rel)       head (acq)     │  └────────┘   └──────┘   └──────────┘   └───┬──┘  │
└───────────────────────────┘                                     │                                             │     │
                                                                  │                                    ┌────────▼──┐  │
                                                                  │                                    │  Gateway  │  │
                                                                  │                                    └───────────┘  │
                                                                  └─────────────────────────────────────────────────────┘
```

- **Producer (Feed Thread):** Reads raw network packets or framed streams, strips transport headers (Ethernet/IP/UDP/MoldUDP64), and writes individual ITCH message frames into fixed-size SPSC slots along with capture/exchange timestamps.
- **Consumer (Engine Thread):** Pinned to an isolated CPU core to eliminate OS scheduler jitter and context-switch cache pollution. Polls the SPSC ring in a tight loop, parses the slot in place, updates the L3 book, evaluates the strategy, validates orders through the risk engine, and dispatches via the gateway before advancing the consumer `head` index.

### 3.2 Offline Deterministic Topology (`sim_runner`)

```text
┌─────────────────────────────────────────────────────────────────────────┐
│                    Single-Threaded Deterministic Loop                   │
│                                                                         │
│   ┌──────────────┐   MarketData   ┌─────────────────────────────────┐   │
│   │  FileSource  │───────────────►│     Dual-Clock Min-Heap PQ      │   │
│   │   (mmap)     │                │  (ordered by effective_time,    │   │
│   └──────────────┘                │   tie-broken by monotonic seq)  │   │
│                                   └────────────────┬────────────────┘   │
│                                                    │ pop next event     │
│         ┌──────────────────────────────────────────▼──────────┐         │
│         │  • MarketData    ─► Book.apply + QueueTracker + Strat│         │
│         │  • OrderArrives  ─► Insert Virtual Node at Level Tail│         │
│         │  • CancelArrives ─► Remove Virtual Node from Level   │         │
│         │  • Ack / Fill    ─► Strategy.on_ack / on_fill        │         │
│         └──────────────────────────────────────────┬──────────┘         │
│                                                    │ SimGateway.send()  │
│                                                    ▼                    │
│                                    Schedule future event (+ jitter)     │
└─────────────────────────────────────────────────────────────────────────┘
```

- **Single-Threaded Event Loop:** `sim_runner` eliminates thread scheduling non-determinism by driving both the simulated exchange and the client engine from a single priority queue.
- **Byte-Identical Reproducibility:** Given an identical input feed, configuration, and PRNG seed, every event tie-break and latency draw resolves identically, producing a deterministic SHA/FNV output hash of the run summary.

---

## 4. Component Deep Dive

### 4.1 Core Primitives & Lock-Free IPC (`libs/core`)

#### Fixed-Point Scalars (`types.hpp`, `fixed_point.hpp`)

- `Price_t`: Signed 64-bit integer (`int64_t`) representing price in $10^{-4}$ dollar ticks (matching NASDAQ ITCH 5.0 `Price (4)` encoding directly—e.g., `$150.2500` $\rightarrow$ `1502500`).
- `Qty_t`: Unsigned 32-bit integer (`uint32_t`) representing share counts.
- Strong type wrappers prevent accidental implicit conversions between prices, quantities, order IDs (`OrderId`), and timestamps (`Timestamp_ns`). Notional calculations (`Price_t * Qty_t`) widen to 128-bit (`__int128`) or overflow-checked 64-bit integers in the risk engine.

#### Cycle Clock (`cycle_clock.hpp`)

- **x86-64:** Uses `__rdtsc()` / `__rdtscp()` for sub-10ns latency instrumentation without VDSO syscall overhead.
- **ARM64 (Apple Silicon):** Reads the virtual counter register (`mrs %0, cntvct_el0`) with `std::chrono::steady_clock` fallback.
- **Calibration:** At process startup, measures hardware ticks against `std::chrono::steady_clock` over a short calibration window to derive a fixed-point `ticks_to_ns` scale factor.

#### Lock-Free SPSC Ring Buffer (`spsc_queue.hpp`)

- **Capacity & Indexing:** Compile-time or startup power-of-two capacity $N = 2^k$. Slot indices wrap via bitwise AND (`idx & (N - 1)`), avoiding integer division.
- **False-Sharing Elimination:** `head_` (written by consumer) and `tail_` (written by producer) are separated onto distinct `alignas(64)` cache lines.
- **Cached Shadow Indices:** Each side caches a local copy of the opposite index (`cached_head_` on producer, `cached_tail_` on consumer). The opposite atomic variable is loaded with `std::memory_order_acquire` **only** when the cached view indicates the ring is full or empty, drastically reducing cross-core cache-coherency traffic (MESI invalidations).
- **Memory Ordering:**
  - Producer writes payload bytes into `slots_[tail & mask]`, then executes `tail_.store(tail + 1, std::memory_order_release)`.
  - Consumer observes `tail_.load(std::memory_order_acquire)`, reads the payload view, processes the message, and executes `head_.store(head + 1, std::memory_order_release)` to release slot ownership.

---

### 4.2 Market Data Ingestion & Zero-Copy Parsing (`libs/md`)

#### Sources (`source.hpp`, `file_source.hpp`, `pcap_source.hpp`)

- Conforms to `concept MarketDataSource`, exposing `bool next(std::span<const std::byte>& frame, Timestamp_ns& ts)`.
- `FileSource` maps decompressed ITCH 5.0 binary files via `mmap` (`MAP_PRIVATE`, `MADV_SEQUENTIAL`), reading the 2-byte big-endian length prefix and yielding a `std::span` directly into the mapped page—zero user-space buffer copies. Optional `stock_locate` filtering discards irrelevant symbols before book dispatch.
- `PcapSource` _(stretch)_ reads PCAP captures via `libpcap`, strips Ethernet/IPv4/UDP headers, and unpacks MoldUDP64 packet blocks into individual ITCH message frames.

#### Zero-Copy ITCH 5.0 Parser (`itch/messages.hpp`, `itch/parser.hpp`)

- **Strict-Aliasing & Alignment Safety:** Rather than casting raw byte pointers via `reinterpret_cast<const AddOrderMsg*>` (which triggers undefined behavior on unaligned network frames), field accessors read fixed byte offsets using `std::memcpy` into local registers followed by `std::byteswap` (C++23) / `__builtin_bswap*`. Modern compilers optimize this pattern into a single unaligned load + `bswap` instruction.
- **Dispatch:** Inspects the 1-byte ASCII message tag and switches to a typed lightweight view:

| Tag | ITCH 5.0 Message          | Size | Book Action                                                         |
| :-- | :------------------------ | :--: | :------------------------------------------------------------------ |
| `S` | System Event              | 12 B | Tracks market open/close state                                      |
| `R` | Stock Directory           | 39 B | Maps `stock_locate` $\leftrightarrow$ ticker symbol                 |
| `A` | Add Order (No MPID)       | 36 B | Inserts passive limit order into L3 book                            |
| `F` | Add Order (MPID)          | 40 B | Inserts passive limit order into L3 book                            |
| `E` | Order Executed            | 31 B | Decrements resting order qty (removes if 0)                         |
| `C` | Order Executed With Price | 36 B | Decrements resting order qty; records execution price               |
| `X` | Order Cancel              | 23 B | Partial size reduction; preserves FIFO queue priority               |
| `D` | Order Delete              | 19 B | Removes resting order completely from level                         |
| `U` | Order Replace             | 35 B | Atomically deletes old `order_ref` and adds new `order_ref` at tail |

---

### 4.3 L3 Order Book & BBO Tracker (`libs/book`)

The L3 book reconstructs every individual resting order and its exact FIFO queue position while maintaining $O(1)$ amortized updates.

```text
  Open-Addressing Index              Order Node Pool (Contiguous Array)           Price Levels (Bid / Ask)
┌───────────────────────┐          ┌────────────────────────────────────┐       ┌──────────────────────────┐
│ order_ref ─► pool_idx │─────────►│ [idx] id | price | qty | prev | next│◄─────►│ PriceLevel (150.25)      │
└───────────────────────┘          └────────────────────────────────────┘       │  head_idx, tail_idx      │
                                                                                │  total_qty, order_count  │
                                                                                └──────────────────────────┘
```

- **Pre-Allocated Order Pool (`order_pool.hpp`):** A flat `std::vector<OrderNode>` sized once at startup, managed via an intrusive free-list index stack. Nodes reference each other by 32-bit pool indices rather than 64-bit pointers, halving link memory footprint and keeping nodes cache-dense.
- **Open-Addressing Hash Table (`order_index.hpp`):** Because NASDAQ `order_ref` numbers are sparse 64-bit integers, a power-of-two open-addressing table with linear probing and tombstone/backward-shift deletion maps `order_ref -> pool_idx` in $O(1)$ with zero heap allocations.
- **Price Level Indexing (`price_level.hpp`, `order_book.hpp`):**
  - Each `PriceLevel` maintains the `head` and `tail` pool indices of an intrusive doubly-linked FIFO list of `OrderNode`s, along with aggregate `total_qty` and `order_count`.
  - Active price levels around the inside market are indexed in $O(1)$ via a tick-offset sliding window array (with a sorted flat vector fallback for deep off-market orders).
- **Incremental BBO Tracker (`bbo.hpp`):** Stores `{best_bid, best_bid_qty, best_ask, best_ask_qty, valid}` in a single cache-line-aligned struct. Updated in $O(1)$ whenever an order improves the touch or modifies volume at the best level; scans inward to the next populated level only when the best price level empties completely.
- **Debug Invariants:** In debug and test builds, `check_invariants()` verifies:
  1. `best_bid < best_ask` (book is never crossed).
  2. Every level's `total_qty` equals the sum of `qty` across its intrusive FIFO list.
  3. Every active node in the pool appears in exactly one price level and matches the `order_index` lookup.

---

### 4.4 Strategy, Pre-Trade Risk & Order Gateway

#### Strategy (`libs/strategy`)

- **Compile-Time Interface:** `StrategyBase<Derived>` uses CRTP (enforced by `concept Strategy`) to expose `on_book_update`, `on_trade`, `on_ack`, `on_fill`, and `on_reject` with full compiler inlining.
- **Inventory-Skewed Market Maker (`market_maker.hpp`):** Computes mid-price $m = \frac{\text{bid} + \text{ask}}{2}$ and skews passive bid/ask quotes linearly against current net inventory $q$:
  $$\text{quote}_{\text{bid}} = \lfloor m - h - k \cdot q \rfloor, \qquad \text{quote}_{\text{ask}} = \lceil m + h - k \cdot q \rceil$$
  where $h$ is the base half-spread and $k$ is the inventory skew sensitivity. When net inventory approaches `max_inventory`, the strategy suppresses quoting on the inventory-increasing side.

#### Pre-Trade Risk Engine (`libs/risk`)

Every order intent emitted by the strategy passes synchronously through `RiskEngine::check(cmd)` before reaching the gateway:

1. **Kill Switch (`kill_switch.hpp`):** Latching boolean state. Trips immediately if:
   - Proposed order would self-uncross the market (`Buy` at `price >= best_ask` or `Sell` at `price <= best_bid` when configured as passive-only).
   - Resulting worst-case position (`current_inv + open_buy_qty` or `current_inv - open_sell_qty`) exceeds `max_position`.
   - Manually triggered. Once tripped, all subsequent orders return `RejectKillSwitch` until explicitly reset.
2. **Notional Cap:** Rejects (`RejectNotional`) if `price * qty > max_order_notional` using overflow-safe integer multiplication.
3. **Sliding-Window Rate Throttle (`throttle.hpp`):** Fixed-capacity circular buffer of the last $N$ accepted order timestamps. Rejects (`RejectThrottle`) if `now - timestamps[oldest] < window_duration`, bounding maximum order burst rate in $O(1)$ time and $O(N)$ static memory.

#### Order Gateway (`libs/gateway`)

- Defines strongly-typed value commands (`NewOrder`, `CancelOrder`) and execution reports (`Ack`, `Fill`, `Reject`, `CancelAck`).
- `Engine<Strategy, Gateway>` holds `Gateway` by value/reference as a template parameter satisfying `concept OrderGateway`, allowing `SimGateway`, `ShadowGateway`, and `LiveGateway` to inline directly into the engine's decision loop.

---

### 4.5 Discrete-Event Simulator & Exact L3 Queue Tracking (`libs/sim`)

#### Dual-Clock Event Queue (`event.hpp`, `event_queue.hpp`)

Simulates network propagation delay between the client engine and the matching engine using two logical clocks:

- **`T_exchange`:** Timestamp from the recorded ITCH feed when an exchange event occurs.
- **`T_client`:** Timestamp when the client observes market data (`T_exchange + L_inbound`) or emits an order. Outbound client commands arrive at the simulated exchange at `T_client + L_outbound`.

Events are stored in a min-heap (`EventQueue`) ordered by `(effective_timestamp, sequence_id)`. The monotonically increasing `sequence_id` guarantees strict total ordering when two events share the exact same nanosecond timestamp.

#### Latency Model (`latency_model.hpp`)

Inbound and outbound one-way latencies are sampled from a seeded `std::lognormal_distribution` ($\mu, \sigma$) backed by `std::mt19937_64`, modeling heavy-tailed network jitter while preserving exact determinism across runs with the same seed.

#### Exact L3 FIFO Queue-Position Tracker (`queue_tracker.hpp`)

Because LOBSTER maintains a full L3 book rather than aggregated L2 depth, passive fill simulation requires **no heuristic queue-depletion approximations**:

```text
Price Level 150.25 FIFO Queue:
  HEAD ──► [Real Order #1: 100] ──► [Real Order #2: 200] ──► [VIRTUAL ORDER: 50] ──► [Real Order #3: 150] ──► TAIL
                 ▲                                                   │
                 │                                                   ▼
       Real Executions ('E'/'C')                         Fills only after #1 and #2
       deplete from HEAD forward                         are completely executed/canceled
```

1. **Order Arrival (`OrderArrives`):** When a simulated passive `NewOrder` arrives at `T_exchange`, a `VirtualOrderNode` is appended to the **tail** of the corresponding price level's intrusive FIFO list (or filled immediately if marketable against the opposite book).
2. **Queue Advancement:**
   - Real `Add` messages at that price append behind the virtual node and have zero impact on its queue position.
   - Real `Cancel` (`X`) or `Delete` (`D`) messages remove the targeted real node; if it sat ahead of the virtual node, queue-ahead volume naturally decreases.
   - Real `Execute` (`E` / `C`) messages consume liquidity from the front of the price level. When executions reach and consume shares allocated to the `VirtualOrderNode`, the simulator emits a `Fill` event scheduled back to the strategy at `T_exchange + L_inbound`.
3. **Modeling Assumption:** Simulated orders are non-impacting ("small-order assumption")—they interact with recorded liquidity without altering subsequent historical ITCH messages.

---

## 5. Memory Ownership & Lifetime Rules

To prevent dangling pointers and use-after-free bugs in zero-copy pipelines, LOBSTER enforces strict ownership boundaries:

| Data Object                                   | Owner                                            | Lifetime                                                           | Rule                                                                                                                          |
| :-------------------------------------------- | :----------------------------------------------- | :----------------------------------------------------------------- | :---------------------------------------------------------------------------------------------------------------------------- |
| Raw ITCH Frame (`std::span<const std::byte>`) | `FileSource` (`mmap` region) or `SPSCQueue` slot | Until next `source.next()` call or `queue.pop()` release           | Parser views must **never** be stored beyond the current `Engine::step()` call.                                               |
| `OrderNode`                                   | `OrderPool`                                      | From `book.add()` until full execution/delete/replace              | Referenced across modules by 32-bit `PoolIndex` or 64-bit `OrderId`, never raw pointers.                                      |
| `VirtualOrderNode`                            | `QueueTracker` pool                              | From simulated `OrderArrives` until full `Fill` or `CancelArrives` | Linked into `PriceLevel` FIFO alongside real nodes; tagged via flag bit so real ITCH messages never collide with virtual IDs. |
| Diagnostics & Counters                        | Pre-allocated `RunStats` struct                  | Entire process lifetime                                            | Increment plain integer counters on the hot path; serialize/print only after the event loop terminates.                       |

---

## 6. Verification & Performance Methodology

1. **Differential Book Testing:** Synthetic random order streams (adds, partial cancels, replacements, multi-level sweeps) are fed simultaneously into `lobster::book::OrderBook` and a simple reference implementation built on `std::map` + `std::list`, asserting identical L1/L2/L3 state after every message.
2. **Zero-Allocation Enforcement:** Unit tests override global `operator new` / use a custom counting memory resource during steady-state `Engine::on_message()` replay to assert `allocations == 0`.
3. **Concurrency Stress Testing:** Two-thread producer/consumer stress tests push millions of variable-length frames through `SPSCQueue` under **ThreadSanitizer (`tsan`)** to verify acquire/release synchronization and data-race freedom.
4. **Latency & Throughput Benchmarking:** Google Benchmark suites (`extras/benchmarks/`) measure:
   - `itch::Parser` throughput (messages/sec and GB/sec).
   - `OrderBook::apply` latency distribution (`p50`, `p99`, `p99.9` in nanoseconds via `CycleClock`).
   - `SPSCQueue` cross-thread round-trip latency and throughput.
