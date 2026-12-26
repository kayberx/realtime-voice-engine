#pragma once
#include "audio/echo.h"
#include "session/engine.h"
#include <random>
inline void echoTest(QString dir, int count) {
    require(count > 0 && !QFile::exists(dir + "/stats.jsonl"), "choose a new echo set");
    Silero vad;
    auto speech = fixture(2), farSignal = fixture(10);
    PCM ref;
    Pipe pipe;
    for (int k = 0; k < 650; k++) {
        if (k >= 10 && k < 630)
            require(pipe.output.push(frame(farSignal, ((k - 10) * 160) % farSignal.size(), 1)),
                    "render queue");
        auto f = pipe.take(1, false);
        ref.insert(ref.end(), f.pcm.begin(), f.pcm.end());
    }
    wav(dir + "/reference.wav", ref);
    for (int i = 0; i < count; i++) {
        int delay = 40 + 20 * (i % 5), seed = 7200 + i;
        double gain = 0.25 + 0.1 * ((i / 5) % 3);
        int at = 160 * (300 + (i * 7) % 50);
        for (bool mix : {false, true}) {
            std::mt19937 gen(seed);
            PCM input(ref.size());
            for (int k = 0; k < int(input.size()); k++) {
                int a = k - delay * 16, b = k - at;
                int v = (a >= 0 ? int(gain * ref[a]) : 0) + int(gen() % 81) - 40;
                if (mix && b >= 0 && b < speech.size())
                    v += speech[b];
                input[k] = qint16(std::clamp(v, -32768, 32767));
            }
            for (int mode : {0, 1, 2}) {
                bool enabled = mode != 0;
                std::unique_ptr<Echo> aec;
                if (enabled)
                    aec = std::make_unique<Echo>(mode == 2);
                Endpoint ep;
                vad.reset();
                bool triggered = false, detected = false, early = false;
                double energy = 0;
                PCM processed;
                for (int k = 0; k < 650; k++) {
                    auto f = frame(input, k * 160, 0);
                    if (aec)
                        f = aec->process(frame(ref, k * 160, 1), f, delay);
                    if (!i)
                        processed.insert(processed.end(), f.pcm.begin(), f.pcm.end());
                    if (k > 150 && k < 280)
                        for (int v : f.pcm)
                            energy += double(v) * v;
                    if (ep.step(f, vad.step(f)) != Endpoint::Start)
                        continue;
                    triggered = true;
                    if (k * 160 < at + onset(speech))
                        early = true;
                    else if (k * 160 < at + offset(speech))
                        detected = true;
                }
                if (!i)
                    wav(dir + QString("/case%1-%2.wav").arg(int(mix)).arg(mode), processed);
                appendLine(dir + "/stats.jsonl", {{"seed", seed},
                                                  {"gain", gain},
                                                  {"noisePeak", 40},
                                                  {"delayMs", delay},
                                                  {"nearStart", at + onset(speech)},
                                                  {"mode", mode},
                                                  {"gated", aec ? aec->gated : 0},
                                                  {"mixed", mix},
                                                  {"apm", enabled},
                                                  {"rms", sqrt(energy / (129 * 160))},
                                                  {"triggered", triggered},
                                                  {"early", early},
                                                  {"falsePositive", !mix && triggered},
                                                  {"miss", mix && !detected}});
            }
        }
    }
}
inline void faultTest() {
    Engine e;
    auto x = tone(160);
    A checks;
    for (QString fault : {"timeout", "disconnect", "overflow", "cancel failed", "noise"}) {
        e.begin();
        e.confirm("问题");
        if (fault == "overflow") {
            for (int i = 0; i < 40; i++)
                e.pipe.submit(frame(x, 0, 0));
            Frame f;
            while (e.pipe.input.pop(f)) {
            }
            require(e.pipe.dropped == 8, "overflow");
        } else if (fault == "cancel failed") {
            auto old = e.log.turn;
            e.interrupt();
            e.interrupt();
            Packet p{{1, old, 1}, frame(x, 0, old)};
            require(!e.render(&p).turn, "cancel failed");
        } else if (fault == "timeout") {
            Transfer t;
            require(t.abort(13000), "timeout missing");
        } else if (fault == "disconnect") {
            SSE stream;
            stream.feed("data: {\"choices\":[{\"delta\":{\"content\":\"半\"}}]}\n");
            bool failed = false;
            try {
                stream.finish(200, "text/event-stream");
            } catch (...) {
                failed = true;
            }
            require(failed, "disconnect missing");
        } else {
            std::mt19937 gen(5);
            for (auto &v : x)
                v = qint16(gen() % 81) - 40;
            require(!frame(x, 0, 0).audible(), "noise");
        }
        e.fail(fault);
        e.begin();
        e.confirm("恢复");
        Packet p{{1, e.log.turn, 1}, frame(tone(160), 0, e.log.turn), "正常"};
        require(e.render(&p).turn == e.log.turn, "recovery frame");
        Packet end{{1, e.log.turn, 2}, {}, {}, true};
        e.render(&end);
        require(e.state == Engine::Listening &&
                    e.history.messages.last().toObject()["content"] == "正常",
                "recovery commit");
        checks.append(fault);
    }
    save("runs/faults/events.jsonl", e.log.lines);
    save("runs/faults/result.json", json({{"recovered", checks}, {"pipe", e.pipe.stats()}}));
}
