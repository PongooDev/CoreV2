#pragma once

#include "Athena/FortSquadStart.h"
#include "Athena/Mutators/FortAthenaMutator.h"
#include "Containers/Array.h"
#include "GameFramework/OnlineReplStructs.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Internationalization/Text.h"
#include "Math/Vector.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/PrimaryAssetId.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"
#include "UObject/WeakObjectPtr.h"

class AArgonTraversePoint;
class AAthenaTraversePoint;
class AController;
class AFortAthenaMutator_GameStartCountdown;
class AFortAthenaMutator_SynchronizedTeleport;
class AFortPlayerPawnAthena;
class AFortPlayerStateAthena;
class APlayerState;
class UFortHeroType;
class UFortMontageItemDefinitionBase;

// 14.30's order.
enum class EArgonRacePhase : uint8_t
{
    None,
    TeleportingPlayers,
    PreRaceSequence,
    RaceActive,
    PostRaceSequence,
    RaceEnded
};

struct FArgonRoute
{
    DefineUnrealStruct(FArgonRoute, ArgonRuntime)
    DefineUProperty(FGameplayTagContainer, Tag)
    DefineUStructProperty(FScalableFloat, Enabled)

    static bool IsAvailable() { return Member_Tag.IsAvailable() && Member_Enabled.IsAvailable(); }
};

struct FArgonVehicleOption
{
    DefineUnrealStruct(FArgonVehicleOption, ArgonRuntime)
    DefineUProperty(FPrimaryAssetId, VehicleAssetId)
    DefineUStructProperty(FScalableFloat, Enabled)

    static bool IsAvailable() { return Member_VehicleAssetId.IsAvailable() && Member_Enabled.IsAvailable(); }
};

// Replicated: a team's finish, by the player who reached it.
struct FArgonFinishedPlayerInfo
{
    DefineUnrealStruct(FArgonFinishedPlayerInfo, ArgonRuntime)
    DefineUProperty(FString, PlayerName)
    DefineUStructProperty(FUniqueNetIdRepl, PlayerId)
    DefineUProperty(uint8_t, Team)
    DefineUProperty(float, FinishedTime)
    DefineUProperty(uint8_t, Place)
    DefineUProperty(UFortHeroType*, HeroType)
    DefineUProperty(APlayerState*, PlayerState)
    DefineBitfieldUProperty(bFinishedAsLastTeamLeft)

    static bool IsAvailable()
    {
        return Member_PlayerName.IsAvailable() && Member_PlayerId.IsAvailable() && Member_Team.IsAvailable() && Member_FinishedTime.IsAvailable() && Member_Place.IsAvailable()
            && Member_HeroType.IsAvailable() && Member_PlayerState.IsAvailable() && Member_bFinishedAsLastTeamLeft.IsAvailable();
    }
};

struct FArgonRaceStateInfo
{
    DefineUnrealStruct(FArgonRaceStateInfo, ArgonRuntime)
    DefineUProperty(EArgonRacePhase, CurrentRacePhase)
    DefineUStructArrayProperty(FArgonFinishedPlayerInfo, FinishedTeamLeaderInfos)

    static bool IsAvailable() { return Member_CurrentRacePhase.IsAvailable() && Member_FinishedTeamLeaderInfos.IsAvailable() && FArgonFinishedPlayerInfo::IsAvailable(); }
};

// 14.30: 0x10 bytes, only PlayerState reflected. The build's own readers (0x131DCF0 among them) take the float for
// the square of the way left to the finish.
struct FArgonPlayerInfo
{
    APlayerState* PlayerState;
    float DistanceSquaredToEnd;
};
static_assert(sizeof(FArgonPlayerInfo) == 0x10);

struct FArgonTeamProgressBarInfo
{
    DefineUnrealStruct(FArgonTeamProgressBarInfo, ArgonRuntime)
    DefineUProperty(uint8_t, Team)
    DefineUProperty(float, PercentProgress)
    DefineUProperty(int32_t, NumTicketsAcquired)

    static bool IsAvailable() { return Member_Team.IsAvailable() && Member_PercentProgress.IsAvailable() && Member_NumTicketsAcquired.IsAvailable(); }
};

struct FArgonTeamTicketCount
{
    DefineUnrealStruct(FArgonTeamTicketCount, ArgonRuntime)
    DefineUProperty(uint8_t, Team)
    DefineUProperty(uint8_t, NumTickets)

    static bool IsAvailable() { return Member_Team.IsAvailable() && Member_NumTickets.IsAvailable(); }
};

struct FArgonSupplyDropPointData
{
    DefineUnrealStruct(FArgonSupplyDropPointData, ArgonRuntime)
    DefineUStructProperty(FScalableFloat, MinTimeUntilSpawn)
    DefineUStructProperty(FScalableFloat, MaxTimeUntilSpawn)
    DefineUStructProperty(FScalableFloat, MaxRepopulationTime)

    static bool IsAvailable() { return Member_MinTimeUntilSpawn.IsAvailable() && Member_MaxTimeUntilSpawn.IsAvailable() && Member_MaxRepopulationTime.IsAvailable(); }
    // Unreflected, behind the last of the settings: the number of points spawned so far, then the time the next is due.
    static ptrdiff_t NextDropPointTimeOffset() { return Member_MaxRepopulationTime.GetOffsetChecked() + FScalableFloat::StaticStruct()->GetStructureSize() + static_cast<ptrdiff_t>(sizeof(int32_t)); }
};

