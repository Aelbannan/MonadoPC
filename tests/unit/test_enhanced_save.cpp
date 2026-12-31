// The save files of an Enhanced profile (src/monado/save/enhanced_save.cpp).

#include "test_support.hpp"

#include "monado/save/enhanced_save.hpp"
#include "monado/util/crc32.hpp"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace enhanced = monado::save::enhanced;
using enhanced::Status;
using monado::save::SaveExtras;

namespace {

typedef std::vector<u8> Bytes; // has exactly the size asked for, so ASan sees every byte too many

// Every byte differs from its neighbours, so that a part in the wrong place is found
Bytes makeImage(u32 version) {
    Bytes image(enhanced::kImageSize);
    for (size_t i = 0; i < image.size(); i++) {
        image[i] = static_cast<u8>(i * 31 + i / 251);
    }
    for (int i = 0; i < 4; i++) {
        image[12 + i] = static_cast<u8>(version >> (24 - i * 8));
    }
    return image;
}

// static: too large for the stack on Windows
SaveExtras& makeExtras() {
    static SaveExtras extras;
    extras = SaveExtras();
    extras.hasTransmog = true;
    extras.transmog[1] = {42, 0, -1, 15, 22, 7};
    extras.unlockedEquip = {10, 25};
    extras.unlockedWeapons = {3};
    extras.hasLoadouts = true;
    extras.loadouts[2].arts[1].presetName = 2;
    extras.loadouts[2].arts[1].used = true;
    extras.expertMode[3] = {5000, 40};
    extras.cameraLock.enabled = {true, true};
    return extras;
}

Bytes toBytes(const std::string& data) { return Bytes(data.begin(), data.end()); }

Status decode(const Bytes& file, Bytes* image = nullptr, SaveExtras* extras = nullptr) {
    Bytes unused(enhanced::kImageSize);
    return enhanced::decode(file.data(), file.size(), (image != nullptr ? *image : unused).data(), extras);
}

u32 load32(const Bytes& file, size_t at) {
    return static_cast<u32>(file[at]) << 24 | static_cast<u32>(file[at + 1]) << 16 | static_cast<u32>(file[at + 2]) << 8 |
           file[at + 3];
}
void store32(Bytes& file, size_t at, u32 value) {
    for (int i = 0; i < 4; i++) {
        file[at + i] = static_cast<u8>(value >> (24 - i * 8));
    }
}

constexpr size_t kTable = 48, kEntry = 20;
size_t getTableEnd(const Bytes& file) { return kTable + load32(file, 12) * kEntry; }
// After a change of the header or table that a newer version could have made
void seal(Bytes& file) { store32(file, getTableEnd(file), monado::crc32(file.data(), getTableEnd(file))); }

void testRoundTrip() {
    for (const u32 version : {0x70002u, 0x70001u, 0x60002u, 0xFFFFFFFFu}) { // the last one is a damaged save
        const Bytes image = makeImage(version);
        Bytes file = toBytes(enhanced::encode(image.data(), makeExtras(), "profile-1"));
        CHECK(enhanced::isEnhancedFile(file.data(), file.size()));
        file.resize(file.size() + 1000, 0xFF); // the game's buffer is longer than the file
        Bytes read(enhanced::kImageSize);
        static SaveExtras extras;
        CHECK(decode(file, &read, &extras) == Status::Ok);
        CHECK_NOTE(read == image, std::to_string(version));
        CHECK(extras.hasTransmog && extras.transmog == makeExtras().transmog);
        CHECK(extras.unlockedEquip == makeExtras().unlockedEquip && extras.unlockedWeapons == makeExtras().unlockedWeapons);
        CHECK(extras.hasLoadouts);
        CHECK(monado::loadouts::writeLoadoutsJson(extras.loadouts) ==
              monado::loadouts::writeLoadoutsJson(makeExtras().loadouts));
        CHECK(extras.expertMode[3].reserve == 5000 && extras.expertMode[3].highestLevel == 40);
        CHECK(extras.cameraLock.enabled[0] && extras.cameraLock.enabled[1]);
    }
}

void testNothingExtra() {
    static const SaveExtras none;
    static SaveExtras extras;
    extras = makeExtras();
    const Bytes image = makeImage(0x70002);
    const Bytes file = toBytes(enhanced::encode(image.data(), none, "profile-1"));
    CHECK(load32(file, 12) == 2); // only the image
    CHECK(decode(file, nullptr, &extras) == Status::Ok);
    CHECK(!extras.hasTransmog && !extras.hasLoadouts && extras.unlockedEquip.empty()); // nothing is left from before
    CHECK(monado::expert_mode::isEmpty(extras.expertMode));
    CHECK(monado::camera_lock::isEmpty(extras.cameraLock));
}

// Wherever a byte changes and wherever the file ends, somebody notices, and the outputs stay as they were.
void testDamage() {
    const Bytes image = makeImage(0x70002);
    const Bytes file = toBytes(enhanced::encode(image.data(), makeExtras(), "profile-1"));
    std::vector<size_t> places;
    for (size_t at = 0; at < getTableEnd(file) + 8; at++) places.push_back(at);
    for (size_t at = 0; at < file.size(); at += 9973) places.push_back(at);
    places.push_back(file.size() - 1);
    int accepted = 0;
    for (const size_t at : places) {
        Bytes damaged = file;
        damaged[at] ^= 0x10;
        accepted += decode(damaged) == Status::Ok;
    }
    CHECK(accepted == 0);
    for (const size_t size : {size_t{0}, size_t{3}, size_t{4}, size_t{47}, size_t{60}, file.size() / 2, file.size() - 1}) {
        accepted += decode(Bytes(file.begin(), file.begin() + static_cast<std::ptrdiff_t>(size))) == Status::Ok;
    }
    CHECK(accepted == 0);

    Bytes damaged = file, read(enhanced::kImageSize, 0x55);
    damaged.back() ^= 1;
    static SaveExtras extras;
    extras = SaveExtras();
    CHECK(decode(damaged, &read, &extras) == Status::Broken);
    CHECK(read == Bytes(enhanced::kImageSize, 0x55) && !extras.hasTransmog);
}

// With right CRCs: what another program, or a bug, may have written
void testNonsense() {
    const Bytes image = makeImage(0x70002);
    const Bytes file = toBytes(enhanced::encode(image.data(), makeExtras(), "profile-1"));
    const auto isBroken = [&](size_t at, u32 value) {
        Bytes changed = file;
        store32(changed, at, value);
        if (at != 12) seal(changed);
        return decode(changed) == Status::Broken;
    };
    CHECK(isBroken(12, 0xFFFFFFFF));             // sections
    CHECK(isBroken(12, 0));
    CHECK(isBroken(8, 0xFFFFFFFF));              // size of the file
    CHECK(isBroken(8, 10));
    CHECK(isBroken(kTable + 8, 0xFFFFFFF0));     // offset
    CHECK(isBroken(kTable + 8, 0));
    CHECK(isBroken(kTable + 12, 0xFFFFFFFF));    // size
    CHECK(isBroken(kTable + 12, 0));             // of the preview, which must be complete
    Bytes twice = file; // the same section
    std::copy_n(file.begin() + kTable + 2 * kEntry, kEntry, twice.begin() + kTable + 3 * kEntry);
    seal(twice);
    CHECK(decode(twice) == Status::Broken);
}

void testOthers() {
    const Bytes image = makeImage(0x70002);
    CHECK(decode(image) == Status::OtherFormat); // a file of the console
    const Bytes file = toBytes(enhanced::encode(image.data(), makeExtras(), "profile-1"));

    Bytes newer = file;
    store32(newer, 4, 2); // whatever follows
    CHECK(decode(newer) == Status::Newer);
    newer = file;
    store32(newer, kTable + 4, 0x70003); // the image
    seal(newer);
    CHECK(decode(newer) == Status::Newer);
    newer = file;
    store32(newer, kTable + 2 * kEntry + 4, 2); // the first JSON section
    seal(newer);
    CHECK(decode(newer) == Status::Newer);
    newer = file;
    store32(newer, kTable + 2 * kEntry, 0x58585858); // a section that this version would lose
    seal(newer);
    CHECK(decode(newer) == Status::Newer);
}

} // namespace

int main() {
    testRoundTrip();
    testNothingExtra();
    testDamage();
    testNonsense();
    testOthers();
    return test::finish("enhanced_save");
}
