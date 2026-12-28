#pragma once

// PC version. Decides whether there is time to draw an update twice, see PicturePair.hpp. A PC that is too
// slow for that would slow the game down, though it may well be fast enough to draw every update once.

#include <algorithm>

namespace ml {

class PicturePace {
public:
    static constexpr double PERIOD = 2.0 / 59.94; // of an update, in seconds
    static constexpr double LIMIT = 1.07 * PERIOD;
    static constexpr int SHORTEST_REST = 60;  // updates
    static constexpr int LONGEST_REST = 1920;

    // Once per update, with the time in seconds. Returns whether to draw it twice.
    bool update(double now) {
        const double elapsed = now - mLast;
        mLast = now;
        if (mRest > 0) {
            mRest--;
            mAverage = PERIOD;
            mGood = 0;
            return mRest == 0;
        }
        // A single long one, like for loading, is not enough
        mAverage += 0.03 * (std::clamp(elapsed, 0.0, 2.0 * PERIOD) - mAverage);
        if (mAverage > LIMIT) {
            mRest = mNextRest;
            // Each try that fails is seen, so they become rare
            mNextRest = std::min(2 * mNextRest, LONGEST_REST);
            return false;
        }
        if (++mGood >= 600) {
            mNextRest = SHORTEST_REST;
        }
        return true;
    }

    void reset() { *this = PicturePace(); }

private:
    double mLast = 0.0;
    double mAverage = PERIOD;
    int mRest = 0; // updates left that are drawn once
    int mNextRest = SHORTEST_REST;
    int mGood = 0;
};

} // namespace ml
