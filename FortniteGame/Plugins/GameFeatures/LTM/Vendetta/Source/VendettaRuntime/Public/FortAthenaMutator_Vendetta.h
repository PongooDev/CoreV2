#pragma once

#include "Athena/Mutators/FortAthenaMutator_Wax.h"
#include "Containers/Array.h"
#include "Containers/ScriptMap.h"
#include "Engine/NetSerialization.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Misc/Guid.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/AssetPtr.h"
#include "UObject/Stack.h"
#include "UObject/WeakObjectPtr.h"
#include "VendettaPlayerComponent.h"

class AController;
class AFortPawn;
class AFortPlayerPawnAthena;
class AFortPlayerStateAthena;
class AVendettaHunterAIBotController;
class UActorComponent;
class UEnvQuery;
class UEnvQueryInstanceBlueprintWrapper;
class UFortItemDefinition;
class UFortWorldItem;
class UFortWorldItemDefinition;
struct FTransform;

// A bounty: whose it is and who it is on. BonusReward, Rarity and the component stay with each machine (RepSkip): each works them
// out for itself.
struct FVendettaBountyPuckTargetData : public FFastArraySerializerItem
{
    DefineUnrealStruct(FVendettaBountyPuckTargetData, VendettaRuntime)
    DefineUProperty(FGuid, TrackerGuid)
    DefineUProperty(AFortPlayerStateAthena*, TargetPlayerState)
    DefineUProperty(AFortPlayerStateAthena*, OwnerPlayerState)
    DefineUProperty(int32_t, BonusReward)
    DefineUProperty(UActorComponent*, BountyPuckWeaponComponent)
    static bool IsAvailable()
    {
        return Member_TrackerGuid.IsAvailable() && Member_TargetPlayerState.IsAvailable() && Member_OwnerPlayerState.IsAvailable() && Member_BonusReward.IsAvailable() && Member_BountyPuckWeaponComponent.IsAvailable();
    }
};

struct FVendettaBountyPuckTargetingDataArray : public FFastArraySerializer
{
    DefineUnrealStruct(FVendettaBountyPuckTargetingDataArray, VendettaRuntime)
    DefineUStructArrayProperty(FVendettaBountyPuckTargetData, Entries)
};

// Since when a player lives, which the bounty on them grows with.
struct FVendettaPlayerData
{
    DefineUnrealStruct(FVendettaPlayerData, VendettaRuntime)
    DefineUProperty(AFortPlayerStateAthena*, PlayerState)
    DefineUProperty(float, LastPlayerSpawnTime)
    static bool IsAvailable() { return Member_PlayerState.IsAvailable() && Member_LastPlayerSpawnTime.IsAvailable(); }
};

struct FVendettaEQSQueryData
{
    DefineUnrealStruct(FVendettaEQSQueryData, VendettaRuntime)
    DefineUProperty(FName, ParameterName)
    DefineUStructProperty(FScalableFloat, ParameterValue)
    static bool IsAvailable() { return Member_ParameterName.IsAvailable() && Member_ParameterValue.IsAvailable(); }
};

struct FBountyQuestSettings
{
    DefineUnrealStruct(FBountyQuestSettings, FortniteGame)
    DefineUStructProperty(FScalableFloat, MediumThreatRange)
    DefineUStructProperty(FScalableFloat, HighThreatRange)
    DefineUStructProperty(FScalableFloat, ThreatRefreshRate)
    static bool IsAvailable() { return Member_MediumThreatRange.IsAvailable() && Member_HighThreatRange.IsAvailable() && Member_ThreatRefreshRate.IsAvailable(); }
};

