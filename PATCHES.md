# Halcyon — changes on top of upstream

Base: PolyStrata `5d1dc8a09` (engine) and `e61f1179f` (terminal/serve),
with two PolyStrata upstream commits cherry-picked (`541b52b54` engine double-buffered
expert upload, `461599a9c` serve `reasoning_loop_recovery` for Qwen4),
plus the Apache-2.0 `qwen4-sm89.patch` from
[appergb/Qwen4-8G-Turbo](https://github.com/appergb/Qwen4-8G-Turbo)
(kept in `third_party/turbo-qwen4-8g/`, already applied in `engine/`).

Everything in this file is our own addition on top of that.

## Engine (C++/CUDA) — `engine/src/poly/`

Files we changed: `conversation_disk_store.{cpp,hpp}`, `conversations.hpp`,
`engine.{cpp,hpp}`, `grammar.hpp`, `main.cpp`; new headers `prefix_anchor.hpp`,
`idle_expiry.hpp`, `conv_cache.hpp`.

### Expert cache / VRAM-RAM flow (for 8 GiB cards)
- `release_cold_pinned()`: called from `lock_settle()` every 32 `run()` calls;
  when MemAvailable drops below the lock floor, pick the coldest pinned piece
  by recent-use average (`recent_` LRU + 0.001 * cumulative), release it back to
  its file, and clear `lock_asked_` so the expert can be locked again later.
  Covers both `mirror_blocks_` and `lock_blocks_`; has a 5 s cooldown and a
  floor → floor+256 MiB hysteresis. When a piece is released, the hottest
  quarter of its experts is re-queued so they come back.
- **Release order**: the cold-expert floor is `STRATA_POLY_LOCK_HEADROOM_MIB`
  (1536 MiB); the higher soft floor (`--conversation-cache-min-free-mib 1536` +
  384 = 1920 MiB) makes the engine free host buffers / page cache first, so the
  two do not fight.
- `STRATA_POLY_LOCK_HEADROOM_MIB` (default 1536, production 1536): free RAM
  kept for locking; `lock_loop` re-locks only above headroom + 512 MiB (2048),
  leaving a 256 MiB hysteresis band so experts do not thrash.
- `STRATA_POLY_MIRROR_SPARE_GIB`: **adds** spare host slots (`spares[c] += 1`,
  not dropping pinned experts) so experts the card sheds have a place in RAM
  instead of being re-read from the SSD; default 2.0 GiB.
- `lock_queue` admission threshold (candidate must be hotter than the coldest
  locked piece; experts with `recent_ > 0` that were just released pass),
  LRU victim selection, `settle_swaps()` before releasing
  (no in-flight swap with a dangling source), `lock_done_` guard.
  `lock_loop` no longer waits for request end (`lock_idle_` gate removed): it
  locks whenever something is queued (may compete with disk reads; revertable).
- `reserve_host_ram()` + `VISION_RESERVE <mib> [keep_mib]` command: shrinks host
  buffers and, if still short, releases cold experts until `MemAvailable >= mib + keep`.
  Serve sends `VISION_RESERVE 1536 1536` before starting the CPU vision encoder.
- `pinned_upload.hpp` + `fill_expert_cache` double buffering (16 MiB pinned
  staging, `cudaMemcpyAsync` overlap) — cherry-picked upstream `541b52b54`.
- `--dense-requant q6_k` (dense layers), `--checkpoint-dtype bf16` (halves checkpoint RAM; `f32` if bit-exact restore is wanted).

### Conversation cache (no re-read on long Pi/agent tasks)
- If a respell match fails as a whole (`meet_held` returns nothing), a **partial
  respell** is tried: walk the bytes from the first id difference, take the last
  alignment point where both sides sit on a token boundary (i0, j0), and splice
  `held[0..i0) ++ prompt[j0..)`; `RESPELL-DBG` prints the mismatch context.
- Pictures inside the prompt are negative-id placeholder runs; a splice may cross
  them and the picture rows are re-located from the spliced prompt
  (`first_image = -1`, run count/length checked; falls back if inconsistent).
- `decode_checkpoint()`: burst-aware checkpoint during decode
  (`main.cpp` calls it after decode reads); works together with Turbo's
  `--prompt-cache` / `--prompt-cache-every`.
- `drop_for_current()`: protect all prompt-phase checkpoints (the prompt and
  the root) from eviction; decode checkpoints are dropped first.
- Checkpoint thinning (`mark()`): keeps the last checkpoint and the anchor (the
  end of the last request's prompt), and spreads the rest evenly over the latest
  turn, with a window of at least the last 32K tokens (a very short turn still
  keeps recent coverage).  A mismatch in the newest reply then resumes from a
  nearby checkpoint instead of the root.  Disk snapshots keep up to 5 checkpoints
  (`kDiskTurnStates`).
- `resume()` `linear_continue`: only continue linearly when the whole target
  sequence matches (`same >= target.seq.size()`), otherwise `branch(at)` and
  park the old conversation instead of cutting it.
- `park_current_and_clear()`: park + release KV (used by
  `--conversation-idle-seconds`); counts a successful disk-tier park as ok.
- Disk tier: `each_live_ids()` for respell candidates;
  `--conversation-cache-disk-max-age-days N` (age pruning at start: drop
  snapshots unused for N days plus the blocks only they referenced).
- `set_token_bytes()`: token raw bytes from the grammar/tokenizer.

### basalt respell (byte-stream matching) — from Basalt v0.9.0 (MIT)
- Candidate filtering uses basalt's `respell_refusal` (post-media / no-room /
  shorter rules; longest eligible candidate wins) — no hand-written guards.
Copied verbatim with provenance headers (see NOTICE):
- `prefix_anchor.hpp`: `meet_held` / `splice_held` / `respell_cap` /
  `respell_before_media` / `respell_grown` / `respell_refusal`.
  In `main.cpp` `generate()`: when a client sends back the thinking text and
  re-tokenisation breaks token boundaries, the prompt is spliced to the held
  ids (`held[..held) ++ prompt[resume..)`), guarded by `respell_cap`, and
  pictures after the splice point have their row indices shifted
  (`respell_before_media`).
  `find_respell()` offers the live slots, pinned prefixes, auto prefixes and
  the disk store (`each_live_ids`); candidates are filtered with basalt's
  `respell_refusal` (longest eligible spelling).  Pictures are negative-id
  placeholder runs matched by id, so a splice may cross them; the picture rows
  are re-located from the spliced prompt.  `STRATA_DEBUG_RESUME=1` prints
  `RESPELL-DBG` (including the first byte mismatch when the client changed the
  bytes of a past message) and `RESUME-DBG`.
- `idle_expiry.hpp`: `idle_expired_at` for `--conversation-idle-seconds`.
- `conv_cache.hpp`: copied but not compiled in (Turbo's `Checkpoint` has no
  LRU stamp; `drop_for_current` covers the root pin).

### Config notes (see `examples/strata_turbo.example.json`)
The example is the config we run on an RTX 5060 Laptop 8 GiB (sm_120) with
Qwen4-35B-A3B GSQ-RCO IQ3_XXS: `nvfp4` KV, `--window 8 --mtp-window 8`,
built-in MTP with `--draft-head-q4` + `--draft-vocab-file`,
`--lock-experts --expert-swaps 256`, `--conversation-cache-mib 512`,
`--conversation-cache-slots 3`, `--conversation-idle-seconds 0` (off: a single-slot single-user setup gains little from idle KV release and pays park+restore time),
disk tier 16 GiB, `--prompt-cache 6 --prompt-cache-every 2048`,
`--park-checkpoints 3`, `script_filter: auto`, expert-profile write-back.

## Serve (Python) — `terminal/serve/`

- `session_fifo.py` (**copied verbatim from Basalt v0.9.0, MIT**): sticky single-slot queue (`SessionFifo`). The slot stays
  with the session whose agent task is still active (idle 60 s, tool-hold
  600 s); other sessions wait instead of interrupting.
  Wired in `server.py` (`self.fifo = SessionFifo(...)`), reads the session id
  from `x-session-affinity` / `x-session-id` / `x-llm-flow-id` /
  `x-claude-code-session-id`.
- `server.py`: `POST /v1/session-activity {session, active}` endpoint; Pi's
  `extras/pi/session-activity.ts` extension reports task start/heartbeat/end.
  While active it also sends `TOUCH` to the engine (idle-clock keepalive).
- `responses.py`: optional `STRATA_DEBUG_REASONING=1` stderr debug line.
- `frontend.py`: non-string tool-call parameters are streamed in the order the
  model wrote them (the previous hold-until-call-end path reordered JSON keys,
  so the client sent back different bytes and byte-stream respell failed).
- `server.py`: `VISION_RESERVE 1536 1536` before the CPU vision encoder starts;
  `reasoning_loop_recovery="recover"` merged from upstream `461599a9c`.
- Kept: PolyStrata web monitor (`/` 6 panels) and its own serve; Turbo's
  standalone `serve.py` is not used.

## Not in this repository
- Model weights (Qwen4-35B-A3B GSQ-RCO IQ3_XXS GGUF, mmproj, PLE ngram table,
  draft vocab) — download separately.
- API keys (`runtime/fixed-key.txt`), runtime caches (`conv-cache/`), session
  logs. `examples/strata_turbo.example.json` has placeholder paths and
  `CHANGE_ME` for `api_key`.

## Rebuild the engine from scratch
```bash
# Linux, CUDA 13.1, gcc, ninja
cd engine && cmake -G Ninja -B ../build -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CUDA_ARCHITECTURES=120-real -DSTRATA_BUILD_POLY=ON \
  -DSTRATA_ENABLE_CUDA=ON -DSTRATA_BUILD_TESTS=OFF
ninja -C ../build strata-poly
```
