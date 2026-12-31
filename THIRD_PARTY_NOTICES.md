# Third-party notices

Halcyon is a fork. This file lists every third-party component in this
repository, where it comes from, its license, and whether Halcyon changed it.

The repository uses **two licenses**:

- [`LICENSE`](LICENSE) — MIT for PolyStrata base code, the Basalt v0.9.0 files,
  and Halcyon's own patches and documentation.
- [`LICENSE-APACHE`](LICENSE-APACHE) — Apache License 2.0 (full text) for the
  MoE-Turbo component kept in `engine/` and the GDN/QSA kernels credited to
  Infernix / NInfer and Basalt.

## Components copied or adapted into this repository

| Component | Source | Commit / date | License | Copyright | Where | Modified by Halcyon |
|---|---|---|---|---|---|---|
| PolyStrata | https://github.com/simplexai-labs/PolyStrata | `bdecedb61` (engine and terminal, 2026-12-30, Bundle 8A) | MIT | Niko1221 and the Strata contributors; VecSzn and the PolyStrata contributors | `engine/`, `terminal/`, `tools/`, `docs/`, rest of the repo | Yes — see [`PATCHES.md`](PATCHES.md) |
| MoE-Turbo v1.2.0 (formerly Qwen4-8G-Turbo) | https://github.com/appergb/MoE-Turbo | commit `69dbeec` (2026-12-22, file `native/qwen4-sm89.patch`); tag `v1.2.0-turbo` (commit `18dcad5ab`, 2026-12-26) | Apache-2.0 (full text: [`LICENSE-APACHE`](LICENSE-APACHE)) | Copyright 2026 Qwen4-8G-Turbo Contributors | `engine/src/ngram/ple_reader.cpp` (S3-FIFO PLE row cache + `SPLE0001` persistence) | Yes — kept and adapted to the newer PolyStrata file layout; per Apache-2.0 §4(b) this file and `PATCHES.md` state the changes |
| Basalt v0.9.0 `prefix_anchor.hpp` | Basalt v0.9.0 source tree | v0.9.0 | MIT (`third_party/basalt/LICENSE`) | Copyright (c) 2026 Jesús Gulfo | `engine/src/poly/prefix_anchor.hpp` | Provenance header added; code verbatim |
| Basalt v0.9.0 `idle_expiry.hpp` | same | v0.9.0 | MIT | Jesús Gulfo | `engine/src/poly/idle_expiry.hpp` | Provenance header added; code verbatim |
| Basalt v0.9.0 `conv_cache.hpp` | same | v0.9.0 | MIT | Jesús Gulfo | `engine/src/poly/conv_cache.hpp` | Provenance header added; reference only, not compiled |
| Basalt v0.9.0 `session_fifo.py` | same | v0.9.0 | MIT | Jesús Gulfo | `terminal/serve/session_fifo.py` | Extended by Halcyon (arrival-order tickets, `cancel()`, immediate hand-over on task settle) |
| Infernix / NInfer and Basalt (GDN/QSA kernels, Apache-2.0) | https://github.com/infernix (NInfer); https://github.com/jesdga95/basalt | as shipped in PolyStrata `bdecedb61` | Apache-2.0 | Ian Ranson, Neroued, and contributors; Jesús Gulfo | `engine/src/poly/qwen4_gdn_prompt.cu`, `qwen4_qsa_select.cu`, `qwen4_qsa_tc.cu` (credit header inside each file) | Already part of PolyStrata upstream; Halcyon does not modify the credit lines |
| Three.js r128 (inlined in an example output) | https://github.com/mrdoob/three.js | r128 | MIT (license header kept in the file) | Copyright 2010-2021 Three.js Authors | `examples/rainy-store-bench/ud-q2kxl-run1-threejs.html` | No — inlined verbatim by the model |
| Three.js r147 (inlined in an example output) | https://github.com/mrdoob/three.js | r147 | MIT (license header kept in the file) | Copyright 2010-2022 Three.js Authors | `examples/rainy-store-bench/gsq-iq3xxs-run2-threejs.html` | No — inlined verbatim by the model |
| llama.cpp mtmd-image resize (ported) / Pillow Resample.c | https://github.com/ggml-org/llama.cpp | as shipped in PolyStrata `bdecedb61` | MIT / HPND | Copyright (c) 2023-2026 The ggml authors; Pillow contributors | `engine/src/poly/image_prep.cpp` | Ported by Halcyon from llama.cpp's `tools/mtmd/mtmd-image.cpp`; credit in the file header |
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
| experimental speed-projection vector | `terminal/data/experimental-speed-projection/` (upstream, unmodified) | Qwen Community License 1.0 (see its `README.md`) |

## Documentation / examples / media in this repository

| Item | Source | License |
|---|---|---|
| `README.<lang>.md` (de, es, fr, hu, ja, ko, pt-BR, tr, zh-CN), `docs/` | PolyStrata upstream (unmodified) | MIT (same as PolyStrata) |
| `examples/prompts/fuyu.md`, `examples/rainy-store-bench/` (prompt, four HTML outputs, score sheet), `examples/outputs/醒世恆言_472k_总结.md` | Written by the Halcyon author (the HTML outputs were generated by the model during the test; two of them inline Three.js, MIT — see the component table) | MIT (same as `LICENSE`) |
| `extras/pi/session-activity.ts` | Written by the Halcyon author | MIT (same as `LICENSE`) |
| Screenshots in `docs/media/` | Taken by the Halcyon author on the test machine | MIT (same as `LICENSE`) |

## Not in this repository

- Model weights (Qwen4-35B-A3B, GSQ-RCO / UD quantizations, PLE/engram table, mmproj,
  draft vocab) are **not** redistributed here. Download them from their authors
  and follow their own licenses.
- API keys, runtime caches, session logs are not in this repository.
