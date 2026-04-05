# Offline Speech System

跨平台离线语音系统工程（目标平台：Linux / Android / iOS）。  
当前已实现 Linux CLI 端到端离线 TTS（MNN + eSpeak NG），并提供统一 `TtsSession` 接口。

## 当前能力

- 统一会话接口：`core/src/tts/TtsSession.h`
- 离线合成实现：`core/src/tts/TtsOfflineBiz.cpp`
- 在线合成接口预留：`TtsSession::create(const OnlineTtsConfig&, ...)`（暂未实现）
- Linux 示例程序：`examples/cli/src/main.cpp`

## 快速开始（Linux）

### 1) 构建

```bash
./build_demo.sh
```

该命令会调用 `tools/scripts/build_linux.sh`，完成：
- eSpeak NG 构建（如本地缺失）
- eSpeak 运行时库与语言学数据同步到项目目录
- CMake 构建 CLI 程序，产物为 `examples/cli/dist/offline_tts_cli`

### 2) 运行（英文默认模型）

```bash
./run_demo.sh en "Hello from offline speech"
```

## 运行参数说明

`run_demo.sh` 用法：

```bash
./run_demo.sh <en|zh|model_path> "<text>" <output.wav> [sample_rate] [voice_path] [espeak_data_root]
```

示例：

```bash
./run_demo.sh en "Hello world" ./examples/cli/dist/output_en.wav
./run_demo.sh ./assets/models/tts/kokoro/en/model.mnn "Custom model test"
```

脚本会自动设置：
- `LD_LIBRARY_PATH`（MNN / eSpeak 动态库）
- 默认 `tokenizer` 与 `voice` 路径（按 en/zh 或模型路径推断）

说明：
- 转换器默认路径为仓库上一级目录中的 `build/MNNConvert`
- 若提示缺少 `MNNConvert`，请先构建 MNN 转换工具

## `TtsSession` 接口说明（简版）

典型一次性合成流程：

1. `TtsSession::init()`
2. `TtsSession::create(OfflineTtsConfig, callbacks, ctx)`
3. `session->start()`
4. `session->writeText(DataStatus::DS_ONESHOT, text)`
5. `session->stop()`
6. `TtsSession::cleanup()`

流式文本输入流程：

1. `writeText(DS_BEGIN, first_chunk)`
2. `writeText(DS_CONTINUE, mid_chunk)`（可多次）
3. `writeText(DS_END, last_chunk)`

## 项目结构

- `core/`：平台无关核心层（接口与业务编排）
- `runtimes/`：推理与前处理运行时（MNN / eSpeak NG）
- `platforms/`：多端桥接层（linux / android / ios）
- `assets/`：模型、语音资源、语言学资源
- `examples/cli/`：Linux CLI 示例程序
- `tools/scripts/`：构建、运行、模型转换脚本
- `third_party/`：第三方依赖源码
- `docs/`：项目文档

详细分层说明见：`docs/architecture.md`。