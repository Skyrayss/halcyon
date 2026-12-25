# Halcyon

**8G 显存 + 16G 内存，跑 Qwen4-35B-A3B（GSQ-RCO IQ3_XXS 主权重 + Q8_0 PLE 表）的本地推理引擎**

> Halcyon 是基于 [PolyStrata](https://github.com/simplexai-labs/PolyStrata) 的修改版（fork），
> 合入了 [appergb/Qwen4-8G-Turbo](https://github.com/appergb/Qwen4-8G-Turbo) 的性能补丁
> （Apache-2.0，`qwen4-sm89.patch`），并加上我们针对 **8G 显存 + 长任务** 做的一批补丁：
> 专家缓存在显存与内存之间来回流动、长任务对话缓存不重读、单槽会话排队不被打断。
>
> 英文说明见 [HALCYON.md](HALCYON.md)；逐文件改动见 [PATCHES.md](PATCHES.md)；
> 版权与来源见 [NOTICE](NOTICE)。**模型权重不在本仓库内。**

## 硬件与环境（实测机器）

| 项 | 实测环境 |
|---|---|
| 显卡 | NVIDIA RTX 5060 Laptop **8 GiB 显存**，sm_120（Blackwell）|
| 内存 | **16 GB 物理**（实测 **15.0 GiB 可用**，15,409 MiB；固件/核显保留 ~1 GiB）；zram 8 GiB |
| CPU | Intel Core Ultra 7 251HX（18 核：6 P + 12 E）|
| 系统 | Linux x86_64（**Kubuntu 26.04.1 LTS**，Ubuntu 26.04.1 + KDE Plasma）|
| 驱动 | 620.73.04（支持 CUDA 13.x）|
| CUDA | 13.1（`nvcc`），编译时 `-DCMAKE_CUDA_ARCHITECTURES=120-real` |
| 编译 | gcc 15.2、CMake、Ninja |
| 磁盘 | 模型 ~35 GiB（权重在盘按需读；含 PLE 表 Q8_0 ~20.3 GiB）+ 会话盘缓存 ≤16 GiB（可配）|
| Python | 3.14，标准库 + `jinja2`（chat 模板）；见 `terminal/requirements.txt` |
| 模型 | Qwen4-35B-A3B → 主权重 **GSQ-RCO IQ3_XXS**（3.25 bit，~14.5 GiB）+ **PLE/engram 表 Q8_0**（~20.3 GiB，不常驻内存）；合计 ~35 GiB |

二进制：Release 附件 `strata-poly-linux-x64-cu131-sm120`（sha256 `95f9469b…`）**可直接用于 RTX 50 系（sm_120，CUDA 13.1 运行库）**；其它显卡请按自己 arch 重编（`-DCMAKE_CUDA_ARCHITECTURES=<你的 sm>`）。

> 换显卡必须按你的 arch 重新编译。
> 内存不够时去掉 `--lock-experts`（冷专家会从 SSD 读，速度变慢）；
> 降低 `STRATA_POLY_MIRROR_SPARE_GIB` **省不了内存**（空槽不占内存页），只会少掉专家落脚的地方。

## 实测数据（RTX 5060 Laptop 8G + Intel Core Ultra 7 251HX + 16G 内存（15.0 GiB 可用）+ Kubuntu 26.04）

| 项 | 数值 |
|---|---|
| 模型 / 量化 | Qwen4-35B-A3B：主权重 GSQ-RCO **IQ3_XXS**（3.25 bit，~14.5 GiB）+ **PLE 表 Q8_0**（~20.3 GiB，`--ple-direct` 按需读）|
| 上下文 | 524,288 tokens（`--kv nvfp4`）|
| decode（72K prompt，官方采样，xhigh）| ~110–130 tok/s（内置 MTP，接受率 ~54%）|
| 长任务平均 decode | **113.7 tok/s**（86 请求 / 65 分钟 / 370K 上下文长任务加权）|
| 缓存命中（长任务，Pi Agent）| **99.88%**（prompt 25.3M tokens，只新读 29,089）|
| 热缓存 prompt 读取 | 中位 0.8 s（读 26–1,000 个新 token，不再重读 70–90K）|
| 专家分布 | 显存 4,390 / 内存 6,106 + 1,965 个空槽（spare，2.0 GiB）；显存专家会慢慢被挤到内存，内存不够时退回硬盘（三档流动）|
| PLE 行缓存命中率 | 86–91%（S3-FIFO，2M 行，跨重启持久化）|
| 视觉 | 支持（mmproj，CPU 弹性视觉编码 + 图片缓存）|

## 数学基准

| 基准 | 结果（n=3 平均）| 说明 |
|---|---|---|
| **AIME 2025** | **87/90 = 96.7%** | 仅 3 次错（#7 采样 2、#15 采样 1/2）|
| **AIME 2026** | **87/90 = 96.7%** | 只有 #15 未通过（3 次都打满 128K 输出上限：1 次错、2 次未判分）|

测试口径：Qwen4-35B-A3B GSQ-RCO IQ3_XXS，主配置同款引擎；`reasoning.effort=xhigh`，
`temperature=1.0 top_p=0.95 top_k=20`，`max_output_tokens=128000`，无工具；
MathArena 风格 `\boxed{}` 指令 + last-chance（末尾再要一次答案），判分：提取 `\boxed{}` 数字精确比对；
3 次独立采样算通过率（n=3 平均）。**其它基准未测。**

## 长任务实测（一次完整 Agent 任务：浮屿 Three.js 场景，86 请求 / 65 分钟 / 370K 上下文）

引擎 10:37 启动，任务请求 10:39:54 → 11:44:22（64.5 分钟）。

> 这次任务的完整提示词（25 KB）：[`examples/prompts/fuyu.md`](examples/prompts/fuyu.md)（原稿 `浮屿.md`，未改动）。

| 项 | 数值 |
|---|---|
| 请求数 / 时长 | 86 / 约 65 分钟（10:39:54 → 11:44:22）|
| prompt 总量 | 25,307,810 tokens，**reused 99.88%**（25,278,662；只新读 29,089）|
| 上下文峰值 | 371K / 512K |
| 输出总量 | 342,319 tokens，加权 decode **113.7 tok/s** |
| prompt 读取 | 中位 **0.8 s**（只读 26–1,000 个新 token），首轮 4,552 token 读 9.3 s |
| GPU | 中位 90%，68–69°C，~77W |
| 内存 / swap | 13.1 GiB / 3.3 GiB（8 GiB zram）|

### 分上下文长度（每请求 decode 中位 / 命中率）

| prompt 长度 | 请求数 | decode 中位 t/s | 缓存命中 | prompt 读取中位 |
|---|---:|---:|---:|---:|
| < 20K | 3 | 110.6 | 44.2% | 3.5 s |
| 60–120K | 1 | 137.4 | 97.6% | 2.0 s |
| 120–200K | 9 | 132.7 | 99.97% | 0.7 s |
| 200–300K | 9 | 111.9 | 99.98% | 1.2 s |
| 300–370K | 64 | 87.3 | 99.94% | 0.6 s |

> 长上下文（300K+）decode 从 ~133 掉到 ~87 t/s：显存专家被 KV 挤出到内存（VRAM hit 74%→50%）。

### Prefill（读 prompt）

| 场景 | 速度 |
|---|---|
| 全程平均（29,089 个新 token / 104.3 s 读时间）| **279 tok/s** |
| 冷读新内容（首轮 4,552 token）| 491 tok/s（9.3 s）|
| 冷读新内容（第 3 轮 7,340 token）| **2,098 tok/s**（3.5 s）|
| 热缓存续接（每轮只读 26–1,000 token）| 0.2–1.7 s（中位 0.8 s）|

### 各输出类型的 decode 速度 × 上下文长度（1 秒采样，中位）

模型一次回复里会轮流输出 thinking、工具调用参数、最终回答；按采样时模型正在输出的内容类型和当时的上下文长度分组（括号内为样本数，**样本 <20 的格子不列**）：

| 输出类型 | 全部 | <120K | 120–200K | 200–300K | 300–370K |
|---|---:|---:|---:|---:|---:|
| thinking（思考）| 105.8 (2,201) | 111.9 (1,122) | 116.3 (231) | 102.4 (421) | **86.5** (427) |
| 工具参数：write（写文件）| 139.6 (488) | — | **149.1** (245) | 133.9 (231) | — |
| 工具参数：edit（改文件）| 116.6 (234) | — | 134.5 (24) | 121.1 (110) | 107.0 (100) |
| 工具参数：bash（命令）| 93.2 (56) | — | — | — | 93.0 (55) |
| answering（最终回答）| 81.4 (24) | — | — | — | 79.0 (21) |

> 越晚的长上下文（300K+）所有类型都慢一档；write 在 120–200K 最快（短输出 + 上下文还浅）；
> bash / answering 的样本几乎都在 300K+。read（6 采样）、todo（3 采样）样本太少不列。

### 读图（1280×720 截图 → ~951 input tokens 含文字）

| 场景 | 耗时 |
|---|---|
| 冷（视觉编码器启动 1.0 s + 编码 + 图行读入）| prompt read **6.0 s**，整请求 8.8 s |
| 热（同图 `/dev/shm` 缓存命中）| prompt read **0.3 s**，整请求 0.9 s |

### 长任务产物与监控面板

<img src="docs/media/halcyon-monitor-tall.png" width="720" alt="Halcyon 监控面板（PolyStrata 6 面板，长任务结束状态）">

> 上：PolyStrata 原生监控面板（2560×2800 的 2× 截屏）——这次 86 请求 / 65 分钟 / 2530 万 prompt token、
> **缓存命中 99.88%** 的长任务结束状态：平均 decode 113.7 tok/s、Prefill 279 tok/s、371K 上下文、
> 8 GB 显存 / 15 GB 内存 / 8 GB zram。
>
> 下：同一轮长任务里模型独立写出的「浮屿」Three.js 场景——桌面 1280×720 视口（截图 2560×1440，2×）+
> 手机 390×844 视口（真实手机截屏 1272×2412）：
>
> <img src="docs/media/fuyu-demo-desktop.png" width="640" alt="浮屿 desktop（1280x720 viewport, 2560x1440 png）">
> <img src="docs/media/fuyu-demo-mobile.jpg" width="160" alt="浮屿 mobile（390x844 viewport, 1272x2412 jpg）">

## 长任务实测 #2（连续两次 Agent 任务 + 一次上下文压缩：213 请求 / 112 分钟 / 504K 上下文）

同款引擎、同一台机器；`reasoning.effort=xhigh`。同一个会话里连续跑两个任务：

1. **天穹圣城**（req 1–127，73 分钟）——`天穹圣城.md` 独立完成
2. **浮屿**（req 128–213，40 分钟）——`浮屿.md` 独立完成；跑到 504K 时 **Pi 触发了一次上下文压缩**（req 140）

采样 1 秒一条（`/metrics`），共 6,754 条样本，生成时间 4,929 秒（82 分钟），其余在读 prompt / 等工具。

| 项 | 数值 |
|---|---|
| 请求数 / 墙钟 | 213 / 112.6 分钟（01:15 → 03:07）|
| 生成时间 | 4,929 s（82.2 分钟）|
| 输出总量 | 519,163 tokens（活跃秒均值 **104.1 tok/s**）|
| 单请求 decode | 中位 **103.0** tok/s（min 56.5 / max 153.4）|
| 上下文峰值 | **504,173** / 512K（压缩后 23K，再涨到 125K）|
| prompt 读取 | 中位 **0.88 s**，p90 4.7 s，总 507 s（占墙钟 7.5%）|
| 显存里的专家 | 4391 → 最低 **1351**（上下文从 0 涨到 500K 时被 KV 挤出）|
| 显存占用 | 最高 7.75 GiB / 8 GiB |
| 内存 / swap | 14.03 GiB / 5.42 GiB（8 GiB zram）|
| GPU | 最高 77°C，最高 94.8 W（80 W 限）|
| 磁盘（真 SSD）| 读 ~508 GB（冷专家从 SSD 读回）/ 写 ~12 GB（其中对话快照 9 GB）|
| zram swap 写 | 100+ GB（内存内压缩，不算 SSD 磨损）|

### 两个任务 + 压缩的分段速度

| 段 | 请求 | 生成秒 | 中位 t/s | 均值 | 上下文峰值 | 输出 |
|---|---:|---:|---:|---:|---:|---:|
| 任务 1 天穹圣城 | 1–127 | 3348 | 108.6 | 110.8 | 419K | 378,928 |
| 任务 2 浮屿（压缩前） | 128–139 | 1006 | 82.7 | 82.5 | 504K | 77,656 |
| **压缩调用本身** | 140 | 82 | 66.2 | 65.9 | 188K（输入）| 6,072 |
| 任务 2 浮屿（压缩后） | 141–213 | 440 | **108.5** | 109.4 | 125K | 56,507 |

> 压缩把 504K 的 82.7 换回 108.5，代价是压缩调用那 3.5 分钟跑在 66（prefill 仅 0.2 s，缓存续接）。

### 分上下文长度（压缩前，req 1–139，1 秒采样）

| 上下文 | 样本 | 中位 t/s | 均值 | 显存里的专家（中位）|
|---|---:|---:|---:|---:|
| 0–50K | 649 | 107.8 | 110.9 | 4,233 |
| 50–100K | 153 | 151.9 | 148.8 | 4,233 |
| 100–150K | 432 | 126.6 | 128.1 | 3,693 |
| 150–200K | 377 | 127.7 | 126.0 | 3,693 |
| 200–250K | 415 | 111.9 | 114.8 | 3,046 |
| 250–300K | 347 | 101.0 | 103.3 | 3,046 |
| 300–350K | 391 | 104.5 | 104.8 | 2,303 |
| 350–400K | 446 | 89.4 | 87.7 | 2,303 |
| 400–450K | 515 | 77.5 | 78.5 | 1,634 |
| 450–500K | 549 | 90.1 | 87.7 | 1,634 |
| 500–512K | 133 | 74.5 | 74.3 | 1,392 |

> 上下文越长，KV 占的显存越多，显存里的专家从 4,391 掉到 1,351——这是 500K 段掉速的主因。

### 各输出类型（压缩前，1 秒采样，中位 / 均值）

| 类型 | 样本 | 中位 | 均值 |
|---|---:|---:|---:|
| thinking | 2850 | 95.8 | 93.9 |
| 工具参数：write | 1301 | **127.2** | 123.4 |
| 工具参数：edit | 561 | 116.1 | 115.6 |
| 工具参数：bash | 77 | 100.9 | 105.8 |
| 工具参数：read | 24 | 81.3 | 87.9 |
| 工具参数：todo | 6 | 112.3 | 109.9 |
| answering | 107 | 79.2 | 85.2 |

### MTP 投机解码

`last_hit` 中位 **0.74**（74% 的 draft token 被接受）。

## 核心亮点

### 1. 8G 显存下专家三档流动（显存 ↔ 内存 ↔ 硬盘）
- 4,390 个专家放显存（~4.8 GiB），其余 6,106 个锁在内存（`--lock-experts`，~7.1 GiB）
- 显存专家会**随着长时间任务慢慢被挤掉**（让位给 KV / 新专家），挤出来的专家先进内存，
  内存不够时退回硬盘，下次用到再从文件读回 —— 这就是我们说的「显存/内存/硬盘专家流动」
- `STRATA_POLY_MIRROR_SPARE_GIB=2.0`：额外空槽，给显存挤出来的专家落脚（**不占内存页**，只有真的放下专家才占）
- `release_cold_pinned()`：内存吃紧时释放最冷的 pin 专家（LRU + 热度），并清 `lock_asked_` 让专家能回流
- `STRATA_POLY_LOCK_HEADROOM_MIB`（1.5 GiB）+ lock 滞回（释放到 1536 停、回流门槛 2048）、`release_cold_pinned` 释放 piece 时把最热的 1/4 专家重新排队、`lock_queue` 准入门槛 + `recent_>0` 放行、`settle_swaps()` 防悬空
- 释放顺序：先 `soft_floor`（1920 MiB）释放 host buffers / 页缓存，再在 `LOCK_HEADROOM`（1536 MiB）释放冷专家
- 视觉加载前 `VISION_RESERVE 1536 1536`：先腾出 host RAM 再起 CPU 视觉编码器（加载完 avail 仍 ≥1.5 GiB）
- 专家上传到显存用 `pinned_upload.hpp` 16 MiB pinned 双缓冲 + `cudaMemcpyAsync` 重叠（cherry-pick 上游 `541b52b54`）
- 正因为专家能在三档之间流动，**稳定配置下才敢开 512K 上下文**（本配置即 512K）

### 2. 长任务不重读（不丢缓存）
- **basalt respell（字节流匹配）**：Agent 把 thinking 文本回传后重新 tokenize，token 边界一变就会被判成不匹配 →
  从 Basalt v0.9.0 原样搬来 `meet_held` / `splice_held` / `respell_cap` / `respell_refusal` / `respell_before_media`，
  用字节流把 held ids 拼回 prompt，命中率从“每次重读 70–90K”变成 **99.88% 复用**
- **流式参数顺序**：serve 的 `frontend.py` 按模型写出的顺序即时发出非字符串工具参数（原来数组参数攒到 call 结束才发，JSON 成员顺序被重排 → 回传字节不同 → respell 失配）
- **decode checkpoint**：decode 阶段按块写 checkpoint（`--prompt-cache-every 2048`）；检查点按**位置**分布（最后一个 + anchor（上一轮 prompt 末尾）+ 在最新窗口 `max(span, 32768)` 内等分；`--prompt-cache 6`）
- **部分 respell**：`meet_held` 整体失配时按字节找最后一个双侧 token 边界对齐点做 `held[..i0) ++ prompt[j0..)`；图片（负 id 占位 run）可跨过并重新定位行号
- **`drop_for_current()`**：保护 prompt / root 的 checkpoint，只淘汰 decode checkpoint
- **`resume()` 的 `linear_continue` 修复**：部分匹配走 `branch(at)` 并把旧对话 park，不再直接 cut 丢缓存
- **idle park 默认关闭**（`--conversation-idle-seconds 0`；单槽单用户下空闲释放 KV 收益小、恢复还要等落盘/回读）。新会话顶掉旧会话时仍会 park 到磁盘/RAM 并重放，实现见 basalt `idle_expiry.hpp` 的 `idle_expired_at`
- **磁盘 tier**：`--conversation-cache-disk-dir`（16 GiB 上限，4096-cell 内容寻址块），并用
  `--conversation-cache-disk-max-age-days 2` 在启动时自动清掉 2 天没再用的旧对话快照

### 3. 单槽会话排队（任务不被打断）
- `--total-slots 1`（保持单槽，不抢显存）
- `session_fifo.py`：最近跑过的会话在任务还活着（idle 60s / tool-hold 600s）期间继续占槽，
  其他会话排队等待；Pi 扩展 `extras/pi/session-activity.ts` 通过 `POST /v1/session-activity` 上报活动，
  请求带 `x-session-affinity` 归属会话

### 4. 不降智
- KV：nvfp4；checkpoint：bf16（省一半内存；恢复有 <0.4% 状态舍入，可改 f32 求 bit-exact）；采样：官方默认（`temperature=1.0 top_p=0.95 top_k=20`）
- 内置 MTP（模型自带 MTP 头）+ `--draft-head-q4`（草稿头 Q4_0）+ `--draft-vocab-file`（curated 词表）
- `STRATA_POLY_STOCHASTIC_MTP=1`：Leviathan 精确拒绝采样（随机采样下不偏）
- `--dense-requant q6_k`（dense 层重算）

### 5. 其它
- PLE 表 `--ple-direct` 直接从 GGUF 按需读（不常驻内存），S3-FIFO 行缓存 2M 行落盘复用
- PolyStrata 原生 6 面板网页监控（`http://127.0.0.1:8081/`：monitor / ttrace / requests / experts / images / about）
- `script_filter: auto`、expert profile 写回、`--shared-prefix-mib 256`

## 模型文件（不在本仓库）

**注意混合精度**：这是「IQ3_XXS 主权重 + Q8_0 PLE 表」的组合，不是整个模型都 IQ3_XXS——
PLE/engram 表（ngram 查表，20.3 GiB）是 **Q8_0** 精度，用 `--ple-direct` 按需从 GGUF 读，不常驻内存。

⚠️ **注意命名**：上游 GSQ-RCO 仓（`ISTA-DASLab/Qwen4-35B-A3B-GSQ-RCO-GGUF`）**只有**
`Qwen4-35B-A3B-GSQ-RCO-IQ3_XXS-00001-of-00002.gguf` 一个分片，**没有** 00002 分片；
它的 **PLE/engram 表是单独发布的**（`Qwen4-35B-A3B-engram-Q8_0.gguf`，21,760,487,616 B ≈ 20.3 GiB，**Q8_0**）。
我们只是把下载下来的 PLE 表**改了个名**，叫 `...-00002-of-00002.gguf`，让 `--model` / 目录看起来像一份两分片模型。

- `Qwen4-35B-A3B-GSQ-RCO-IQ3_XXS-00001-of-00002.gguf`（主权重，~14.5 GiB）
- `Qwen4-35B-A3B-GSQ-RCO-IQ3_XXS-00002-of-00002.gguf` = 改名后的 `Qwen4-35B-A3B-engram-Q8_0.gguf`（**PLE ngram 表，Q8_0 精度**，~20.3 GiB；`--ple-direct` 按需读，`--ple-gguf` 指向它）
- `Qwen4-35B-A3B-ngram-Q8_0.gguf` → 指向上面 PLE 表的软链（`--ple-gguf` 用）
- `mmproj-Qwen4-35B-A3B-BF16.gguf`（视觉，可选，0.84 GB）
- `draft_vocab.bin`（MTP curated 词表，可选）
- tokenizer 目录（我们放在 `ps_tokenizer/tokenizer`）

## 编译

```bash
cd engine
cmake -G Ninja -B ../build -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CUDA_ARCHITECTURES=120-real -DSTRATA_BUILD_POLY=ON \
  -DSTRATA_ENABLE_CUDA=ON -DSTRATA_BUILD_TESTS=OFF
ninja -C ../build strata-poly
```

## 运行

复制 `examples/strata_turbo.example.json`，填好路径、`api_key`、`exe`（编好的 `strata-poly`），然后：

```bash
CONFIG=/path/to/strata_turbo.json TOKENIZER=/path/to/tokenizer ./examples/run.sh
```

（等价于在 `terminal/` 目录下 `python3 -u -m serve.server --engine strata --config /path/to/strata_turbo.json --host 127.0.0.1 --port 8081 --tokenizer /path/to/tokenizer`）

服务提供 OpenAI Responses API（`/v1/responses`），网页监控在 `http://127.0.0.1:8081/`。

## 目录基座

- `engine/`：PolyStrata `5d1dc8a09`（+ cherry-pick `541b52b54`）+ `qwen4-sm89.patch` + 我们的补丁
- `terminal/`（serve / 监控 / CLI）：PolyStrata `e61f1179f`（+ cherry-pick `461599a9c`）+ 我们的补丁
- 其它目录跟随 `e61f1179f`
- 上游 README 保留在 [README.polystrata.md](README.polystrata.md)（`README.<lang>.md` 与 `docs/` 均为 PolyStrata 上游原文件）

## 已知限制

- 只在 **RTX 5060 Laptop 8 GiB（sm_120）+ 16 GiB RAM + Kubuntu 26.04 + CUDA 13.1** 上实测过；其它显卡要按自己的 arch 重编（`-DCMAKE_CUDA_ARCHITECTURES`）
- **单槽**（`total_slots 1`），面向单用户单任务；多人并发请用多槽配置（本仓库未调过）
- 内存需要 **16 GiB 级**（`--lock-experts` 把 ~7.1 GiB 冷专家锁在内存里）；内存更少就去掉 `--lock-experts`（冷专家从 SSD 读，变慢）
- 只针对 **Qwen4-35B-A3B GSQ-RCO IQ3_XXS** 这套权重调过参；别的模型/量化可用 PolyStrata 原版配置
- **权重不含**；引擎要自己编（约几分钟，见 HALCYON.md「Build」）
- 新会话顶掉旧对话时，旧对话会 park 到磁盘（同步流式写 1.4–3.2 s，期间新请求稍等）；再切回来从磁盘恢复
- `engine/` 基于 PolyStrata `5d1dc8a09`，`terminal/` 基于 `e61f1179f`（两人不同日期提交，说明见 HALCYON.md「Layout note」）

## FAQ

| 现象 | 原因 / 处理 |
|---|---|
| 找不到 `...-00002-of-00002.gguf` | 上游 GSQ-RCO 仓只有 00001；PLE 表是 `Qwen4-35B-A3B-engram-Q8_0.gguf`，我们只是改名成 00002 |
| `/v1/...` 返回 401 | `examples/strata_turbo.example.json` 的 `api_key` 是 `CHANGE_ME`，改掉或请求带 `Authorization: Bearer <key>` |
| 启动报 `unknown argument` / 参数不认 | 用本仓库编的 `strata-poly`（`exe` 指向它），不是别处的二进制 |
| 加载失败 `RAM ran out loading` | 内存不够：去掉 `--lock-experts`（降 `MIRROR_SPARE_GIB` 没用，空槽不占内存）|
| 显存不够 | 降 `--max-context` 或 `--vram-reserve-mib`；保持 `--kv nvfp4` |
| 速度感觉慢 | 官方采样（temp=1.0）下 MTP 接受率 ~54%，110–130 t/s 是正常；greedy 采样会更快 |
| 长任务里 agent 切到别的会话 | 单槽会把旧对话 park 到磁盘，切回来恢复（约 1–3 秒）；`session_fifo.py` 让同一会话保持占槽 |
| 想关掉会话排队 | 环境变量 `STRATA_SESSION_IDLE_S` / `STRATA_SESSION_TOOL_HOLD_S` 调小或设 0 |

## 许可与致谢

- PolyStrata（MIT，© 2026 Niko1221 / Strata contributors、© 2026 VecSzn / PolyStrata contributors）
- qwen4-sm89.patch 来自 appergb/Qwen4-8G-Turbo（Apache-2.0）
- `prefix_anchor.hpp` / `idle_expiry.hpp` / `conv_cache.hpp` / `session_fifo.py` 来自 Basalt v0.9.0（MIT，© 2026 Jesús Gulfo；见 `third_party/basalt/LICENSE`）
- 模型权重不在本仓库内，按各自作者的许可分发（Qwen4-35B-A3B 模型许可、ISTA-DASLab GSQ-RCO 量化等）

详见 [NOTICE](NOTICE) 与 [LICENSE](LICENSE)（除 Apache-2.0 的 Turbo 补丁与 Basalt MIT 头文件外，本仓库为 MIT）。
