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
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
```

构建后 CLI 产物位于：`build/offline_tts_cli`

### 2) 运行（英文默认模型）

```bash
export LD_LIBRARY_PATH="$PWD/runtimes/mnn/lib:$PWD/runtimes/espeak_ng/lib:${LD_LIBRARY_PATH:-}"
./build/offline_tts_cli \
  en \
  "Hello from offline speech" \
  "$PWD/build/output.wav" \
  24000 \
  "$PWD/assets/voices/en/af.bin" \
  "$PWD/assets/linguistic"
```

## 运行参数说明

`offline_tts_cli` 用法：

```bash
./build/offline_tts_cli <lang_or_model> "<text>" <output.wav> [sample_rate] [voice_path] [espeak_data_root]
```

示例：

```bash
./build/offline_tts_cli en "Hello world" ./build/output_en.wav 24000 ./assets/voices/en/af.bin ./assets/linguistic
./build/offline_tts_cli ./assets/models/tts/kokoro/en/model.mnn "Custom model test" ./build/output_custom.wav 24000 ./assets/voices/en/af.bin ./assets/linguistic
```

提示：
- 运行前需要设置 `LD_LIBRARY_PATH`（MNN / eSpeak 动态库）
- 需要显式传入 `voice_path` 与 `espeak_data_root`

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
- `tools/scripts/`：工具脚本（如模型转换脚本）
- `third_party/`：第三方依赖源码
- `docs/`：项目文档

详细分层说明见：`docs/architecture.md`。