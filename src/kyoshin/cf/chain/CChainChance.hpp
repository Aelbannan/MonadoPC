#pragma once

#include <types.h>
#include "kyoshin/cf/chain/CChainTimer.hpp"

namespace cf {
    class CfObjectActor;

    // Total damage of a chain, shown at its end.
    class CChainCounter {
    public:
        s32 mValue; //0x0

        void showTotal(); // name-guess
    };

    // The roll that decides whether a chain goes on.
    class CChainChance {
    public:
        // name-guess: named by use.
        CChainTimer mWait;    //0x0 frames until the button prompt opens
        s16 mRollCount;       //0x8 rolls that succeeded, 15 at most
        s16 mSpeedStep;       //0xA the prompt gets faster, up to step 3
        u8 mIsPerfect;        //0xC perfect button press: 20 points for the next roll
        u8 mPadding0D[3];     //0xD

        virtual ~CChainChance() {}

        void reset();
        void tickCount();
        void openPrompt(); // PC version: without a roll
        int rollActivation(CfObjectActor* target, CfObjectActor* source);
        int checkChanceRoll(CfObjectActor* objA, CfObjectActor* objB);
        static u16 getBaseChance(CfObjectActor* objA, CfObjectActor* objB); // PC version: without the button
        bool hasUsedAllPrompts() const; // PC version: in Enhanced mode
        bool rollEnhanced(s32 chance); // PC version: in Enhanced mode. Uses up the perfect button press
        int readButton(u8* out);

        CChainCounter mTotalDamage; //0x14
        int mForcedRoll = -1; // PC version: for tests, until the end of the chain: 1 succeeds, 0 fails
    };
}

// The play awards for the damage, the starter and the length of a chain.
void emitChainThresholdEvents(cf::CfObjectActor* actor);
void emitChainTallyEvents(unsigned int totalDamage);
void emitChainCountEvents(cf::CfObjectActor* actor);
