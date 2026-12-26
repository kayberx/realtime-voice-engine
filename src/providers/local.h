#pragma once
#include "audio/pipe.h"
#include <windows.h>
#include <psapi.h>
inline qint64 peakMB() {
    PROCESS_MEMORY_COUNTERS m{};
    GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof(m));
    return m.PeakWorkingSetSize / 1048576;
}
using Clock = std::chrono::steady_clock;
inline double ms(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}
#ifdef WITH_SHERPA
#include <sherpa-onnx/c-api/c-api.h>
template <class T> auto owned(const T *p, void (*destroy)(const T *)) {
    require(p, "sherpa-onnx returned null");
    return std::unique_ptr<const T, decltype(destroy)>(p, destroy);
}
struct Local {
    std::shared_ptr<const SherpaOnnxOfflineRecognizer> asr;
    std::shared_ptr<const SherpaOnnxOfflineTts> tts;
    Local() {
        Config config;
        auto dir = [&](QString key, QString fallback) {
            auto d = config.get(key);
            return (d.isEmpty() ? fallback : d).toUtf8() + "/";
        };
        auto a = dir("ASR_MODEL_DIR", "models/asr"), t = dir("TTS_MODEL_DIR", "models/tts");
        auto model = a + "model.int8.onnx", tokens = a + "tokens.txt",
             vits = t + "vits-zh-hf-fanchen-C.onnx", lex = t + "lexicon.txt", tt = t + "tokens.txt";
        for (auto file : {model, tokens, vits, lex, tt})
            require(QFileInfo(QString::fromUtf8(file)).size() > 0, "missing local model component");
        SherpaOnnxOfflineRecognizerConfig r{};
        r.feat_config = {16000, 80};
        r.model_config.sense_voice = {model.constData(), "zh", 1};
        r.model_config.tokens = tokens.constData();
        r.model_config.num_threads = 4;
        r.model_config.provider = "cpu";
        r.decoding_method = "greedy_search";
        asr = owned(SherpaOnnxCreateOfflineRecognizer(&r), SherpaOnnxDestroyOfflineRecognizer);
        SherpaOnnxOfflineTtsConfig c{};
        c.model.num_threads = 4;
        c.model.provider = "cpu";
        c.max_num_sentences = 1;
        c.model.vits.model = vits.constData();
        c.model.vits.lexicon = lex.constData();
        c.model.vits.tokens = tt.constData();
        c.model.vits.noise_scale = 0.5f;
        c.model.vits.noise_scale_w = 0.5f;
        c.model.vits.length_scale = 1;
        tts = owned(SherpaOnnxCreateOfflineTts(&c), SherpaOnnxDestroyOfflineTts);
    }
    QString recognize(const PCM &x) const {
        require(x.size() >= 1600 && x.size() <= 16000 * 60, "expect 0.1-60s speech");
        std::vector<float> y;
        for (auto v : x)
            y.push_back(v / 32768.f);
        auto s = owned(SherpaOnnxCreateOfflineStream(asr.get()), SherpaOnnxDestroyOfflineStream);
        SherpaOnnxAcceptWaveformOffline(s.get(), 16000, y.data(), int(y.size()));
        SherpaOnnxDecodeOfflineStream(asr.get(), s.get());
        auto r =
            owned(SherpaOnnxGetOfflineStreamResult(s.get()), SherpaOnnxDestroyOfflineRecognizerResult);
        auto q = QString::fromUtf8(r->text).trimmed();
        require(!q.isEmpty(), "no speech");
        return q;
    }
    PCM speak(QString text) const {
        require(!text.trimmed().isEmpty() && text.size() <= 512, "invalid TTS length");
        auto y = owned(SherpaOnnxOfflineTtsGenerate(tts.get(), text.toUtf8().constData(), 0, 1.08f),
                       SherpaOnnxDestroyOfflineTtsGeneratedAudio);
        require(y->n > 0 && y->n < y->sample_rate * 180, "invalid TTS output");
        PCM x;
        for (int i = 0; i < y->n; i++)
            x.push_back(qint16(std::clamp(y->samples[i], -1.f, 1.f) * 32767));
        return resample(x, y->sample_rate);
    }
};
#else
struct Local {
    Local() { throw std::runtime_error("rebuild with sherpa-onnx"); }
    QString recognize(const PCM &) const { return {}; }
    PCM speak(QString) const { return {}; }
};
#endif
inline int onset(const PCM &x) {
    int i = 0;
    while (i < x.size() && abs(int(x[i])) < 256)
        i++;
    return i;
}
inline int offset(const PCM &x) {
    int i = int(x.size());
    while (i && abs(int(x[i - 1])) < 256)
        i--;
    return i;
}
inline void localTest() {
    auto t = Clock::now();
    Local local;
    J out{{"loadMs", ms(t)}};
    A rows;
    int i = 0;
    for (auto q : {"给我推荐两种室内运动，先说名字，再讲做法。", "等等，只讲第二种。",
                   "这种运动需要什么器材？", "它适合初学者吗？", "请用一句话总结刚才的建议。",
                   "这种运动", "需要什么器材？", "等等。", "瑜伽、跳绳。", "先做瑜伽，再练习跳绳。",
                   "跳绳时双脚轻轻离地。", "需要一根跳绳。", "请再说一遍。", "恢复正常。"}) {
        auto path = QString("runs/local/q%1.wav").arg(++i);
        t = Clock::now();
        auto x = local.speak(q);
        double synth = ms(t);
        wav(path, x);
        auto y = loadWav(path);
        require(x == y && offset(y) > onset(y), "bad TTS");
        t = Clock::now();
        auto text = local.recognize(y);
        J row{{"file", path},      {"expected", q},    {"text", text},
              {"start", onset(y)}, {"end", offset(y)}, {"samples", int(y.size())},
              {"ttsMs", synth},    {"asrMs", ms(t)}};
        rows.append(row);
        say(text);
    }
    out["peakMB"] = peakMB();
    out["rows"] = rows;
    save("runs/local/result.json", json(out));
}
