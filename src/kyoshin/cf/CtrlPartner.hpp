#pragma once

#include "kyoshin/cf/CtrlPc.hpp"

namespace cf {

// PC version: the controller of the party members behind the leader. It is CtrlPc, the computer, until a second person
// steers the member (PlayerTwo.hpp). What concerns the camera, the target selection and the menus stays with the leader.
class CtrlPartner : public CtrlPc {
public:
    CtrlPartner(CfObjectMove* owner);
    virtual ~CtrlPartner() {}

    virtual void updateInput();
    virtual bool isMoveAngleAbsolute();
    virtual bool isTurnAllowed();
    virtual CPad* getActivePad() const;
    virtual CPad* getPad();
    virtual CScnItemCamera* getMoveCamera(CScn* scene);

private:
    void setHasPerson(bool hasPerson);
    void setSteered(bool isSteered);
    bool isHeldStill() const;
    void followBattle(CfObjectActor* leader);
    void updateTarget();
    void returnToEnemy();
    void pickTarget(int step); // -1 or 1 for the neighbour of the present one, 0 for the nearest
    void aim();
    void steer();
    void setDirectionFlags(CfObjectActor* target);
    void turnToTarget();
    void updateJump();
    void startPartyCommand();
    void useSelectedArts(CfObjectActor* leader);
    void useArtsOnAlly(int index);
    void keepNearLeader(CfObjectActor* leader);

    bool mHasPerson; // a second person has taken over this member
    bool mIsSteered; // and steers it in this frame
    bool mWasInBattle;
    u32 mEnemyId; // the last enemy that was the target
    int mFramesOnAlly; // since an art for a party member has ended
};

} // namespace cf
