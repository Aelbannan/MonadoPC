// How the time of nested parts of the work is shared out, and what each reader gets.

#include "monado/timings.hpp"
#include "test_support.hpp"

#include <chrono>
#include <thread>

using namespace monado::timings;

namespace {

void work(int ms) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < end) {
    }
}

double find(const std::vector<Row>& rows, const std::string& name) {
    for (const Row& row : rows) {
        if (row.name == name) {
            return row.ms;
        }
    }
    return -1.0;
}

} // namespace

int main() {
    setMainThread();
    {
        const Scope unwanted("unwanted");
    }
    setWanted(Reader::Test, true);
    CHECK(isWanted());

    // The inner time does not count for the outer scope
    for (int i = 0; i < 2; i++) {
        const Scope outer("outer");
        work(4);
        {
            const Scope inner("inner");
            work(12);
        }
        work(4);
        notePicture();
    }
    // Not of the main thread
    std::thread([] { const Scope other("other"); }).join();
    // Each picture is shown for two frames, and the times of half of them are still missing
    for (int i = 0; i < 4; i++) {
        noteFrame();
    }
    noteGpuFrame();
    noteGpuFrame();
    addGpu("shadows", 3.0);
    addGpu("shadows", 1.0);
    addGpu("water", 6.0);
    addRenderThread(5.0);

    const Report report = take(Reader::Test);
    CHECK(report.pictures == 2);
    CHECK(find(report.cpu, "unwanted") < 0.0);
    CHECK(find(report.cpu, "other") < 0.0);
    CHECK(find(report.cpu, "outer") >= 8.0);
    CHECK(find(report.cpu, "inner") >= 12.0);
    // However slow the machine is, both together are no more than the whole
    CHECK(find(report.cpu, "outer") + find(report.cpu, "inner") <= report.pictureMs + 0.01);
    CHECK(report.gpu.size() == 2 && report.gpu[0].name == "water" && report.gpu[0].ms == 6.0);
    CHECK(find(report.gpu, "shadows") == 4.0);
    CHECK(report.gpuMs == 10.0);
    CHECK(report.renderThreadMs == 2.5);

    // It starts anew, and without a picture there is nothing to tell
    CHECK(take(Reader::Test).pictures == 0);
    addGpu("shadows", 1.0);
    CHECK(take(Reader::Test).gpu.empty());

    // The readers do not disturb each other
    setWanted(Reader::Overlay, true);
    noteFrame();
    noteGpuFrame();
    addGpu("shadows", 1.0);
    notePicture();
    CHECK(take(Reader::Test).gpuMs == 1.0);
    CHECK(take(Reader::Overlay).gpuMs == 1.0);

    // One that ends while a scope is open
    {
        const Scope open("open");
        setWanted(Reader::Test, false);
        CHECK(isWanted());
        setWanted(Reader::Overlay, false);
        CHECK(!isWanted());
    }
    setWanted(Reader::Test, true);
    notePicture();
    CHECK(take(Reader::Test).cpu.empty());

    // A reader that begins or ends inside of an open scope only gets its own part of it
    setWanted(Reader::Overlay, true);
    {
        const Scope open("open");
        work(30);
        setWanted(Reader::Test, false);
        setWanted(Reader::Test, true);
        CHECK(isWanted(Reader::Test));
        work(5);
        notePicture();
        const Report part = take(Reader::Test);
        CHECK(find(part.cpu, "open") >= 5.0);
        CHECK(find(part.cpu, "open") <= part.pictureMs + 0.01);
    }

    return test::finish("test_timings");
}
