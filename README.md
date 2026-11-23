# LOBSTER

**L**ow-latency **O**rder **B**ook & **S**trategy **T**rading **E**ngine **R**untime — a deterministic, zero-allocation C++ trading engine and discrete-event L3 backtesting simulator.

LOBSTER decouples a deterministic core decision engine (`lobster_engine`) from its execution environment. Market-data parsing, full-depth (L3) order book reconstruction, strategy evaluation, and pre-trade risk checks compile into a single static library linked across three runners (`sim_runner`, `shadow_runner`, and `live_runner`), ensuring that strategy code validated in simulation executes the exact same code path in production.

---

## Key Features

- **Zero-Allocation Hot Path:** Pre-allocated order pools, open-addressing order-reference index tables, intrusive doubly-linked FIFO price levels, and fixed-size ring buffers—zero `new`/`malloc`, zero exceptions, and zero logging on the critical path.
- **Zero-Copy Binary Parsing:** `std::span`-based NASDAQ TotalView-ITCH 5.0 parser (`S`, `R`, `A`, `F`, `E`, `C`, `X`, `D`, `U`) using alignment-safe `std::memcpy` + byte-swap accessors.
- **Lock-Free Cache-Aligned IPC:** Power-of-two single-producer/single-consumer (SPSC) ring buffer with `alignas(64)` cache-line isolation, cached consumer/producer indices, and explicit acquire/release memory ordering.
- **Compile-Time Polymorphism:** CRTP and C++20/23 concepts (`Strategy`, `OrderGateway`, `MarketDataSource`) eliminate virtual dispatch overhead on the hot path.
- **Fixed-Point Arithmetic:** Strong integer types (`Price_t`, `Qty_t`) prevent unit mix-ups and floating-point rounding drift in order book and risk calculations.
- **Pre-Trade Risk Controls:** Hard single-order notional caps, sliding-window order-rate throttling, and a latching kill switch (self-uncross guard + max inventory breach).
- **Exact L3 Queue-Position Simulation:** Dual-clock (`T_exchange` vs. `T_client`) discrete-event simulator with seeded log-normal network latency jitter and virtual FIFO order tracking for realistic passive fill modeling.

---

## Architecture

```mermaid
flowchart TD
    MD["Market Data Source<br/>(ITCH File · PCAP)"]
    Q["Lock-Free SPSC Queue<br/>(cache-line padded, zero-alloc)"]

    subgraph CORE["Core Engine — lobster_engine"]
        direction TB
        P["Zero-Copy Parser (ITCH 5.0)"]
        B["L3 Order Book + BBO Tracker"]
        S["Strategy (CRTP)"]
        R["Pre-Trade Risk Engine"]
        P --> B --> S --> R
    end

    G["Order Gateway (CRTP / Concept)"]
    SIM["sim_runner<br/>(Discrete-Event Backtest)"]
    SH["shadow_runner<br/>(Dark Canary Telemetry)"]
    LV["live_runner<br/>(Production Skeleton)"]

    MD --> Q --> P
    R --> G
    G --> SIM
    G --> SH
    G --> LV
```

### Runners

| Executable      | Mode                   | Description                                                                                                                                                          |
| :-------------- | :--------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `sim_runner`    | **Backtest**           | Single-threaded, deterministic replay of recorded ITCH feeds against a local L3 FIFO matching engine with simulated network latency.                                 |
| `shadow_runner` | **Canary** _(stretch)_ | Consumes market data and evaluates strategy/risk signals, suppressing order egress while timestamping "dark" orders to measure queue survival and adverse selection. |
| `live_runner`   | **Live** _(skeleton)_  | Compile-only skeleton demonstrating pinned-core engine threading and `LiveGateway` wiring (kernel-bypass/DPDK egress out of scope for `v0.1.0`).                     |

---

## Prerequisites

- **Compiler:** GCC ≥ 15 or Clang ≥ 22 (Apple Clang 15+ on macOS) with C++20/23 support
- **Build Tools:** CMake ≥ 3.25 (4.0+ recommended) and Ninja
- **Optional:**
  - `libpcap` (`libpcap-dev` on Ubuntu; built-in on macOS) if building with `-DLOBSTER_ENABLE_PCAP=ON`
  - Python 3 (for data slicing, synthetic feed generation, and plotting scripts in `tools/`)

All C++ dependencies (**GoogleTest**, **Google Benchmark**, and **CLI11**) are automatically fetched at pinned tags via CMake `FetchContent`.

