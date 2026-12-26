#pragma once

#include "ArsenicCorePlayerComponent.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/Mutators/FortAthenaMutator_GameModeBase.h"
#include "Containers/Array.h"
#include "FortGameModeZone.h"
#include "GameplayEffect.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/Stack.h"

class AController;
class AFortAthenaMutator_ConsumePickups;
class AFortAthenaVehicle;
class AFortPlayerPawnAthena;
class AFortPlayerStateAthena;
class APlayerController;
class UFortWeaponItemDefinition;
struct FVector;

struct FArsenicCoreHumanPawnData
{
    DefineUnrealStruct(FArsenicCoreHumanPawnData, ArsenicCoreRuntime)
    DefineUProperty(AActor*, Pawn)
    DefineUProperty(AFortPlayerStateAthena*, PlayerState)

    static bool IsAvailable() { return Member_Pawn.IsAvailable() && Member_PlayerState.IsAvailable(); }
};

// Midas' Revenge (14.40, Playlist_ArsenicCore_*): who dies comes back as a Shadow of one team, which hunts the living and
// wins when none is left. The build keeps the questions the game mode asks (whether, when and where a player comes back,
// the squads' places, the winner) and the clients' side; it has lost every write they read: the players' statuses, their
// teams, the lists of the living and the Shadows, the squads that take part and the Shadows' items.
class AFortAthenaMutator_ArsenicCore : public AFortAthenaMutator_GameModeBase
{
    DefineUnrealClass(AFortAthenaMutator_ArsenicCore, ArsenicCoreRuntime)
    DefineUFunction(GetGhostTeam)
    DefineUFunction(GetEliminatedPlayersTeamId)
    DefineUFunction(IsGhostThatPermaDiedTeam)
    DefineUFunction(GetPopulationAndGhostHumanRatioInRadius)
    DefineUFunction(CreateGhostBotStimuliFromScream)

public:
    DefineUProperty(UClass*, ArsenicCorePlayerComponentClass)
    DefineUProperty(AFortAthenaMutator_ConsumePickups*, ConsumePickupsMutator)
    DefineUStructArrayProperty(FItemAndCount, GhostItemList)
    // The claws' weapon, which the claws' gadget in GhostItemList equips. Nothing in the build reads it.
    DefineUProperty(UFortWeaponItemDefinition*, GhostWeaponItemDefinition)
    DefineUProperty(UObject*, GhostContrails)
    // What a vehicle has while a Shadow drives it: GameplayCue.ArsenicCore.VehiclePossession, the purple glow and headlights
    // (GCN_VehiclePossession, on the Valet cars' material only), and GE_ArsenicCore_VehiclePossession, a tag.
    DefineUProperty(FGameplayTag, PossessionGameplayCueTagForVehicle)
    DefineUProperty(TArray<UClass*>, PossessionGameplayEffectsForVehicle)
    // Replicated, all.
    DefineUProperty(TArray<AFortPlayerStateAthena*>, GhostPlayerStates)
    DefineUStructArrayProperty(FArsenicCoreHumanPawnData, HumanPlayerPawnDataList)
    DefineUStructProperty(FScalableFloat, bEnablePopulationTracker)
    DefineUStructProperty(FScalableFloat, bBotsUseOwnScreamData)
    DefineUStructProperty(FScalableFloat, bBotsUsePlayerScreamData)
    DefineUStructProperty(FScalableFloat, bBotsUseOtherBotsScreamData)
    DefineUStructProperty(FScalableFloat, BotScreamDataShareRadius)
    DefineUStructProperty(FScalableFloat, MaxBotScreamStimDistance)
    DefineUStructProperty(FScalableFloat, BotChanceToIgnoreScreamStimFromPlayerScream)
    DefineUStructProperty(FScalableFloat, BotChanceToIgnoreScreamStimFromOtherBotScream)
    DefineUStructProperty(FScalableFloat, BotChanceToIgnoreScreamStimFromOwnScream)
    DefineUStructProperty(FScalableFloat, MaxNearbyGhostHumanRatioForBotScreamStim)
    DefineUStructProperty(FScalableFloat, MaxNearbyPopulationForBotScreamStim)
    DefineUStructProperty(FScalableFloat, BotScreamStimNearbyRadius)
    // Not made: GetPopulationAndGhostHumanRatioInRadius counts for itself. The member after the unreflected squads.
    DefineUProperty(AActor*, PopulationTracker)

