#pragma once

#include <string>
#include <vector>

// Measures what takes time in a picture, for the setting timing_overlay and for tests. Nothing is measured while nobody
// wants to know. For both sides: only needs the standard library.

namespace monado {
namespace timings {

// Measures a part of the work of the game's main thread, where the frames are made. Does nothing on other threads. The
// time of a scope inside of another one only counts for the inner one.
class Scope {
public:
    explicit Scope(const char* name); // has to stay valid, like a literal
    ~Scope();
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

    // Counts what the open scope has done until now, before a reader begins or ends.
    static void countOpen();

private:
    const char* m_name;
    Scope* m_outer = nullptr;
    bool m_isOn = false;
};

struct Row {
    std::string name;
    double ms; // for each picture of the game
};

struct Report {
    int pictures = 0;
    double pictureMs = 0.0; // from one to the next, with all waiting
    std::vector<Row> cpu;   // of the main thread, the slowest first
    std::vector<Row> gpu;
    double gpuMs = 0.0;
    double renderThreadMs = 0.0; // the CPU's work to pass it all on to the GPU
    bool hasGpu = false;         // some graphics cards cannot be timed
};

// Each one has its own time to measure.
enum class Reader { Overlay, Test };

// Whether this reader wants to know. Starts anew when that changes.
void setWanted(Reader reader, bool wanted);
bool isWanted(); // by any of them
bool isWanted(Reader reader);
// What was measured since the last call, or since it was wanted.
Report take(Reader reader);

// For the host. Only for the main thread, like all but Scope.
void setMainThread();
void setHasGpu(bool hasGpu);
// The GPU's times arrive some frames late, and not for all frames. So they are averaged over those that they are for.
void noteFrame();    // that is passed to the GPU. Some have no new picture
void noteGpuFrame(); // whose times have arrived
void addGpu(const std::string& name, double ms);
void addRenderThread(double ms);
void notePicture();

} // namespace timings
} // namespace monado