// 14.30's Rally Royale (Playlist_Argon_HighTower_*): squads race by car from one side of the island to the finish on the
// other, and may cross it once they carry NumTicketsNeededToCompleteRace tickets from the supply drops. 21.40 doesn't have
// it, so its names come from 14.30's reflection and log strings.
//
// What the build keeps: the clients' halves, the tickets' count (0x1320DC0), the supply drops along the way (0x131E9E0), the
// place and time of a respawn (0x131E040, 0x13205B0), a player's component (0x13223B0), and of the finish the refusals
// (OnEndTraversePointTouched 0x1322660: finished before, too few tickets). What it doesn't, and Core restores: the choice of
// the route, the cars, the way from the warmup to the start, the countdown, the race's order, the finish and the end.
class AFortAthenaMutator_Argon : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_Argon, ArgonRuntime)
    DefineUFunction(HandleGameStartCountdownEnd)
    DefineUFunction(HandleGroupTeleportComplete)
    DefineUFunction(OnRep_CurrentRaceState)
    DefineUFunction(OnRep_EndTraversePoint)

public:
    DefineUStructArrayProperty(FArgonRoute, Routes)
    DefineUStructProperty(FFortSquadStartSearchParamData, StartPOISquadStartSearchParam)
    DefineUProperty(FText, TeleportingPlayersText)
    DefineUStructProperty(FScalableFloat, PreCountdownTextDuration)
    DefineUStructArrayProperty(FArgonVehicleOption, VehicleOptionsList)
    DefineUStructProperty(FScalableFloat, MinInitialVehicleFuelPercent)
    DefineUStructProperty(FScalableFloat, MaxInitialVehicleFuelPercent)
    DefineUStructProperty(FScalableFloat, EndRaceAfterNumFinishers)
    DefineUStructProperty(FScalableFloat, NumTicketsNeededToCompleteRace)
    DefineUStructProperty(FArgonSupplyDropPointData, SupplyDropPointData)
    // The middle of the squads' starts. The race's direction, unreflected, is the two floats after it.
    DefineUProperty(FVector, StartingPoint)
    DefineUProperty(UFortMontageItemDefinitionBase*, StartingLineEmote)
    DefineUStructProperty(FScalableFloat, MaxStartingLineEmoteDelay)
    DefineUStructProperty(FScalableFloat, bPlayStartingLineEmoteBeforeCountdown)
    DefineUProperty(UFortMontageItemDefinitionBase*, FinishedRaceEmote)
    DefineUStructProperty(FScalableFloat, FinishedRaceEmoteTime)
    DefineUStructProperty(FArgonRaceStateInfo, CurrentRaceState)
    DefineUProperty(TArray<AFortSquadStart*>, SquadStarts)
    // Those who still race, the first of them first.
    DefineUProperty(TArray<FArgonPlayerInfo>, RacingPlayersByPlace)
    DefineUStructArrayProperty(FArgonTeamProgressBarInfo, LeaderProgressInfos)
    DefineUStructArrayProperty(FArgonTeamTicketCount, TeamTicketCounts)
    DefineUProperty(AArgonTraversePoint*, EndTraversePoint)
    DefineUProperty(AFortAthenaMutator_SynchronizedTeleport*, TeleportMutator)
    DefineUProperty(AFortAthenaMutator_GameStartCountdown*, GameStartCountdownMutator)
    DefineUProperty(float, RaceStartTime)
    DefineUProperty(TArray<TWeakObjectPtr<AFortPlayerPawnAthena>>, FinishedPlayerPawns)
    DefineUProperty(FMulticastScriptDelegate, OnArgonRacePhaseChanged)

    static bool IsAvailable();

    void OnAllAdditionalPlaylistLevelsVisible();
    void OnGamePhaseChanged(uint8_t NewPhase);
    void HandleGroupTeleportComplete();
    void HandleGameStartCountdownEnd();
    // The accepted half of the build's body, which has only the refusals left.
    void OnEndTraversePointTouched(AAthenaTraversePoint* PointActor, AFortPlayerStateAthena* TouchingPlayer);
    // 21.40's name for the mutators' virtual, which the class doesn't have in the build: the last of a squad to die.
    void AFortGameModeAthena_OnPawnDeathBeforeRespawning(AFortPlayerPawnAthena* Pawn);

    // Swaps the stripped virtuals and gives the stripped UFunctions their own natives. Nothing on a build without the mode.
    static void HookVTables();

private:
    DECLARE_FUNCTION(execHandleGameStartCountdownEnd);
    DECLARE_FUNCTION(execHandleGroupTeleportComplete);
    static void BeginPlayHK(AFortAthenaMutator_Argon* This);
    static void OnGamePhaseChangedHK(AFortAthenaMutator_Argon* This, uint8_t NewPhase);
    static uint8_t OnPawnDeathBeforeRespawningHK(AFortAthenaMutator_Argon* This, AFortPlayerPawnAthena* Pawn);
    static uint8_t ShouldEndGameHK(AFortAthenaMutator_Argon* This, void* WinningPlayer, void* FinisherPawn, uint32_t Param3, void* FinishingWeapon, void* Param5, uint8_t DeathCause);

    // Core's names for the steps of the flow.
    void SelectRoute();
    void SpawnVehicles();
    void BeginTeleportingPlayers();
    void BeginCountdown();
    void PlayStartingLineEmotes();
    void PlayStartingLineEmote(TWeakObjectPtr<AController> Player);
    void SetRacePhase(EArgonRacePhase NewPhase);
    void OnRaceStateChanged();
    void UpdateRacingPlayersByPlace();
    void FinishTeam(AFortPlayerStateAthena* PlayerState, bool bAsLastTeamLeft);
    void CheckForEndOfRace();
    void BeginPostRaceSequence();
    void EndRace();
    bool HasTeamFinished(uint8_t Team) const;
    int32_t GetNumTickets(uint8_t Team) const;
    FVector GetPlayerLocationForPlacement(AFortPlayerStateAthena* PlayerState) const;
};
