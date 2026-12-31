# 搬走 / 换模型目录

引擎目录是自包含的（引擎 + server + 配置 + 启动脚本）。**唯一的外部依赖是模型目录**
（约 35 GB gguf），只有一处要改：

```
config/models_dir.txt        # 一行，模型目录的绝对路径（如 /path/to/PolyStrata-data）
```

## 目录内容（模型目录下）

```
models/qwen4-gsq-IQ3_XXS/     Qwen4-35B-A3B-GSQ-RCO-IQ3_XXS-00001-of-00002.gguf（主权重）
                              Qwen4-35B-A3B-GSQ-RCO-IQ3_XXS-00002-of-00002.gguf（= 改名的 engram-Q8_0.gguf）
models/qwen4-ud-Q2_K_XL/      Qwen4-35B-A3B-UD-Q2_K_XL-00001-of-00002.gguf
                              Qwen4-35B-A3B-engram-Q8_0.gguf
models/mmproj-Qwen4-35B-A3B-Q8_0.gguf（视觉，可选）
packs/qwen4-gsq-iq3_xxs/      tokenizer/（分词器）+ expert-profile.txt（专家热表）
mtp/rt/draft_vocab.bin        MTP 词表（可选）
```

## 换模型目录 / 搬走引擎

1. 换模型目录：改 `config/models_dir.txt`（或 `HALCYON_MODELS=/新/模型目录`）
2. 搬走引擎：整个目录 `mv` 到新位置即可（脚本用自身所在目录当 HOME，不做绝对路径假设）
3. 渲染配置并启动：

```bash
./render-config.py          # @HOME@ -> 本目录，@MODELS@ -> models_dir.txt，写出 config/strata-halcyon.json
./start-halcyon.sh          # 启动（端口 HALCYON_PORT，默认 8081）
./stop-halcyon.sh
```

`config/strata-ud-q2_k_xl.json.tpl` 是第二个模型档（UD-Q2_K_XL）；
`HALCYON_CFG=config/strata-ud-q2_k_xl.json ./start-halcyon.sh` 切换。

## 运行时产物

| 路径 | 内容 |
|---|---|
| `runtime/ple-cache-q8.bin` | PLE 行缓存持久化（自动生成，可删） |
| `runtime/conv-cache/` | 会话检查点磁盘 tier（自动生成，可删） |
| `terminal/engine-poly/strata-poly` | 引擎二进制（按 HALCYON.md 编译后拷来） |
| `terminal/engine-poly/strata-vision` | 视觉编码器（可选） |
| `config/strata-*.json` | 渲染出的运行配置（每次启动重新渲染） |
