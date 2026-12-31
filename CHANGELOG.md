# Changelog

## v0.2.0 (2026-12-31)

Base: **PolyStrata `bdecedb61`** (2026-12-30, Bundle 8A) + Basalt v0.9.0 helpers (MIT) + Halcyon's own patches.
The S3-FIFO PLE row cache and its persistence in `engine/src/ngram/ple_reader.cpp` come from MoE-Turbo
(Apache-2.0).

### Engine
- **Rebased onto PolyStrata `bdecedb61`**: all Halcyon changes re-applied on the new base (split engine monolith,
  `poly_env`, new upstream CUDA bundles).
- **Partial pinned mirror** (`STRATA_POLY_MIRROR_MAX_GIB`): when available − kHeadroom < the total cold experts,
  pin the hottest part by heat instead of pinning nothing; the rest streams from the mapped files.
- **Elastic KV**: `release_kv_to(keep_rows)`, `HasReleaseKvTo`, Tier 0 active-sequence reclaim in
  `evict_idle_gpu_for_vram`, `resize_card_cache` KV reclaim hook, `seqs_.empty()` allows a one-slot serve.
- **Expert-cache flow**: `has_ram_copy` slab shrink priority, VMM-backed `ExpSlab` (`vmm_backed` /
  `alloc_exp_slab`), per-layer normalized eviction score, recent EMA promotion, `lock_loop` O_DIRECT,
  slab granularity 128 MiB, `release_cold_pinned()` with 5 s cooldown and floor → floor+256 MiB hysteresis.
- **`STRATA_POLY_BULK_PIN_MIRROR` is off by default**: with `--lock-experts` the upstream tier default let
  `lock_loop` copy shed experts out of the model file during requests (3.2 GiB per run) — measured 72K prefill
  3394 → 2582 tok/s, decode 131 → 97. With it off: 3406 / 136.4.
- **Fixed mis-ported items**: `start_fresh` calls `release_kv()`; the `!multi_gpu_enabled()` gate on
  `evict_idle_gpu_for_vram` removed; Tier 0 `pos==0` uses `release_kv()`; `KvReclaimGuard` hook registered
  unconditionally; `kept.resume(ids_use)` (the respell splice was never used for matching); picture indices after
  respell use `imgs`; `mind_card_vram`'s `first_call` only records the snapshot and `force` only bypasses the
  120 ms poll rate limit; `finish_read` / `trim_kv` 8-pass forced grow loops work again; our `q6_k`
  dense-requant tier dropped.
- **In-engine vision** (`vit_gpu.cu` + `vit_geometry` / `image_prep` / `gguf_lite`, `EngineVision`, `--vision`,
  `VISION_LOAD` / `VISION_ENCODE` / `VISION_DETACH`): pinned weights + VMM attach/detach, per-picture VRAM
  borrow, `STRATA_VISION_TIMING`.
- **IQ3_XXS TC kernel** (`moe_iq3xxs_tc.cu`, ~995 lines): our own IQ3_XXS (type 18) twin of upstream's
  `moe_iq3s_tc`; opt-in with `STRATA_POLY_CUDA_MOE_IQ3XXS_TC=1` (measured: no visible gain, not enabled).
- **S3-FIFO PLE row cache + persistence** (`ple_reader.cpp`, from MoE-Turbo `69dbeec`): `STRATA_PLE_CACHE_FILE`
  (`SPLE0001` format).

### Serve
- **Basalt v0.9.0 SessionFifo wiring**: `POST /v1/session-activity`, session id from headers (`SESSION_HEADERS`
  in Basalt's order, plus `x-client-request-id`), `note_reply`.
- **Single-slot queue fixes**: strict arrival order (tickets survive keep-alive retries, `cancel(ticket)`), a
  timeout drops a waiter only when the caller has no ticket (fixed a queue deadlock), the slot is handed over as
  soon as the session's task settles.
- **In-engine vision**: `_vision_need_mib` / `_smart_resize_tokens` / `_vit_geom`, `vision_load` /
  `vision_detach` / `vision_encode`, `elastic_release_after_encode`.
- `frontend.py`: non-string tool-call arguments streamed in the model's order.
- `responses.py`: optional `STRATA_DEBUG_REASONING=1` debug line.

### Config / layout
- **Two profiles**: `config/strata-halcyon.json.tpl` (GSQ-RCO IQ3_XXS) and `config/strata-ud-q2_k_xl.json.tpl`
  (UD-Q2_K_XL); `switch_on_request: true` so a request naming either model loads it.
- Self-contained layout: `render-config.py` renders `config/strata-halcyon.json` from the template;
  `start-halcyon.sh` renders on every start, `HALCYON_CFG=...` switches profile, `HALCYON_MODELS=...` overrides
  the model dir, `config/models_dir.txt` holds the one external path; see `MOVING.md`.
- Production config: 512K context, `--kv nvfp4`, no `--lock-experts` (measured 12–15% faster 72K cold prefill;
  experts stay in RAM / page cache), `--vram-pool`, `--vram-reserve-mib 192`, `--expert-swaps 64`,
  `--prompt-batch 1024`, `--conversation-cache-min-free-mib 2560`, `STRATA_POLY_LOCK_HEADROOM_MIB=4096`,
  `STRATA_POLY_MIRROR_MAX_GIB=5.0`, `--conversation-idle-seconds 0`, `idle_unload_s: 300`,
  `warm_start: false`, `reasoning_loop_recovery: wrap`.

### Verified on RTX 5060 Laptop 8 GiB + 16 GiB RAM (Kubuntu 26.04, CUDA 13.1)
- Current measurements live in README.md "实测" / HALCYON.md "Measured results": the GSQ-RCO IQ3_XXS vs
  UD-Q2_K_XL comparison (2026-12-31), the 72K+4K routine bench, the 472K full-book cold prefill, and the UD
  standard benchmark.

## v0.1.0 (2026-12-24)

Base: PolyStrata `5d1dc8a09` (engine) / `e61f1179f` (terminal) (+ upstream cherry-picks `541b52b54`, `461599a9c`)
+ appergb/Qwen4-8G-Turbo `qwen4-sm89.patch` (Apache-2.0) + Basalt v0.9.0 helpers (MIT).
First release: expert-cache flow, Basalt respell (`prefix_anchor.hpp`), `session_fifo.py` + `/v1/session-activity`,
in-engine vision tower, elastic KV.
