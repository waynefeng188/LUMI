/*
 *  IatSessionC.h
 *  LUMI
 *
 *  语音识别 C 接口
 *
 *  设计目标：
 *    1. 纯 C 头文件，零 C++ 符号，可被 C / Objective-C / JNI / Swift(Bridging) 直接引用
 *    2. 同一套代码可在 Android (ARM32/ARM64) / iOS (ARM64) / Linux (x86_64/ARM64) 编译
 *    3. 与 IatSession C++ 接口语义完全对齐（状态机、生命周期、回调语义）
 *
 *  典型使用：
 *    IatSessionHandle h = IatSession_CreateOffline(&cfg, &cbs, userCtx);
 *    IatSession_Start(h);
 *    IatSession_WriteAudio(h, IAT_DS_ONESHOT, pcmData, len);
 *    IatSession_Stop(h);
 *    IatSession_Destroy(h);
 */

#ifndef LUMI_IAT_SESSION_C_H
#define LUMI_IAT_SESSION_C_H

#include <stddef.h>   /* size_t     */
#include <stdint.h>   /* int16_t    */

#ifdef __cplusplus
extern "C" {
#endif

/* ─────────────────────────────────────────────────────────────────────────
 * 不透明句柄
 * ───────────────────────────────────────────────────────────────────────── */
typedef void* IatSessionHandle;

/* ─────────────────────────────────────────────────────────────────────────
 * 枚举：识别模式
 * ───────────────────────────────────────────────────────────────────────── */
typedef enum IatModeC {
    IAT_MODE_AUTO    = 0,  /* 自动：网络可达时走在线，否则降级到离线 */
    IAT_MODE_ONLINE  = 1,  /* 强制在线 */
    IAT_MODE_OFFLINE = 2   /* 强制离线（Moonshine + MNN 本地推理） */
} IatModeC;

/* ─────────────────────────────────────────────────────────────────────────
 * 枚举：会话状态
 * ───────────────────────────────────────────────────────────────────────── */
typedef enum IatSessionStateC {
    IAT_STATE_IDLE       = 0,  /* 初始或结束后，可重新 Start */
    IAT_STATE_CONNECTING = 1,  /* 建联 / 模型加载中 */
    IAT_STATE_RUNNING    = 2,  /* 就绪，可写入音频 */
    IAT_STATE_CLOSING    = 3,  /* Stop 后等待最终结果 */
    IAT_STATE_ERROR      = 4   /* 不可恢复错误，需 Cancel 后重建 */
} IatSessionStateC;

/* ─────────────────────────────────────────────────────────────────────────
 * 枚举：音频数据状态
 * ───────────────────────────────────────────────────────────────────────── */
typedef enum IatDataStatusC {
    IAT_DS_BEGIN    = 0,  /* 第一帧 */
    IAT_DS_CONTINUE = 1,  /* 中间帧 */
    IAT_DS_END      = 2,  /* 最后帧 */
    IAT_DS_ONESHOT  = 3   /* 全量单帧（离线常用） */
} IatDataStatusC;

/* ─────────────────────────────────────────────────────────────────────────
 * 枚举：应用场景
 * ───────────────────────────────────────────────────────────────────────── */
typedef enum IatSceneC {
    IAT_SCENE_DEFAULT          = 0,
    IAT_SCENE_MEDICAL          = 1,  /* 医疗 */
    IAT_SCENE_FINANCE          = 2,  /* 金融 */
    IAT_SCENE_LAW              = 3,  /* 法律 */
    IAT_SCENE_EDUCATION        = 4,  /* 教育 */
    IAT_SCENE_CUSTOMER_SERVICE = 5,  /* 客服 */
    IAT_SCENE_MEETING          = 6,  /* 会议 */
    IAT_SCENE_BROADCAST        = 7,  /* 广播/新闻 */
    IAT_SCENE_CUSTOM           = 8   /* 自定义（配合 custom_scene / initial_prompt 使用） */
} IatSceneC;

/* ─────────────────────────────────────────────────────────────────────────
 * 枚举：解码策略（离线）
 * ───────────────────────────────────────────────────────────────────────── */
typedef enum IatDecodingStrategyC {
    IAT_DECODING_GREEDY      = 0,  /* 贪心（速度优先，默认） */
    IAT_DECODING_BEAM_SEARCH = 1   /* Beam Search（精度略高） */
} IatDecodingStrategyC;

/* ─────────────────────────────────────────────────────────────────────────
 * 回调函数指针
 *   ctx  : 创建会话时透传的用户指针
 *   text : UTF-8 字符串，非 null 结尾保证（len 为实际长度）
 * ───────────────────────────────────────────────────────────────────────── */
typedef void (*IatOnStartedFn)      (void* ctx);
typedef void (*IatOnPartialResultFn)(void* ctx, const char* text, int len);
typedef void (*IatOnFinalResultFn)  (void* ctx, const char* text, int len);
typedef void (*IatOnErrorFn)        (void* ctx, int code, const char* message);
typedef void (*IatOnClosedFn)       (void* ctx);

typedef struct IatCallbacksC {
    IatOnStartedFn       onStarted;       /* 会话就绪（建联/模型加载成功）*/
    IatOnPartialResultFn onPartialResult; /* 流式中间结果（可能被后续结果覆盖）*/
    IatOnFinalResultFn   onFinalResult;   /* 完整句子结果（不再变化）*/
    IatOnErrorFn         onError;         /* 识别错误（鉴权失败/模型错误/网络中断等）*/
    IatOnClosedFn        onClosed;        /* 会话正常关闭 */
} IatCallbacksC;

/* ─────────────────────────────────────────────────────────────────────────
 * 在线识别配置
 *   字符串字段：调用方保证在 Create 调用返回前有效（内部会深拷贝）
 *   hot_words  : C 字符串数组，hot_word_count 为数组元素个数
 * ───────────────────────────────────────────────────────────────────────── */
typedef struct IatOnlineConfigC {
    /* 鉴权（必填） */
    const char*  app_id;
    const char*  api_key;
    const char*  api_secret;
    const char*  server_url;       /* NULL 时使用默认接入点 */

    /* 语言 */
    const char*  language;         /* "zh_cn" / "en_us" 等，NULL 时默认 "zh_cn" */
    const char*  accent;           /* "mandarin" / "cantonese" 等 */

    /* 音频 */
    int          sample_rate;      /* 默认 16000 */
    const char*  audio_encoding;   /* "raw" / "speex" / "opus" 等，NULL 时默认 "raw" */

    /* 场景 */
    IatSceneC    scene;
    const char*  custom_scene;     /* scene == IAT_SCENE_CUSTOM 时使用 */

    /* 结果控制 */
    int          enable_punctuation;    /* 1=开启，0=关闭，默认 1 */
    int          enable_partial_result; /* 默认 1 */
    int          enable_word_timestamp; /* 默认 0 */
    int          enable_confidence;     /* 默认 0 */
    int          use_llm;               /* 大模型后处理，默认 0 */

    /* VAD */
    int          enable_vad;       /* 默认 1 */
    unsigned int vad_bos;          /* 最长等待说话开始时间 ms，默认 5000 */
    unsigned int vad_eos;          /* 说话停止后等待时间 ms，默认 1800 */

    /* 热词 */
    const char** hot_words;        /* 热词字符串数组，NULL 时忽略 */
    int          hot_word_count;
} IatOnlineConfigC;

/* ─────────────────────────────────────────────────────────────────────────
 * 离线识别配置（Moonshine + MNN）
 * ───────────────────────────────────────────────────────────────────────── */
typedef struct IatOfflineConfigC {
    /* 模型（必填） */
    const char*          model_path;

    /* 语言 */
    const char*          language;         /* NULL 时默认 "zh_cn" */
    int                  detect_language;  /* 1=自动检测，0=使用 language 字段 */

    /* 音频 */
    int                  sample_rate;      /* 默认 16000，Moonshine 默认要求 */

    /* 场景/提示词 */
    const char*          initial_prompt;   /* NULL 时忽略 */

    /* 结果控制 */
    int                  enable_punctuation;    /* 默认 1 */
    int                  enable_partial_result; /* 默认 1 */
    int                  enable_word_timestamp; /* 词级时间戳，默认 0 */
    int                  enable_confidence;     /* 词置信度，默认 0 */
    int                  translate;             /* 翻译为英文，默认 0 */

    /* VAD */
    int                  enable_vad;       /* 本地 VAD 分段，默认 0 */
    const char*          vad_model_path;   /* NULL 时忽略 */

    /* 热词 */
    const char**         hot_words;
    int                  hot_word_count;

    /* 解码策略 */
    IatDecodingStrategyC decoding_strategy; /* 默认 IAT_DECODING_GREEDY */
    int                  beam_size;         /* strategy=BEAM_SEARCH 时有效，默认 5 */

    /* 性能 */
    int                  num_threads;  /* 推理线程数，0=自动 */
    int                  use_gpu;      /* GPU 加速（需编译时开启 GGML_CUDA/METAL），默认 0 */
} IatOfflineConfigC;

/* ─────────────────────────────────────────────────────────────────────────
 * 工厂函数
 *   返回 NULL 表示参数校验失败（必填字段为空等）
 *   返回的句柄需通过 IatSession_Destroy 释放
 * ───────────────────────────────────────────────────────────────────────── */
IatSessionHandle IatSession_CreateOnline (const IatOnlineConfigC*  config,
                                          const IatCallbacksC*     callbacks,
                                          void*                    cb_context);

IatSessionHandle IatSession_CreateOffline(const IatOfflineConfigC* config,
                                          const IatCallbacksC*     callbacks,
                                          void*                    cb_context);

/* Auto 模式：内部探测网络可达性，可达则走在线，否则离线 */
IatSessionHandle IatSession_CreateAuto   (const IatOnlineConfigC*  online_config,
                                          const IatOfflineConfigC* offline_config,
                                          const IatCallbacksC*     callbacks,
                                          void*                    cb_context);

/* ─────────────────────────────────────────────────────────────────────────
 * 生命周期
 * ───────────────────────────────────────────────────────────────────────── */
void IatSession_Destroy(IatSessionHandle handle);

/* 启动识别（在线=建联鉴权；离线=加载模型）
 * 返回 0=成功，<0=错误码 */
int  IatSession_Start  (IatSessionHandle handle);

/* 优雅关闭：等待最后一帧结果后再返回，触发 onFinalResult + onClosed */
int  IatSession_Stop   (IatSessionHandle handle);

/* 立即取消：丢弃所有待处理音频，不触发 onFinalResult，仅触发 onClosed */
int  IatSession_Cancel (IatSessionHandle handle);

/* ─────────────────────────────────────────────────────────────────────────
 * 音频输入
 * ───────────────────────────────────────────────────────────────────────── */
/* int16 PCM，16kHz mono，data_status 使用 IatDataStatusC 枚举值 */
int  IatSession_WriteAudio   (IatSessionHandle handle,
                               int              data_status,
                               const void*      data,
                               int              len);

/* float32 PCM [-1.0, 1.0]，16kHz mono，离线推荐（省去 int16→float32 转换） */
int  IatSession_WriteAudioF32(IatSessionHandle handle,
                               int              data_status,
                               const float*     samples,
                               int              count);

/* ─────────────────────────────────────────────────────────────────────────
 * 运行时动态配置（Running 状态下调用，对下一个 VAD 句子段或下次推理生效）
 * ───────────────────────────────────────────────────────────────────────── */
/* 更新热词；words=NULL / count=0 表示清除热词 */
int  IatSession_SetHotWords     (IatSessionHandle handle,
                                  const char**     words,
                                  int              count);

/* 切换应用场景；scene=IAT_SCENE_CUSTOM 时使用 custom 字符串 */
int  IatSession_SetScene        (IatSessionHandle handle,
                                  IatSceneC        scene,
                                  const char*      custom);

/* 更新初始提示词（主要用于离线 Moonshine） */
int  IatSession_SetInitialPrompt(IatSessionHandle handle,
                                  const char*      prompt);

/* ─────────────────────────────────────────────────────────────────────────
 * 状态查询
 * ───────────────────────────────────────────────────────────────────────── */
/* 返回 IatSessionStateC 枚举值，句柄无效时返回 IAT_STATE_ERROR */
int  IatSession_GetState    (IatSessionHandle handle);

/* 返回 IatModeC 枚举值 */
int  IatSession_GetMode     (IatSessionHandle handle);

/* 将会话 ID 写入 buf（最多 buf_len-1 字节 + null 终止符）*/
void IatSession_GetSessionId(IatSessionHandle handle,
                              char*            buf,
                              int              buf_len);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* LUMI_IAT_SESSION_C_H */
