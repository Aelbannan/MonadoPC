#pragma once

// PC version: which player a task belongs to. The game has one main menu, and its screens are single instances with global
// tables. With several players each can have one: what is an instance or a table there is a PerOwner here, one for each
// player, and which one is meant follows from the task that runs. A task has the owner of the task it is registered
// below, or that of the scope it is created in, if somebody sets it (CProcess::setTaskOwner). The files that a task loads
// and what it draws in a scene (CFileHandle, ScnRenderCB) come back to it with the same owner.
//
// All of it is for the main thread only.
namespace ml {
namespace task_owner {

constexpr int kMaxCount = 3; // the most players there can be
constexpr int kNobody = -1;

namespace detail {
inline int sCurrent = kNobody;
}

// That of the task that runs now. kNobody: something that belongs to no player in particular, like the world.
inline int get() { return detail::sCurrent; }

class Scope {
public:
    explicit Scope(int owner) : mPrevious(detail::sCurrent) { detail::sCurrent = owner; }
    ~Scope() { detail::sCurrent = mPrevious; }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    int mPrevious;
};

template <typename T>
class PerOwner {
public:
    PerOwner() = default;
    explicit PerOwner(const T& value) {
        for (T& each : mValues) {
            each = value;
        }
    }

    // That of the task that runs now. Nobody has one as well.
    T& own() { return of(get()); }
    T& of(int owner) { return mValues[owner + 1]; }

private:
    T mValues[kMaxCount + 1] = {};
};

// As a pointer to a single instance. For a task without an owner it is that of nobody, or else of the first player who has
// one: with a single player that is the one there is.
template <typename T>
class PerOwner<T*> {
public:
    T*& of(int owner) { return mValues[owner + 1]; }
    T*& own() { return of(task_owner::get()); }
    T* get() const {
        if (task_owner::get() != kNobody || mValues[0] != nullptr) {
            return mValues[task_owner::get() + 1];
        }
        return getOfPlayer();
    }
    // Only one that a player has: their own, or without an owner that of the first who has one.
    T* getOfPlayer() const {
        for (int i = 0; i < kMaxCount; i++) {
            if (mValues[i + 1] != nullptr && (task_owner::get() == kNobody || task_owner::get() == i)) {
                return mValues[i + 1];
            }
        }
        return nullptr;
    }

    operator T*() const { return get(); }
    T* operator->() const { return get(); }
    PerOwner& operator=(T* value) {
        own() = value;
        return *this;
    }

private:
    T* mValues[kMaxCount + 1] = {};
};

} // namespace task_owner
} // namespace ml
