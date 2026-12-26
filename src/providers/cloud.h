#include <mutex>
#include <QtCore/QSaveFile>
#pragma once
#include "providers/local.h"
#include <QtCore/QLockFile>
#include <curl/curl.h>
using Delta = std::function<void(QString)>;
struct SSE {
    QByteArray pending;
    QString answer;
    int chunks = 0;
    bool done = false, stop = false, reason = false;
    Delta deliver;
    void feed(QByteArray bytes) {
        pending += bytes;
        require(pending.size() <= 65536, "oversize SSE");
        qsizetype i;
        while ((i = pending.indexOf('\n')) >= 0) {
            auto line = pending.left(i).trimmed();
            pending.remove(0, i + 1);
            if (!line.startsWith("data:") || done)
                continue;
            auto data = line.mid(5).trimmed();
            if (data == "[DONE]") {
                done = true;
                continue;
            }
            auto j = object(data);
            require(!j.contains("error"), "SSE error");
            auto choices = j["choices"].toArray();
            if (choices.empty())
                continue;
            auto choice = choices.first().toObject(), delta = choice["delta"].toObject();
            if (!delta["reasoning_content"].toString().isEmpty())
                reason = true;
            auto s = delta["content"].toString();
            if (!s.isEmpty()) {
                require(!stop && answer.size() + s.size() <= 512, "unexpected content");
                answer += s;
                ++chunks;
                if (deliver)
                    deliver(s);
            }
            if (choice["finish_reason"].toString() == "stop")
                stop = true;
        }
    }
    void finish(long code, QByteArray mime) {
        require(code == 200, "HTTP " + QString::number(code));
        require(mime.split(';').first().trimmed().toLower() == "text/event-stream", "bad MIME");
        require(done && stop && !reason && !answer.trimmed().isEmpty(), "incomplete or unexpected SSE");
    }
};
inline J message(QString role, QString content) {
    return {{"role", role}, {"content", content}};
}
inline J request(const Config &cfg, const A &history) {
    A messages{message(
        "system",
        "用中文对话，直接回答，最多二十五个字。先说名称，再说做法。只用短句，不用列表或符号标记。")};
    for (auto m : history) {
        auto o = m.toObject();
        auto role = o["role"].toString();
        require(role == "user" || role == "assistant", "invalid role");
        messages.append(message(role, o["content"].toString()));
    }
    return {{"model", cfg.get("LLM_MODEL")},
            {"stream", cfg.get("LLM_STREAM") == "true"},
            {"thinking", J{{"type", cfg.get("LLM_THINKING")}}},
            {"messages", messages}};
}
struct Transfer {
    SSE sse;
    Clock::time_point start;
    std::stop_token cancel;
    double first = -1;
    QString error;
    bool abort(double elapsed) {
        if (cancel.stop_requested())
            error = "cancelled";
        else if (first < 0 && elapsed > 12000)
            error = "first delta timeout";
        return !error.isEmpty();
    }
    static int progress(void *ctx, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
        auto &t = *static_cast<Transfer *>(ctx);
        return t.abort(ms(t.start));
    }
    static size_t receive(char *data, size_t a, size_t b, void *ctx) {
        auto &t = *static_cast<Transfer *>(ctx);
        try {
            if (t.abort(ms(t.start)))
                return 0;
            t.sse.feed(QByteArray(data, a * b));
            return a * b;
        } catch (...) {
            t.error = "invalid or interrupted SSE";
            return 0;
        }
    }
};
inline void reserveCloud() {
    static const auto init = curl_global_init(CURL_GLOBAL_DEFAULT);
    require(init == CURLE_OK, "curl global init");
    QDir().mkpath("runs");
    static QLockFile lock("runs/cloud.lock");
    if (!lock.isLocked())
        require(lock.tryLock(), "busy");
}
inline J cloud(A history, Delta onDelta = {}, std::stop_token cancel = {}) {
    Config cfg;
    cfg.check();
    auto payload = json(request(cfg, history));
    static std::mutex mutex;
    std::unique_lock guard(mutex);
    reserveCloud();
    QString ledger = "runs/requests.txt";
    auto entries = QFile::exists(ledger) ? readAll(ledger) : QByteArray{};
    require(entries.count('\n') < 63, "63-request limit reached");
    auto last = entries.trimmed().split('\n').last().toLongLong();
    while (QDateTime::currentMSecsSinceEpoch() - last < 6100) {
        require(!cancel.stop_requested(), "cancelled");
        std::this_thread::sleep_for(20ms);
    }
    auto c = std::unique_ptr<CURL, decltype(&curl_easy_cleanup)>(curl_easy_init(), curl_easy_cleanup);
    require(bool(c), "curl init");
    auto h = c.get();
    auto auth = "Authorization: Bearer " + cfg.get("LLM_API_KEY").toUtf8();
    require(!auth.contains('\r') && !auth.contains('\n'), "invalid key format");
    auto list = curl_slist_append(nullptr, "Content-Type: application/json");
    auto headers = std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)>(
        curl_slist_append(list, auth.constData()), curl_slist_free_all);
    auto url = cfg.get("LLM_BASE_URL").toUtf8() + "/v1/chat/completions";
    auto ca = (qEnvironmentVariable("CPP_AV_ROOT") + "/Library/ssl/cacert.pem").toLocal8Bit();
    Transfer t;
    t.cancel = cancel;
    t.sse.deliver = [&](QString s) {
        if (t.first < 0 && !s.trimmed().isEmpty())
            t.first = ms(t.start);
        if (onDelta)
            onDelta(s);
    };
    curl_easy_setopt(h, CURLOPT_URL, url.constData());
    curl_easy_setopt(h, CURLOPT_CAINFO, ca.constData());
    curl_easy_setopt(h, CURLOPT_SSL_OPTIONS, long(CURLSSLOPT_NATIVE_CA));
    curl_easy_setopt(h, CURLOPT_HTTPHEADER, headers.get());
    curl_easy_setopt(h, CURLOPT_POSTFIELDS, payload.constData());
    curl_easy_setopt(h, CURLOPT_TIMEOUT_MS, 45000L);
    curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT_MS, 11500L);
    curl_easy_setopt(h, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(h, CURLOPT_XFERINFOFUNCTION, Transfer::progress);
    curl_easy_setopt(h, CURLOPT_XFERINFODATA, &t);
    curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, Transfer::receive);
    curl_easy_setopt(h, CURLOPT_WRITEDATA, &t);
    require(!cancel.stop_requested(), "cancelled");
    QSaveFile file(ledger);
    entries += QByteArray::number(QDateTime::currentMSecsSinceEpoch()) + '\n';
    require(file.open(QFile::WriteOnly) && file.write(entries) == entries.size() && file.commit(),
            "cannot reserve call");
    t.start = Clock::now();
    auto rc = curl_easy_perform(h);
    long status = 0;
    char *type = nullptr;
    curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_getinfo(h, CURLINFO_CONTENT_TYPE, &type);
    require(t.error.isEmpty(), t.error);
    require(rc == CURLE_OK, QString("curl %1").arg(int(rc)));
    t.sse.finish(status, type ? type : "");
    double dns = 0, tls = 0;
    curl_easy_getinfo(h, CURLINFO_NAMELOOKUP_TIME, &dns);
    curl_easy_getinfo(h, CURLINFO_APPCONNECT_TIME, &tls);
    return {{"dnsMs", dns * 1000},    {"tlsMs", tls * 1000},
            {"http", int(status)},    {"mime", type},
            {"chunks", t.sse.chunks}, {"done", t.sse.done},
            {"stop", t.sse.stop},     {"reason", t.sse.reason},
            {"answer", t.sse.answer}, {"cloudFirstMs", t.first},
            {"cloudMs", ms(t.start)}};
}
inline void probe() {
    auto r = cloud({message("user", "请用一句话介绍两种室内运动。")});
    save("runs/probe.json", json(r));
    say(json(r));
    require(r["chunks"].toInt() >= 2, "expected multiple deltas");
}
