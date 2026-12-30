#include "pch.h"
#include "FortAthenaMutator_Nitrogen.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Algo/Sort.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/FortAthenaVehicle.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Athena/Mutators/FortAthenaMutator_GameStartCountdown.h"
#include "Athena/Mutators/FortAthenaMutator_ItemPromotion.h"
#include "Athena/Mutators/FortAthenaMutator_SynchronizedTeleport.h"
#include "Creative/CreativeQuickbarComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortSpecialActorReplicationInfo.h"
#include "FortTeamInfo.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Hooks.h"
#include "Items/FortItemDefinition.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Logging/LogMacros.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "NitrogenPickup.h"
#include "NitrogenPlayerComponent.h"
#include "NitrogenTraversePoint.h"
#include "NitrogenVehicleComponent.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogNitrogen, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogNitrogen)

static void (*NitrogenBeginPlay)(AFortAthenaMutator_Nitrogen* This) = nullptr;
static void (*NitrogenOnGamePhaseChanged)(AFortAthenaMutator_Nitrogen* This, uint8_t NewPhase) = nullptr;
static uint8_t (*NitrogenCalculateRespawnData)(AFortAthenaMutator_Nitrogen* This, FVector* OutLocation, FRotator* OutRotation, float* OutCameraDistance, AFortPlayerStateAthena* PlayerState, void* Param) = nullptr;
static uint8_t (*NitrogenHandleRespawnPlayerAfterDeath)(AFortAthenaMutator_Nitrogen* This, void* GameMode, AFortPlayerControllerAthena* PlayerController) = nullptr;
static uint8_t (*NitrogenOnPawnDeathBeforeRespawning)(AFortAthenaMutator_Nitrogen* This, AFortPlayerPawnAthena* Pawn) = nullptr;
static uint8_t (*NitrogenOnClientPawnLoaded)(AFortAthenaMutator_Nitrogen* This, AController* Controller) = nullptr;
static ptrdiff_t NitrogenRespawnInfoOffset = -1;

// A squad is its team and squad id: SquadId alone is the id within the team where a build numbers them so.
struct FNitrogenSquad
{
    uint8_t Team = 0;
    uint8_t SquadId = 0;
    int32_t NumPlayers = 0;
    AFortSquadStart* Start = nullptr;
    // The taxi its players begin the match in.
    TWeakObjectPtr<AFortAthenaVehicle> Vehicle;
};

// What the mutator reflects no member for: the locations the match plays in, the squads' starts and who has had a taxi.
struct FNitrogenMatchState
{
    FWeakObjectPtr Mutator;
    int32_t POICombinationIndex = -1;
    FGameplayTagContainer Locations;
    TArray<FNitrogenSquad> Squads;
    TArray<FWeakObjectPtr> PlayersSetUp;
    TArray<TWeakObjectPtr<ANitrogenTraversePoint>> PickUpPoints;
    uint32_t LastTeamUpdateId = 0;
    // On the special actor list, by their unique ids.
    TArray<FName> SpecialActors;
    TArray<TWeakObjectPtr<AFortPlayerPawnAthena>> TopTeamPawns;
};
static FNitrogenMatchState NitrogenMatchState;

static FNitrogenMatchState& MatchStateOf(const AFortAthenaMutator_Nitrogen* Mutator)
{
    if (NitrogenMatchState.Mutator.Get() != reinterpret_cast<const UObject*>(Mutator))
    {
        NitrogenMatchState = FNitrogenMatchState();
        NitrogenMatchState.Mutator = reinterpret_cast<const UObject*>(Mutator);
    }
    return NitrogenMatchState;
}

static AFortGameStateAthena* GameStateOf(const AFortAthenaMutator_Nitrogen* Mutator)
{
    return Mutator->GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(Mutator->GetWorld()->GetGameState())) : nullptr;
}

// Null for who takes no part in the match: the passengers have player states in the game state's PlayerArray too.
static AController* ControllerOf(AFortPlayerStateAthena* PlayerState)
{
    AController* const Controller = PlayerState ? Cast<AController>(reinterpret_cast<UObject*>(reinterpret_cast<AActor*>(PlayerState)->GetOwner())) : nullptr;
    return UFortServerBotManagerAthena::IsNonParticipant(reinterpret_cast<const UObject*>(Controller)) ? nullptr : Controller;
}

// The player's squad in the match, made with the next squad start when it is new (null without starts).
static FNitrogenSquad* SquadOf(AFortAthenaMutator_Nitrogen* Mutator, AFortPlayerStateAthena* PlayerState, bool* bOutNew = nullptr)
{
    const TArray<AFortSquadStart*>& Starts = Mutator->NitrogenSquadStarts;
    if (!PlayerState || Starts.Num() == 0)
    {
        return nullptr;
    }
    const uint8_t Team = static_cast<uint8_t>(PlayerState->TeamIndex);
    const uint8_t SquadId = AFortPlayerStateAthena::HasSquadId() ? static_cast<uint8_t>(PlayerState->SquadId) : 0;
    TArray<FNitrogenSquad>& Squads = MatchStateOf(Mutator).Squads;
    int32_t Index = Squads.IndexOfByPredicate([Team, SquadId](const FNitrogenSquad& Squad) { return Squad.Team == Team && Squad.SquadId == SquadId; });
    if (bOutNew)
    {
        *bOutNew = Index < 0;
    }
    if (Index < 0)
    {
        Index = Squads.Num();
        FNitrogenSquad Squad;
        Squad.Team = Team;
        Squad.SquadId = SquadId;
        Squad.Start = Starts[Index % Starts.Num()];
        // More squads than starts: the later ones take the places the first squads' members leave free.
        Squad.NumPlayers = Index / Starts.Num();
        Squads.Add(Squad);
    }
    return &Squads[Index];
}

static AFortPlayerPawnAthena* LivingPawnOf(AController* Controller)
{
    AFortPlayerPawnAthena* const Pawn = Controller ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
    return Pawn && !Pawn->IsDead() ? Pawn : nullptr;
}

// The playlist's one mutator of a class: Epic's writes of TeleportMutator and GameStartCountdownMutator are stripped.
template <typename MutatorType>
static MutatorType* FindMutator(const AFortAthenaMutator_Nitrogen* Mutator)
{
    const TArray<AActor*> Mutators = MutatorType::IsAvailable() ? UGameplayStatics::GetAllActorsOfClass(Mutator, MutatorType::StaticClass()) : TArray<AActor*>();
    return Mutators.Num() > 0 ? static_cast<MutatorType*>(reinterpret_cast<UObject*>(Mutators[0])) : nullptr;
}

bool AFortAthenaMutator_Nitrogen::IsAvailable()
{
    static const bool bAvailable = []
    {
        return StaticClass() && FindStaticFunction_HandleGameStartCountdownEnd() && FindStaticFunction_HandleGroupTeleportComplete() && FindStaticFunction_HandlePlayerTeleportComplete()
            && FindStaticFunction_OnRep_NitrogenGamePhase() && Member_NitrogenGamePhase.IsAvailable() && Member_NitrogenPOICombinationList.IsAvailable()
            && Member_NitrogenSquadStarts.IsAvailable() && Member_SquadStartSearchParam.IsAvailable() && Member_RespawnPointSearchParam.IsAvailable()
            && Member_RespawnPointCooldownDuration.IsAvailable() && Member_MinTeleportHeightAboveGround.IsAvailable() && Member_TeleportingPlayersText.IsAvailable()
            && Member_NitrogenPlayerComponentClass.IsAvailable() && Member_TeleportMutator.IsAvailable() && Member_GameStartCountdownMutator.IsAvailable()
            && FNitrogenPOICombinationMap::IsAvailable() && FFortSquadStartSearchParamData::IsAvailable() && AFortSquadStart::IsAvailable()
            && AFortAthenaMutator_SynchronizedTeleport::IsAvailable();
    }();
    return bAvailable;
}

bool AFortAthenaMutator_Nitrogen::HasVehicles()
{
    static const bool bAvailable = IsAvailable() && FNitrogenVehicle::IsAvailable() && FindStaticFunction_OnNitrogenVehicleDestroyed() && FindStaticFunction_OnNitrogenVehicleDriverChanged()
        && FindStaticFunction_OnNitrogenVehiclePlayerExit() && Member_NitrogenVehicleAssetId.IsAvailable() && Member_NitrogenVehicleClass.IsAvailable()
        && Member_NitrogenVehiclesList.IsAvailable() && Member_VehicleSpawnZOffset.IsAvailable() && Member_NumOfExtraVehiclesToMaintain.IsAvailable()
        && Member_VehicleOverlapCheckBoxExtent.IsAvailable() && Member_MatchStartVehicleCleanupTags.IsAvailable() && AFortAthenaVehicle::HasSeatDelegates();
    return bAvailable && AFortAthenaVehicle::HasForceSeatSinglePawn();
}

bool AFortAthenaMutator_Nitrogen::HasFares()
{
    static const bool bAvailable = HasVehicles() && ANitrogenFare::IsAvailable() && FNitrogenFareDistanceValue::IsAvailable() && FNitrogenTeamData::IsAvailable() && Member_NitrogenFareClass.IsAvailable()
        && Member_bAllowSharedDropOffs.IsAvailable() && Member_MinimumDistanceBetweenPickupPoints.IsAvailable() && Member_PassengerDespawnDelay.IsAvailable()
        && Member_SortedTeamDataByScore.IsAvailable() && Member_UnassignedDistanceBasedDropoffPointsArray.IsAvailable() && Member_CurrentFares.IsAvailable();
    // The score's offset comes with the TDM mutator's override.
    return bAvailable && (Natives::AFortTeamInfoAthena_CurrentTeamScore > 0 || (AFortAthenaMutator_TDM::HasOnPostEarnedKill() && Natives::AFortTeamInfoAthena_CurrentTeamScore > 0));
}

bool AFortAthenaMutator_Nitrogen::HasPickups()
{
    static const bool bAvailable = HasFares() && ANitrogenPickup::IsAvailable() && FNitrogenPickupItemToDropOnDeath::IsAvailable() && FNitrogenPickupCashbagData::IsAvailable()
        && Member_PickupItemsToDropOnDeath.IsAvailable() && Member_PickupCashbagSearchParam.IsAvailable() && Member_CashbagSelectedPercentage.IsAvailable() && Member_CashbagDataMap.IsAvailable();
    return bAvailable;
}

bool AFortAthenaMutator_Nitrogen::HasSpecialActors()
{
    static const bool bAvailable = Member_PlayerSpecialActorTag.IsAvailable() && Member_PassengerSpecialActorTag.IsAvailable() && Member_VehicleSpecialActorTag.IsAvailable()
        && Member_PlayerSpecialActorRepInterval.IsAvailable() && Member_NumOfTopTeamsToShowOnMap.IsAvailable();
    return bAvailable && AFortSpecialActorReplicationInfo::ResolveNatives();
}

