# Halcyon — changes on top of upstream

Base: **PolyStrata `bdecedb61`** (2026-12-30, Bundle 8A). Everything in this file is our own
addition on top of that. Our changes touch 37 files (about +9,600 lines).

## Engine (C++/CUDA) — `engine/src/poly/`

### Expert cache / VRAM-RAM flow (for 8 GiB cards)
- `release_cold_pinned()`: called from `lock_settle()`; when MemAvailable drops below the lock floor,
  pick the coldest pinned piece by recent-use average (`recent_` LRU + 0.001 * cumulative), release it
  back to its file, and clear `lock_asked_` so the expert can be locked again later. Has a 5 s cooldown
  and a floor → floor+256 MiB hysteresis. When a piece is released, the hottest quarter of its experts
  is re-queued so they come back.
- **Release order**: whichever floor is higher fires first — the soft floor (`--conversation-cache-min-free-mib`
  + 25%) frees host buffers / page cache, the cold-expert floor is `STRATA_POLY_LOCK_HEADROOM_MIB`.
  With min-free 2560 → soft floor 3072, page cache is freed before cold experts (headroom 2048).
- `STRATA_POLY_LOCK_HEADROOM_MIB`: free RAM kept for locking; `lock_loop` re-locks only above
  headroom + 512 MiB.
- **Partial pinned mirror** (`STRATA_POLY_MIRROR_MAX_GIB`): when available − kHeadroom < the total cold
  expert bytes, `build_mirror()` pins the hottest part by heat instead of pinning nothing; the rest is
  streamed from the mapped files. Cap the pinned mirror with `STRATA_POLY_MIRROR_MAX_GIB`.
- **Expert cache slabs are VMM-backed**: `exp_slabs_` reserves its address range once (`vmm_reserve` +
  `vmm_map`); `slab_shrink_to` unmaps and keeps the address range, `slab_grow_to` re-maps the same
  addresses (`cudaMalloc` fallback). Slab granularity 64 MiB.
- **Shedding prefers experts with a RAM copy** (`slab_shrink_to`): experts in `mirror_of_` / cold LUT /
  `kept_` go first; one without a copy stays in VRAM as long as possible.
- **Eviction score normalized per layer** (`recent_ / layer mean`); **promotion prefers recently-used
  experts** (`recent_*64 + cumulative`).
- `lock_loop` reads shed experts past the OS page cache (`O_DIRECT`).
- `mind_vram()` loop after a request ends and after the idle park; new conversation start `release_kv()`.
- `mind_card_vram(allow_grow, mid_gen, force)`: `first_call` only records the snapshot on the process's
  first allow_grow poll; `force` only bypasses the 120 ms poll rate limit (finish_read's 8-pass grow loop
  used to be a no-op because `force` made every pass a first_call).
- `finish_read` / `trim_kv` grow loops: after a read ends (or unreachable KV is trimmed), loop up to 8
  passes of `mind_vram(force)` to grow the expert cache back right away instead of waiting for the
  request to finish.

### Elastic KV
- `release_kv_to(keep_rows)` (`engine_kv_cow.cpp`): unmap only the KV rows above `keep_rows`.
- `HasReleaseKvTo` trait + Tier 0 active-sequence reclaim in `evict_idle_gpu_for_vram`: a one-slot
  serve reclaims KV too (the `!multi_gpu_enabled()` gate and the `seqs_.size() <= 1` check were
  removed/relaxed).
- `KvReclaimGuard` registers its hook unconditionally on a one-slot serve.
- `resize_card_cache` tries KV reclaim before shedding experts; `start_fresh` calls `release_kv()`.
- `HasMindVram` + new-conversation release so the expert cache can grow into freed KV.

### Vision tower (in-engine)
- `vit_gpu.cu` / `vit_gpu.h` / `vit_f16.h` / `vit_geometry.cpp` / `vit_geometry.h` / `image_prep.cpp` /
  `image_prep.h` / `gguf_lite.cpp` / `gguf_lite.h` + `engine_vision.{cpp,hpp}`: the vision tower is built
  into `strata_poly_kernels` (no sidecar, no second CUDA context). Engine commands `VISION_LOAD`,
  `VISION_ENCODE`, `VISION_DETACH`; `--vision <mmproj> --vision-min-tokens --vision-max-tokens`.
- Pinned weights + VMM attach/detach (following Basalt's `stage(pinned=true)` + `vis_attach`/`vis_detach`
  idea): weights live in pinned host memory; attach maps them into VRAM and copies up, detach unmaps and
  releases the pages, keeping the address range and the pinned bytes.
