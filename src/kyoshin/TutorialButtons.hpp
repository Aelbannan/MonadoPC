#pragma once

#include <types.h>

#include <nw4r/lyt.h>

// PC version. The buttons in the pictures of the tutorials are painted. With the setting button_prompts, this
// covers them with the game's own pictures of the same buttons, which are those of the player's device then.
// It is a child of the pane with the picture, and moves and fades with it.
class CTutorialButtons : public nw4r::lyt::Pane {
public:
    CTutorialButtons();

    // The page counts from 0. isClassic: the picture is the one for the Classic Controller, not the Nunchuk.
    void setPage(u8 tutorialId, s8 page, bool isClassic);

    virtual void DrawSelf(const nw4r::lyt::DrawInfo& rInfo);
    virtual bool IsOutsideView(const nw4r::lyt::DrawInfo& rInfo) const;

private:
    u8 mTutorialId;
    s8 mPage;
    bool mIsClassic;
};
