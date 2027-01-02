#pragma once

#include "Athena/Mutators/FortAthenaMutator_GameModeBase.h"
#include "Athena/FortSquadStart.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Engine/NetSerialization.h"
#include "EnvironmentQuery/EnvQueryTypes.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Math/Vector.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"

class AActor;
class AController;
class ADaybreakLevelExit;
class AFortAthenaAIBotController;
class AFortAthenaVehicle;
class AFortPlayerControllerAthena;
class AFortPlayerPawn;
class AFortPlayerPawnAthena;
class AFortPlayerStateAthena;
class UFortItemDefinition;
class APlayerController;

// 16.40's order (/Script/DaybreakRuntime.EDaybreakPhase).
enum class EDaybreakPhase : uint8_t
{
    Warmup,
    MatchSetup,
    MatchInProgress,
    MatchEnd
};

// 16.40's order (/Script/DaybreakRuntime.EDaybreakGameplayActorType).
enum class EDaybreakGameplayActorType : uint8_t
{
    POIMarkerWatchTower,
    LevelExitVehicle,
    LevelExitVehiclePart,
    LevelExitVehiclePartGuardNPC,
    LevelExitVehicleGuardNPC,
    NPCTrophyBotHotspot,
    NPCTrophyBot,
    NPCQuestGiver,
    NPCPeriodicBotHotspot,
    NPCPeriodicBot
};

// A phase of the match's set-up: the spawner the EQS actor spawner mutator starts, and its queries' params.
struct FDaybreakEQSActorSpawnerData
{
    DefineUnrealStruct(FDaybreakEQSActorSpawnerData, DaybreakRuntime)
    DefineUProperty(FName, PhaseNameId)
    DefineUStructArrayProperty(FEnvNamedValue, Params)

    static bool IsAvailable() { return Member_PhaseNameId.IsAvailable() && Member_Params.IsAvailable(); }
};

struct FDaybreakLevelExitVehicleData : public FFastArraySerializerItem
{
    DefineUnrealStruct(FDaybreakLevelExitVehicleData, DaybreakRuntime)
    DefineUProperty(AActor*, LevelExitVehicle)
    // Also the vehicle's place in LevelExitVehicleDisplayNames.
    DefineUProperty(uint8_t, VehicleId)
    DefineUProperty(TArray<AActor*>, PlayerStatesInVehicle)

    static bool IsAvailable() { return Member_LevelExitVehicle.IsAvailable() && Member_VehicleId.IsAvailable() && Member_PlayerStatesInVehicle.IsAvailable(); }
};

struct FDaybreakLevelExitVehicleDataArray : public FFastArraySerializer
{
    DefineUnrealStruct(FDaybreakLevelExitVehicleDataArray, DaybreakRuntime)
    DefineUStructArrayProperty(FDaybreakLevelExitVehicleData, Entries)

    static bool IsAvailable() { return Member_Entries.IsAvailable(); }
};

