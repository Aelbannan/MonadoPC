#include "kyoshin/cf/chain/CChainCombo.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/cf/CfMapEffectManager.hpp"
#include <monolib/math/Random.hpp>
#include <algorithm>
#include "kyoshin/cf/chain/CChainEffect.hpp"
#include "kyoshin/menu/CMenuBattleChain.hpp"
#include "kyoshin/CUIWindowManager.hpp"
#include "kyoshin/cf/CBattleManager.hpp" // PC version

// name-guess: after CChainCombo::payout; chances of 5, 20 and 75 percent.
static int sChainComboPayoutValues[3] = {0x708, 0x4b0, 0x258};

namespace cf{
    CChainCombo::CChainCombo(){
        mArtsType = 0;
        mComboCount = 0;
        mPending = false;
        mGauge.reset();
        CMenuBattleChain::requestCancel();
    }

    void CChainCombo::reset(){
        mArtsType = 0;
        mComboCount = 0;
        mPending = false;
        mGauge.reset();
        CMenuBattleChain::requestCancel();
    }
}

bool cf::CChainCombo::isEndedBy(int artsType) const {
    return mComboCount > 0 && artsType != mArtsType && artsType != 8 && mArtsType != 8;
}

bool cf::CChainCombo::update(CfObjectActor* actor) {
    int newArtsType = actor->getSelectedMove()->mArts->mChainType;
    int oldArtsType = mArtsType;

    // Another colour starts again. Colour 8 goes with every other.
    bool changed;
    if (newArtsType == 8) {
        changed = false;
    } else if (oldArtsType == 8) {
        changed = false;
    } else {
        changed = newArtsType != oldArtsType;
    }
    if (changed) {
        mComboCount = 0;
    }

    mArtsType = newArtsType;
    CUIWindowManager::createBattleChain(newArtsType);

    const bool isLinked = mComboCount > 0;
    if (CBattleManager::getInstance()->mChain.isEnhancedChain()) { // PC version
        mComboCount = std::min(mComboCount + 1, enhanced_chain::kLinkMax);
        mGauge.mVal0 = mGauge.mVal1 = enhanced_chain::linkMultiplier(mComboCount) - 1.0f;
    } else if (mComboCount < 5) {
        mComboCount++;
        mGauge.set((float)mComboCount);
    }
    return isLinked;
}

void cf::CChainCombo::payout(CfObjectActor* actor) {
    if (mPending) {
        cf::CfObjectActor* vobj = getObjectActor(findObjectById(
            actor->getTargetId()));
        if (vobj == nullptr) {
            return;
        }

        int rand = ml::math::mtRand(100);
        int value;
        if (rand < 5) {
            value = sChainComboPayoutValues[0];
        } else if (rand < 25) {
            value = sChainComboPayoutValues[1];
        } else {
            value = sChainComboPayoutValues[2];
        }

        vobj->addFaintGauge(value);
        chainStartEffect(0xbf, vobj);
    }
    mPending = false;
}