// 15.30's Mando's Bounty (Playlist_Vendetta_Solo to _Squads, Mutator_Vendetta), a child of Wick's Bounty's: the credits, lives,
// leaders and the end are that one's. The client build (CL-15341163) keeps what a client shows, the storm phases' hunters
// (AFortAthenaMutator_SafeZoneStateBasedActorSpawner, whole) and HandleLogout; everything the server did of its own is gone:
// who is on whose puck, the pucks themselves, the quests, near and far, the Mandalorian, the coins' places. The bodies here are
// best guesses from the settings, the client's readers and the Blueprints.
class AFortAthenaMutator_Vendetta : public AFortAthenaMutator_Wax
{
    DefineUnrealClass(AFortAthenaMutator_Vendetta, VendettaRuntime)
    DefineUFunction(RegisterBountyPuckWeaponComponent)
    DefineUFunction(UnregisterBountyPuckWeaponComponent)
    DefineUFunction(MulticastOnMasterHunterDied)

public:
    static bool IsAvailable();
    static AFortAthenaMutator_Vendetta* GetCurrent(UWorld* World);
    // Where Epic's AFortGameModeAthena::InitNewPlayer asks the mutators (see AFortGameModeZone).
    static void HandleInitNewPlayerForAll(AFortPlayerController* NewPlayer);
    void HandleInitNewPlayer(AController* NewPlayer);

    // Core's: a hunter of the spawner's, or the Mandalorian, has its pawn (AFortAthenaAIBotController::NotifyPawnLoaded).
    void OnHunterAIPawnLoaded(AVendettaHunterAIBotController* Hunter);

    AFortPlayerStateAthena* GetBountyPuckTarget(const FGuid& TrackerGuid);
    void RegisterBountyPuckWeaponComponent(const FGuid& TrackerGuid, UActorComponent* BountyPuckWeaponComponent);
    void UnregisterBountyPuckWeaponComponent(const FGuid& TrackerGuid, UActorComponent* BountyPuckWeaponComponent);

    // Core's: for the spawn query's context. False while the Mandalorian has nobody to come for.
    static bool GetMasterHunterTargetLocation(FVector& OutLocation);

    // The cheats' (UFortCheatManager_Vendetta).
    DefineUProperty(bool, bCheatPlacementEffectVisible)
    DefineUProperty(bool, bCheatPuckValueVisible)
    DefineUProperty(UClass*, CloserAISpawnerData)
    DefineUProperty(UClass*, SniperAISpawnerData)
    DefineUProperty(UClass*, TankAISpawnerData)
    DefineUProperty(UClass*, MasterHunterAISpawnerData)
    static bool HasCheatMembers() { return Member_bCheatPlacementEffectVisible.IsAvailable() && Member_bCheatPuckValueVisible.IsAvailable(); }
    APawn* SpawnHunterAI(UClass* SpawnerData, const FVector& Location);

    static void HookVTables();

private:
    void OnGamePhaseChanged(uint8_t NewPhase);
    void FortGameStateAthena_OnClientPawnLoaded(AController* Controller);
    void CommonDeadPawn(AFortPawn* DeadPawn);
    void SpawnWaxPickup(const FVector& Location, const FRotator& Rotation, int32_t NumTokens, AFortPlayerPawnAthena* DeadPawn);

    // Core's names for the rest.
    void GiveBountyPuck(AFortPlayerStateAthena* Owner, bool bPreviousBountyWasCompleted);
    void GiveBountyPuckItem(AFortPlayerStateAthena* Owner, const FGuid& TrackerGuid);
    void GrantBountyQuests(AFortPlayerStateAthena* Owner, AFortPlayerStateAthena* Target, UFortItemDefinition* TargetQuest);
    AFortPlayerStateAthena* SelectBountyTarget(AFortPlayerStateAthena* Owner);
    FVendettaBountyPuckTargetData* FindBounty(const AFortPlayerStateAthena* Owner);
    void RemoveBounty(const AFortPlayerStateAthena* Owner);
    void SetBounty(AFortPlayerStateAthena* Owner, AFortPlayerStateAthena* Target, const FGuid& TrackerGuid);
    int32_t GetBountyBonus(const AFortPlayerStateAthena* Target);
    void SetPlayerSpawned(AFortPlayerStateAthena* PlayerState);
    void GrantEliminationAccolades(AFortPlayerStateAthena* Killer, AFortPlayerStateAthena* Victim, bool bWasTarget, bool bWasAllysTarget, bool bVictimHuntedKiller, int32_t VictimPlacement);
    void UpdateHuntedStatuses();

