#pragma once
#include "session/stream.h"
inline void batch(QString dir, int count) {
    require(!QFile::exists(dir + "/stats.jsonl"), "choose a fresh batch directory");
    require(count > 0 && count <= 50, "invalid batch size");
    reserveCloud();
    auto cold = Clock::now();
    Local local;
    double load = ms(cold);
    History history;
    for (int i = 1; i <= count; i++) {
        if (i % 5 == 1)
            history.messages = {};
        int index = (i - 1) % 5 + 1;
        auto path = QString("tests/fixtures/q%1.wav").arg(index);
        auto x = std::async(std::launch::async, loadWav, path).get();
        int end = offset(x);
        Timeline log;
        log.turn = i;
        log.session = (i - 1) / 5 + 1;
        log.event("Capturing");
        Pipe pipe;
        PCM captured;
        auto start = Clock::now(), last = start;
        for (size_t k = 0; k < x.size(); k += 160) {
            pace(start, int(k / 160));
            pipe.submit(frame(x, k, i));
            if (k < end && k + 160 >= end)
                last = Clock::now();
            Frame f;
            require(pipe.input.pop(f), "missing frame");
            captured.insert(captured.end(), f.pcm.begin(), f.pcm.begin() + f.valid);
        }
        log.sample = x.size();
        log.event("Waiting");
        auto t = Clock::now();
        auto q = local.recognize(captured);
        auto asr = ms(t);
        history.add("user", q);
        J r;
        try {
            r = streamRun(
                i, dir + "/" + QString::number(i),
                [&](Delta d, std::stop_token token) { return cloud(history.messages, d, token); },
                [&](QString s) { return local.speak(s); }, false, last, log);
            history.add("assistant", r["answer"].toString());
        } catch (const std::exception &e) {
            r["error"] = e.what();
            r["turn"] = i;
        }
        r["asrMs"] = asr;
        r["end"] = end;
        r["question"] = q;
        r["loadMs"] = i == 1 ? load : 0;
        r["peakMB"] = peakMB();
        appendLine(dir + "/stats.jsonl", r);
        if (r["error"].toString().contains("401") || r["error"].toString().contains("limit"))
            break;
    }
}
