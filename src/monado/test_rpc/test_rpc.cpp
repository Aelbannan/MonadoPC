// See test_rpc.hpp. This file sees neither Aurora's headers nor the game's.

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#endif
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#include "test_rpc.hpp"

#include "../gfx_aurora/aurora_host.hpp"
#include "../gfx_aurora/input_aurora.hpp"
#include "../../../include/monado/config.hpp"
#include "../../../include/monado/disc_read.hpp"
#include "../../../include/monado/gambits.hpp"
#include "../../../include/monado/profiles.hpp"
#include "../../../include/monado/timings.hpp"
#include "../../../include/monado/transmog.hpp"
#include "../fs/save_root.hpp"
#include "../recording/recorder.hpp"
#include "../ui/monado_ui.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string_view>
#include <utility>
#include <vector>

namespace monado {
namespace test_rpc {
namespace {

// ---------------------------------------------------------------------------
// JSON
// ---------------------------------------------------------------------------

struct Json {
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    std::vector<Json> items;                            // of an array
    std::vector<std::pair<std::string, Json>> members; // of an object

    Json() = default;
    explicit Json(bool value) : type(Type::Bool), boolean(value) {}
    explicit Json(double value) : type(Type::Number), number(value) {}
    explicit Json(uint32_t value) : type(Type::Number), number(value) {}
    explicit Json(std::string value) : type(Type::String), string(std::move(value)) {}

    static Json array() { return ofType(Type::Array); }
    static Json object() { return ofType(Type::Object); }

    const Json* find(std::string_view name) const {
        for (const auto& member : members) {
            if (member.first == name) {
                return &member.second;
            }
        }
        return nullptr;
    }
    void add(std::string name, Json value) { members.emplace_back(std::move(name), std::move(value)); }

private:
    static Json ofType(Type type) {
        Json result;
        result.type = type;
        return result;
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& text) : mPos(text.c_str()), mEnd(mPos + text.size()) {}

    bool parse(Json& out) {
        if (!parseValue(out, 0)) {
            return false;
        }
        skipSpace();
        return mPos == mEnd;
    }

private:
    static constexpr int kMaxDepth = 16;

    void skipSpace() {
        while (mPos != mEnd && (*mPos == ' ' || *mPos == '\t' || *mPos == '\r' || *mPos == '\n')) {
            mPos++;
        }
    }

    bool accept(char c) {
        skipSpace();
        if (mPos == mEnd || *mPos != c) {
            return false;
        }
        mPos++;
        return true;
    }

    bool acceptWord(std::string_view word) {
        if (static_cast<size_t>(mEnd - mPos) < word.size() ||
            std::memcmp(mPos, word.data(), word.size()) != 0) {
            return false;
        }
        mPos += word.size();
        return true;
    }

    bool parseValue(Json& out, int depth) {
        skipSpace();
        if (mPos == mEnd || depth > kMaxDepth) {
            return false;
        }
        switch (*mPos) {
        case '{':
            mPos++;
            out = Json::object();
            if (accept('}')) {
                return true;
            }
            do {
                std::pair<std::string, Json> member;
                skipSpace();
                if (!parseString(member.first) || !accept(':') ||
                    !parseValue(member.second, depth + 1)) {
                    return false;
                }
                out.members.push_back(std::move(member));
            } while (accept(','));
            return accept('}');
        case '[':
            mPos++;
            out = Json::array();
            if (accept(']')) {
                return true;
            }
            do {
                out.items.emplace_back();
                if (!parseValue(out.items.back(), depth + 1)) {
                    return false;
                }
            } while (accept(','));
            return accept(']');
        case '"':
            out = Json(std::string());
            return parseString(out.string);
        case 't':
            out = Json(true);
            return acceptWord("true");
        case 'f':
            out = Json(false);
            return acceptWord("false");
        case 'n':
            out = Json();
            return acceptWord("null");
        default:
            return parseNumber(out);
        }
    }

    bool parseNumber(Json& out) {
        // strtod also takes hexadecimal numbers, "inf" and "nan"
        const char* end = mPos;
        while (end != mEnd && *end != '\0' && std::strchr("+-.0123456789eE", *end) != nullptr) {
            end++;
        }
        const std::string text(mPos, end);
        char* parsed = nullptr;
        const double value = std::strtod(text.c_str(), &parsed);
        if (text.empty() || *parsed != '\0' || !std::isfinite(value)) {
            return false;
        }
        mPos = end;
        out = Json(value);
        return true;
    }

    bool parseHex(uint32_t& out) {
        out = 0;
        for (int i = 0; i < 4; i++, mPos++) {
            if (mPos == mEnd) {
                return false;
            }
            const char c = *mPos;
            uint32_t digit;
            if (c >= '0' && c <= '9') {
                digit = c - '0';
            } else if (c >= 'a' && c <= 'f') {
                digit = c - 'a' + 10;
            } else if (c >= 'A' && c <= 'F') {
                digit = c - 'A' + 10;
            } else {
                return false;
            }
            out = out << 4 | digit;
        }
        return true;
    }

