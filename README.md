# 实时语音交互引擎

Windows x64 上的 C++20 中文多轮语音问答程序。按 10 ms 音频帧回放 WAV 或内存 PCM，输出语音文件和逐帧事件，不访问麦克风或扬声器。

- **流式合成**　网络线程接收 SSE 文本，合成线程按标点、长度或等待时间分句。固定文本流对照中，首帧延迟中位数从 1466 ms 降至 561 ms。
- **插话处理**　检测到插话后切换轮次、请求取消旧任务，按轮次丢弃迟到音频。50 次定时插话回放中，停止交付旧帧的延迟 P95 为 79.83 ms。
- **联网回放**　57 次合成语音请求中完成 50 次，成功样本的首帧延迟中位数为 1499.58 ms。计时范围与固定流对照不同，详见[评测报告](docs/评测报告.md)。

## 构建与离线演示

在 MSVC x64 开发者 PowerShell 中使用 CMake 3.25+ 和 Ninja。先安装下方所列的 Qt、libcurl、ONNX Runtime 和 WebRTC APM。设置环境变量 CPP_AV_ROOT 指向含 Library 的 conda 环境，WEBRTC_APM_ROOT 指向 APM 解压目录。以下命令在仓库根目录执行。

~~~powershell
$lib = "$env:CPP_AV_ROOT\Library"
$env:Qt6_DIR = "$lib\lib\cmake\Qt6"
$env:CMAKE_PREFIX_PATH = "$lib;$env:WEBRTC_APM_ROOT"
$env:Path = "$env:WEBRTC_APM_ROOT\bin;$lib\bin;$lib\lib\qt6\bin;$env:Path"
.\scripts\build.ps1 -NoSpeech
.\scripts\demo.ps1
~~~

构建脚本会执行 CTest。演示使用仓库中的合成语音、固定文本和标注，不需要模型、密钥或网络。
结果在 `runs/offline`。查看 answer.wav、stats.json 和 events.jsonl。第一轮输出“瑜伽、跳绳”后插话，第二轮只讲跳绳。第三轮在“这种运动”和“需要什么器材”之间停 420 ms。第四轮注入断流，第五轮恢复。事件中的 sample 从 0 起算，除以 16000 得到秒。只有完整交付的片段进入历史。

## 本地语音推理与回归

设置 SILERO_VAD_MODEL 指向 Silero 的 ONNX 文件。运行以下命令下载并校验 sherpa-onnx、ASR 和 TTS 依赖，然后重新启用本地推理。请先核对各模型的使用条款。仓库不含权重或运行库。

~~~powershell
python scripts/setup.py
.\scripts\build.ps1
$v = '.\build\release\voice.exe'
& $v --help
& $v demo tests/fixtures/demo.json runs/vad-demo
.\scripts\regression.ps1
& $v local
python bench/live_case.py runs/continuous-check
& $v live runs/continuous-check/input.wav runs/continuous-check
python bench/live_case.py runs/continuous-check --check
& $v compare runs/new-comparison
~~~

local 在 runs/local 下重新合成短句并本地识别，不改基准夹具。live 按实时节奏接收连续 WAV，默认真实 VAD、ASR、TTS，加固定回答。--aec 供已知 60 ms 软件回声路径使用。compare 用相同文字、间隔和音色交替测整段和分句，目标目录须未运行过。输入支持 8–96 kHz、单声道或立体声 PCM16 RIFF WAV，单问 0.1–60 秒，连续文件最多 5 分钟，文件不超过 64 MB。

## 真实服务

仅在显式给出 --online 时调用并行科技。新环境参照 [.env.example](.env.example) 配置，进程变量优先。只向固定 HTTPS 地址 /v1/chat/completions 发最终问题、必要的文字历史、系统指令和模型参数。stream 为布尔值，thinking.type 为 disabled。仅合成 delta.content。网络失败后不重发。结果目录包含问题和回答，勿分享私人测试目录。

以下接口会向服务商发送请求，可能产生费用。仅在本地配置自己的密钥后按需执行，切勿提交 .env 或 runs 目录。

~~~powershell
& $v config
& $v probe --online
& $v qa --online runs/new-qa tests/fixtures/q1.wav tests/fixtures/q2.wav
& $v live tests/fixtures/q2.wav runs/new-live --online
& $v batch --online runs/new-batch 5
~~~

qa 按文件末尾提交并整段合成。live 可在等待和输出时插话，batch 循环五个合成问题，每五轮清空历史。当前实现用进程互斥、文件锁和 runs/requests.txt 串行预记尝试，两次至少间隔 6.1 秒。

## 依赖和数据流

- CPP_AV_ROOT 提供 Qt 6 Core、libcurl 8.24 和 ONNX Runtime CPU 1.32。WEBRTC_APM_ROOT 指向 [WebRTC APM M155](https://github.com/Sqhh99/webrtc-audio-processing/releases/tag/m155.8059.4.0)，SILERO_VAD_MODEL 指向 [Silero VAD 6.3](https://pypi.org/project/silero-vad/6.3/)。未链接 PortAudio。
- [sherpa-onnx v1.12.20](https://github.com/k2-fsa/sherpa-onnx/tree/v1.12.20) 使用 Apache-2.0，运行库压缩包 26,662,986 字节。配套 onnxruntime.dll 用于 sherpa，VAD 使用 conda 的 onnxruntime_conda.dll。
- ASR_MODEL_DIR 默认 models/asr。[SenseVoice 2024-07-17 int8](https://huggingface.co/csukuangfj/sherpa-onnx-sense-voice-zh-en-ja-ko-yue-2024-07-17) 权重 239,233,841 字节，另需 tokens.txt。[上游模型卡](https://huggingface.co/FunAudioLLM/SenseVoiceSmall) 标注 FunASR Model License v1.1。
- TTS_MODEL_DIR 默认 models/tts。[VITS zh-hf-fanchen-C](https://huggingface.co/csukuangfj/vits-zh-hf-fanchen-C) 从 [tts-models 发布页](https://github.com/k2-fsa/sherpa-onnx/releases/tag/tts-models) 取得，压缩包 119,326,431 字节，权重 121,266,652 字节，音色 0。未找到明确的权重再分发许可，仅本机测试，未打包权重。具体版本以 scripts/setup.py 固定摘要为准。
- src/audio 统一到 16 kHz，每帧 160 个采样，队列满时输入丢帧计数，输出缺帧补零。src/session 的会话循环独占状态，预留 320 ms，Silero 拼接 64 个上下文样本和 512 个新样本。连续两窗达到 0.52 确认起音，默认尾静音 700 ms。
- src/providers 适配本地模型和云端 SSE。网络和合成线程分别经 16 块文本、192 帧音频的有界队列传递数据。首段最多约 5 个字符，后续 22 个，标点、220 ms 等待和结束事件可提前提交。打断先换轮次，发停止请求，旧线程异步回收。已进入模型的单次 CPU 推理可继续至返回，迟到结果不会进入新轮次。
