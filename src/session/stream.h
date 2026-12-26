#pragma once
#include "session/qa.h"
struct Splitter {
    QString buf;
    double since = -1;
    int limit = 5;
    QStringList push(QString s, double now, bool done = false) {
        QStringList out;
        auto flush = [&] {
            if (buf.trimmed().isEmpty()) {
                since = -1;
                return;
            }
            out.append(buf);
            buf.clear();
            since = -1;
            limit = 22;
        };
        for (qsizetype index = 0; index < s.size(); ++index) {
            auto c = s.at(index);
            if (since < 0)
                since = now;
            buf += c;
            if (index + 1 < s.size() && QString("。！？!?；;，,").contains(s.at(index + 1)))
                continue;
            if (!c.isHighSurrogate() &&
                (buf.trimmed().size() >= limit || QString("。！？!?；;\n").contains(c) ||
                 (buf.size() >= 4 && QString("，,").contains(c))))
                flush();
        }
        if (done || (since >= 0 && now - since >= 220))
            flush();
        if (done && !buf.isEmpty()) {
            out.append(buf);
            buf.clear();
        }
        return out;
    }
};
struct Ticket {
    qint64 session = 1;
    int turn = 0, seq = 0;
};
struct Packet {
    Ticket tag;
    Frame audio;
    QString commit;
    bool end = false;
};
struct Chunk {
    QString text;
    bool end = false;
};
using Source = std::function<J(Delta, std::stop_token)>;
using Synth = std::function<PCM(QString)>;
template <class T, size_t N> void enqueue(Ring<T, N> &ring, const T &x, std::stop_token token) {
    while (!ring.push(x)) {
        if (token.stop_requested())
            throw std::runtime_error("cancelled");
        std::this_thread::sleep_for(1ms);
    }
}
class Job {
    Ring<Chunk, 16> text;
    Ring<Packet, 192> audio;
    std::stop_source cancelSource;
    Clock::time_point start = Clock::now(), firstDelta;
    J result;
    std::exception_ptr sourceError, synthError;
    std::jthread network, speech;
    std::atomic<bool> finished = false, networkDone = false;
    double split = -1, tts = -1;
    Clock::time_point ready;

