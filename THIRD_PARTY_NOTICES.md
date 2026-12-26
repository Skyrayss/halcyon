# Third-party notices

Halcyon is a fork. This file lists every third-party component in this
repository, where it comes from, its license, and whether Halcyon changed it.

The repository uses **two licenses**:

- [`LICENSE-APACHE`](LICENSE-APACHE) — Apache License 2.0 (full text) for the
  Qwen4-8G-Turbo patch and the changes it contributes inside `engine/`.
- [`LICENSE`](LICENSE) — MIT for PolyStrata base code, the Basalt v0.9.0 files,
  and Halcyon's own patches and documentation.

## Components copied or adapted into this repository

| Component | Source | Commit / date | License | Copyright | Where | Modified by Halcyon |
|---|---|---|---|---|---|---|
| PolyStrata | https://github.com/simplexai-labs/PolyStrata | `5d1dc8a09` (engine), `e61f1179f` (terminal) | MIT | Niko1221 and the Strata contributors; VecSzn and the PolyStrata contributors | `engine/`, `terminal/`, `tools/`, `docs/`, rest of the repo | Yes — see [`PATCHES.md`](PATCHES.md) |
| Qwen4-8G-Turbo `qwen4-sm89.patch` | https://github.com/appergb/Qwen4-8G-Turbo (now appergb/MoE-Turbo) | commit `69dbeec` (2026-12-22), sha256 `d60418a9…` | Apache-2.0 (full text: [`LICENSE-APACHE`](LICENSE-APACHE), copy at `third_party/turbo-qwen4-8g/LICENSE-APACHE`) | Copyright 2026 Qwen4-8G-Turbo Contributors | `third_party/turbo-qwen4-8g/qwen4-sm89.patch`, applied inside `engine/` | Yes — applied, then further changed by Halcyon (see `PATCHES.md`); per Apache-2.0 §4(b) this file and `PATCHES.md` state the changes |
| Basalt v0.9.0 `prefix_anchor.hpp` | Basalt v0.9.0 source tree | v0.9.0 | MIT (`third_party/basalt/LICENSE`) | Copyright (c) 2026 Jesús Gulfo | `engine/src/poly/prefix_anchor.hpp` | Provenance header added; code verbatim |
| Basalt v0.9.0 `idle_expiry.hpp` | same | v0.9.0 | MIT | Jesús Gulfo | `engine/src/poly/idle_expiry.hpp` | Provenance header added; code verbatim |
| Basalt v0.9.0 `conv_cache.hpp` | same | v0.9.0 | MIT | Jesús Gulfo | `engine/src/poly/conv_cache.hpp` | Provenance header added; not compiled in |
| Basalt v0.9.0 `session_fifo.py` | same | v0.9.0 | MIT | Jesús Gulfo | `terminal/serve/session_fifo.py` | Verbatim |
| PolyStrata upstream cherry-picks | https://github.com/simplexai-labs/PolyStrata | `541b52b54`, `461599a9c` | MIT | PolyStrata contributors | `engine/src/poly/pinned_upload.hpp` etc., `terminal/serve/` | No (cherry-picked) |
| PolyStrata DFlash2 tuned drafter | https://huggingface.co/incoai/Qwen3.8-Flash-Next-DFlash2 rev `a22a1744e85c17364dcc54a6a420af7135d4c7f6` | — | Apache-2.0 | Copyright Inco AI | `terminal/data/dflash2-tuned/` (own `LICENSE` + `NOTICE.md`) | Yes — modified by PolyStrata (see its `NOTICE.md`); Halcyon copies it unchanged |

## Vendored third-party code under `engine/third_party/` and elsewhere

These are PolyStrata's vendored copies; each keeps its own LICENSE file in place.

| Component | Path | License |
|---|---|---|
| llama.cpp / ggml | `engine/third_party/strata-llama/` | MIT (`LICENSE`; also `licenses/LICENSE-jsonhpp` for nlohmann/json, `vendor/hash/*/LICENSE` for xxhash, sha256, rotate-bits) |
| ggml | `engine/third_party/strata-ggml/` | MIT |
| ggml | `engine/third_party/ggml/` | MIT |
| gguf-py | `engine/third_party/strata-gguf-py/` | MIT |
| xgrammar | `engine/third_party/xgrammar/` | Apache-2.0 (`LICENSE`, `NOTICE`); dlpack: Apache-2.0 |
| zstd (decoder) | `engine/third_party/zstd-dec/` | BSD (`LICENSE`) |
| stb | `engine/third_party/stb/` | MIT / Public Domain (`LICENSE`) |
| sfnx | `engine/third_party/sfnx/` | MIT (`LICENSE`) |
| SYCLomatic dpct headers | `engine/sycl/include/dpct/` | Apache-2.0 WITH LLVM-exception (`LICENSE.TXT`) |
| gufo (reference, gfx11) | `engine/third_party/gufo/` | MIT (`NOTICE.md`) |
| libstrix (reference, gfx1151) | `engine/third_party/libstrix/` | MIT (`NOTICE.md`) |
| libatomic / libz packaging notices | `tools/packaging/notices/` | GPL-with-exception / zlib (see files) |
| model images license | `docs/media/models/` | MIT (LobeHub) |

## Documentation / examples / media in this repository

| Item | Source | License |
|---|---|---|
| `README.<lang>.md` (de, es, fr, hu, ja, ko, pt-BR, tr, zh-CN), `docs/` | PolyStrata upstream (unmodified) | MIT (same as PolyStrata) |
| `examples/prompts/fuyu.md` | Written by the Halcyon author | MIT (same as `LICENSE`) |
| `extras/pi/session-activity.ts` | Written by the Halcyon author | MIT (same as `LICENSE`) |
| Screenshots in `docs/media/` | Taken by the Halcyon author on the test machine | MIT (same as `LICENSE`) |

## Not in this repository

- Model weights (Qwen4-35B-A3B, GSQ-RCO quantization, PLE/engram table, mmproj,
  draft vocab) are **not** redistributed here. Download them from their authors
  and follow their own licenses.
- API keys, runtime caches, session logs are not in this repository.

## Rebuilding the license picture

`git ls-files | grep -iE '(^|/)(LICENSE|COPYING|NOTICE|UNLICENSE)'` lists every
license file present in the tree; each one governs the directory it sits in.
