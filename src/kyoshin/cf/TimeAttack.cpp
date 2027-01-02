// See TimeAttack.hpp.

#include "kyoshin/cf/TimeAttack.hpp"

#include "kyoshin/CMainMenu.hpp"
#include "kyoshin/CTitleAHelp.hpp"
#include "kyoshin/CUICfManager.hpp"
#include "kyoshin/CUIWindowManager.hpp"
#include "kyoshin/IUIWindow.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/cf/CBattleManager.hpp"
#include "kyoshin/cf/CfCam.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfGameManagerData.hpp"
#include "kyoshin/cf/CfNandManager.hpp"
#include "kyoshin/cf/CfObjectManager.hpp"
#include "kyoshin/cf/CfPadData.hpp"
#include "kyoshin/cf/CtrlPc.hpp"
#include "kyoshin/cf/PlayerMenus.hpp"
#include "kyoshin/cf/Players.hpp"
#include "kyoshin/cf/Portal.hpp"
#include "kyoshin/cf/TestJump.hpp"
#include "kyoshin/cf/object/CBattleState.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/cf/object/CfObjectEne.hpp"
#include "kyoshin/menu/CMenuTimeAttack.hpp"
#include "kyoshin/menu/CMenuTutorial.hpp"
#include "kyoshin/menu/CMenuVision.hpp"
#include "kyoshin/menu/EnemyNameplateMath.hpp"
#include "kyoshin/menu/PageDrawing.hpp"
#include "monado/config.hpp"
#include "monado/lamp_view.hpp"
#include "monado/profiles.hpp"
#include "monolib/core/CView.hpp"
#include "monolib/device/CDeviceVI.hpp"
#include "monolib/scn/SceneryGlows.hpp"
#include "monolib/math/CMat34.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/CScnItemCamera.hpp"
#include "monolib/scn/IScnRender.hpp"

#include <revolution/GX.h>
#include <revolution/MTX.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <iterator>
#include <memory>