// Impossible Escape (16.40, Playlist_Daybreak_PE_*): broken helicopters, their parts and the guards are put in place, each
// player wakes up alone, and who repairs a helicopter and flies it to an exit wins. The build keeps the clients' side, the
// EQS spawner and the interaction's questions; every function the server ran is empty. 21.40 has no Daybreak module, so the
// bodies are best guesses from the mode's data and the functions' names.
class AFortAthenaMutator_Daybreak : public AFortAthenaMutator_GameModeBase
{
    DefineUnrealClass(AFortAthenaMutator_Daybreak, DaybreakRuntime)
    DefineUFunction(OnRep_DaybreakPhase)
    DefineUFunction(HandleEQSActorSpawned)
    DefineUFunction(HandleEQSActorSpawningPhaseEnded)
    DefineUFunction(HandleStartUpEQSActorSpawningFinished)
    DefineUFunction(InitializePOIMarkerWatchTowers)
    DefineUFunction(RegisterLevelExitVehicle)
    DefineUFunction(HandleLevelExitVehicleDestroyed)
    DefineUFunction(HandleLevelExitVehiclePartAdded)
    DefineUFunction(HandlePawnEnteredLevelExitVehicle)
    DefineUFunction(HandlePawnExitedLevelExitVehicle)
    DefineUFunction(ActivateDistantLevelExit)
    DefineUFunction(MulticastHandleLevelExitVehiclePartAdded)
    DefineUFunction(MultiCastOnLevelExitVehicleEscaped)
    DefineUFunction(MultiCastOnLevelExitVehicleDestroyed)

public:
    DefineUProperty(UClass*, DaybreakPlayerComponentClass)
    DefineUProperty(uint8_t, DaybreakPhase)
    DefineUProperty(bool, bPreventAllParticipantOnParticipantDamage)
    DefineUStructProperty(FFortSquadStartSearchParamData, SpawnLocationsSearchParam)
    DefineUStructProperty(FScalableFloat, bAllowDBNORevivalByAnyPlayer)
    DefineUStructProperty(FScalableFloat, bShouldPlayIntro)
    DefineUProperty(bool, bAllowDBNORevivalByAnyPlayerRuntime)
    DefineUProperty(FGameplayTag, PrimaryEQSActorSpawnerMutatorTag)
    DefineUProperty(FName, FinalStartupEQSGameplayActorSpawnPhaseNameId)
    // TMap<EDaybreakGameplayActorType, FGameplayTag>.
    DefineUProperty(FScriptMap, GameplayActorTypeIdentifyingTagMap)
    DefineUStructArrayProperty(FDaybreakEQSActorSpawnerData, EQSActorSpawnerDataInOrder)
    DefineUProperty(UClass*, LevelExitVehiclePartsItemDefinitionClass)
    DefineUProperty(FGameplayTag, AccoladeTagPlayerJoinedAnAdHocSquad)
    DefineUProperty(FGameplayTag, AccoladeTagLevelExitVehiclePartInstalled)
    DefineUProperty(FGameplayTag, AccoladeTagWonGameByExitingLevel)
    DefineUProperty(AActor*, EQSActorSpawnerMutator)
    DefineUProperty(TArray<AActor*>, POIMarkerWatchTowersList)
    DefineUProperty(TArray<AActor*>, LevelExitVehiclePartsList)
    DefineUProperty(TArray<AActor*>, NPCTrophyBotHotspotList)
    DefineUProperty(TArray<AActor*>, NPCTrophyBotList)
    DefineUProperty(TArray<AActor*>, NPCQuestGiverList)
    DefineUProperty(TArray<AActor*>, NPCPeriodicBotsHotspotList)
    DefineUProperty(TArray<AActor*>, NPCPeriodicBotList)
    DefineUStructProperty(FDaybreakLevelExitVehicleDataArray, LevelExitVehicleDataList)
    DefineUProperty(TArray<ADaybreakLevelExit*>, LevelExits)

    static bool IsAvailable();
    static void HookVTables();
    // The match's, null in every other mode.
    static AFortAthenaMutator_Daybreak* GetCurrent();
    // Core's: whether it is a helicopter's part, in a match of the mode.
    static bool IsLevelExitVehiclePart(const UFortItemDefinition* Definition);

    static void HandleInitNewPlayerForAll(APlayerController* NewPlayer);
    void HandleInitNewPlayer(AController* NewPlayer);
    void OnGamePhaseChanged(uint8_t NewPhase);
    // Core's: the mode's levels are in the world (OnAllAdditionalPlaylistLevelsVisible).
    void OnPlaylistLevelsVisible();

