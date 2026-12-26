#pragma once
#include "session/vad.h"
#include "session/stream.h"
// Only the session loop can advance the turn, commit history or write output.
struct Engine {
    enum State { Listening, Capturing, Waiting, Speaking } state = Listening;
    Timeline log;
    History history;
    Pipe pipe;
    Endpoint endpoint;
    QString committed;
    int accepted = 0, late = 0, cancels = 0, errors = 0;
    std::function<void()> stop;
    bool traceFrames = true;
    bool busy() const { return state == Waiting || state == Speaking; }
    void closeAnswer() {
        history.add("assistant", committed);
        committed.clear();
        state = Listening;
    }
    void interrupt() {
        if (!busy())
            return;
        if (stop)
            stop();
        ++cancels;
        log.event("cancel");
        closeAnswer();
    }
    void begin() {
        interrupt();
        ++log.turn;
        accepted = 0;
        state = Capturing;
        log.event("Capturing");
    }
    void confirm(QString text) {
        require(state == Capturing, "no active capture");
        history.add("user", text);
        state = Waiting;
        log.event("Waiting");
    }
    void fail(QString why) {
        if (busy())
            closeAnswer();
        state = Listening;
        ++errors;
        log.event("error", {{"code", why}});
    }
    Endpoint::Edge input(Frame f, float probability) {
        f.sample = log.sample;
        pipe.submit(f);
        Frame in;
        if (!pipe.input.pop(in))
            return Endpoint::None;
        auto edge = endpoint.step(in, probability);
        if (edge == Endpoint::Start)
            begin();
        if (edge == Endpoint::End)
            log.event("endpoint", {{"from", endpoint.start}});
        return edge;
    }
    bool accept(Ticket t) {
        if (!busy() || t.session != log.session || t.turn != log.turn || t.seq != accepted + 1) {
            ++late;
            log.event("discard", {{"sourceTurn", t.turn}, {"sourceSeq", t.seq}});
            return false;
        }
        ++accepted;
        return true;
    }
    // Commit only when the consumer has actually taken the final frame of a sentence.
    Frame render(const Packet *p) {
        Frame out;
        if (!p || !accept(p->tag))
            out = pipe.take(log.turn, state == Speaking);
        else if (p->end) {
            committed += p->commit;
            closeAnswer();
            log.event("Listening");
        } else {
            require(p->audio.turn == log.turn && pipe.output.push(p->audio), "bad audio packet");
            out = pipe.take(log.turn, true);
            if (state == Waiting) {
                state = Speaking;
                log.event("Speaking");
            }
            if (traceFrames)
                log.event("frame", {{"sourceTurn", out.turn}, {"sourceSeq", p->tag.seq}});
            if (!p->commit.isEmpty()) {
                committed += p->commit;
                log.event("commit");
            }
        }
        log.sample += 160;
        return out;
    }
};
inline PCM fixture(int i) {
    return loadWav(QString("tests/fixtures/q%1.wav").arg(i));
}
inline PCM paused(int silence) {
    auto x = fixture(6), y = fixture(7);
    x.resize(offset(x) + silence * 16);
    x.insert(x.end(), y.begin() + onset(y), y.end());
    return x;
}
inline void engineTest() {
    Engine e;
    e.begin();
    e.confirm("第一问");
    int stops = 0;
    e.stop = [&] { ++stops; };
    e.begin();
    require(stops == 1 && e.log.turn == 2, "waiting cancel");
    e.confirm("第二问");
    auto x = tone(160);
    Packet p{{1, 2, 1}, frame(x, 0, 2), "已输出"};
    require(e.render(&p).turn == 2, "no output");
    p.tag.seq++;
    p.commit.clear();
    e.render(&p);
    e.begin();
    e.confirm("第三问");
    e.begin();
    e.confirm("第四问");
    require(stops == 3 && e.history.messages.size() == 5 &&
                e.history.messages[2].toObject()["content"] == "已输出",
            "interrupted history");
    require(!e.render(&p).turn && !e.accept({1, 2, 3}) && !e.accept({2, 4, 1}) && !e.accept({1, 4, 2}),
            "late, foreign or unordered");
    Packet end{{1, 4, 1}, {}, {}, true};
    e.render(&end);
    e.render(&end);
    require(!e.busy() && e.late == 5, "duplicate end");
    save("runs/interrupt/events.jsonl", e.log.lines);
    // Cancellation while blocked on audio backpressure must release both producers.
    Job job(
        {1, 1},
        [](Delta send, std::stop_token) {
            for (int i = 0; i < 80; i++)
                send("旧句。");
            return J{};
        },
        [](QString) { return tone(16000); });
    std::this_thread::sleep_for(20ms);
    job.cancel();
    job.cancel();
}
inline void demo(QString path, QString dir, bool fixed = false) {
    auto scenario = object(readAll(path));
    auto turns = scenario["turns"].toArray();
    Engine e;
    std::unique_ptr<Silero> vad;
    if (!fixed)
        vad = std::make_unique<Silero>();
    PCM output;
    A records;
    qint64 injected = 0;
    int first = 0, last = 0;
    PCM input;
    size_t pos = 0, played = 0;
    int index = -1, segment = 0, seq = 0, wait = 0;
    bool scheduled = false, late = false;
    PCM voice;
    auto inject = [&] {
        ++index;
        auto row = turns[index].toObject();
        auto speech =
            row.contains("pauseMs") ? paused(row["pauseMs"].toInt()) : fixture(row["wav"].toInt());
        first = onset(speech);
        last = offset(speech);
        require(first == row["speechStart"].toInt() && last == row["speechEnd"].toInt(),
                "annotation mismatch");
        injected = e.log.sample + (index ? 160 : 0) + 3200;
        input = PCM(3200);
        input.insert(input.end(), speech.begin(), speech.end());
        input.resize(input.size() + 24000);
        pos = 0;
        scheduled = true;
    };
    inject();
    for (int tick = 0; tick < 12000; tick++) {
        auto f = frame(input, pos, 0);
        pos += 160;
        float prob =
            fixed ? (e.log.sample >= injected + first && e.log.sample < injected + last ? 1.f : 0.f)
                  : vad->step(f);
        auto edge = e.input(f, prob);
        Packet p;
        bool present = false;
        if (edge == Endpoint::Start) {
            require(e.log.turn == index + 1, "unexpected VAD split");
            require(e.endpoint.start <= injected + first, "preroll missing");
            late = index == 1;
        }
        auto row = turns[e.busy() ? e.log.turn - 1 : index].toObject();
        auto parts = row["parts"].toArray();
        if (edge == Endpoint::End) {
            scheduled = false;
            e.confirm(row["question"].toString());
            segment = seq = 0;
            played = 0;
            wait = 15;
            records.append(J{{"turn", e.log.turn},
                             {"question", row["question"]},
                             {"speechStart", injected + first},
                             {"speechEnd", injected + last},
                             {"start", e.endpoint.start},
                             {"end", e.log.sample}});
            wav(dir + QString("/capture%1.wav").arg(index + 1), e.endpoint.captured);
        }
        if (late) {
            p = {{1, 1, 999}, frame(voice, 0, 1), "旧帧"};
            present = true;
            late = false;
        } else if (e.busy() && --wait <= 0) {
            if (row["fault"] == "disconnect")
                e.fail("disconnect");
            else {
                p.tag = {1, e.log.turn, ++seq};
                present = true;
                if (segment == parts.size())
                    p.end = true;
                else {
                    auto part = parts[segment].toObject();
                    if (!played)
                        voice = fixture(part["wav"].toInt());
                    p.audio = frame(voice, played, e.log.turn);
                    played += 160;
                    if (played >= voice.size()) {
                        p.commit = part["text"].toString();
                        played = 0;
                        ++segment;
                        if (row["interruptAfter"].toInt() == segment) {
                            require(row["interruptSample"].toInt() ==
                                        int((voice.size() + 159) / 160 * 160),
                                    "bad interruption marker");
                            inject();
                        }
                    }
                }
            }
        }
        auto taken = e.render(present ? &p : nullptr);
        output.insert(output.end(), taken.pcm.begin(), taken.pcm.end());
        if (!scheduled && e.state == Engine::Listening) {
            if (index + 1 == turns.size())
                break;
            inject();
        }
    }
    require(e.log.turn == turns.size() && e.cancels == 1 && e.errors == 1 && e.late == 1 &&
                e.history.messages == scenario["expected"].toArray(),
            "demo mismatch");
    auto result = J{{"fixed", fixed},   {"history", e.history.messages},
                    {"turns", records}, {"cancel", e.cancels},
                    {"late", e.late},   {"errors", e.errors}};
    save(dir + "/events.jsonl", e.log.lines);
    save(dir + "/stats.json", json(result));
    wav(dir + "/answer.wav", output);
    for (auto v : e.history.messages)
        say(v.toObject()["content"].toString());
}
