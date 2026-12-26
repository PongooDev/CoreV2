#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Containers/Map.h"
#include "Reflection.h"
#include "UObject/NameTypes.h"
#include "UObject/Stack.h"

class AFortPlayerController;
class UWorld;

struct FFortSpecialEventGEData
{
    UClass* GameplayEffect;
    int32_t Level;
};

// The live events' mutator (Mutator.SpecialEvent: Athena_GameMode's SpecialEventModifier, from 7.20). 8.51's Unvaulting
// (BP_SnowScripting's SetLootWeights, on OnRep_UnvaultedItemName) gives it the vote's winner as a named weight for the
// containers' loot: NamedWeightForContainerLootRoll (GW.DrumGun) and WeightForContainerLootRoll (AthenaGameData's
// GW.DrumGun row, 0.85), which 8.51's AthenaLootPackages_Client rows name in their NamedWeightMult (the Drum Gun's
// WorldList.AthenaLoot.Weapon.AssaultAuto rows, Weight 0).
class AFortAthenaMutator_SpecialEvent : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_SpecialEvent, FortniteGame)
    DefineUFunction(SendToNightNight)

public:
    DefineUProperty(FName, NamedWeightForContainerLootRoll)
    DefineUProperty(float, WeightForContainerLootRoll)

    // ToggleAllPlayersInvincibility's flag (7.30 0xDE3540 stores it, then 0xDE6FA0 applies it): the mutator's check, also run
    // from its Tick every PlayerInvincibilityCheckFrequency while the game state's GamePhase is Aircraft or SafeZones, sets
    // bCanBeDamaged = !bPlayersAreInvincible on the pawns of World's PlayerControllerList cast to AFortPlayerControllerAthena.
    DefineUProperty(bool, bPlayersAreInvincible)
    static bool HasPlayersAreInvincible() { return StaticClass() && Member_bPlayersAreInvincible.IsAvailable(); }
    // The match's special event mutator: in the game state's mutator list, or the game mode's (Athena_GameMode's
    // SpecialEventModifier). Null without one or before the class exists (7.20).
    static AFortAthenaMutator_SpecialEvent* GetCurrent(UWorld* World);

    // The bus PlacePlayersInAircraft (12.61 0x1B184A0) spawns at the event's end and boards everyone onto (12.61 +0x380,
    // 21.40 PDB +0x548; replicated, its OnRep_Aircraft has the clients place themselves). Null until then.
    DefineUProperty(AActor*, EventAircraft)
    static bool HasEventAircraft() { return StaticClass() && Member_EventAircraft.IsAvailable(); }

    static bool HasContainerLootRollWeight() { return StaticClass() && Member_NamedWeightForContainerLootRoll.IsAvailable() && Member_WeightForContainerLootRoll.IsAvailable(); }

    // 21.40's mutator event of the name (AFortAthenaMutator_WarEffort's): the mutator's named weight for the loot rolls.
    // 8.51 reads its two fields nowhere (the rolls are server code): Core's loot rolls ask the game state for them.
    void FortGameStateAthena_ModifyNamedWeights(TMap<FName, float>& NamedWeights) const;

    // The gameplay effects a player gets as they log in (14.60 +0x520, new there: GE_EmptyHandNoPickAxeAndNoBuild in the
    // event's lobby).
    DefineUProperty(TArray<FFortSpecialEventGEData>, GameplayEffectsToApplyOnLogin)
    // 14.60 slot 0x17A (0x223CEC0), intact: gives the player's ability system GameplayEffectsToApplyOnLogin.
    void FortGameStateAthena_OnLoggedIn(AFortPlayerController* PlayerController);

    // 14.50+: the season's last event is over (14.60: BP_Junior_Scripting calls it after its end film). Its exec is the one
    // all empty natives share.
    void SendToNightNight();
    DECLARE_FUNCTION(execSendToNightNight);
    static void HookNatives();
};