    static bool IsAvailable();

    void HandleInitNewPlayer(AController* NewPlayer);
    static void HandleInitNewPlayerForAll(APlayerController* NewPlayer);
    void OnGamePhaseChanged(uint8_t NewPhase);
    void AFortGameModeAthena_OnPawnDeathBeforeRespawning(AFortPlayerPawnAthena* DeadPawn);
    void AFortGameModeAthena_OnPawnDeathNoRespawning(AFortPlayerPawnAthena* DeadPawn);
    void FortGameModeAthena_OnFinishRestartPlayer(AController* RestartedPlayer);
    // Core's: the bot's spawner has given it its items again (AFortAthenaAIBotController::InitializeInventory).
    static void OnBotInventoryInitialized(AController* Bot);
    // Who plays within Radius of CenterLocation, and how many Shadows there are for each of the living.
    void GetPopulationAndGhostHumanRatioInRadius(const FVector& CenterLocation, float Radius, float& OutPopulation, float& OutGhostHumanRatio) const;
    // The Shadow bots around ScreamerPawn learn where the RevealedHumans are.
    void CreateGhostBotStimuliFromScream(AFortPlayerPawnAthena* ScreamerPawn, const TArray<AFortPlayerPawnAthena*>& RevealedHumans);
    void AFortGameModeAthena_OnLogout(AController* ExitingController);

    static void HookVTables();

private:
    DECLARE_FUNCTION(execGetPopulationAndGhostHumanRatioInRadius);
    DECLARE_FUNCTION(execCreateGhostBotStimuliFromScream);
    DECLARE_FUNCTION(execHandlePawnEnteredVehicleSeat);
    DECLARE_FUNCTION(execHandlePawnExitedVehicleSeat);
    static inline UFunction* HandlePawnEnteredVehicleSeatFunction = nullptr;
    static inline UFunction* HandlePawnExitedVehicleSeatFunction = nullptr;
    static void HookVehiclePossession();
    // Core's names, all four.
    void BindVehicles();
    void BindVehicle(AFortAthenaVehicle* Vehicle);
    void UpdateVehiclePossession(AFortAthenaVehicle* Vehicle, const AActor* LeavingPawn);
    void SetVehiclePossessed(AFortAthenaVehicle* Vehicle, bool bPossessed);
    static bool HasBotScreamData();

    uint8_t GetGhostLostTeam();
    bool IsPlayingTeam(uint8_t Team);
    // The player's squad takes part, and the player and its squad know each other's statuses.
    void AddToParticipatingSquads(AFortPlayerStateAthena* PlayerState);
    // Out for good: with the Shadows that lost, whose team no longer counts.
    void EliminatePlayer(AController* Controller);
    void CheckWinConditionOnPlayerLeft();
    void ChangePlayerTeam(AController* Controller, uint8_t NewTeam);
    void SetPlayerStatus(UArsenicCorePlayerComponent* Component, EArsenicCorePlayerStatus NewStatus);
    void SetHumanPawn(AFortPlayerStateAthena* PlayerState, AFortPlayerPawnAthena* Pawn);
    void SetUpGhost(AController* Controller);
    // Called before the build's win check, which places the eliminated of the winning squad with the winners' team.
    void SetEliminatedWinners();
    TArray<uint8_t>& GetParticipatingSquads();

    static void OnGamePhaseChangedHK(AFortAthenaMutator_ArsenicCore* This, uint8_t NewPhase);
    static uint8_t OnPawnDeathBeforeRespawningHK(AFortAthenaMutator_ArsenicCore* This, AFortPlayerPawnAthena* DeadPawn);
    static uint8_t OnPawnDeathNoRespawningHK(AFortAthenaMutator_ArsenicCore* This, AFortPlayerPawnAthena* DeadPawn);
    static uint8_t OnFinishRestartPlayerHK(AFortAthenaMutator_ArsenicCore* This, AController* RestartedPlayer);
    static void OnLogoutHK(AFortAthenaMutator_ArsenicCore* This, AController* ExitingController);
    static uint8_t CheckWinConditionOnPlayerRemovalHK(AFortAthenaMutator_ArsenicCore* This, void* Player, void* KillerPlayerState, void* FinisherPawn, void* FinishingWeapon, void* Param5, uintptr_t DeathCause, uintptr_t Param7);
};
