# Changelog

## v0.1.0 (Halcyon first release, 2026-12-24)

Base: PolyStrata 5d1dc8a09 (engine) / e61f1179f (terminal)
(+ upstream cherry-picks 541b52b54 and 461599a9c) + appergb/Qwen4-8G-Turbo
`qwen4-sm89.patch` (Apache-2.0) + Basalt v0.9.0 helpers (MIT).

### Engine
- Expert-cache flow for 8 GiB VRAM: `release_cold_pinned()`, `STRATA_POLY_LOCK_HEADROOM_MIB`
  (1536), `STRATA_POLY_MIRROR_SPARE_GIB` (2.0 GiB extra spare host slots), lock-queue
  admission, hottest-quarter re-queue on piece release, LRU victim, `settle_swaps()`,
  `lock_done_` guard, lock hysteresis (release stops at 1536, re-lock above 2048 MiB).
- Release order: soft floor (host buffers / page cache at 1920 MiB) before the cold-expert
  floor (1536 MiB).
- `reserve_host_ram()` + `VISION_RESERVE` command: serve frees host RAM before starting
  the CPU vision encoder (`VISION_RESERVE 1536 1536`).
- Double-buffered expert uploads (`pinned_upload.hpp`, cherry-pick upstream `541b52b54`).
- Conversation cache: `decode_checkpoint()`, `drop_for_current()` (prompt/root protection),
  position-based checkpoint thinning (last + anchor + even spread over the latest
  `max(span, 32768)` window), `linear_continue` resume fix, `park_current_and_clear()`,
  disk-tier `each_live_ids()`, `--conversation-cache-disk-max-age-days` (age pruning at start).
- basalt respell (Basalt v0.9.0, MIT): byte-stream matching (`meet_held`, `splice_held`,
  `respell_cap`, `respell_refusal`, `respell_before_media`), partial respell fallback at the
  last token-boundary alignment, picture-aware splice (negative-id runs, rows re-located),
  `RESUME-DBG` / `RESPELL-DBG` diagnostics.
- Disk restore precedence fix (a shared prefix no longer shadows a parked conversation).
- `--conversation-idle-seconds 0` by default (single slot: idle park is not worth it).
- `TOUCH` keepalive (optional, from serve session-activity).

### Serve
- `session_fifo.py` sticky single-slot queue + `POST /v1/session-activity` +
  `x-session-affinity`; Pi extension in `extras/pi/session-activity.ts`.
- `frontend.py`: non-string tool-call parameters are streamed in the model's order
  (fixes JSON key reordering that broke byte-stream respell and caused long re-reads).
- `reasoning_loop_recovery="recover"` merge (cherry-pick upstream `461599a9c`).
- `responses.py` optional `STRATA_DEBUG_REASONING=1` debug line.

### Repository notes
- The upstream `.github/workflows/` CI files are removed in this fork (they target
  upstream runners and would only fail/notify on a fork); nothing else in `.github/`
  or `docs/` was changed.

### Release assets
- `strata-poly-linux-x64-cu131-sm120` — prebuilt engine binary for RTX 50 series
  (sm_120) with CUDA 13.1 runtime libs: sha256 `95f9469b5c2be24b3e2c07de8b20db50e50a59c78a13eccc9b8581523659e1f3`.
- Other GPUs: rebuild with `-DCMAKE_CUDA_ARCHITECTURES=<your sm>` (see HALCYON.md).

### Config
- Example: `examples/strata_turbo.example.json` (512K context, nvfp4 KV, window 8,
  built-in MTP + q4 draft head + curated vocab, prompt-cache 6 / every 2048,
  conversation-cache 512 MiB / 3 slots, disk tier 16 GiB, age 2 days,
  `--conversation-cache-min-free-mib 1536`, `STRATA_POLY_LOCK_HEADROOM_MIB=1536`).

### Verified on RTX 5060 Laptop 8 GiB + 16 GiB RAM (Kubuntu 26.04, CUDA 13.1)
- Qwen4-35B-A3B GSQ-RCO IQ3_XXS, 512K context: ~110-130 tok/s decode (72K prompt,
  official sampling, xhigh).
- Long agent task (86 requests / 65 min / 370K context): 113.7 tok/s weighted decode,
  99.88% prompt reuse (25.3M prompt tokens, 29,089 read), median 0.8 s prompt read;
  by output type thinking 105.8 / write 139.6 / edit 116.6 / bash 93.2 / answering 81.4 tok/s.
- Math: AIME 2025 87/90 = 96.7%, AIME 2026 87/90 = 96.7% (n=3, xhigh, temp 1.0,
  top_p 0.95, top_k 20, max 128K, boxed answer).
