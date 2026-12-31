#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_MarkerUtilities.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Containers/Array.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortSpecialActorReplicationInfo.h"
#include "FortTeamInfo.h"
#include "GameFramework/Controller.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "Styling/SlateBrush.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortMutatorMarkerUtilities, Log, All);

// The players on the special actor list by this mutator. What Epic's server kept them in isn't in any build on hand.
struct FTopScoringPlayer
{
    FName UniqueID;
    TWeakObjectPtr<AFortPlayerPawn> Pawn;
};
static TArray<FTopScoringPlayer> TopScoringPlayers;
static TWeakObjectPtr<UObject> TopScoringPlayersMutator;

void AFortAthenaMutator_MarkerUtilities::HookNatives()
{
#if WITH_SERVER_CODE
    const bool bAvailable = StaticClass() && Member_NumTopScoringTeamsToShowOnMap.IsAvailable() && Member_TopScoringPlayerSpecialActorTag.IsAvailable();
    UObject* const Default = bAvailable && Natives::AActor_BeginPlayIndex >= 0 ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default)
    {
        return;
    }
    // 15.50: 0xC89CD0, an empty function's exec.
    UFunction* const Function = FindStaticFunction_UpdateRankedTeams();
    if (Function && Finder::ExecRunsStub(Function) && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        Function->SetNativeFunc(&execUpdateRankedTeams);
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    uint8_t* Bind = nullptr;
    int32_t NumBinds = 0;
    for (const auto& [Lea, Taken] : Finder::DecodedAddressesTaken(reinterpret_cast<uintptr_t>(VTable[Natives::AActor_BeginPlayIndex])))
    {
        if (Finder::IsStubFunction(Taken))
        {
            Bind = reinterpret_cast<uint8_t*>(Lea);
            ++NumBinds;
        }
    }
    if (NumBinds != 1)
    {
        UE_LOG(LogFortMutatorMarkerUtilities, Log, TEXT("Finder: AFortAthenaMutator_MarkerUtilities::BeginPlay binds %d stripped functions, not one: the best teams stay off the map"), NumBinds);
        return;
    }
    void (AFortAthenaMutator_MarkerUtilities::*const Callback)(uint8_t, int32_t) = &AFortAthenaMutator_MarkerUtilities::OnTeamScoreUpdated;
    Hooks::RedirectAddress(L"AFortAthenaMutator_MarkerUtilities::BeginPlay -> OnTeamScoreUpdated", Bind, *reinterpret_cast<void* const*>(&Callback));
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_MarkerUtilities::execUpdateRankedTeams)
{
    P_FINISH;
    static_cast<AFortAthenaMutator_MarkerUtilities*>(Context)->UpdateRankedTeams();
}

void AFortAthenaMutator_MarkerUtilities::OnTeamScoreUpdated(uint8_t TeamId, int32_t NewScore)
{
    UpdateRankedTeams();
}

