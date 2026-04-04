# Offline Speech System

跨平台离线语音系统工程（目标平台：Linux / Android / iOS），当前包含 Linux CLI 示例与基础运行时集成。

## 快速开始（Linux）

```bash
./build_demo.sh
./run_demo.sh en "Hello from offline speech"
```

自定义 ONNX 转换并运行：

```bash
./run_onnx_demo.sh ./assets/models/tts/onnx/kokoro/model_q8f16.onnx
```

## 目录结构

- `core/`：平台无关核心层（算法与业务编排）
- `runtimes/`：推理与前处理运行时（MNN / eSpeak NG）
- `platforms/`：各端桥接层（linux / android / ios）
- `assets/`：模型、语音资源、语言学资源
- `examples/cli/`：Linux CLI 示例程序
- `tools/scripts/`：构建与运行脚本
- `third_party/`：第三方依赖源码
- `docs/`：项目文档

详细分层说明见：`docs/architecture.md`。
