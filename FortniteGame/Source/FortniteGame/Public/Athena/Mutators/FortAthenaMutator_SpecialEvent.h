#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Containers/Map.h"
#include "Reflection.h"
#include "UObject/NameTypes.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"

class AController;
class AFortPlayerController;
class AFortPlayerControllerAthena;
class UWorld;

struct FFortSpecialEventGEData
{
    UClass* GameplayEffect;
    int32_t Level;
};

// What a player's client reached in an event (from 15.00, 0x18 bytes: the tag is at 0xC, where an FGameplayTag of Core's,
// 8-aligned, can't be).
struct FSpecialClientEvent
{
    AFortPlayerControllerAthena* PlayerController = nullptr;
    float TimeSeconds = 0.0f;
    FPackedName EventTag;
    int32_t Count = 0;
};
static_assert(offsetof(FSpecialClientEvent, EventTag) == 0xC && sizeof(FSpecialClientEvent) == 0x18);

// The live events' mutator (Mutator.SpecialEvent: Athena_GameMode's SpecialEventModifier, from 7.20). 8.51's Unvaulting
// (BP_SnowScripting's SetLootWeights, on OnRep_UnvaultedItemName) gives it the vote's winner as a named weight for the
// containers' loot: NamedWeightForContainerLootRoll (GW.DrumGun) and WeightForContainerLootRoll (AthenaGameData's
// GW.DrumGun row, 0.85), which 8.51's AthenaLootPackages_Client rows name in their NamedWeightMult (the Drum Gun's
// WorldList.AthenaLoot.Weapon.AssaultAuto rows, Weight 0).
class AFortAthenaMutator_SpecialEvent : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_SpecialEvent, FortniteGame)
    DefineUFunction(SendToNightNight)
    DefineUFunction(SetIsSimulatingDamage)
    DefineUFunction(ShrinkSafeZone)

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

    // A shrinking storm circle is done in a moment. 15.50's (0x2505440) is whole; 16.00's exec (0x4CB92BC), which has the body
    // inlined, lost both of the indicator's setters and only logs. Only where AFortSafeZoneIndicator::bPhaseTimesMissing.
    void ShrinkSafeZone();
    DECLARE_FUNCTION(execShrinkSafeZone);
    static void HookShrinkSafeZone();

    // The event's Blueprint (16.00's BP_Yogurt_Scripting) binds all three on the server. UnhandledPlayerControllers are the
    // players who came before it bound OnInitController; its FlushUnhandledPlayerControllers call hands them over.
    DefineUProperty(FMulticastScriptDelegate, OnPawnLoaded)
    DefineUProperty(FMulticastScriptDelegate, OnInitController)
    DefineUProperty(FMulticastScriptDelegate, OnSpecialClientEvent)
    DefineUProperty(TArray<AFortPlayerControllerAthena*>, UnhandledPlayerControllers)
    DefineUProperty(bool, bPawnsOnlyRelevantToOwner)
    static bool HasSpecialClientEvent() { return StaticClass() && Member_OnSpecialClientEvent.IsAvailable(); }

    // 15.50 0x2501740; gone from 16.00 with its only caller.
    void HandleSpecialClientEvent(const FSpecialClientEvent& ClientEvent);

    // 21.40's AFortAthenaMutator::HandleInitNewPlayer. 15.50's (slot 0xDC, 0x24FDFB0) is whole: the event's two components
    // for the player's controller, and bIsSimulatingDamage for their player state. 16.00's (slot 0xDC, 0x43F1618) keeps only
    // what a client does; its BeginPlay (0x43E8E94) still does the rest for the players there are by then.
    void HandleInitNewPlayer(AController* NewPlayer);

private:
    // The player's client has their pawn (AFortPlayerController::ServerClientPawnLoaded, through the game state). 15.50's
    // (slot 0x189, 0x24FAFC0) is whole; 16.00's (slot 0x18A, 0x43EC710) lost the server's part.
    void FortGameStateAthena_OnClientPawnLoaded(AFortPlayerController* PlayerController);
    static uint8_t FortGameStateAthena_OnClientPawnLoadedHK(AFortAthenaMutator_SpecialEvent* This, AFortPlayerController* PlayerController);
    static void HookVTables();
};