    bool parseEscapedCharacter(std::string& out) {
        uint32_t code;
        if (!parseHex(code)) {
            return false;
        }
        if (code >= 0xD800 && code < 0xDC00) {
            uint32_t low;
            if (!acceptWord("\\u") || !parseHex(low) || low < 0xDC00 || low > 0xDFFF) {
                return false;
            }
            code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
        } else if (code == 0 || (code >= 0xDC00 && code <= 0xDFFF)) {
            return false; // no path or name has a 0
        }
        if (code < 0x80) {
            out += static_cast<char>(code);
        } else if (code < 0x800) {
            out += static_cast<char>(0xC0 | code >> 6);
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else if (code < 0x10000) {
            out += static_cast<char>(0xE0 | code >> 12);
            out += static_cast<char>(0x80 | (code >> 6 & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | code >> 18);
            out += static_cast<char>(0x80 | (code >> 12 & 0x3F));
            out += static_cast<char>(0x80 | (code >> 6 & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
        return true;
    }

    bool parseString(std::string& out) {
        if (mPos == mEnd || *mPos != '"') {
            return false;
        }
        mPos++;
        while (mPos != mEnd) {
            const char c = *mPos++;
            if (c == '"') {
                return true;
            }
            if (static_cast<unsigned char>(c) < 0x20) {
                return false;
            }
            if (c != '\\') {
                out += c;
                continue;
            }
            if (mPos == mEnd) {
                return false;
            }
            switch (*mPos++) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u':
                if (!parseEscapedCharacter(out)) {
                    return false;
                }
                break;
            default:
                return false;
            }
        }
        return false;
    }

    const char* mPos;
    const char* mEnd;
};

void writeString(std::string& out, const std::string& value) {
    out += '"';
    for (const char c : value) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            char escaped[8];
            std::snprintf(escaped, sizeof(escaped), "\\u%04x", c);
            out += escaped;
        } else {
            out += c;
        }
    }
    out += '"';
}

void writeJson(std::string& out, const Json& value) {
    switch (value.type) {
    case Json::Type::Null:
        out += "null";
        break;
    case Json::Type::Bool:
        out += value.boolean ? "true" : "false";
        break;
    case Json::Type::Number: {
        char text[32];
        std::snprintf(text, sizeof(text), "%.15g", value.number);
        out += text;
        break;
    }
    case Json::Type::String:
        writeString(out, value.string);
        break;
    case Json::Type::Array:
        out += '[';
        for (size_t i = 0; i < value.items.size(); i++) {
            out += i != 0 ? ", " : "";
            writeJson(out, value.items[i]);
        }
        out += ']';
        break;
    case Json::Type::Object:
        out += '{';
        for (size_t i = 0; i < value.members.size(); i++) {
            out += i != 0 ? ", " : "";
            writeString(out, value.members[i].first);
            out += ": ";
            writeJson(out, value.members[i].second);
        }
        out += '}';
        break;
    }
}

// ---------------------------------------------------------------------------
// Sockets
// ---------------------------------------------------------------------------

#ifdef _WIN32
using Socket = SOCKET;
constexpr Socket kNoSocket = INVALID_SOCKET;

void closeSocket(Socket socket) { closesocket(socket); }
int pollSocket(WSAPOLLFD& entry, int milliseconds) { return WSAPoll(&entry, 1, milliseconds); }
using PollEntry = WSAPOLLFD;

bool setBlocking(Socket socket, bool blocking) {
    u_long nonBlocking = blocking ? 0 : 1;
    return ioctlsocket(socket, FIONBIO, &nonBlocking) == 0;
}

std::string getSocketError() { return "Winsock error " + std::to_string(WSAGetLastError()); }
bool wasInterrupted() { return false; }
#else
using Socket = int;
constexpr Socket kNoSocket = -1;

void closeSocket(Socket socket) { close(socket); }
int pollSocket(pollfd& entry, int milliseconds) { return poll(&entry, 1, milliseconds); }
using PollEntry = pollfd;

bool setBlocking(Socket socket, bool blocking) {
    const int flags = fcntl(socket, F_GETFL, 0);
    return flags >= 0 &&
           fcntl(socket, F_SETFL, blocking ? flags & ~O_NONBLOCK : flags | O_NONBLOCK) == 0;
}

std::string getSocketError() { return std::strerror(errno); }
bool wasInterrupted() { return errno == EINTR; }
#endif

template <typename T>
void setOption(Socket socket, int level, int name, const T& value) {
    setsockopt(socket, level, name, reinterpret_cast<const char*>(&value),
               static_cast<socklen_t>(sizeof(value)));
}

// More than any request needs
constexpr size_t kMaxRequest = 64 * 1024;

Socket s_listener = kNoSocket;
Socket s_client = kNoSocket;
std::string s_received;
// The client sends no more, but may still read, like `echo ... | nc`
bool s_receivedAll = false;

config::Config s_initialConfig; // when the client connected

void acceptClient() {
    const Socket client = accept(s_listener, nullptr, nullptr);
    if (client == kNoSocket) {
        return;
    }
    // It may have the listener's mode
    setBlocking(client, true);
    setOption(client, IPPROTO_TCP, TCP_NODELAY, int{1});
#ifdef SO_NOSIGPIPE
    setOption(client, SOL_SOCKET, SO_NOSIGPIPE, int{1});
#endif
    // A client that does not read its replies must not stop the window for good
#ifdef _WIN32
    setOption(client, SOL_SOCKET, SO_SNDTIMEO, DWORD{5000});
#else
    setOption(client, SOL_SOCKET, SO_SNDTIMEO, timeval{5, 0});
#endif
    s_client = client;
    s_received.clear();
    s_receivedAll = false;
    s_initialConfig = config::get();
}

// Waits up to that long for more from the client. False if the connection failed.
bool receive(int milliseconds) {
    PollEntry entry = {};
    entry.fd = s_client;
    entry.events = POLLIN;
    const int ready = pollSocket(entry, milliseconds);
    if (ready <= 0) {
        return ready == 0 || wasInterrupted();
    }
    char data[4096];
    const auto size = recv(s_client, data, sizeof(data), 0);
    if (size < 0) {
        return wasInterrupted();
    }
    s_receivedAll = size == 0;
    s_received.append(data, static_cast<size_t>(size));
    return true;
}

bool sendAll(const std::string& text) {
#ifdef MSG_NOSIGNAL
    constexpr int flags = MSG_NOSIGNAL;
#else
    constexpr int flags = 0;
#endif
    for (size_t sent = 0; sent < text.size();) {
        const auto size = send(s_client, text.data() + sent, static_cast<int>(text.size() - sent), flags);
        if (size < 0 && wasInterrupted()) {
            continue;
        }
        if (size <= 0) {
            return false;
        }
        sent += static_cast<size_t>(size);
    }
    return true;
}

bool takeLine(std::string& line) {
    const size_t end = s_received.find('\n');
    if (end == std::string::npos) {
        if (!s_receivedAll || s_received.empty()) {
            return false;
        }
        line = std::move(s_received); // the last one may lack its newline
        s_received.clear();
        return true;
    }
    line = s_received.substr(0, end);
    s_received.erase(0, end + 1);
    return true;
}

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------

constexpr uint32_t kMaxFrames = 1000000;
constexpr uint32_t kDefaultWaitFrames = 3600;
constexpr uint32_t kDefaultLoadFrames = 20000;
constexpr uint32_t kDefaultScreenshotFrames = 600;

enum class Activity { None, Step, WaitUntil, Screenshot, Jump, RecordStop, LoadSave, ResetSession };
enum class CaptureStep { Wanted, Started, Failed };

Host s_hostCalls = {}; // Winsock has a macro s_host
Game s_game = {}; // empty until the game has started
uint32_t s_frame = 0;
uint32_t s_copyCount = 0;
bool s_black = false;

// The command that needs frames to pass
Activity s_activity = Activity::None;
uint32_t s_startFrame = 0;
uint32_t s_frames = 0; // of a step, or the most that the command may take
Json s_id;
bool s_hasId = false;
Json s_until;
std::string s_path;
CaptureStep s_capture = CaptureStep::Wanted;

// Of the client. It ends with the connection.
bool s_isRecording = false;
bool s_forceRender = false;

// How long the GPU may take for the last pictures of a video
constexpr uint32_t kMaxDrainFrames = 120;

bool s_quit = false;

Json getState() {
    uint32_t width = 0, height = 0;
    s_hostCalls.getWindowSize(width, height);
    Json window = Json::array();
    window.items = {Json(width), Json(height)};

    const GameState state = s_game.getState != nullptr ? s_game.getState() : GameState();
    Json game = Json::object();
    game.add("running", Json(state.running));
    game.add("boot_frames", Json(state.bootFrames));
    game.add("title_menu", Json(state.titleMenu));
    game.add("menu", Json(state.menu));
    const auto profile = profiles::getCurrent();
    game.add("profile", Json(profile ? profile->name + " (" + profiles::getModeName(profile->mode) + ")" : ""));
    game.add("mission_running", Json(state.missionRunning));
    game.add("map", Json(state.map));
    game.add("map_area", Json(state.mapArea));
    game.add("mission", Json(state.mission));
    game.add("busy", Json(state.busy));
    game.add("story_progress", Json(state.storyProgress));
    game.add("level_cap", Json(static_cast<uint32_t>(state.levelCap)));
    Json clock = Json::array();
    for (const uint32_t value : state.clock) {
        clock.items.emplace_back(value);
    }
    game.add("clock", std::move(clock));
    Json party = Json::array();
    for (const int id : state.party) {
        party.items.emplace_back(static_cast<double>(id));
    }
    game.add("party", std::move(party));
    const auto toArray = [](const std::vector<float>& values) {
        Json array = Json::array();
        for (const float value : values) {
            array.items.emplace_back(static_cast<double>(value));
        }
        return array;
    };
    Json members = Json::array();
    for (const MemberState& memberState : state.members) {
        Json position = Json::array();
        for (const float value : memberState.position) {
            position.items.emplace_back(static_cast<double>(value));
        }
        Json member = Json::object();
        member.add("id", Json(static_cast<double>(memberState.id)));
        member.add("position", std::move(position));
        member.add("target", Json(memberState.target));
        member.add("target_position", toArray(memberState.targetPosition));
        member.add("hp", Json(static_cast<double>(memberState.hp)));
        member.add("hp_ratio", Json(static_cast<double>(memberState.hpRatio)));
        member.add("action", Json(static_cast<double>(memberState.action)));
        member.add("current_art", Json(memberState.currentArt));
        member.add("orbs", Json(static_cast<double>(memberState.orbs)));
        member.add("come_to_me", Json(memberState.comeToMe));
        member.add("order_target", Json(memberState.orderTarget));
        member.add("in_battle", Json(memberState.isInBattle));
        member.add("held_status", Json(memberState.heldStatus));
        Json statuses = Json::array();
        for (const int id : memberState.statuses) {
            statuses.items.emplace_back(static_cast<double>(id));
        }
        member.add("statuses", std::move(statuses));
        Json artsCursor = Json::array();
        for (const int value : memberState.artsCursor) {
            artsCursor.items.emplace_back(static_cast<double>(value));
        }
        member.add("arts_cursor", std::move(artsCursor));
        Json equipment = Json::array();
        for (const int item : memberState.equipment) {
            equipment.items.emplace_back(static_cast<double>(item));
        }
        member.add("equipment", std::move(equipment));
        member.add("arts_points", Json(static_cast<double>(memberState.artsPoints)));
        member.add("level", Json(static_cast<double>(memberState.level)));
        member.add("exp", Json(memberState.exp));
        member.add("reserve_exp", Json(memberState.reserveExp));
        member.add("max_hp", Json(static_cast<double>(memberState.maxHp)));
        member.add("strength", Json(static_cast<double>(memberState.strength)));
        member.add("skill_points", Json(static_cast<double>(memberState.skillPoints)));
        for (const auto& [name, values] : {std::pair("arts", &memberState.artsLevels), std::pair("links", &memberState.links)}) {
            Json list = Json::array();
            for (const int value : *values) {
                list.items.emplace_back(static_cast<double>(value));
            }
            member.add(name, std::move(list));
        }
        Json partRes = Json::array();
        for (const uint32_t token : memberState.partRes) {
            partRes.items.emplace_back(static_cast<double>(token));
        }
        member.add("part_res", std::move(partRes));
        Json equipRows = Json::array();
        for (const uint16_t row : memberState.equipRows) {
            equipRows.items.emplace_back(static_cast<double>(row));
        }
        member.add("equip_rows", std::move(equipRows));
        members.items.push_back(std::move(member));
    }
    game.add("members", std::move(members));
    game.add("cameras", toArray(state.cameras));
    game.add("camera_lock", toArray({state.cameraLock.begin(), state.cameraLock.end()}));
    game.add("gambits", Json(state.gambitsJson));
    game.add("bestiary", Json(state.bestiaryJson));
    {
        Json ac = Json::object();
        ac.add("total", Json(static_cast<double>(state.artCancel.totalCancels)));
        ac.add("timed", Json(static_cast<double>(state.artCancel.timedCancels)));
        ac.add("art_to_art", Json(static_cast<double>(state.artCancel.artToArtCancels)));
        ac.add("leader_hit_resolved", Json(state.artCancel.leaderHitResolved));
        ac.add("leader_frames_since_hit", Json(static_cast<double>(state.artCancel.leaderFramesSinceHit)));
        Json skills = Json::array();
        for (uint16_t id : state.artCancel.customSkills) {
            skills.items.emplace_back(static_cast<double>(id));
        }
        ac.add("custom_skills", std::move(skills));
        game.add("art_cancel", std::move(ac));
    }
    {
        Json hs = Json::object();
        hs.add("total", Json(static_cast<double>(state.hitstop.totalTriggers)));
        hs.add("active_count", Json(static_cast<double>(state.hitstop.activeCount)));
        hs.add("leader_active", Json(state.hitstop.leaderActive));
        hs.add("leader_remaining", Json(static_cast<double>(state.hitstop.leaderRemaining)));
        hs.add("last_attacker_seconds", Json(static_cast<double>(state.hitstop.lastAttackerSeconds)));
        hs.add("last_target_seconds", Json(static_cast<double>(state.hitstop.lastTargetSeconds)));
        game.add("hitstop", std::move(hs));
    }
    {
        Json hooks = Json::object();
        hooks.add("hits", Json(static_cast<double>(state.battleHooks.hits)));
        hooks.add("kills", Json(static_cast<double>(state.battleHooks.kills)));
        hooks.add("last_killer", Json(static_cast<double>(state.battleHooks.lastKiller)));
        hooks.add("ticks", Json(static_cast<double>(state.battleHooks.ticks)));
        game.add("battle_hooks", std::move(hooks));
    }
    {
        Json bdat = Json::object();
        bdat.add("BTL_skilllist", Json(static_cast<double>(state.bdatRows.skillList)));
        bdat.add("BTL_bufflist", Json(static_cast<double>(state.bdatRows.buffList)));
        bdat.add("BTL_pclist", Json(static_cast<double>(state.bdatRows.pcList)));
        bdat.add("BTL_enelist", Json(static_cast<double>(state.bdatRows.eneList)));
        bdat.add("BTL_growlist", Json(static_cast<double>(state.bdatRows.growList)));
        bdat.add("ITM_itemlist", Json(static_cast<double>(state.bdatRows.itemList)));
        game.add("bdat_rows", std::move(bdat));
    }
    {
        Json hashes = Json::object();
        hashes.add("BTL_skilllist", Json(state.bdatHashes.skillList));
        hashes.add("BTL_bufflist", Json(state.bdatHashes.buffList));
        hashes.add("BTL_pclist", Json(state.bdatHashes.pcList));
        hashes.add("BTL_enelist", Json(state.bdatHashes.eneList));
        hashes.add("BTL_growlist", Json(state.bdatHashes.growList));
        hashes.add("ITM_itemlist", Json(state.bdatHashes.itemList));
        game.add("bdat_hashes", std::move(hashes));
    }
    game.add("improved_ai_decisions", Json(static_cast<double>(state.improvedAiDecisions)));
    {
        Json ea = Json::object();
        Json skills = Json::array();
        for (uint16_t id : state.elementalAuto.customSkills) {
            skills.items.emplace_back(static_cast<double>(id));
        }
        ea.add("custom_skills", std::move(skills));
        ea.add("leader_element", Json(static_cast<double>(state.elementalAuto.leaderElement)));
        ea.add("leader_conversion", Json(static_cast<double>(state.elementalAuto.leaderConversion)));
        ea.add("hits_applied", Json(static_cast<double>(state.elementalAuto.hitsApplied)));
        ea.add("last_element", Json(static_cast<double>(state.elementalAuto.lastElement)));
        ea.add("last_conversion", Json(static_cast<double>(state.elementalAuto.lastConversion)));
        ea.add("last_applied_damage", Json(static_cast<double>(state.elementalAuto.lastAppliedDamage)));
        ea.add("last_damage_rate_delta", Json(static_cast<double>(state.elementalAuto.lastDamageRateDelta)));
        game.add("elemental_auto", std::move(ea));
    }
    {
        Json cr = Json::object();
        cr.add("pc_def_rolls", Json(static_cast<double>(state.combatRebalance.pcDefRolls)));
        cr.add("pc_last_atk", Json(static_cast<double>(state.combatRebalance.pcLastAtk)));
        cr.add("pc_last_def", Json(static_cast<double>(state.combatRebalance.pcLastDef)));
        cr.add("pc_last_level", Json(static_cast<double>(state.combatRebalance.pcLastLevel)));
        cr.add("pc_last_effective_atk", Json(static_cast<double>(state.combatRebalance.pcLastEffectiveAtk)));
        cr.add("pc_evade_rolls", Json(static_cast<double>(state.combatRebalance.pcEvadeRolls)));
        cr.add("pc_last_evade_rate", Json(static_cast<double>(state.combatRebalance.pcLastEvadeRate)));
        cr.add("pc_last_entropy", Json(static_cast<double>(state.combatRebalance.pcLastEntropy)));
        cr.add("pc_attack_rolls", Json(static_cast<double>(state.combatRebalance.pcAttackRolls)));
        cr.add("pc_last_attack_miss_rate", Json(static_cast<double>(state.combatRebalance.pcLastAttackMissRate)));
        cr.add("pc_last_attack_attacker_level", Json(static_cast<double>(state.combatRebalance.pcLastAttackAttackerLevel)));
        cr.add("pc_last_attack_target_level", Json(static_cast<double>(state.combatRebalance.pcLastAttackTargetLevel)));
        cr.add("night_vision_crit_rolls", Json(static_cast<double>(state.combatRebalance.nightVisionCritRolls)));
        cr.add("last_night_vision_crit_bonus", Json(static_cast<double>(state.combatRebalance.lastNightVisionCritBonus)));
        cr.add("precalc_entropy_commits", Json(static_cast<double>(state.combatRebalance.precalcEntropyCommits)));
        game.add("combat_rebalance", std::move(cr));
    }
    game.add("palette_arts", toArray({state.paletteArts.begin(), state.paletteArts.end()}));
    game.add("vision", toArray({state.vision.begin(), state.vision.end()}));
    game.add("vision_shown", Json(state.visionShown));
    game.add("chance_arts", toArray({state.chanceArts.begin(), state.chanceArts.end()}));
    game.add("river_currents", toArray(state.riverCurrents));
    game.add("indoors", toArray({state.indoors.begin(), state.indoors.end()}));
    game.add("nearest_enemy", toArray(state.nearestEnemy));
    game.add("nearest_enemy_row", Json(static_cast<double>(state.nearestEnemyRow)));
    game.add("nearest_npc", toArray(state.nearestNpc));
    Json people = Json::array();
    for (const PersonState& personState : state.people) {
        Json person = Json::object();
        person.add("row", Json(static_cast<double>(personState.row)));
        person.add("service", Json(personState.service));
        person.add("position", toArray({std::begin(personState.position), std::end(personState.position)}));
        people.items.push_back(std::move(person));
    }
    game.add("people", std::move(people));
    Json talks = Json::array();
    for (const TalkState& talkState : state.talks) {
        Json talk = Json::object();
        talk.add("player", Json(static_cast<double>(talkState.player)));
        talk.add("waiting", Json(talkState.isWaiting));
        talks.items.push_back(std::move(talk));
    }
    game.add("talks", std::move(talks));
    Json windows = Json::array();
    for (const WindowState& windowState : state.windows) {
        Json entry = Json::object();
        entry.add("name", Json(windowState.name));
        entry.add("player", Json(static_cast<double>(windowState.player)));
        entry.add("cursor", Json(windowState.cursor));
        windows.items.push_back(std::move(entry));
    }
    game.add("windows", std::move(windows));
    Json previews = Json::array();
    for (const LevelPreviewState& previewState : state.levelPreviews) {
        Json entry = Json::object();
        entry.add("player", Json(static_cast<double>(previewState.player)));
        entry.add("character", Json(static_cast<double>(previewState.character)));
        entry.add("level", Json(static_cast<double>(previewState.level)));
        entry.add("max_hp", Json(static_cast<double>(previewState.maxHp)));
        entry.add("strength", Json(static_cast<double>(previewState.strength)));
        previews.items.push_back(std::move(entry));
    }
    game.add("level_previews", std::move(previews));
    Json timeAttack = Json::object();
    timeAttack.add("phase", Json(state.timeAttack.phase));
    timeAttack.add("portal", Json(state.timeAttack.isPortalThere));
    timeAttack.add("can_use_portal", Json(state.timeAttack.canUsePortal));
    timeAttack.add("wave", Json(static_cast<double>(state.timeAttack.wave)));
    timeAttack.add("frames", Json(state.timeAttack.frames));
    Json timeAttackResult = Json::array();
    for (const uint32_t value : state.timeAttack.result) {
        timeAttackResult.items.push_back(Json(value));
    }
    timeAttack.add("result", std::move(timeAttackResult));
    game.add("time_attack", std::move(timeAttack));
    Json voices = Json::array();
    for (const std::string& voice : state.voices) {
        voices.items.push_back(Json(voice));
    }
    game.add("voices", std::move(voices));
    game.add("money", Json(state.money));
    Json items = Json::object();
    for (const ItemState& item : state.items) {
        items.add(std::to_string(item.id), Json(item.count));
    }
    game.add("items", std::move(items));
    game.add("cutscene", Json(state.cutscene));
    game.add("cutscene_frame", Json(state.cutsceneFrame));
    game.add("cutscene_step", Json(state.cutsceneStep));
    game.add("cutscene_step_frame", Json(state.cutsceneStepFrame));
    game.add("black", Json(state.black));
    game.add("fast_loading", Json(state.fastLoading));
    game.add("field_map", Json(state.fieldMap));
    game.add("field_area", Json(state.fieldArea));
    game.add("enemies", Json(state.enemies));
    game.add("enemies_ready", Json(state.enemiesReady));
    game.add("npcs_ready", Json(state.npcsReady));
    game.add("in_battle", Json(state.inBattle));
    game.add("party_gauge", Json(static_cast<double>(state.partyGauge)));
    Json chain = Json::object();
    chain.add("running", Json(state.isChainRunning));
    chain.add("selecting", Json(state.isChainSelecting));
    chain.add("ready", Json(static_cast<double>(state.chainReady)));
    chain.add("member", Json(static_cast<double>(state.chainMember)));
    chain.add("links", Json(static_cast<double>(state.chainLinks)));
    chain.add("multiplier", Json(static_cast<double>(state.chainMultiplier)));
    chain.add("damage", Json(static_cast<double>(state.chainDamage)));
    chain.add("counter", Json(state.chainCounter));
    chain.add("prompts", Json(static_cast<double>(state.chainPrompts)));
    chain.add("prompt_state", Json(static_cast<double>(state.chainPromptState)));
    chain.add("prompt_frame", Json(static_cast<double>(state.chainPromptFrame)));
    const auto toObject = [](const std::vector<std::pair<std::string, int>>& rows) {
        Json object = Json::object();
        for (const auto& [name, points] : rows) {
            object.add(name.c_str(), Json(static_cast<double>(points)));
        }
        return object;
    };
    chain.add("bonuses", toObject(state.chainBonuses));
    chain.add("gains", toObject(state.chainGains));
    chain.add("chance", Json(static_cast<double>(state.chainChance)));
    chain.add("saved", Json(state.isChainSaved));
    game.add("chain", std::move(chain));
    game.add("target_hp", Json(static_cast<double>(state.targetHp)));
    Json targetStatuses = Json::array();
    for (const GameState::TargetStatus& status : state.targetStatuses) {
        Json st = Json::object();
        st.add("id", Json(static_cast<double>(status.id)));
        st.add("time_left", Json(static_cast<double>(status.timeLeft)));
        st.add("value", Json(static_cast<double>(status.value)));
        targetStatuses.items.push_back(std::move(st));
    }
    game.add("target_statuses", std::move(targetStatuses));
    Json icons = Json::object();
    icons.add("detailed", Json(state.hasDetailedIcons));
    icons.add("mark", Json(state.targetMark));
    icons.add("mark_ring", Json(static_cast<double>(state.targetMarkRing)));
    icons.add("ring", Json(static_cast<double>(state.targetRing)));
    icons.add("target_buffs", toArray({state.targetBuffIcons.begin(), state.targetBuffIcons.end()}));
    icons.add("target_debuffs", toArray({state.targetDebuffIcons.begin(), state.targetDebuffIcons.end()}));
    icons.add("leader_buffs", toArray({state.leaderBuffIcons.begin(), state.leaderBuffIcons.end()}));
    icons.add("leader_debuffs", toArray({state.leaderDebuffIcons.begin(), state.leaderDebuffIcons.end()}));
    icons.add("leader_held", Json(static_cast<double>(state.leaderHeldLeft)));
    game.add("status_icons", std::move(icons));
    Json nameplate = Json::object();
    nameplate.add("enabled", Json(state.hasTopEnemyNameplate));
    Json halves = Json::array();
    for (const auto& h : state.nameplateHalves) {
        Json item = Json::object();
        item.add("shown", Json(h.shown));
        item.add("target_id", Json(h.targetId));
        item.add("drew_mark", Json(h.drewMark));
        halves.items.push_back(std::move(item));
    }
    nameplate.add("halves", std::move(halves));
    game.add("nameplate", std::move(nameplate));
    Json freeMemory = Json::array();
    for (const uint32_t size : state.freeMemory) {
        freeMemory.items.push_back(Json(size));
    }
    game.add("free_memory", std::move(freeMemory));
    game.add("stray_effect_files", Json(state.strayEffectFiles));

    Json result = Json::object();
    result.add("frame", Json(s_frame));
    result.add("copy_count", Json(s_copyCount));
    result.add("delayed_reads", Json(fs::getDelayedReads()));
    result.add("black", Json(s_black));
    result.add("ui_open", Json(ui::isOpen()));
    result.add("ui_frames", Json(static_cast<double>(ui::getFrameCount())));
    result.add("draw_buffers", Json(aurora_host::getDrawBufferShare()));
    result.add("window", std::move(window));
    result.add("game", std::move(game));
    const recording::Status status = recording::getStatus();
    Json video = Json::object();
    video.add("state", Json(std::string(status.state == recording::State::Recording ? "recording"
                                        : status.state == recording::State::Saving  ? "saving"
                                                                                    : "idle")));
    video.add("path", Json(status.path));
    video.add("error", Json(status.error));
    video.add("width", Json(status.width));
    video.add("height", Json(status.height));
    video.add("seconds", Json(status.seconds));
    video.add("pictures", Json(status.pictures));
    video.add("lost", Json(status.dropped));
    video.add("lost_audio", Json(status.droppedAudio));
    video.add("bytes", Json(static_cast<double>(status.fileSize)));
    result.add("recording", std::move(video));
    return result;
}

Json toJson(const std::vector<timings::Row>& rows) {
    Json result = Json::object();
    for (const timings::Row& row : rows) {
        result.add(row.name.c_str(), Json(row.ms));
    }
    return result;
}

Json getTimings() {
    const timings::Report report = timings::take(timings::Reader::Test);
    Json result = Json::object();
    result.add("pictures", Json(static_cast<double>(report.pictures)));
    result.add("picture_ms", Json(report.pictureMs));
    result.add("cpu", toJson(report.cpu));
    result.add("render_thread_ms", Json(report.renderThreadMs));
    result.add("has_gpu", Json(report.hasGpu));
    result.add("gpu_ms", Json(report.gpuMs));
    result.add("gpu", toJson(report.gpu));
    result.add("draw_buffers", Json(aurora_host::takeDrawBufferPeak()));
    return result;
}

void releaseInput() {
    for (int player = 0; player < input_aurora::kPlayers; player++) {
        input_aurora::setOverride(player, nullptr);
    }
}

void disconnect() {
    timings::setWanted(timings::Reader::Test, false);
    fs::setReadDelay(0);
    s_forceRender = false;
    if (s_activity == Activity::Screenshot && s_capture == CaptureStep::Started) {
        s_hostCalls.cancelCapture();
    }
    if (s_activity == Activity::Jump) {
        s_game.cancelJump();
    } else if (s_activity == Activity::LoadSave) {
        s_game.cancelLoad();
    }
    if (s_isRecording) {
        aurora_host::stopRecording();
        s_isRecording = false;
    }
    s_activity = Activity::None;
    input_aurora::clearOverrides();
    if (s_client != kNoSocket) {
        closeSocket(s_client);
        s_client = kNoSocket;
        // The game of a test run that was killed would go on for ever
        const char* quits = std::getenv("MONADO_TEST_RPC_QUIT");
        s_quit = s_quit || (quits != nullptr && quits[0] == '1');
    }
    s_received.clear();
}

// With the state, unless the request made no sense. An empty `error` stands for success.
// `extra`: what only this command answers, under that name
void reply(const std::string& error, bool withState = true, const char* name = nullptr, const Json* extra = nullptr) {
    Json result = Json::object();
    result.add("ok", Json(error.empty()));
    if (extra != nullptr) {
        result.add(name, *extra);
    }
    if (!error.empty()) {
        result.add("error", Json(error));
    }
    if (s_hasId) {
        result.add("id", s_id);
    }
    if (withState) {
        Json state = getState();
        for (auto& member : state.members) {
            result.members.push_back(std::move(member));
        }
    }
    std::string text;
    writeJson(text, result);
    text += '\n';
    if (!sendAll(text)) {
        disconnect();
    }
}

void finish(const std::string& error) {
    s_activity = Activity::None;
    // Lets go with the next frame, unless another step comes before it. So a button can stay down over
    // several steps.
    releaseInput();
    reply(error);
}

bool isEqual(const Json& a, const Json& b) {
    if (a.type != b.type) {
        return false;
    }
    switch (a.type) {
    case Json::Type::Null:
        return true;
    case Json::Type::Bool:
        return a.boolean == b.boolean;
    case Json::Type::Number:
        return a.number == b.number;
    case Json::Type::String:
        return a.string == b.string;
    case Json::Type::Array:
        if (a.items.size() != b.items.size()) {
            return false;
        }
        for (size_t i = 0; i < a.items.size(); i++) {
            if (!isEqual(a.items[i], b.items[i])) {
                return false;
            }
        }
        return true;
    case Json::Type::Object:
        return false; // conditions have none
    }
    return false;
}

// `path` is like "game.map"
const Json* findValue(const Json& state, std::string_view path) {
    const Json* value = &state;
    while (value != nullptr && !path.empty()) {
        const size_t end = std::min(path.find('.'), path.size());
        value = value->find(path.substr(0, end));
        path.remove_prefix(std::min(end + 1, path.size()));
    }
    return value;
}

// Whether `value` meets a condition, which is a value or an object like {"ge": 1, "lt": 5}.
bool isMet(const Json& value, const Json& condition, std::string& error) {
    if (condition.type != Json::Type::Object) {
        return isEqual(value, condition);
    }
    if (condition.members.empty()) {
        error = "empty condition";
        return false;
    }
    bool met = true;
    for (const auto& [name, operand] : condition.members) {
        if (name == "eq" || name == "ne") {
            met = met && isEqual(value, operand) == (name == "eq");
            continue;
        }
        const bool isOrder = name == "lt" || name == "le" || name == "gt" || name == "ge";
        if (!isOrder || value.type != Json::Type::Number || operand.type != Json::Type::Number) {
            error = "cannot compare with '" + name + "'";
            return false;
        }
        const double a = value.number, b = operand.number;
        met = met && (name == "lt" ? a < b : name == "le" ? a <= b : name == "gt" ? a > b : a >= b);
    }
    return met;
}

bool areAllMet(const Json& until, std::string& error) {
    const Json state = getState();
    bool met = true;
    for (const auto& [path, condition] : until.members) {
        const Json* value = findValue(state, path);
        if (value == nullptr) {
            error = "the state has no '" + path + "'";
            return false;
        }
        met = isMet(*value, condition, error) && met;
        if (!error.empty()) {
            return false;
        }
    }
    return met;
}

bool readFrames(const Json& request, const char* name, uint32_t preset, uint32_t& out,
                std::string& error) {
    const Json* value = request.find(name);
    if (value == nullptr) {
        out = preset;
        return true;
    }
    if (value->type != Json::Type::Number || value->number != std::floor(value->number) ||
        value->number < 1 || value->number > kMaxFrames) {
        error = std::string(name) + " has to be a whole number from 1 to " + std::to_string(kMaxFrames);
        return false;
    }
    out = static_cast<uint32_t>(value->number);
    return true;
}

bool readStick(const Json& request, const char* name, float (&out)[2], std::string& error) {
    const Json* value = request.find(name);
    if (value == nullptr) {
        return true;
    }
    bool valid = value->type == Json::Type::Array && value->items.size() == 2;
    for (size_t i = 0; valid && i < 2; i++) {
        const Json& axis = value->items[i];
        valid = axis.type == Json::Type::Number && std::abs(axis.number) <= 1.0;
        out[i] = static_cast<float>(axis.number);
    }
    if (!valid) {
        error = std::string(name) + " has to be [x, y], each from -1 to 1";
    }
    return valid;
}

bool readInput(const Json& request, input_aurora::Override& out, std::string& error) {
    if (const Json* buttons = request.find("buttons")) {
        if (buttons->type != Json::Type::Array) {
            error = "buttons has to be an array";
            return false;
        }
        for (const Json& button : buttons->items) {
            if (button.type != Json::Type::String || !input_aurora::isButton(button.string)) {
                error = "unknown button '" + button.string + "'";
                return false;
            }
            out.buttons.push_back(button.string);
        }
    }
    if (const Json* device = request.find("device")) {
        using config::ButtonPrompts;
        out.device = device->string == "xbox"          ? ButtonPrompts::Xbox
                     : device->string == "playstation" ? ButtonPrompts::PlayStation
                     : device->string == "switch"      ? ButtonPrompts::Switch
                     : device->string == "keyboard"    ? ButtonPrompts::Keyboard
                                                       : ButtonPrompts::Automatic;
        if (out.device == ButtonPrompts::Automatic) {
            error = "device has to be xbox, playstation, switch or keyboard";
            return false;
        }
    }
    if (const Json* connected = request.find("connected")) {
        out.connected = connected->type != Json::Type::Bool || connected->boolean;
    }
    return readStick(request, "lstick", out.leftStick, error) &&
           readStick(request, "rstick", out.rightStick, error);
}

// The story has less than 1000 steps. The game keeps the number in 16 bits.
constexpr uint32_t kMaxStoryProgress = 999;

bool isWhole(const Json& value, double min, double max) {
    return value.type == Json::Type::Number && value.number == std::floor(value.number) &&
           value.number >= min && value.number <= max;
}

// position: [x, y, z]
bool readPosition(const Json& request, float (&out)[3], std::string& error) {
    constexpr double kFar = 100000.0;
    const Json* position = request.find("position");
    bool valid = position != nullptr && position->type == Json::Type::Array && position->items.size() == 3;
    for (size_t i = 0; valid && i < 3; i++) {
        const Json& value = position->items[i];
        valid = value.type == Json::Type::Number && std::abs(value.number) <= kFar;
        out[i] = static_cast<float>(value.number);
    }
    if (!valid) {
        error = "position has to be [x, y, z]";
    }
    return valid;
}

// Commands for what scripts and people do in a real game. False if `command` is none of them.
bool prepareGame(const std::string& command, const Json& request, std::string& error) {
    const bool isGift = command == "give", isWindow = command == "open_window";
    const bool isPlacing = command == "place_member", isHp = command == "set_hp";
    const bool isStatus = command == "set_status", isLearning = command == "learn_arts";
    const bool isLockoutTag = command == "set_lockout_tag";
    const bool isWeapon = command == "equip_weapon", isForeseeing = command == "foresee_all", isGauge = command == "fill_talent_gauge";
    const bool isPartyGauge = command == "set_party_gauge", isChainRoll = command == "set_chain_roll";
    const bool isVision = command == "change_vision", isEnemyChain = command == "start_enemy_chain";
    if (!isGift && !isWindow && !isPlacing && !isHp && !isStatus && !isLockoutTag && !isLearning && !isWeapon && !isForeseeing && !isGauge && !isPartyGauge && !isChainRoll && !isVision && !isEnemyChain && command != "skip_tutorials") {
        return false;
    }
    if (s_game.openWindow == nullptr) {
        error = "the game has not started";
    } else if (isPlacing) {
        const Json* member = request.find("member");
        float position[3] = {};
        if (member == nullptr || !isWhole(*member, 0, 2)) {
            error = "member has to be 0, 1 or 2";
        } else if (readPosition(request, position, error)) {
            error = s_game.placeMember(static_cast<int>(member->number), position);
        }
    } else if (isHp) {
        const Json* of = request.find("of");
        const Json* value = request.find("value");
        const bool ofEnemies = of != nullptr && of->type == Json::Type::String && of->string == "enemies";
        const bool ofParty = of != nullptr && of->type == Json::Type::String && of->string == "party";
        if ((!ofEnemies && !ofParty) || value == nullptr || !isWhole(*value, 0, 999999)) {
            error = "set_hp needs of, which is enemies or party, and a value from 0 to 999999";
        } else {
            error = s_game.setHp(ofEnemies, static_cast<int>(value->number));
        }
    } else if (isStatus) {
        const Json* status = request.find("status");
        const Json* seconds = request.find("seconds");
        const Json* target = request.find("target");
        const Json* value = request.find("value");
        const Json* interval = request.find("interval");
        const Json* giver = request.find("giver");
        const Json* viaEvent = request.find("via_event");
        const bool toLeader = target != nullptr && target->type == Json::Type::String && target->string == "leader";
        const bool badTarget = target != nullptr && (target->type != Json::Type::String ||
                                                     (target->string != "enemy" && target->string != "leader"));
        if (status == nullptr || !isWhole(*status, 1, 511) || seconds == nullptr || !isWhole(*seconds, 1, 600) ||
            badTarget || (value != nullptr && !isWhole(*value, -99999, 99999))) {
            error = "set_status needs a status from 1 to 511, seconds from 1 to 600, optional target (enemy or leader) and value";
        } else if ((interval != nullptr && !isWhole(*interval, 1, 600)) || (giver != nullptr && !isWhole(*giver, 0, 2))) {
            error = "set_status takes an interval from 1 to 600 and a giver from 0 to 2";
        } else {
            const bool useEvent = viaEvent != nullptr && viaEvent->type == Json::Type::Bool && viaEvent->boolean;
            error = s_game.setStatus(static_cast<int>(status->number), static_cast<int>(seconds->number), toLeader,
                                     value != nullptr ? static_cast<int>(value->number) : 0,
                                     interval != nullptr ? static_cast<int>(interval->number) : 0,
                                     giver != nullptr ? static_cast<int>(giver->number) : 0,
                                     useEvent);
        }
    } else if (command == "set_lockout_tag") {
        const Json* tag = request.find("tag");
        if (tag == nullptr || tag->type != Json::Type::String) {
            error = "set_lockout_tag needs tag (auto, none, elite, or boss)";
        } else {
            error = s_game.setLockoutTag(tag->string);
        }
    } else if (isGauge) {
        error = s_game.fillTalentGauge();
    } else if (isEnemyChain) {
        error = s_game.startEnemyChain();
    } else if (isPartyGauge) {
        const Json* value = request.find("value");
        if (value == nullptr || !isWhole(*value, 0, 300)) {
            error = "set_party_gauge needs a value from 0 to 300";
        } else {
            error = s_game.setPartyGauge(static_cast<int>(value->number));
        }
    } else if (isChainRoll) {
        const Json* success = request.find("success");
        if (success == nullptr || success->type != Json::Type::Bool) {
            error = "set_chain_roll needs success, true or false";
        } else {
            error = s_game.setChainRoll(success->boolean);
        }
    } else if (isVision) {
        const Json* talentArt = request.find("talent_art");
        const Json* physical = request.find("physical");
        if (talentArt == nullptr || talentArt->type != Json::Type::Bool || physical == nullptr || physical->type != Json::Type::Bool) {
            error = "change_vision needs talent_art and physical, true or false";
        } else {
            error = s_game.changeVision(talentArt->boolean, physical->boolean);
        }
    } else if (isLearning) {
        const Json* arts = request.find("arts");
        const Json* level = request.find("level");
        std::vector<int> ids;
        if (arts != nullptr && arts->type == Json::Type::Array) {
            for (const Json& art : arts->items) {
                if (isWhole(art, 1, 255)) ids.push_back(static_cast<int>(art.number));
            }
        }
        if (ids.empty() || ids.size() != arts->items.size()) {
            error = "learn_arts needs arts, a list of numbers from 1 to 255";
        } else if (level != nullptr && !isWhole(*level, 1, 12)) {
            error = "the level of learn_arts has to be from 1 to 12";
        } else {
            error = s_game.learnArts(ids, level != nullptr ? static_cast<int>(level->number) : 0);
        }
    } else if (isWeapon) {
        const Json* type = request.find("type");
        const Json* damage = request.find("damage");
        if (type == nullptr || !isWhole(*type, 0, 255) || (damage != nullptr && !isWhole(*damage, 1, 9999))) {
            error = "equip_weapon needs a type from 0 to 255, and can have a damage from 1 to 9999";
        } else {
            error = s_game.equipWeapon(static_cast<int>(type->number), damage != nullptr ? static_cast<int>(damage->number) : 0);
        }
    } else if (isForeseeing) {
        const Json* value = request.find("value");
        if (value == nullptr || value->type != Json::Type::Bool) {
            error = "value has to be true or false";
        } else {
            error = s_game.foreseeAll(value->boolean);
        }
    } else if (isGift) {
        const Json* money = request.find("money");
        const Json* item = request.find("item");
        const Json* count = request.find("count");
        const Json* quest = request.find("quest");
        const Json* arts = request.find("arts_points");
        const Json* skills = request.find("skill_points");
        const Json* exp = request.find("exp");
        const Json* hpGem = request.find("hp_gem");
        const Json* weaponGem = request.find("weapon_gem");
        const bool isPoints = arts != nullptr || skills != nullptr;
        if (isPoints + (exp != nullptr) + (hpGem != nullptr) + (weaponGem != nullptr) + (money != nullptr) + (item != nullptr) + (quest != nullptr) != 1) {
            error = "give needs money, an item, a quest, EXP, a gem or points";
        } else if (isPoints) {
            if ((arts != nullptr && !isWhole(*arts, 0, 99999)) || (skills != nullptr && !isWhole(*skills, 0, 999))) {
                error = "arts_points has to be a whole number up to 99999, and skill_points one up to 999";
            } else {
                error = s_game.givePoints(arts != nullptr ? static_cast<int>(arts->number) : -1,
                                          skills != nullptr ? static_cast<int>(skills->number) : -1);
            }
        } else if (hpGem != nullptr) {
            if (!isWhole(*hpGem, 1, 100)) {
                error = "hp_gem has to be a whole number from 1 to 100";
            } else {
                error = s_game.giveHpGem(static_cast<int>(hpGem->number));
            }
        } else if (weaponGem != nullptr) {
            const Json* value = request.find("value");
            const Json* slot = request.find("slot");
            if (!isWhole(*weaponGem, 1, 4095)) {
                error = "weapon_gem has to be a skill id from 1 to 4095";
            } else if (value == nullptr || !isWhole(*value, 1, 999)) {
                error = "weapon_gem needs a value from 1 to 999";
            } else if (slot != nullptr && !isWhole(*slot, 0, 2)) {
                error = "slot has to be 0, 1, or 2";
            } else {
                error = s_game.giveWeaponGem(static_cast<uint16_t>(weaponGem->number),
                                             static_cast<int>(value->number),
                                             slot != nullptr ? static_cast<int>(slot->number) : 0);
            }
        } else if (exp != nullptr) {
            if (!isWhole(*exp, 1, 99999999)) {
                error = "exp has to be a whole number from 1 to 99999999";
            } else {
                error = s_game.giveExp(static_cast<uint32_t>(exp->number));
            }
        } else if (quest != nullptr) {
            const Json* finished = request.find("finished");
            if (!isWhole(*quest, 1, 999)) {
                error = "quest has to be a whole number from 1 to 999";
            } else if (finished != nullptr && finished->type != Json::Type::Bool) {
                error = "finished has to be true or false";
            } else {
                error = s_game.giveQuest(static_cast<uint32_t>(quest->number), finished != nullptr && finished->boolean);
            }
        } else if (money != nullptr) {
            if (!isWhole(*money, 1, 999999999)) {
                error = "money has to be a whole number from 1 to 999999999";
            } else {
                error = s_game.giveMoney(static_cast<uint32_t>(money->number));
            }
        } else if (!isWhole(*item, 1, 65535) || (count != nullptr && !isWhole(*count, 1, 99))) {
            error = "item has to be the number of an item, and count a whole number from 1 to 99";
        } else {
            error = s_game.giveItem(static_cast<uint32_t>(item->number),
                                    count != nullptr ? static_cast<uint32_t>(count->number) : 1);
        }
    } else if (isWindow) {
        const Json* window = request.find("window");
        const Json* entry = request.find("entry"); // "id" is that of the request
        const Json* player = request.find("player");
        if (window == nullptr || window->type != Json::Type::String) {
            error = "window has to be a string";
        } else if (entry != nullptr && !isWhole(*entry, 1, 999)) {
            error = "entry has to be a whole number from 1 to 999";
        } else if (player != nullptr && !isWhole(*player, 0, 2)) {
            error = "player has to be 0, 1 or 2";
        } else {
            WindowRequest wanted;
            wanted.window = window->string;
            wanted.entry = entry != nullptr ? static_cast<uint32_t>(entry->number) : 0;
            wanted.player = player != nullptr ? static_cast<int>(player->number) : -1;
            error = s_game.openWindow(wanted);
        }
    } else {
        error = s_game.skipTutorials();
    }
    return true;
}

// The commands that change the game at once. False if `command` is none of them.
bool changeGame(const std::string& command, const Json& request, std::string& error) {
    const bool isParty = command == "set_party", isStory = command == "set_story_progress";
    const bool isCutscene = command == "play_cutscene";
    if (command == "set_gambits") {
        const Json* resetFlag = request.find("reset");
        const Json* stateJson = request.find("state");
        const Json* chVal = request.find("char");
        const Json* slotVal = request.find("slot");
        const Json* rulesVal = request.find("rules");
        const Json* presetVal = request.find("preset");

        if (resetFlag != nullptr && resetFlag->type != Json::Type::Bool) {
            error = "set_gambits reset has to be a boolean";
            return true;
        }
        const bool isReset = (resetFlag != nullptr && resetFlag->boolean);
        const int modes = (isReset ? 1 : 0) + (stateJson != nullptr ? 1 : 0) + (chVal != nullptr ? 1 : 0);
        if (modes != 1) {
            error = "set_gambits needs exactly one of reset, state, or char";
            return true;
        }
        if ((isReset || stateJson != nullptr) &&
            (slotVal != nullptr || rulesVal != nullptr || presetVal != nullptr)) {
            error = "set_gambits reset/state cannot be combined with slot, rules, or preset";
            return true;
        }

        auto parseRuleArray = [&](const Json& arr, uint16_t charId, monado::gambits::CharacterConfig& out) -> bool {
            if (arr.type != Json::Type::Array) {
                error = "gambit rules must be an array of [enabled, cond1, action] or [enabled, cond1, action, cond2]";
                return false;
            }
            if (static_cast<int>(arr.items.size()) > monado::gambits::kMaxRules) {
                error = "set_gambits accepts at most 32 rules";
                return false;
            }
            monado::gambits::CharacterConfig cfg{};
            for (size_t i = 0; i < arr.items.size(); ++i) {
                const Json& row = arr.items[i];
                if (row.type != Json::Type::Array || (row.items.size() != 3 && row.items.size() != 4)) {
                    error = "each gambit rule must be [enabled, cond1, action] or [enabled, cond1, action, cond2]";
                    return false;
                }
                const Json& en = row.items[0];
                const Json& c1 = row.items[1];
                const Json& act = row.items[2];
                if (en.type != Json::Type::Bool && !isWhole(en, 0, 1)) {
                    error = "gambit rule enabled must be a bool or 0/1";
                    return false;
                }
                const bool enBool = (en.type == Json::Type::Bool) ? en.boolean : (en.number != 0);
                if (!isWhole(c1, 0, static_cast<int>(monado::gambits::Condition::Count) - 1) ||
                    !monado::gambits::isConditionValidForChar(charId,
                                                              static_cast<monado::gambits::Condition>(c1.number))) {
                    error = "gambit rule condition is invalid for this character";
                    return false;
                }
                if (!isWhole(act, 0, static_cast<int>(monado::gambits::Action::Count) - 1) ||
                    !monado::gambits::isActionValidForChar(charId,
                                                           static_cast<monado::gambits::Action>(act.number))) {
                    error = "gambit rule action is invalid for this character";
                    return false;
                }
                monado::gambits::Condition cond2 = monado::gambits::Condition::Always;
                if (row.items.size() == 4) {
                    const Json& c2 = row.items[3];
                    if (!isWhole(c2, 0, static_cast<int>(monado::gambits::Condition::Count) - 1) ||
                        !monado::gambits::isConditionValidForChar(charId,
                                                                  static_cast<monado::gambits::Condition>(c2.number))) {
                        error = "gambit rule condition2 is invalid for this character";
                        return false;
                    }
                    cond2 = static_cast<monado::gambits::Condition>(c2.number);
                }
                cfg.rules[i] = monado::gambits::Rule{enBool, static_cast<monado::gambits::Condition>(c1.number),
                                                     static_cast<monado::gambits::Action>(act.number), cond2};
            }
            out = cfg;
            return true;
        };

        if (isReset) {
            monado::gambits::reset();
            return true;
        }
        if (stateJson != nullptr) {
            if (stateJson->type != Json::Type::String) {
                error = "set_gambits state must be a JSON string";
                return true;
            }
            Json root;
            if (!JsonParser(stateJson->string).parse(root) || root.type != Json::Type::Object) {
                error = "set_gambits state is not valid JSON object";
                return true;
            }
            auto parsed = std::make_unique<monado::gambits::ActiveState>(monado::gambits::makeDefaultState());
            for (const auto& kv : root.members) {
                if (kv.first.size() != 1 || kv.first[0] < '1' || kv.first[0] > '8') {
                    error = "set_gambits state character key must be \"1\"..\"8\"";
                    return true;
                }
                const uint16_t ch = static_cast<uint16_t>(kv.first[0] - '0');
                if (kv.second.type != Json::Type::Object) {
                    error = "set_gambits state character entry must be an object";
                    return true;
                }
                for (const auto& field : kv.second.members) {
                    if (field.first == "a") {
                        if (!isWhole(field.second, 0, monado::gambits::kLoadoutCount - 1)) {
                            error = "set_gambits state active slot must be 0..8";
                            return true;
                        }
                        (*parsed)[ch].activeSlot = static_cast<uint8_t>(field.second.number);
                    } else if (field.first == "s") {
                        if (field.second.type != Json::Type::Array ||
                            static_cast<int>(field.second.items.size()) > monado::gambits::kEditableLoadoutCount) {
                            error = "set_gambits state slots must be an array of up to 8 loadouts";
                            return true;
                        }
                        const monado::gambits::CharacterConfig def = monado::gambits::makeDefaultForChar(ch);
                        for (size_t s = 0; s < field.second.items.size(); ++s) {
                            const Json& slotItem = field.second.items[s];
                            if (slotItem.type == Json::Type::Null) {
                                (*parsed)[ch].slots[s] = def;
                            } else if (!parseRuleArray(slotItem, ch, (*parsed)[ch].slots[s])) {
                                return true;
                            }
                        }
                    } else {
                        error = "set_gambits state has unknown field: " + field.first;
                        return true;
                    }
                }
            }
            monado::gambits::setActiveState(*parsed);
            return true;
        }

        if (!isWhole(*chVal, 1, 8)) {
            error = "set_gambits char must be 1..8";
            return true;
        }
        if (presetVal != nullptr && rulesVal != nullptr) {
            error = "set_gambits cannot combine preset and rules";
            return true;
        }
        const uint16_t charId = static_cast<uint16_t>(chVal->number);
        int slot = monado::gambits::getActiveLoadoutSlot(charId);
        if (slotVal != nullptr) {
            if (!isWhole(*slotVal, 0, monado::gambits::kLoadoutCount - 1)) {
                error = "set_gambits slot must be 0..8";
                return true;
            }
            slot = static_cast<int>(slotVal->number);
        } else if (rulesVal != nullptr || presetVal != nullptr) {
            slot = 1;
        }
        if ((rulesVal != nullptr || presetVal != nullptr) && monado::gambits::isReadOnlySlot(slot)) {
            error = "set_gambits cannot modify read-only Default slot 0";
            return true;
        }
        if (presetVal != nullptr) {
            if (!isWhole(*presetVal, 0, static_cast<int>(monado::gambits::Preset::Count) - 1)) {
                error = "set_gambits preset is out of range";
                return true;
            }
            const monado::gambits::CharacterConfig cfg =
                monado::gambits::makePreset(static_cast<monado::gambits::Preset>(presetVal->number), charId);
            for (const monado::gambits::Rule& r : cfg.rules) {
                if (!r.enabled) continue;
                if (!monado::gambits::isConditionValidForChar(charId, r.condition) ||
                    !monado::gambits::isConditionValidForChar(charId, r.condition2) ||
                    !monado::gambits::isActionValidForChar(charId, r.action)) {
                    error = "set_gambits preset is not valid for this character";
                    return true;
                }
            }
            monado::gambits::setLoadout(charId, slot, cfg);
        } else if (rulesVal != nullptr) {
            monado::gambits::CharacterConfig cfg{};
            if (!parseRuleArray(*rulesVal, charId, cfg)) {
                return true;
            }
            monado::gambits::setLoadout(charId, slot, cfg);
        }
        monado::gambits::setActiveLoadoutSlot(charId, slot);
        return true;
    }
    if (command == "open_tutorial") {
        const Json* id = request.find("tutorial");
        if (id == nullptr || !isWhole(*id, 1, 255)) {
            error = "tutorial has to be a whole number from 1 to 255";
        } else {
            error = s_game.openTutorial != nullptr ? s_game.openTutorial(static_cast<uint32_t>(id->number))
                                                   : "the game has not started";
        }
        return true;
    }
    if (command == "set_flag") {
        const Json* flag = request.find("flag");
        const Json* value = request.find("value");
        if (flag == nullptr || value == nullptr || !isWhole(*flag, 1, 65535) || !isWhole(*value, 0, 65535)) {
            error = "flag and value have to be whole numbers up to 65535";
        } else {
            error = s_game.setFlag != nullptr
                        ? s_game.setFlag(static_cast<uint32_t>(flag->number), static_cast<uint32_t>(value->number))
                        : "the game has not started";
        }
        return true;
    }
    if (command == "set_clock") {
        const Json* hour = request.find("hour");
        const Json* minute = request.find("minute");
        if (hour == nullptr || !isWhole(*hour, 0, 23)) {
            error = "hour has to be a whole number from 0 to 23";
        } else if (minute != nullptr && !isWhole(*minute, 0, 59)) {
            error = "minute has to be a whole number from 0 to 59";
        } else {
            error = s_game.setClock != nullptr
                        ? s_game.setClock(static_cast<int>(hour->number),
                                          minute != nullptr ? static_cast<int>(minute->number) : 0)
                        : "the game has not started";
        }
        return true;
    }
    if (!isParty && !isStory && !isCutscene) {
        return false;
    }
    const Json* value = request.find(isParty ? "members" : isStory ? "value" : "name");
    if (isParty) {
        std::vector<int> members;
        if (value == nullptr || value->type != Json::Type::Array) {
            error = "members has to be an array of characters";
            return true;
        }
        for (const Json& item : value->items) {
            if (!isWhole(item, 0, 100)) {
                error = "members has to be an array of characters, which are numbers from 1 to 8";
                return true;
            }
            members.push_back(static_cast<int>(item.number));
        }
        error = s_game.setParty != nullptr ? s_game.setParty(members) : "the game has not started";
    } else if (isStory) {
        if (value == nullptr || !isWhole(*value, 0, kMaxStoryProgress)) {
            error = "value has to be a whole number from 0 to " + std::to_string(kMaxStoryProgress);
            return true;
        }
        error = s_game.setStoryProgress != nullptr
                    ? s_game.setStoryProgress(static_cast<uint32_t>(value->number))
                    : "the game has not started";
    } else {
        if (value == nullptr || value->type != Json::Type::String) {
            error = "name has to be a string";
            return true;
        }
        error = s_game.playCutscene != nullptr ? s_game.playCutscene(value->string)
                                               : "the game has not started";
    }
    return true;
}

bool readNumber(const Json& value, double least, double most, double& out) {
    out = value.number;
    return value.type == Json::Type::Number && value.number >= least && value.number <= most;
}

bool readJump(const Json& request, Jump& out, std::string& error) {
    double number = 0.0;
    for (const auto& [name, target] : {std::pair{"map", &out.map}, std::pair{"area", &out.area}}) {
        const Json* value = request.find(name);
        if (value == nullptr || !readNumber(*value, 1, 99, number) || number != std::floor(number)) {
            error = std::string(name) + " has to be a whole number from 1 to 99";
            return false;
        }
        *target = static_cast<uint32_t>(number);
    }
    if (!readPosition(request, out.position, error)) {
        return false;
    }
    if (const Json* yaw = request.find("yaw")) {
        if (!readNumber(*yaw, -360, 360, number)) {
            error = "yaw has to be a number of degrees";
            return false;
        }
        out.yaw = static_cast<float>(number);
    }
    if (const Json* story = request.find("story_progress")) {
        if (!isWhole(*story, 0, kMaxStoryProgress)) {
            error = "story_progress has to be a whole number from 0 to " + std::to_string(kMaxStoryProgress);
            return false;
        }
        out.storyProgress = static_cast<int>(story->number);
    }
    return true;
}

void startActivity(Activity activity, uint32_t frames) {
    s_activity = activity;
    s_startFrame = s_frame;
    s_frames = frames;
}

void startRecording(const Json& request, std::string& error) {
    const Json* path = request.find("path");
    const Json* height = request.find("height");
    const Json* quality = request.find("quality");
    const Json* sound = request.find("sound");
    const std::string extension = ".mp4";
    // A file there is replaced, so not just any
    if (path == nullptr || path->type != Json::Type::String || path->string.size() <= extension.size() ||
        path->string.compare(path->string.size() - extension.size(), extension.size(), extension) != 0) {
        error = "path has to be a string that ends with .mp4";
        return;
    }
    double lines = 0;
    if (height != nullptr && !readNumber(*height, 64, 2304, lines)) {
        error = "height has to be a number from 64 to 2304";
        return;
    }
    if (quality != nullptr && (quality->type != Json::Type::String ||
                               (quality->string != "normal" && quality->string != "high"))) {
        error = "quality has to be normal or high";
        return;
    }
    if (sound != nullptr && sound->type != Json::Type::Bool) {
        error = "sound has to be true or false";
        return;
    }
    const bool high = quality != nullptr && quality->string == "high";
    error = aurora_host::startRecording(path->string, static_cast<int>(lines), quality != nullptr ? &high : nullptr,
                                        sound != nullptr && sound->boolean);
    if (error.empty()) {
        recording::awaitStart();
        error = recording::getStatus().error;
    }
}

void handle(const std::string& line) {
    s_hasId = false;
    Json request;
    if (!JsonParser(line).parse(request) || request.type != Json::Type::Object) {
        reply("not a JSON object", false);
        // A web page can make a browser send a request here, but not one that starts with JSON
        if (line.find_first_not_of(" \t") == std::string::npos ||
            line[line.find_first_not_of(" \t")] != '{') {
            disconnect();
        }
        return;
    }
    if (const Json* id = request.find("id")) {
        s_id = *id;
        s_hasId = true;
    }
    const Json* cmd = request.find("cmd");
    const std::string command = cmd != nullptr ? cmd->string : "";
    std::string error;
    uint32_t frames = 0;

    if (command == "state") {
        reply("");
    } else if (command == "step") {
        input_aurora::Override input;
        input_aurora::Override partnerInput;
        const Json* partner = request.find("player2");
        if (partner != nullptr && partner->type != Json::Type::Object) {
            error = "player2 has to be an object";
        } else if (readFrames(request, "frames", 1, frames, error) && readInput(request, input, error) &&
                   (partner == nullptr || readInput(*partner, partnerInput, error))) {
            input_aurora::setOverride(0, &input);
            input_aurora::setOverride(1, partner != nullptr ? &partnerInput : nullptr);
            startActivity(Activity::Step, frames);
        }
    } else if (command == "wait_until") {
        const Json* until = request.find("until");
        if (until == nullptr || until->type != Json::Type::Object || until->members.empty()) {
            error = "until has to be an object with conditions";
        } else if (readFrames(request, "timeout_frames", kDefaultWaitFrames, frames, error)) {
            if (areAllMet(*until, error)) {
                reply("");
            } else if (error.empty()) {
                s_until = *until;
                startActivity(Activity::WaitUntil, frames);
            }
        }
    } else if (command == "screenshot") {
        const Json* path = request.find("path");
        if (path == nullptr || path->type != Json::Type::String || path->string.empty()) {
            error = "path has to be a string";
        } else if (readFrames(request, "timeout_frames", kDefaultScreenshotFrames, frames, error)) {
            s_path = path->string;
            s_capture = CaptureStep::Wanted;
            startActivity(Activity::Screenshot, frames);
        }
    } else if (command == "record_start") {
        startRecording(request, error);
        if (error.empty()) {
            s_isRecording = true;
            reply("");
        }
    } else if (command == "record_stop") {
        if (recording::getStatus().state == recording::State::Recording) {
            aurora_host::holdRecording();
            startActivity(Activity::RecordStop, kMaxDrainFrames);
        } else if (!s_isRecording) {
            error = "nothing is recorded now";
        } else {
            // It has failed, or the player has ended it
            recording::awaitEnd();
            s_isRecording = false;
            const std::string failure = recording::getStatus().error;
            if (failure.empty()) {
                reply("");
            } else {
                error = "the recording failed: " + failure;
            }
        }
    } else if (command == "set_skip_render") {
        const Json* enabled = request.find("enabled");
        if (enabled == nullptr || enabled->type != Json::Type::Bool) {
            error = "enabled has to be true or false";
        } else {
            s_forceRender = !enabled->boolean;
            reply("");
        }
    } else if (command == "timings_start") {
        timings::setWanted(timings::Reader::Test, false); // starts anew
        timings::setWanted(timings::Reader::Test, true);
        aurora_host::takeDrawBufferPeak();
        reply("");
    } else if (command == "timings_stop") {
        if (!timings::isWanted(timings::Reader::Test)) {
            error = "nothing is measured now";
        } else {
            const Json measured = getTimings();
            timings::setWanted(timings::Reader::Test, false);
            reply("", true, "timings", &measured);
        }
    } else if (command == "type") {
        const Json* key = request.find("key");
        const Json* text = request.find("text");
        if ((key != nullptr) == (text != nullptr) || (key != nullptr ? key : text)->type != Json::Type::String) {
            error = "needs either key or text, as a string";
        } else if (key != nullptr && !s_hostCalls.pressKey(key->string)) {
            error = "there is no key '" + key->string + "'";
        } else {
            if (text != nullptr) {
                s_hostCalls.enterText(text->string);
            }
            reply("");
        }
    } else if (command == "set_config") {
        const Json* key = request.find("key");
        const Json* value = request.find("value");
        if (key == nullptr || key->type != Json::Type::String || value == nullptr ||
            value->type != Json::Type::String) {
            error = "key and value have to be strings";
        } else if (!config::change(key->string, value->string)) {
            error = "cannot set '" + key->string + "' to '" + value->string + "' while the game runs";
        } else {
            if (key->string == "fullscreen") {
                aurora_host::requestFullscreen(config::get().fullscreen);
            }
            reply("");
        }
    } else if (changeGame(command, request, error) || prepareGame(command, request, error)) {
        reply(error);
        return;
    } else if (command == "jump") {
        Jump jump;
        if (s_game.startJump == nullptr || !s_game.getState().missionRunning) {
            error = "no game is running";
        } else if (readFrames(request, "timeout_frames", kDefaultWaitFrames, frames, error) &&
                   readJump(request, jump, error)) {
            error = s_game.startJump(jump);
            if (error.empty()) {
                startActivity(Activity::Jump, frames);
            }
        }
    } else if (command == "load_save") {
        const Json* slot = request.find("slot");
        if (s_game.startLoad == nullptr) {
            error = "the game has not started";
        } else if (slot != nullptr && !isWhole(*slot, 1, 3)) {
            error = "slot has to be 1, 2 or 3";
        } else if (readFrames(request, "timeout_frames", kDefaultLoadFrames, frames, error)) {
            releaseInput();
            error = s_game.startLoad(slot != nullptr ? static_cast<int>(slot->number) : 0);
            if (error.empty()) {
                startActivity(Activity::LoadSave, frames);
            }
        }
    } else if (command == "set_read_delay") {
        const Json* delay = request.find("ms");
        if (delay == nullptr || !isWhole(*delay, 0, 1000)) {
            error = "ms has to be a number from 0 to 1000";
        } else {
            fs::setReadDelay(static_cast<uint32_t>(delay->number));
            reply("");
        }
    } else if (command == "reset_session") {
        fs::setReadDelay(0);
        s_forceRender = false;
        timings::setWanted(timings::Reader::Test, false);
        input_aurora::clearOverrides();
        if (s_isRecording) {
            aurora_host::stopRecording();
            s_isRecording = false;
        }
        if (config::get().fullscreen != s_initialConfig.fullscreen) {
            aurora_host::requestFullscreen(s_initialConfig.fullscreen);
        }
        config::set(s_initialConfig);
        config::setFile(config::getFilePath(), s_initialConfig);
        if (s_game.clearCustomStatuses != nullptr) {
            s_game.clearCustomStatuses();
        }
        startActivity(Activity::ResetSession, kDefaultLoadFrames);
    } else if (command == "register_custom_status") {
        if (s_game.registerCustomStatus == nullptr) {
            error = "the game has not started";
        } else {
            const Json* key = request.find("key");
            const Json* name = request.find("name");
            const Json* kind = request.find("kind");
            if (key == nullptr || key->type != Json::Type::String || key->string.empty() ||
                name == nullptr || name->type != Json::Type::String || name->string.empty()) {
                error = "register_custom_status needs non-empty string key and name";
            } else {
                CustomStatusRequest req;
                req.key = key->string;
                req.name = name->string;
                if (kind != nullptr) {
                    if (kind->type != Json::Type::String) {
                        error = "kind must be a string (buff, debuff, held, aura, or other)";
                    } else if (kind->string == "buff") req.kind = 0;
                    else if (kind->string == "debuff") req.kind = 1;
                    else if (kind->string == "other") req.kind = 2;
                    else if (kind->string == "held" || kind->string == "aura") req.kind = 3;
                    else error = "kind must be buff, debuff, held, aura, or other";
                }
                if (error.empty() && req.name.size() > 255) {
                    error = "name must be at most 255 bytes";
                }
                if (error.empty()) {
                    if (const Json* help = request.find("help_text"); help != nullptr) {
                        if (help->type != Json::Type::String || help->string.size() > 500) {
                            error = "help_text must be a string of at most 500 bytes";
                        } else {
                            req.helpText = help->string;
                        }
                    }
                }
                if (error.empty()) {
                    if (const Json* elem = request.find("element"); elem != nullptr) {
                        if (!isWhole(*elem, 0, 15)) {
                            error = "element must be a whole number from 0 to 15";
                        } else {
                            req.element = static_cast<uint8_t>(elem->number);
                        }
                    }
                }
                if (error.empty()) {
                    if (const Json* icon = request.find("icon"); icon != nullptr) {
                        if (!isWhole(*icon, 0, 65535)) {
                            error = "icon must be a whole number from 0 to 65535";
                        } else {
                            req.iconId = static_cast<uint16_t>(icon->number);
                        }
                    }
                }
                if (error.empty()) {
                    if (const Json* slot = request.find("effect_slot"); slot != nullptr) {
                        if (!isWhole(*slot, -1, 43)) {
                            error = "effect_slot must be a whole number from -1 to 43";
                        } else {
                            req.effectSlot = static_cast<int32_t>(slot->number);
                        }
                    }
                }
                if (error.empty()) {
                    if (const Json* enemyAura = request.find("is_enemy_aura"); enemyAura != nullptr) {
                        if (enemyAura->type != Json::Type::Bool) error = "is_enemy_aura must be true or false";
                        else req.isEnemyAura = enemyAura->boolean;
                    }
                }
                if (error.empty()) {
                    if (const Json* instant = request.find("is_instant_event"); instant != nullptr) {
                        if (instant->type != Json::Type::Bool) error = "is_instant_event must be true or false";
                        else req.isInstantEvent = instant->boolean;
                    }
                }
                if (error.empty()) {
                    if (const Json* defInt = request.find("default_interval"); defInt != nullptr) {
                        if (defInt->type != Json::Type::Number || !std::isfinite(defInt->number) ||
                            defInt->number < 0.0 || defInt->number > 600.0) {
                            error = "default_interval must be a number from 0 to 600";
                        } else {
                            req.defaultInterval = static_cast<float>(defInt->number);
                        }
                    }
                }
                if (error.empty()) {
                    if (const Json* color = request.find("custom_icon_color"); color != nullptr) {
                        if (color->type != Json::Type::Array || color->items.size() != 4 ||
                            !isWhole(color->items[0], 0, 255) || !isWhole(color->items[1], 0, 255) ||
                            !isWhole(color->items[2], 0, 255) || !isWhole(color->items[3], 0, 255)) {
                            error = "custom_icon_color must be an array of 4 integers from 0 to 255";
                        } else {
                            // Convenience: 16x16 solid RGBA icon for scenario testing
                            req.customIconWidth = 16;
                            req.customIconHeight = 16;
                            req.customIconRgba.resize(16 * 16 * 4);
                            const uint8_t rgba[4] = {
                                static_cast<uint8_t>(color->items[0].number),
                                static_cast<uint8_t>(color->items[1].number),
                                static_cast<uint8_t>(color->items[2].number),
                                static_cast<uint8_t>(color->items[3].number),
                            };
                            for (size_t i = 0; i < req.customIconRgba.size(); i += 4) {
                                std::memcpy(req.customIconRgba.data() + i, rgba, 4);
                            }
                        }
                    }
                }
                if (error.empty()) {
                    if (const Json* subs = request.find("sub_effects"); subs != nullptr) {
                        if (subs->type != Json::Type::Array) {
                            error = "sub_effects must be an array";
                        } else {
                            for (const Json& sub : subs->items) {
                                if (sub.type != Json::Type::Object) {
                                    error = "each sub_effect must be an object";
                                    break;
                                }
                                CustomStatusSubEffect se;
                                if (const Json* sid = sub.find("status"); sid != nullptr) {
                                    if (!isWhole(*sid, 1, 511)) {
                                        error = "sub_effect status must be a whole number from 1 to 511";
                                        break;
                                    }
                                    se.statusId = static_cast<uint16_t>(sid->number);
                                }
                                if (const Json* skey = sub.find("status_key"); skey != nullptr) {
                                    if (skey->type != Json::Type::String || skey->string.empty()) {
                                        error = "sub_effect status_key must be a non-empty string";
                                        break;
                                    }
                                    se.statusKey = skey->string;
                                }
                                if (se.statusId == 0 && se.statusKey.empty()) {
                                    error = "each sub_effect needs status (1..511) or status_key";
                                    break;
                                }
                                if (const Json* v = sub.find("value"); v != nullptr) {
                                    if (!isWhole(*v, -99999, 99999)) { error = "sub_effect value out of range"; break; }
                                    se.value = static_cast<int32_t>(v->number);
                                }
                                if (const Json* v2 = sub.find("value2"); v2 != nullptr) {
                                    if (!isWhole(*v2, -32768, 32767)) { error = "sub_effect value2 out of range"; break; }
                                    se.value2 = static_cast<int16_t>(v2->number);
                                }
                                if (const Json* v3 = sub.find("value3"); v3 != nullptr) {
                                    if (!isWhole(*v3, -32768, 32767)) { error = "sub_effect value3 out of range"; break; }
                                    se.value3 = static_cast<int16_t>(v3->number);
                                }
                                if (const Json* iv = sub.find("interval"); iv != nullptr) {
                                    if (iv->type != Json::Type::Number || !std::isfinite(iv->number) ||
                                        iv->number < 0.0 || iv->number > 600.0) {
                                        error = "sub_effect interval must be a number from 0 to 600";
                                        break;
                                    }
                                    se.interval = static_cast<float>(iv->number);
                                }
                                if (const Json* upv = sub.find("use_parent_value"); upv != nullptr && upv->type == Json::Type::Bool) {
                                    se.useParentValue = upv->boolean;
                                }
                                if (const Json* sil = sub.find("silent"); sil != nullptr && sil->type == Json::Type::Bool) {
                                    se.silent = sil->boolean;
                                }
                                if (const Json* atg = sub.find("apply_to_giver"); atg != nullptr && atg->type == Json::Type::Bool) {
                                    se.applyToGiver = atg->boolean;
                                }
                                req.subEffects.push_back(std::move(se));
                            }
                        }
                    }
                }
                if (error.empty()) {
                    uint16_t assignedId = 0;
                    error = s_game.registerCustomStatus(req, assignedId);
                    if (error.empty()) {
                        Json idVal(static_cast<double>(assignedId));
                        reply("", true, "status_id", &idVal);
                    }
                }
            }
        }
    } else if (command == "list_custom_statuses") {
        if (s_game.listCustomStatuses == nullptr) {
            error = "the game has not started";
        } else {
            Json list = Json::array();
            for (const CustomStatusInfo& info : s_game.listCustomStatuses()) {
                Json obj = Json::object();
                obj.add("id", Json(static_cast<double>(info.id)));
                obj.add("key", Json(info.key));
                obj.add("name", Json(info.name));
                obj.add("kind", Json(static_cast<double>(info.kind)));
                obj.add("element", Json(static_cast<double>(info.element)));
                obj.add("icon", Json(static_cast<double>(info.iconId)));
                obj.add("has_help", Json(info.hasHelp));
                obj.add("has_custom_icon", Json(info.hasCustomIcon));
                obj.add("is_builtin", Json(info.isBuiltin));
                obj.add("is_enemy_aura", Json(info.isEnemyAura));
                list.items.push_back(std::move(obj));
            }
            reply("", true, "statuses", &list);
        }
    } else if (command == "clear_custom_statuses") {
        if (s_game.clearCustomStatuses == nullptr) {
            error = "the game has not started";
        } else {
            error = s_game.clearCustomStatuses();
            if (error.empty()) {
                reply("");
            }
        }
    } else if (command == "open_profile") {
        // After reset_session, when the files of the save directory are others
        const Json* directory = request.find("directory");
        const Json* mode = request.find("mode");
        if (directory == nullptr || directory->type != Json::Type::String || mode == nullptr ||
            (mode->string != "vanilla" && mode->string != "enhanced" && mode->string != "player")) {
            error = "directory has to be a string, and mode vanilla, enhanced or player";
        } else {
            const std::filesystem::path root = std::filesystem::u8path(directory->string);
            std::optional<profiles::Mode> only;
            if (mode->string != "player") {
                only = mode->string == "enhanced" ? profiles::Mode::Enhanced : profiles::Mode::Vanilla;
            }
            profiles::open(root, only);
            const auto profile = profiles::getCurrent();
            if (!fs::switchSaveRoot(profile ? profiles::getDirectory(profile->id) : root)) {
                error = "the profile cannot be opened";
            }
        }
        if (error.empty()) {
            reply("");
        }
    } else if (command == "set_profile_options") {
        const Json *questExp = request.find("quest_exp"), *levelCap = request.find("level_cap");
        const auto profile = profiles::getCurrent();
        if (!profile) {
            error = "there is no profile";
        } else if (profile->mode != profiles::Mode::Enhanced) {
            error = "only an Enhanced profile has options";
        } else if (questExp != nullptr && questExp->string != "at_once" && questExp->string != "reserve") {
            error = "quest_exp has to be at_once or reserve";
        } else if (levelCap != nullptr && levelCap->string != "off" && levelCap->string != "story_boss") {
            error = "level_cap has to be off or story_boss";
        } else {
            profiles::Options options = profile->options;
            if (questExp != nullptr) {
                options.keepsRewards = questExp->string == "reserve";
            }
            if (levelCap != nullptr) {
                options.hasBossLevelCap = levelCap->string == "story_boss";
            }
            error = profiles::setOptions(profile->id, options) ? "" : "the profile cannot be written";
        }
        if (error.empty()) {
            reply("");
        }
    } else if (command == "enemies") {
        const Json* weaken = request.find("weaken");
        if (weaken != nullptr && weaken->type != Json::Type::Bool) {
            error = "weaken has to be true or false";
        } else if (s_game.getEnemies == nullptr) {
            error = "the game has not started";
        } else {
            Json enemies = Json::array();
            for (const EnemyState& enemy : s_game.getEnemies(weaken != nullptr && weaken->boolean)) {
                Json entry = Json::object();
                entry.add("row", Json(static_cast<double>(enemy.row)));
                entry.add("level", Json(static_cast<double>(enemy.level)));
                entry.add("hp", Json(static_cast<double>(enemy.hp)));
                entry.add("agi", Json(static_cast<double>(enemy.agi)));
                entry.add("group", Json(static_cast<double>(enemy.group)));
                entry.add("ready", Json(enemy.isReady));
                Json position = Json::array();
                for (const float value : enemy.position) {
                    position.items.push_back(Json(static_cast<double>(value)));
                }
                entry.add("position", std::move(position));
                enemies.items.push_back(std::move(entry));
            }
            reply("", true, "enemies", &enemies);
        }
    } else if (command == "party_arts") {
        if (s_game.getPartyArts == nullptr) {
            error = "the game has not started";
        } else {
            Json arts = Json::array();
            for (const PartyArt& art : s_game.getPartyArts()) {
                Json entry = Json::object();
                entry.add("row", Json(static_cast<double>(art.row)));
                entry.add("name", Json(art.name));
                for (const auto& [column, value] : art.columns) {
                    entry.add(column, Json(static_cast<double>(value)));
                }
                arts.items.push_back(std::move(entry));
            }
            reply("", true, "arts", &arts);
        }
    } else if (command == "dump_save") {
        const Json* path = request.find("path");
        if (path == nullptr || path->type != Json::Type::String || path->string.empty()) {
            error = "path has to be a string";
        } else {
            error = s_game.dumpSave != nullptr ? s_game.dumpSave(path->string) : "the game has not started";
            if (error.empty() && !config::saveIni(path->string + "/settings.bin", config::get())) {
                error = "cannot write into " + path->string;
            }
        }
        if (error.empty()) {
            reply("");
        }
    } else if (command == "quit") {
        reply("");
        s_quit = true;
    } else {
        error = "unknown cmd '" + command + "'";
    }
    if (!error.empty()) {
        reply(error, false);
    }
}

// A frame has passed.
void updateActivity() {
    const bool isLate = s_frame - s_startFrame >= s_frames;
    switch (s_activity) {
    case Activity::None:
        break;
    case Activity::Step:
        if (isLate) {
            finish("");
        }
        break;
    case Activity::WaitUntil: {
        std::string error;
        if (areAllMet(s_until, error) || !error.empty()) {
            finish(error);
        } else if (isLate) {
            finish("timeout after " + std::to_string(s_frames) + " frames");
        }
        break;
    }
    case Activity::Jump: {
        std::string obstacle;
        if (s_game.hasArrived(obstacle)) {
            finish("");
        } else if (isLate) {
            s_game.cancelJump();
            finish("timeout after " + std::to_string(s_frames) + " frames, waiting for " + obstacle);
        }
        break;
    }
    case Activity::LoadSave: {
        std::string error, obstacle;
        if (s_game.hasLoaded(error, obstacle)) {
            finish(error);
        } else if (isLate) {
            s_game.cancelLoad();
            finish("timeout after " + std::to_string(s_frames) + " frames, waiting for " + obstacle);
        }
        break;
    }
    case Activity::ResetSession:
        // The caller changes the files of the save next
        if (s_game.isSaving == nullptr || !s_game.isSaving()) {
            finish("");
        } else if (isLate) {
            finish("timeout after " + std::to_string(s_frames) + " frames, waiting for the save files");
        }
        break;
    case Activity::RecordStop:
        if (!aurora_host::finishRecording()) {
            if (!isLate) {
                break;
            }
            aurora_host::stopRecording(); // without the last pictures
            recording::awaitEnd();
        }
        s_isRecording = false;
        finish(recording::getStatus().error);
        break;
    case Activity::Screenshot:
        if (s_capture == CaptureStep::Failed) {
            finish("cannot capture the picture");
            break;
        }
        if (s_capture == CaptureStep::Started) {
            const Host::Capture result = s_hostCalls.finishCapture(s_path);
            if (result != Host::Capture::Pending) {
                finish(result == Host::Capture::Written ? "" : "cannot write " + s_path);
                break;
            }
        }
        if (isLate) {
            if (s_capture == CaptureStep::Started) {
                s_hostCalls.cancelCapture();
            }
            finish("timeout: no picture within " + std::to_string(s_frames) + " frames");
        }
        break;
    }
}

// Accepts "<port>" and "<host>:<port>".
bool parseEndpoint(const std::string& endpoint, uint16_t& port) {
    const size_t colon = endpoint.rfind(':');
    if (colon != std::string::npos) {
        const std::string host = endpoint.substr(0, colon);
        if (host != "127.0.0.1" && host != "localhost") {
            return false;
        }
    }
    const std::string text = colon == std::string::npos ? endpoint : endpoint.substr(colon + 1);
    if (text.empty() || text.size() > 5 || text.find_first_not_of("0123456789") != std::string::npos) {
        return false;
    }
    const unsigned long value = std::strtoul(text.c_str(), nullptr, 10);
    port = static_cast<uint16_t>(value);
    return value <= 0xFFFF;
}

} // namespace

bool start(const std::string& endpoint, const Host& host, std::string& error) {
    uint16_t port;
    if (!parseEndpoint(endpoint, port)) {
        error = "'" + endpoint + "' is not <port> or 127.0.0.1:<port>";
        return false;
    }
#ifdef _WIN32
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
        error = "Winsock is not available";
        return false;
    }
#endif
    s_listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s_listener == kNoSocket) {
        error = getSocketError();
        return false;
    }
#ifdef _WIN32
    // There SO_REUSEADDR would let another program take the port over
    setOption(s_listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, BOOL{TRUE});
#else
    setOption(s_listener, SOL_SOCKET, SO_REUSEADDR, int{1});
#endif

    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof(address);
    if (bind(s_listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0 ||
        listen(s_listener, 4) != 0 ||
        getsockname(s_listener, reinterpret_cast<sockaddr*>(&address), &size) != 0 ||
        !setBlocking(s_listener, false)) {
        error = "port " + std::to_string(port) + ": " + getSocketError();
        shutdown();
        return false;
    }

    s_hostCalls = host;
    std::printf("[test_rpc] listening on 127.0.0.1:%u\n", static_cast<unsigned>(ntohs(address.sin_port)));
    std::fflush(stdout);
    return true;
}

void setGame(const Game& game) { s_game = game; }

bool onFrame(uint32_t frame, uint32_t copyCount, bool black) {
    if (s_listener == kNoSocket) {
        return true;
    }
    s_frame = frame;
    s_copyCount = copyCount;
    s_black = black;
    if (s_game.update != nullptr) {
        s_game.update();
    }
    updateActivity();
    recording::awaitEncoder();

    if (s_quit) {
        return false;
    }
    if (s_client == kNoSocket) {
        acceptClient();
    }
    while (s_client != kNoSocket) {
        std::string line;
        while (s_client != kNoSocket && s_activity == Activity::None && !s_quit && takeLine(line)) {
            if (line.find_first_not_of(" \t\r") != std::string::npos) {
                handle(line);
            }
        }
        if (s_quit) {
            return false;
        }
        if (s_client == kNoSocket) {
            break;
        }
        const bool busy = s_activity != Activity::None;
        if (s_receivedAll) {
            if (busy) {
                return true;
            }
            disconnect();
            break;
        }
        if (s_received.size() > kMaxRequest || !receive(busy ? 0 : 10)) {
            disconnect();
            break;
        }
        if (busy) {
            return true;
        }
        // The window stays alive while the game waits
        if (!aurora_host::pollEvents()) {
            return false;
        }
    }
    return true;
}

void beforeDisplayCopy() {
    if (s_activity == Activity::Screenshot && s_capture == CaptureStep::Wanted) {
        s_capture = s_hostCalls.beginCapture() ? CaptureStep::Started : CaptureStep::Failed;
    }
}

bool wantsRender() {
    return s_activity == Activity::Screenshot || s_isRecording || s_forceRender;
}

void shutdown() {
    if (s_listener == kNoSocket) {
        return;
    }
    disconnect();
    closeSocket(s_listener);
    s_listener = kNoSocket;
#ifdef _WIN32
    WSACleanup();
#endif
}

} // namespace test_rpc
} // namespace monado
