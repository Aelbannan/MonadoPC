#pragma once

#include <types.h>
#include "kyoshin/cf/CharacterDistance.hpp"
#include "kyoshin/cf/chain/CChainActorPc.hpp"
#include "kyoshin/cf/chain/CChainActorEne.hpp"

namespace cf {
    class CfObjectActor;

    // Fixed pool of chain participants: 3 party slots and the enemy slots (56 on the Wii), each
    // handed out round-robin from its own cursor.
    class CChainActorPool {
    public:
        static const int MAX_ENEMIES = character_distance::ENEMY_LIST_SIZE;
        static const int MAX_ACTORS = 3 + MAX_ENEMIES;

        CChainActorPc mPlayerActors[3]; //0x0
        CChainActorEne mEnemyActors[MAX_ENEMIES]; //0x180
        int mPlayerIndex;                //0x1D80
        int mEnemyIndex;                 //0x1D84

        CChainActorPool(){}
        ~CChainActorPool(){}

        void resetIndices();
        CChainActor* allocActor(CfObjectActor* obj);
    };
}
