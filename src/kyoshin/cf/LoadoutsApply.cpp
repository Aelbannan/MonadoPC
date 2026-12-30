#include "kyoshin/cf/LoadoutsApply.hpp"

#include "kyoshin/cf/CfBdat.hpp"
#include "kyoshin/cf/CfGameFlag.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CItem.hpp"
#include "kyoshin/cf/CItemImpl.hpp"
#include "kyoshin/cf/CtrlObjectParam.hpp"
#include "kyoshin/cf/Fights.hpp"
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
    const u16 itemNo = entry->mItemIds[CtrlObjectParamEquipStats::SLOT_WEAPON];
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
    return out;
}

ApplyReport applyGear(u16 charId, const monado::loadouts::GearLoadout& loadout, bool enforceArmorWeight,
                      bool refreshFieldActor) {
    ApplyReport report;
    if (!loadout.used || !isValidCharId(charId)) {
        return report;
    }
    if (cf::fights::isCharacterInBattle(charId)) {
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
            if (ref.slotIndex != currentIdx) {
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
    if (cf::fights::isCharacterInBattle(charId)) {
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
    if (cf::fights::isCharacterInBattle(charId)) {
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

int countEquippedArts(u16 charId, const monado::loadouts::ArtsLoadout& a) {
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
    int n = 0;
    for (int s = 0; s < monado::loadouts::kArtsSlots; ++s) {
        if (a.palettes[row][0][s] != 0) n++;
    }
    return n;
}

const char* lookupWeaponName(const monado::loadouts::GearLoadout& g) {
    const auto& wpn = g.slots[CtrlObjectParamEquipStats::SLOT_WEAPON];
    if (wpn.empty()) {
        return nullptr;
    }
    const u16 places = CItemBlock::countPlaces(ITEM_KIND_WEAPON);
    if (wpn.slotIndex >= 0 && static_cast<u16>(wpn.slotIndex) < places) {
        CItemData* item = CItemBlock::getKindItem(ITEM_KIND_WEAPON, wpn.slotIndex);
        if (equipMatchesFingerprint(item, wpn)) {
            return item->getImpl()->getName(item);
        }
    }
    return nullptr;
}

int countArmorPieces(const monado::loadouts::GearLoadout& g) {
    int n = 0;
    for (int s = 0; s < CtrlObjectParamEquipStats::SLOT_WEAPON; ++s) {
        if (!g.slots[s].empty()) n++;
    }
    return n;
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

std::string formatArtsNameList(u16 charId, const monado::loadouts::ArtsLoadout& a, int maxNames) {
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
    std::string list;
    int shown = 0;
    int total = 0;
    for (int s = 0; s < monado::loadouts::kArtsSlots; ++s) {
        const u8 artId = a.palettes[row][0][s];
        if (artId == 0) continue;
        total++;
        if (shown < maxNames) {
            const char* name = BdatGetStrByTableKey("pc_arts", "name", artId);
            if (name != nullptr && name[0] != '\0') {
                if (!list.empty()) list += ", ";
                list += name;
                shown++;
            }
        }
    }
    if (total > shown && !list.empty()) {
        list += ", ...";
    }
    return list;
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
        if (wpn != nullptr && wpn[0] != '\0' && std::strlen(wpn) <= 11) {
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
        return "Saved";
    }
    }
    return "Empty";
}

std::string formatSlotDetail(u16 charId, monado::loadouts::Category category, int slot) {
    if (!monado::loadouts::isSlotUsed(charId, category, slot)) {
        return "No loadout saved in this slot.";
    }
    char buf[256];
    switch (category) {
    case monado::loadouts::Category::Gear: {
        const auto g = monado::loadouts::getGearLoadout(charId, slot);
        const char* wpn = lookupWeaponName(g);
        const int armor = countArmorPieces(g);
        const int gems = countSocketedGems(g);
        if (wpn != nullptr && wpn[0] != '\0') {
            std::snprintf(buf, sizeof(buf), "Weapon: %s   Armor: %d/5   Gems: %d", wpn, armor, gems);
        } else {
            std::snprintf(buf, sizeof(buf), "Gear: %d/6   Armor: %d/5   Gems: %d", countEquippedPieces(g), armor, gems);
        }
        return buf;
    }
    case monado::loadouts::Category::Skills: {
        const auto sk = monado::loadouts::getSkillLoadout(charId, slot);
        const std::string tree = lookupSkillTreeName(charId, sk.activeBranch);
        const int links = countLinkedSkills(sk);
        std::snprintf(buf, sizeof(buf), "Skill Tree: %s   Linked Skills: %d", tree.c_str(), links);
        return buf;
    }
    case monado::loadouts::Category::Arts: {
        const auto a = monado::loadouts::getArtsLoadout(charId, slot);
        const int n = countEquippedArts(charId, a);
        const std::string names = formatArtsNameList(charId, a, 4);
        if (!names.empty()) {
            std::snprintf(buf, sizeof(buf), "Battle Arts (%d): %s", n, names.c_str());
        } else {
            std::snprintf(buf, sizeof(buf), "Battle Arts: %d/8", n);
        }
        return buf;
    }
    case monado::loadouts::Category::Character: {
        const auto c = monado::loadouts::getCharacterLoadout(charId, slot);
        const char* wpn = lookupWeaponName(c.gear);
        const std::string tree = lookupSkillTreeName(charId, c.skills.activeBranch);
        const int armor = countArmorPieces(c.gear);
        const int gems = countSocketedGems(c.gear);
        const int links = countLinkedSkills(c.skills);
        const int arts = countEquippedArts(charId, c.arts);
        if (wpn != nullptr && wpn[0] != '\0') {
            std::snprintf(buf, sizeof(buf), "%s (%d/5 Armor, %d Gems)  |  %s (%d Links)  |  %d Arts",
                          wpn, armor, gems, tree.c_str(), links, arts);
        } else {
            std::snprintf(buf, sizeof(buf), "%d/6 Gear (%d Gems)  |  %s (%d Links)  |  %d Arts",
                          countEquippedPieces(c.gear), gems, tree.c_str(), links, arts);
        }
        return buf;
    }
    }
    return "";
}

namespace {

u16 lookupEquipIconId(const monado::loadouts::EquipSlotRef& ref, ItemKind kind) {
    if (ref.empty() || CfBdat::spItmItemListFileData == nullptr) {
        return 0;
    }
    const u16 places = CItemBlock::countPlaces(kind);
    if (ref.slotIndex >= 0 && static_cast<u16>(ref.slotIndex) < places) {
        CItemData* item = CItemBlock::getKindItem(kind, ref.slotIndex);
        if (equipMatchesFingerprint(item, ref)) {
            return BdatGetU16Direct(CfBdat::spItmItemListFileData, "icon", item->mWord.mId);
        }
    }
    CItemRec rec;
    rec.mBits = ref.itemBits;
    return BdatGetU16Direct(CfBdat::spItmItemListFileData, "icon", rec.mWord.mId);
}

u16 lookupWeaponIconId(const monado::loadouts::GearLoadout& g) {
    return lookupEquipIconId(g.slots[CtrlObjectParamEquipStats::SLOT_WEAPON], ITEM_KIND_WEAPON);
}

void collectArmorIconIds(const monado::loadouts::GearLoadout& g, u16 out[5]) {
    for (int s = 0; s < 5; ++s) {
        out[s] = lookupEquipIconId(g.slots[s], static_cast<ItemKind>(kEquipKinds[s]));
    }
}

void collectArtsIconIds(u16 charId, const monado::loadouts::ArtsLoadout& a, u16 outBase[8], u16 outIcon[8]) {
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
    for (int s = 0; s < 8; ++s) {
        const u8 artId = a.palettes[row][0][s];
        if (artId != 0) {
            outIcon[s] = BdatGetU16ByTableKey("pc_arts", "icon", artId);
            outBase[s] = BdatGetU16ByTableKey("pc_arts", "icon_base", artId);
        } else {
            outIcon[s] = 0;
            outBase[s] = 0;
        }
    }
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

void collectWeaponGemPreviews(const monado::loadouts::GearLoadout& g, std::vector<GemPreview>& out) {
    out.clear();
    const auto& wpn = g.slots[CtrlObjectParamEquipStats::SLOT_WEAPON];
    if (wpn.empty()) {
        return;
    }
    const int slots = wpn.slotCount < 3 ? wpn.slotCount : 3;
    for (int i = 0; i < slots; ++i) {
        GemPreview gp;
        if (i == 0 && (wpn.fixedGemBits != 0 || wpn.fixedGemSlot != 0)) {
            CItemRec rec;
            rec.mBits = wpn.fixedGemBits;
            rec.mSlotBits = wpn.fixedGemSlot;
            gp.present = true;
            gp.element = CfBdat::spBtlSkillListFileData != nullptr
                             ? BdatGetU8Direct(CfBdat::spBtlSkillListFileData, "atr_type", rec.mSlot.mId)
                             : 0;
            gp.label = formatGemNameAndRank(rec);
        } else if (!wpn.gems[i].empty()) {
            CItemRec rec;
            rec.mBits = wpn.gems[i].gemBits;
            rec.mSlotBits = wpn.gems[i].gemSlotBits;
            gp.present = true;
            gp.element = CfBdat::spBtlSkillListFileData != nullptr
                             ? BdatGetU8Direct(CfBdat::spBtlSkillListFileData, "atr_type", rec.mSlot.mId)
                             : 0;
            gp.label = formatGemNameAndRank(rec);
        } else {
            gp.present = false;
            gp.element = 0;
            gp.label = "Empty";
        }
        out.push_back(gp);
    }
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

SlotPreview buildSlotPreview(u16 charId, monado::loadouts::Category category, int slot) {
    SlotPreview p;
    if (!monado::loadouts::isSlotUsed(charId, category, slot)) {
        p.used = false;
        p.line1 = "No loadout saved in this slot.";
        return p;
    }
    p.used = true;
    char buf[256];
    switch (category) {
    case monado::loadouts::Category::Gear: {
        const auto g = monado::loadouts::getGearLoadout(charId, slot);
        p.weaponIconId = lookupWeaponIconId(g);
        collectArmorIconIds(g, p.armorIconIds);
        const char* wpn = lookupWeaponName(g);
        const int gems = countSocketedGems(g);
        if (wpn != nullptr && wpn[0] != '\0') {
            p.line1 = wpn;
        } else {
            std::snprintf(buf, sizeof(buf), "%d/6 Gear", countEquippedPieces(g));
            p.line1 = buf;
        }
        collectWeaponGemPreviews(g, p.gems);
        if (p.gems.empty()) {
            std::snprintf(buf, sizeof(buf), "Total Gems: %d", gems);
            p.line2 = buf;
        }
        break;
    }
    case monado::loadouts::Category::Skills: {
        const auto sk = monado::loadouts::getSkillLoadout(charId, slot);
        const std::string tree = lookupSkillTreeName(charId, sk.activeBranch);
        const int links = countLinkedSkills(sk);
        const int coins = countLinkedSkillCoins(sk);
        p.skillBranch = static_cast<u8>(sk.activeBranch + 1);
        p.linkedIconCount = 0;
        for (int r = 0; r < monado::loadouts::kLinkedChars && p.linkedIconCount < 10; ++r) {
            for (int e = 0; e < monado::loadouts::kLinkedEntries && p.linkedIconCount < 10; ++e) {
                const u16 row = sk.linkedRows[r][e];
                if (row != 0) {
                    u8 target = CfBdat::spBtlPsvSkillFileData != nullptr
                                    ? BdatGetU8Direct(CfBdat::spBtlPsvSkillFileData, "target", row)
                                    : 1;
                    p.linkedTargets[p.linkedIconCount++] = target;
                }
            }
        }
        std::snprintf(buf, sizeof(buf), "Skill Tree: %s    |    Linked: %d    |    Coins: %d",
                      tree.c_str(), links, coins);
        p.line2 = buf;
        break;
    }
    case monado::loadouts::Category::Arts: {
        const auto a = monado::loadouts::getArtsLoadout(charId, slot);
        const int n = countEquippedArts(charId, a);
        p.hasArtsRow = true;
        collectArtsIconIds(charId, a, p.artsBaseIds, p.artsIconIds);
        const std::string names = formatArtsNameList(charId, a, 5);
        if (names.empty()) {
            std::snprintf(buf, sizeof(buf), "No arts equipped  (0/8)");
        } else {
            std::snprintf(buf, sizeof(buf), "%s  (%d/8)", names.c_str(), n);
        }
        p.line2 = buf;
        break;
    }
    case monado::loadouts::Category::Character: {
        const auto c = monado::loadouts::getCharacterLoadout(charId, slot);
        p.weaponIconId = lookupWeaponIconId(c.gear);
        collectArmorIconIds(c.gear, p.armorIconIds);
        const char* wpn = lookupWeaponName(c.gear);
        const std::string tree = lookupSkillTreeName(charId, c.skills.activeBranch);
        const int gems = countSocketedGems(c.gear);
        const int links = countLinkedSkills(c.skills);
        const int arts = countEquippedArts(charId, c.arts);
        if (wpn != nullptr && wpn[0] != '\0') {
            p.line1 = wpn;
        } else {
            std::snprintf(buf, sizeof(buf), "%d/6 Gear", countEquippedPieces(c.gear));
            p.line1 = buf;
        }
        std::snprintf(buf, sizeof(buf), "%s (%d Links)    |    %d Arts    |    %d Gems",
                      tree.c_str(), links, arts, gems);
        p.line2 = buf;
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
