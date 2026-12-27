#pragma once

// Remote control for tests and agents: newline-delimited JSON over TCP on the loopback interface.
//
// Only with --test-rpc <port> or MONADO_TEST_RPC=<port>; otherwise nothing is opened. Port 0 lets the
// system choose. The line "[test_rpc] listening on 127.0.0.1:<port>" on stdout tells which it is.
//
// While a client is connected the game stands still between frames, and only its commands advance it.
// It goes on by itself once the client is gone. One client at a time; others wait for their turn.
//
//   {"cmd": "state"}
//   {"cmd": "step", "frames": 8, "buttons": ["a"], "lstick": [0, 1], "rstick": [0, 0]}
//   {"cmd": "wait_until", "until": {"game.title_menu": true, "frame": {"ge": 100}}, "timeout_frames": 3600}
//   {"cmd": "jump", "map": 4, "area": 1, "position": [0, 10, 0], "yaw": 90, "timeout_frames": 3600}
//   {"cmd": "screenshot", "path": "/tmp/out.png", "timeout_frames": 600}
//   {"cmd": "quit"}
//
// Every reply has "ok", and "error" if that is false. An "id" in a request comes back in its reply.
// See tests/scenarios/README.md.
//
// Everything here is for the thread that runs the window. There is no other: the socket is polled once
// a frame. In plain types: Aurora's headers and the game's SDK headers must not meet, and neither gets
// along with those of Winsock.

#include <array>
#include <cstdint>
#include <string>

namespace monado {
namespace test_rpc {

// What needs Aurora's headers
struct Host {
    void (*getWindowSize)(uint32_t& width, uint32_t& height); // in pixels

    // One picture at a time. Before the copy to the display; false if it cannot be captured.
    bool (*beginCapture)();
    // Once a frame after beginCapture, until it returns something else than Pending.
    enum class Capture { Pending, Written, Failed };
    Capture (*finishCapture)(const std::string& path);
    void (*cancelCapture)();
};

// What needs the game's headers
struct GameState {
    bool running = false;   // the game's main task exists
    uint32_t bootFrames = 0;
    bool titleMenu = false; // the title screen is open
    bool missionRunning = false;
    uint32_t map = 0; // of the running mission
    uint32_t mapArea = 0;
    std::string mission;
    uint32_t fieldMap = 0; // where the party is, or the map that is loading
    uint32_t fieldArea = 0;
    uint32_t enemies = 0; // on the map around the party
    uint32_t enemiesReady = 0; // of these, the ones with a model
    uint32_t npcsReady = 0;
    bool inBattle = false;
    // The largest free piece in KB: MEM1, MEM2, the four parts of the scene's memory (models, (P), (S), (A))
    std::array<uint32_t, 6> freeMemory{};
};

struct Jump {
    uint32_t map = 0;
    uint32_t area = 0;
    float position[3] = {};
    float yaw = 0.0f; // in degrees
};

// What the commands need of the game
struct Game {
    GameState (*getState)();
    // Changes the map as soon as the game can.
    void (*startJump)(const Jump& jump);
    // Whether it is done. If not, `obstacle` is what it waits for.
    bool (*hasArrived)(std::string& obstacle);
    void (*cancelJump)();
};

// Starts to listen on "<port>" or "<host>:<port>", where the host has to be this computer. False with
// `error` if that fails.
bool start(const std::string& endpoint, const Host& host, std::string& error);
void setGame(const Game& game);

// Between two frames; does not return while a client keeps the game waiting. False if the process
// should end.
bool onFrame(uint32_t frame, uint32_t copyCount, bool black);
// GXCopyDisp is about to copy the picture.
void beforeDisplayCopy();

// Closes the connection. Harmless without start().
void shutdown();

} // namespace test_rpc
} // namespace monado