- Per-request VRAM borrow: `VISION_ENCODE` raises the reserve to `asked_reserve + need` (from the
  picture's token count), then `VISION_DETACH` returns to the startup reserve.
- `STRATA_VISION_TIMING=1` prints `vision timing: borrow=... encode=...`.

### Conversation cache (no re-read on long Pi/agent tasks)
- `decode_checkpoint()`: checkpoints during decode (`--prompt-cache-every`), spread by position
  (last + anchor + even spread in the latest `max(span, 32768)` window).
- `drop_for_current()`: protects the prompt / root checkpoints, evicts only decode checkpoints.
- `linear_continue` in `resume()`; `park_current_and_clear()`; `disk_max_age_days` pruning;
  `each_live_ids()` for the disk tier.
- `kept.resume(ids_use)` fix (the respell splice was never used for matching); picture indices after a
  respell use `imgs` (not `pictures.at`).
- `--conversation-idle-seconds S`: park + release KV when idle; 0 (our default) turns idle park off.

### basalt respell (byte-stream matching) — from Basalt v0.9.0 (MIT)
- `prefix_anchor.hpp` (copied verbatim): `meet_held`, `splice_held`, `respell_cap`, `respell_refusal`,
  `respell_before_media`, `slot_cover`, `shared_start`.
- `idle_expiry.hpp` (copied verbatim): `idle_expired_at`.
- `find_respell_impl()` in `conversations.hpp`: orchestration — call `meet_held`, partial respell fallback
  at the last byte-aligned token boundary on both sides, picture-aware splice; `respell_refusal` checks.
- `main.cpp`: respell splice, `splice_held`, `respell_cap`, `respell_before_media`; `TOUCH`;
  `VISION_RESERVE`.

### IQ3_XXS TC kernel (our own)
- `moe_iq3xxs_tc.cu` / `.hpp` (about 995 lines): a fused CUDA SM80+ SWAR IQ3_XXS (type 18) MoE prefill
  kernel, written as the IQ3_XXS twin of upstream's `moe_iq3s_tc` (IQ3_S, type 21). Gate + up + SwiGLU +
  clamp + Q8_1 (0-ULP expf) in one kernel; down + scatter in another. Opt-in with
  `STRATA_POLY_CUDA_MOE_IQ3XXS_TC=1` (measured: no visible gain on the test machine, so not enabled).

### PLE row cache (from MoE-Turbo, Apache-2.0)
- `engine/src/ngram/ple_reader.cpp`: the scan-resistant S3-FIFO row cache and the `SPLE0001` cache-file
  persistence, adapted from MoE-Turbo (formerly Qwen4-8G-Turbo) commit `69dbeec`, Copyright 2026
  Qwen4-8G-Turbo Contributors, Apache-2.0. Modified by Halcyon to fit the newer PolyStrata `ple_reader`
  layout (the file header carries the §4(b) change notice). `STRATA_PLE_CACHE_FILE` enables persistence.

### Build
- `engine/cmake/strata_poly.cmake`: adds `moe_iq3xxs_tc.cu` and the vision sources to `strata_poly_kernels`.
- `cli_options.{cpp,hpp}`: `--vision`, `--vision-min-tokens`, `--vision-max-tokens`.

## Serve (Python) — `terminal/serve/`
- `session_fifo.py` (from Basalt v0.9.0, MIT, then extended by us): sticky single-slot queue; the slot
  stays with the session whose agent task is still active (idle 60 s, tool-hold 600 s). Our changes:
  arrival-order tickets that survive keep-alive retries, timeout drops a waiter only when the caller has
  no ticket, `cancel(ticket)`, and handing the slot over as soon as `set_activity(active=false)` arrives.
- `server.py`: `POST /v1/session-activity`; session id from headers (`SESSION_HEADERS` in Basalt's order
  + `x-client-request-id`); in-engine vision (`vision_load` / `vision_detach` / `vision_encode` /
  `_vision_need_mib` / `_smart_resize_tokens`); `x-session-affinity`; `VISION_RESERVE` for the CPU path.
- `server_parts/http_handler.py`: in-engine vision branches.
- `server_parts/vision_engine.py`: in-engine tower (no sidecar), `_vit_geom`, `_vit_weights_mib`,
  `_vit_work_mib`, `_VIT_CUDA_CTX_MIB`.
- `frontend.py`: non-string tool-call arguments are streamed in the model's order (fixes JSON key
  reordering that broke byte-stream respell and caused long re-reads).
- `responses.py`: optional `STRATA_DEBUG_REASONING=1` debug line.

## Not in this repository

- Model weights (Qwen4-35B-A3B, GSQ-RCO / UD quantizations, PLE/engram table, mmproj, draft vocab) are
  **not** redistributed here. Download them from their authors and follow their own licenses.
- API keys, runtime caches, session logs are not in this repository.

## Rebuild the engine from scratch

```bash
cd engine
cmake -G Ninja -B ../build -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CUDA_ARCHITECTURES=120-real -DSTRATA_BUILD_POLY=ON \
  -DSTRATA_ENABLE_CUDA=ON -DSTRATA_BUILD_TESTS=OFF
ninja -C ../build strata-poly
```

Copy `build/strata-poly` to `terminal/engine-poly/strata-poly` (or set `exe` in the config).
