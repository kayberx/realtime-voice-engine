#pragma once
#include "common.h"
inline void wav(QString path, const PCM &x, int hz = 16000) {
    require(hz >= 8000 && hz <= 96000, "bad sample rate");
    require(x.size() <= (UINT32_MAX - 36) / 2, "WAV too large");
    QByteArray b;
    QDataStream d(&b, QIODevice::WriteOnly);
    d.setByteOrder(QDataStream::LittleEndian);
    auto tag = [&](const char *t) { d.writeRawData(t, 4); };
    tag("RIFF");
    d << quint32(36 + 2 * x.size());
    tag("WAVE");
    tag("fmt ");
    d << quint32(16) << quint16(1) << quint16(1) << quint32(hz) << quint32(2 * hz) << quint16(2)
      << quint16(16);
    tag("data");
    d << quint32(2 * x.size());
    b.append((const char *)x.data(), 2 * x.size());
    save(path, b);
}
inline PCM tone(int n, int freq = 440) {
    PCM x(n);
    for (int i = 0; i < n; i++)
        x[i] = qint16(8000 * sin(6.283185307179586 * freq * i / 16000));
    return x;
}
#include <QtCore/QtEndian>
#include <numbers>
inline PCM resample(const PCM &x, int hz) {
    if (hz == 16000)
        return x;
    require(hz >= 8000 && hz <= 96000, "bad sample rate");
    PCM y((x.size() * 16000 + hz / 2) / hz);
    const double pi = std::numbers::pi, scale = std::min(1., 16000. / hz);
    std::vector<std::array<double, 48>> table(16000);
    std::vector<bool> known(16000);
    for (size_t i = 0; i < y.size(); i++) {
        int phase = int(i * hz % 16000);
        auto &coeff = table[phase];
        if (!known[phase]) {
            for (int j = 0; j < 48; j++) {
                double a = pi * (j - 23 - phase / 16000.), b = a * scale;
                coeff[j] = (b == 0 ? 1 : sin(b) / b) * (1 + cos(a / 24));
            }
            known[phase] = true;
        }
        double p = i * double(hz) / 16000, s = 0, w = 0;
        for (int k = std::max(0, int(p) - 23); k <= std::min(int(x.size()) - 1, int(p) + 24); k++) {
            double h = coeff[k - int(p) + 23];
            s += x[k] * h;
            w += h;
        }
        y[i] = qint16(std::clamp(std::lround(s / w), -32768L, 32767L));
    }
    return y;
}
inline PCM loadWav(QString path) {
    require(QFileInfo(path).size() <= 64000000, "WAV exceeds 64MB");
    auto b = readAll(path);
    auto u16 = [&](qsizetype i) { return qFromLittleEndian<quint16>(b.constData() + i); };
    auto u32 = [&](qsizetype i) { return qFromLittleEndian<quint32>(b.constData() + i); };
    require(b.size() >= 44 && b.startsWith("RIFF") && u32(4) == b.size() - 8 && b.mid(8, 4) == "WAVE",
            "invalid RIFF/WAVE size or magic");
    int hz = 0, ch = 0;
    PCM x;
    for (qsizetype i = 12; i < b.size();) {
        require(i + 8 <= b.size(), "truncated chunk");
        auto tag = b.mid(i, 4);
        qsizetype n = u32(i + 4);
        i += 8;
        require(i + n + (n % 2) <= b.size(), "truncated WAV");
        if (tag == "fmt ") {
            require(!hz && n >= 16 && u16(i) == 1 && u16(i + 14) == 16, "expected PCM16");
            hz = u32(i + 4);
            ch = u16(i + 2);
            require(hz >= 8000 && hz <= 96000 && (ch == 1 || ch == 2) && u16(i + 12) == ch * 2 &&
                        u32(i + 8) == hz * ch * 2,
                    "invalid audio format");
        } else if (tag == "data") {
            require(ch && n && n % (2 * ch) == 0 && x.empty(), "invalid data chunk");
            for (auto j = i; j < i + n; j += 2 * ch) {
                int v = qint16(u16(j));
                if (ch == 2)
                    v = (v + qint16(u16(j + 2))) / 2;
                x.push_back(qint16(v));
            }
        }
        i += n + n % 2;
    }
    require(!x.empty(), "no PCM data");
    return resample(x, hz);
}