    void TrySpawnMasterHunter();
    void SpawnMasterHunter(const FVector& Location);
    void OnMasterHunterDied(AFortPlayerStateAthena* Killer);
    void FindWaxPickupLocation(int32_t NumTokens);
    void SetupCantinaHunterAI(AVendettaHunterAIBotController* Hunter);
    UEnvQueryInstanceBlueprintWrapper* RunSpawnQuery(UEnvQuery* Query, UFunction* Handler);
    static void SetQueryParam(UEnvQueryInstanceBlueprintWrapper* Query, FVendettaEQSQueryData& Data, float Scale);

    static void OnGamePhaseChangedHK(AFortAthenaMutator_Vendetta* This, uint8_t NewPhase);
    static uint8_t FortGameStateAthena_OnClientPawnLoadedHK(AFortAthenaMutator_Vendetta* This, AController* Controller);
    static void CommonDeadPawnHK(AFortAthenaMutator_Vendetta* This, AFortPawn* DeadPawn);
    static void SpawnWaxPickupHK(AFortAthenaMutator_Vendetta* This, const FVector& Location, const FRotator& Rotation, int32_t NumTokens, AFortPlayerPawnAthena* DeadPawn);
    DECLARE_FUNCTION(execRegisterBountyPuckWeaponComponent);
    DECLARE_FUNCTION(execUnregisterBountyPuckWeaponComponent);
    DECLARE_FUNCTION(execOnMasterHunterQueryFinished);
    DECLARE_FUNCTION(execOnWaxPickupQueryFinished);

    // Both replicated.
    DefineUStructProperty(FVendettaBountyPuckTargetingDataArray, BountyPuckTargetingData)
    DefineUProperty(TWeakObjectPtr<AFortPlayerStateAthena>, MasterHunterPlayerState)
    DefineUStructArrayProperty(FVendettaPlayerData, VendettaPlayerDataList)

    DefineUProperty(uint8_t, StartingBountyPuckGiveGamePhase)
    DefineUProperty(UFortWorldItemDefinition*, BountyPuckItemDef)
    DefineUProperty(UClass*, VendettaMarkAIComponentClass)
    DefineUStructProperty(FBountyQuestSettings, BountyQuestSettings)
    DefineUProperty(UFortItemDefinition*, ActiveBountyQuestToGrantDef)
    DefineUProperty(UFortItemDefinition*, BountyTargetQuestToGrantDef)
    DefineUProperty(UFortItemDefinition*, MasterHunterTargetQuestToGrantDef)
    DefineUProperty(UObject*, LocalPlayerKilledSound)
    DefineUProperty(UObject*, LocalPlayerKilledByMasterHunterSound)

    DefineUStructProperty(FScalableFloat, BountyBonusGained_BaseBonusValue)
    DefineUStructProperty(FScalableFloat, BountyBonusGained_TimeIntervalKeyedPerMinute)
    DefineUStructProperty(FScalableFloat, BountyBonusGained_BonusPerIntervalKeyedPerMinute)
    DefineUStructProperty(FScalableFloat, BountyBonusGained_BonusAccrualStopMinute)
    DefineUStructProperty(FScalableFloat, HunterEnterNearDistance)
    DefineUStructProperty(FScalableFloat, HunterExitNearDistance)
    DefineUStructProperty(FScalableFloat, UpdateIntervalHuntedStatus)

    DefineUProperty(FGameplayTag, HunterAIGameplayTag)
    DefineUProperty(FGameplayTag, MasterHunterGameplayTag)
    DefineUProperty(FScriptMap, HunterAIGameplayTagToStartingTokenMap)
    DefineUStructProperty(FScalableFloat, HunterAITargetDistanceScore)
    DefineUStructProperty(FScalableFloat, HunterAIExistingTargetingBountyPuckScore)
    DefineUStructProperty(FScalableFloat, HunterAITargetCreditValueScore)

