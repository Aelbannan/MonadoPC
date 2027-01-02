#pragma once

// PC version (setting top_enemy_nameplate): the name, level, HP and statuses of the targeted enemy at the top center, and a
// compact vision at the top right. Both are made of the pictures of the game.

#include "kyoshin/menu/EnemyNameplateMath.hpp"
#include "kyoshin/menu/PageDrawing.hpp"

#include <memory>

struct CMenuVisionEntry;
class IWorkEvent;
class CEventFile;
namespace cf { class CfObject; class CfObjectActor; }

namespace enemy_nameplate {

class Nameplate {
public:
    explicit Nameplate(IWorkEvent* menu); // which forwards its file events
    ~Nameplate();
    bool attach(CEventFile* event) { return mFont.attach(event); }

    // `info` is the layout of the original for the target, which has the icons that take turns without detailed_status_icons.
    // Returns whether a Break/Topple/Daze/Sleep/Crushed/Unstoppable mark was drawn.
    bool draw(cf::CfObject* target, const nw4r::lyt::Layout* info, nw4r::lyt::DrawInfo* drawInfo);

private:
    void drawSelf(u8 alpha);
    void drawBanner(u32 color, int frame, u8 alpha);
    void drawTexts(cf::CfObjectActor* actor, u8 alpha);
    void drawSenses(cf::CfObjectActor* actor, u8 alpha);
    void drawGauge(cf::CfObjectActor* actor, u8 alpha);
    void drawStatuses(cf::CfObjectActor* actor, u8 alpha);

    page_drawing::DisplayFont mFont;
    cf::CfObject* mTarget = nullptr; // only while it draws
    const nw4r::lyt::Layout* mInfo = nullptr;
    bool mDrewMark = false;
    page_drawing::Pane mPane;
    page_drawing::Layout mLayout;
};

// The tiles of CMenuVision in a smaller arrangement at the top right, with their contents and animations. `drop` is how far
// below its usual place, see getVisionDrop.
void drawCompactVision(const CMenuVisionEntry entries[6], nw4r::lyt::DrawInfo* drawInfo, f32 drop);

} // namespace enemy_nameplate