namespace cf {
namespace time_attack {
namespace {

using monado::time_attack::Category;
using monado::time_attack::Challenge;
using monado::time_attack::Enemy;
using monado::time_attack::Wave;

// On the grass beside the way at Leg Pass, where the ground is almost level. The portal comes after the scene there
constexpr u16 kPortalMap = 2, kPortalArea = 1;
const ml::CVec3 kPortalPos(-467.5f, 138.9f, -91.0f);
constexpr f32 kPortalReach = 2.5f, kPortalHeight = 4.0f;
constexpr u32 kFirstStoryStep = 60;

constexpr int kFadeFrames = 15;
constexpr int kQuietFrames = 30; // so long must nothing else go on before the party has arrived, as for TestJump
constexpr int kWaveDelay = 20;
constexpr int kWonFrames = 60, kDefeatedFrames = 45;
constexpr int kAnnounceFrames = 75; // that the number of a wave is there
constexpr f32 kWaveRadius = 2.5f; // the enemies stand around the middle

Phase sPhase = Phase::None;
int sPhaseFrames = 0; // of the phase, or in a row that nothing else has gone on
bool sGoesBack = false; // from Phase::Leaving, else to the arena
bool sIsContinuing = false; // the party goes on from the copy right now
std::shared_ptr<const SavedGame> sCopy;

int sWave = 0;
bool sIsWaveThere = false; // else the one before is beaten, and it comes soon
int sWaveFrames = 0; // since it came, or since the one before was beaten
u32 sFrames = 0;
monado::time_attack::Result sResult{};
f32 sHealed = 0.0f;

struct Fighter {
    u32 id = 0;
    const Enemy* values = nullptr;
    bool isEngaged = false;
};
Fighter sFighters[monado::time_attack::kMaxEnemies];
const Enemy* sSpawning = nullptr; // whose object is just being made
// An art can hit several times, and those of others in between
struct ChanceArt {
    u32 actor = 0, frame = 0;
    const CAttackParam* art = nullptr;
};
ChanceArt sLastChanceArts[3]; // of each member

IUIWindow* sQuestion = nullptr;
bool sIsDefeatQuestion = false;

void setPhase(Phase phase) {
    sPhase = phase;
    sPhaseFrames = 0;
}

u32 getFrameRate() { return static_cast<u32>(CDeviceVI::getTargetFramerate()); }

const Wave& getWaveData() { return getChallenge().waves[sWave]; }

// A script, an event or a test moves the party or shows something else
bool isTakenAway() {
    return (gmGameFlags & (GAME_FLAG_MAP_JUMP | GAME_FLAG_EVENT | GAME_MASK_REALTIME_EVENT | GAME_MASK_EVENT_SCENE)) != 0;
}

bool isInArena() { return gmMapId == getChallenge().map && gmAreaId == getChallenge().area; }

// It is already there when the party comes back to it, before they can use it
bool isPortalSeen() {
    return isEnabled() && (!isActive() || sPhase == Phase::Returning) && gmMapId == kPortalMap && gmAreaId == kPortalArea &&
           CfGameManager::getStoryProgress() >= kFirstStoryStep && (gmGameFlags & GAME_FLAG_FIELD_READY) != 0;
}

constexpr page_drawing::Style kOrnament = {0x2A1A0400, 0xFFE9A8FF, 0xFFFFFFFF, 0xFFFFFFFF};
f32 sPortalShown = 0.0f, sPromptShown = 0.0f; // from 0 to 1, as they appear

void updateShown(f32& shown, bool isThere, f32 frames) {
    shown = std::clamp(shown + (isThere ? 1.0f : -1.0f) / frames, 0.0f, 1.0f);
}

// The portal in the world, and the clock or what the portal is on the screen
class View {
public:
    void show(bool showsPortal) {
        mPortal.set(showsPortal);
        mDisplay.set(showsPortal || isActive());
    }

private:
    class Portal : public IScnRender {
    public:
        virtual void cbRenderBefore(CScn* scene);
        virtual bool isInWorld() const { return true; }
        void set(bool isThere) { setRender(*this, mIsThere, isThere, 1); }

    private:
        bool mIsThere = false;
    };

    class Display : public IScnRender {
    public:
        Display() : mPane({640.0f, 456.0f}, [](u8 alpha) { drawDisplay(alpha); }), mLayout(mPane) { mLayout.setSize({-320.0f, 228.0f, 320.0f, -228.0f}); }
        virtual void cbRenderBefore(CScn* scene);
        void set(bool isThere) { setRender(*this, mIsThere, isThere, 0xc); }

    private:
        static void drawDisplay(u8 alpha);

        page_drawing::Pane mPane;
        page_drawing::Layout mLayout;
        bool mIsThere = false;
    };

    static void setRender(IScnRender& render, bool& isThere, bool wanted, u32 priority) {
        if (isThere == wanted || gmScene == nullptr) return;
        isThere = wanted;
        wanted ? gmScene->addRenderCB(&render, priority, 0) : gmScene->removeRenderCB(&render);
    }

