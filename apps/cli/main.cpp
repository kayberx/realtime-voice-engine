#include "../../bench/echo.h"
#include "session/live.h"
#include "../../bench/endurance.h"
#include "session/engine.h"
#include "../../bench/online.h"
#include "session/stream.h"
#include "session/qa.h"
#include "../../tests/cloud.h"
#include "providers/local.h"
#include "../../tests/audio.h"
#include "audio/wav.h"
struct Fixed : Provider {
    J row;
    QString reply(QString q) override {
        require(q == row["question"].toString(), "unknown question");
        return row["answer"].toString();
    }
};
void replay(QString path, QString dir) {
    Fixed fixed;
    fixed.row = object(readAll(path));
    auto q = fixed.row["question"].toString(), a = fixed.reply(q);
    SimClock time;
    QByteArray log;
    int seq = 0;
    auto event = [&](QString s) {
        log +=
            json({{"session", 1}, {"turn", 1}, {"seq", ++seq}, {"sample", time.sample}, {"state", s}}) +
            '\n';
    };
    event("Listening");
    event("Capturing");
    auto input = tone(fixed.row["inputFrames"].toInt() * 160);
    wav(dir + "/input.wav", input);
    for (size_t i = 0; i < input.size(); i += 160)
        time.tick();
    event("Waiting");
    for (int i = 0; i < fixed.row["waitFrames"].toInt(); i++)
        time.tick();
    event("Speaking");
    auto out = tone(a.size() * 1600, 660);
    wav(dir + "/answer.wav", out);
    for (size_t i = 0; i < out.size(); i += 160)
        time.tick();
    event("Listening");
    save(dir + "/events.jsonl", log);
    save(dir + "/stats.json", json({{"question", q}, {"answer", a}, {"samples", int(out.size())}}));
    say(q + " -> " + a);
}
#include <timeapi.h>
#pragma comment(lib, "winmm.lib")
int main(int argc, char **argv) {
    struct Timer {
        Timer() { timeBeginPeriod(1); }
        ~Timer() { timeEndPeriod(1); }
    } timer;
    QCoreApplication app(argc, argv);
    auto args = app.arguments();
    auto cmd = args.value(1);
    try {
        if (cmd == "test-audio")
            audioTest();
        else if (cmd == "config") {
            Config().check();
            say("cloud configuration OK");
        } else if (cmd == "replay" && args.size() == 4)
            replay(args[2], args[3]);
        else if (cmd == "local")
            localTest();
        else if (cmd == "test-cloud")
            cloudTest();
        else if (cmd == "probe" && args.size() == 3 && args.value(2) == "--online")
            probe();
        else if (cmd == "qa" && args.value(2) == "--online" && args.size() >= 5)
            whole(args[3], args.mid(4));
        else if (cmd == "test-stream")
            streamTest();
        else if (cmd == "compare" && args.size() == 3)
            compare(args[2]);
        else if (cmd == "batch" && args.value(2) == "--online" && args.size() == 5)
            batch(args[3], args[4].toInt());
        else if (cmd == "test-engine")
            engineTest();
        else if (cmd == "demo" && (args.size() == 4 || (args.size() == 5 && args[4] == "--fixed")))
            demo(args[2], args[3], args.contains("--fixed"));
        else if (cmd == "soak" && args.size() == 4)
            soak(args[2].toInt(), args[3]);
        else if (cmd == "interrupts" && args.size() == 4)
            interrupts(args[2], args[3].toInt());
        else if (cmd == "pauses" && args.size() == 3)
            pauses(args[2]);
        else if (cmd == "live" && args.size() >= 4) {
            auto flags = args.mid(4);
            for (auto s : flags)
                require(s == "--online" || s == "--aec", "unexpected live option");
            live(args[2], args[3], flags.contains("--online"), flags.contains("--aec"));
        } else if (cmd == "test-faults")
            faultTest();
        else if (cmd == "echo" && args.size() == 4)
            echoTest(args[2], args[3].toInt());
        else if (cmd == "--help" || cmd.isEmpty())
            say(R"(voice <command>
  demo JSON DIR [--fixed]      Chinese dialogue, fixed clips and VAD or annotations
  replay SCENE DIR             deterministic signal test
  config | local               validate cloud settings or exercise local models
  live WAV DIR [--aec] [--online]  continuous input, fixed reply unless online
  probe --online               one non-sensitive SSE check
  qa --online DIR WAV ...      whole-answer synthesis with local history
  batch --online DIR COUNT    timed streaming benchmark on synthetic fixtures
  compare DIR | pauses DIR | interrupts DIR COUNT | echo DIR COUNT
  soak SECONDS FILE
Only --online sends final transcripts and necessary text history to Hy4-Flash.
All WAV input is PCM16 mono or stereo. Run from the project root.)");
        else
            require(false, "invalid command, see --help");
    } catch (const std::exception &e) {
        std::cerr << e.what() << std::endl;
        return 1;
    }
}
