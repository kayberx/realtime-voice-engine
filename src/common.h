#pragma once
#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonDocument>
#include <QtCore/QDataStream>
#include <QtCore/QDateTime>
#include <iostream>
#include <vector>
#include <chrono>
#include <thread>
#include <cmath>
#include <functional>
using namespace std::chrono_literals;
using J = QJsonObject;
using A = QJsonArray;
using PCM = std::vector<qint16>;
inline void require(bool ok, QString why) {
    if (!ok)
        throw std::runtime_error(why.toStdString());
}
inline void say(QString s) {
    std::cout << s.toStdString() << std::endl;
}
inline QByteArray readAll(QString path) {
    QFile f(path);
    require(f.open(QFile::ReadOnly), "cannot read " + path);
    return f.readAll();
}
inline void save(QString path, QByteArray data) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    require(f.open(QFile::WriteOnly) && f.write(data) == data.size() && f.flush(),
            "write failed " + path);
}
inline QByteArray json(J j) {
    return QJsonDocument(j).toJson(QJsonDocument::Compact);
}
inline J object(QByteArray data) {
    auto d = QJsonDocument::fromJson(data);
    require(d.isObject(), "invalid JSON");
    return d.object();
}
struct Config {
    QMap<QString, QString> vals;
    Config() {
        if (QFile::exists(".env"))
            for (auto line : readAll(".env").split('\n')) {
                auto i = line.indexOf('=');
                if (i > 0)
                    vals[QString::fromUtf8(line.left(i).trimmed())] =
                        QString::fromUtf8(line.mid(i + 1).trimmed());
            }
    }
    QString get(QString k) const {
        return qEnvironmentVariable(k.toLatin1().constData(), vals.value(k));
    }
    void check() const {
        for (auto k : {"LLM_BASE_URL", "LLM_MODEL", "LLM_STREAM", "LLM_THINKING", "LLM_API_KEY"})
            require(!get(k).isEmpty(), QString("missing ") + k);
        require(get("LLM_BASE_URL") == "https://llmapi.paratera.com" &&
                    get("LLM_MODEL") == "Hy4-Flash" && get("LLM_STREAM") == "true" &&
                    get("LLM_THINKING") == "disabled",
                "unexpected cloud settings");
    }
};
struct SimClock {
    qint64 sample = 0;
    void tick() { sample += 160; }
};
struct Provider {
    virtual QString reply(QString question) = 0;
    virtual ~Provider() = default;
};
