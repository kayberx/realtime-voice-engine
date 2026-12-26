#include "audio/echo.h"
#pragma once
#include "session/engine.h"
// Input clock never waits for ASR, network, synthesis, or the cancelled job's join.
inline void live(QString file, QString dir, bool online, bool aec);
struct Dialog {
    Local &local;
    Engine e;
    Silero vad;
    bool online;
    std::unique_ptr<Job> active;
    std::deque<std::future<void>> retired;
    std::future<QString> pending;
    int asrTurn = 0;
    A recognized;
    Dialog(Local &l, bool useCloud) : local(l), online(useCloud) {
        e.stop = [this] {
            if (!active)
                return;
            active->cancel();
            retired.push_back(
                std::async(std::launch::async, [old = std::move(active)]() mutable { old.reset(); }));
        };
    }
    ~Dialog() {
        if (active)
            active->cancel();
        if (pending.valid())
            pending.wait();
        for (auto &f : retired)
            f.wait();
    }
    bool processing() const { return active || pending.valid() || e.endpoint.active; }
    Frame tick(Frame in) {
        while (!retired.empty() && retired.front().wait_for(0s) == std::future_status::ready)
            retired.pop_front();
        auto edge = e.input(in, vad.step(in));
        if (edge == Endpoint::End) {
            if (pending.valid() || retired.size() >= 3) {
                e.fail("busy");
                return e.render(nullptr);
            }
            asrTurn = e.log.turn;
            pending = std::async(std::launch::async,
                                 [this, x = e.endpoint.captured] { return local.recognize(x); });
        }
        try {
            if (pending.valid() && pending.wait_for(0s) == std::future_status::ready) {
                auto q = pending.get();
                if (asrTurn == e.log.turn && e.state == Engine::Capturing) {
                    e.confirm(q);
                    recognized.append(q);
                    auto service = [useCloud = online, h = e.history.messages](Delta d,
                                                                               std::stop_token token) {
                        if (useCloud)
                            return cloud(h, d, token);
                        QString text = "瑜伽、跳绳。先做瑜伽，再练习跳绳。";
                        if (h.size() >= 2)
                            text = h.last().toObject()["content"].toString().contains("器材")
                                       ? "需要一根跳绳。"
                                       : "跳绳时双脚轻轻离地。";
                        d(text);
                        return J{{"answer", text}};
                    };
                    active = std::make_unique<Job>(Ticket{e.log.session, e.log.turn}, service,
                                                   [this](QString text) { return local.speak(text); });
                }
            }
            Packet p;
            if (active && active->pop(p)) {
                if (p.end)
                    active.reset();
                return e.render(&p);
            }
        } catch (const std::exception &err) {
            if (active)
                active.reset();
            e.fail(err.what());
        }
        return e.render(nullptr);
    }
};
inline void live(QString file, QString dir, bool online, bool aec) {
    Local local;
    Dialog d(local, online);
    auto x = std::async(std::launch::async, loadWav, file).get();
    require(x.size() <= 16000 * 300, "live input limited to 5 minutes");
    PCM output;
    Frame reference;
    std::unique_ptr<Echo> processor;
    if (aec)
        processor = std::make_unique<Echo>();
    auto start = Clock::now();
    for (int i = 0; i < int(x.size() / 160) + 18000; i++) {
        pace(start, i);
        Frame input = frame(x, i * 160, 0);
        if (processor)
            input = processor->process(reference, input, 50);
        reference = d.tick(input);
        output.insert(output.end(), reference.pcm.begin(), reference.pcm.end());
        if (i * 160 > x.size() + 16000 && !d.processing())
            break;
    }
    auto &e = d.e;
    std::async(std::launch::async, [&] {
        wav(dir + "/answer.wav", output);
        save(dir + "/events.jsonl", e.log.lines);
        save(dir + "/stats.json", json({{"history", e.history.messages},
                                        {"questions", d.recognized},
                                        {"pipe", e.pipe.stats()},
                                        {"cancels", e.cancels},
                                        {"errors", e.errors},
                                        {"turns", e.log.turn}}));
    }).get();
    require(!d.processing() && e.log.turn > 0 && !e.errors, "live session failed");
}
