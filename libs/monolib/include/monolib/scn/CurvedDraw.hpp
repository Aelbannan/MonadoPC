#pragma once

// Puts triangles into a display list, those that are curved (see CurvedTriangles.hpp) and those that are not. Knows
// nothing of the game, so that tests can use it.

#include "CurvedTriangles.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <vector>

namespace curved_triangles {

class CurvedDraw {
public:
    // That of ml::CurvedModelsHost
    using Append = void (*)(std::vector<uint8_t>& list, uint32_t format, const std::vector<uint8_t>& vertices,
                            const std::vector<uint32_t>& curves, const std::vector<uint32_t>& moves, uint32_t count);
    using Corners = const uint8_t* const (&)[3]; // the vertices of a triangle, as a display list has them

    static constexpr uint32_t MAX_MOVES = 511;    // in one draw, as in AuroraCurve
    static constexpr uint32_t MAX_STRAIGHT = 21845; // triangles in one draw: the number of vertices has 16 bits

    // With it, a command is in front of each curved draw that says into how many steps its region is split. The list has to
    // get the numbers before it is drawn.
    using AppendSteps = void (*)(std::vector<uint8_t>& list); // the number is its last byte
    struct Steps {
        size_t offset; // of the number, in the list
        uint32_t region;
    };
    void useRegions(AppendSteps append, std::vector<Steps>* steps) {
        mAppendSteps = append;
        mSteps = steps;
    }
    // Of the next curved triangles. It takes a new draw.
    void setRegion(uint32_t region) {
        if (region != mRegion) {
            endCurved();
            mRegion = region;
        }
    }

    // What is see-through has to stay in order, which takes a new draw at each change between both kinds.
    CurvedDraw(std::vector<uint8_t>& list, uint32_t format, bool keepsOrder, Append append)
        : mList(list), mFormat(format), mKeepsOrder(keepsOrder), mAppend(append) {}

    void addStraight(Corners corners, uint32_t stride) {
        if (mKeepsOrder) {
            endCurved();
        }
        if (mStraightCount == MAX_STRAIGHT) {
            endStraight();
        }
        addVertices(mStraight, corners, stride);
        mStraightCount++;
    }

    // `handles` has two for each edge, as in Curves, but from where the corners were before. `moves` is where the corners
    // go. Those with the same number in `ids` are the same corner.
    void addCurved(Corners corners, uint32_t stride, const Vec (&handles)[6], const Vec (&moves)[3],
                   const uint64_t (&ids)[3], uint32_t reversed) {
        if (mKeepsOrder) {
            endStraight();
        }
        if (mMoveNumbers.size() + 3 > MAX_MOVES) {
            endCurved();
        }
        addVertices(mCurved, corners, stride);
        mCurvedCount++;
        uint16_t halves[18];
        for (int i = 0; i < 6; i++) {
            halves[i * 3] = toHalf(handles[i].x);
            halves[i * 3 + 1] = toHalf(handles[i].y);
            halves[i * 3 + 2] = toHalf(handles[i].z);
        }
        for (int i = 0; i < 18; i += 2) {
            mCurves.push_back(halves[i] | static_cast<uint32_t>(halves[i + 1]) << 16);
        }
        uint32_t word = reversed;
        for (int i = 0; i < 3; i++) {
            word |= findMove(ids[i], moves[i]) << (3 + 9 * i);
        }
        mCurves.push_back(word);
    }

    // That of a triangle as findCurves() has found it. `matrices` has the one that moves each corner, and toLocal(corner, v)
    // turns a direction into the space of it.
    template <typename ToLocal>
    void addCurved(Corners corners, uint32_t stride, const Result& result, size_t index, const Triangle& triangle,
                   const std::array<uint32_t, 3>& matrices, const ToLocal& toLocal) {
        static constexpr int kCorners[] = {0, 1, 1, 2, 2, 0};
        const Curves& curves = result.curves[index];
        Vec handles[6], moves[3];
        uint64_t ids[3];
        for (int i = 0; i < 6; i++) {
            const int corner = kCorners[i];
            handles[i] = toLocal(corner, result.moves[triangle.place[corner]] + curves.handle[i]);
        }
        for (int i = 0; i < 3; i++) {
            moves[i] = toLocal(i, result.moves[triangle.place[i]]);
            ids[i] = static_cast<uint64_t>(matrices[i]) << 32 | triangle.place[i];
        }
        addCurved(corners, stride, handles, moves, ids, curves.reversed);
    }

    void end() {
        endStraight();
        endCurved();
    }

private:
    static void addVertices(std::vector<uint8_t>& out, Corners corners, uint32_t stride) {
        for (const uint8_t* corner : corners) {
            out.insert(out.end(), corner, corner + stride);
        }
    }

    // From 1 on, or 0 for a corner that stays
    uint32_t findMove(uint64_t id, const Vec& move) {
        if (dot(move, move) == 0.0f) {
            return 0;
        }
        const auto [it, isNew] = mMoveNumbers.try_emplace(id, static_cast<uint32_t>(mMoveNumbers.size()) + 1);
        if (isNew) {
            mMoves.push_back(toHalf(move.x) | static_cast<uint32_t>(toHalf(move.y)) << 16);
            mMoves.push_back(toHalf(move.z));
        }
        return it->second;
    }

    void endStraight() {
        if (mStraightCount == 0) {
            return;
        }
        const uint32_t count = mStraightCount * 3;
        mList.push_back(static_cast<uint8_t>(0x90 | mFormat)); // GX_TRIANGLES
        mList.push_back(static_cast<uint8_t>(count >> 8));
        mList.push_back(static_cast<uint8_t>(count));
        mList.insert(mList.end(), mStraight.begin(), mStraight.end());
        mStraight.clear();
        mStraightCount = 0;
    }

    void endCurved() {
        if (mCurvedCount == 0) {
            return;
        }
        if (mSteps != nullptr) {
            mAppendSteps(mList);
            mSteps->push_back({mList.size() - 1, mRegion});
        }
        mAppend(mList, mFormat, mCurved, mCurves, mMoves, mCurvedCount);
        mCurved.clear();
        mCurves.clear();
        mMoves.clear();
        mMoveNumbers.clear();
        mCurvedCount = 0;
    }

    std::vector<uint8_t>& mList;
    uint32_t mFormat;
    bool mKeepsOrder;
    Append mAppend;
    AppendSteps mAppendSteps = nullptr;
    std::vector<Steps>* mSteps = nullptr;
    uint32_t mRegion = 0;
    std::vector<uint8_t> mStraight, mCurved;
    std::vector<uint32_t> mCurves, mMoves;
    std::map<uint64_t, uint32_t> mMoveNumbers;
    uint32_t mStraightCount = 0, mCurvedCount = 0;
};

} // namespace curved_triangles
