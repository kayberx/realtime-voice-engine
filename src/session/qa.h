#pragma once
#include "providers/cloud.h"
#include <future>
inline void appendLine(QString path, J row) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    require(f.open(QFile::Append), "cannot open results");
    auto bytes = json(row) + '\n';
    require(f.write(bytes) == bytes.size(), "results write failed");
}
struct History {
    A messages;
    void add(QString role, QString s) {
        if (!s.isEmpty())
            messages.append(message(role, s));
        while (messages.size() > 10)
            messages.removeFirst();
    }
};
struct Timeline {
    qint64 session = 1, seq = 0, sample = 0;
    int turn = 0;
    QByteArray lines;
    void event(QString name, J row = {}) {
        row["session"] = session;
        row["turn"] = turn;
        row["seq"] = ++seq;
        row["sample"] = sample;
        row["event"] = name;
        lines += json(row) + '\n';
    }
};
inline void pace(Clock::time_point start, int tick) {
    std::this_thread::sleep_until(start + tick * 10ms);
}
inline J question(Local &local, History &history, QString path, QString dir, int id) {
    auto x = std::async(std::launch::async, loadWav, path).get();
    int end = offset(x);
    require(end > 0 && x.size() <= 960000, "expected speech up to 60s");
    Pipe pipe;
    Timeline timeline;
    timeline.turn = id;
    timeline.event("Capturing");
    auto start = Clock::now(), last = start;
    PCM capture;
    for (size_t i = 0; i < x.size(); i += 160) {
        pace(start, int(i / 160));
        pipe.submit(frame(x, i, id));
        if (i < end && i + 160 >= end)
            last = Clock::now();
        Frame f;
        require(pipe.input.pop(f), "lost input");
        capture.insert(capture.end(), f.pcm.begin(), f.pcm.begin() + f.valid);
        timeline.sample += f.valid;
    }
    timeline.event("Waiting");
    auto t = Clock::now();
    auto q = local.recognize(capture);
    auto asr = ms(t);
    history.add("user", q);
    auto r = cloud(history.messages);
    auto answer = r["answer"].toString();
    t = Clock::now();
    auto y = local.speak(answer);
    r["ttsMs"] = ms(t);
    r["splitMs"] = r["cloudMs"].toDouble() - r["cloudFirstMs"].toDouble();
    require(offset(y) > 0, "silent answer");
    timeline.sample = qint64(ms(start) * 16);
    timeline.event("Speaking");
    double first = -1;
    auto ready = Clock::now();
    PCM rendered;
    for (size_t i = 0; i < y.size(); i += 160) {
        pace(ready, int(i / 160));
        require(pipe.output.push(frame(y, i, id)), "full");
        auto f = pipe.take(id, true);
        if (f.audible() && first < 0) {
            first = ms(last);
            r["queueMs"] = ms(ready);
            timeline.event("first");
        }
        rendered.insert(rendered.end(), f.pcm.begin(), f.pcm.begin() + f.valid);
        timeline.sample += f.valid;
    }
    history.add("assistant", answer);
    timeline.event("Listening");
    r["question"] = q;
    r["asrMs"] = asr;
    r["firstMs"] = first;
    r["turn"] = id;
    r["end"] = end;
    r["samples"] = int(rendered.size());
    r["peakMB"] = peakMB();
    std::async(std::launch::async, [&] {
        wav(dir + "/answer.wav", rendered);
        require(loadWav(dir + "/answer.wav") == y, "WAV mismatch");
        save(dir + "/events.jsonl", timeline.lines);
        save(dir + "/result.json", json(r));
    }).get();
    say(q + " -> " + answer);
    return r;
}
inline void whole(QString dir, QStringList paths) {
    require(!QFile::exists(dir + "/stats.jsonl"), "choose a fresh QA directory");
    Local local;
    History h;
    int i = 0;
    for (auto path : paths) {
        ++i;
        auto r = question(local, h, path, dir + "/" + QString::number(i), i);
        appendLine(dir + "/stats.jsonl", r);
    }
}