void AFortAthenaMutator_Nitrogen::SetSpecialActor(AActor* Actor, const FGameplayTag& CategoryTag, bool bRegister, APlayerState* PlayerState, float RepInterval)
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = Actor && CategoryTag.IsValid() && HasSpecialActors() ? GameStateOf(this) : nullptr;
    AFortSpecialActorReplicationInfo* const SpecialActorData = GameState ? static_cast<AFortSpecialActorReplicationInfo*>(GameState->SpecialActorData) : nullptr;
    if (!SpecialActorData)
    {
        return;
    }
    // The registrations are stripped in every build with the mode, so where they are made is Core's best guess. The list's
    // own update drops an actor that is destroyed (15.10 0x27CF930).
    const FName UniqueID(*FString::Printf(TEXT("%s_%s"), *CategoryTag.TagName.ToString(), *Actor->GetName()));
    TArray<FName>& SpecialActors = MatchStateOf(this).SpecialActors;
    if (SpecialActors.Contains(UniqueID) == bRegister)
    {
        return;
    }
    if (!bRegister)
    {
        SpecialActorData->RemoveActorFromReplicationList(UniqueID);
        SpecialActors.RemoveSingle(UniqueID);
        UE_LOG(LogNitrogen, Log, TEXT("Joy Ride: %s is off the map"), *UniqueID.ToString());
        return;
    }
    FSpecialActorInitData InitData;
    InitData.SpecialActorRef = Actor;
    InitData.UniqueID = UniqueID;
    InitData.CategoryTag = CategoryTag;
    InitData.PlayerState = PlayerState;
    InitData.RepInterval = RepInterval > 0.0f ? RepInterval : InitData.RepInterval;
    // The mutator draws the icon, so the list's own has no size (21.40's
    // AFortAthenaMutator_MarkerUtilities::RegisterRankedTeamsSpecialActors).
    InitData.MinimapScale = FVector2D(0.0f, 0.0f);
    InitData.bDrawCompassIcon = false;
    if (SpecialActorData->AddActorToReplicationList(InitData) != INDEX_NONE)
    {
        SpecialActors.Add(UniqueID);
        UE_LOG(LogNitrogen, Log, TEXT("Joy Ride: %s is on the map"), *UniqueID.ToString());
    }
#endif
}

void AFortAthenaMutator_Nitrogen::SetPassengerOnMap(APawn* Passenger, bool bOnMap)
{
    if (HasSpecialActors())
    {
        SetSpecialActor(Passenger, PassengerSpecialActorTag, bOnMap);
    }
}

void AFortAthenaMutator_Nitrogen::UpdateTopTeamsOnMap(const AFortPlayerPawnAthena* DyingPawn)
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = HasFares() && HasSpecialActors() ? GameStateOf(this) : nullptr;
    if (!GameState)
    {
        return;
    }
    const FGameplayTag Tag = PlayerSpecialActorTag;
    const float RepInterval = PlayerSpecialActorRepInterval.GetValueAtLevel(0.0f);
    TStructArray<FNitrogenTeamData>& Teams = SortedTeamDataByScore;
    const int32_t NumTeams = FMath::Min(static_cast<int32_t>(NumOfTopTeamsToShowOnMap.GetValueAtLevel(0.0f)), Teams.Num());
    TArray<TWeakObjectPtr<AFortPlayerPawnAthena>> Shown;
    for (APlayerState* const State : static_cast<TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* const PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(State));
        AFortPlayerPawnAthena* const Pawn = LivingPawnOf(ControllerOf(PlayerState));
        bool bTopTeam = false;
        for (int32_t Index = 0; Index < NumTeams && Pawn && Pawn != DyingPawn; ++Index)
        {
            bTopTeam |= Teams[Index].TeamId == static_cast<uint8_t>(PlayerState->TeamIndex) && Teams[Index].TeamScore > 0;
        }
        if (bTopTeam)
        {
            Shown.Add(TWeakObjectPtr<AFortPlayerPawnAthena>(Pawn));
        }
    }
    TArray<TWeakObjectPtr<AFortPlayerPawnAthena>>& TopTeamPawns = MatchStateOf(this).TopTeamPawns;
    for (const TWeakObjectPtr<AFortPlayerPawnAthena>& Old : TopTeamPawns)
    {
        AFortPlayerPawnAthena* const Pawn = Old.Get();
        if (Pawn && !Shown.ContainsByPredicate([Pawn](const TWeakObjectPtr<AFortPlayerPawnAthena>& Other) { return Other.Get() == Pawn; }))
        {
            SetSpecialActor(reinterpret_cast<AActor*>(Pawn), Tag, false);
        }
    }
    for (const TWeakObjectPtr<AFortPlayerPawnAthena>& New : Shown)
    {
        AFortPlayerPawnAthena* const Pawn = New.Get();
        SetSpecialActor(reinterpret_cast<AActor*>(Pawn), Tag, true, static_cast<APawn*>(Pawn)->PlayerState, RepInterval);
    }
    TopTeamPawns = Shown;
#endif
}

TArray<FNitrogenRespawnData>* AFortAthenaMutator_Nitrogen::GetNitrogenRespawnInfo() const
{
    return NitrogenRespawnInfoOffset > 0 ? reinterpret_cast<TArray<FNitrogenRespawnData>*>(reinterpret_cast<uintptr_t>(this) + NitrogenRespawnInfoOffset) : nullptr;
}

void AFortAthenaMutator_Nitrogen::OnAllAdditionalPlaylistLevelsVisible()
{
#if WITH_SERVER_CODE
    if (NitrogenGamePhase == ENitrogenGamePhase::None && static_cast<TArray<AFortSquadStart*>&>(NitrogenSquadStarts).Num() == 0)
    {
        SelectPOICombination();
        LoadNitrogenVehicleClass();
    }
#endif
}

void AFortAthenaMutator_Nitrogen::SelectPOICombination()
{
#if WITH_SERVER_CODE
    FNitrogenMatchState& State = MatchStateOf(this);
    TStructArray<FNitrogenPOICombinationMap>& Combinations = NitrogenPOICombinationList;
    TArray<int32_t> Enabled;
    FGameplayTagContainer AllLocations;
    for (int32_t Index = 0; Index < Combinations.Num(); ++Index)
    {
        if (Combinations[Index].bEnabled.GetValueAtLevel(0.0f) > 0.0f)
        {
            Enabled.Add(Index);
        }
        for (auto& Pair : Combinations[Index].GetPOICombinationMap())
        {
            AllLocations.GameplayTags.Add(Pair.Key);
        }
    }
    State.Locations = FGameplayTagContainer();
    State.POICombinationIndex = Enabled.Num() > 0 ? Enabled[FMath::RandHelper(Enabled.Num())] : -1;
    if (State.POICombinationIndex >= 0)
    {
        for (auto& Pair : Combinations[State.POICombinationIndex].GetPOICombinationMap())
        {
            State.Locations.GameplayTags.Add(Pair.Key);
        }
    }

    // Best guess at what ties a start to the match: its location tag. Four of the five combinations have exactly 16 starts
    // by it, the squads of a full Solo match.
    const TArray<AFortSquadStart*> Found = SquadStartSearchParam.FindSquadStarts(this);
    TArray<AFortSquadStart*> Starts;
    TArray<AFortSquadStart*> Others;
    FVector Sum(0.0f, 0.0f, 0.0f);
    for (AFortSquadStart* const Start : Found)
    {
        const FGameplayTagContainer& Tags = Start->GameplayTags;
        if (State.Locations.GameplayTags.Num() == 0 || Tags.HasAny(State.Locations))
        {
            Starts.Add(Start);
            Sum = Sum + reinterpret_cast<AActor*>(Start)->GetTransform().GetLocation();
        }
        else if (!Tags.HasAny(AllLocations))
        {
            Others.Add(Start);
        }
    }
    // Misty Meadows' has 12: its Athena.Location.UnNamedPOI.BoatRace is on no start of the level. The nearest starts of a
    // location no combination names fill it up, and their locations count as the match's.
    AFortGameStateAthena* const GameState = GameStateOf(this);
    const UFortPlaylistAthena* const Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    const int32_t NumSquads = Playlist && UFortPlaylistAthena::HasTeamSizes() ? static_cast<int32_t>(Playlist->MaxTeamCount) : 0;
    const FGameplayTagContainer& Filter = SquadStartSearchParam.FilterTags;
    const float Scale = 1.0f / static_cast<float>(FMath::Max(Starts.Num(), 1));
    const FVector Center(Sum.X * Scale, Sum.Y * Scale, Sum.Z * Scale);
    while (Starts.Num() > 0 && Starts.Num() < NumSquads && Others.Num() > 0)
    {
        int32_t Nearest = 0;
        float NearestDistance = -1.0f;
        for (int32_t Index = 0; Index < Others.Num(); ++Index)
        {
            const float Distance = (reinterpret_cast<AActor*>(Others[Index])->GetTransform().GetLocation() - Center).Size();
            if (NearestDistance < 0.0f || Distance < NearestDistance)
            {
                Nearest = Index;
                NearestDistance = Distance;
            }
        }
        for (const FGameplayTag& Tag : static_cast<const FGameplayTagContainer&>(Others[Nearest]->GameplayTags).GameplayTags)
        {
            if (!Filter.HasTag(Tag) && !State.Locations.GameplayTags.Contains(Tag))
            {
                State.Locations.GameplayTags.Add(Tag);
            }
        }
        Starts.Add(Others[Nearest]);
        Others.RemoveAt(Nearest);
    }
    NitrogenSquadStarts = Starts;

    int32_t NumRespawns = 0;
    if (TArray<FNitrogenRespawnData>* const RespawnInfo = GetNitrogenRespawnInfo())
    {
        RespawnInfo->Empty();
        for (AFortSquadStart* const Start : RespawnPointSearchParam.FindSquadStarts(this))
        {
            if (State.Locations.GameplayTags.Num() == 0 || static_cast<const FGameplayTagContainer&>(Start->GameplayTags).HasAny(State.Locations))
            {
                RespawnInfo->Add(FNitrogenRespawnData{ Start, FTimerHandle() });
            }
        }
        NumRespawns = RespawnInfo->Num();
    }
    FString Names;
    for (const FGameplayTag& Tag : State.Locations.GameplayTags)
    {
        Names += Names.Len() > 0 ? TEXT(", ") : TEXT("");
        Names += Tag.TagName.ToString();
    }
    UE_LOG(LogNitrogen, Log, TEXT("Joy Ride: locations %d of %d (%s): %d of %d squad starts, %d respawn places"), State.POICombinationIndex, Combinations.Num(), *Names, Starts.Num(), Found.Num(), NumRespawns);
#endif
}

void AFortAthenaMutator_Nitrogen::OnGamePhaseChanged(uint8_t NewPhase)
{
#if WITH_SERVER_CODE
    // Core's choice of moment: the playlists skip the aircraft (bSkipAircraft, StartsWithNoAirCraft), so the warmup ends in
    // the safe zones phase.
    const uint8_t EndGame = static_cast<uint8_t>(EAthenaGamePhase::GetEndGame());
    if (Role != ROLE_Authority || !GetWorld())
    {
        return;
    }
    if (NewPhase >= EndGame)
    {
        // A match can end before its countdown does: those held at their starts are let go then too.
        const bool bHeldAtStarts = NitrogenGamePhase == ENitrogenGamePhase::TeleportingPlayers;
        if (bHeldAtStarts || NitrogenGamePhase == ENitrogenGamePhase::Active)
        {
            SetNitrogenGamePhase(ENitrogenGamePhase::Finish);
        }
        AFortAthenaMutator_SynchronizedTeleport* const Teleport = TeleportMutator;
        if (bHeldAtStarts && Teleport)
        {
            Teleport->ReleasePlayersInStasis(false);
        }
        return;
    }
    if (NewPhase < static_cast<uint8_t>(EAthenaGamePhase::GetSafeZones()) || NitrogenGamePhase != ENitrogenGamePhase::None)
    {
        return;
    }
    OnAllAdditionalPlaylistLevelsVisible();
    SetNitrogenGamePhase(ENitrogenGamePhase::TeleportingPlayers);
    // On the next tick: this broadcast comes from inside AFortGameModeAthena::SkipAircraft, which restarts every player as it
    // returns (see AFortAthenaMutator_Cobalt::SetupStormShieldsForNextRound_Bracket, CoreV2 #1076).
    GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Nitrogen::BeginTeleportingPlayers));
