#pragma once
#include "audio/pipe.h"
#include <api/environment/environment_factory.h>
#include <api/audio/builtin_audio_processing_builder.h>
#include <deque>
struct Echo {
    std::deque<Frame> history;
    bool guard;
    int gated = 0;
    webrtc::scoped_refptr<webrtc::AudioProcessing> apm;
    webrtc::StreamConfig format{16000, 1};
    explicit Echo(bool useGuard = true) : guard(useGuard) {
        webrtc::AudioProcessing::Config config;
        config.echo_canceller.enabled = true;
        apm = webrtc::BuiltinAudioProcessingBuilder(config).Build(webrtc::CreateEnvironment());
        require(bool(apm), "APM init");
    }
    Frame process(Frame reference, Frame capture, int delay) {
        // Only for a known software path. Estimate the gain from the aligned
        // reference and keep frames with appreciable independent near-end energy.
        bool residualOnly = false;
        history.push_back(reference);
        if (history.size() > size_t(delay / 10)) {
            auto &aligned = history.front();
            double xx = 0, xy = 0, yy = 0;
            for (int i = 0; i < 160; i++) {
                double x = aligned.pcm[i], y = capture.pcm[i];
                xx += x * x;
                xy += x * y;
                yy += y * y;
            }
            residualOnly = yy < 160 * 55 * 55 || (xx > 1 && xy > 0 && xy * xy > 0.90 * xx * yy &&
                                                  yy - xy * xy / xx < 160 * 100 * 100);
            history.pop_front();
        }
        require(!apm->ProcessReverseStream(reference.pcm.data(), format, format, reference.pcm.data()),
                "reverse stream");
        require(!apm->set_stream_delay_ms(delay), "APM delay");
        require(!apm->ProcessStream(capture.pcm.data(), format, format, capture.pcm.data()),
                "capture stream");
        if (guard && residualOnly) {
            capture.pcm.fill(0);
            ++gated;
        }
        return capture;
    }
};
