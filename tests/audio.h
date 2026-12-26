#pragma once
#include "audio/pipe.h"
inline void audioTest() {
    Pipe p;
    auto path = QString("runs/audio/test.wav");
    for (auto x : {tone(16233), PCM(16000), PCM{32767, 0, 0, 0}}) {
        wav(path, x);
        require(loadWav(path) == x, "PCM mismatch");
        PCM y;
        for (size_t i = 0; i < x.size(); i += 160) {
            p.submit(frame(x, i, 7));
            Frame f;
            require(p.input.pop(f) && f.sample == i && f.number == i / 160 && p.output.push(f),
                    "frame order");
            auto r = p.take(7, true);
            y.insert(y.end(), r.pcm.begin(), r.pcm.begin() + r.valid);
            if (r.valid < 160)
                require(!r.pcm[r.valid], "tail padding");
        }
        require(x == y, "tail lost");
    }
    wav(path, tone(8000), 8000);
    auto y = loadWav(path);
    require(y.size() == 16000 && abs(y[100] - 5657) < 20, "resample duration or frequency");
    PCM pulse(48000);
    pulse[6000] = 30000;
    wav(path, pulse, 48000);
    y = loadWav(path);
    require(y.size() == 16000 && std::max_element(y.begin(), y.end()) - y.begin() == 2000,
            "impulse drift");
    auto b = readAll(path);
    auto bad = b;
    bad[20] = 3;
    for (auto data : {b.chopped(1), bad, QByteArray("bad")}) {
        save(path, data);
        bool failed = false;
        try {
            loadWav(path);
        } catch (...) {
            failed = true;
        }
        require(failed, "accepted invalid wav");
    }
    wav(path, tone(16000));
    auto before = p.stats();
    for (int i = 0; i < 40; i++)
        p.submit({});
    p.take(1, false);
    p.take(1, true);
    p.output.push(frame(y, 0, 1));
    p.take(2, true);
    require(p.dropped == 8 && p.waiting == 1 && p.underflow == 2 && p.stale == 1, "jitter counters");
    save("runs/audio/stats.json", json({{"baseline", before}, {"jitter", p.stats()}}));
}
