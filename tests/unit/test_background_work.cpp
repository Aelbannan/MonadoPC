// libs/monolib/include/monolib/scn/BackgroundWork.hpp

#include "monolib/scn/BackgroundWork.hpp"
#include "test_support.hpp"

#include <chrono>
#include <future>
#include <memory>
#include <thread>
#include <vector>

namespace {

// Who adds something goes on at once, also while the thread is busy. What is left at the end is still done, in order.
void testOrder() {
    std::vector<int> done;
    std::thread::id thread;
    std::promise<void> start;
    {
        BackgroundWork work;
        work.add([&] {
            start.get_future().wait();
            thread = std::this_thread::get_id();
        });
        for (int i = 0; i < 100; i++) {
            work.add([&done, i] { done.push_back(i); });
        }
        CHECK(done.empty());
        start.set_value();
    }
    CHECK(thread != std::thread::id() && thread != std::this_thread::get_id());
    CHECK(done.size() == 100);
    for (size_t i = 0; i < done.size(); i++) {
        CHECK(done[i] == (int)i);
    }
}

// What the work holds is given back when it is done, not when the next one comes. That may even add more.
void testWhatItHolds() {
    std::promise<void> isFree, isLastDone;
    BackgroundWork work;
    std::shared_ptr<void> held(nullptr, [&](void*) {
        work.add([&] { isLastDone.set_value(); });
        isFree.set_value();
    });
    work.add([held = std::move(held)] {});
    const auto isSoon = [](std::promise<void>& promise) {
        return promise.get_future().wait_for(std::chrono::seconds(10)) == std::future_status::ready;
    };
    const bool isGivenBack = isSoon(isFree);
    CHECK(isGivenBack);
    CHECK(isGivenBack && isSoon(isLastDone));
}

} // namespace

int main() {
    testOrder();
    testWhatItHolds();
    return test::finish("background_work");
}
