#pragma once

#include "Containers/Array.h"
#include "UObject/Object.h"
#include "UObject/Stack.h"

class AFortPlayerController;
struct FActiveGameplayModifierHandle;
struct FTieredModifierSetData;
template <class T>
class TStructArray;
class UFortWorldItemDefinition;

// Challenge the Horde's Blueprint helpers. 5.0 strips the server side of these (their execs call the shared empty function
// after reading the parameters; the three without any share 0x1366AA0): the combat zone's starting loot, the loot of each
// wave won, and at a tier's end the reset of the players' combat zone inventories, the return of downed and dead players and
// the defenders' leaving, and SetDeployableBaseMatchJoinability (0x1366B10: no joining during a tier). Core restores
// those. The rest are the build's.
class UFortDeployableBaseLibrary : public UObject
{
    DefineUnrealClass(UFortDeployableBaseLibrary, FortniteGame)
    DefineUFunction(SetupDeployableBaseCombatZoneInventoriesOnPlayers)
    DefineUFunction(GrantPlayersCompletedWaveRewards)
    DefineUFunction(ResetDeployableBaseHordePlayerInventories)
    DefineUFunction(IsWorldItemDefValidToPersistForDeployableBasePlayerInventory)
    DefineUFunction(ForceDeployableBaseHordePlayersToResetAndRespawn)
    DefineUFunction(ForceClearAllDefenders)
    DefineUFunction(SetDeployableBaseMatchJoinability)
    // The tier's wave modifiers: AFortGameStateZone::HookApplyWaveBasedModifiers.
    DefineUFunction(ApplyTieredModifierSet)

public:
    // Each player gets the loot of the tier's starting tier groups (the layout's loot set, StartOfCollectionItemTierGroups:
    // building, crafting and ammo) and of the Horde Skill Tree's CombatZoneStartLootGrantUnlocks they own.
    static void SetupDeployableBaseCombatZoneInventoriesOnPlayers(UObject* WorldContextObject, const TArray<FName>& TierGroups, const TArray<AFortPlayerController*>& PlayerControllers);
    // Every player gets the loot of the wave's tier groups (SuccessfulWaveItemTierGroups) and of the
    // CombatZoneWaveCompleteLootGrantUnlocks they own.
    static void GrantPlayersCompletedWaveRewards(UObject* WorldContextObject, int32_t Tier, int32_t Wave, int32_t NumberOfPlayers, const TArray<FName>& TierGroups);
    // What a combat zone gave (the items a deployable base keeps: resources, ammo, traps and ingredients) leaves every
    // player's inventory, before a tier and after it.
    static void ResetDeployableBaseHordePlayerInventories(UObject* WorldContextObject);
    static bool IsWorldItemDefValidToPersistForDeployableBasePlayerInventory(const UFortWorldItemDefinition* ItemDefinition);
    // A tier's end: downed players get up and dead ones come back, before the mission teleports everyone to their plots.
    static void ForceDeployableBaseHordePlayersToResetAndRespawn(UObject* WorldContextObject);
    // A tier's end: every defender post lets its defender go.
    static void ForceClearAllDefenders(UObject* WorldContextObject);
    // Mission_ChallengeTheHorde: false as a tier starts, true once it is over.
    static void SetDeployableBaseMatchJoinability(UObject* WorldContextObject, bool bMatchJoinable);
    // A Horde wave's modifiers.
    static void ApplyTieredModifierSet(UObject* WorldContextObject, const TStructArray<FTieredModifierSetData>& ModifierSetData, int32_t Tier, int32_t WaveNum, bool bDeferTemporaryModifiers, TArray<FActiveGameplayModifierHandle>& OutAppliedModifiers);

    DECLARE_FUNCTION(execSetupDeployableBaseCombatZoneInventoriesOnPlayers);
    DECLARE_FUNCTION(execGrantPlayersCompletedWaveRewards);
    DECLARE_FUNCTION(execResetDeployableBaseHordePlayerInventories);
    DECLARE_FUNCTION(execForceDeployableBaseHordePlayersToResetAndRespawn);
    DECLARE_FUNCTION(execForceClearAllDefenders);
    DECLARE_FUNCTION(execSetDeployableBaseMatchJoinability);
    DECLARE_FUNCTION(execApplyTieredModifierSet);

    static void HookNatives();
};