#endif
}

void AFortAthenaMutator_Nitrogen::SetNitrogenGamePhase(ENitrogenGamePhase NewPhase)
{
#if WITH_SERVER_CODE
    NitrogenGamePhase = NewPhase;
    ForceNetUpdate();
    // The OnRep broadcasts the phase to its native bindings; the rest of it is the client's.
    ProcessEvent(FindStaticFunction_OnRep_NitrogenGamePhase(), nullptr);
    UE_LOG(LogNitrogen, Log, TEXT("Joy Ride: phase %d"), static_cast<int32_t>(NewPhase));
#endif
}

void AFortAthenaMutator_Nitrogen::BeginTeleportingPlayers()
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = GameStateOf(this);
    const TArray<AFortSquadStart*>& Starts = NitrogenSquadStarts;
    if (!GameState || NitrogenGamePhase != ENitrogenGamePhase::TeleportingPlayers)
    {
        return;
    }
    TArray<FNitrogenSquad>& Squads = MatchStateOf(this).Squads;
    Squads.Empty();
    TArray<FSynchronizedTeleportPlayer> Players;
    TStructArray<FNitrogenSpawnData>* const SpawnInfo = HasNitrogenSpawnInfo() ? &static_cast<TStructArray<FNitrogenSpawnData>&>(NitrogenSpawnInfo) : nullptr;
    if (SpawnInfo)
    {
        SpawnInfo->Empty();
    }
    const float Height = MinTeleportHeightAboveGround.GetValueAtLevel(0.0f);
    for (APlayerState* const State : static_cast<TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* const PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(State));
        AController* const Controller = ControllerOf(PlayerState);
        if (!Controller || Starts.Num() == 0)
        {
            continue;
        }
        HandleInitNewPlayer(Cast<APlayerController>(reinterpret_cast<UObject*>(Controller)));
        bool bNewSquad = false;
        FNitrogenSquad* const Squad = SquadOf(this, PlayerState, &bNewSquad);
        FVector Location;
        FRotator Rotation;
        Squad->Start->GetPlayerStart(Squad->NumPlayers++, Location, Rotation);
        Location.Z += Height;
        if (bNewSquad && SpawnInfo)
        {
            FNitrogenSpawnData& SpawnData = SpawnInfo->AddDefaulted();
            SpawnData.SquadId = Squad->SquadId;
            SpawnData.AdditionalViewpointLocation = Location;
            SpawnData.SpawnSquadStart = Squad->Start;
        }
        FSynchronizedTeleportPlayer Player;
        Player.FortPlayerState = PlayerState;
        Player.TeleportLocation = Location;
        Player.TeleportYaw = Rotation.Yaw;
        Players.Add(Player);
    }
    ForceNetUpdate();
    SetUpTeamData();
    CreateFares();
    SpawnCashbags();
    AFortAthenaMutator_SynchronizedTeleport* const Teleport = FindMutator<AFortAthenaMutator_SynchronizedTeleport>(this);
    TeleportMutator = Teleport;
    UE_LOG(LogNitrogen, Log, TEXT("Joy Ride: %d players in %d squads go to their starts%s"), Players.Num(), Squads.Num(), Teleport ? TEXT("") : TEXT(" (no teleport mutator, they stay)"));
    if (!Teleport)
    {
        HandleGroupTeleportComplete();
        return;
    }
    const FWeakObjectPtr WeakThis(reinterpret_cast<const UObject*>(this));
    Teleport->BeginGroupTeleport(Players, TeleportingPlayersText,
        [WeakThis](AFortPlayerStateAthena* PlayerState)
        {
            if (AFortAthenaMutator_Nitrogen* const Mutator = reinterpret_cast<AFortAthenaMutator_Nitrogen*>(WeakThis.Get()))
            {
                Mutator->HandlePlayerTeleportComplete(PlayerState);
            }
        },
        [WeakThis]()
        {
            if (AFortAthenaMutator_Nitrogen* const Mutator = reinterpret_cast<AFortAthenaMutator_Nitrogen*>(WeakThis.Get()))
            {
                Mutator->HandleGroupTeleportComplete();
            }
        });
#endif
}

void AFortAthenaMutator_Nitrogen::HandlePlayerTeleportComplete(AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    UE_LOG(LogNitrogen, Log, TEXT("Joy Ride: %s is at the start"), PlayerState ? *PlayerState->GetName() : TEXT("nobody"));
#endif
}

void AFortAthenaMutator_Nitrogen::HandleGroupTeleportComplete()
{
#if WITH_SERVER_CODE
    if (NitrogenGamePhase != ENitrogenGamePhase::TeleportingPlayers)
    {
        return;
    }
    // Everyone is at their start, held there: the countdown, or the match at once without one.
    AFortAthenaMutator_GameStartCountdown* const Countdown = FindMutator<AFortAthenaMutator_GameStartCountdown>(this);
    GameStartCountdownMutator = Countdown;
    if (!Countdown)
    {
        HandleGameStartCountdownEnd();
        return;
    }
    FMulticastScriptDelegate& OnCountdownEnd = Countdown->OnGameStartCountdownEnd;
    OnCountdownEnd.AddUniqueDynamic(this, FindStaticFunction_HandleGameStartCountdownEnd()->GetFName());
    Countdown->StartCountdown();
#endif
}

void AFortAthenaMutator_Nitrogen::HandleGameStartCountdownEnd()
{
#if WITH_SERVER_CODE
    if (NitrogenGamePhase != ENitrogenGamePhase::TeleportingPlayers)
    {
        return;
    }
    SetNitrogenGamePhase(ENitrogenGamePhase::Active);
    AFortAthenaMutator_SynchronizedTeleport* const Teleport = TeleportMutator;
    const int32_t Released = Teleport ? Teleport->ReleasePlayersInStasis(false) : 0;
    UE_LOG(LogNitrogen, Log, TEXT("Joy Ride: the match is on, %d players let go"), Released);
    // Best guess at the moment: each squad's taxi comes with the match, since nobody can drive before it.
    AFortGameStateAthena* const GameState = HasVehicles() ? GameStateOf(this) : nullptr;
    if (!GameState)
    {
        return;
    }
    CleanUpVehiclesAtMatchStart();
    for (APlayerState* const State : static_cast<TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        SetUpPlayerInVehicle(ControllerOf(Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(State))));
    }
#endif
}

void AFortAthenaMutator_Nitrogen::LoadNitrogenVehicleClass()
{
#if WITH_SERVER_CODE
    if (!HasVehicles() || NitrogenVehicleClass)
    {
        return;
    }
    const FString AssetPath = UKismetSystemLibrary::GetSoftObjectReferenceFromPrimaryAssetId(NitrogenVehicleAssetId);
    UFortVehicleItemDefinition* const Definition = AssetPath.Len() > 0 ? LoadObject<UFortVehicleItemDefinition>(nullptr, *AssetPath) : nullptr;
    UClass* VehicleClass = nullptr;
    if (Definition)
    {
        TAssetSubclassOf<UClass>& ActorClass = Definition->VehicleActorClass;
        VehicleClass = ActorClass.LoadSynchronous();
    }
    if (!VehicleClass || !VehicleClass->IsChildOf(AFortAthenaVehicle::StaticClass()))
    {
        UE_LOG(LogNitrogen, Error, TEXT("Joy Ride: no taxi class from NitrogenVehicleAssetId (\"%s\"), nobody gets one"), *AssetPath);
        return;
    }
    NitrogenVehicleClass = VehicleClass;
    UE_LOG(LogNitrogen, Log, TEXT("Joy Ride: the taxis are %s, %d without a rider stay"), *VehicleClass->GetName(), static_cast<int32_t>(NumOfExtraVehiclesToMaintain.GetValueAtLevel(0.0f)));
#endif
}

void AFortAthenaMutator_Nitrogen::CleanUpVehiclesAtMatchStart()
{
#if WITH_SERVER_CODE
    // The map's own taxis (MatchStartVehicleCleanupTags: Athena.Vehicle.Valet.Taxi), which take no fares. None of the mode's
    // is there yet.
    const FGameplayTagContainer& Tags = MatchStartVehicleCleanupTags;
    int32_t Removed = 0;
    for (AActor* const Actor : Tags.GameplayTags.Num() > 0 ? UGameplayStatics::GetAllActorsOfClass(this, AFortAthenaVehicle::StaticClass()) : TArray<AActor*>())
    {
        AFortAthenaVehicle* const Vehicle = static_cast<AFortAthenaVehicle*>(reinterpret_cast<UObject*>(Actor));
        if (Vehicle->HasAnyVehicleTag(Tags) && Actor->Destroy())
        {
            ++Removed;
        }
    }
    UE_LOG(LogNitrogen, Log, TEXT("Joy Ride: %d of the map's own taxis removed"), Removed);
#endif
}

// Their fuel never runs out: Nitrogen_TaxiCab_VehicleConfigs sets bInfiniteFuel, which the build's fuel code reads (0x1249530).
AFortAthenaVehicle* AFortAthenaMutator_Nitrogen::SpawnNitrogenVehicle(const FVector& Location, float Yaw)
{
#if WITH_SERVER_CODE
    UClass* const VehicleClass = NitrogenVehicleClass;
    UWorld* const World = GetWorld();
    if (!VehicleClass || !World)
    {
        return nullptr;
    }
    FTransform SpawnTransform;
    SpawnTransform.Rotation = FRotator(0.0f, Yaw, 0.0f).Quaternion();
    SpawnTransform.SetLocation(FVector(Location.X, Location.Y, Location.Z + VehicleSpawnZOffset.GetValueAtLevel(0.0f)));
    FActorSpawnParameters SpawnInfo;
    SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AFortAthenaVehicle* const Vehicle = Cast<AFortAthenaVehicle>(World->SpawnActor(VehicleClass, &SpawnTransform, SpawnInfo));
    if (!Vehicle)
    {
        UE_LOG(LogNitrogen, Error, TEXT("Joy Ride: couldn't spawn a %s"), *VehicleClass->GetName());
        return nullptr;
    }
    // OnNitrogenVehicleDriverChanged and OnNitrogenVehiclePlayerExit take a controller and the vehicle, from delegates 13.40
    // doesn't reflect: here they are the vehicle's seat events' handlers.
    FMulticastScriptDelegate& OnEntered = Vehicle->OnPawnEnteredVehicleAtSeat;
    OnEntered.AddUniqueDynamic(this, FindStaticFunction_OnNitrogenVehicleDriverChanged()->GetFName());
    FMulticastScriptDelegate& OnExited = Vehicle->OnPawnExitedVehicleFromSeat;
    OnExited.AddUniqueDynamic(this, FindStaticFunction_OnNitrogenVehiclePlayerExit()->GetFName());
    reinterpret_cast<AActor*>(Vehicle)->OnDestroyed.AddUniqueDynamic(this, FindStaticFunction_OnNitrogenVehicleDestroyed()->GetFName());
    FNitrogenVehicle& Entry = static_cast<TStructArray<FNitrogenVehicle>&>(NitrogenVehiclesList).AddDefaulted();
    Entry.Vehicle = reinterpret_cast<AActor*>(Vehicle);
    Entry.PlayerlessStartServerTime = 0.0f;
    // Nothing in the build reads ExplosionDamageMultiplierGE (13.40 +0x5C0, 14.00 +0x590), so where Epic applies it is Core's
    // best guess. It adds to the taxi's DamageVulnerability to explosives. At level 0: its row (Nitrogen.ExplosiveMultiplier)
    // is 3.5 there and 0 from level 1 on, as the mode's other rows.
    UClass* const ExplosionEffect = Member_ExplosionDamageMultiplierGE.IsAvailable() ? static_cast<UClass*>(ExplosionDamageMultiplierGE) : nullptr;
    UAbilitySystemComponent* const AbilitySystem = ExplosionEffect ? UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Vehicle) : nullptr;
    if (!AbilitySystem || !AbilitySystem->BP_ApplyGameplayEffectToSelf(ExplosionEffect, 0.0f).IsSet())
    {
        UE_LOG(LogNitrogen, Warning, TEXT("Joy Ride: %s didn't get %s, explosions hurt it as any other car"), *Vehicle->GetName(), *GetNameSafe(ExplosionEffect));
    }
    ForceNetUpdate();
    return Vehicle;
