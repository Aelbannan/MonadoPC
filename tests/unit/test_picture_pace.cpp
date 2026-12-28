// When the updates of the game are drawn twice, and when a slow PC draws them once.

#include "monolib/work/PicturePace.hpp"
#include "test_support.hpp"

using ml::PicturePace;

namespace {

// Runs updates and returns how many of them were drawn twice. `slow` is the time of such an update; the
// others take as long as they should.
int run(PicturePace& pace, double& now, int updates, double slow) {
    static bool isDouble = false;
    int count = 0;
    for (int i = 0; i < updates; i++) {
        now += isDouble ? slow : PicturePace::PERIOD;
        isDouble = pace.update(now);
        count += isDouble;
    }
    return count;
}

} // namespace

int main() {
    double now = 100.0;

    PicturePace fast;
    CHECK(run(fast, now, 1000, PicturePace::PERIOD) == 1000);

    // Loading stops the game now and then
    now += 3.0;
    CHECK(run(fast, now, 1000, PicturePace::PERIOD) == 1000);

    // Half as fast as it has to be: it soon gives up, and tries again only rarely
    PicturePace slow;
    CHECK(run(slow, now, 5000, 2.0 * PicturePace::PERIOD) < 150);

    // Once it is fast enough again, it goes back within the longest rest
    run(slow, now, PicturePace::LONGEST_REST, PicturePace::PERIOD);
    CHECK(run(slow, now, 1000, PicturePace::PERIOD) == 1000);

    // A little too slow counts, too
    PicturePace almost;
    CHECK(run(almost, now, 5000, 1.15 * PicturePace::PERIOD) < 1000);

    return test::finish("test_picture_pace");
}
