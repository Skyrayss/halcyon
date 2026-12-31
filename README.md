# Halcyon

在 8 GiB 显存、16 GiB 内存的笔记本上，让 Qwen4-35B-A3B 连续跑几小时的编码 agent 任务——不丢缓存、不重读、不卡顿。

Halcyon 是 [PolyStrata](https://github.com/simplexai-labs/PolyStrata) 的 fork（基座 `bdecedb61`）。上游已经能让 35B MoE 在这张卡上跑起来；Halcyon 补的是"长时间运行"这一段：几十轮对话、上下文涨到几十万 token 时，前缀复用保持 99% 以上，专家缓存不被 KV 挤死，解码维持 100 tok/s 以上。

为此做了五件事：

- **专家三档流动** —— 显存 / 内存 / 固态之间按热度搬运：VMM 分段 slab、优先淘汰已有 RAM 副本的专家、按层归一化热度、最近使用优先晋升。
- **长任务不重读** —— 沿用 Basalt v0.9.0 的字节流 respell（MIT），配合检查点重排与部分 respell，解决 agent 回传 thinking 后 token 边界变化造成的前缀失配。
- **单槽会话排队** —— 正在工作的会话持续占槽，其他会话排队；任务一结束立刻让位，两个会话不再互相顶掉 KV。
- **引擎内视觉** —— 视觉塔编进引擎，不再另起 sidecar 进程（省下一个约 290 MiB 的 CUDA context），按图片 token 数借用显存，编码完立即归还。
- **弹性 KV 回收** —— 请求结束、切换会话、看图时，把不再需要的 KV 解映射，显存还给专家缓存。

权重不在仓库内。英文文档见 [HALCYON.md](HALCYON.md)，逐文件改动见 [PATCHES.md](PATCHES.md)，来源与许可见 [NOTICE](NOTICE)、[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

---

## 实测

测试机：RTX 5060 Laptop 8 GiB（sm_120）、Core Ultra 7 251HX（18 核）、16 GiB 内存（可用 15.0 GiB）、Kubuntu 26.04.1、CUDA 13.1、gcc 15.2。功率墙 95 W（默认档）；115 W 下无可见差别。

512K 上下文；72K 提示词下 decode 约 120 tok/s，冷读 72K 约 3,500 tok/s；整本 47 万 token 的书 prefill 约 151 秒。

### 量化对比：雨夜便利店街角（2026-12-31）

同一台机器、同一份提示词、同一配置（只有模型路径不同），每个模型各跑两轮完整 Agent 任务（Pi，`--thinking xhigh`，默认 4 工具 read/bash/edit/write）。提示词与四个单文件 HTML 作品在 [`examples/rainy-store-bench/`](examples/rainy-store-bench/)，完整评分表见 [`评分.md`](examples/rainy-store-bench/评分.md)。

| 模型 | 两轮 decode 中位 | 提示词覆盖 | 质量评分 /5 | 作品 |
|---|---:|---:|---:|---|
| **UD-Q2_K_XL** | 107–111 tok/s | **47–50 / 50** | **4.35–4.55** | Three.js r128 684 KB / 原生 WebGL2 73 KB |
| GSQ-RCO IQ3_XXS | **119–121 tok/s** | 45–48 / 50 | 3.60–4.10 | 手写 Canvas2D 53 KB / Three.js r147 661 KB |

- **速度**：GSQ 快 8–10%，显存多装 700–1100 个专家（专家体积 11.7 GiB vs 12.78 GiB），读盘少 2–4 倍。
- **质量**：UD 更好（均值 4.45 vs 3.85），第 1 轮 50/50 全中。
- **已知缺陷**：GSQ 第 2 轮拖拽旋转方向反了。
- 四轮缓存复用 99.4–99.8%，单轮 23–46 分钟，输出 13.8–23 万 token。

| | |
|---|---|
| <img src="docs/media/rainy-bench-ud-run1.png" width="420" alt="UD-Q2_K_XL 第 1 轮"><br>**UD-Q2_K_XL · 第 1 轮**（Three.js r128，684 KB，4.55 分 / 50 项全中） | <img src="docs/media/rainy-bench-ud-run2.png" width="420" alt="UD-Q2_K_XL 第 2 轮"><br>**UD-Q2_K_XL · 第 2 轮**（原生 WebGL2，73 KB，4.35 分） |
| <img src="docs/media/rainy-bench-gsq-run1.png" width="420" alt="GSQ-RCO 第 1 轮"><br>**GSQ-RCO IQ3_XXS · 第 1 轮**（手写 Canvas2D，53 KB，3.60 分） | <img src="docs/media/rainy-bench-gsq-run2.png" width="420" alt="GSQ-RCO 第 2 轮"><br>**GSQ-RCO IQ3_XXS · 第 2 轮**（Three.js r147，661 KB，4.10 分；拖拽方向反了） |

### 72K+4K 常规测速（UD-Q2_K_XL）

官方采样（temp 1.0 / top_p 0.95 / top_k 20 / seed 42），72,166 token 提示词 + 4,096 token 输出，单份不重复语料。中位 **prefill 3,552 tok/s / decode 120.2 tok/s**（nolock，n=6；带 `--lock-experts` 时 3,125 / 121.0）。

### 472K 全本冷 prefill（《醒世恆言》472,729 tokens，UD）

整本 40 卷公版小说一次放进提示词做总结：**prefill 151.4 s（3,123 tok/s），decode 11,339 token（95.9 tok/s）**，全程 4 分 31 秒，输出完整 40 卷目次与 40 处情节细节，见 [`examples/outputs/醒世恆言_472k_总结.md`](examples/outputs/醒世恆言_472k_总结.md)。带 `--lock-experts` 时同条件为 190.0 s / 2,492 tok/s。

### 标准基准（PolyStrata `strata bench run`，standard-v1，UD）

关闭全部前缀/会话缓存，其余同生产配置；每轮重启引擎（22 个请求：1 warmup + 3×short/4k/16k + 12 sanity）。

| 组合 | prompt-16k prefill / decode | prompt-4k prefill / decode | sanity |
|---|---:|---:|---:|
| **UD-Q2_K_XL，nolock**（3 轮）| **3,723** / 119.0 | 2,837 / 112.0 | 10, 9, 9 /12 |
| UD-Q2_K_XL，lock（3 轮）| 3,858 / 117.8 | 2,692 / 117.9 | 9, 11, 9 /12 |
| GSQ-RCO IQ3_XXS（2 轮）| 3,768 / 123.9 | 3,112 / 124.8 | 9, 8 /12 |

95 W 与 115 W（野兽模式）对比无可见差异；原始数据在 [`docs/bench-results/2026-12-31-rtx5060-halcyon-ud-standard/`](docs/bench-results/2026-12-31-rtx5060-halcyon-ud-standard/README.md) 及 `...-gsq-95w-standard/`、`...-gsq-115w-standard/`。sanity 失败项都是模型把 JSON 包在 ```json 围栏里，内容对、格式不合协议。nolock 的收益在长上下文 prefill（72K 3,552 vs 3,102；472K 3,123 vs 2,492），4k/16k 两者持平。

### 看图

引擎内视觉塔（mmproj Q8_0，约 585 MiB 权重 pinned 在主机内存）。单张图编码 **122–191 ms**，缓存命中 2 ms；未命中时另付视觉塔挂载（约 0.6 s）和从专家缓存腾出 820 MiB 显存（0.2–0.8 s）。

---

## 做了什么

### 1. 专家三档：显存 / 内存 / 固态

- 约 3,700–4,500 个专家常驻显存（4.6–4.8 GiB），其余留在内存（页缓存 + 7.4–7.9 GiB 映射，不 pin），按需从文件读
- 显存里的专家在长任务中被逐步挤出（让位给 KV 和新专家）：先落内存，内存不足再退回固态，用到时再读回
- 部分镜像（`STRATA_POLY_MIRROR_MAX_GIB`）：内存不够全 pin 时按热度只 pin 最热的一段，其余从映射文件流式读
- `release_cold_pinned()`：内存吃紧时按 LRU + 热度释放最冷的 pinned 专家，并清 `lock_asked_` 让它们日后能回流
- 释放顺序：先放 host buffers / 页缓存（`--conversation-cache-min-free-mib` 决定的 soft floor），再放冷专家（`STRATA_POLY_LOCK_HEADROOM_MIB`）
- 专家缓存 slab 用 VMM 分段（unmap 保留地址，grow 重新映射，不走 cudaMalloc/cudaFree）
- 淘汰打分按层归一化（`recent_ / layer mean`），晋升偏好最近用过的（`recent_*64 + cumulative`）
- 专家上传显存：16 MiB pinned 双缓冲 + `cudaMemcpyAsync` 重叠

### 2. 长任务不重读

- **respell（字节流匹配）**：agent 把 thinking 文本回传后重新 tokenize，token 边界一变就被判成失配。从 Basalt v0.9.0 原样搬来 `meet_held` / `splice_held` / `respell_cap` / `respell_refusal` / `respell_before_media`，按字节流把 held ids 拼回 prompt，前缀复用从"每轮重读 70–90K"变成 99% 以上
- **流式参数顺序**：`frontend.py` 按模型写出的顺序即时发出非字符串工具参数（JSON 成员顺序重排会破坏字节流匹配）
- **decode checkpoint**：每 2048 token 落一个（`--prompt-cache-every 2048`），按位置分布（最后一个 + anchor + 最新窗口内等分）
- **部分 respell**：`meet_held` 整体失配时，按字节找最后一个双侧 token 边界对齐点；图片（负 id 占位 run）也能跨过
- `drop_for_current()` 保护 prompt / root checkpoint，只淘汰 decode checkpoint
- 新会话顶掉旧会话时 park 到磁盘或内存；磁盘 tier 16 GiB，按天清理旧快照
- idle park 默认关闭（`--conversation-idle-seconds 0`）

### 3. 单槽会话排队

- `--total-slots 1`：单槽，不与别人抢显存
- `session_fifo.py`：正在干活的会话（agent 存活 / 工具在跑）继续占槽，其他会话排队；任务结束立即让位
- 请求用 `x-session-affinity`（或 `x-client-request-id` 等）标识会话；Pi 扩展 `extras/pi/session-activity.ts` 上报活动状态

### 4. 采样与精度

- KV 用 nvfp4；checkpoint 用 bf16（省一半内存，恢复时状态舍入 <0.4%）
- 采样沿用官方默认：`temperature=1.0 top_p=0.95 top_k=20`
- 内置 MTP（模型自带 MTP 头）+ `--draft-head-q4` + `--draft-vocab-file`
- `STRATA_POLY_STOCHASTIC_MTP=1`：Leviathan 精确拒绝采样，随机采样下无偏
- 512K 上下文（`--max-context 524288`）

### 5. 其它

- PLE 表 `--ple-direct` 从 GGUF 按需读（不常驻内存），S3-FIFO 行缓存 2M 行，可持久化到 `runtime/ple-cache-q8.bin`
- PolyStrata 原生 6 面板网页监控（`http://127.0.0.1:8081/`）
- `script_filter: auto`、`--shared-prefix-mib 256`

---

## 模型文件（不在本仓库）

两套权重可选，按目录名放：

- **GSQ-RCO IQ3_XXS**：主权重约 14.5 GiB + PLE/engram 表 Q8_0 约 20.3 GiB
- **UD-Q2_K_XL**：主权重约 15.1 GiB + 同一张 PLE/engram 表 Q8_0 约 20.3 GiB

上游 GSQ-RCO 仓只发布 `...-00001-of-00002.gguf` 一个分片；PLE 表（`Qwen4-35B-A3B-engram-Q8_0.gguf`）单独发布，我们把它改名为 `...-00002-of-00002.gguf`，让 `--model` 看起来像两分片模型。

另需：`mmproj-Qwen4-35B-A3B-Q8_0.gguf`（视觉，可选）、`draft_vocab.bin`（MTP 词表，可选）、tokenizer 目录、`expert-profile.txt`（专家热表，`terminal/data/profiles/qwen4exp-40x256.prof` 是参考样例）。

## 编译

```bash
cd engine
cmake -G Ninja -B ../build -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CUDA_ARCHITECTURES=120-real -DSTRATA_BUILD_POLY=ON \
  -DSTRATA_ENABLE_CUDA=ON -DSTRATA_BUILD_TESTS=OFF
ninja -C ../build strata-poly
```

## 运行

改两处：模型目录（`config/models_dir.txt` 一行）和 API key（模板里的 `CHANGE_ME`）：

```bash
echo /path/to/PolyStrata-data > config/models_dir.txt
./render-config.py          # 把 @HOME@ / @MODELS@ 换成实际路径，写出 config/strata-halcyon.json
./start-halcyon.sh          # 默认 8081 端口（HALCYON_PORT 可改），上下文读 config/context.txt
```

两个模型档：`config/strata-halcyon.json.tpl`（GSQ）与 `config/strata-ud-q2_k_xl.json.tpl`（UD）。`start-halcyon.sh` 每次启动都会渲染模板；`HALCYON_CFG=config/strata-ud-q2_k_xl.json` 切换档位；`HALCYON_MODELS=/path/to/models` 覆盖模型目录；`TOKENIZER=` 覆盖分词器。

也可以手填配置，在 `terminal/` 下直接起：

```bash
python3 -u -m serve.server --engine strata --config /path/to/config.json \
  --host 127.0.0.1 --port 8081 --tokenizer /path/to/tokenizer
```

服务提供 OpenAI Responses API（`/v1/responses`），网页监控在 `http://127.0.0.1:8081/`。

## 目录基座

- `engine/`：PolyStrata `bdecedb61` + 我们的补丁
- `terminal/`（serve / 监控 / CLI）：PolyStrata `bdecedb61` + 我们的补丁
- 其余目录跟随 `bdecedb61`；上游 README 保留在 [README.polystrata.md](README.polystrata.md)

## 已知限制

- 只在 RTX 5060 Laptop 8 GiB（sm_120）+ 16 GiB 内存 + Kubuntu 26.04 + CUDA 13.1 上实测过；其它显卡按自己的 arch 重编
- 从 Basalt v0.9.0 搬来的 `prefix_anchor.hpp` / `idle_expiry.hpp` 是纯 CPU 头文件，与显卡架构无关；`session_fifo.py` 是纯 Python
- 单槽（`total_slots 1`），面向单用户单任务；多人并发用多槽配置（未调过）
- 内存需 16 GiB 级：冷专家放在内存/页缓存里，不 pin；去掉 `--lock-experts` 后 72K 冷 prefill 快 12–15%
- 只针对 Qwen4-35B-A3B 的两套权重调过参；其它模型/量化用 PolyStrata 原版配置
- 权重不含；引擎需自行编译（见 HALCYON.md「Build」）
- 新会话顶掉旧对话时，旧对话 park 到磁盘（1–3 秒）；切回来从磁盘恢复

## FAQ

| 现象 | 原因 / 处理 |
|---|---|
| 找不到 `...-00002-of-00002.gguf` | 上游只有 00001；PLE 表是 `Qwen4-35B-A3B-engram-Q8_0.gguf`，改名为 00002 |
| `/v1/...` 返回 401 | 配置里的 `api_key` 仍是 `CHANGE_ME`，改掉或请求带 `Authorization: Bearer <key>` |
| 启动报 `unknown argument` | 用本仓库编译的 `strata-poly` |
| 加载失败 `RAM ran out loading` | 内存不够：减少并发、关掉占内存的程序；确认没开 `--lock-experts` |
| 显存不够 | 降 `--max-context` 或 `--vram-reserve-mib`；保持 `--kv nvfp4` |
| 速度偏慢 | 官方采样（temp=1.0）下 MTP 接受率随内容波动（约 70–80%），decode 110–130 t/s 属正常；greedy 更快 |
| 长任务中切到别的会话 | 单槽会把旧对话 park 到磁盘，切回来恢复（1–3 秒）；`session_fifo.py` 让同一会话保持占槽 |
| 想关掉会话排队 | 环境变量 `STRATA_SESSION_IDLE_S` / `STRATA_SESSION_TOOL_HOLD_S` 调小或设 0 |

## 许可与致谢

本仓库为**混合许可**：

- **MIT**（[LICENSE](LICENSE)）：PolyStrata 基础代码（© 2026 Niko1221 / Strata contributors、© 2026 VecSzn / PolyStrata contributors）、Basalt v0.9.0 的 `prefix_anchor.hpp` / `idle_expiry.hpp` / `session_fifo.py`（© 2026 Jesús Gulfo，见 `third_party/basalt/LICENSE`）、Halcyon 自己的补丁与文档（© 2026 skyrayss and the Halcyon contributors）。
- **Apache License 2.0**（全文见 [LICENSE-APACHE](LICENSE-APACHE)）：
  - MoE-Turbo v1.2.0（[appergb/MoE-Turbo](https://github.com/appergb/MoE-Turbo)，原 Qwen4-8G-Turbo，© 2026 Qwen4-8G-Turbo Contributors）保留在 `engine/src/ngram/ple_reader.cpp` 的 PLE 行缓存（S3-FIFO 与持久化）；
  - `engine/src/poly/qwen4_gdn_prompt.cu` / `qwen4_qsa_select.cu` / `qwen4_qsa_tc.cu` 内的注记说明部分代码改编自 Infernix / NInfer（Ian Ranson, Neroued, and contributors）与 Basalt，随 PolyStrata 上游提供。
- 模型权重不在本仓库内，按各自作者的许可分发。

两份许可全文均在仓库内：[LICENSE](LICENSE)（MIT）、[LICENSE-APACHE](LICENSE-APACHE)（Apache-2.0）；逐项来源与修改说明见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) 与 [NOTICE](NOTICE)。
