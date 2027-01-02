#include "kyoshin/cf/LoadoutsApply.hpp"
#include "kyoshin/cf/EnhancedArts.hpp"
#include "monado/profiles.hpp"

#include "monado/gambits.hpp"

#include "kyoshin/cf/CfBdat.hpp"
#include "kyoshin/cf/CfGameFlag.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CItem.hpp"
#include "kyoshin/cf/CItemImpl.hpp"
#include "kyoshin/cf/CtrlObjectParam.hpp"
#include "kyoshin/cf/Fights.hpp"
#include "kyoshin/cf/PartyChanges.hpp"
#include "kyoshin/CfEnumListHolder.hpp"
#include "kyoshin/cf/CfObjEnumList.hpp"
#include "kyoshin/cf/object/CfObjectObj.hpp"
#include "kyoshin/cf/object/CfObjectPc.hpp"
#include "kyoshin/CPassiveSkill.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/plugin/ocBdat.hpp"

#include <algorithm>
#include <cstdio>
#include <vector>

namespace cf {
namespace loadouts {
namespace {

constexpr u8 kEquipKinds[monado::loadouts::kEquipSlots] = {
    ITEM_KIND_HEAD,
    ITEM_KIND_BODY,
    ITEM_KIND_ARM,
    ITEM_KIND_WAIST,
    ITEM_KIND_LEGG,
    ITEM_KIND_WEAPON,
};

bool isFixedGemSlot(const CItemData* item, int gemIdx) {
    if (item == nullptr || item->mBits == 0 || gemIdx < 0 || gemIdx >= item->mCount) {
        return false;
    }
    const s16 gemId = static_cast<s16>(item->getImpl()->getSlotGemId(item, gemIdx));
    if (gemId != -1) {
        return false;
    }
    const CItemRec* rec = item->getGemSlot(static_cast<u32>(gemIdx));
    return rec != nullptr && rec->mSlot.mEnabled != 0;
}

bool isWeaponStoryLocked(const CtrlObjectParamEntry* entry) {
    if (entry == nullptr) {
        return false;
    }
    if (getGameFlag(FLAG_GAME_CLEAR) != 0) {
        return false;
    }
    const u16 itemNo = entry->mItemIds[CtrlObjectParamEquipStats::SLOT_WEAPON];
    if (CfBdat::spItmItemListFileData != nullptr && itemNo != 0) {
        return BdatGetU8Direct(CfBdat::spItmItemListFileData, "item_keep", itemNo) == 1;
    }
    return itemNo == 0x296 || itemNo == 0x2A0;
}

bool canWearArmor(CtrlObjectParamEntry* entry, const CItemData* item) {
    if (entry == nullptr || item == nullptr || item->mBits == 0) {
        return false;
    }
    const u16 itemRow = BdatGetItemId(item->mWord.mId);
    const u8 armType = BdatGetU8Direct(CfBdat::spItmEquipListFileData, "arm_type", itemRow);
    if (armType == ARM_TYPE_HEAVY && entry->mSkillTable.TestBit(SKILL_WEARS_HEAVY_ARMOUR) == 0) {
        return false;
    }
    if (armType == ARM_TYPE_MEDIUM && entry->mSkillTable.TestBit(SKILL_WEARS_MEDIUM_ARMOUR) == 0) {
        return false;
    }
    return true;
}

void setEquipSlotByIdx(CtrlObjectParamEntry* entry, int slot, s32 itemIdx) {
    switch (slot) {
    case CtrlObjectParamEquipStats::SLOT_HEAD: entry->setEquipHead(itemIdx); break;
    case CtrlObjectParamEquipStats::SLOT_BODY: entry->setEquipBody(itemIdx); break;
    case CtrlObjectParamEquipStats::SLOT_ARM: entry->setEquipArm(itemIdx); break;
    case CtrlObjectParamEquipStats::SLOT_WAIST: entry->setEquipWaist(itemIdx); break;
    case CtrlObjectParamEquipStats::SLOT_LEGG: entry->setEquipLeg(itemIdx); break;
    case CtrlObjectParamEquipStats::SLOT_WEAPON: entry->setEquipWeapon(itemIdx); break;
    default: break;
    }
}

void refreshLiveActorVisuals(u16 charId) {
    static const u32 kMemberLists[3] = {
        CfObjEnumList::ENUM_LEADER,
        CfObjEnumList::ENUM_MEMBER_2,
        CfObjEnumList::ENUM_MEMBER_3,
    };
    for (int i = 0; i < 3; ++i) {
        CfEnumListHolder holder;
        holder.get()->startEnumObjects(kMemberLists[i], 0);
        if (holder.get()->mObjList.mCount >= 1) {
            CfObjEnumList::sObjInfo* slot = holder.get()->getEntryAt(0);
            if (slot != nullptr && slot->object != nullptr) {
                CfObjectPc* pc = getCfObjectPc(slot->object);
                if (pc != nullptr && pc->mDataIndex == charId) {
                    pc->setupFrame(0);
                    return;
                }
            }
        }
    }
}

bool equipMatchesFingerprint(const CItemData* item, const monado::loadouts::EquipSlotRef& ref) {
    if (item == nullptr || item->mBits == 0) {
        return false;
    }
    if (item->mBits != ref.itemBits || item->mCount != ref.slotCount || item->mAttrBits != ref.attrBits) {
        return false;
    }
    if (ref.fixedGemBits != 0 || ref.fixedGemSlot != 0) {
        const CItemRec* rec = item->getGemSlot(0);
        if (rec == nullptr || rec->mBits != ref.fixedGemBits || rec->mSlotBits != ref.fixedGemSlot) {
            return false;
        }
    }
    return true;
}

bool gemMatchesFingerprint(const CItemData* gem, const monado::loadouts::GemRef& ref) {
    if (gem == nullptr || gem->mBits == 0) {
        return false;
    }
    return gem->mBits == ref.itemBits && gem->mGem.mBits == ref.gemBits && gem->mGem.mSlotBits == ref.gemSlotBits;
}

// Find who owns the equipment piece holding `gemIdx` (0 = in bag/unequipped, charId = worn by charId).
// Also optionally outputs the piece and gem slot index where it is currently socketed.
u32 findGemSocketHolder(s16 gemIdx, CItemData** outPiece = nullptr, int* outSlot = nullptr) {
    if (outPiece) *outPiece = nullptr;
    if (outSlot) *outSlot = -1;
    if (gemIdx < 0) {
        return 0;
    }
    for (int s = 0; s < monado::loadouts::kEquipSlots; ++s) {
        const u8 kind = kEquipKinds[s];
        const u16 places = CItemBlock::countPlaces(kind);
        for (u16 j = 0; j < places; ++j) {
            CItemData* piece = CItemBlock::getKindItem(kind, j);
            if (piece == nullptr || piece->mBits == 0) {
                continue;
            }
            const u8 slots = piece->getImpl()->getSlotNum(piece);
            for (u8 k = 0; k < slots; ++k) {
                if (static_cast<s16>(piece->getImpl()->getSlotGemId(piece, k)) == gemIdx) {
                    if (outPiece) *outPiece = piece;
                    if (outSlot) *outSlot = static_cast<int>(k);
                    return CtrlObjectParamWork::findCharByItem(piece);
                }
            }
        }
    }
    return 0;
}

int unequipIncompatibleArmor(CtrlObjectParamEntry* entry) {
    int count = 0;
    for (int s = 0; s < CtrlObjectParamEquipStats::SLOT_WEAPON; ++s) {
        const s16 idx = entry->equip.items[s];
        if (idx < 0) {
            continue;
        }
        CItemData* item = CItemBlock::getKindItem(kEquipKinds[s], idx);
        if (item != nullptr && item->mBits != 0 && !canWearArmor(entry, item)) {
            setEquipSlotByIdx(entry, s, -1);
            count++;
        }
    }
    return count;
}

bool isSkillTreeUnlocked(u16 charId, int branch) {
    if (branch < 0 || branch >= 5) {
        return false;
    }
    if (branch < 3) {
        return true;
    }
    if (CfBdat::spBtlPsvLinkFileData == nullptr || charId < 1) {
        return false;
    }
    const u8 row = static_cast<u8>((charId - 1) * 5 + (branch + 1));
    const u8 flag = BdatGetU8Direct(CfBdat::spBtlPsvLinkFileData, "flag", row);
    return getGameFlag(flag + FLAG_PASSIVE_SKILL) != 0;
}

bool isValidCharId(u16 charId) {
    return charId >= 1 && charId < static_cast<u16>(monado::loadouts::kMaxChars);
}

} // namespace

monado::loadouts::GearLoadout captureGear(u16 charId) {
    monado::loadouts::GearLoadout out;
    if (!isValidCharId(charId)) {
        return out;
    }
    CtrlObjectParamEntry* entry = CtrlObjectParamWork::getCharEntry(charId);
    if (entry == nullptr) {
        return out;
    }
    out.used = true;
    for (int s = 0; s < monado::loadouts::kEquipSlots; ++s) {
        const s16 idx = entry->equip.items[s];
        auto& ref = out.slots[s];
        if (idx < 0) {
            ref.slotIndex = -1;
            continue;
        }
        CItemData* item = CItemBlock::getKindItem(kEquipKinds[s], idx);
        if (item == nullptr || item->mBits == 0) {
            ref.slotIndex = -1;
            continue;
        }
        ref.slotIndex = idx;
        ref.itemBits = item->mBits;
        ref.slotCount = item->mCount;
        ref.attrBits = item->mAttrBits;
        if (isFixedGemSlot(item, 0)) {
            const CItemRec* fixed = item->getGemSlot(0);
            ref.fixedGemBits = fixed->mBits;
            ref.fixedGemSlot = fixed->mSlotBits;
        }
        const int gemCount = item->mCount < monado::loadouts::kMaxGemSlots ? item->mCount : monado::loadouts::kMaxGemSlots;
        for (int g = 0; g < gemCount; ++g) {
            const s16 gemIdx = static_cast<s16>(item->getImpl()->getSlotGemId(item, g));
            if (gemIdx < 0) {
                continue;
            }
            CItemData* gem = CItemBlock::getKindItem(ITEM_KIND_GEM, gemIdx);
            if (gem == nullptr || gem->mBits == 0) {
                continue;
            }
            ref.gems[g].slotIndex = gemIdx;
            ref.gems[g].itemBits = gem->mBits;
            ref.gems[g].gemBits = gem->mGem.mBits;
            ref.gems[g].gemSlotBits = gem->mGem.mSlotBits;
        }
    }
    return out;
}

monado::loadouts::SkillLoadout captureSkills(u16 charId) {
    monado::loadouts::SkillLoadout out;
    if (!isValidCharId(charId)) {
        return out;
    }
    CtrlObjectParamEntry* entry = CtrlObjectParamWork::getCharEntry(charId);
    if (entry == nullptr) {
        return out;
    }
    out.used = true;
    out.activeBranch = entry->mSkillTable.mActiveSlot;
    for (int r = 0; r < monado::loadouts::kLinkedChars; ++r) {
        for (int e = 0; e < monado::loadouts::kLinkedEntries; ++e) {
            const CActorSkillEntry& se = entry->mSkillTable.linkedSlots[r].entries[e + 1];
            out.linkedRows[r][e] = static_cast<u16>(se.mRow);
        }
    }
    return out;
}

monado::loadouts::ArtsLoadout captureArts(u16 charId) {
    monado::loadouts::ArtsLoadout out;
    if (!isValidCharId(charId)) {
        return out;
    }
    CtrlObjectParamEntry* entry = CtrlObjectParamWork::getCharEntry(charId);
    if (entry == nullptr) {
        return out;
    }
    out.used = true;
    for (int r = 0; r < monado::loadouts::kArtsRows; ++r) {
        for (int p = 0; p < monado::loadouts::kArtsPalettes; ++p) {
            for (int s = 0; s < monado::loadouts::kArtsSlots; ++s) {
                out.palettes[r][p][s] = entry->artsTable.rows[r].palette[p][s];
            }
        }
    }
    return out;
}

monado::loadouts::CharacterLoadout captureCharacter(u16 charId) {
    monado::loadouts::CharacterLoadout out;
    if (!isValidCharId(charId)) {
        return out;
    }
    out.used = true;
    out.gear = captureGear(charId);
    out.skills = captureSkills(charId);
    out.arts = captureArts(charId);
    out.gambitSlot = static_cast<int8_t>(monado::gambits::getActiveLoadoutSlot(charId));
    return out;
}

bool canApplyLoadout(u16 charId) {
    if (!isValidCharId(charId)) {
        return false;
    }
    if (cf::fights::isCharacterInBattle(charId) || !cf::party_changes::canEquip(charId)) {
        return false;
    }
    CtrlObjectParamEntry* entry = CtrlObjectParamWork::getCharEntry(charId);
    if (entry == nullptr || entry->mParam.mNamed == 1) {
        return false;
    }
    return true;
}

ApplyReport applyGear(u16 charId, const monado::loadouts::GearLoadout& loadout, bool enforceArmorWeight,
                      bool refreshFieldActor) {
    ApplyReport report;
    if (!loadout.used || !isValidCharId(charId)) {
        return report;
    }
    if (!canApplyLoadout(charId)) {
        report.blockedInBattle = true;
        return report;
    }
    CtrlObjectParamEntry* entry = CtrlObjectParamWork::getCharEntry(charId);
    if (entry == nullptr) {
        return report;
    }

    report.applied = true;
    bool equipApplied[monado::loadouts::kEquipSlots] = {};

    // Pass 1: Resolve and equip each armor/weapon slot.
    for (int s = 0; s < monado::loadouts::kEquipSlots; ++s) {
        const auto& ref = loadout.slots[s];
        const u8 kind = kEquipKinds[s];
        const s16 currentIdx = entry->equip.items[s];

        if (s == CtrlObjectParamEquipStats::SLOT_WEAPON && isWeaponStoryLocked(entry)) {
            CItemData* curWpn = (currentIdx >= 0 && static_cast<u16>(currentIdx) < CItemBlock::countPlaces(kind))
                                    ? CItemBlock::getKindItem(kind, currentIdx)
                                    : nullptr;
            if (!equipMatchesFingerprint(curWpn, ref)) {
                report.skippedLockedGear++;
            } else {
                equipApplied[s] = true;
            }
            continue;
        }

        if (ref.empty()) {
            // Weapons cannot be unequipped in Xenoblade (must always hold a weapon).
            if (s == CtrlObjectParamEquipStats::SLOT_WEAPON) {
                continue;
            }
            if (currentIdx != -1) {
                setEquipSlotByIdx(entry, s, -1);
                report.gearChanged = true;
            }
            equipApplied[s] = true;
            continue;
        }

        // Resolve bag index: check saved index first, fall back to scanning for an identical free copy.
        s16 resolvedIdx = -1;
        bool sawBusy = false;
        const u16 places = CItemBlock::countPlaces(kind);
        if (ref.slotIndex >= 0 && static_cast<u16>(ref.slotIndex) < places) {
            CItemData* candidate = CItemBlock::getKindItem(kind, ref.slotIndex);
            if (equipMatchesFingerprint(candidate, ref)) {
                const u32 owner = CtrlObjectParamWork::findCharByItem(candidate);
                if (owner == 0 || owner == charId) {
                    resolvedIdx = ref.slotIndex;
                } else {
                    sawBusy = true;
                }
            }
        }
        if (resolvedIdx < 0) {
            for (u16 j = 0; j < places; ++j) {
                CItemData* candidate = CItemBlock::getKindItem(kind, j);
                if (!equipMatchesFingerprint(candidate, ref)) {
                    continue;
                }
                const u32 owner = CtrlObjectParamWork::findCharByItem(candidate);
                if (owner == 0 || owner == charId) {
                    resolvedIdx = static_cast<s16>(j);
                    break;
                }
                sawBusy = true;
            }
        }

        if (resolvedIdx < 0) {
            if (sawBusy) {
                report.skippedBusyGear++;
            } else {
                report.skippedMissingGear++;
            }
            continue;
        }

        CItemData* targetItem = CItemBlock::getKindItem(kind, resolvedIdx);
        if (s != CtrlObjectParamEquipStats::SLOT_WEAPON && enforceArmorWeight && !canWearArmor(entry, targetItem)) {
            report.skippedLockedGear++;
            continue;
        }

        if (currentIdx != resolvedIdx) {
            setEquipSlotByIdx(entry, s, resolvedIdx);
            report.gearChanged = true;
        }
        equipApplied[s] = true;
    }

    // Pass 2: Clear removable gems on every slot we are updating so our own gems are freed up before re-socketing.
    for (int s = 0; s < monado::loadouts::kEquipSlots; ++s) {
        if (!equipApplied[s]) {
            continue;
        }
        const s16 idx = entry->equip.items[s];
        if (idx < 0) {
            continue;
        }
        CItemData* piece = CItemBlock::getKindItem(kEquipKinds[s], idx);
        if (piece == nullptr || piece->mBits == 0) {
            continue;
        }
        const u8 gemSlots = piece->getImpl()->getSlotNum(piece);
        for (u8 g = 0; g < gemSlots; ++g) {
            if (isFixedGemSlot(piece, g)) {
                continue;
            }
            if (static_cast<s16>(piece->getImpl()->getSlotGemId(piece, g)) != -1) {
                piece->getImpl()->setSlotGemId(piece, g, -1);
                report.gearChanged = true;
            }
        }
    }

    // Pass 3: Socket the saved gems into each applied equipment piece.
    const u16 gemPlaces = CItemBlock::countPlaces(ITEM_KIND_GEM);
    std::vector<s16> placedGems;
    for (int s = 0; s < monado::loadouts::kEquipSlots; ++s) {
        if (!equipApplied[s]) {
            continue;
        }
        const s16 idx = entry->equip.items[s];
        if (idx < 0) {
            continue;
        }
        CItemData* piece = CItemBlock::getKindItem(kEquipKinds[s], idx);
        if (piece == nullptr || piece->mBits == 0) {
            continue;
        }
        const u8 gemSlots = piece->getImpl()->getSlotNum(piece);
        const int maxSlots = gemSlots < monado::loadouts::kMaxGemSlots ? gemSlots : monado::loadouts::kMaxGemSlots;
        for (int g = 0; g < maxSlots; ++g) {
            const auto& gemRef = loadout.slots[s].gems[g];
            if (gemRef.empty() || isFixedGemSlot(piece, g)) {
                continue;
            }

            s16 resolvedGem = -1;
            CItemData* prevHolderPiece = nullptr;
            int prevHolderSlot = -1;
            bool sawBusy = false;

            auto tryGemIndex = [&](s16 candidateIdx) -> bool {
                if (candidateIdx < 0 || static_cast<u16>(candidateIdx) >= gemPlaces) {
                    return false;
                }
                if (std::find(placedGems.begin(), placedGems.end(), candidateIdx) != placedGems.end()) {
                    sawBusy = true;
                    return false;
                }
                CItemData* gem = CItemBlock::getKindItem(ITEM_KIND_GEM, candidateIdx);
                if (!gemMatchesFingerprint(gem, gemRef)) {
                    return false;
                }
                CItemData* holderPiece = nullptr;
                int holderSlot = -1;
                const u32 owner = findGemSocketHolder(candidateIdx, &holderPiece, &holderSlot);
                // Busy only if worn by ANOTHER character. Gems in the bag or on this character's own
                // untouched/locked slot are free to move onto the target slot.
                if (owner != 0 && owner != charId) {
                    sawBusy = true;
                    return false;
                }
                resolvedGem = candidateIdx;
                prevHolderPiece = holderPiece;
                prevHolderSlot = holderSlot;
                return true;
            };

            if (!tryGemIndex(gemRef.slotIndex)) {
                for (u16 j = 0; j < gemPlaces; ++j) {
                    if (tryGemIndex(static_cast<s16>(j))) {
                        break;
                    }
                }
            }

            if (resolvedGem < 0) {
                if (sawBusy) {
                    report.skippedBusyGems++;
                } else {
                    report.skippedMissingGems++;
                }
                continue;
            }

            // If the gem was sitting inside an unequipped piece or another slot on this character, unsocket it first.
            if (prevHolderPiece != nullptr && prevHolderSlot >= 0) {
                prevHolderPiece->getImpl()->setSlotGemId(prevHolderPiece, prevHolderSlot, -1);
            }
            piece->getImpl()->setSlotGemId(piece, g, resolvedGem);
            placedGems.push_back(resolvedGem);
            report.gearChanged = true;
        }
    }

    entry->collectGems();
    entry->updateParam(!cf::fights::areSeparate());
    entry->copyParamToActor();
    if (report.gearChanged && refreshFieldActor) {
        refreshLiveActorVisuals(charId);
    }
    return report;
}

ApplyReport applySkills(u16 charId, const monado::loadouts::SkillLoadout& loadout, bool enforceArmorWeight) {
    ApplyReport report;
    if (!loadout.used || !isValidCharId(charId)) {
        return report;
    }
    if (!canApplyLoadout(charId)) {
        report.blockedInBattle = true;
        return report;
    }
    CtrlObjectParamEntry* entry = CtrlObjectParamWork::getCharEntry(charId);
    if (entry == nullptr) {
        return report;
    }

    report.applied = true;
    CActorParamSkillTable& st = entry->mSkillTable;

    // 1. Active skill branch (0..4; trees 3..4 are unlocked via FLAG_PASSIVE_SKILL + BTL_PSVlink "flag").
    if (loadout.activeBranch >= 0 && loadout.activeBranch < 5) {
        if (isSkillTreeUnlocked(charId, loadout.activeBranch)) {
            st.SetActiveSlot(loadout.activeBranch);
        } else {
            report.skippedSkills++;
        }
    }

    // 2. Clear existing linked skills while preserving FLAG_OPEN.
    for (int r = 0; r < monado::loadouts::kLinkedChars; ++r) {
        for (int e = 0; e < monado::loadouts::kLinkedEntries; ++e) {
            CActorSkillEntry& se = st.linkedSlots[r].entries[e + 1];
            const u8 openFlag = se.mFlag & CActorSkillEntry::FLAG_OPEN;
            if (se.mRow != 0) {
                st.clearLinkedSkill(r, e + 1);
                se.mFlag |= openFlag;
            }
        }
    }

    // 3. Re-link skills within Affinity Coin budget and open slots.
    int remainingCoins = st.mLinkPoints;
    BdatHeader* psvBdat = CfBdat::spBtlPsvSkillFileData;
    for (int r = 0; r < monado::loadouts::kLinkedChars; ++r) {
        for (int e = 0; e < monado::loadouts::kLinkedEntries; ++e) {
            const u16 row = loadout.linkedRows[r][e];
            if (row == 0) {
                continue;
            }
            CActorSkillEntry& se = st.linkedSlots[r].entries[e + 1];
            if ((se.mFlag & CActorSkillEntry::FLAG_OPEN) == 0) {
                report.skippedSkills++;
                continue;
            }
            const u16 cost = psvBdat != nullptr ? BdatGetU16Direct(psvBdat, "point_SP", row) : 0;
            if (cost > remainingCoins) {
                report.skippedSkills++;
                continue;
            }
            st.storeLinkedSkill(r, e + 1, row);
            se.mFlag |= CActorSkillEntry::FLAG_OPEN;
            remainingCoins -= cost;
        }
    }

    if (enforceArmorWeight) {
        const int stripped = unequipIncompatibleArmor(entry);
        if (stripped > 0) {
            report.unequippedArmor += stripped;
            report.gearChanged = true;
        }
    }

    entry->updateParam(!cf::fights::areSeparate());
    entry->copyParamToActor();
    if (report.gearChanged) {
        refreshLiveActorVisuals(charId);
    }
    return report;
}

ApplyReport applyArts(u16 charId, const monado::loadouts::ArtsLoadout& loadout) {
    ApplyReport report;
    if (!loadout.used || !isValidCharId(charId)) {
        return report;
    }
    if (!canApplyLoadout(charId)) {
        report.blockedInBattle = true;
        return report;
    }
    CtrlObjectParamEntry* entry = CtrlObjectParamWork::getCharEntry(charId);
    if (entry == nullptr) {
        return report;
    }

    report.applied = true;
    for (int r = 0; r < monado::loadouts::kArtsRows; ++r) {
        for (int p = 0; p < monado::loadouts::kArtsPalettes; ++p) {
            u8 target[monado::loadouts::kArtsSlots] = {};
            bool skipped[monado::loadouts::kArtsSlots] = {};

            // First pass: place valid, learned arts without duplicates.
            for (int s = 0; s < monado::loadouts::kArtsSlots; ++s) {
                const u8 art = loadout.palettes[r][p][s];
                if (art == 0) {
                    target[s] = 0;
                    continue;
                }
                const u8 idx = BdatGetU8ByTableKey("pc_arts", "idx", art);
                bool duplicate = false;
                for (int prev = 0; prev < s; ++prev) {
                    if (target[prev] == art) {
                        duplicate = true;
                        break;
                    }
                }
                if (!duplicate && idx < 24 && entry->artsTable.isLearned(r, idx)) {
                    target[s] = art;
                } else {
                    skipped[s] = true;
                    report.skippedArts++;
                }
            }

            // Second pass: for any skipped slot, keep the old art only if it is not already placed in `target`.
            for (int s = 0; s < monado::loadouts::kArtsSlots; ++s) {
                if (!skipped[s]) {
                    continue;
                }
                const u8 oldArt = entry->artsTable.getPaletteArt(r, p, s);
                bool usedElsewhere = false;
                if (oldArt != 0) {
                    for (int k = 0; k < monado::loadouts::kArtsSlots; ++k) {
                        if (target[k] == oldArt) {
                            usedElsewhere = true;
                            break;
                        }
                    }
                }
                target[s] = usedElsewhere ? 0 : oldArt;
            }

            // Never wipe Shulk's Monado palette to all-empty if he currently has Monado arts equipped.
            if (charId == CHARA_SHULK && p == 1) {
                bool targetEmpty = true;
                bool currentHasArt = false;
                for (int s = 0; s < monado::loadouts::kArtsSlots; ++s) {
                    if (target[s] != 0) targetEmpty = false;
                    if (entry->artsTable.getPaletteArt(r, p, s) != 0) currentHasArt = true;
                }
                if (targetEmpty && currentHasArt) {
                    continue;
                }
            }

            for (int s = 0; s < monado::loadouts::kArtsSlots; ++s) {
                entry->artsTable.setPaletteArt(target[s], static_cast<u32>(r), static_cast<u32>(p), static_cast<u32>(s));
            }
        }
    }

    entry->rebuildArtsSet();
    entry->updateParam(!cf::fights::areSeparate());
    entry->copyParamToActor();
    return report;
}

ApplyReport applyCharacter(u16 charId, const monado::loadouts::CharacterLoadout& loadout) {
    ApplyReport total;
    if (!loadout.used || !isValidCharId(charId)) {
        return total;
    }
    if (cf::fights::isCharacterInBattle(charId)) {
        total.blockedInBattle = true;
        return total;
    }
    CtrlObjectParamEntry* entry = CtrlObjectParamWork::getCharEntry(charId);
    if (entry == nullptr) {
        return total;
    }

    // Order matters: skills first (so heavy/medium armor skills are active), then gear, then armor legality check, then arts.
    const ApplyReport rSkills = applySkills(charId, loadout.skills, false);
    const ApplyReport rGear = applyGear(charId, loadout.gear, true);
    const int stripped = unequipIncompatibleArmor(entry);
    if (stripped > 0) {
        entry->collectGems();
        entry->updateParam(!cf::fights::areSeparate());
        entry->copyParamToActor();
        refreshLiveActorVisuals(charId);
    }
    const ApplyReport rArts = applyArts(charId, loadout.arts);
    if (loadout.gambitSlot >= 0 && loadout.gambitSlot < monado::gambits::kLoadoutCount) {
        monado::gambits::setActiveLoadoutSlot(charId, loadout.gambitSlot);
    }

    total.applied = true;
    total.gearChanged = rSkills.gearChanged || rGear.gearChanged || (stripped > 0);
    total.unequippedArmor = rSkills.unequippedArmor + stripped;
    total.skippedBusyGear = rGear.skippedBusyGear;
    total.skippedMissingGear = rGear.skippedMissingGear;
    total.skippedLockedGear = rGear.skippedLockedGear;
    total.skippedBusyGems = rGear.skippedBusyGems;
    total.skippedMissingGems = rGear.skippedMissingGems;
    total.skippedSkills = rSkills.skippedSkills;
    total.skippedArts = rArts.skippedArts;
    return total;
}

namespace {

int countEquippedPieces(const monado::loadouts::GearLoadout& g) {
    int n = 0;
    for (int s = 0; s < monado::loadouts::kEquipSlots; ++s) {
        if (!g.slots[s].empty()) n++;
    }
    return n;
}

int countSocketedGems(const monado::loadouts::GearLoadout& g) {
    int n = 0;
    for (int s = 0; s < monado::loadouts::kEquipSlots; ++s) {
        for (int k = 0; k < monado::loadouts::kMaxGemSlots; ++k) {
            if (!g.slots[s].gems[k].empty()) n++;
        }
    }
    return n;
}

int countLinkedSkills(const monado::loadouts::SkillLoadout& sk) {
    int n = 0;
    for (int r = 0; r < monado::loadouts::kLinkedChars; ++r) {
        for (int e = 0; e < monado::loadouts::kLinkedEntries; ++e) {
            if (sk.linkedRows[r][e] != 0) n++;
        }
    }
    return n;
}

// Which arts belong to the weapon: Shulk has a second set for the Monado.
int getArtsRow(u16 charId) {
    int row = 0;
    if (isValidCharId(charId)) {
        CtrlObjectParamEntry* entry = CtrlObjectParamWork::getCharEntry(charId);
        if (entry != nullptr) {
            const u32 wt = entry->getWeaponType();
            if (wt < static_cast<u32>(monado::loadouts::kArtsRows)) {
                row = static_cast<int>(wt);
            }
        }
    }
    return row;
}

int countEquippedArts(u16 charId, const monado::loadouts::ArtsLoadout& a) {
    const int row = getArtsRow(charId);
    int n = 0;
    for (int s = 0; s < monado::loadouts::kArtsSlots; ++s) {
        if (a.palettes[row][0][s] != 0) n++;
    }
    return n;
}

// The item of a saved slot, nullptr when it has left the inventory.
CItemData* findSavedItem(const monado::loadouts::EquipSlotRef& ref, ItemKind kind) {
    if (ref.empty() || static_cast<u16>(ref.slotIndex) >= CItemBlock::countPlaces(kind)) {
        return nullptr;
    }
    CItemData* item = CItemBlock::getKindItem(kind, ref.slotIndex);
    return equipMatchesFingerprint(item, ref) ? item : nullptr;
}

const char* lookupWeaponName(const monado::loadouts::GearLoadout& g) {
    CItemData* item = findSavedItem(g.slots[CtrlObjectParamEquipStats::SLOT_WEAPON], ITEM_KIND_WEAPON);
    return item != nullptr ? item->getImpl()->getName(item) : nullptr;
}

std::string lookupSkillTreeName(u16 charId, int branch) {
    if (isValidCharId(charId) && branch >= 0 && branch < 5) {
        BdatHeader* bdat = gpPassiveSkillCharBdat.own();
        if (bdat != nullptr) {
            const u8 idx = static_cast<u8>(branch + (charId - 1) * 5 + 1);
            const char* name = BdatGetStrDirect(bdat, "name", idx);
            if (name != nullptr && name[0] != '\0') {
                return name;
            }
        }
    }
    char buf[16];
    std::snprintf(buf, sizeof(buf), "Tree %d", branch + 1);
    return buf;
}

} // namespace

std::string formatCharName(u16 charId) {
    if (isValidCharId(charId) && CfBdat::spBtlPcListFileData != nullptr) {
        const char* name = BdatGetStrDirect(CfBdat::spBtlPcListFileData, "name", charId);
        if (name != nullptr && name[0] != '\0') {
            return name;
        }
    }
    return "Character";
}

std::string formatSlotSummary(u16 charId, monado::loadouts::Category category, int slot) {
    if (!monado::loadouts::isSlotUsed(charId, category, slot)) {
        return "Empty";
    }
    char buf[64];
    switch (category) {
    case monado::loadouts::Category::Gear: {
        const auto g = monado::loadouts::getGearLoadout(charId, slot);
        const char* wpn = lookupWeaponName(g);
        if (wpn != nullptr && wpn[0] != '\0') {
            return wpn;
        }
        std::snprintf(buf, sizeof(buf), "%d Pieces", countEquippedPieces(g));
        return buf;
    }
    case monado::loadouts::Category::Skills: {
        const auto sk = monado::loadouts::getSkillLoadout(charId, slot);
        std::string tree = lookupSkillTreeName(charId, sk.activeBranch);
        if (tree.size() <= 11) {
            return tree;
        }
        std::snprintf(buf, sizeof(buf), "Tree %d", sk.activeBranch + 1);
        return buf;
    }
    case monado::loadouts::Category::Arts: {
        const auto a = monado::loadouts::getArtsLoadout(charId, slot);
        const int n = countEquippedArts(charId, a);
        std::snprintf(buf, sizeof(buf), n == 1 ? "%d Art" : "%d Arts", n);
        return buf;
    }
    case monado::loadouts::Category::Character: {
        const auto c = monado::loadouts::getCharacterLoadout(charId, slot);
        const char* wpn = lookupWeaponName(c.gear);
        return wpn != nullptr && wpn[0] != '\0' ? wpn : "Saved";
    }
    }
    return "Empty";
}

namespace {

u16 lookupEquipIconId(const monado::loadouts::EquipSlotRef& ref, const CItemData* item) {
    if (CfBdat::spItmItemListFileData == nullptr) {
        return 0;
    }
    if (item != nullptr) {
        return BdatGetU16Direct(CfBdat::spItmItemListFileData, "icon", item->mWord.mId);
    }
    CItemData tmp;
    tmp.mBits = ref.itemBits;
    return BdatGetU16Direct(CfBdat::spItmItemListFileData, "icon", tmp.mWord.mId);
}

std::string formatGemNameAndRank(const CItemRec& rec) {
    if (CfBdat::spBtlSkillListFileData == nullptr) {
        return "Gem";
    }
    const u16 skillId = rec.mSlot.mId;
    const char* skillName = BdatGetStrDirect(CfBdat::spBtlSkillListFileData, "name", skillId);
    const int rank = rec.mWord.mRank;
    const char* rankName = (rank >= 1 && rank <= 6) ? BdatGetStrByTableKey("MNU_item", "name", 30 - (rank - 1)) : "";
    char buf[64];
    if (skillName != nullptr && skillName[0] != '\0') {
        std::snprintf(buf, sizeof(buf), "%s %s", skillName, rankName != nullptr ? rankName : "");
        return buf;
    }
    return "Gem";
}

GemPreview makeGemPreview(u32 bits, u16 slotBits) {
    CItemRec rec;
    rec.mBits = bits;
    rec.mSlotBits = slotBits;
    GemPreview gem;
    gem.present = true;
    gem.element = CfBdat::spBtlSkillListFileData != nullptr
                      ? BdatGetU8Direct(CfBdat::spBtlSkillListFileData, "atr_type", rec.mSlot.mId)
                      : 0;
    gem.label = formatGemNameAndRank(rec);
    return gem;
}

EquipPreview makeEquipPreview(const monado::loadouts::EquipSlotRef& ref, ItemKind kind) {
    EquipPreview p;
    if (ref.empty()) {
        return p;
    }
    CItemData* item = findSavedItem(ref, kind);
    p.present = true;
    p.available = item != nullptr;
    p.iconId = lookupEquipIconId(ref, item);
    p.name = item != nullptr ? item->getImpl()->getName(item) : "Not in inventory";
    const int slots = std::min<int>(ref.slotCount, 3);
    for (int i = 0; i < slots; ++i) {
        if (i == 0 && (ref.fixedGemBits != 0 || ref.fixedGemSlot != 0)) {
            p.gems.push_back(makeGemPreview(ref.fixedGemBits, ref.fixedGemSlot));
        } else if (!ref.gems[i].empty()) {
            p.gems.push_back(makeGemPreview(ref.gems[i].gemBits, ref.gems[i].gemSlotBits));
        } else {
            p.gems.push_back(GemPreview{});
        }
    }
    return p;
}

void fillGearPreview(const monado::loadouts::GearLoadout& g, SlotPreview& p) {
    p.weapon = makeEquipPreview(g.slots[CtrlObjectParamEquipStats::SLOT_WEAPON], ITEM_KIND_WEAPON);
    const auto countGems = [&p](const EquipPreview& piece) {
        p.gemSlotCount += static_cast<int>(piece.gems.size());
        for (const GemPreview& gem : piece.gems) {
            p.gemCount += gem.present ? 1 : 0;
        }
    };
    countGems(p.weapon);
    for (int s = 0; s < 5; ++s) {
        p.armor[s] = makeEquipPreview(g.slots[s], static_cast<ItemKind>(kEquipKinds[s]));
        countGems(p.armor[s]);
    }
}

ArtPreview makeArtPreview(u8 artId) {
    ArtPreview art;
    if (artId != 0) {
        art.iconId = BdatGetU16ByTableKey("pc_arts", "icon", artId);
        art.baseId = BdatGetU16ByTableKey("pc_arts", "icon_base", artId);
        const char* name = BdatGetStrByTableKey("pc_arts", "name", artId);
        art.name = name != nullptr ? name : "";
    }
    return art;
}

// The talent art as the slots of the Arts menu show it. Seven's depends on what is worn, so there is none.
u8 getTalentArt(u16 charId) {
    switch (charId) {
    case CHARA_SHULK: return getArtsRow(charId) == 0 ? 1 : 2;
    case CHARA_REYN: return 0x13;
    case CHARA_FIORA: return 0x24;
    case CHARA_DUNBAN: return 0x29;
    case CHARA_SHARLA: return 0x3D;
    case CHARA_RIKI: return 0x4F;
    case CHARA_MELIA: return 0x60;
    default: return 0;
    }
}

void fillArtsPreview(u16 charId, const monado::loadouts::ArtsLoadout& a, SlotPreview& p) {
    const int row = getArtsRow(charId);
    const auto& palette = a.palettes[row][0];
    const u8 talentId = cf::enhanced_arts::resolveTalentArtId(
        a.palettes[row][2][0], getTalentArt(charId), monado::profiles::isEnhanced());
    p.talentArt = makeArtPreview(talentId);
    for (int s = 0; s < monado::loadouts::kArtsSlots; ++s) {
        p.arts[s] = makeArtPreview(palette[s]);
        p.artsCount += palette[s] != 0 ? 1 : 0;
    }
}

constexpr int kTreesPerChar = 5;
constexpr int kSkillsPerTree = 5;
constexpr int kSkillsPerChar = kTreesPerChar * kSkillsPerTree;

SkillPreview makeSkillPreview(int row, bool learned) {
    SkillPreview skill;
    if (row != 0 && CfBdat::spBtlPsvSkillFileData != nullptr) {
        skill.shape = BdatGetU8Direct(CfBdat::spBtlPsvSkillFileData, "shape", row);
        skill.target = BdatGetU8Direct(CfBdat::spBtlPsvSkillFileData, "target", row);
        skill.iconId = gpPassiveSkillHelpBdat != nullptr ? BdatGetU16Direct(gpPassiveSkillHelpBdat, "icon", row) : 0;
        skill.learned = learned;
    }
    return skill;
}

int countLinkedSkillCoins(const monado::loadouts::SkillLoadout& sk) {
    if (CfBdat::spBtlPsvSkillFileData == nullptr) return 0;
    int coins = 0;
    for (int r = 0; r < monado::loadouts::kLinkedChars; ++r) {
        for (int e = 0; e < monado::loadouts::kLinkedEntries; ++e) {
            if (sk.linkedRows[r][e] != 0) {
                coins += BdatGetU16Direct(CfBdat::spBtlPsvSkillFileData, "point_SP", sk.linkedRows[r][e]);
            }
        }
    }
    return coins;
}

} // namespace

namespace {

void fillSkillSummary(const monado::loadouts::SkillLoadout& sk, SlotPreview& p) {
    p.skillBranch = static_cast<u8>(sk.activeBranch + 1);
    p.linkedCount = countLinkedSkills(sk);
    p.linkedCoins = countLinkedSkillCoins(sk);
}

// Only for the Skill Trees menu: gpPassiveSkillHelpBdat and gpPassiveSkillIconBdat belong to it, and still point to its
// freed tables once it has closed.
void fillSkillPreview(u16 charId, const monado::loadouts::SkillLoadout& sk, SlotPreview& p) {
    fillSkillSummary(sk, p);
    CtrlObjectParamEntry* entry = CtrlObjectParamWork::getCharEntry(charId);
    if (entry == nullptr || sk.activeBranch < 0 || sk.activeBranch >= kTreesPerChar) {
        return;
    }
    for (int i = 0; i < kSkillsPerTree; ++i) {
        const int row = (charId - 1) * kSkillsPerChar + sk.activeBranch * kSkillsPerTree + i + 1;
        p.tree[i] = makeSkillPreview(row, entry->getSkillTable()->treeSlots[sk.activeBranch].entries[i + 1].mRow != 0);
    }

    // The partner of each link: the owner of its skills, or who of the party belongs there
    int partners[monado::loadouts::kLinkedChars] = {};
    constexpr int kLinkChars = 8; // sPassiveSkillCharRows
    if (charId <= kLinkChars) {
        for (u8 i = 0; i < getPartyCount(); ++i) {
            const int other = getPartyPcId(i);
            if (other != 0 && other != charId && other <= kLinkChars) {
                partners[sPassiveSkillCharRows[charId - 1][other - 1]] = other;
            }
        }
    }
    int shown = 0;
    for (int r = 0; r < monado::loadouts::kLinkedChars; ++r) {
        for (const u16 row : sk.linkedRows[r]) {
            if (row != 0) {
                partners[r] = (row - 1) / kSkillsPerChar + 1;
                break;
            }
        }
        if (partners[r] == 0 || CfBdat::spBtlPcListFileData == nullptr) {
            continue;
        }
        SkillLinkPreview& link = p.links[shown++];
        link.faceId = BdatGetU16Direct(CfBdat::spBtlPcListFileData, "tag_icon", partners[r]);
        for (int e = 0; e < monado::loadouts::kLinkedEntries; ++e) {
            SkillPreview& skill = link.skills[e];
            const u8 flags = entry->getSkillTable()->linkedSlots[r].entries[e + 1].mFlag;
            skill = makeSkillPreview(sk.linkedRows[r][e], true);
            skill.learned = skill.target != 0 || (flags & CActorSkillEntry::FLAG_OPEN) != 0;
            if (gpPassiveSkillIconBdat != nullptr && charId <= kLinkChars) { // the shape belongs to the slot
                char column[16];
                std::snprintf(column, sizeof(column), "rvs_effect%02d", e + 1);
                skill.shape = BdatGetU8Direct(gpPassiveSkillIconBdat, column, (charId - 1) * kLinkChars + partners[r]);
            }
        }
    }
}

} // namespace

u16 getPortraitIconId(u16 charId) {
    return isValidCharId(charId) && CfBdat::spBtlPcListFileData != nullptr
               ? BdatGetU16Direct(CfBdat::spBtlPcListFileData, "icon_type2", charId)
               : 0;
}

SlotPreview buildSlotPreview(u16 charId, monado::loadouts::Category category, int slot) {
    SlotPreview p;
    if (!isValidCharId(charId) || !monado::loadouts::isSlotUsed(charId, category, slot)) {
        return p;
    }
    p.used = true;
    switch (category) {
    case monado::loadouts::Category::Gear:
        fillGearPreview(monado::loadouts::getGearLoadout(charId, slot), p);
        break;
    case monado::loadouts::Category::Skills:
        fillSkillPreview(charId, monado::loadouts::getSkillLoadout(charId, slot), p);
        break;
    case monado::loadouts::Category::Arts:
        fillArtsPreview(charId, monado::loadouts::getArtsLoadout(charId, slot), p);
        break;
    case monado::loadouts::Category::Character: {
        const auto c = monado::loadouts::getCharacterLoadout(charId, slot);
        fillGearPreview(c.gear, p);
        fillSkillSummary(c.skills, p);
        fillArtsPreview(charId, c.arts, p);
        p.gambitSlot = c.gambitSlot;
        break;
    }
    }
    return p;
}

std::string formatApplyReport(const ApplyReport& report) {
    if (report.blockedInBattle) {
        return "Cannot apply while in battle.";
    }
    if (!report.applied) {
        return "Empty loadout slot.";
    }
    if (report.totalSkipped() == 0 && report.unequippedArmor == 0) {
        return "Loadout applied!";
    }
    std::string msg = "Applied (";
    bool first = true;
    auto addPart = [&](int count, const char* label) {
        if (count <= 0) return;
        if (!first) msg += ", ";
        first = false;
        msg += std::to_string(count) + " " + label;
    };
    addPart(report.skippedBusyGear, "busy gear");
    addPart(report.skippedMissingGear, "missing gear");
    addPart(report.skippedLockedGear, "locked gear");
    addPart(report.skippedBusyGems, "busy gem");
    addPart(report.skippedMissingGems, "missing gem");
    addPart(report.skippedSkills, "skill");
    addPart(report.skippedArts, "art");
    addPart(report.unequippedArmor, "armor unequipped");
    msg += ")";
    return msg;
}

} // namespace loadouts
} // namespace cf
