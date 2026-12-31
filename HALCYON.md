# Halcyon

**A PolyStrata fork for running Qwen4-35B-A3B on an 8 GiB VRAM / 16 GiB RAM laptop — built for long agent sessions.**

Halcyon is based on PolyStrata `bdecedb61`. Upstream already gets the 35B MoE running on this card; Halcyon adds what a multi-hour coding agent needs: over dozens of turns and hundreds of thousands of context tokens, prefix reuse stays above 99%, the expert cache is not squeezed out by KV, and decode holds above 100 tok/s.

Five changes do that:

- **Three-tier expert cache** — experts move between VRAM / RAM / SSD by heat: VMM-segmented slabs, shedding experts that already have a RAM copy first, per-layer normalized eviction score, recent-first promotion.
- **No re-read on long tasks** — Basalt v0.9.0's byte-stream respell (MIT), plus checkpoint reordering and partial respell, so a re-tokenized thinking block no longer breaks prefix matching.
- **Single-slot session queue** — the session whose agent is still working keeps the slot; other sessions queue and the slot is handed over the moment a task settles.
- **In-engine vision** — the vision tower is built into the engine (no sidecar, saving a ~290 MiB CUDA context); it borrows VRAM per picture and returns it right after encoding.
- **Elastic KV reclaim** — KV no longer needed at request end, session switch or image encode is unmapped and given back to the expert cache.