void AFortAthenaMutator_MarkerUtilities::UpdateRankedTeams()
{
#if WITH_SERVER_CODE
    // Stripped in every build on hand; Core's best guess, from what the client's icon code (15.10 0x22951B0) reads: a special
    // actor with TopScoringPlayerSpecialActorTag and the player's state, whose TeamScorePlacement picks the icon and whose
    // TeamScore has to reach that icon's threshold.
    UWorld* const World = GetWorld();
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(World->GetGameState()) : nullptr;
    AFortSpecialActorReplicationInfo* const SpecialActorData = GameState && AFortSpecialActorReplicationInfo::ResolveNatives() ? static_cast<AFortSpecialActorReplicationInfo*>(GameState->SpecialActorData) : nullptr;
    const FGameplayTag Tag = TopScoringPlayerSpecialActorTag;
    if (Role != ROLE_Authority || !SpecialActorData || !Tag.IsValid() || Natives::AFortTeamInfoAthena_CurrentTeamScore <= 0)
    {
        return;
    }
    if (TopScoringPlayersMutator.Get() != reinterpret_cast<UObject*>(this))
    {
        TopScoringPlayersMutator = reinterpret_cast<UObject*>(this);
        TopScoringPlayers.Empty();
    }

    // By the team infos, not the player states: the game mode writes places for teams' player controllers only, so a bot's
    // comes later. Teams with the same score share a place, as the game mode has it.
    const auto GetTeamScore = [](AFortPlayerStateAthena* PlayerState)
    {
        AFortTeamInfo* const Team = PlayerState ? static_cast<AFortTeamInfo*>(PlayerState->PlayerTeam) : nullptr;
        return Team ? *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(Team) + Natives::AFortTeamInfoAthena_CurrentTeamScore) : 0;
    };
    const TArray<APlayerState*>& Players = GameState->PlayerArray;
    TArray<int32_t> Scores;
    for (APlayerState* const Player : Players)
    {
        const int32_t Score = GetTeamScore(Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Player)));
        if (Score > 0 && !Scores.Contains(Score))
        {
            Scores.Add(Score);
        }
    }
    const auto GetPlace = [&Scores](int32_t TeamScore)
    {
        int32_t Place = 1;
        for (const int32_t Score : Scores)
        {
            Place += Score > TeamScore ? 1 : 0;
        }
        return Place;
    };
    if (Member_ReplicatedTeamPlacements.IsAvailable())
    {
        TArray<FMarkerUtilitiesTeamPlacement> Placements;
        for (APlayerState* const Player : Players)
        {
            AFortPlayerStateAthena* const PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Player));
            const int32_t Score = GetTeamScore(PlayerState);
            const int32_t TeamId = Score > 0 ? static_cast<int32_t>(PlayerState->TeamIndex) : 0;
            if (Score > 0 && !Placements.ContainsByPredicate([TeamId](const FMarkerUtilitiesTeamPlacement& Placement) { return Placement.TeamId == TeamId; }))
            {
                Placements.Add({ TeamId, GetPlace(Score) });
            }
        }
        ReplicatedTeamPlacements = Placements;
        ForceNetUpdate();
    }
    const int32_t NumTeams = FMath::RoundToInt(NumTopScoringTeamsToShowOnMap.GetValueAtLevel(0.0f));

    TArray<FTopScoringPlayer> Shown;
    for (APlayerState* const Player : Players)
    {
        AFortPlayerStateAthena* const PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Player));
        const int32_t Score = GetTeamScore(PlayerState);
        AController* const Controller = Score > 0 && GetPlace(Score) <= NumTeams ? PlayerState->GetOwningController() : nullptr;
        AFortPlayerPawn* const Pawn = Controller ? Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
        if (Pawn && !Pawn->IsDead())
        {
            Shown.Add({ FName(*FString::Printf(TEXT("%s_%s"), *Tag.TagName.ToString(), *Pawn->GetName())), Pawn });
        }
    }
    for (const FTopScoringPlayer& Player : TopScoringPlayers)
    {
        if (!Shown.ContainsByPredicate([&Player](const FTopScoringPlayer& Other) { return Other.UniqueID == Player.UniqueID; }))
        {
            SpecialActorData->RemoveActorFromReplicationList(Player.UniqueID);
        }
    }

    const float RepInterval = Member_TopScoringPlayerSpecialActorRepInterval.IsAvailable() ? TopScoringPlayerSpecialActorRepInterval.GetValueAtLevel(0.0f) : 0.0f;
    for (const FTopScoringPlayer& Player : Shown)
    {
        if (TopScoringPlayers.ContainsByPredicate([&Player](const FTopScoringPlayer& Other) { return Other.UniqueID == Player.UniqueID; }))
        {
            continue;
        }
        AFortPlayerPawn* const Pawn = Player.Pawn.Get();
        FSpecialActorInitData InitData;
        InitData.SpecialActorRef = Pawn;
        InitData.UniqueID = Player.UniqueID;
        InitData.CategoryTag = Tag;
        InitData.PlayerState = Pawn->PlayerState;
        InitData.RepInterval = RepInterval > 0.0f ? RepInterval : InitData.RepInterval;
        // The mutator draws its own icons; the map's own for a special actor stay away.
        if (FSlateBrush::HasDrawAs())
        {
            reinterpret_cast<FSlateBrush*>(InitData.MinimapIconBrush)->DrawAs = FSlateBrush::NoDrawType;
            reinterpret_cast<FSlateBrush*>(InitData.CompassIconBrush)->DrawAs = FSlateBrush::NoDrawType;
        }
        SpecialActorData->AddActorToReplicationList(InitData);
        UE_LOG(LogFortMutatorMarkerUtilities, Log, TEXT("UpdateRankedTeams: %s is on every map (%d of the best teams' players, the best %d teams)"), *Pawn->GetName(), Shown.Num(), NumTeams);
    }
    TopScoringPlayers = MoveTemp(Shown);
#endif
}