#else
    return nullptr;
#endif
}

AFortAthenaVehicle* AFortAthenaMutator_Nitrogen::FindPlayerlessVehicleAt(const FVector& Location) const
{
    const FVector Extent = VehicleOverlapCheckBoxExtent;
    TStructArray<FNitrogenVehicle>& Vehicles = NitrogenVehiclesList;
    for (int32_t Index = 0; Index < Vehicles.Num(); ++Index)
    {
        AActor* const Actor = Vehicles[Index].Vehicle;
        if (!Actor || Actor->IsPendingKill())
        {
            continue;
        }
        const FVector Offset = Actor->GetTransform().GetLocation() - Location;
        AFortAthenaVehicle* const Vehicle = static_cast<AFortAthenaVehicle*>(reinterpret_cast<UObject*>(Actor));
        if (FMath::Abs(Offset.X) <= Extent.X && FMath::Abs(Offset.Y) <= Extent.Y && FMath::Abs(Offset.Z) <= Extent.Z && Vehicle->GetAllPassengers().Num() == 0)
        {
            return Vehicle;
        }
    }
    return nullptr;
}

void AFortAthenaMutator_Nitrogen::SetUpPlayerInVehicle(AController* Controller)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* const PlayerState = Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
    AFortPlayerPawnAthena* const Pawn = LivingPawnOf(ControllerOf(PlayerState));
    if (!Pawn || NitrogenGamePhase != ENitrogenGamePhase::Active || !HasVehicles() || !NitrogenVehicleClass || Pawn->GetVehicleActor())
    {
        return;
    }
    TArray<FWeakObjectPtr>& PlayersSetUp = MatchStateOf(this).PlayersSetUp;
    const bool bFirst = !PlayersSetUp.ContainsByPredicate([PlayerState](const FWeakObjectPtr& Player) { return Player.Get() == reinterpret_cast<const UObject*>(PlayerState); });
    FNitrogenSquad* const Squad = bFirst ? SquadOf(this, PlayerState) : nullptr;
    FVector Location = Pawn->GetTransform().GetLocation();
    float Yaw = Pawn->GetActorRotation().Yaw;
    AFortAthenaVehicle* Vehicle = nullptr;
    if (Squad)
    {
        // The match's start: the squad's taxi, at its start wherever the pawn is, so a player whose client was still loading
        // during the teleport comes there from the warmup island too.
        Vehicle = Squad->Vehicle.Get();
        FRotator Rotation;
        Squad->Start->GetPlayerStart(0, Location, Rotation);
        Yaw = Rotation.Yaw;
    }
    bool bSeated = Vehicle && Vehicle->ForceSeatSinglePawn(reinterpret_cast<AFortPlayerPawn*>(Pawn), -1);
    if (!bSeated)
    {
        // A respawn, a squad's first player, or no seat left. Best guess at VehicleOverlapCheckBoxExtent: a taxi that
        // stands on the place is taken instead of a second one put into it.
        Vehicle = FindPlayerlessVehicleAt(Location);
        Vehicle = Vehicle ? Vehicle : SpawnNitrogenVehicle(Location, Yaw);
        bSeated = Vehicle && Vehicle->ForceSeatSinglePawn(reinterpret_cast<AFortPlayerPawn*>(Pawn), -1);
        if (Squad && bSeated)
        {
            Squad->Vehicle = TWeakObjectPtr<AFortAthenaVehicle>(Vehicle);
        }
    }
    if (bFirst && bSeated)
    {
        PlayersSetUp.Add(FWeakObjectPtr(reinterpret_cast<const UObject*>(PlayerState)));
    }
    UE_LOG(LogNitrogen, Log, TEXT("Joy Ride: %s %s %s"), *PlayerState->GetName(), bSeated ? TEXT("sits in") : TEXT("couldn't be seated in"), Vehicle ? *Vehicle->GetName() : TEXT("a taxi"));
#endif
}

void AFortAthenaMutator_Nitrogen::UpdatePlayerlessVehicles()
{
#if WITH_SERVER_CODE
    // Best guess at NumOfExtraVehiclesToMaintain and PlayerlessStartServerTime: that many taxis without a rider stay on the
    // map (13.40: 4), and past them the one left longest goes. The one somebody has just got out of goes last, so a seat change
    // never costs a taxi. Without a count all stay.
    AFortGameStateAthena* const GameState = GameStateOf(this);
    if (!GameState)
    {
        return;
    }
    const float Now = FMath::Max(GameState->GetServerWorldTimeSeconds(), 0.01f);
    TStructArray<FNitrogenVehicle>& Vehicles = NitrogenVehiclesList;
    TArray<TPair<float, AActor*>> Playerless;
    for (int32_t Index = Vehicles.Num() - 1; Index >= 0; --Index)
    {
        FNitrogenVehicle& Entry = Vehicles[Index];
        AActor* const Actor = Entry.Vehicle;
        if (!Actor || Actor->IsPendingKill())
        {
            Vehicles.RemoveAt(Index);
            continue;
        }
        if (static_cast<AFortAthenaVehicle*>(reinterpret_cast<UObject*>(Actor))->GetAllPassengers().Num() > 0)
        {
            Entry.PlayerlessStartServerTime = 0.0f;
            if (HasSpecialActors())
            {
                SetSpecialActor(Actor, VehicleSpecialActorTag, false);
            }
            continue;
        }
        if (Entry.PlayerlessStartServerTime <= 0.0f)
        {
            Entry.PlayerlessStartServerTime = Now;
        }
        // Best guess: only the free taxis, as the one the client's compass picks (15.10 0xF8D3C0).
        if (HasSpecialActors())
        {
            SetSpecialActor(Actor, VehicleSpecialActorTag, true);
        }
        Playerless.Add(TPair<float, AActor*>{ Entry.PlayerlessStartServerTime, Actor });
    }
    const int32_t NumToKeep = static_cast<int32_t>(NumOfExtraVehiclesToMaintain.GetValueAtLevel(0.0f));
    if (NumToKeep <= 0)
    {
        ForceNetUpdate();
        return;
    }
    Algo::Sort(Playerless, [](const TPair<float, AActor*>& A, const TPair<float, AActor*>& B) { return A.Key < B.Key; });
    for (int32_t Index = 0; Index < Playerless.Num() - NumToKeep; ++Index)
    {
        // OnNitrogenVehicleDestroyed takes it off the list.
        Playerless[Index].Value->Destroy();
    }
    ForceNetUpdate();
#endif
}

void AFortAthenaMutator_Nitrogen::OnNitrogenVehicleDestroyed(AActor* VehicleDestroyed)
{
#if WITH_SERVER_CODE
    TStructArray<FNitrogenVehicle>& Vehicles = NitrogenVehiclesList;
    for (int32_t Index = Vehicles.Num() - 1; Index >= 0; --Index)
    {
        if (static_cast<AActor*>(Vehicles[Index].Vehicle) == VehicleDestroyed)
        {
            Vehicles.RemoveAt(Index);
        }
    }
    if (HasSpecialActors())
    {
        SetSpecialActor(VehicleDestroyed, VehicleSpecialActorTag, false);
    }
    ForceNetUpdate();
    if (ANitrogenFare* const Fare = HasFares() ? FindFareIn(static_cast<AFortAthenaVehicle*>(reinterpret_cast<UObject*>(VehicleDestroyed))) : nullptr)
    {
        Fare->OnVehicleDestroyed(VehicleDestroyed);
    }
#endif
}

void AFortAthenaMutator_Nitrogen::OnVehicleRidersChanged(TWeakObjectPtr<AFortAthenaVehicle> ChangedVehicle)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* const ChangedDriver = GetDriverOf(ChangedVehicle.Get());
    for (ANitrogenFare* const Fare : HasFares() ? static_cast<TArray<ANitrogenFare*>&>(CurrentFares) : TArray<ANitrogenFare*>())
    {
        if (const AFortAthenaVehicle* const Vehicle = Fare ? Fare->GetVehicle() : nullptr)
        {
            Fare->OnVehicleDriverChanged(GetDriverOf(Vehicle));
        }
        else if (Fare && ChangedDriver)
        {
            Fare->OnDriverSeated(ChangedDriver);
        }
    }
    UpdatePlayerlessVehicles();
#endif
}

AFortPlayerStateAthena* AFortAthenaMutator_Nitrogen::GetDriverOf(const AFortAthenaVehicle* Vehicle)
{
    AFortPawn* const Driver = Vehicle ? Vehicle->GetPawnAtSeat(0) : nullptr;
    return Driver ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(static_cast<APawn*>(Driver)->PlayerState))) : nullptr;
}

AFortAthenaVehicle* AFortAthenaMutator_Nitrogen::GetVehicleDrivenBy(AFortPlayerStateAthena* PlayerState)
{
    AFortPlayerPawnAthena* const Pawn = LivingPawnOf(ControllerOf(PlayerState));
    AFortAthenaVehicle* const Vehicle = Pawn ? Cast<AFortAthenaVehicle>(reinterpret_cast<UObject*>(Pawn->GetVehicleActor())) : nullptr;
    return Vehicle && GetDriverOf(Vehicle) == PlayerState ? Vehicle : nullptr;
}

ANitrogenFare* AFortAthenaMutator_Nitrogen::FindWaitingFareAt(const ANitrogenTraversePoint* PickUpPoint) const
{
    ANitrogenFare** const Fare = static_cast<TArray<ANitrogenFare*>&>(CurrentFares).FindByPredicate([PickUpPoint](ANitrogenFare* Other) { return Other && !Other->bPassengerPickedUp && Other->PickUpPoint == PickUpPoint; });
    return Fare ? *Fare : nullptr;
}

