#pragma once
#include "audio/pipe.h"
#include <onnxruntime_cxx_api.h>
#include <deque>
class Silero {
    Ort::Env env{ORT_LOGGING_LEVEL_ERROR, "voice"};
    Ort::Session session{nullptr};
    Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    float input[576]{}, state[256]{};
    int n = 64;

  public:
    Silero() {
        auto path = qEnvironmentVariable("SILERO_VAD_MODEL");
        require(QFile::exists(path), "missing SILERO_VAD_MODEL");
        Ort::SessionOptions opt;
        opt.SetIntraOpNumThreads(1);
        session = Ort::Session(env, path.toStdWString().c_str(), opt);
    }
    void reset() {
        n = 64;
        std::fill_n(input, 576, 0);
        std::fill_n(state, 256, 0);
    }
    float step(const Frame &f) {
        float p = -1;
        for (auto sample : f.pcm) {
            input[n++] = sample / 32768.f;
            if (n != 576)
                continue;
            int64_t sr = 16000, shape[] = {1, 576}, ss[] = {2, 1, 128};
            Ort::Value args[] = {Ort::Value::CreateTensor<float>(memory, input, 576, shape, 2),
                                 Ort::Value::CreateTensor<float>(memory, state, 256, ss, 3),
                                 Ort::Value::CreateTensor<int64_t>(memory, &sr, 1, nullptr, 0)};
            const char *names[] = {"input", "state", "sr"};
            const char *outputs[] = {"output", "stateN"};
            auto out = session.Run(Ort::RunOptions{nullptr}, names, args, 3, outputs, 2);
            p = out[0].GetTensorData<float>()[0];
            std::copy_n(out[1].GetTensorData<float>(), 256, state);
            std::copy_n(input + 512, 64, input);
            n = 64;
        }
        return p;
    }
};
struct Endpoint {
    int tail = 700, quiet = 0, hits = 0;
    bool active = false;
    std::deque<Frame> pre;
    PCM captured;
    qint64 start = 0;
    enum Edge { None, Start, End };
    Edge step(Frame f, float p) {
        if (!active) {
            pre.push_back(f);
            if (pre.size() > 32)
                pre.pop_front();
            if (p >= 0)
                hits = p >= 0.52 ? hits + 1 : 0;
            if (hits < 2)
                return None;
            start = pre.front().sample;
            captured.clear();
            for (auto &a : pre)
                captured.insert(captured.end(), a.pcm.begin(), a.pcm.end());
            pre.clear();
            active = true;
            quiet = hits = 0;
            return Start;
        }
        captured.insert(captured.end(), f.pcm.begin(), f.pcm.end());
        if (p >= 0.35)
            quiet = 0;
        else
            ++quiet;
        if (quiet * 10 >= tail || captured.size() >= 960000) {
            active = false;
            return End;
        }
        return None;
    }
};