    DefineUStructProperty(FScalableFloat, MasterHunterSpawnScoreThreshold)
    DefineUStructProperty(FScalableFloat, MasterHunterRespawnDelayDuration)
    DefineUStructProperty(FScalableFloat, MasterHunterRetrySpawnDelayDuration)
    DefineUProperty(UEnvQuery*, MasterHunterSpawnLocationQuery)
    DefineUStructProperty(FVendettaEQSQueryData, MasterHunterSpawnLocationQueryGridHalfSizeData)
    DefineUStructProperty(FVendettaEQSQueryData, MasterHunterSpawnDistanceFromLeadingPlayerLocationMinData)
    DefineUStructProperty(FVendettaEQSQueryData, MasterHunterSpawnDistanceFromLeadingPlayerLocationMaxData)

    DefineUStructProperty(FScalableFloat, bAllowWaxPickupSplit)
    DefineUStructProperty(FScalableFloat, MaxWaxPickupValue)
    DefineUStructProperty(FScalableFloat, WaxPickupRetrySpawnDelayDuration)
    DefineUStructProperty(FScalableFloat, bUsePerfAlternateWaxPickupSpawnLocationQuery)
    DefineUProperty(UEnvQuery*, WaxPickupSpawnLocationQuery)
    DefineUProperty(UEnvQuery*, WaxPickupSpawnLocationQueryPerfAlternate)
    DefineUStructProperty(FVendettaEQSQueryData, WaxPickupSpawnLocationQueryGridSpaceBetweenMultiplierData)
    DefineUStructProperty(FVendettaEQSQueryData, WaxPickupSpawnLocationQueryGridHalfSizeMultiplierData)
    DefineUStructProperty(FVendettaEQSQueryData, WaxPickupMaxDistFromSafeZoneIndicatorCenterMultiplierData)
    DefineUStructProperty(FVendettaEQSQueryData, WaxPickupMinDistFromAllPlayersMultiplierData)
    DefineUStructProperty(FVendettaEQSQueryData, WaxPickupMinDistFromAllOtherWaxPickupsMultiplierData)

    DefineUProperty(FGameplayTag, CantinaHunterAIGameplayTag)
    DefineUProperty(FGameplayTag, CantinaPOILocationTag)
    DefineUStructProperty(FScalableFloat, bGiveCantinaHunterAIBountyPuck)
    DefineUStructProperty(FScalableFloat, HunterAICantinaPOIRadialInnerLeashRadius)
    DefineUStructProperty(FScalableFloat, HunterAICantinaPOIRadialOuterLeashRadius)
    DefineUProperty(UObject*, HunterAICantinaBehaviorTree)

    DefineUProperty(FGameplayTag, EliminateMarkedTargetAccoladeTag)
    DefineUProperty(FGameplayTag, EliminateThreeMarkedTargetAccoladeTag)
    DefineUProperty(FGameplayTag, EliminateHunterAIAccoladeTag)
    DefineUProperty(FGameplayTag, EliminateThreeHunterAIsAccoladeTag)
    DefineUProperty(FGameplayTag, EliminateMasterHunterAccoladeTag)
    DefineUProperty(FGameplayTag, EliminateYourHunterHunterAIAccoladeTag)
    DefineUProperty(FGameplayTag, FirstStormPhaseTargetEliminationAccoladeTag)
    DefineUProperty(FGameplayTag, MaxBountyBonusTargetEliminationAccoladeTag)
    DefineUProperty(FGameplayTag, EliminateATopThreePlayerAccoladeTag)
    DefineUProperty(FGameplayTag, EliminateTopPlayerAccoladeTag)
    DefineUProperty(FGameplayTag, HunterAIAsTargetAccoladeTag)
    DefineUProperty(FGameplayTag, ClearFriendlyBountyAccoladeTag)
    DefineUProperty(FGameplayTag, LeadingPlayerAtMasterHunterSpawnAccoladeTag)
};