    void InitializePOIMarkerWatchTowers();
    void HandleEQSActorSpawned(AActor* SpawnedActor, UObject* EQSActorSpawner);
    void HandleEQSActorSpawningPhaseEnded(UObject* EQSActorSpawner);
    void HandleStartUpEQSActorSpawningFinished();
    void RegisterLevelExitVehicle(AActor* Vehicle);
    void HandleLevelExitVehicleDestroyed(AActor* InVehicle);
    void HandleLevelExitVehiclePartAdded(UObject* PartReplacementComponent, AActor* PlayerStateThatAddedPart, UObject* ItemDefinitionPartAdded, UClass* ActorClassPartAdded, int32_t NumberOfPartsStillNeeded);
    void HandlePawnInLevelExitVehicleChanged(AActor* Vehicle, AFortPlayerPawn* PlayerPawn, bool bEntered);
    ADaybreakLevelExit* ActivateDistantLevelExit(const FVector& Location);
    void HandlePlayerJoinedAdHocSquad(AFortPlayerStateAthena* PlayerState, uint8_t PreviousSquadId, uint8_t NewSquadId);
    // Core's.
    bool ShouldPlayIntro() const;
    // Core's, for its forced player bots: one has just been given its team.
    void HandlePlayerBotSpawned(AFortAthenaAIBotController* Bot);
    bool PreventsParticipantDamage() const;
    // Core's name: Vehicle has reached LevelExit, and everyone in it has escaped.
    void HandleLevelExitVehicleEscaped(AActor* Vehicle, ADaybreakLevelExit* LevelExit);

    // For the spawn queries' contexts.
    TArray<AActor*> GetGameplayActors(EDaybreakGameplayActorType ActorType);
    int32_t GetSpecificIndex();
    FDaybreakLevelExitVehicleData* FindLevelExitVehicle(const AActor* Vehicle);

private:
    DECLARE_FUNCTION(execInitializePOIMarkerWatchTowers);
    DECLARE_FUNCTION(execHandleEQSActorSpawned);
    DECLARE_FUNCTION(execHandleEQSActorSpawningPhaseEnded);
    DECLARE_FUNCTION(execHandleStartUpEQSActorSpawningFinished);
    DECLARE_FUNCTION(execHandlePrepareEQS);
    DECLARE_FUNCTION(execRegisterLevelExitVehicle);
    DECLARE_FUNCTION(execHandleLevelExitVehicleDestroyed);
    DECLARE_FUNCTION(execHandleLevelExitVehiclePartAdded);
    DECLARE_FUNCTION(execHandlePawnEnteredLevelExitVehicle);
    DECLARE_FUNCTION(execHandlePawnExitedLevelExitVehicle);
    DECLARE_FUNCTION(execActivateDistantLevelExit);
    static inline UFunction* HandlePrepareEQSFunction = nullptr;

    void SetDaybreakPhase(EDaybreakPhase NewPhase);
    // Core's, all below.
    void BeginMatchSetup();
    void StartNextSpawningPhase();
    void AssignSpawnLocations();
    void TeleportPlayerToSpawnLocation(AController* Controller);
    void StartPlayerBot(AFortAthenaAIBotController* Bot);
    void KeepPeaceWith(AFortPlayerPawnAthena* BotPawn);
    void RemoveEscapedVehicle(TWeakObjectPtr<AActor> Vehicle);
    void CheckMatchEnd();
    TArray<AFortPlayerStateAthena*> GetParticipants() const;

    static void OnGamePhaseChangedHK(AFortAthenaMutator_Daybreak* This, uint8_t NewPhase);
    static uint8_t OnFinishRestartPlayerHK(AFortAthenaMutator_Daybreak* This, AController* RestartedPlayer);
    static uint8_t IsRespawningAllowedHK(AFortAthenaMutator_Daybreak* This, bool& bOutAllowed, AFortPlayerStateAthena* PlayerState);
    static uint8_t CheckWinConditionOnPlayerRemovalHK(AFortAthenaMutator_Daybreak* This, void* Player, void* KillerPlayerState, void* FinisherPawn, void* FinishingWeapon, void* Param5, uintptr_t DeathCause, uintptr_t Param7);
};
