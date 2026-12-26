#pragma once

#include "ArsenicCorePlayerComponent.h"
#include "Athena/Mutators/FortAthenaMutator.h"
#include "Containers/Array.h"
#include "GameplayEffect.h"
#include "Reflection.h"
#include "UObject/Stack.h"

class AController;
class AFortPickup;
class AFortPlayerPawn;
class AFortPlayerPawnAthena;
class AFortPlayerStateAthena;
class UFortItem;

// 14.40's orders.
enum class EConsumePickupsDropOnDeathFilterRule : uint8_t
{
    DiscardLowestRarityItem,
    DiscardHighestRarityItem
};

enum class EConsumePickupsDropOnDeathFilterRule_Definitive : uint8_t
{
    DiscardNewestItem,
    DiscardOldestItem
};

// 14.40: who feeds on pickups instead of taking them, what that does for them and what they leave behind. The rules are
// intact, asked by the client's prompt; the manager, the components and the drop aren't set up in the build.
class AFortAthenaMutator_ConsumePickups : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_ConsumePickups, ArsenicCoreRuntime)
    DefineUFunction(OnAllGameplayModifiersRegistered)
    DefineUFunction(OnRep_ManagerObject)

public:
    // Replicated. The interface it is asked through (UConsumePickupsManager) is cached by its OnRep.
    DefineUProperty(UObject*, ManagerObject)
    DefineUProperty(bool, bFindAndSetManagerMutatorAutomatically)
    DefineUProperty(UClass*, ConsumePickupsControllerComponentClass)
    // [8], by the item's rarity.
    DefineUProperty(UClass*, GameplayEffectClassesToApplyByRarity)
    DefineUProperty(EConsumePickupsDropOnDeathFilterRule_Definitive, DefinitiveDropOnDeathFilterRule)
    DefineUProperty(TArray<EConsumePickupsDropOnDeathFilterRule>, DropOnDeathFilterRules)
    DefineUStructProperty(FScalableFloat, MaxConsumedItemsToDropOnDeath)
    DefineUStructProperty(FScalableFloat, bCanConsumeWhenHealthIsFull)

    static bool IsAvailable();

    void HandleInitNewPlayer(AController* NewPlayer);
    // Core's name for the setting of ManagerObject, which bFindAndSetManagerMutatorAutomatically asks for.
    void SetManagerObject(UObject* InManagerObject);

    bool CanPawnConsumePickup(AFortPlayerPawn* Pawn, AFortPickup* Pickup);
    UClass* GetGameplayEffectClassToApplyToConsumingPlayer(AFortPickup* Pickup);
    UFortItem* GetItemToDiscardFromDropOnDeathItems(const TArray<UFortItem*>& ItemCandidates);
    int32_t GetMaxConsumedItemsToDropOnDeath();
    void AFortGameModeAthena_OnPawnDeathNoRespawning(AFortPlayerPawnAthena* DeadPawn);

    // DeathIndex: the slot AFortAthenaMutator_ArsenicCore found for the same virtual.
    static void HookVTables(int32_t DeathIndex);

private:
    static uint8_t OnPawnDeathNoRespawningHK(AFortAthenaMutator_ConsumePickups* This, AFortPlayerPawnAthena* DeadPawn);
};

// Midas' Revenge's: its Shadows feed.
class AFortAthenaMutator_ConsumePickups_ArsenicCore : public AFortAthenaMutator_ConsumePickups
{
    DefineUnrealClass(AFortAthenaMutator_ConsumePickups_ArsenicCore, ArsenicCoreRuntime)
    DefineUFunction(OnPlayerStatusChanged)

public:
    void OnPlayerStatusChanged(AFortPlayerStateAthena* PlayerState, EArsenicCorePlayerStatus PlayerStatus);

    static void HookNatives();

private:
    DECLARE_FUNCTION(execOnPlayerStatusChanged);
};