ANitrogenFare* AFortAthenaMutator_Nitrogen::FindFareIn(const AFortAthenaVehicle* Vehicle) const
{
    ANitrogenFare** const Fare = Vehicle ? static_cast<TArray<ANitrogenFare*>&>(CurrentFares).FindByPredicate([Vehicle](ANitrogenFare* Other) { return Other && Other->GetVehicle() == Vehicle; }) : nullptr;
    return Fare ? *Fare : nullptr;
}

FNitrogenTeamData* AFortAthenaMutator_Nitrogen::FindOrAddTeamData(AFortPlayerStateAthena* PlayerState)
{
    AFortTeamInfo* const TeamInfo = PlayerState ? static_cast<AFortTeamInfo*>(PlayerState->PlayerTeam) : nullptr;
    AFortTeamInfoAthena* const Team = TeamInfo ? Cast<AFortTeamInfoAthena>(reinterpret_cast<UObject*>(TeamInfo)) : nullptr;
    if (!Team)
    {
        return nullptr;
    }
    TStructArray<FNitrogenTeamData>& Teams = SortedTeamDataByScore;
    const uint8_t TeamId = static_cast<uint8_t>(PlayerState->TeamIndex);
    for (int32_t Index = 0; Index < Teams.Num(); ++Index)
    {
        if (Teams[Index].TeamId == TeamId)
        {
            return &Teams[Index];
        }
    }
    FNitrogenTeamData& Data = Teams.AddDefaulted();
    Data.TeamId = TeamId;
    Data.TeamInfoAthena = Team;
    Data.TeamPlacement = Teams.Num();
    return &Data;
}

void AFortAthenaMutator_Nitrogen::SetUpTeamData()
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = HasFares() ? GameStateOf(this) : nullptr;
    if (!GameState)
    {
        return;
    }
    for (APlayerState* const State : static_cast<TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* const PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(State));
        if (ControllerOf(PlayerState))
        {
            FindOrAddTeamData(PlayerState);
        }
    }
    ForceNetUpdate();
#endif
}

void AFortAthenaMutator_Nitrogen::AddTeamScore(AFortPlayerStateAthena* PlayerState, int32_t Points, ENitrogenScoreReason Reason)
{
#if WITH_SERVER_CODE
    FNitrogenTeamData* const Data = HasFares() && Points != 0 ? FindOrAddTeamData(PlayerState) : nullptr;
    if (!Data)
    {
        return;
    }
    // The game mode ranks the teams by it and ends the match at the playlist's goal score.
    int32_t& CurrentTeamScore = *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(static_cast<AFortTeamInfoAthena*>(Data->TeamInfoAthena)) + Natives::AFortTeamInfoAthena_CurrentTeamScore);
    CurrentTeamScore += Points;
    Data->TeamScore = CurrentTeamScore;
    Data->ScoreReason = Reason;
    Data->ScoringPlayer = PlayerState;
    // A delivery scores up to three times in one frame: the clients get the last ScoreReason only, and the whole score.
    Data->UpdateId = ++MatchStateOf(this).LastTeamUpdateId;

    // The one team moves up past those it has overtaken.
    TStructArray<FNitrogenTeamData>& Teams = SortedTeamDataByScore;
    const int32_t Size = TStructArray<FNitrogenTeamData>::ElementSize();
    TArray<uint8_t> Moved;
    Moved.AddZeroed(Size);
    int32_t Place = static_cast<int32_t>((reinterpret_cast<uint8_t*>(Data) - static_cast<uint8_t*>(Teams.GetData())) / Size);
    for (; Place > 0 && Teams[Place].TeamScore > Teams[Place - 1].TeamScore; --Place)
    {
        FMemory::Memcpy(Moved.GetData(), &Teams[Place], Size);
        FMemory::Memcpy(static_cast<void*>(&Teams[Place]), &Teams[Place - 1], Size);
        FMemory::Memcpy(static_cast<void*>(&Teams[Place - 1]), Moved.GetData(), Size);
    }
    for (int32_t Index = 0; Index < Teams.Num(); ++Index)
    {
        Teams[Index].TeamPlacement = Index + 1;
    }
    ForceNetUpdate();
    UpdateTopTeamsOnMap();
    UE_LOG(LogNitrogen, Log, TEXT("Joy Ride: %d points for team %d (reason %d), %d now, place %d"), Points, static_cast<int32_t>(static_cast<uint8_t>(PlayerState->TeamIndex)), static_cast<int32_t>(Reason), CurrentTeamScore, Place + 1);
#endif
}

void AFortAthenaMutator_Nitrogen::CreateFares()
{
#if WITH_SERVER_CODE
    FNitrogenMatchState& State = MatchStateOf(this);
    TStructArray<FNitrogenPOICombinationMap>& Combinations = NitrogenPOICombinationList;
    UClass* const FareClass = HasFares() ? static_cast<UClass*>(NitrogenFareClass) : nullptr;
    if (!FareClass || !FareClass->IsChildOf(ANitrogenFare::StaticClass()) || !ANitrogenTraversePoint::HookVTable() || State.POICombinationIndex < 0)
    {
        UE_LOG(LogNitrogen, Warning, TEXT("Joy Ride: no fares (members %d, class %s, locations %d)"), HasFares() ? 1 : 0, FareClass ? *FareClass->GetName() : TEXT("none"), State.POICombinationIndex);
        return;
    }
    TArray<ANitrogenTraversePoint*> DropOffs;
    State.PickUpPoints.Empty();
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(this, ANitrogenTraversePoint::StaticClass()))
    {
        ANitrogenTraversePoint* const Point = static_cast<ANitrogenTraversePoint*>(reinterpret_cast<UObject*>(Actor));
        if (!static_cast<const FGameplayTagContainer&>(Point->TraversePointGameplayTags).HasAny(State.Locations))
        {
            continue;
        }
        if (Point->CurrentNitrogenTraversePointMode == ENitrogenTraversePointMode::DropOff)
        {
            DropOffs.Add(Point);
        }
        else
        {
            State.PickUpPoints.Add(TWeakObjectPtr<ANitrogenTraversePoint>(Point));
        }
    }
    UnassignedDistanceBasedDropoffPointsArray = DropOffs;

    int32_t NumWanted = 0;
    for (auto& Pair : Combinations[State.POICombinationIndex].GetPOICombinationMap())
    {
        TStructArray<FNitrogenFareDistanceValue>& Distances = Pair.Value.GetFareDistanceValues();
        for (int32_t Index = 0; Index < Distances.Num(); ++Index)
        {
            const int32_t NumFares = static_cast<int32_t>(Distances[Index].NumFares.GetValueAtLevel(0.0f));
            NumWanted += NumFares;
            for (int32_t Fare = 0; Fare < NumFares && CreateFare(Pair.Key, Index); ++Fare)
            {
            }
        }
    }
    int32_t NumPassengers = 0;
    for (ANitrogenFare* const Fare : static_cast<TArray<ANitrogenFare*>&>(CurrentFares))
    {
        NumPassengers += Fare && Fare->Passenger ? 1 : 0;
    }
    UE_LOG(LogNitrogen, Log, TEXT("Joy Ride: %d of %d fares, %d passengers, from %d pick-ups and %d drop-offs"), static_cast<TArray<ANitrogenFare*>&>(CurrentFares).Num(), NumWanted, NumPassengers,
        State.PickUpPoints.Num(), DropOffs.Num());
#endif
}

ANitrogenFare* AFortAthenaMutator_Nitrogen::CreateFare(const FGameplayTag& Location, int32_t DistanceThresholdIndex)
{
#if WITH_SERVER_CODE
    FNitrogenMatchState& State = MatchStateOf(this);
    UWorld* const World = GetWorld();
    TStructArray<FNitrogenPOICombinationMap>& Combinations = NitrogenPOICombinationList;
    FNitrogenPOICombinationData* const Combination = State.POICombinationIndex >= 0 ? Combinations[State.POICombinationIndex].GetPOICombinationMap().Find(Location) : nullptr;
    if (!World || !Combination || DistanceThresholdIndex >= Combination->GetFareDistanceValues().Num())
    {
        return nullptr;
    }
    TArray<ANitrogenFare*>& Fares = CurrentFares;

    // The pick-up: a free one of the location, MinimumDistanceBetweenPickupPoints from the others in use, or the farthest
    // from them where the location is too full for it.
    const float MinimumSpacing = MinimumDistanceBetweenPickupPoints.GetValueAtLevel(0.0f);
    TArray<ANitrogenTraversePoint*> Free;
    ANitrogenTraversePoint* PickUp = nullptr;
    float LargestSpacing = -1.0f;
    for (const TWeakObjectPtr<ANitrogenTraversePoint>& WeakPoint : State.PickUpPoints)
    {
        ANitrogenTraversePoint* const Point = WeakPoint.Get();
        if (!Point || !static_cast<const FGameplayTagContainer&>(Point->TraversePointGameplayTags).HasTag(Location))
        {
            continue;
        }
        const FVector PointLocation = Point->GetTransform().GetLocation();
        float Spacing = MinimumSpacing;
        bool bUsed = false;
        for (ANitrogenFare* const Fare : Fares)
        {
            ANitrogenTraversePoint* const Other = Fare ? static_cast<ANitrogenTraversePoint*>(Fare->PickUpPoint) : nullptr;
            bUsed = bUsed || Other == Point;
            Spacing = Other ? FMath::Min(Spacing, (Other->GetTransform().GetLocation() - PointLocation).Size()) : Spacing;
        }
        if (bUsed)
        {
            continue;
        }
        if (Spacing >= MinimumSpacing)
        {
            Free.Add(Point);
        }
        else if (Spacing > LargestSpacing)
        {
            LargestSpacing = Spacing;
            PickUp = Point;
        }
    }
    PickUp = Free.Num() > 0 ? Free[FMath::RandHelper(Free.Num())] : PickUp;
    if (!PickUp)
    {
        return nullptr;
    }

    // The drop-off: best guess at the distance thresholds, at least this one's away and under the next one's, so a fare's
    // worth tells its way; else as far away as there is one.
    TStructArray<FNitrogenFareDistanceValue>& Distances = Combination->GetFareDistanceValues();
    const float Minimum = Distances[DistanceThresholdIndex].MinimumDistance.GetValueAtLevel(0.0f);
    float Next = 0.0f;
    for (int32_t Index = 0; Index < Distances.Num(); ++Index)
    {
        const float Other = Distances[Index].MinimumDistance.GetValueAtLevel(0.0f);
        Next = Other > Minimum && (Next <= 0.0f || Other < Next) ? Other : Next;
    }
    const bool bShared = bAllowSharedDropOffs.GetValueAtLevel(0.0f) > 0.0f;
    TArray<ANitrogenTraversePoint*> InRange;
    TArray<ANitrogenTraversePoint*> Beyond;
    ANitrogenTraversePoint* DropOff = nullptr;
    float Farthest = -1.0f;
    for (ANitrogenTraversePoint* const Point : static_cast<TArray<ANitrogenTraversePoint*>&>(UnassignedDistanceBasedDropoffPointsArray))
    {
        if (!Point || (!bShared && Fares.ContainsByPredicate([Point](ANitrogenFare* Fare) { return Fare && Fare->DropOffPoint == Point; })))
        {
            continue;
        }
        const float Distance = (Point->GetTransform().GetLocation() - PickUp->GetTransform().GetLocation()).Size();
        if (Distance >= Minimum)
        {
            (Next <= 0.0f || Distance < Next ? InRange : Beyond).Add(Point);
        }
        if (Distance > Farthest)
        {
            Farthest = Distance;
            DropOff = Point;
        }
    }
    const TArray<ANitrogenTraversePoint*>& Candidates = InRange.Num() > 0 ? InRange : Beyond;
    DropOff = Candidates.Num() > 0 ? Candidates[FMath::RandHelper(Candidates.Num())] : DropOff;
    if (!DropOff)
    {
        return nullptr;
    }

    FTransform SpawnTransform = PickUp->GetTransform();
    SpawnTransform.Scale3D = FVector(1.0f, 1.0f, 1.0f);
    FActorSpawnParameters SpawnInfo;
    SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    ANitrogenFare* const Fare = Cast<ANitrogenFare>(reinterpret_cast<UObject*>(World->SpawnActor(NitrogenFareClass, &SpawnTransform, SpawnInfo)));
    if (!Fare)
    {
        return nullptr;
    }
    // Before SetUpFare: switching the pick-up on turns its collision on, which overlaps a taxi parked there at once (13.40
    // 0x1232C90 and 14.00 0x127B2F0: AActor::SetActorEnableCollision updates the overlaps), and OnStartOverlap looks for the
    // fare among CurrentFares.
    Fares.Add(Fare);
    Fare->SetUpFare(this, Location, PickUp, DropOff, static_cast<int32_t>(Distances[DistanceThresholdIndex].FareValue.GetValueAtLevel(0.0f)), DistanceThresholdIndex);
    ForceNetUpdate();
    return Fare;
#else
    return nullptr;
#endif
}

