#pragma once
#include "providers/cloud.h"
inline void cloudTest() {
    SSE s;
    QString visible;
    s.deliver = [&](QString v) { visible += v; };
    QByteArray b = "data: {\"choices\":[{\"delta\":{\"content\":\"中文\"}}]}\r\n\r\ndata: "
                   "{\"choices\":[{\"delta\":{\"content\":\"。\"},\"finish_reason\":\"stop\"}]}\n\n";
    for (auto ch : b)
        s.feed(QByteArray(1, ch));
    auto fails = [](auto fn) {
        try {
            fn();
        } catch (...) {
            return true;
        }
        return false;
    };
    require(fails([&] { s.finish(200, "text/event-stream"); }), "truncated stream");
    s.feed("data: [DONE]\n\ndata: [DONE]\n\n");
    s.finish(200, "text/event-stream");
    require(visible == "中文。" && s.chunks == 2, "UTF-8 split");
    for (int code : {401, 429})
        require(fails([&] { s.finish(code, "text/event-stream"); }), "status");
    Transfer cancelled;
    std::stop_source stop;
    cancelled.cancel = stop.get_token();
    stop.request_stop();
    require(Transfer::progress(&cancelled, 0, 0, 0, 0) != 0, "curl cancellation ignored");
    require(cancelled.sse.chunks == 0, "late delta");
    require(fails([&] { s.finish(200, "application/json"); }), "wrong MIME");
    Transfer t;
    require(t.abort(12001), "timeout");
    SSE hidden;
    hidden.feed("data: {\"choices\":[{\"delta\":{\"reasoning_content\":\"hidden\"}}]}\n");
    require(hidden.reason && hidden.answer.isEmpty(), "hidden content");
    Config cfg;
    cfg.vals["LLM_STREAM"] = "true";
    auto j = request(cfg, {J{{"role", "user"}, {"content", "中文"}, {"pcm", "secret"}}});
    require(j.size() == 4 && j["stream"].isBool() && !json(j).contains("secret") &&
                j["messages"].toArray().last().toObject().size() == 2,
            "payload");
}