    Portal mPortal;
    Display mDisplay;
};

View& getView() {
    static View view;
    return view;
}

void View::Portal::cbRenderBefore(CScn*) {
    if ((gmPauseFlags & PAUSE_FLAG_EXITING) || (gmGameFlags & GAME_MASK_REALTIME_EVENT) || !isPortalSeen()) return;
    const CScnItemCamera* camera = gmScene->findViewCamera(gmCurrentView);
    if (camera == nullptr) return;
    ml::CMat34 view = camera->mTransform.mLocalMat;
    PSMTXInverse(view.mtx, view.mtx);
    GXSetProjection(camera->mProjMtx2.mtx, GX_PERSPECTIVE);
    GXLoadPosMtxImm(view.mtx, GX_PNMTX0);
    GXSetCurrentMtx(GX_PNMTX0);
    GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
    GXSetNumIndStages(0);
    portal::draw(kPortalPos.x, kPortalPos.y, kPortalPos.z, static_cast<f32>(gmFrameCounter % 100000) / 30.0f, sPortalShown, portal::RED,
                 camera->mTransform.mLocalMat);
}

void View::Display::cbRenderBefore(CScn*) {
    if (!isMenuEnabled() || (gmPauseFlags & PAUSE_FLAG_EXITING) || CMenuTimeAttack::isCreated() || isTakenAway()) {
        return;
    }
    GXSetZMode(GX_FALSE, GX_NEVER, GX_FALSE);
    nw4r::lyt::DrawInfo drawInfo;
    SetWideLocAdjust(&drawInfo);
    drawHud(0.0f, 224.0f, 0.7f, [&](int) { drawLayout(&mLayout, &drawInfo, 0, 1); });
}

// The button is in the place of the left screw
void drawPrompt(u8 alpha) {
    using namespace page_drawing;
    constexpr f32 kWidth = 176.0f, kX = -kWidth * 0.5f, kY = 112.0f, kButton = 26.0f, kScrew = 16.0f;
    constexpr int kConfirm = 0x2b; // row of the button in MNU_kyeassign
    const char* const buttons = CfGameManager::isClassicController(-1) ? "fileID_2" : "fileID_1";
    drawPlate(getCommonPicture, kX, kY, kWidth, alpha);
    drawPicture(getCommonPicture(MakeTplNameSysFile(BdatGetU16ByTableKey("MNU_kyeassign", buttons, kConfirm))),
                kX + kScrew - kButton * 0.5f, kY - 1.0f - kButton * 0.5f, kButton, kButton, alpha);
    drawText(L"Time Attack", 0.0f, kY - 1.0f, 19.0f, inColor(kTagText), alpha, Align::Center);
}

void drawClock(u8 alpha) {
    using namespace page_drawing;
    constexpr f32 kWidth = 148.0f, kDigit = 15.0f, kColon = 9.0f;
    // Stay below the nameplate for the whole challenge when the setting is on so the clock does not jump between targets.
    const f32 y = enemy_nameplate::getTimeAttackClockY(monado::config::getTopEnemyNameplate());
    const u32 seconds = monado::time_attack::getSeconds(sFrames, getFrameRate());
    const nw4r::ut::Font* font = CUICfManager::getBattleFont03();
    const Style style = sPhase == Phase::Won ? kGold : kSilver;
    drawPlate(getCommonPicture, -kWidth * 0.5f, y, kWidth, alpha);
    wchar_t text[16];
    writeTime(text, seconds);
    // Each digit has its place, so that nothing moves while the time runs
    const int length = static_cast<int>(std::wcslen(text));
    f32 x = -0.5f * (kDigit * static_cast<f32>(length - 1) + kColon);
    for (int i = 0; i < length; i++) {
        const wchar_t letter[] = {text[i], L'\0'};
        const f32 width = text[i] == L':' ? kColon : kDigit;
        drawText(letter, x + width * 0.5f, y - 1.0f, 27.0f, style, alpha, Align::Center, font);
        x += width;
    }
    std::swprintf(text, std::size(text), L"WAVE %d/%d", sWave + 1, getChallenge().waveCount);
    drawText(text, 0.0f, y + 28.0f, 21.0f, kGold, alpha, Align::Center, CUICfManager::getBattleFont01());
}

// The number of a new wave in the middle, between two ornaments. It comes a little too large, and settles
void drawAnnouncement(u8 alpha) {
    using namespace page_drawing;
    const int left = kAnnounceFrames - sWaveFrames;
    if (sPhase != Phase::Fighting || !sIsWaveThere || left <= 0) return;
    const f32 come = std::min(1.0f, static_cast<f32>(sWaveFrames) / 8.0f), go = std::min(1.0f, static_cast<f32>(left) / 15.0f);
    const f32 size = 1.0f + 0.35f * (1.0f - come) * (1.0f - come);
    const u8 shown = static_cast<u8>(static_cast<f32>(alpha) * come * go);
    constexpr f32 kOrnamentWidth = 32.0f, kOrnamentHeight = 67.0f;
    const f32 y = enemy_nameplate::getTimeAttackAnnouncementY(monado::config::getTopEnemyNameplate());
    wchar_t text[16];
    std::swprintf(text, std::size(text), L"WAVE %d", sWave + 1);
    drawText(text, 0.0f, y, 50.0f * size, kGold, shown, Align::Center, CUICfManager::getBattleFont01());
    TPLPalette* ornament = getCommonPicture("mf80_info00_tgmk02.tpl");
    const f32 beside = 96.0f * size + 14.0f * (1.0f - go);
    drawPicture(ornament, -beside - kOrnamentWidth, y - kOrnamentHeight * 0.5f, kOrnamentWidth, kOrnamentHeight, shown, kOrnament);
    drawPicture(ornament, beside, y - kOrnamentHeight * 0.5f, kOrnamentWidth, kOrnamentHeight, shown, kOrnament, {1.0f, 0.0f, 0.0f, 1.0f});
}

void View::Display::drawDisplay(u8 alpha) {
    if (!isActive()) {
        if (sPromptShown > 0.0f) drawPrompt(static_cast<u8>(static_cast<f32>(alpha) * sPromptShown));
        return;
    }
    if (sPhase == Phase::Leaving || sPhase == Phase::Entering || sPhase == Phase::Returning || sPhase == Phase::Interrupted) {
        return;
    }
    drawClock(alpha);
    drawAnnouncement(alpha);
}

CfObjectEne* findEnemy(const Fighter& fighter) {
    return fighter.id == 0 ? nullptr : ::getObjectEne(findObjectById(static_cast<int>(fighter.id)));
}

bool isBeaten(const Fighter& fighter) {
    CfObjectEne* enemy = findEnemy(fighter);
    return enemy == nullptr || enemy->isDead();
}

void spawnWave() {
    const Wave& wave = getWaveData();
    const ml::CVec3 middle(wave.place.x, wave.place.y, wave.place.z);
    const CfObjectMove* leader = CfGameManager::getPlayer(0);
    const ml::CVec3 target = leader != nullptr ? leader->mPos : middle;
    for (int i = 0; i < monado::time_attack::kMaxEnemies; i++) {
        sFighters[i] = {};
        if (i >= wave.count) continue;
        const f32 angle = 6.2831853f * static_cast<f32>(i) / static_cast<f32>(wave.count);
        const ml::CVec3 pos = middle + ml::CVec3(std::sin(angle) * kWaveRadius, 0.0f, std::cos(angle) * kWaveRadius);
        sSpawning = &wave.enemies[i];
        CfObject* object = CfGameManager::createEnemyByName("BTL_enelist", sSpawning->row, 0, 0);
        sSpawning = nullptr;
        if (object == nullptr) continue;
        auto* enemy = static_cast<CfObjectEne*>(object);
        enemy->warpToGround(&pos, 1000.0f);
        enemy->snapRotYDeg(std::atan2(target.x - pos.x, target.z - pos.z) * 57.29578f);
        sFighters[i] = {enemy->mObjectId, &wave.enemies[i], wave.isWaiting};
    }
    sIsWaveThere = true;
    sWaveFrames = 0;
}

// All of a wave but those that wait attack as soon as they are there
void engageWave() {
    CBattleManager* battle = CBattleManager::getInstance();
    CfObjectActor* leader = players::get(0);
    if (battle == nullptr || leader == nullptr) return;
    for (Fighter& fighter : sFighters) {
        CfObjectEne* enemy = findEnemy(fighter);
        if (fighter.isEngaged || enemy == nullptr || enemy->isDead() || enemy->mModel == nullptr || enemy->mTarget[0] == nullptr) {
            continue;
        }
        fighter.isEngaged = true;
        enemy->setTargetId(leader->getObjectId());
        battle->registerBattleActor(enemy);
        enemy->addHate(leader, 1.0f, 0.0f, 0.0f);
    }
}

void beginChallenge() {
    sWave = 0;
    sIsWaveThere = false;
    sFrames = 0;
    sResult = {};
    sHealed = 0.0f;
    std::fill(std::begin(sLastChanceArts), std::end(sLastChanceArts), ChanceArt{});
    setPhase(Phase::Fighting);
    spawnWave();
}

void updateFight() {
    if ((gmGameFlags & GAME_FLAG_TIME_STOP) == 0) {
        sFrames++; // also while a chain attack or a vision stops the enemies
    }
    if (!sIsWaveThere) {
        if (++sWaveFrames >= kWaveDelay) spawnWave();
        return;
    }
    sWaveFrames++;
    engageWave();
    const int count = getWaveData().count;
    if (!std::all_of(sFighters, sFighters + count, isBeaten)) return;
    std::fill(std::begin(sFighters), std::end(sFighters), Fighter{});
    sIsWaveThere = false;
    sWaveFrames = 0;
    if (sWave + 1 < getChallenge().waveCount) {
        sWave++;
        return;
    }
    get(sResult, Category::Time) = monado::time_attack::getSeconds(sFrames, getFrameRate());
    get(sResult, Category::Heals) = static_cast<u32>(sHealed);
    setPhase(Phase::Won);
}

void leaveTo(bool goesBack) {
    sGoesBack = goesBack;
    std::fill(std::begin(sFighters), std::end(sFighters), Fighter{});
    setPhase(Phase::Leaving);
}

void updateLeaving() {
    if (sPhaseFrames == 1) {
        CfGameManager::enablePadFlags(PAD_MASK_BUTTONS, false); // the next map gives them back
        CfGameManager::startFade(kFadeFrames, ml::CCol4(0.0f, 0.0f, 0.0f, 1.0f), 1);
    }
    // The way to another map cannot begin while one is on its way or still loads
    if (sPhaseFrames <= kFadeFrames + 1 || isTakenAway() || CfGameManager::hasSceneCommands()) return;
    sIsContinuing = true;
    const bool isDone = CfNandManager::continueCopy(*sCopy);
    sIsContinuing = false;
    if (isDone) { // else a save is being written: again in the next frame
        setPhase(sGoesBack ? Phase::Returning : Phase::Entering);
    }
}

bool hasArrived() {
    sPhaseFrames = test_jump::findObstacle()[0] == '\0' ? sPhaseFrames : 0;
    return sPhaseFrames >= kQuietFrames;
}

void ask(bool isDefeat) {
    IUIWindow* window = isDefeat ? CUIWindowManager::createSysWinSelect("Defeated. Try the challenge again?", "Leave", "Try again")
                                 : CUIWindowManager::createSysWinSelect("Give up the challenge?", "Give up", "Go on");
    if (window == nullptr) return; // again in the next frame
    sQuestion = window;
    sIsDefeatQuestion = isDefeat;
    CfGameManager::setTimeStop(true);
    setPhase(Phase::Asking);
}

void updateQuestion() {
    int answer = 0;
    CUIWindowManager* manager = CUIWindowManager::spInstance;
    if (manager != nullptr &&
        std::find(manager->mWindowList.begin(), manager->mWindowList.end(), sQuestion) != manager->mWindowList.end()) {
        answer = sQuestion->mSelectNum;
        if (answer < 1) return;
    } else { // something else has closed it, like the way to another map
        answer = sIsDefeatQuestion ? 1 : 2;
    }
    sQuestion = nullptr;
    CfGameManager::setTimeStop(false);
    if (answer == 1) {
        leaveTo(true);
    } else if (sIsDefeatQuestion) {
        leaveTo(false);
    } else {
        setPhase(Phase::Fighting);
    }
}

void endChallenge() {
    if (sPhase == Phase::Asking) CfGameManager::setTimeStop(false);
    sPhase = Phase::None;
    sPhaseFrames = 0;
    sGoesBack = false;
    sCopy.reset();
    sWave = sWaveFrames = 0;
    sIsWaveThere = false;
    sFrames = 0;
    sResult = {};
    sHealed = 0.0f;
    std::fill(std::begin(sFighters), std::end(sFighters), Fighter{});
    sSpawning = nullptr;
    std::fill(std::begin(sLastChanceArts), std::end(sLastChanceArts), ChanceArt{});
    sQuestion = nullptr;
}

void updatePortal() {
    if (canUsePortal() && !CMenuTimeAttack::isCreated() &&
        (CfGameManager::getCurrentPad()->mPressedButtonFlags & getPadConfigEntry(BUTTON_TALK)) != 0) {
        CUICfManager::createTimeAttackMenu(CMenuTimeAttack::Mode::Entry);
    }
}

} // namespace

void writeTime(wchar_t (&text)[16], u32 seconds) {
    std::swprintf(text, std::size(text), L"%u:%02u", static_cast<unsigned>(seconds / 60), static_cast<unsigned>(seconds % 60));
}

bool isEnabled() { return monado::profiles::isEnhanced(); }

bool isActive() { return sPhase != Phase::None; }

Phase getPhase() { return sPhase; }

const char* getPhaseName() {
    static const char* const names[] = {"", "leaving", "entering", "fighting", "won", "results", "defeated", "asking", "interrupted", "returning"};
    return names[static_cast<int>(sPhase)];
}

const Challenge& getChallenge() { return monado::time_attack::kHumbleBeginnings; }

int getWave() { return sWave; }

u32 getFrames() { return sFrames; }

const monado::time_attack::Result& getResult() { return sResult; }

bool isPortalThere() {
    return !isActive() && isPortalSeen();
}

void addGlow(std::vector<scenery_lamps::Glow>& glows) {
    if (sPortalShown <= 0.0f || !isPortalSeen()) return;
    constexpr f32 kRadius = 16.0f, kFalloff = 0.08f; // as a small ether deposit
    constexpr int kEvening = 1075, kMorning = 359; // in minutes, as for the things of the maps that glow at night
    constexpr f32 kByDay = 0.3f; // the grass is bright enough then
    u16 hour = 0, minute = 0;
    CfGameManager::getClockTime(&hour, &minute);
    const f32 night = monado::getShareAtTime(kEvening, kMorning, static_cast<int>(hour * 60 + minute) * 60);
    const f32 share = sPortalShown * (kByDay + (1.0f - kByDay) * night);
    glows.push_back({&kPortalPos, nullptr, ml::CVec3(kPortalPos.x, kPortalPos.y + 1.8f, kPortalPos.z),
                     ml::CCol3(1.7f * share, 0.5f * share, 0.24f * share), kRadius, kFalloff});
}

bool canUsePortal() {
    const CfObjectMove* leader = CfGameManager::getPlayer(0);
    if (!isPortalThere() || leader == nullptr || players::getCount() > 1) return false;
    const ml::CVec3 way = leader->mPos - kPortalPos;
    return way.x * way.x + way.z * way.z < kPortalReach * kPortalReach && std::abs(way.y) < kPortalHeight &&
           CfGameManager::isLeaderFree(0) && !CMainMenu::isOpen() && !CUIWindowManager::isBlocking(0) &&
           test_jump::findObstacle()[0] == '\0' && player_menus::canTravel();
}

bool start() {
    if (isActive() || !isEnabled() || players::getCount() > 1) return false;
    sCopy = CfNandManager::copyGame();
    if (sCopy == nullptr) return false;
    leaveTo(false);
    return true;
}

void finish() {
    if (sPhase == Phase::Results) leaveTo(true);
}

void askToLeave() {
    // The question stops the time and lets it go on at the usual speed, so not while something else has changed that
    const CBattleManager* battle = CBattleManager::getInstance();
    if (sPhase == Phase::Fighting && (gmGameFlags & GAME_MASK_BUSY) == 0 && !CfGameManager::isSceneStopped() &&
        !CUIWindowManager::isBlocking(0) && !CMenuTutorial::isCreated() && !CMenuVision::isShownInHalf(0) &&
        (battle == nullptr || !battle->isChainActive())) {
        ask(false);
    }
}

void update() {
    getView().show(isPortalSeen());
    updateShown(sPortalShown, isPortalSeen(), 20.0f);
    updateShown(sPromptShown, canUsePortal(), 5.0f);
    if (!isActive()) {
        updatePortal();
        return;
    }
    sPhaseFrames++;
    // A test, an event or a script can take the party away
    if ((sPhase == Phase::Fighting || sPhase == Phase::Won || sPhase == Phase::Defeated) &&
        (!isInArena() || isTakenAway())) {
        sPhase == Phase::Defeated ? leaveTo(true) : setPhase(Phase::Interrupted); // the dead cannot go on elsewhere
    }
    switch (sPhase) {
    case Phase::None:
        break;
    case Phase::Leaving:
        updateLeaving();
        break;
    case Phase::Entering:
        if (hasArrived()) isInArena() ? beginChallenge() : leaveTo(true);
        break;
    case Phase::Fighting:
        updateFight();
        break;
    case Phase::Won:
        if (sPhaseFrames >= kWonFrames && test_jump::findObstacle()[0] == '\0' &&
            CUICfManager::createTimeAttackMenu(CMenuTimeAttack::Mode::Results) != nullptr) {
            setPhase(Phase::Results);
        }
        break;
    case Phase::Results:
        if (!CMenuTimeAttack::isCreated()) finish(); // something else has closed it
        break;
    case Phase::Defeated:
        if (sPhaseFrames >= kDefeatedFrames && !CfGameManager::isSceneStopped()) ask(true);
        break;
    case Phase::Asking:
        updateQuestion();
        break;
    case Phase::Interrupted:
        if (hasArrived()) leaveTo(true);
        break;
    case Phase::Returning:
        // At once, as what happens then is no part of the challenge: a fight counts for quests again
        if (test_jump::isMapReady()) endChallenge();
        break;
    }
}

void reset() {
    endChallenge();
    sPortalShown = sPromptShown = 0.0f;
    getView().show(false);
}

void beginContinue() {
    if (!sIsContinuing) reset();
}

bool changeDestination(u32& mapId, u32& areaId, CfNandPartySnapshot& places) {
    if (!sIsContinuing) return false;
    if (sGoesBack) {
        CBattleManager::getInstance()->mPartyGauge.setClamped(static_cast<s32>(places.mPartyGauge)); // a load empties it
        return false;
    }
    const Challenge& challenge = getChallenge();
    mapId = challenge.map;
    areaId = challenge.area;
    for (int i = 0; i < 3; i++) {
        const f32 side = i == 0 ? 0.0f : i == 1 ? 1.5f : -1.5f;
        places.mEntry[i].mPos = ml::CVec3(challenge.start.x + side, challenge.start.y, challenge.start.z);
        places.mEntry[i].mAngle = challenge.yaw;
    }
    places.mPartyGauge = 0;
    return true;
}

// Also the way back: the arena may be the map where the portal is.
bool hidesOtherEnemies() {
    return isActive() && sPhase != Phase::Interrupted && sPhase != Phase::Returning && isInArena();
}

void changeEnemy(CfObjectEne& enemy) {
    const Enemy* values = sSpawning;
    for (const Fighter& fighter : sFighters) {
        if (fighter.id != 0 && fighter.id == enemy.mObjectId) values = fighter.values;
    }
    if (values == nullptr) return;
    CActorStats& stats = *enemy.getTableStats();
    stats.level = values->level;
    stats.hp = stats.maxHp = static_cast<f32>(values->hp);
    stats.str = values->strength;
    stats.eth = values->ether;
    stats.agi = values->agility;
    stats.elemPhx = values->physicalDefense;
    stats.doubleAttack = values->doubleAttack;
    stats.counter = values->counter;
    stats.delay = values->delay;
    enemy.setCurrentStats(&stats);
    enemy.setScale(values->scale);
    // Nobody learns anything from them, and they leave nothing behind
    enemy.mExp = enemy.mAp = 0;
    enemy.mDropVlb = 0;
    enemy.mActorFlags |= CActorParam::ACTOR_FLAG_NO_REWARDS;
    if (getWaveData().isWaiting) {
        enemy.setDetects(CActorParam::DETECT_SIGHT);
        enemy.setSearchRange(5.0f);
    }
}

bool handleDefeat() {
    if (!isActive() || sPhase == Phase::Returning) return false;
    if (sPhase == Phase::Interrupted) {
        leaveTo(true);
    } else if (sPhase == Phase::Fighting) {
        CBattleManager* battle = CBattleManager::getInstance();
        if (battle != nullptr && battle->getActiveVision() != nullptr) {
            battle->mVision.end(1);
            gmScene->setTimeScale(1.0f);
        }
        setPhase(Phase::Defeated);
    }
    return true;
}

void noteHeal(CfObjectActor& actor, f32 hp) {
    if (sPhase != Phase::Fighting || hp <= 0.0f || (actor.mKindFlags & CfObject::KIND_PC) == 0 ||
        !actor.hasActorStatus(ACTOR_STATE_IN_BATTLE)) {
        return;
    }
    sHealed += std::min(hp, std::max(actor.getMaxHp() - actor.getHp(), 0.0f)); // only what they had lost
}

void noteChainAttack() {
    if (sPhase != Phase::Fighting) return;
    get(sResult, Category::ChainAttacks)++;
}

void noteChainArt() {
    if (sPhase == Phase::Fighting) get(sResult, Category::ChainArts)++;
}

void noteVisionTag() {
    if (sPhase == Phase::Fighting) get(sResult, Category::VisionTags)++;
}

void noteStatus(CfObjectActor* giver, CfObjectActor& target, const CBattleStateEntry& status) {
    if (sPhase != Phase::Fighting || giver == nullptr || (giver->mKindFlags & CfObject::KIND_PC) == 0) return;
    const bool isEnemy = (target.mKindFlags & CfObject::KIND_ENE) != 0;
    if (isEnemy ? isDebuffStatus(status.mId) : isBuffStatus(status.mId)) get(sResult, Category::Statuses)++;
    if (isEnemy && status.mId == BATTLE_STATUS_DOWN) get(sResult, Category::Topples)++;
}

void noteChanceArt(CfObjectActor& actor, const CAttackParam* art) {
    if (sPhase != Phase::Fighting || (actor.mKindFlags & CfObject::KIND_PC) == 0) return;
    ChanceArt* last = std::find_if(std::begin(sLastChanceArts), std::end(sLastChanceArts),
                                   [&](const ChanceArt& entry) { return entry.actor == actor.mObjectId || entry.actor == 0; });
    if (last == std::end(sLastChanceArts)) return;
    const bool isSame = last->actor == actor.mObjectId && last->art == art && sFrames - last->frame < 2 * getFrameRate();
    *last = {actor.mObjectId, sFrames, art};
    if (!isSame) get(sResult, Category::ChanceArts)++;
}

} // namespace time_attack
} // namespace cf