void AFortAthenaMutator_Nitrogen::SpawnCashbags()
{
#if WITH_SERVER_CODE
    if (!HasPickups())
    {
        return;
    }
    const FGameplayTagContainer& Locations = MatchStateOf(this).Locations;
    TArray<AFortSquadStart*> Places;
    for (AFortSquadStart* const Place : PickupCashbagSearchParam.FindSquadStarts(this))
    {
        if (static_cast<const FGameplayTagContainer&>(Place->GameplayTags).HasAny(Locations))
        {
            Places.Add(Place);
        }
    }
    // Best guess: a share of the match's places, taken at random once. A star that is picked up doesn't come back.
    const int32_t NumPlaces = Places.Num();
    const int32_t NumWanted = FMath::Min(static_cast<int32_t>(static_cast<float>(NumPlaces) * CashbagSelectedPercentage.GetValueAtLevel(0.0f) + 0.5f), NumPlaces);
    int32_t NumSpawned = 0;
    const UScriptStruct* const DataStruct = FNitrogenPickupCashbagData::StaticStruct();
    const FScriptMapLayout Layout = FScriptMap::GetScriptLayout(sizeof(FGameplayTag), alignof(FGameplayTag), DataStruct->GetStructureSize(), DataStruct->GetMinAlignment());
    const FScriptMap& DataMap = GetMember_CashbagDataMap();
    for (int32_t Index = 0; Index < NumWanted; ++Index)
    {
        const int32_t Chosen = FMath::RandHelper(Places.Num());
        AFortSquadStart* const Place = Places[Chosen];
        Places.RemoveAt(Chosen);
        for (int32_t DataIndex = 0; DataIndex < DataMap.GetMaxIndex(); ++DataIndex)
        {
            if (!DataMap.IsValidIndex(DataIndex) || !static_cast<const FGameplayTagContainer&>(Place->GameplayTags).HasTag(*reinterpret_cast<const FGameplayTag*>(DataMap.GetData(DataIndex, Layout))))
            {
                continue;
            }
            const FNitrogenPickupCashbagData& Data = *reinterpret_cast<const FNitrogenPickupCashbagData*>(DataMap.GetData(DataIndex, Layout) + Layout.ValueOffset);
            const int32_t MinValue = static_cast<int32_t>(Data.MinValue.GetValueAtLevel(0.0f));
            const int32_t MaxValue = FMath::Max(static_cast<int32_t>(Data.MaxValue.GetValueAtLevel(0.0f)), MinValue);
            const FVector Location = reinterpret_cast<AActor*>(Place)->GetTransform().GetLocation();
            NumSpawned += ANitrogenPickup::Spawn(GetWorld(), Data.PickupClass, Data.PickupItemDef, MinValue + FMath::RandHelper(MaxValue - MinValue + 1), Location, Location, false) ? 1 : 0;
            break;
        }
    }
    UE_LOG(LogNitrogen, Log, TEXT("Joy Ride: %d of %d stars, from %d places"), NumSpawned, NumWanted, NumPlaces);
#endif
}

void AFortAthenaMutator_Nitrogen::AFortGameModeAthena_OnPawnDeathBeforeRespawning(AFortPlayerPawnAthena* Pawn)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* const PlayerState = Pawn ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(static_cast<APawn*>(Pawn)->PlayerState))) : nullptr;
    // A passenger is a pawn too: only a player's controller has the component.
    if (NitrogenGamePhase != ENitrogenGamePhase::Active || !HasPickups() || !UNitrogenPlayerComponent::FindFor(PlayerState))
    {
        return;
    }
    const FNitrogenTeamData* const Team = FindOrAddTeamData(PlayerState);
    if (!Team)
    {
        return;
    }
    const FVector Location = reinterpret_cast<AActor*>(Pawn)->GetTransform().GetLocation();
    const int32_t Placement = Team->TeamPlacement;
    const int32_t TeamScore = Team->TeamScore;
    TStructArray<FNitrogenPickupItemToDropOnDeath>& Items = PickupItemsToDropOnDeath;
    for (int32_t ItemIndex = 0; ItemIndex < Items.Num(); ++ItemIndex)
    {
        FNitrogenPickupItemToDropOnDeath& Item = Items[ItemIndex];
        TStructArray<FScalableFloat>& Counts = Item.PlacementBasedPickupDropCount;
        if (Item.bEnabled.GetValueAtLevel(0.0f) <= 0.0f || Counts.Num() == 0 || static_cast<float>(TeamScore) < Item.MinTeamScoreRequiredToDrop.GetValueAtLevel(0.0f))
        {
            continue;
        }
        // Best guess: that many stars of one point, around the player; the dead player's team keeps its score.
        const int32_t Count = static_cast<int32_t>(Counts[FMath::Clamp(Placement - 1, 0, Counts.Num() - 1)].GetValueAtLevel(0.0f));
        const float Distance = Item.TossDistance.GetValueAtLevel(0.0f);
        const float FirstYaw = static_cast<float>(FMath::RandHelper(360));
        for (int32_t Index = 0; Index < Count; ++Index)
        {
            const FVector Direction = FRotator(0.0f, FirstYaw + 360.0f * static_cast<float>(Index) / static_cast<float>(Count), 0.0f).Quaternion().RotateVector(FVector(1.0f, 0.0f, 0.0f));
            ANitrogenPickup* const Star = ANitrogenPickup::Spawn(GetWorld(), Item.PickupClass, Item.PickupItemDef, 1, Location, Location + Direction * Distance, true);
            if (!Star)
            {
                continue;
            }
            if (Item.bHidePickupForDyingPlayerTeam.GetValueAtLevel(0.0f) > 0.0f)
            {
                Star->TeamHidden = static_cast<uint8_t>(PlayerState->TeamIndex);
            }
            Star->SetLifeSpan(Item.TimeBeforeDespawn.GetValueAtLevel(0.0f));
        }
        UE_LOG(LogNitrogen, Log, TEXT("Joy Ride: %s of the team in place %d (%d points) leaves %d stars"), *PlayerState->GetName(), Placement, TeamScore, Count);
    }
#endif
}

void AFortAthenaMutator_Nitrogen::ReleaseDropOffPoint(ANitrogenTraversePoint* DropOffPoint)
{
#if WITH_SERVER_CODE
    if (DropOffPoint && !static_cast<TArray<ANitrogenFare*>&>(CurrentFares).ContainsByPredicate([DropOffPoint](ANitrogenFare* Fare) { return Fare && Fare->bPassengerPickedUp && Fare->DropOffPoint == DropOffPoint; }))
    {
        DropOffPoint->SetTraversePointActive(false);
    }
#endif
}

void AFortAthenaMutator_Nitrogen::SetFareActive(ANitrogenFare* Fare, bool bActive)
{
#if WITH_SERVER_CODE
    if (!Member_CurrentActiveFares.IsAvailable())
    {
        return;
    }
    TArray<ANitrogenFare*>& ActiveFares = CurrentActiveFares;
    if (bActive)
    {
        ActiveFares.AddUnique(Fare);
    }
    else
    {
        ActiveFares.RemoveSingle(Fare);
    }
    ForceNetUpdate();
#endif
}

void AFortAthenaMutator_Nitrogen::OnFareDelivered(ANitrogenFare* Fare)
{
#if WITH_SERVER_CODE
    static_cast<TArray<ANitrogenFare*>&>(CurrentFares).RemoveSingle(Fare);
    SetFareActive(Fare, false);
    ForceNetUpdate();
    ReleaseDropOffPoint(Fare->DropOffPoint);
    if (GetWorld())
    {
        const TWeakObjectPtr<ANitrogenFare> WeakFare(Fare);
        FTimerHandle Handle;
        GetWorld()->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakFare]
        {
            if (ANitrogenFare* const Delivered = WeakFare.Get())
            {
                Delivered->Despawn();
            }
        }), FMath::Max(PassengerDespawnDelay.GetValueAtLevel(0.0f), 0.01f), false);
    }
    // Best guess: another passenger of the same location and way takes its place. The first fares, by the squads' starts
    // (Nitrogen.Location.Start.*), are only the match's first.
    const FGameplayTag Location = Fare->GetLocationTag();
    if (!Location.TagName.ToString().StartsWith(TEXT("Nitrogen.Location.Start")))
    {
        CreateFare(Location, Fare->DistanceThresholdIndex);
    }
#endif
}

void AFortAthenaMutator_Nitrogen::HandleInitNewPlayer(APlayerController* NewPlayer)
{
#if WITH_SERVER_CODE
    UClass* const ComponentClass = NitrogenPlayerComponentClass;
    if (!NewPlayer || !UNitrogenPlayerComponent::IsAvailable() || !ComponentClass || !ComponentClass->IsChildOf(UNitrogenPlayerComponent::StaticClass())
        || UNitrogenPlayerComponent::FindFor(reinterpret_cast<AController*>(NewPlayer)))
    {
        return;
    }
    UNitrogenPlayerComponent* const Component = static_cast<UNitrogenPlayerComponent*>(UCreativeQuickbarComponent::CreateFor(reinterpret_cast<AActor*>(NewPlayer), ComponentClass));
    if (!Component)
    {
        UE_LOG(LogNitrogen, Warning, TEXT("Joy Ride: %s got no NitrogenPlayerComponent (UActorComponent::RegisterComponentWithWorld not found)"), *NewPlayer->GetName());
        return;
    }
    Component->CachedMutator = TWeakObjectPtr<AFortAthenaMutator_Nitrogen>(this);
#endif
}

