#pragma once

// Pure C++ confirmation state machine for CLoadoutWin's native Yes/No CSysWin popup
// (Save overwrite and Clear). Kept free of game-header dependencies so unit tests can
// exercise all transitions directly.

namespace kyoshin {
namespace loadout_confirm {

enum class Pending {
    None = 0,
    Overwrite = 1,
    Clear = 2,
};

enum class Phase {
    Closed = 0,
    Opening = 1,
    Open = 2,
    Closing = 3,
};

enum class Input {
    Up,
    Down,
    Confirm, // A
    Cancel,  // B
    Save,    // Classic X / Wii 1
    Clear,   // Classic Y / Wii 2
};

enum class Effect {
    None,
    CloseWindow,
    ApplySlot,
    SaveSlot,
    ClearSlot,
    OpenOverwritePopup,
    OpenClearPopup,
    MovePopupCursor,
    ClosePopupAccepted,
    ClosePopupCancelled,
    RejectedEmpty,
};

// Choice indices match CSysWin's txt_slct01 (0 = Yes) and txt_slct02 (1 = No).
// Default is No (1), matching CSaveLoad so accidental double-taps never overwrite or clear.
constexpr int kChoiceYes = 0;
constexpr int kChoiceNo = 1;

struct State {
    Phase phase = Phase::Closed;
    Pending pending = Pending::None;
    int choice = kChoiceNo;
    bool accepted = false;

    bool isPopupActive() const { return phase != Phase::Closed; }

    void reset() {
        phase = Phase::Closed;
        pending = Pending::None;
        choice = kChoiceNo;
        accepted = false;
    }

    void onOpened() {
        if (phase == Phase::Opening) {
            phase = Phase::Open;
        }
    }

    Effect onClosed() {
        if (phase != Phase::Closing) {
            return Effect::None;
        }
        Effect result = Effect::None;
        if (accepted) {
            if (pending == Pending::Overwrite) {
                result = Effect::SaveSlot;
            } else if (pending == Pending::Clear) {
                result = Effect::ClearSlot;
            }
        }
        reset();
        return result;
    }
};

inline const char* questionText(Pending pending) {
    switch (pending) {
    case Pending::Overwrite: return "Overwrite this loadout?";
    case Pending::Clear: return "Clear this loadout?";
    case Pending::None: return "";
    }
    return "";
}

inline const char* yesText() { return "Yes"; }
inline const char* noText() { return "No"; }

inline Effect handleInput(State& state, Input input, bool slotUsed) {
    // While the popup is animating in or out, ignore all inputs.
    if (state.phase == Phase::Opening || state.phase == Phase::Closing) {
        return Effect::None;
    }

    if (state.phase == Phase::Open) {
        switch (input) {
        case Input::Up:
        case Input::Down:
            state.choice = (state.choice == kChoiceYes) ? kChoiceNo : kChoiceYes;
            return Effect::MovePopupCursor;

        case Input::Confirm:
            state.accepted = (state.choice == kChoiceYes);
            state.phase = Phase::Closing;
            return state.accepted ? Effect::ClosePopupAccepted : Effect::ClosePopupCancelled;

        case Input::Cancel:
            state.accepted = false;
            state.choice = kChoiceNo;
            state.phase = Phase::Closing;
            return Effect::ClosePopupCancelled;

        case Input::Save:
        case Input::Clear:
            // Pressing Save or Clear again while the popup is open must NOT commit.
            return Effect::None;
        }
        return Effect::None;
    }

    // Normal loadout list mode (Phase::Closed).
    switch (input) {
    case Input::Cancel:
        return Effect::CloseWindow;

    case Input::Save:
        if (!slotUsed) {
            return Effect::SaveSlot;
        }
        state.pending = Pending::Overwrite;
        state.choice = kChoiceNo;
        state.accepted = false;
        state.phase = Phase::Opening;
        return Effect::OpenOverwritePopup;

    case Input::Clear:
        if (!slotUsed) {
            return Effect::RejectedEmpty;
        }
        state.pending = Pending::Clear;
        state.choice = kChoiceNo;
        state.accepted = false;
        state.phase = Phase::Opening;
        return Effect::OpenClearPopup;

    case Input::Confirm:
        return Effect::ApplySlot;

    case Input::Up:
    case Input::Down:
        return Effect::None;
    }
    return Effect::None;
}

} // namespace loadout_confirm
} // namespace kyoshin
