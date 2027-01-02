#include "kyoshin/cf/chain/CChainCombo.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/cf/CfMapEffectManager.hpp"
#include <monolib/math/Random.hpp>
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

void cf::CChainCombo::update(CfObjectActor* actor, bool isHold) {
    int newArtsType = actor->getSelectedMove()->mArts->mChainType;
    if (CBattleManager::getInstance()->mChain.isFuelChain()) { // PC version
        chain_fuel::Link link{mArtsType, mComboCount};
        link.add(newArtsType, isHold);
        mArtsType = link.color;
        mComboCount = link.count;
        mGauge.mVal0 = mGauge.mVal1 = chain_fuel::linkMultiplier(link.count) - 1.0f;
        if (!isHold) CUIWindowManager::createBattleChain(newArtsType);
        return;
    }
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

    if (mComboCount < 5) {
        mComboCount++;
        mGauge.set((float)mComboCount);
    }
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
