#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

// PC version. Does one thing after the other on a thread of its own, in the order they come in.
class BackgroundWork {
public:
    BackgroundWork() : mThread([this] { run(); }) {}
    BackgroundWork(const BackgroundWork&) = delete;
    BackgroundWork& operator=(const BackgroundWork&) = delete;

    // Finishes everything first.
    ~BackgroundWork() {
        {
            std::lock_guard lock(mMutex);
            mIsEnding = true;
        }
        mChanged.notify_one();
        mThread.join();
    }

    void add(std::function<void()> work) {
        {
            std::lock_guard lock(mMutex);
            mWaiting.push_back(std::move(work));
        }
        mChanged.notify_one();
    }

private:
    void run() {
        std::unique_lock lock(mMutex);
        while (true) {
            mChanged.wait(lock, [this] { return mIsEnding || !mWaiting.empty(); });
            if (mWaiting.empty()) {
                return;
            }
            {
                const std::function<void()> work = std::move(mWaiting.front());
                mWaiting.pop_front();
                lock.unlock();
                work();
            } // what it holds is given back without the lock
            lock.lock();
        }
    }

    std::mutex mMutex;
    std::condition_variable mChanged;
    std::deque<std::function<void()>> mWaiting;
    bool mIsEnding = false;
    std::thread mThread; // last: it uses the others
};
