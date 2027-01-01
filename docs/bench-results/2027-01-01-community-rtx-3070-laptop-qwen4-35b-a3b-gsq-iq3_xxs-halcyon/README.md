# Qwen4-35B-A3B GSQ-RCO IQ3_XXS on an RTX 3070 Laptop 8 GB

The author's `examples/halcyon.example.json` could not be run unchanged on this machine: the full set of
options exhausts the 16 GiB of RAM. Four variants were measured on 2027-01-01, and the one with the mirror
and expert lock removed and `STRATA_PLE_CACHE_ROWS` reduced to 262144 reached 122.2 tokens/s. One machine,
one prompt, one run per variant; these are measurements, not estimates.

- GPU: NVIDIA GeForce RTX 3070 Laptop GPU, 8 GiB, driver 610.86
- CPU: Intel Core i9-11900H; RAM 15.8 GiB; Windows 10 Home 10.0.19045
- Engine: `strata-poly` 0.1.66, built on this machine (`BUILD.json`: arch 86, CUDA 13.0, vision cpu)
- Model: `Qwen4-35B-A3B-GSQ-RCO-IQ3_XXS-00001-of-00002.gguf` 15,537,914,144 B and
  `-00002-of-00002.gguf` 21,760,487,616 B; IQ3_XXS; SHA-256 not measured
- Context 524288 tokens, one slot; MTP drafting on, `data/draft_vocab.bin`
- Sampling: temperature 0, `top_k` 20, non-streaming

## Method

One request per measurement, `POST /v1/chat/completions`, loopback, body in [request.json](request.json):
a 43-token prompt asking for the numbers 1 to 400, `max_tokens` 600. Prompt and decode speeds are the
engine's own `strata serve:` line. The first request after the model loaded is the cold figure; a repeated
request in the same process reuses the prompt prefix and is the warm figure. Every `strata serve:` line of
every variant is in [engine-log-excerpt.txt](engine-log-excerpt.txt).

## Variants

Deltas against each other, exactly as measured; the full option set of the adopted variant is in
[config-adopted.json](config-adopted.json), the option-by-option deltas in [config-deltas.txt](config-deltas.txt).

| Variant | Change from the previous one | Decode, cold | Decode, warm | `host RAM pressure` lines |
| --- | --- | ---: | ---: | ---: |
| author | `examples/halcyon.example.json` with local paths, no `--trace-events` | 33.2 | not run | 16 |
| v1 | dropped `--lock-experts`, `STRATA_POLY_MIRROR`, `STRATA_POLY_MIRROR_MAX_GIB` | 43.0 | not run | 5 |
| **v2** | `STRATA_PLE_CACHE_ROWS` 2097152 → 262144 | **78.4 / 82.5** | **122.2** | **0** |
| v3 | `--threads` and `STRATA_PLE_THREADS` 16 → 8 | 72.0 | not run | 0 |
| v4 | `--threads` 12, `STRATA_PLE_THREADS` 12, `STRATA_PLE_CACHE_ROWS` 524288 | 74.8 | 123.6 | 0 |
| v2 promoted to the daily config | same options, port 8080, re-measured after restart | 82.6 | 114.9 | 0 (this process) |

Raw lines for the adopted configuration, from a process started after the promotion:

```
strata serve: prompt 43 tokens = 0 reused + 43 read in 2126 ms (20.2 tok/s), 600 generated in 7266 ms (82.6 tok/s), drafts accepted 464 of 553
strata serve: prompt 43 tokens = 42 reused + 1 read in 42 ms (24.1 tok/s), 600 generated in 5220 ms (114.9 tok/s), drafts accepted 440 of 555
```

The engine reported `expert cache 89.6% hit` on the cold request and `93.1% hit` on the warm one; its start-up
line states that it keeps 5 GiB of RAM free for the system and other programs, and 5.9 GiB was free while it ran.

## Deviations from the author's example, and why

- `--mirror` and `STRATA_POLY_MIRROR`/`STRATA_POLY_MIRROR_MAX_GIB` removed. With the mirror at 5.0 GiB the
  machine had 373 MiB available at its lowest and the run fell to 33.2 tokens/s with 16 RAM-pressure lines.
- `--lock-experts` removed, for the same reason.
- `STRATA_PLE_CACHE_ROWS` 2097152 → 262144. This is the single change that took 43.0 to 78.4/122.2 and
  removed every RAM-pressure line.
- `--threads` left at the author's 16. 8 measured lower (72.0) and 12 with a larger PLE cache measured
  74.8/123.6, i.e. within noise of 16 on this CPU.
- `--trace-events` removed (no tracing on the production config), `api_key` not set, port 8080.
- Vision kept on the CPU with the BF16 projector (902,822,048 B): the repository's Q8_0 projector is not
  present locally and `BUILD.json` reports `vision cpu`. Vision was not exercised.

## Limits of these numbers

- One prompt of 43 tokens, one run per variant. There is no long-prompt, 4K or 16K case, no concurrency and
  no repeated-sample spread, so a proper `strata bench run` would supersede this table.
- All 600-token requests reached the cap while still thinking, so these are thinking-token rates, not answer
  rates, and the requests are reported by the engine as `length`.
- Outputs under 100 tokens charge the fixed start-up cost to decode and are not comparable: the same variant
  measured 18.2, 39.8 and 50.4 tokens/s on 78-, 52- and 87-token outputs.
- The warm figures depend on how much of the prompt prefix is still cached; they are not cold-model numbers.
- Model SHA-256 and the storage read speed were not measured.