Weights are not in this repo. File-by-file changes: [PATCHES.md](PATCHES.md); provenance and licenses: [NOTICE](NOTICE), [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Chinese intro: [README.md](README.md).

---

## Measured results

Test machine: RTX 5060 Laptop 8 GiB (sm_120), Core Ultra 7 251HX (18 cores), 16 GiB RAM (15.0 GiB usable), Kubuntu 26.04.1, CUDA 13.1, gcc 15.2. Power limit 95 W (default); 115 W shows no visible difference.

512K context; ~120 tok/s decode at a 72K prompt, ~3,500 tok/s cold prefill of 72K tokens, ~151 s prefill for a 472K-token book.

### Quant comparison: rainy-night convenience store (2026-12-31)

Same machine, same prompt, same config (only the model paths differ); each model ran two complete agent tasks (Pi, `--thinking xhigh`, default four tools read/bash/edit/write). Prompt and the four single-file HTML outputs: [`examples/rainy-store-bench/`](examples/rainy-store-bench/); full score sheet: [`评分.md`](examples/rainy-store-bench/评分.md).

| model | decode median (2 runs) | prompt coverage | quality /5 | outputs |
|---|---:|---:|---:|---|
| **UD-Q2_K_XL** | 107–111 tok/s | **47–50 / 50** | **4.35–4.55** | Three.js r128 684 KB / native WebGL2 73 KB |
| GSQ-RCO IQ3_XXS | **119–121 tok/s** | 45–48 / 50 | 3.60–4.10 | hand-written Canvas2D 53 KB / Three.js r147 661 KB |

- **Speed**: GSQ 8–10% faster, 700–1100 more experts in VRAM (expert bytes 11.7 GiB vs 12.78 GiB), 2–4x less disk read.
- **Quality**: UD better (mean 4.45 vs 3.85); its run 1 covered 50/50.
- **Known defect**: GSQ run 2 drag rotation is inverted.
- All four: 99.4–99.8% cache reuse, 23–46 min per run, 138–230K output tokens.

| | |
|---|---|
| <img src="docs/media/rainy-bench-ud-run1.png" width="420" alt="UD-Q2_K_XL run 1"><br>**UD-Q2_K_XL · run 1** (Three.js r128, 684 KB, score 4.55, 50/50 coverage) | <img src="docs/media/rainy-bench-ud-run2.png" width="420" alt="UD-Q2_K_XL run 2"><br>**UD-Q2_K_XL · run 2** (native WebGL2, 73 KB, score 4.35) |
| <img src="docs/media/rainy-bench-gsq-run1.png" width="420" alt="GSQ-RCO run 1"><br>**GSQ-RCO IQ3_XXS · run 1** (hand-written Canvas2D, 53 KB, score 3.60) | <img src="docs/media/rainy-bench-gsq-run2.png" width="420" alt="GSQ-RCO run 2"><br>**GSQ-RCO IQ3_XXS · run 2** (Three.js r147, 661 KB, score 4.10; drag rotation inverted) |

### 72K+4K routine bench (UD-Q2_K_XL)

Official sampling (temp 1.0 / top_p 0.95 / top_k 20 / seed 42), 72,166-token prompt + 4,096-token output, single-copy corpus. Median **prefill 3,552 tok/s / decode 120.2 tok/s** (nolock, n=6; 3,125 / 121.0 with `--lock-experts`).

### 472K full-book cold prefill (《醒世恆言》472,729 tokens, UD)

The whole 40-chapter public-domain novel in one prompt: **prefill 151.4 s (3,123 tok/s), decode 11,339 tokens (95.9 tok/s)**, 4 min 31 s total; the output lists all 40 chapters and 40 plot details, see [`examples/outputs/醒世恆言_472k_总结.md`](examples/outputs/醒世恆言_472k_总结.md). With `--lock-experts` the same run took 190.0 s / 2,492 tok/s.

### Standard benchmark (PolyStrata `strata bench run`, standard-v1, UD)

All prefix/conversation caches off, otherwise production config; engine restarted per run (22 requests: 1 warmup + 3×short/4k/16k + 12 sanity).

| setup | prompt-16k prefill / decode | prompt-4k prefill / decode | sanity |
|---|---:|---:|---:|
| **UD-Q2_K_XL, nolock** (3 runs) | **3,723** / 119.0 | 2,837 / 112.0 | 10, 9, 9 /12 |
| UD-Q2_K_XL, lock (3 runs) | 3,858 / 117.8 | 2,692 / 117.9 | 9, 11, 9 /12 |
| GSQ-RCO IQ3_XXS (2 runs) | 3,768 / 123.9 | 3,112 / 124.8 | 9, 8 /12 |

95 W vs 115 W (beast mode) shows no visible difference; raw data under [`docs/bench-results/2026-12-31-rtx5060-halcyon-ud-standard/`](docs/bench-results/2026-12-31-rtx5060-halcyon-ud-standard/README.md) and `...-gsq-95w-standard/`, `...-gsq-115w-standard/`. Sanity failures are the model wrapping its JSON answer in a ```json fence — right content, wrong format. The nolock gain is in long-context prefill (72K 3,552 vs 3,102; 472K 3,123 vs 2,492); at 4k/16k the two are even.

### Vision

In-engine vision tower (mmproj Q8_0, ~585 MiB of weights pinned in host RAM). One picture encodes in **122–191 ms**, cache hit 2 ms; a miss also pays tower attach (~0.6 s) and borrowing 820 MiB of VRAM from the expert cache (0.2–0.8 s).

---

## What was changed

### 1. Expert tiers: VRAM / RAM / SSD

- ~3,700–4,500 experts in VRAM (4.6–4.8 GiB), the rest in RAM (page cache + 7.4–7.9 GiB mapped, not pinned), read from the file on demand
- VRAM experts are shed during long tasks (for KV and new experts): to RAM first, then to the file, and back when needed
- Partial mirror (`STRATA_POLY_MIRROR_MAX_GIB`): when RAM cannot pin all of them, pin the hottest part by heat and stream the rest from the mapped file
- `release_cold_pinned()`: under memory pressure release the coldest pinned experts (LRU + heat) and clear `lock_asked_` so they can return later
- Release order: host buffers / page cache first (soft floor from `--conversation-cache-min-free-mib`), then cold experts (`STRATA_POLY_LOCK_HEADROOM_MIB`)
- Expert-cache slabs are VMM-backed (unmap keeps the address range, grow re-maps; no cudaMalloc/cudaFree)
- Eviction score normalized per layer (`recent_ / layer mean`); promotion prefers recently used (`recent_*64 + cumulative`)
- Expert upload: 16 MiB pinned double buffer + `cudaMemcpyAsync` overlap

### 2. No re-read on long tasks

- **respell (byte-stream matching)**: when the agent sends a thinking block back, re-tokenization can land on different token boundaries. From Basalt v0.9.0 verbatim: `meet_held` / `splice_held` / `respell_cap` / `respell_refusal` / `respell_before_media`; held ids are spliced back into the prompt by byte stream, taking reuse from "re-read 70–90K every turn" to 99%+
- **Streaming argument order**: `frontend.py` emits non-string tool-call arguments in the model's order (reordered JSON keys break the byte-stream match)
- **Decode checkpoints** every 2048 tokens (`--prompt-cache-every 2048`), spread by position (last + anchor + even spread in the latest window)
- **Partial respell**: when `meet_held` fails entirely, splice at the last byte-aligned token boundary on both sides; pictures (negative-id runs) are handled too
- `drop_for_current()` protects prompt / root checkpoints, only evicts decode checkpoints
- A new conversation displaces the old one to disk or RAM; disk tier 16 GiB with age pruning
- Idle park off by default (`--conversation-idle-seconds 0`)

### 3. Single-slot session queue

- `--total-slots 1`: one slot, no VRAM competition
- `session_fifo.py`: the session whose agent is still working (or whose tool is running) keeps the slot; others queue; the slot is handed over as soon as the task settles
- Requests identify the session via `x-session-affinity` (or `x-client-request-id` etc.); the Pi extension `extras/pi/session-activity.ts` reports activity

### 4. Sampling and precision

- KV nvfp4; checkpoints bf16 (half the memory, <0.4% state rounding on restore)
- Official sampling defaults: `temperature=1.0 top_p=0.95 top_k=20`
- Built-in MTP (the model's own MTP head) + `--draft-head-q4` + `--draft-vocab-file`
- `STRATA_POLY_STOCHASTIC_MTP=1`: Leviathan exact rejection sampling (unbiased under random sampling)
- 512K context (`--max-context 524288`)

### 5. Other

- PLE table read on demand with `--ple-direct` (not resident in RAM); S3-FIFO row cache 2M rows, optionally persisted to `runtime/ple-cache-q8.bin`
- PolyStrata's own 6-panel web monitor (`http://127.0.0.1:8081/`)
- `script_filter: auto`, `--shared-prefix-mib 256`

---

## Model files (not in this repo)

Two weight sets (place under the model directory):

- **GSQ-RCO IQ3_XXS**: main weights ~14.5 GiB + PLE/engram table Q8_0 ~20.3 GiB
- **UD-Q2_K_XL**: main weights ~15.1 GiB + the same PLE/engram table Q8_0 ~20.3 GiB

Upstream GSQ-RCO publishes only `...-00001-of-00002.gguf`; the PLE table (`Qwen4-35B-A3B-engram-Q8_0.gguf`) is separate, and we rename it to `...-00002-of-00002.gguf` so `--model` looks like a two-shard model.

Also needed: `mmproj-Qwen4-35B-A3B-Q8_0.gguf` (vision, optional), `draft_vocab.bin` (MTP vocab, optional), a tokenizer directory, and `expert-profile.txt` (`terminal/data/profiles/qwen4exp-40x256.prof` is a sample).

## Build

```bash
cd engine
cmake -G Ninja -B ../build -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CUDA_ARCHITECTURES=120-real -DSTRATA_BUILD_POLY=ON \
  -DSTRATA_ENABLE_CUDA=ON -DSTRATA_BUILD_TESTS=OFF
ninja -C ../build strata-poly
```

## Run

Two edits: the model directory (`config/models_dir.txt`, one line) and the API key (`CHANGE_ME` in the template):

```bash
echo /path/to/PolyStrata-data > config/models_dir.txt
./render-config.py          # @HOME@ / @MODELS@ -> real paths, writes config/strata-halcyon.json
./start-halcyon.sh          # port 8081 (HALCYON_PORT), context from config/context.txt
```

Two profiles: `config/strata-halcyon.json.tpl` (GSQ) and `config/strata-ud-q2_k_xl.json.tpl` (UD). `start-halcyon.sh` renders the template on every start; `HALCYON_CFG=config/strata-ud-q2_k_xl.json` switches profile; `HALCYON_MODELS=/path/to/models` overrides the model dir; `TOKENIZER=` overrides the tokenizer.

Or hand-fill a config and start from `terminal/`:

```bash
python3 -u -m serve.server --engine strata --config /path/to/config.json \
  --host 127.0.0.1 --port 8081 --tokenizer /path/to/tokenizer
```

The server speaks the OpenAI Responses API (`/v1/responses`); the web monitor is at `http://127.0.0.1:8081/`.

## Layout note

`engine/` is PolyStrata `bdecedb61` + our patches. `terminal/` (serve, monitor, CLI) is PolyStrata `bdecedb61` + our patches. Everything else follows `bdecedb61`. The upstream README is kept at [README.polystrata.md](README.polystrata.md).

## Known limits

- Measured only on RTX 5060 Laptop 8 GiB (sm_120) + 16 GiB RAM + Kubuntu 26.04 + CUDA 13.1; rebuild for your arch
- `prefix_anchor.hpp` / `idle_expiry.hpp` from Basalt v0.9.0 are pure-CPU headers; `session_fifo.py` is plain Python
- Single slot (`total_slots 1`), for one user / one task; multi-slot configs are untested
- 16 GiB RAM class needed (cold experts live in RAM / page cache, not pinned; dropping `--lock-experts` measured 12–15% faster 72K cold prefill)
- Tuned only for the two Qwen4-35B-A3B weight sets; other models/quants use PolyStrata's stock config
- Weights not included; build the engine yourself (see Build)
- A new conversation parks the old one to disk (1–3 s); switching back restores it from disk

## FAQ

| symptom | cause / fix |
|---|---|
| `...-00002-of-00002.gguf` not found | upstream has only 00001; the PLE table is `Qwen4-35B-A3B-engram-Q8_0.gguf`, renamed to 00002 |
| `/v1/...` returns 401 | `api_key` in the config is still `CHANGE_ME`; change it or send `Authorization: Bearer <key>` |
| `unknown argument` at start | use the `strata-poly` built from this repo |
| `RAM ran out loading` | not enough RAM: close other memory users; make sure `--lock-experts` is not set |
| not enough VRAM | lower `--max-context` or `--vram-reserve-mib`; keep `--kv nvfp4` |
| feels slow | with official sampling (temp=1.0) MTP acceptance varies with the text (~70–80%), 110–130 t/s is normal; greedy is faster |
| switching sessions in a long task | the single slot parks the old conversation to disk and restores it (1–3 s); `session_fifo.py` keeps the same session on the slot |
| turn off session queueing | set `STRATA_SESSION_IDLE_S` / `STRATA_SESSION_TOOL_HOLD_S` small or 0 |

## License

This repository is **mixed licensed**:

- **MIT** ([LICENSE](LICENSE)) — PolyStrata base code (© 2026 Niko1221 / Strata contributors, © 2026 VecSzn / PolyStrata contributors), the Basalt v0.9.0 files (`prefix_anchor.hpp`, `idle_expiry.hpp`, `session_fifo.py`; © 2026 Jesús Gulfo, see `third_party/basalt/LICENSE`), and Halcyon's own patches and docs (© 2026 skyrayss and the Halcyon contributors).
- **Apache License 2.0** ([LICENSE-APACHE](LICENSE-APACHE)) —
  - the MoE-Turbo v1.2.0 PLE row cache (S3-FIFO + persistence) in `engine/src/ngram/ple_reader.cpp` ([appergb/MoE-Turbo](https://github.com/appergb/MoE-Turbo), formerly Qwen4-8G-Turbo; © 2026 Qwen4-8G-Turbo Contributors);
  - the GDN/QSA kernels in `engine/src/poly/qwen4_gdn_prompt.cu`, `qwen4_qsa_select.cu` and `qwen4_qsa_tc.cu`, which credit Infernix / NInfer (Ian Ranson, Neroued, and contributors) and Basalt, shipped with PolyStrata upstream.

Model weights are not in this repository and follow their own licenses. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) and [NOTICE](NOTICE).