void AFortAthenaMutator_Nitrogen::HandleInitNewPlayerForAll(APlayerController* NewPlayer)
{
#if WITH_SERVER_CODE
    if (!NewPlayer || !IsAvailable())
    {
        return;
    }
    for (AActor* const Mutator : UGameplayStatics::GetAllActorsOfClass(NewPlayer, StaticClass()))
    {
        static_cast<AFortAthenaMutator_Nitrogen*>(reinterpret_cast<UObject*>(Mutator))->HandleInitNewPlayer(NewPlayer);
    }
#endif
}

void AFortAthenaMutator_Nitrogen::StartRespawnCooldown(AFortSquadStart* SquadStart)
{
#if WITH_SERVER_CODE
    TArray<FNitrogenRespawnData>* const RespawnInfo = GetNitrogenRespawnInfo();
    FNitrogenRespawnData* const Place = RespawnInfo ? RespawnInfo->FindByPredicate([SquadStart](const FNitrogenRespawnData& Data) { return Data.RespawnSquadStart == SquadStart; }) : nullptr;
    const float Duration = RespawnPointCooldownDuration.GetValueAtLevel(0.0f);
    if (Place && Duration > 0.0f && GetWorld())
    {
        GetWorld()->GetTimerManager().SetTimer(Place->CooldownTimerHandle, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Nitrogen::OnRespawnCooldownEnd, SquadStart), Duration, false);
    }
#endif
}

void AFortAthenaMutator_Nitrogen::OnRespawnCooldownEnd(AFortSquadStart* SquadStart)
{
    // The array is sorted again at every respawn, so the place is looked for by its start.
    TArray<FNitrogenRespawnData>* const RespawnInfo = GetNitrogenRespawnInfo();
    if (FNitrogenRespawnData* const Place = RespawnInfo ? RespawnInfo->FindByPredicate([SquadStart](const FNitrogenRespawnData& Data) { return Data.RespawnSquadStart == SquadStart; }) : nullptr)
    {
        Place->CooldownTimerHandle.Invalidate();
    }
}

DEFINE_FUNCTION(AFortAthenaMutator_Nitrogen::execHandleGameStartCountdownEnd)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Nitrogen*>(Context)->HandleGameStartCountdownEnd();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Nitrogen::execHandleGroupTeleportComplete)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Nitrogen*>(Context)->HandleGroupTeleportComplete();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Nitrogen::execHandlePlayerTeleportComplete)
{
    P_GET_OBJECT(AFortPlayerStateAthena, Z_Param_PlayerState);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Nitrogen*>(Context)->HandlePlayerTeleportComplete(Z_Param_PlayerState);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Nitrogen::execOnNitrogenVehicleDestroyed)
{
    P_GET_OBJECT(AActor, Z_Param_VehicleDestroyed);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Nitrogen*>(Context)->OnNitrogenVehicleDestroyed(Z_Param_VehicleDestroyed);
    P_NATIVE_END;
}

// OnNitrogenVehicleDriverChanged's and OnNitrogenVehiclePlayerExit's: two object parameters each, a controller and the vehicle.
// The seat events they are bound to here (see SpawnNitrogenVehicle) pass the vehicle's interface first, whose object is where
// the controller would be, then the pawn and the seat.
DEFINE_FUNCTION(AFortAthenaMutator_Nitrogen::execOnNitrogenVehicleRidersChanged)
{
    P_GET_OBJECT(UObject, Z_Param_Vehicle);
    P_GET_OBJECT(UObject, Z_Param_VehicleInterface);
    P_FINISH;
    P_NATIVE_BEGIN;
    // On the next tick: the event comes from inside the seat change.
    AFortAthenaMutator_Nitrogen* const Mutator = static_cast<AFortAthenaMutator_Nitrogen*>(Context);
    if (UWorld* const World = Mutator->GetWorld())
    {
        World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(Mutator, &AFortAthenaMutator_Nitrogen::OnVehicleRidersChanged, TWeakObjectPtr<AFortAthenaVehicle>(Cast<AFortAthenaVehicle>(Z_Param_Vehicle))));
    }
    P_NATIVE_END;
}

void AFortAthenaMutator_Nitrogen::BeginPlayHK(AFortAthenaMutator_Nitrogen* This)
{
    NitrogenBeginPlay(This);
#if WITH_SERVER_CODE
    // The build's BeginPlay runs or binds its own OnAllAdditionalPlaylistLevelsVisible (0x1232270), which on a server only
    // logs and unbinds the mutator. Core's half is bound after it, so the broadcast, newest binding first, runs it before.
    AFortGameStateAthena* const GameState = This->Role == ROLE_Authority ? GameStateOf(This) : nullptr;
    if (!GameState)
    {
        return;
    }
    TMulticastDelegate<>* const LevelsVisible = GameState->GetOnAllAdditionalPlaylistLevelsVisibleDelegate();
    if (GameState->AreAllAdditionalPlaylistLevelsVisible())
    {
        This->OnAllAdditionalPlaylistLevelsVisible();
    }
    else if (LevelsVisible)
    {
        LevelsVisible->AddUObject(This, &AFortAthenaMutator_Nitrogen::OnAllAdditionalPlaylistLevelsVisible);
    }
#endif
}

void AFortAthenaMutator_Nitrogen::OnGamePhaseChangedHK(AFortAthenaMutator_Nitrogen* This, uint8_t NewPhase)
{
    NitrogenOnGamePhaseChanged(This, NewPhase);
    This->OnGamePhaseChanged(NewPhase);
}

uint8_t AFortAthenaMutator_Nitrogen::OnClientPawnLoadedHK(AFortAthenaMutator_Nitrogen* This, AController* Controller)
{
    const uint8_t Result = NitrogenOnClientPawnLoaded(This, Controller);
    if (Result)
    {
        This->SetUpPlayerInVehicle(Controller);
        This->UpdateTopTeamsOnMap();
    }
    return Result;
}

uint8_t AFortAthenaMutator_Nitrogen::OnPawnDeathBeforeRespawningHK(AFortAthenaMutator_Nitrogen* This, AFortPlayerPawnAthena* Pawn)
{
    This->AFortGameModeAthena_OnPawnDeathBeforeRespawning(Pawn);
    This->UpdateTopTeamsOnMap(Pawn);
    return NitrogenOnPawnDeathBeforeRespawning(This, Pawn);
}

uint8_t AFortAthenaMutator_Nitrogen::CalculateRespawnDataHK(AFortAthenaMutator_Nitrogen* This, FVector* OutLocation, FRotator* OutRotation, float* OutCameraDistance, AFortPlayerStateAthena* PlayerState, void* Param)
{
    // The build's own sorts the respawn places, nearest to the closest squad mate or to the death first; its loop over them
    // only has the refusals' log left ("the location is outside the storm shield"), so it always answers with the next squad
    // start. The first place in the storm circle that isn't cooling down is taken here.
    const uint8_t Result = NitrogenCalculateRespawnData(This, OutLocation, OutRotation, OutCameraDistance, PlayerState, Param);
#if WITH_SERVER_CODE
    TArray<FNitrogenRespawnData>* const RespawnInfo = This->GetNitrogenRespawnInfo();
    if (!Result || !RespawnInfo || !OutLocation || !OutRotation)
    {
        return Result;
    }
    AFortGameStateAthena* const GameState = GameStateOf(This);
    const AFortSafeZoneIndicator* const SafeZone = GameState && AFortGameStateAthena::HasSafeZoneIndicator() ? static_cast<AFortSafeZoneIndicator*>(GameState->SafeZoneIndicator) : nullptr;
    const float Radius = SafeZone ? static_cast<float>(SafeZone->Radius) : 0.0f;
    const FVector Center = SafeZone ? SafeZone->GetSafeZoneCenter() : FVector(0.0f, 0.0f, 0.0f);
    AFortSquadStart* Chosen = nullptr;
    for (const FNitrogenRespawnData& Place : *RespawnInfo)
    {
        if (!Place.RespawnSquadStart || Place.CooldownTimerHandle.IsValid())
        {
            continue;
        }
        FVector Location;
        FRotator Rotation;
        Place.RespawnSquadStart->GetPlayerStart(0, Location, Rotation);
        if (Radius > 0.0f && FVector(Location.X - Center.X, Location.Y - Center.Y, 0.0f).Size() > Radius)
        {
            continue;
        }
        // As the build's fallback hands out its squad start (0x122F126 to 0x122F199): the first player start's own place and
        // rotation, no height added. MinTeleportHeightAboveGround is the first teleport's only.
        *OutLocation = Location;
        *OutRotation = Rotation;
        Chosen = Place.RespawnSquadStart;
        break;
    }
    if (UNitrogenPlayerComponent* const Component = UNitrogenPlayerComponent::FindFor(PlayerState))
    {
        Component->CurrentRespawnSquadStart = Chosen;
    }
#endif
    return Result;
}

uint8_t AFortAthenaMutator_Nitrogen::HandleRespawnPlayerAfterDeathHK(AFortAthenaMutator_Nitrogen* This, void* GameMode, AFortPlayerControllerAthena* PlayerController)
{
    const uint8_t Result = NitrogenHandleRespawnPlayerAfterDeath(This, GameMode, PlayerController);
#if WITH_SERVER_CODE
    // It ends with "Starting cooldown on [%s] since a player [%s] just respawned on it."; the timer is stripped.
    UNitrogenPlayerComponent* const Component = UNitrogenPlayerComponent::FindFor(reinterpret_cast<AController*>(PlayerController));
    if (AFortSquadStart* const SquadStart = Component ? static_cast<AFortSquadStart*>(Component->CurrentRespawnSquadStart) : nullptr)
    {
        This->StartRespawnCooldown(SquadStart);
    }
#endif
    return Result;
}

#if WITH_SERVER_CODE
// The vtable slot of the function that logs Text; -1 when it isn't one of the table's first NumSlots.
static int32_t FindSlotByString(void** VTable, const wchar_t* Text, int32_t NumSlots)
{
    for (const uintptr_t Reference : Finder::StringRefs(Text))
    {
        const uintptr_t Function = Finder::FunctionStart(Reference);
        for (int32_t Index = 0; Function && Index < NumSlots; ++Index)
        {
            if (Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[Index])) == Function)
            {
                return Index;
            }
        }
    }
    return -1;
}

// CalculateRespawnData's call of its sort: mov edx, [rbx+NitrogenRespawnInfo.Num]; mov rcx, [rbx+NitrogenRespawnInfo.Data]
// (13.40 0x122EC32: +0xE58, +0xE50; 14.00 0x1277062: +0xE08, +0xE00). It lies between NitrogenSpawnInfo, on 14.00
// NitrogenSquadStarts, and TeleportMutator.
static ptrdiff_t FindNitrogenRespawnInfo(uintptr_t CalculateRespawnData, ptrdiff_t After, ptrdiff_t Before)
{
    for (const auto& [Start, End] : Finder::FunctionChunks(CalculateRespawnData))
    {
        for (uintptr_t Address = Start; Address + 13 <= End; ++Address)
        {
            const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Address);
            if (Code[0] != 0x8B || Code[1] != 0x93 || Code[6] != 0x48 || Code[7] != 0x8B || Code[8] != 0x8B)
            {
                continue;
            }
            const int32_t Num = *reinterpret_cast<const int32_t*>(Code + 2);
            const int32_t Data = *reinterpret_cast<const int32_t*>(Code + 9);
            if (Num == Data + 8 && Data > After && Data + static_cast<ptrdiff_t>(sizeof(FScriptArray)) <= Before)
            {
                return Data;
            }
        }
    }
    return -1;
}
#endif

