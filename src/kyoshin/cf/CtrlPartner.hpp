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
    virtual void onSceneStopped() { mFieldSprint.reset(); }

    // The person, chest or point with ether that the second player can use now, or 0.
    void stayBehind(const ml::CVec3& leaderPos);
    u32 getObjectTargetId() const { return mIsSteered ? mObjectTargetId : 0; }
    // They have just pressed the button for a point, see CfMapMineManager.
    bool isUsingPoint() const { return mIsSteered && mIsUsingPoint; }
    // To their death, until the leader stands on something and the member is put next to them.
    bool hasFallen() const { return mHasFallen; }

private:
    void setHasPerson(bool hasPerson);
    void setSteered(bool isSteered);
    bool isHeldStill() const;
    void followBattle();
    void updateTarget();
    void returnToEnemy();
    void pickTarget(int step); // -1 or 1 for the neighbour of the present one, 0 for the nearest
    void aim();
    void steer();
    void setDirectionFlags(CfObjectActor* target);
    void turnToTarget();
    void updateJump();
    void updateObjectTarget();
    bool useObject();
    void openMenu();
    void startPartyCommand();
    bool pressBattleStartPrompt();
    void pressTalentArtPrompt();
    void useSelectedArts();
    void useArtsOnAlly(int index, int row);
    void keepNearLeader(CfObjectActor* leader);

    bool mHasPerson; // a second person has taken over this member
    bool mIsSteered; // and steers it in this frame
    bool mWasInBattle;
    u32 mEnemyId; // the last enemy that was the target
    int mFramesOnAlly; // since an art for a party member has ended
    u32 mObjectTargetId;
    bool mIsUsingPoint;
    const CfObjectMove* mLeader; // in the last frame, not to be used otherwise
    ml::CVec3 mLeaderPos;
    bool mHasLeaderJumped; // the game has moved the leader elsewhere
    bool mHasFallen;
    FieldSprint mFieldSprint; // PC version: L3 sprint toggle outside battle
};

} // namespace cf
