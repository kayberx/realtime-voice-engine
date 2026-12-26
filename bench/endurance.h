#pragma once
#include "session/engine.h"
inline void soak(int seconds, QString path) {
    require(path.endsWith(".json", Qt::CaseInsensitive), "soak needs a JSON output");
    require(seconds >= 5 && seconds <= 86400, "invalid duration");
    Engine e;
    e.traceFrames = false;
    auto x = fixture(2), y = fixture(10);
    auto t = Clock::now();
    int recovery = 0, order = 0, loss = 0, seq = 0, dup = 0;
    auto report = [&](int n) {
        save(path, json({{"ticks", n},
                         {"elapsedMs", ms(t)},
                         {"recovered", recovery},
                         {"late", e.late},
                         {"cancels", e.cancels},
                         {"disconnected", loss},
                         {"outOfOrder", order},
                         {"repeatCancel", dup},
                         {"pipe", e.pipe.stats()},
                         {"peakMB", peakMB()}}));
    };
    for (int i = 0; i < seconds * 100; i++) {
        pace(t, i);
        int k = i % 500;
        Frame in = frame(x, (i * 160ULL) % x.size(), 0);
        e.pipe.submit(in);
        Frame f;
        require(e.pipe.input.pop(f), "lost frame");
        if (k == 0 || k == 250) {
            e.begin();
            e.confirm("等等，只讲第二种");
            seq = 0;
        }
        if (k == 20) {
            require(!e.accept({1, e.log.turn, seq + 2}), "reordered");
            ++order;
        }
        if (k == 40) {
            for (int j = 0; j < 40; j++)
                e.pipe.submit(in);
            while (e.pipe.input.pop(f)) {
            }
        }
        if (k == 60) {
            e.fail("disconnect");
            ++loss;
        }
        if (k == 100) {
            e.begin();
            e.confirm("取消");
            e.interrupt();
            e.interrupt();
            ++dup;
        }
        if (e.busy() && k != 25) {
            Packet p{{1, e.log.turn, ++seq}, frame(y, (k % 250) * 160, e.log.turn)};
            if (k == 449)
                p.commit = "恢复正常";
            if (k == 450)
                p.end = true;
            e.render(&p);
            if (p.end) {
                require(e.state == Engine::Listening, "recovery failed");
                ++recovery;
            }
        } else
            e.render(nullptr);
        if (k == 499) {
            report(i + 1);
            e.log.lines.clear();
        }
    }
    pace(t, seconds * 100);
    report(seconds * 100);
    require(recovery == seconds / 5 && e.pipe.dropped == 8 * ((seconds * 100 + 459) / 500),
            "soak counters");
}
inline void interrupts(QString dir, int count) {
    require(count > 0 && !QFile::exists(dir + "/stats.jsonl"), "choose a new trial set");
    Silero vad;
    auto y = fixture(10);
    for (int i = 0; i < count; i++) {
        auto x = fixture(i % 2 ? 2 : 8);
        x.insert(x.begin(), 160 * (20 + i % 10), 0);
        int first = onset(x);
        Engine e;
        e.log.session = i + 1;
        e.begin();
        e.confirm("旧轮");
        vad.reset();
        auto t = Clock::now(), entry = t;
        double delay = -1, stopMs = -1, trigger = -1;
        int stale = 0;
        std::stop_source source;
        e.stop = [&] {
            trigger = ms(entry);
            auto b = Clock::now();
            source.request_stop();
            stopMs = ms(b);
        };
        for (int k = 0; k < 145; k++) {
            pace(t, k);
            auto in = frame(x, k * 160, 0);
            if (first / 160 == k)
                entry = Clock::now();
            auto edge = e.input(in, vad.step(in));
            if (edge == Endpoint::Start)
                delay = ms(entry);
            Packet p{{i + 1, 1, k + 1}, frame(y, k * 160, 1)};
            if (delay >= 0 && e.render(&p).turn == 1)
                ++stale;
            else if (delay < 0)
                e.render(&p);
            if (delay >= 0 && ms(entry) > delay + 100)
                break;
        }
        J r{{"trial", i + 1},
            {"onset", first},
            {"start", e.endpoint.start},
            {"delayMs", delay},
            {"vadMs", trigger},
            {"cancelMs", stopMs},
            {"late", e.late},
            {"resumed", stale},
            {"miss", delay < 0},
            {"prerollOK", e.endpoint.start <= first}};
        appendLine(dir + "/stats.jsonl", r);
        save(dir + QString("/%1.jsonl").arg(i + 1), e.log.lines);
    }
}
inline void pauses(QString dir) {
    require(!QFile::exists(dir + "/pause.jsonl"), "choose a new pause set");
    Silero vad;
    for (int tail : {350, 700, 950})
        for (int n = 0; n < 30; n++) {
            int gap = 120 + n * 20;
            auto x = paused(gap);
            int last = offset(x);
            x.resize(x.size() + 32000);
            Endpoint ep;
            ep.tail = tail;
            int ends = 0, end = 0;
            vad.reset();
            for (size_t i = 0; i < x.size(); i += 160) {
                auto f = frame(x, i, 0);
                if (ep.step(f, vad.step(f)) == Endpoint::End) {
                    ++ends;
                    end = int(i) + 160;
                }
            }
            appendLine(dir + "/pause.jsonl", {{"tail", tail},
                                              {"gap", gap},
                                              {"ends", ends},
                                              {"waitMs", (end - last) / 16.},
                                              {"last", last},
                                              {"cut", ends != 1 || end < last}});
        }
}