---

## Building & Testing

LOBSTER uses `CMakePresets.json` for standardized out-of-tree builds:

| Preset       | Purpose                                                        |
| :----------- | :------------------------------------------------------------- |
| `debug`      | Debug symbols, assertions/book invariant checks enabled        |
| `release`    | Full optimizations (`-O3`) + Google Benchmark targets enabled  |
| `asan-ubsan` | AddressSanitizer + UndefinedBehaviorSanitizer                  |
| `tsan`       | ThreadSanitizer (used for SPSC queue concurrency stress tests) |

### Build and Run Tests

```bash
# Configure, build, and run unit + integration tests (Debug)
cmake --preset debug
cmake --build --preset debug
ctest --preset debug

# Release build (includes micro-benchmarks)
cmake --preset release
cmake --build --preset release
ctest --preset release

# Sanitizer verification
cmake --preset asan-ubsan && cmake --build --preset asan-ubsan && ctest --preset asan-ubsan
cmake --preset tsan && cmake --build --preset tsan && ctest --preset tsan
```

---

## Data Setup & Usage

### 1. Prepare Market Data

Small deterministic binary fixtures are committed under `data/fixtures/` for unit tests and CI. For full-day backtests, download a sample NASDAQ TotalView-ITCH 5.0 file (e.g., a BX sample day) and slice it to a single symbol:

```bash
# Fetch and decompress a sample ITCH 5.0 file into data/raw/
./tools/fetch_itch_sample.sh

# Optional: extract a single symbol (e.g., AAPL) for faster iteration
python3 tools/slice_itch.py --input data/raw/<day>.ITCH50 --symbol AAPL --output data/raw/AAPL.ITCH50

# Or generate a deterministic synthetic ITCH feed
python3 tools/gen_synthetic_itch.py --output data/fixtures/synthetic.ITCH50
```

### 2. Run a Simulation

```bash
./build/release/src/sim_runner/sim_runner \
  --input data/raw/AAPL.ITCH50 \
  --symbol AAPL \
  --seed 42
```

Running `sim_runner` outputs execution metrics (fills, fill rate, realized and mark-to-market PnL, final inventory, pre-trade risk reject counts) along with a deterministic output hash (`same input + same seed => identical hash`).

### 3. Run Micro-Benchmarks

```bash
./build/release/extras/benchmarks/bench_spsc_queue
./build/release/extras/benchmarks/bench_itch_parser
./build/release/extras/benchmarks/bench_order_book
```

---

## Project Structure

```text
lobster/
├── cmake/                  # Compiler warnings, sanitizers, FetchContent, FindPCAP
├── data/
│   ├── fixtures/           # Committed tiny binary feeds for CI & unit tests
│   └── raw/                # Downloaded full-day ITCH files (git-ignored)
├── docs/                   # Architecture notes, benchmark results, ADRs
├── extras/benchmarks/      # Google Benchmark suites (SPSC, parser, order book)
├── libs/
│   ├── core/               # Layer 1: fixed-point types, cycle clock, SPSC ring buffer
│   ├── md/                 # Layer 2a: MarketDataSource, mmap FileSource, ITCH 5.0 parser
│   ├── book/               # Layer 2b: order pool, open-addressing index, L3 book, BBO
│   ├── risk/               # Layer 3: notional cap, sliding-window throttle, kill switch
│   ├── strategy/           # Layer 3: CRTP StrategyBase & inventory-skewed market maker
│   ├── gateway/            # Layer 4: OrderGateway concept/CRTP & Null/Shadow/Live gateways
│   ├── engine/             # Aggregate static library (lobster_engine)
│   └── sim/                # Layer 5: dual-clock event queue, latency model, queue tracker
├── src/
│   ├── sim_runner/         # Offline backtesting CLI executable
│   ├── shadow_runner/      # Dark-order live canary runner (stretch)
│   └── live_runner/        # Production runner skeleton
├── tests/                  # Cross-module replay invariant & determinism tests
└── tools/                  # Python/shell helpers for data fetching, slicing, and plotting
```

---

## Documentation

- [`docs/architecture.md`](docs/architecture.md) — Detailed system design, threading model, and component invariants
- [`docs/benchmarks.md`](docs/benchmarks.md) — Measured parser throughput, book-update latency (p50/p99), and SPSC throughput
- [`data/README.md`](data/README.md) — Guide to downloading and slicing NASDAQ ITCH 5.0 sample datasets
