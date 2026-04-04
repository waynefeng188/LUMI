# Architecture

## 目标

构建一个可在 Linux、Android、iOS 部署的离线语音系统，核心能力复用，平台差异隔离。

## 分层

- `core/`
  - 平台无关逻辑层。
  - 负责文本处理编排、推理流程编排、音频生成流程。
  - 不直接依赖 Android/iOS/Linux 平台 API。

- `runtimes/`
  - 推理与语音前处理运行时封装。
  - 当前包含：
    - `runtimes/mnn/`（MNN 头文件与动态库）
    - `runtimes/espeak_ng/`（eSpeak NG 动态库）

- `assets/`
  - 运行时资源目录。
  - `assets/models/`：模型文件（ONNX/MNN）
  - `assets/voices/`：语音角色资源
  - `assets/linguistic/espeak-ng-data/`：eSpeak NG 语言学数据

- `platforms/`
  - 平台桥接层。
  - 负责文件系统路径、音频设备、线程/生命周期适配。
  - 子目录：`platforms/linux/`、`platforms/android/`、`platforms/ios/`。

- `examples/cli/`
  - Linux 命令行示例，用于端到端验证。

- `tools/scripts/`
  - 构建与运行脚本入口。
  - 当前 Linux 脚本：
    - `build_linux.sh`
    - `run_demo.sh`
    - `run_onnx_demo.sh`

## 当前构建链路（Linux）

1. `tools/scripts/build_linux.sh` 编译 eSpeak NG，并同步运行时库与 `espeak-ng-data` 到新目录结构。
2. 同脚本编译根 CMake 工程，产出 `examples/cli/dist/offline_tts_cli`。
3. `tools/scripts/run_demo.sh` 负责拼接默认模型路径与运行时环境变量并启动 CLI。
