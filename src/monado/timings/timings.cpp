// See timings.hpp.

#include "../../../include/monado/timings.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <map>
#include <thread>

namespace monado {
namespace timings {
namespace {

using Clock = std::chrono::steady_clock;

struct Sums {
    bool isWanted = false;
    Clock::time_point start;
    int pictures = 0, frames = 0, gpuFrames = 0;
    std::map<std::string, double> cpu, gpu; // in milliseconds
    double renderThread = 0.0;
};

std::array<Sums, 2> s_readers;
std::atomic<bool> s_isWanted{false};
std::atomic<std::thread::id> s_mainThread;
bool s_hasGpu = false;

// The innermost scope of the main thread, and since when its time counts
Scope* s_scope = nullptr;
Clock::time_point s_since;

double toMs(Clock::duration time) { return std::chrono::duration<double, std::milli>(time).count(); }

template <typename Function>
void forEachReader(Function function) {
    for (Sums& sums : s_readers) {
        if (sums.isWanted) {
            function(sums);
        }
    }
}

void restart(Sums& sums) {
    const bool isWanted = sums.isWanted;
    sums = {};
    sums.isWanted = isWanted;
    sums.start = Clock::now();
}

void count(const char* name) {
    const Clock::time_point now = Clock::now();
    const double ms = toMs(now - s_since);
    forEachReader([&](Sums& sums) { sums.cpu[name] += ms; });
    s_since = now;
}

std::vector<Row> toRows(const std::map<std::string, double>& sums, double pictures) {
    std::vector<Row> rows;
    for (const auto& [name, ms] : sums) {
        rows.push_back({name, ms / pictures});
    }
    std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.ms > b.ms; });
    return rows;
}

} // namespace

Scope::Scope(const char* name) : m_name(name) {
    if (!s_isWanted.load(std::memory_order_relaxed) || std::this_thread::get_id() != s_mainThread.load()) {
        return;
    }
    m_isOn = true;
    m_outer = s_scope;
    if (m_outer != nullptr) {
        count(m_outer->m_name);
    } else {
        s_since = Clock::now();
    }
    s_scope = this;
}

Scope::~Scope() {
    if (m_isOn) {
        count(m_name);
        s_scope = m_outer;
    }
}

void Scope::countOpen() {
    if (s_scope != nullptr) {
        count(s_scope->m_name);
    }
}

void setWanted(Reader reader, bool wanted) {
    Sums& sums = s_readers[static_cast<size_t>(reader)];
    if (sums.isWanted != wanted) {
        Scope::countOpen();
        sums.isWanted = wanted;
        restart(sums);
        s_isWanted = std::any_of(s_readers.begin(), s_readers.end(), [](const Sums& each) { return each.isWanted; });
    }
}

bool isWanted() { return s_isWanted; }

bool isWanted(Reader reader) { return s_readers[static_cast<size_t>(reader)].isWanted; }

Report take(Reader reader) {
    Scope::countOpen();
    Sums& sums = s_readers[static_cast<size_t>(reader)];
    Report report;
    report.hasGpu = s_hasGpu;
    report.pictures = sums.pictures;
    if (sums.pictures > 0) {
        report.pictureMs = toMs(Clock::now() - sums.start) / sums.pictures;
        report.cpu = toRows(sums.cpu, sums.pictures);
        if (sums.gpuFrames > 0 && sums.frames > 0) {
            report.gpu = toRows(sums.gpu, static_cast<double>(sums.pictures) * sums.gpuFrames / sums.frames);
        }
        for (const Row& row : report.gpu) {
            report.gpuMs += row.ms;
        }
        report.renderThreadMs = sums.renderThread / sums.pictures;
    }
    restart(sums);
    return report;
}

void setMainThread() { s_mainThread = std::this_thread::get_id(); }

void setHasGpu(bool hasGpu) { s_hasGpu = hasGpu; }

void noteFrame() {
    forEachReader([](Sums& sums) { sums.frames++; });
}

void noteGpuFrame() {
    forEachReader([](Sums& sums) { sums.gpuFrames++; });
}

void addGpu(const std::string& name, double ms) {
    forEachReader([&](Sums& sums) { sums.gpu[name] += ms; });
}

void addRenderThread(double ms) {
    forEachReader([&](Sums& sums) { sums.renderThread += ms; });
}

void notePicture() {
    forEachReader([](Sums& sums) { sums.pictures++; });
}

} // namespace timings
} // namespace monado
