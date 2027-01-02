#include "kyoshin/cf/ToppleLockout.hpp"

#include "kyoshin/cf/CBattleManager.hpp"
#include "kyoshin/cf/CfSoundMan.hpp"
#include "kyoshin/cf/CVision.hpp"
#include "kyoshin/cf/CustomStatuses.hpp"
#include "kyoshin/cf/object/CActorParam.hpp"
#include "kyoshin/cf/object/CBattleState.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/menu/CMenuBattleDamage.hpp"
#include "monado/profiles.hpp"

#include <cmath>
#include <cstring>
#include <vector>

namespace cf::topple_lockout {
namespace {

constexpr u16 kIconSize = 32;
ReactionTriggerTracker sReactionTracker{};

void setPixel(std::vector<u8>& rgba, int x, int y, u8 r, u8 g, u8 b, u8 a) {
    if (x < 0 || y < 0 || x >= kIconSize || y >= kIconSize) return;
    const size_t idx = static_cast<size_t>((y * kIconSize + x) * 4);
    rgba[idx + 0] = r;
    rgba[idx + 1] = g;
    rgba[idx + 2] = b;
    rgba[idx + 3] = a;
}

// Draws a crisp 32x32 golden-amber shield emblem for Unstoppable Lockout.
std::vector<u8> makeUnstoppableIcon() {
    std::vector<u8> rgba(kIconSize * kIconSize * 4, 0);
    for (int y = 0; y < kIconSize; ++y) {
        for (int x = 0; x < kIconSize; ++x) {
            const float dx = static_cast<float>(x) - 15.5f;
            const float dy = static_cast<float>(y) - 15.5f;
            // Shield silhouette: flat-ish top, rounded sides, tapered bottom.
            const float halfW = (y < 16) ? 11.5f : (11.5f * (1.0f - (static_cast<float>(y - 16) / 14.0f) * 0.85f));
            const bool inShield = y >= 3 && y <= 28 && std::fabs(dx) <= halfW;
            if (!inShield) continue;
            const bool border = y <= 5 || y >= 26 || std::fabs(dx) >= halfW - 2.2f;
            if (border) {
                setPixel(rgba, x, y, 255, 208, 72, 255); // Gold border
            } else {
                // Dark bronze interior with bright vertical lock/chevron bar
                const bool centerMark = (std::fabs(dx) <= 2.4f && y >= 9 && y <= 22) ||
                                        (std::fabs(dy + 1.5f) <= 2.0f && std::fabs(dx) <= 6.0f);
                if (centerMark) {
                    setPixel(rgba, x, y, 255, 240, 180, 255);
                } else {
                    setPixel(rgba, x, y, 128, 62, 18, 235);
                }
            }
        }
    }
    return rgba;
}

// Draws a crisp 32x32 orange-red cracked impact emblem for Crushed.
std::vector<u8> makeCrushedIcon() {
    std::vector<u8> rgba(kIconSize * kIconSize * 4, 0);
    for (int y = 0; y < kIconSize; ++y) {
        for (int x = 0; x < kIconSize; ++x) {
            const float dx = static_cast<float>(x) - 15.5f;
            const float dy = static_cast<float>(y) - 15.5f;
            const float dist = std::sqrt(dx * dx + dy * dy);
            if (dist > 13.5f) continue;
            if (dist >= 11.2f) {
                setPixel(rgba, x, y, 255, 110, 48, 255); // Bright orange-red ring
            } else {
                // Diagonal X-crack across a dark crimson disc
                const bool crack = std::fabs(dx - dy) <= 1.8f || std::fabs(dx + dy) <= 1.8f;
                if (crack && dist <= 9.5f) {
                    setPixel(rgba, x, y, 255, 224, 140, 255);
                } else {
                    setPixel(rgba, x, y, 120, 24, 24, 235);
                }
            }
        }
    }
    return rgba;
}

// Draws a crisp 32x32 cyan-violet starburst emblem for Burst (Spike suppression).
std::vector<u8> makeBurstIcon() {
    std::vector<u8> rgba(kIconSize * kIconSize * 4, 0);
    for (int y = 0; y < kIconSize; ++y) {
        for (int x = 0; x < kIconSize; ++x) {
            const float dx = static_cast<float>(x) - 15.5f;
            const float dy = static_cast<float>(y) - 15.5f;
            const float dist = std::sqrt(dx * dx + dy * dy);
            if (dist > 13.5f) continue;
            // 4-point star + outer ring
            const float manhattan = std::fabs(dx) + std::fabs(dy);
            const bool star = (manhattan <= 10.5f && (std::fabs(dx) <= 3.2f || std::fabs(dy) <= 3.2f)) || dist <= 4.5f;
            if (star) {
                setPixel(rgba, x, y, 160, 240, 255, 255);
            } else if (dist >= 11.2f) {
                setPixel(rgba, x, y, 150, 110, 255, 255);
            } else {
                setPixel(rgba, x, y, 48, 28, 108, 230);
            }
        }
    }
    return rgba;
}

s32 readStatusValue(cf::CfObjectActor* actor, u32 statusId) {
    if (actor == nullptr || !actor->isStatusActive(statusId)) {
        return 0;
    }
    cf::CBattleStateEntry* entry = actor->findStatusEntry(statusId);
    return entry != nullptr ? entry->mValue : 0;
}

f32 fallbackBaseDamage(cf::CfObjectActor* giver) {
    if (giver == nullptr) return 50.0f;
    const cf::CActorStats* stats = giver->getCurrentStats();
    if (stats != nullptr && stats->str > 0) {
        return static_cast<f32>(stats->str) * 1.5f;
    }
    return 50.0f;
}

} // namespace

void registerBuiltinStatuses() {
    if (cf::custom_statuses::findByKey(kKeyUnstoppable) == nullptr) {
        cf::custom_statuses::Spec spec;
        spec.key = kKeyUnstoppable;
        spec.name = kNameUnstoppable;
        spec.helpText = kHelpUnstoppable;
        spec.kind = cf::custom_statuses::Kind::Buff;
        spec.isEnemyAura = false;
        spec.customIconWidth = kIconSize;
        spec.customIconHeight = kIconSize;
        spec.customIconRgba = makeUnstoppableIcon();
        cf::custom_statuses::registerBuiltin(std::move(spec));
    }

    if (cf::custom_statuses::findByKey(kKeyCrushed) == nullptr) {
        cf::custom_statuses::Spec spec;
        spec.key = kKeyCrushed;
        spec.name = kNameCrushed;
        spec.helpText = kHelpCrushed;
        spec.kind = cf::custom_statuses::Kind::Debuff;
        spec.customIconWidth = kIconSize;
        spec.customIconHeight = kIconSize;
        spec.customIconRgba = makeCrushedIcon();
        cf::custom_statuses::registerBuiltin(std::move(spec));
    }

    if (cf::custom_statuses::findByKey(kKeyBurstSpikeSuppress) == nullptr) {
        cf::custom_statuses::Spec spec;
        spec.key = kKeyBurstSpikeSuppress;
        spec.name = kNameBurst;
        spec.helpText = kHelpBurst;
        spec.kind = cf::custom_statuses::Kind::Debuff;
        spec.customIconWidth = kIconSize;
        spec.customIconHeight = kIconSize;
        spec.customIconRgba = makeBurstIcon();
        cf::custom_statuses::registerBuiltin(std::move(spec));
    }
}

u16 getUnstoppableStatusId() {
    return cf::custom_statuses::getIdByKey(kKeyUnstoppable);
}

u16 getCrushedStatusId() {
    return cf::custom_statuses::getIdByKey(kKeyCrushed);
}

u16 getBurstStatusId() {
    return cf::custom_statuses::getIdByKey(kKeyBurstSpikeSuppress);
}

bool isUnstoppable(cf::CActorParam* actor) {
    if (actor == nullptr || !monado::profiles::isEnhanced()) return false;
    const u16 id = getUnstoppableStatusId();
    return id != 0 && actor->isStatusActive(id);
}

bool isCrushed(cf::CActorParam* actor) {
    if (actor == nullptr || !monado::profiles::isEnhanced()) return false;
    const u16 id = getCrushedStatusId();
    return id != 0 && actor->isStatusActive(id);
}

bool isSpikeSuppressed(cf::CActorParam* actor) {
    if (actor == nullptr) return false;
    if (actor->isStatusActive(cf::BATTLE_STATUS_AURA_SEAL)) return true;
    if (!monado::profiles::isEnhanced()) return false;
    const u16 id = getBurstStatusId();
    return id != 0 && actor->isStatusActive(id);
}

void onDownRemoved(cf::CActorParam* actor, const cf::CBattleStateEntry* entry) {
    if (actor == nullptr) return;
    actor->mToppleDazeSpent = false;

    if (!monado::profiles::isEnhanced() || entry == nullptr) return;
    // Only trigger Lockout when Topple expires naturally on a living enemy in battle.
    if (entry->mTimeLeft > 0.0f) return;
    cf::CfObjectActor* owner = actor->getOwner();
    if (owner == nullptr || (owner->mKindFlags & cf::CfObject::KIND_ENE) == 0) return;
    if (actor->isDead()) return;

    const LockoutTier tier = resolveLockoutTier(
        static_cast<u16>(owner->mDataIndex),
        static_cast<u8>(actor->mNamed),
        static_cast<u8>(actor->getFamily()),
        static_cast<s32>(actor->getBaseLevel()),
        actor->getLockoutTag());
    const f32 duration = getLockoutDurationSeconds(tier);
    if (duration <= 0.0f) return;

    const u16 unstoppableId = getUnstoppableStatusId();
    if (unstoppableId == 0) return;

    cf::CBattleStateEntry lockout;
    std::memset(&lockout, 0, sizeof(lockout));
    lockout.mId = unstoppableId;
    lockout.mTimeLeft = duration;
    lockout.mTime = duration;
    lockout.mSource = cf::CBattleStateEntry::SOURCE_SELF_EVENT;
    actor->enterStatusEntry(&lockout);
}

void triggerCrush(cf::CfObjectActor* giver, cf::CfObjectActor* target, cf::CActorMove* move) {
    if (target == nullptr || target->isDead()) return;

    sReactionTracker.record(giver != nullptr ? giver->mObjectId : 0, target->mObjectId);

    // Consume Break, matching vanilla Topple.
    if (target->isStatusActive(cf::BATTLE_STATUS_BREAK)) {
        target->clearStatusId(cf::BATTLE_STATUS_BREAK);
    }

    // Apply 5s Crushed state.
    const u16 crushedId = getCrushedStatusId();
    if (crushedId != 0) {
        cf::CBattleStateEntry crushed;
        std::memset(&crushed, 0, sizeof(crushed));
        crushed.mId = crushedId;
        crushed.mTimeLeft = kCrushedDurationSeconds;
        crushed.mTime = kCrushedDurationSeconds;
        crushed.mGiverId = giver != nullptr ? giver->mObjectId : 0;
        crushed.mMoveSerial = move != nullptr ? move->mSerial : 0;
        target->enterStatusEntry(&crushed);
    }

    // Bonus Crush damage scaled by Topple Plus & Topple Up.
    const f32 hitDamage = (move != nullptr && move->mDamage > 0.0f) ? move->mDamage : 0.0f;
    const s32 topplePlus = readStatusValue(giver, cf::BATTLE_STATUS_DOWN_LONGER);
    const s32 toppleUp = readStatusValue(giver, cf::BATTLE_STATUS_DOWN_DAMAGE_UP);
    const s32 bonusDmg = computeCrushBonusDamage(hitDamage, fallbackBaseDamage(giver), topplePlus, toppleUp);

    if (bonusDmg > 0 && !target->isStatusActive(cf::BATTLE_STATUS_NO_DAMAGE)) {
        const cf::KillCredit credit(target, giver != nullptr ? giver->mObjectId : 0);
        target->applyDamage(-bonusDmg, cf::DAMAGE_TYPE_ADD, 0, 0);
    }
}

void triggerBurst(cf::CfObjectActor* giver, cf::CfObjectActor* target, cf::CActorMove* move) {
    if (target == nullptr || target->isDead()) return;

    sReactionTracker.record(giver != nullptr ? giver->mObjectId : 0, target->mObjectId);

    // Play the same SFX as Daze when Burst triggers.
    cf::CfSoundMan::playSound(cf::CfSoundMan::RECORD_COMMON, kBurstSoundId, 0, 0, 1.0f);

    // Consume Crushed.
    const u16 crushedId = getCrushedStatusId();
    if (crushedId != 0 && target->isStatusActive(crushedId)) {
        target->clearStatusId(crushedId);
    }

    // Apply 5s Burst (Spike suppression) before bonus damage so enterStatusEntry always shows
    // the floating debuff label and side notification even if the bonus damage kills the target.
    const u16 burstId = getBurstStatusId();
    if (burstId != 0) {
        cf::CBattleStateEntry burst;
        std::memset(&burst, 0, sizeof(burst));
        burst.mId = burstId;
        burst.mTimeLeft = kBurstSpikeSuppressSeconds;
        burst.mTime = kBurstSpikeSuppressSeconds;
        burst.mGiverId = giver != nullptr ? giver->mObjectId : 0;
        burst.mMoveSerial = move != nullptr ? move->mSerial : 0;
        target->enterStatusEntry(&burst);
    }

    // Bonus Burst damage scaled by Daze Plus & Daze Up.
    const f32 hitDamage = (move != nullptr && move->mDamage > 0.0f) ? move->mDamage : 0.0f;
    const s32 dazePlus = readStatusValue(giver, cf::BATTLE_STATUS_FAINT_LONGER);
    const s32 dazeUp = readStatusValue(giver, cf::BATTLE_STATUS_FAINT_DAMAGE_UP);
    const s32 bonusDmg = computeBurstBonusDamage(hitDamage, fallbackBaseDamage(giver), dazePlus, dazeUp);

    if (bonusDmg > 0 && !target->isStatusActive(cf::BATTLE_STATUS_NO_DAMAGE)) {
        const cf::KillCredit credit(target, giver != nullptr ? giver->mObjectId : 0);
        target->applyDamage(-bonusDmg, cf::DAMAGE_TYPE_ADD, 0, 0);
    }

    // Daze Tension synergy on Burst.
    if (giver != nullptr && giver->isStatusActive(cf::BATTLE_STATUS_FAINT_TENSION)) {
        cf::CBattleStateEntry* entry = giver->findStatusEntry(cf::BATTLE_STATUS_FAINT_TENSION);
        if (entry != nullptr) {
            giver->addTension(entry->mValue);
        }
    }

    // Grant Party Gauge.
    if (cf::CBattleManager* bm = cf::CBattleManager::getInstance()) {
        bm->mPartyGauge.addClamped(kBurstPartyGaugeGain, giver);

        // Interrupt active Vision if this enemy is its actor.
        if (cf::CVisionSub* sub = bm->mVision.getActiveSub()) {
            if (sub->mActorId == target->mObjectId &&
                (sub->mFlags & cf::CVisionSub::VISION_ATTACKER_STOPPED) == 0) {
                bm->mVision.applyChange(sub, cf::CVision::CHANGE_STOPPED, 1, giver);
            }
        }
    }

    // Interrupt any active enemy cast/action, then release RING_NO_NEW_ACTIONS
    // (preserving RING_STOPPED if Burst occurs during a Chain Attack).
    if (!target->isDead()) {
        target->rebootAction();
        target->ring.mFlags &= ~cf::CAIActionRing::RING_NO_NEW_ACTIONS;
    }
}

u32 getReactionTriggerCount() {
    return sReactionTracker.count;
}

bool didTriggerReactionSince(u32 prevCount, u32 giverId, u32 targetId) {
    return sReactionTracker.triggeredSince(prevCount, giverId, targetId);
}

} // namespace cf::topple_lockout
