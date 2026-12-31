#pragma once

#include "Containers/Array.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Items/FortItem.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/AssetPtr.h"

class AFortAthenaAIBotController;
class AFortAthenaMutator_PerkSystemMutator;
class AFortPlayerControllerAthena;
class UAbilitySystemComponent;
class UFortAbilitySet;

// Spy Games' tech (12.00+, Athena/Items/SpyTech/ItemDef/STID_*): a perk the player picks at the perk screen. Its ability
// set gives the weapon or the passive (GE_SpyTech_GA_Grant_* grants GA_SpyTech_GrantItem_*, which gives the item).
class UFortSpyTechItemDefinition : public UObject
{
    DefineUnrealClass(UFortSpyTechItemDefinition, FortniteGame)

public:
    // 12.00-12.30; 12.40 holds both as soft references (AbilitySetSoftRef, PerkGameplayEffectSoftRef).
    DefineOptionalUProperty(UFortAbilitySet*, AbilitySet)
    DefineOptionalUProperty(TAssetPtr<UFortAbilitySet>, AbilitySetSoftRef)
    DefineUProperty(FGameplayTag, ItemTag)
    DefineUProperty(FGameplayTagContainer, ExclusionTags)
    // Tech.Spy.FirstRoll on the weapons a first roll offers.
    DefineUProperty(FGameplayTagContainer, FilterTags)
    // A row of the playlist's OverrideGameData (Infiltration.STID_*): 0 turns the tech off.
    DefineUStructProperty(FScalableFloat, IsEnabledAsFloat)
    DefineOptionalUProperty(UClass*, PerkGameplayEffect)
    DefineOptionalUProperty(TAssetSubclassOf<UObject>, PerkGameplayEffectSoftRef)

    // The hard reference, else the soft one loaded (12.40+).
    UFortAbilitySet* LoadAbilitySet() const;
    UClass* LoadPerkGameplayEffect() const;
};

// One faction level's tech (12.21 0x10).
struct FPlayerPerkLevel
{
    TArray<UFortSpyTechItemDefinition*> PlayerPerks;
};
static_assert(sizeof(FPlayerPerkLevel) == 0x10);

// A faction's tech (PTID_SpyTeam_01 Ego, _02 Alter): PlayerPerkLevels[N] is what faction level N + 1 adds.
class UFortPlayerPerksItemDefinition : public UObject
{
    DefineUnrealClass(UFortPlayerPerksItemDefinition, FortniteGame)

public:
    DefineUProperty(TArray<FPlayerPerkLevel>, PlayerPerkLevels)
    static bool HasPlayerPerkLevels() { return StaticClass() && Member_PlayerPerkLevels.IsAvailable(); }
};

// A faction's athena profile item (PlayerTech:ptid_spyteam_01/_02): its level is the player's faction level, and the
// favorite one is the faction the player chose in the lobby (SetItemFavoriteStatus).
class UFortPlayerPerksItem : public UFortAccountItem
{
    DefineUnrealClass(UFortPlayerPerksItem, FortniteGame)
};

// One tech bundle of a roll (12.21 0x10: TArray<UFortSpyTechItemDefinition*> Items): the perk screen's entry widget i
// shows PerkSelection[i].Items[0] and [1] and needs both (UInfiltrationPerkSelectionPanel::OnPerkSelectionEvent, 12.21
// 0xFFFF800962181520), and the pick's ItemIndex is the bundle's index ("Select Tech Bundle").
// 12.30 adds float Time (0x18); read by the reflected size (TStructArray).
struct FPerkItemSet
{
    DefineUnrealStruct(FPerkItemSet, FortniteGame)

public:
    DefineUProperty(TArray<UFortSpyTechItemDefinition*>, Items)
};

// The playlist's perk settings, AFortAthenaMutator_PerkSystemMutator's MutatorData, copied to each player's component.
struct FPerkMutatorData
{
    DefineUnrealStruct(FPerkMutatorData, FortniteGame)
    DefineUProperty(FGameplayTag, PerkTag)
    DefineUProperty(FGameplayTag, FirstRollTag)
    // What a bundle pairs: one weapon or gadget (Tech.Spy.Item.*) and one passive (Tech.Spy.Passive.*).
    DefineOptionalUProperty(FGameplayTag, ItemPerkTag)
    DefineOptionalUProperty(FGameplayTag, PassivePerkTag)
    // TSubclassOf<UGameplayEffect>: one stack per perk to pick, each granting PerkTag (the client's perk screen opens while
    // the player state's ability system has the tag).
    DefineRenamedUProperty(UClass*, PerkUnlockedGameplayEffectClass, PerkUnlockedGE)
    DefineRenamedUProperty(UClass*, ShowPerkSelectGameplayEffectClass, ShowPerkSelectGE)
    DefineUStructProperty(FScalableFloat, StartingRerollCount)
    DefineUStructProperty(FScalableFloat, RerollsToGivePerPerkUnlock)
};