// AFortGameModeAthena_OnPawnDeathBeforeRespawning's slot. AFortAthenaMutator_ItemDropOnDeath overrides it and, two slots on, the
// one for a death nobody comes back from (13.40 0xF4 and 0xF6); both ask its RespawnRequirements, RespawnOnly in the first
// (0x205CD40: the pawn's death 0x1F7ED30 walks the mutators for it once a respawn is due, 0x1F7F400).
static int32_t FindPawnDeathBeforeRespawningSlot(int32_t NumSlots)
{
    UClass* const DropClass = AFortAthenaMutator_ItemDropOnDeath::StaticClass();
    const UProperty* const Requirements = DropClass ? DropClass->FindPropertyByName(FName(L"RespawnRequirements", FNAME_Find)) : nullptr;
    void** const DropVTable = Requirements ? *reinterpret_cast<void***>(DropClass->GetDefaultObject(false)) : nullptr;
    void** const MutatorVTable = *reinterpret_cast<void***>(AFortAthenaMutator::StaticClass()->GetDefaultObject(false));
    TArray<int32_t> Slots;
    for (int32_t Index = 0; DropVTable && Index < NumSlots; ++Index)
    {
        const uintptr_t Own = Finder::Unthunk(reinterpret_cast<uintptr_t>(DropVTable[Index]));
        if (DropVTable[Index] != MutatorVTable[Index] && Finder::FunctionStart(Own) == Own && Finder::ReadsMemberAt(Own, Requirements->GetOffset_ForInternal()))
        {
            Slots.Add(Index);
        }
    }
    return Slots.Num() == 2 ? Slots[0] : -1;
}

void AFortAthenaMutator_Nitrogen::HookVTables()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked || !IsAvailable())
    {
        return;
    }
    bHooked = true;
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    if (!Default || !Finder::ResolveStormMutatorLive(AFortGameModeAthena::SafeZoneLocationsInitializedOffset()))
    {
        UE_LOG(LogNitrogen, Warning, TEXT("Finder: AFortAthenaMutator's BeginPlay slot not found, Joy Ride isn't restored"));
        return;
    }
    if (!Finder::ExecRunsStub(FindStaticFunction_HandleGameStartCountdownEnd()) || !Finder::ExecRunsStub(FindStaticFunction_HandleGroupTeleportComplete()))
    {
        UE_LOG(LogNitrogen, Log, TEXT("Finder: AFortAthenaMutator_Nitrogen's match flow has a body in this build, left alone"));
        return;
    }
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        UE_LOG(LogNitrogen, Error, TEXT("Finder: FFrame::Step not found, Joy Ride isn't restored"));
        return;
    }
    // OnGamePhaseChanged's slot is the one the base's UFunction calls; Nitrogen's own (13.40 0x1232C50) is the base's and the
    // client's pre-streaming.
    void** const VTable = *reinterpret_cast<void***>(Default);
    UFunction* const PhaseFunction = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortAthenaMutator_GameModeBase:OnGamePhaseChanged");
    const std::vector<int32_t> Calls = PhaseFunction && PhaseFunction->GetNativeFunc() ? Finder::DecodedVirtualCallDisplacements(reinterpret_cast<uintptr_t>(PhaseFunction->GetNativeFunc())) : std::vector<int32_t>();
    const int32_t PhaseIndex = Calls.size() == 1 && Calls.front() % 8 == 0 ? Calls.front() / 8 : -1;
    if (PhaseIndex < 0)
    {
        UE_LOG(LogNitrogen, Warning, TEXT("Finder: AFortAthenaMutator_Nitrogen::OnGamePhaseChanged's slot not found, Joy Ride isn't restored"));
        return;
    }
    const int32_t BeginPlayIndex = Natives::AFortAthenaMutator_BeginPlayIndex;
    AFortGameState::ResolveOnAllAdditionalPlaylistLevelsVisibleDelegate();
    // FortGameModeAthena_CalculateRespawnData and _HandleRespawnPlayerAfterDeath, by what they log; both come before the
    // game mode base's own virtuals.
    const int32_t RespawnDataIndex = FindSlotByString(VTable, L"AFortAthenaMutator_Nitrogen::FortGameModeAthena_CalculateRespawnData: Did not select respawn location [%s] [%s] for player [%s] as the location is outside the storm shield.", PhaseIndex);
    const int32_t RespawnIndex = FindSlotByString(VTable, L"AFortAthenaMutator_Nitrogen::FortGameModeAthena_HandleRespawnPlayerAfterDeath: Starting cooldown on [%s] since a player [%s] just respawned on it.", PhaseIndex);
    AFortAthenaMutator_ItemPromotion::HookVTables(RespawnIndex);
    const UScriptStruct* const RespawnStruct = FindObject<UScriptStruct>(nullptr, L"/Script/NitrogenRuntime.NitrogenRespawnData");
    if (RespawnDataIndex >= 0 && RespawnIndex >= 0 && UNitrogenPlayerComponent::IsAvailable() && RespawnStruct && RespawnStruct->GetStructureSize() == sizeof(FNitrogenRespawnData))
    {
        NitrogenRespawnInfoOffset = FindNitrogenRespawnInfo(Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[RespawnDataIndex])),
            HasNitrogenSpawnInfo() ? Member_NitrogenSpawnInfo.GetOffsetChecked() : Member_NitrogenSquadStarts.GetOffsetChecked(), Member_TeleportMutator.GetOffsetChecked());
    }
    const int32_t PawnLoadedIndex = HasVehicles()
        ? FindSlotByString(VTable, L"AFortAthenaMutator_Nitrogen::FortGameStateAthena_OnClientPawnLoaded: Player [%s] has successfully respawned, setting them up in a vehicle.", PhaseIndex) : -1;
    NitrogenBeginPlay = reinterpret_cast<decltype(NitrogenBeginPlay)>(VTable[BeginPlayIndex]);
    NitrogenOnGamePhaseChanged = reinterpret_cast<decltype(NitrogenOnGamePhaseChanged)>(VTable[PhaseIndex]);
    if (NitrogenRespawnInfoOffset > 0)
    {
        NitrogenCalculateRespawnData = reinterpret_cast<decltype(NitrogenCalculateRespawnData)>(VTable[RespawnDataIndex]);
        NitrogenHandleRespawnPlayerAfterDeath = reinterpret_cast<decltype(NitrogenHandleRespawnPlayerAfterDeath)>(VTable[RespawnIndex]);
    }
    // Their execs are the build's shared stubs: each gets a native of its own.
    FindStaticFunction_HandleGameStartCountdownEnd()->SetNativeFunc(&execHandleGameStartCountdownEnd);
    FindStaticFunction_HandleGroupTeleportComplete()->SetNativeFunc(&execHandleGroupTeleportComplete);
    FindStaticFunction_HandlePlayerTeleportComplete()->SetNativeFunc(&execHandlePlayerTeleportComplete);
    // The playlists' mutators are Blueprint children, which share the native class's vtable.
    Hooks::SwapVTable(L"AFortAthenaMutator_Nitrogen::BeginPlay", VTable, BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK));
    Hooks::SwapVTable(L"AFortAthenaMutator_Nitrogen::OnGamePhaseChanged", VTable, PhaseIndex, reinterpret_cast<void*>(&OnGamePhaseChangedHK));
    if (PawnLoadedIndex >= 0)
    {
        NitrogenOnClientPawnLoaded = reinterpret_cast<decltype(NitrogenOnClientPawnLoaded)>(VTable[PawnLoadedIndex]);
        FindStaticFunction_OnNitrogenVehicleDestroyed()->SetNativeFunc(&execOnNitrogenVehicleDestroyed);
        FindStaticFunction_OnNitrogenVehicleDriverChanged()->SetNativeFunc(&execOnNitrogenVehicleRidersChanged);
        FindStaticFunction_OnNitrogenVehiclePlayerExit()->SetNativeFunc(&execOnNitrogenVehicleRidersChanged);
        Hooks::SwapVTable(L"AFortAthenaMutator_Nitrogen::FortGameStateAthena_OnClientPawnLoaded", VTable, PawnLoadedIndex, reinterpret_cast<void*>(&OnClientPawnLoadedHK));
    }
    if (NitrogenRespawnInfoOffset > 0)
    {
        Hooks::SwapVTable(L"AFortAthenaMutator_Nitrogen::FortGameModeAthena_CalculateRespawnData", VTable, RespawnDataIndex, reinterpret_cast<void*>(&CalculateRespawnDataHK));
        Hooks::SwapVTable(L"AFortAthenaMutator_Nitrogen::FortGameModeAthena_HandleRespawnPlayerAfterDeath", VTable, RespawnIndex, reinterpret_cast<void*>(&HandleRespawnPlayerAfterDeathHK));
    }
    if (HasFares())
    {
        ANitrogenTraversePoint::HookVTable();
        UNitrogenPlayerComponent::HookCallSites();
        UNitrogenVehicleComponent::HookVTable();
    }
    if (HasPickups())
    {
        ANitrogenPickup::HookNatives();
        const int32_t DeathIndex = FindPawnDeathBeforeRespawningSlot(0x120);
        const uintptr_t OwnDeath = DeathIndex >= 0 ? Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[DeathIndex])) : 0;
        // 15.10 (0xF80DE0) has a body again: it credits the taxi that hit the pawn and still drops nothing.
        const int32_t DropItems = static_cast<int32_t>(Member_PickupItemsToDropOnDeath.GetOffsetChecked());
        if (OwnDeath && (Finder::IsStubFunction(OwnDeath)
            || (Finder::FunctionStart(OwnDeath) == OwnDeath && !Finder::ReadsMemberAt(OwnDeath, DropItems) && !Finder::ReadsMemberAt(OwnDeath, DropItems + static_cast<int32_t>(sizeof(void*))))))
        {
            NitrogenOnPawnDeathBeforeRespawning = reinterpret_cast<decltype(NitrogenOnPawnDeathBeforeRespawning)>(VTable[DeathIndex]);
            Hooks::SwapVTable(L"AFortAthenaMutator_Nitrogen::AFortGameModeAthena_OnPawnDeathBeforeRespawning", VTable, DeathIndex, reinterpret_cast<void*>(&OnPawnDeathBeforeRespawningHK));
        }
        UE_LOG(LogNitrogen, Log, TEXT("Finder: AFortAthenaMutator_Nitrogen::AFortGameModeAthena_OnPawnDeathBeforeRespawning is slot 0x%X, %s"), DeathIndex, NitrogenOnPawnDeathBeforeRespawning ? TEXT("restored") : TEXT("not restored"));
    }
    UE_LOG(LogNitrogen, Log, TEXT("Finder: AFortAthenaMutator_Nitrogen's match flow is stripped, restored (BeginPlay slot 0x%X, OnGamePhaseChanged slot 0x%X); respawn slots 0x%X and 0x%X, respawn places +0x%X, pawn loaded slot 0x%X"),
        BeginPlayIndex, PhaseIndex, RespawnDataIndex, RespawnIndex, static_cast<int32_t>(NitrogenRespawnInfoOffset), PawnLoadedIndex);
#endif
}
