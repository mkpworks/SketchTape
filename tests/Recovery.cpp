// Simulate a process death with an open pass and a torn final journal entry.
#include "Storage.h"
#include <fstream>
#include <iostream>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
using namespace sketch;
int main(int argc, char **argv) {
    try {
        if (argc == 2) {
            Settings s;
            s.channels = 1;
            s.rate = 48000;
            s.root = argv[1];
            s.instanceId = uuid();
            s.sessionId = uuid();
            Recorder disk;
            if (!disk.start(s))
                return 2;
            Timing t;
            t.playing = t.cycle = true;
            t.left = 0;
            t.right = 4;
            t.beat = 0;
            t.bpm = 120;
            std::array<float, 256> block;
            block.fill(.125f);
            const float *channels[] = {block.data()};
            disk.process(channels, 1, 256, t, false);
            if (!disk.mark())
                return 3;
            for (int n = 0; n < 2000 && disk.committed() != 256; ++n)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            if (disk.committed() != 256)
                return 4;
            std::ofstream f(disk.folder() / "timing.jsonl", std::ios::app);
            f << "{\"event\":";
            f.flush();
            _exit(17);
        }
        auto root = std::filesystem::temp_directory_path() / ("TapeRecovery-" + uuid());
        std::filesystem::create_directory(root);
        std::string name = root.string();
        char *args[] = {argv[0], name.data(), nullptr};
        pid_t pid;
        int status;
        if (posix_spawn(&pid, argv[0], nullptr, nullptr, args, environ) || waitpid(pid, &status, 0) != pid ||
            !WIFEXITED(status) || WEXITSTATUS(status) != 17)
            throw std::runtime_error("child did not interrupt recording");
        auto folder = std::filesystem::directory_iterator(root)->path();
        auto i = inspect(folder);
        float v;
        readSamples(folder, i, 255, 1, &v);
        auto pins = marks(folder);
        if (pins != std::vector<Frame>{255})
            throw std::runtime_error("flag lost");
        auto pass = passage(folder, pins.front(), false);
        if (i.frames != 256 || v != .125f || !pass.partial || pass.pending || pass.range.end != 256 ||
            lastJournalEvent(folder) != "pass-start")
            throw std::runtime_error("recovery mismatch");
        exportWave(folder, pass.range, folder / "recovered.wav");
        std::filesystem::remove_all(root);
        std::cout << "PASS interrupted process, recovered checkpoint and partial flagged range, torn "
                     "trailing JSON, playable export\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