// Spy Games' perks on the player controller (12.00+; 21.40's UFortControllerComponent_SpyTechPerkSystem). The perk mutator
// (AFortAthenaMutator_PerkSystemMutator) makes one per player, unlocks perks for them (SpyRumble at the bus phase), takes
// their pick (OnMutatorItemSelected, from ServerSelectMutatorItem) and grants the tech on their pawn's load. 12.21
// (CL-12353830) keeps the mutator's side and strips every server body of the component: each call of it the mutator
// makes is the shared empty function (nullsub_3), and RollPerks (0xFFFF80095F171860) keeps only its guards. So no tech was
// ever offered or granted: no perk screen, no starting pistol (Core-Backend #518). The bodies here are Core's, from the
// data the build keeps; 21.40 names GrantAbilitiesFromSpyTech and CacheRoundStartInfo, the others are best guesses.
class UFortControllerComponent_PerkSystem : public UFortControllerComponent
{
    DefineUnrealClass(UFortControllerComponent_PerkSystem, FortniteGame)

public:
    DefineUProperty(float, ServerTimeToRelease)
    DefineUProperty(int32_t, RerollCount)
    DefineUProperty(TArray<UFortSpyTechItemDefinition*>, AllSelectedPerks)
    DefineUProperty(TArray<UFortSpyTechItemDefinition*>, DefaultPerks)
    DefineUStructArrayProperty(FPerkItemSet, PerkSelection)
    DefineUProperty(TArray<UFortSpyTechItemDefinition*>, SpyTechArray)
    DefineUStructProperty(FPerkMutatorData, MutatorData)
    // 12.20+.
    DefineUProperty(FGameplayTag, CachedFactionTag)
    static bool HasPerkMembers();

    // 12.21: the mutator's component maker (0xFFFF80095F140D70) hands the new component its MutatorData.
    void SetMutatorData(const FPerkMutatorData& InMutatorData);
    // Offers the next pick: three bundles (PerkSelection), each one item and one passive of the player's tech not picked
    // yet (a first roll's items are the FirstRollTag ones). bReroll spends one of RerollCount.
    void RollPerks(bool bReroll);
    // 12.21 UnlockPerkForPlayer's (0xFFFF80095F14FBE0) three calls after its roll: the rerolls an unlock gives, the time the
    // pick screen lets go, and the unlock itself (Count PerkUnlockedGameplayEffectClass stacks; the select screen's effect unless
    // the mutator delays the screen).
    void AddRerollsForPerkUnlock();
    void SetServerTimeToRelease(float InServerTimeToRelease);
    void AddPerksToUnlock(int32_t Count, bool bShowSelectScreen);
    // The player's pick (OnMutatorItemSelected's ItemIndex, the bundle's index) from the current offer: both of the
    // bundle's tech into AllSelectedPerks.
    void SelectPerk(int32_t ItemIndex);
    // One unlock used: a PerkUnlockedGameplayEffectClass stack off (OnMutatorItemSelected then rolls again while the tag is left).
    void ConsumePerkUnlock();
    // Equips DefaultPerks' and AllSelectedPerks' ability sets (and their perk effects) on the player state's ability
    // system, taking off the ones it equipped before.
    void GrantAbilitiesFromSpyTech();

    // The tech a roll picks from: the faction's PlayerPerkLevels up to the player's faction level (the server half of
    // 21.40's CacheRoundStartInfo, whose 12.21 body (0xFFFF80095F15A750) skips the profile with authority).
    void CacheRoundStartInfo();
    // The build's intact UFortControllerComponent_SpyTechPerkSystem::GetAndCacheFactionTag (21.40 name; 12.21
    // 0xFFFF80095F1670F0): CachedFactionTag from the favorite PlayerTech item of the owner's athena profile, through
    // MutatorData.FactionItemMapping, also put on the player state's ability system as a loose tag. None without it.
    FGameplayTag GetAndCacheFactionTag();

    AFortPlayerControllerAthena* GetOwningController() const;

    // Core's: the mutator makes components for player controllers only, and no weapon lies about in Operation: Infiltration, so its
    // bots stood there with their pickaxes. With each round (PickSpyTechForBot) a bot takes one more first roll weapon of its
    // faction's level 1, no passive; that and DefaultPerks are equipped then and with each new pawn, as a player's.
    static void PickSpyTechForBot(AFortAthenaAIBotController* Bot, AFortAthenaMutator_PerkSystemMutator* Mutator);
    static void GrantSpyTechToBot(AFortAthenaAIBotController* Bot);

    // The redirects, found from AFortAthenaMutator_PerkSystemMutator's own code (12.00+ only).
    static void HookCallSites();

private:
    static void FindFactionTagNative();
    // 16.00's places. The number of them written.
    static int32_t HookInlinedCallSites(uintptr_t Maker, uintptr_t UnlockForPlayer, uintptr_t UnlockLog, uintptr_t ItemSelected, uintptr_t AliveLog);
};
