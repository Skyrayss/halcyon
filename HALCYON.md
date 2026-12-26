# Halcyon

**A PolyStrata fork for running Qwen4-35B-A3B (GSQ-RCO IQ3_XXS main weights ~3.25-bit, ~14.5 GiB + Q8_0 PLE/engram table ~20.3 GiB) on an 8 GiB VRAM / 16 GiB RAM laptop GPU.**
Binary builds are architecture-specific (ours: `-DCMAKE_CUDA_ARCHITECTURES=120-real`). The GitHub
Release v0.1.0 attaches `strata-poly-linux-x64-cu131-sm120` — ready for **RTX 50 series (sm_120)** with
CUDA 13.1 runtime libs (sha256 `95f9469b5c2be24b3e2c07de8b20db50e50a59c78a13eccc9b8581523659e1f3`);
other cards: rebuild for your arch.

> 中文介绍见 [README.md](README.md)。

Halcyon = PolyStrata (engine + Python serve + web monitor)
+ the Apache-2.0 `qwen4-sm89.patch` from [appergb/Qwen4-8G-Turbo](https://github.com/appergb/Qwen4-8G-Turbo)
+ byte-stream respell and the single-slot session queue copied verbatim from
  Basalt v0.9.0 (MIT)
+ a set of patches aimed at **one thing**: keeping a long coding-agent task on a small GPU
fast and cache-consistent (no re-reading the prompt, no dropped KV, no quality loss).

Tested on: NVIDIA RTX 5060 Laptop 8 GiB (sm_120), Intel Core Ultra 7 251HX (18 cores), 15.0 GiB usable RAM (16 GB physical), Kubuntu 26.04, CUDA 13.1.
Model: Qwen4-35B-A3B **GSQ-RCO IQ3_XXS** main weights (35B MoE, ~3B active, ~3.25-bit) + **Q8_0** ngram PLE/engram table
(the PLE table is Q8_0, not IQ3; read on demand with `--ple-direct`).
Weights are not in this repo — see "Model files" below.

## What you get (measured on the test machine)

| | value |
|---|---|
| context | 524,288 tokens (`--kv nvfp4`) |
| decode (72K prompt, official sampling, xhigh) | ~110–130 tok/s (MTP built-in, ~54% draft acceptance) |
| prompt read (long task) | median 0.8 s, 99.88% reused (after the respell fix) |
| experts | 4,390 VRAM / 6,106 pinned RAM + 1,965 spare slots (2.0 GiB); VRAM-shed experts move to RAM, and back to the file when RAM is tight (three-tier flow) |
| PLE row-cache hit rate | 86–91% (S3-FIFO, 2M rows, persisted across restarts) |

## Differences from upstream PolyStrata

### 1. Engine (`engine/`, C++/CUDA)
- **Turbo performance patch** (`third_party/turbo-qwen4-8g/qwen4-sm89.patch`, Apache-2.0):
  chunked resident prefill, deferred GR, partial mirror, hybrid cold split,
  P-WORKERS, VNNI, staged tiles, PLE S3-FIFO row cache, MTP draft improvements.
- **Expert-cache flow for 8 GiB VRAM** (VRAM -> RAM -> file, and back; VRAM experts are shed
  over a long task, and because they can move across the three tiers the stable configuration
  can run a 512K context):
  `release_cold_pinned()` (lock_settle releases the coldest pinned expert when RAM
  is low; clears `lock_asked_` so it can come back), `STRATA_POLY_LOCK_HEADROOM_MIB`
  (1.5 GiB) with a re-lock hysteresis band (release stops at 1536, re-lock above 2048 MiB),
  release order (host buffers / page cache go first at the soft floor 1920 MiB, cold experts
  only at the lock floor 1536 MiB), `STRATA_POLY_MIRROR_SPARE_GIB` (2.0 GiB extra host
  slots for VRAM-shed experts), hottest-quarter re-queue on piece release, lock-queue
  admission threshold (+ rescheduled experts with `recent_ > 0` pass), LRU victim,
  `settle_swaps()`, `lock_done_` guard, `reserve_host_ram()` + `VISION_RESERVE` command
  (serve frees host RAM before starting the CPU vision encoder).
- **Conversation cache that survives long agent tasks**:
  `decode_checkpoint()` (burst-aware checkpoints during decode),
  `drop_for_current()` (prompt/root checkpoints pinned; decode checkpoints evicted first),
  `linear_continue` fix in `resume()`, `park_current_and_clear()`,
  disk tier `each_live_ids()`, `--conversation-cache-disk-max-age-days N` age pruning,
  `--conversation-idle-seconds S` park + release KV.
- **basalt respell** (Basalt v0.9.0, MIT — files copied verbatim with headers):
  `prefix_anchor.hpp` (`meet_held`, `splice_held`, `respell_cap`, `respell_before_media`),
  `idle_expiry.hpp` (`idle_expired_at`). When a client such as Pi sends the thinking
  text back and re-tokenisation lands on different token boundaries, the prompt is
  spliced to the held ids by byte stream, so the KV cache is reused instead of
  re-reading 70–90K tokens. Pictures after the splice point get their rows shifted.
- `conv_cache.hpp` (basalt root-pin + LRU) is copied for reference, not compiled in.
- Cherry-picked from newer PolyStrata upstream (MIT): `541b52b54` (double-buffered
  `fill_expert_cache` uploads via `pinned_upload.hpp`) and `461599a9c`
  (`reasoning_loop_recovery="recover"` for Qwen4 — lazy re-render + token-id fallback).

### 2. Serve (`terminal/serve/`, Python)
- `session_fifo.py` **sticky single-slot queue**: the slot stays with the session whose
  agent task is still active (idle 60 s, tool-hold 600 s); other sessions wait instead
  of interrupting. `POST /v1/session-activity {session, active}` +
  `x-session-affinity` header; Pi extension in `extras/pi/session-activity.ts`.
- `responses.py`: optional `STRATA_DEBUG_REASONING=1` stderr debug line.
- `frontend.py`: non-string tool-call arguments (e.g. `edits` arrays) are streamed as soon
  as the model writes them, preserving the model's JSON member order; the old hold-until-call-end
  path reordered keys and made the client send back bytes that broke byte-stream respell
  (a prompt re-read of 70-130K tokens).
- `server.py`: `VISION_RESERVE <mib> <keep>` before starting the CPU vision encoder.
- Web monitor: PolyStrata's own 6-panel monitor (`/`, `#ttrace`, …). Turbo's
  standalone `serve.py` dashboard is not used.

See [PATCHES.md](PATCHES.md) for the file-by-file list and [NOTICE](NOTICE) for
licenses and provenance.

## Math benchmark

| Benchmark | Score (n=3) | Notes |
|---|---|---|
| **AIME 2025** | **87/90 = 96.7%** | 3 misses (#7 sample 2, #15 samples 1/2) |
| **AIME 2026** | **87/90 = 96.7%** | only #15 failed (all 3 runs hit the 128K output limit: 1 wrong, 2 unscored) |

Settings: Qwen4-35B-A3B GSQ-RCO IQ3_XXS, `reasoning.effort=xhigh`,
`temperature=1.0 top_p=0.95 top_k=20`, `max_output_tokens=128000`, no tools;
MathArena-style `\boxed{}` instruction + last-chance; exact numeric match of the
boxed value; 3 independent samples averaged. **No other benchmarks were run.**

## Measured on a long agent task (86 requests / 65 min / 370K context)

Floating-isle Three.js scene written by the model in one Pi agent task (10:39:54-11:44:22, 64.5 min).

| | |
|---|---|
| prompt tokens | 25,307,810, **reused 99.88%** (25,278,662; only 29,089 read) |
| output tokens | 342,319, weighted decode **113.7 tok/s** |
| prompt read | median **0.8 s** (26-1,000 new tokens); first 4,552-token read 9.3 s |
| context peak | 371K / 512K |
| GPU | median 90%, 68-69 C, ~77 W |
| RAM / swap | 13.1 GiB / 3.3 GiB (8 GiB zram) |

By context length (decode median / cache hit): <20K 110.6 / 44.2%; 60-120K 137.4 / 97.6%;
120-200K 132.7 / 99.97%; 200-300K 111.9 / 99.98%; 300-370K **87.3** / 99.94% (64 requests).

Prefill (prompt read): overall average **279 tok/s** (29,089 new tokens / 104.3 s);
cold new content 491 tok/s (4,552 tokens, 9.3 s) and **2,098 tok/s** (7,340 tokens, 3.5 s);
warm continuation 26-1,000 tokens in 0.2-1.7 s (median 0.8 s).

Decode by output type x context length (1 s samples, median tok/s; cells with <20 samples omitted):

| output type | all | <120K | 120-200K | 200-300K | 300-370K |
|---|---:|---:|---:|---:|---:|
| thinking | 105.8 (2201) | 111.9 (1122) | 116.3 (231) | 102.4 (421) | 86.5 (427) |
| write | 139.6 (488) | - | 149.1 (245) | 133.9 (231) | - |
| edit | 116.6 (234) | - | 134.5 (24) | 121.1 (110) | 107.0 (100) |
| bash | 93.2 (56) | - | - | - | 93.0 (55) |
| answering | 81.4 (24) | - | - | - | 79.0 (21) |

(read 6, todo 3: too few samples, omitted.)

Vision (1280x720 screenshot, 951 input tokens with text): cold (encoder start 1.0 s + encode + rows)
prompt read **6.0 s**, whole request 8.8 s; warm (same image cached in /dev/shm) prompt read **0.3 s**,
whole request 0.9 s.

## Measured on a second long run (two tasks + one compaction, 213 requests / 112 min / 504K context)

Same machine and engine, `reasoning.effort=xhigh`. One session ran two tasks back to back:

1. Tianqiong Shengcheng (req 1–127, 73 min)
2. Floating Isle (req 128–213, 40 min) — Pi triggered a context compaction at 504K context (req 140)

1-second `/metrics` sampling, 6,754 samples.

| | value |
|---|---|
| requests / wall time | 213 / 112.6 min |
| generation time | 4,929 s (82.2 min) |
| output tokens | 519,163 |
| average decode | 104.1 tok/s (active-second mean) / 105.3 (output ÷ generation seconds) |
| per-request decode | median 103.0, min 56.5, max 153.4 |
| context peak | 504,173 / 512K |
| prompt read | median 0.88 s, p90 4.7 s, 507 s total (7.5% of wall time) |
| MTP acceptance | median 74% |

Segments:

| segment | req | gen s | decode median | decode mean | context peak | output |
|---|---:|---:|---:|---:|---:|---:|
| task 1 Tianqiong Shengcheng | 1–127 | 3,348 | 108.6 | 110.8 | 419K | 378,928 |
| task 2 Floating Isle (before compaction) | 128–139 | 1,006 | 82.7 | 82.5 | 504K | 77,656 |
| the compaction call itself | 140 | 82 | 66.2 | 65.9 | 188K | 6,072 |
| task 2 Floating Isle (after compaction) | 141–213 | 440 | 108.5 | 109.4 | 125K | 56,507 |

By context length (during generation, 1 s samples):

| context | samples | decode median | decode mean |
|---|---:|---:|---:|
| 0–50K | 711 | 108.1 | 110.9 |
| 50–100K | 388 | 118.6 | 124.7 |
| 100–150K | 575 | 119.3 | 123.5 |
| 150–200K | 459 | 119.6 | 115.3 |
| 200–250K | 415 | 111.9 | 114.8 |
| 250–300K | 347 | 101.0 | 103.3 |
| 300–350K | 391 | 104.5 | 104.8 |
| 350–400K | 446 | 89.4 | 87.7 |
| 400–450K | 515 | 77.5 | 78.5 |
| 450–500K | 549 | 90.1 | 87.7 |
| 500–504K | 133 | 74.5 | 74.3 |

By output type (1 s samples):

| type | samples | median | mean |
|---|---:|---:|---:|
| thinking | 2,850 | 95.8 | 93.9 |
| tool arg: write | 1,301 | 127.2 | 123.4 |
| tool arg: edit | 561 | 116.1 | 115.6 |
| tool arg: bash | 77 | 100.9 | 105.8 |
| tool arg: read | 24 | 81.3 | 87.9 |
| tool arg: todo | 6 | 112.3 | 109.9 |
| answering | 107 | 79.2 | 85.2 |

Resources (112.6 min window):

| | mean | median | peak | min |
|---|---:|---:|---:|---:|
| RAM used (15.0 GiB usable) | 13.16 GiB | 13.12 | 14.03 | 10.94 |
| swap used (8 GiB zram) | 4.08 GiB | 4.07 | 5.42 | 1.69 |
| VRAM used (8 GiB) | 7.75 GiB | 7.75 | 7.75 | 7.65 |
| GPU utilization | 68.3% | 90% | 100% | 0% |
| GPU temperature | 61.7 C | 63 | 77 | 40 |
| GPU power | 53.8 W | 61.9 | 94.8 | 4.6 |
| GPU expert count | 2,912 | 2,849 | 4,391 | 1,227 |

Disk:

| | value |
|---|---|
| SSD read | 508 GB (cold experts read back from the SSD) |
| SSD write | ~12 GB (3 conversation snapshot parks ≈ 9 GB) |
| zram swap compressed writes | 100+ GB (in RAM, not disk wear) |

## Runtime requirements

Tested on (the machine these numbers come from):

| | |
|---|---|
| OS | Linux x86_64 — Kubuntu 26.04.1 LTS (Ubuntu 26.04.1 + KDE Plasma) |
| GPU | NVIDIA RTX 5060 Laptop, **8 GiB VRAM**, sm_120 (Blackwell) |
| Driver | 620.73.04 (CUDA 13.x capable) |
| CUDA toolkit | 13.1 (`nvcc`), build with `-DCMAKE_CUDA_ARCHITECTURES=120-real` |
| Compiler / build | gcc 15.2, CMake, Ninja |
| CPU | Intel Core Ultra 7 251HX (18 cores: 6 P + 12 E) |
| RAM | 16 GB physical (15.0 GiB usable) minimum for this config |
| Swap | zram (8 GiB) recommended; the pinned expert cache may be compressed there |
| Disk | ~35 GiB model files (IQ3_XXS main ~14.5 GiB + Q8_0 PLE ~20.3 GiB) + up to 16 GiB conversation disk tier (configurable) |
| Python | 3.14, stdlib + `jinja2` (chat template); see `terminal/requirements.txt` |

Notes:
- The engine builds for the architecture you pass in `-DCMAKE_CUDA_ARCHITECTURES`
  (our config is `120-real`); rebuild for your own GPU.
- The config expects the full weights in RAM/VRAM: 4,390 experts in VRAM
  (~4.8 GiB), the rest (6,106) in pinned host RAM (~7.1 GiB) via
  `--lock-experts`; `STRATA_POLY_MIRROR_SPARE_GIB=2.0` adds 1,965 *empty* host
  slots (they cost no RAM pages until a VRAM-shed expert lands there, so this
  is capacity, not overhead). On 16 GiB RAM this leaves ~2–4 GiB for the OS.
  With less RAM, drop `--lock-experts` (slower: cold experts are re-read from
  the SSD); lowering `STRATA_POLY_MIRROR_SPARE_GIB` saves no memory, it only
  removes the slots a shed expert could move into.
- `--ple-direct` reads the PLE ngram table from the GGUF file on demand (not
  kept in RAM); `STRATA_PLE_CACHE_FILE` keeps the S3-FIFO row cache on disk
  between restarts (~0.3 GB).
- `STRATA_PLE_THREADS=16` (CPU threads for the PLE gather pool).

## Model files (not in this repo)

Mixed precision note: the main weights are GSQ-RCO IQ3_XXS, while the PLE/engram table published separately
is **Q8_0** (`Qwen4-35B-A3B-engram-Q8_0.gguf`, 20.3 GiB); it is not an IQ3 file.

Note on the file names: the GSQ-RCO repository (`ISTA-DASLab/Qwen4-35B-A3B-GSQ-RCO-GGUF`)
publishes **only** `...-00001-of-00002.gguf`; there is no `00002` shard. Its PLE/engram
table is published separately as `Qwen4-35B-A3B-engram-Q8_0.gguf` (21,760,487,616 B).
We downloaded that file and **renamed** it to `Qwen4-35B-A3B-GSQ-RCO-IQ3_XXS-00002-of-00002.gguf`
(and symlinked `Qwen4-35B-A3B-ngram-Q8_0.gguf` to it for `--ple-gguf`).

- `Qwen4-35B-A3B-GSQ-RCO-IQ3_XXS-00001-of-00002.gguf` (main weights, ~14.5 GiB)
- `Qwen4-35B-A3B-GSQ-RCO-IQ3_XXS-00002-of-00002.gguf` = the renamed `Qwen4-35B-A3B-engram-Q8_0.gguf` (**PLE ngram table, Q8_0**, ~20.3 GiB, read on demand by `--ple-direct`)
- `Qwen4-35B-A3B-ngram-Q8_0.gguf` → symlink to the PLE table above (`--ple-gguf`)
- `mmproj-Qwen4-35B-A3B-BF16.gguf` (vision, optional)
- `draft_vocab.bin` (curated MTP draft vocab, optional but used in our config)
- a tokenizer directory (`ps_tokenizer/tokenizer` in our setup)

## Build

Linux, CUDA 13.1, gcc, ninja:

```bash
cd engine
cmake -G Ninja -B ../build -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CUDA_ARCHITECTURES=120-real -DSTRATA_BUILD_POLY=ON \
  -DSTRATA_ENABLE_CUDA=ON -DSTRATA_BUILD_TESTS=OFF
ninja -C ../build strata-poly
```

## Run

Copy `examples/strata_turbo.example.json`, fill in your paths, the API key and the
`exe` path (built `strata-poly`). Then either:

```bash
CONFIG=/path/to/strata_turbo.json TOKENIZER=/path/to/tokenizer ./examples/run.sh
```

or from `terminal/`:

```bash
python3 -u -m serve.server --engine strata --config /path/to/strata_turbo.json \
  --host 127.0.0.1 --port 8081 --tokenizer /path/to/tokenizer
```

The server speaks the OpenAI Responses API (`/v1/responses`) and the PolyStrata
web monitor is at `http://127.0.0.1:8081/`.

## Architecture note (Basalt modules)

`prefix_anchor.hpp`, `idle_expiry.hpp`, `conv_cache.hpp` (Basalt v0.9.0) are pure-CPU headers (byte-stream
matching / idle expiry), and `session_fifo.py` is plain Python — none of them touch CUDA or the GPU.
Basalt itself only supports Blackwell (sm_120 / RTX 50), but only these GPU-independent modules were copied,
so they work on any architecture the engine is built for.

## Layout note

`engine/` is PolyStrata `5d1dc8a09` (+ cherry-pick `541b52b54`) + `qwen4-sm89.patch` + our patches.
`terminal/` (serve, monitor, CLI) is PolyStrata `e61f1179f` (+ cherry-pick `461599a9c`) + our patches.
The other directories follow `e61f1179f`.

## License

This repository is **dual/mixed licensed**:

- **Apache License 2.0** (full text: [LICENSE-APACHE](LICENSE-APACHE)) — the
  `qwen4-sm89.patch` from [appergb/Qwen4-8G-Turbo](https://github.com/appergb/Qwen4-8G-Turbo)
  (© 2026 Qwen4-8G-Turbo Contributors). It is applied inside `engine/`, so the engine
  changes it contributes are distributed under Apache-2.0 (copy in `third_party/turbo-qwen4-8g/`).
- **MIT** ([LICENSE](LICENSE)) — PolyStrata base code (© 2026 Niko1221 / Strata contributors,
  © 2026 VecSzn / PolyStrata contributors), the Basalt v0.9.0 files
  (`prefix_anchor.hpp`, `idle_expiry.hpp`, `conv_cache.hpp`, `session_fifo.py`;
  © 2026 Jesús Gulfo, see `third_party/basalt/LICENSE`), and Halcyon's own patches/docs
  (© 2026 skyrayss and the Halcyon contributors).

Model weights are not in this repository and follow their own licenses. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) and [NOTICE](NOTICE).