  public:
    Job(Ticket id, Source source, Synth synth, bool whole = false) {
        auto token = cancelSource.get_token();
        network = std::jthread([this, source, token] {
            try {
                bool first = true;
                result = source(
                    [&](QString s) {
                        if (first && !s.trimmed().isEmpty()) {
                            firstDelta = Clock::now();
                            first = false;
                        }
                        if (token.stop_requested())
                            throw std::runtime_error("cancelled");
                        enqueue(text, Chunk{s}, token);
                    },
                    token);
                enqueue(text, Chunk{{}, true}, token);
            } catch (...) {
                sourceError = std::current_exception();
                cancelSource.request_stop();
            }
            networkDone = true;
        });
        speech = std::jthread([this, id, token, synth, whole]() mutable {
            try {
                Splitter splitter;
                QString all, prior;
                bool end = false;
                int pos = 0;
                while (!end && !token.stop_requested()) {
                    Chunk c;
                    bool got = text.pop(c);
                    end = c.end;
                    QStringList sentences;
                    if (whole) {
                        all += c.text;
                        if (end)
                            sentences.append(all);
                    } else
                        sentences = splitter.push(c.text, ms(start), end);
                    for (auto s : sentences) {
                        require(!token.stop_requested(), "cancelled");
                        if (!s.contains(QRegularExpression("[\\p{L}\\p{N}]"))) {
                            prior += s;
                            continue;
                        }
                        s = prior + s;
                        prior.clear();
                        if (split < 0)
                            split = ms(firstDelta);
                        auto t = Clock::now();
                        auto x = synth(s.trimmed());
                        int from = std::max(0, onset(x) - 320),
                            to = std::min(int(x.size()), offset(x) + 640);
                        require(to > from && offset(x) > 0, "silent synthesis");
                        PCM y(x.begin() + from, x.begin() + to);
                        if (tts < 0) {
                            tts = ms(t);
                            ready = Clock::now();
                        }
                        for (size_t i = 0; i < y.size(); i += 160) {
                            require(!token.stop_requested(), "cancelled");
                            ++id.seq;
                            Packet p{id, frame(y, i, id.turn)};
                            p.audio.sample = pos;
                            p.audio.number = id.seq - 1;
                            pos += p.audio.valid;
                            if (i + 160 >= y.size())
                                p.commit = s;
                            enqueue(audio, p, token);
                        }
                    }
                    if (!got)
                        std::this_thread::sleep_for(1ms);
                }
                if (end && !token.stop_requested()) {
                    ++id.seq;
                    enqueue(audio, Packet{id, {}, prior, true}, token);
                }
            } catch (...) {
                synthError = std::current_exception();
                cancelSource.request_stop();
            }
            finished = true;
        });
    }
    void cancel() { cancelSource.request_stop(); }
    ~Job() {
        cancel();
        if (speech.joinable())
            speech.join();
        if (network.joinable())
            network.join();
    }
    bool pop(Packet &p) {
        if (audio.pop(p))
            return true;
        if (finished && networkDone) {
            if (audio.pop(p))
                return true;
            speech.join();
            network.join();
            if (sourceError)
                std::rethrow_exception(sourceError);
            if (synthError)
                std::rethrow_exception(synthError);
            throw std::runtime_error("unexpected service end");
        }
        return false;
    }
    double queueMs() const { return ms(ready); }
    J stats() {
        speech.join();
        network.join();
        result["splitMs"] = split;
        result["ttsMs"] = tts;
        return result;
    }
};
inline J streamRun(int id, QString dir, Source source, Synth synth, bool whole, Clock::time_point last,
                   Timeline &timeline) {
    Job job({timeline.session, id}, source, synth, whole);
    double latency = -1, queued = -1;
    int tick = 0, seq = 0, underflow = 0, lastVoice = -1, gapStart = -1;
    PCM rendered;
    QString answer;
    A gaps;
    auto start = Clock::now();
    auto initial = timeline.sample;
    while (true) {
        pace(start, tick++);
        timeline.sample = initial + qint64(ms(start) * 16);
        require(ms(start) < 180000, "job timeout");
        Packet p;
        if (!job.pop(p)) {
            if (latency >= 0) {
                rendered.insert(rendered.end(), 160, 0);
                ++underflow;
            }
            continue;
        }
        require(p.tag.session == timeline.session && p.tag.turn == id && p.tag.seq == ++seq,
                "packet order");
        answer += p.commit;
        if (p.end)
            break;
        if (p.audio.audible()) {
            if (latency < 0) {
                latency = ms(last);
                queued = job.queueMs();
                timeline.event("Speaking");
            }
            if (gapStart >= 0) {
                gaps.append((int(rendered.size()) + onset(PCM(p.audio.pcm.begin(), p.audio.pcm.end())) -
                             gapStart) /
                            16.);
                gapStart = -1;
            }
            lastVoice = int(rendered.size()) + offset(PCM(p.audio.pcm.begin(), p.audio.pcm.end()));
        }
        rendered.insert(rendered.end(), p.audio.pcm.begin(), p.audio.pcm.end());
        if (!p.commit.isEmpty()) {
            gapStart = lastVoice;
            timeline.event("commit", {{"seqEnd", seq}});
        }
    }
    auto r = job.stats();
    require(latency >= 0 && answer == r["answer"].toString(), "lost or repeated text");
    timeline.event("Listening");
    r["firstMs"] = latency;
    r["queueMs"] = queued;
    r["gapsMs"] = gaps;
    r["underflow"] = underflow;
    r["turn"] = id;
    r["whole"] = whole;
    std::async(std::launch::async, [&] {
        wav(dir + "/answer.wav", rendered);
        save(dir + "/events.jsonl", timeline.lines);
    }).get();
    return r;
}
inline void compare(QString dir) {
    require(!QFile::exists(dir + "/stats.jsonl"), "choose a fresh comparison directory");
    Local local;
    auto synth = [&](QString s) { return local.speak(s); };
    auto fixed = [](Delta send, std::stop_token) {
        QString a;
        auto t = Clock::now();
        for (auto s : {"瑜伽", "、跳绳。", "跳绳时", "双脚", "轻轻离地。"}) {
            std::this_thread::sleep_for(100ms);
            send(s);
            a += s;
        }
        return J{{"answer", a}, {"cloudMs", ms(t)}};
    };
    for (int i = 0; i < 8; i++) {
        Timeline log;
        log.turn = i + 1;
        log.event("Waiting");
        auto r = streamRun(i + 1, dir + "/" + QString::number(i + 1), fixed, synth,
                           (i % 4 == 0 || i % 4 == 3), Clock::now(), log);
        appendLine(dir + "/stats.jsonl", r);
    }
}
inline void streamTest() {
    Splitter split;
    auto v = split.push("我", 0);
    require(v.empty() && split.push("", 219).empty(), "early cut");
    require(split.push("", 220) == QStringList{"我"}, "wait");
    require(split.push("喜欢。尾", 300) == QStringList{"喜欢。"} &&
                split.push("", 310, true) == QStringList{"尾"},
            "tail");
    Splitter cap;
    require(cap.push("一二三四五六七", 0).first().size() == 5, "max length");
    Splitter unicode;
    auto sentences = unicode.push("中文测试题。下一句！", 0, true);
    require(sentences == QStringList{"中文测试题。", "下一句！"}, "dangling punctuation");
    auto fixed = [](Delta d, std::stop_token) {
        d("瑜伽。");
        d("\n跳绳");
        return J{{"answer", "瑜伽。\n跳绳"}};
    };
    Timeline log;
    log.turn = 1;
    auto r = streamRun(
        1, "runs/stream-test", fixed, [](QString) { return tone(1600); }, false, Clock::now(), log);
    require(r["gapsMs"].toArray().size() == 1, "sentence count");
}
