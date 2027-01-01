#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_Cobalt.h"
#include "Athena/FortAthenaCustomTimeDilationManager.h"
#include "Athena/Mutators/FortAthenaMutator_PerkSystemMutator.h"
#include "Athena/Mutators/FortAthenaMutator_SynchronizedTeleport.h"
#include "Athena/Mutators/FortAthenaMutatorUtilities.h"
#include "Athena/FortAthenaMapInfo.h"
#include "Athena/FortAthenaSupplyDrop.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Containers/Set.h"
#include "Player/FortControllerComponent_PerkSystem.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "AbilitySystemComponent.h"
#include "Algo/Sort.h"
#include "Components/CapsuleComponent.h"
#include "Engine/CollisionProfile.h"
#include "Athena/FortPoiVolume.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortAthenaMutator_CobaltHighTower.h"
#include "FortAthenaMutator_InventoryOverride_CobaltHighTower.h"
#include "FortKismetLibrary.h"
#include "FortTeamInfo.h"
#include "GameFramework/Character.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItemDefinition.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "Packed.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCobalt, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortCobalt)

// 21.40's bCobaltStarted and RoundTimerHandle: 12.21 keeps the first unreflected (+0x8CA, between bIsCobaltFinished and
// FirstRound) and has no room for the second, so both are kept here, for the one match a server runs. The other handles
// are Core's, for the delays Epic's stripped code waited on.
struct FCobaltMatchState
{
    FWeakObjectPtr Mutator;
    bool bCobaltStarted = false;
    FTimerHandle RoundTimerHandle;
    FTimerHandle TeleportTimerHandle;
    FTimerHandle RoundEndTimerHandle;
    // Core's, for bUseStrictBracketStructure: the teams as the first round drew them.
    TArray<uint8_t> BracketTeams;
};
static FCobaltMatchState CobaltMatchState;

static FCobaltMatchState& MatchStateOf(const AFortAthenaMutator_Cobalt* Mutator)
{
    if (CobaltMatchState.Mutator.Get() != reinterpret_cast<const UObject*>(Mutator))
    {
        CobaltMatchState = FCobaltMatchState();
        CobaltMatchState.Mutator = reinterpret_cast<const UObject*>(Mutator);
    }
    return CobaltMatchState;
}

static float RandomRange(float Min, float Max)
{
    return Min + FMath::FRand() * (Max - Min);
}

template <typename T>
static void SwapElements(TArray<T>& Array, int32_t A, int32_t B)
{
    const T Temp = Array[A];
    Array[A] = Array[B];
    Array[B] = Temp;
}

// How many places on the way in from Location + Direction to Location are ground, not open water.
static int32_t CountGroundOnTheWayIn(UWorld* World, const FVector& Location, const FVector2D& Direction, uint8_t WaterTraceType)
{
    int32_t NumGround = 0;
    for (float Part : { 1.0f, 0.75f, 0.5f, 0.25f })
    {
        const FVector Top(Location.X + Direction.X * Part, Location.Y + Direction.Y * Part, Location.Z + 20000.0f);
        const FVector Bottom(Top.X, Top.Y, Location.Z - 30000.0f);
        UObject* const Context = reinterpret_cast<UObject*>(World);
        FVector Ground;
        FVector Surface;
        // A water body doesn't block the first trace, which goes on to its bed.
        if (UKismetSystemLibrary::LineTraceSingle(Context, Top, Bottom, 0, false, false, Ground)
            && (!UKismetSystemLibrary::LineTraceSingle(Context, Top, Bottom, WaterTraceType, false, false, Surface) || Surface.Z <= Ground.Z + 1.0f))
        {
            ++NumGround;
        }
    }
    return NumGround;
}

// Which side of a fight's shield the first team comes in on, the second opposite. How Epic picks it isn't in the build;
// Core's is random. At the Lighthouse (14.60) that put a team over the open sea: a bot that landed in the water has no
// navmesh there and stood until the storm took it (CoreV2 #1247). So of a few directions from a random start, the one that
// gives the worse off team the most ground on its way in. Without the Water plugin (before 13.00) it stays random.
static FVector2D PickEntryDirection(UWorld* World, const FVector& Location, float Distance)
{
    static constexpr int32_t NumDirections = 8;
    const uint8_t WaterTraceType = AFortAthenaMapInfo::GetWaterTraceType();
    const float Start = RandomRange(0.0f, 2.0f * 3.1415926535897932f);
    FVector2D Best(FMath::Cos(Start) * Distance, FMath::Sin(Start) * Distance);
    if (WaterTraceType == UCollisionProfile::TraceTypeQuery_MAX)
    {
        return Best;
    }
    int32_t BestGround = -1;
    for (int32_t Index = 0; Index < NumDirections; ++Index)
    {
        // Half a turn holds them all: the other half swaps the two teams, which the random start already does.
        const float Angle = Start + 3.1415926535897932f * static_cast<float>(Index) / static_cast<float>(NumDirections);
        const FVector2D Direction(FMath::Cos(Angle) * Distance, FMath::Sin(Angle) * Distance);
        const int32_t NumGround = FMath::Min(CountGroundOnTheWayIn(World, Location, Direction, WaterTraceType),
            CountGroundOnTheWayIn(World, Location, FVector2D(-Direction.X, -Direction.Y), WaterTraceType));
        if (NumGround > BestGround)
        {
            BestGround = NumGround;
            Best = Direction;
        }
    }
    return Best;
}

// Core's: the rounds a bracket of NumTeams needs to leave one team (byes for an odd count).
static int32_t RoundsToDecide(int32_t NumTeams)
{
    int32_t Rounds = 1;
    while ((1 << Rounds) < NumTeams)
    {
        ++Rounds;
    }
    return Rounds;
}

// The base's OnGamePhaseChanged (AFortAthenaMutator_GameModeBase's slot), which the restored override calls first.
static void (*OnGamePhaseChangedSuper)(AFortAthenaMutator_Cobalt* This, uint8_t NewPhase) = nullptr;

static void EliminateLosers(AFortAthenaMutator_Cobalt* Mutator, const TArray<uint8_t>& Losers);
static void FinishCobalt(AFortAthenaMutator_Cobalt* Mutator, uint8_t WinningTeam);
static void DestroyStormShields(AFortAthenaMutator_Cobalt* Mutator);

bool AAthenaCobaltStormShield::IsAvailable()
{
    // CachedShrinkLocation is the 0x10 between CachedMutator and ShrinkTimerHandle (12.21 +0x4C8, +0x4E0).
    // bStormShieldActive is the byte after AFortMissionStormShield, ahead of the first reflected member.
    return StaticClass() && Member_CachedMutator.IsAvailable() && Member_ShrinkTimerHandle.IsAvailable() && Member_ClientStormShieldShrinkTimerValue.IsAvailable()
        && Member_ShrinkTimerHandle.GetOffsetChecked() - Member_CachedMutator.GetOffsetChecked() == 0x18 && FindStaticFunction_StormShieldShrinkTimerComplete()
        && AFortMissionStormShield::StaticClass() && AFortMissionStormShield::StaticClass()->GetPropertiesSize() < Member_CachedMutator.GetOffsetChecked();
}

FVector& AAthenaCobaltStormShield::GetCachedShrinkLocation() const
{
    return *reinterpret_cast<FVector*>(reinterpret_cast<uint8_t*>(const_cast<AAthenaCobaltStormShield*>(this)) + Member_CachedMutator.GetOffsetChecked() + sizeof(void*));
}

void AAthenaCobaltStormShield::SetCobaltStormShieldActive(bool bInStormShieldActive)
{
    uint8_t& Flags = *(reinterpret_cast<uint8_t*>(this) + AFortMissionStormShield::StaticClass()->GetPropertiesSize());
    Flags = bInStormShieldActive ? static_cast<uint8_t>(Flags | 1) : static_cast<uint8_t>(Flags & ~1);
}

void AAthenaCobaltStormShield::StormShieldShrinkTimerComplete()
{
    Reflection::FParams Params(StaticFunction_StormShieldShrinkTimerComplete(), true);
    Params.Call(this);
}

AFortAthenaMutator_Cobalt* AFortAthenaMutator_Cobalt::GetCurrent(const UObject* WorldContextObject)
{
    const TArray<AActor*> Mutators = WorldContextObject && IsAvailable() ? UGameplayStatics::GetAllActorsOfClass(WorldContextObject, StaticClass()) : TArray<AActor*>();
    return Mutators.Num() > 0 ? static_cast<AFortAthenaMutator_Cobalt*>(reinterpret_cast<UObject*>(Mutators[0])) : nullptr;
}

bool AFortAthenaMutator_Cobalt::IsAvailable()
{
    static const bool bAvailable = []
    {
        return StaticClass() && AAthenaCobaltStormShield::IsAvailable() && FTaggedPOI::StaticStruct() && FCobaltCombatStormShieldDataEntry::StaticStruct()
            && FCobaltCombatStormShieldArray::StaticStruct() && Member_POIList.IsAvailable() && Member_CombatStormShieldArray.IsAvailable() && Member_ActiveRound.IsAvailable()
            && Member_FirstRound.IsAvailable() && Member_TeamWinners.IsAvailable() && Member_TeamLosers.IsAvailable() && Member_StormShieldClass.IsAvailable()
            && Member_RoundDuration.IsAvailable() && Member_bIsCobaltFinished.IsAvailable() && Member_bTeleportComplete.IsAvailable()
            && Member_HeightOfSpawnIntoNewStormShield.IsAvailable() && AFortMissionStormShield::FindStaticFunction_InitializeRadiusValue()
            && AFortMissionStormShield::FindStaticFunction_DestroyStormShield()
            && (Member_StormShieldRadius.IsAvailable() || (Member_StormShieldRadiusMultiplierPerPlayer.IsAvailable() && Member_StormShieldMinRadiusMultiplier.IsAvailable()));
    }();
    return bAvailable;
}

int32_t AFortAthenaMutator_Cobalt::GetFinalRoundIndex() const
{
    // 12.21 0x19B8290: (int)(log(NumOfTeams) / ln 2 - 1), NumOfTeams being what BeginPlay (0x19AC8D0) cached from the
    // playlist's MaxTeamCount (unreflected, +0x340), so the playlist is read here: 16 squads, rounds 0 to 3.
    AFortGameStateAthena* GameState = GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState())) : nullptr;
    UFortPlaylistAthena* Playlist = GameState && UFortPlaylistAthena::HasTeamSizes() ? GameState->GetCurrentPlaylist() : nullptr;
    const int32_t NumOfTeams = Playlist ? Playlist->MaxTeamCount : 0;
    int32_t Log2 = 0;
    while ((2 << Log2) <= NumOfTeams)
    {
        ++Log2;
    }
    return FMath::Max(Log2 - 1, 0);
}

TArray<AFortPlayerStateAthena*> AFortAthenaMutator_Cobalt::GetPlayerStatesForTeam(uint8_t Team) const
{
    TArray<AFortPlayerStateAthena*> States;
    AGameStateBase* GameState = GetWorld() ? GetWorld()->GetGameState() : nullptr;
    if (!GameState)
    {
        return States;
    }
    for (APlayerState* State : static_cast<TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(State));
        if (AthenaState && static_cast<uint8_t>(AthenaState->TeamIndex) == Team && AthenaState->GetOwningController())
        {
            States.Add(AthenaState);
        }
    }
    return States;
}

AAthenaCobaltStormShield* AFortAthenaMutator_Cobalt::GetStormShieldForTeam(uint8_t Team) const
{
    TStructArray<FCobaltCombatStormShieldDataEntry>& Entries = static_cast<FCobaltCombatStormShieldArray&>(CombatStormShieldArray).Entries;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        FCobaltCombatStormShieldDataEntry& Entry = Entries[Index];
        if (static_cast<int8_t>(Entry.RoundIndex) == ActiveRound && Entry.bStormShieldActive && static_cast<TArray<uint8_t>&>(Entry.Teams).Contains(Team))
        {
            return Cast<AAthenaCobaltStormShield>(reinterpret_cast<UObject*>(static_cast<AActor*>(Entry.StormShieldActor)));
        }
    }
    return nullptr;
}

float AFortAthenaMutator_Cobalt::GetStormShieldRadiusForTeams(const TArray<uint8_t>& FightTeams) const
{
    if (Member_StormShieldRadius.IsAvailable())
    {
        return static_cast<const FScalableFloat&>(StormShieldRadius).GetValueAtLevel(0.0f);
    }
    // 13.00's setup is stripped like 12.21's, so its use of the two is a best guess: the per-player radius for every
    // player of the fight's teams, and never under StormShieldMinRadiusMultiplier of a full fight's (two full teams).
    const float PerPlayer = static_cast<const FScalableFloat&>(StormShieldRadiusMultiplierPerPlayer).GetValueAtLevel(0.0f);
    const float MinMultiplier = static_cast<const FScalableFloat&>(StormShieldMinRadiusMultiplier).GetValueAtLevel(0.0f);
    int32_t NumPlayers = 0;
    for (uint8_t Team : FightTeams)
    {
        NumPlayers += GetPlayerStatesForTeam(Team).Num();
    }
    AFortGameStateAthena* GameState = GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState())) : nullptr;
    UFortPlaylistAthena* Playlist = GameState && UFortPlaylistAthena::HasTeamSizes() ? GameState->GetCurrentPlaylist() : nullptr;
    const int32_t FullFight = 2 * FMath::Max(Playlist ? static_cast<int32_t>(Playlist->MaxTeamSize) : 1, 1);
    return FMath::Max(PerPlayer * NumPlayers, MinMultiplier * PerPlayer * FullFight);
}

FVector AFortAthenaMutator_Cobalt::KeepInsideWalls(const FVector& Middle, const FVector& Place) const
{
#if WITH_SERVER_CODE
    // 14.40's Helicarrier stands in a box of blocking volumes (Apollo_BR_Boundary; 14.60 BlockingVolume6 and 15 to 17), solid,
    // 12000 thick and nearer than the shield's radius: 13275 west of the POI, 20133 east, 17925 south, 22192 north. A team that
    // came in behind one fell into the sea and died in the storm, and TeleportTo refused a place inside one (#1247). Traced
    // at the height a round's players come in from, over all terrain, as the pawn's capsule collides; the engine's Pawn
    // profile for a capsule whose responses are its own (Custom).
    static const FName Profile = []()
    {
        const ACharacter* const Default = AFortPlayerPawnAthena::StaticClass() ? reinterpret_cast<const ACharacter*>(AFortPlayerPawnAthena::StaticClass()->GetDefaultObject()) : nullptr;
        const UCapsuleComponent* const Capsule = Default ? static_cast<UCapsuleComponent*>(Default->CapsuleComponent) : nullptr;
        return Capsule ? Capsule->GetCollisionProfileName() : FName();
    }();
    const float Height = FMath::Max(static_cast<const FScalableFloat&>(HeightOfSpawnIntoNewStormShield).GetValueAtLevel(0.0f), Place.Z);
    const FVector Start(Middle.X, Middle.Y, Height);
    FVector Wall;
    UObject* const Self = const_cast<UObject*>(reinterpret_cast<const UObject*>(this));
    const FVector End(Place.X, Place.Y, Height);
    if (!(!Profile.IsNone() && UKismetSystemLibrary::LineTraceSingleByProfile(Self, Start, End, Profile, false, Wall))
        && !UKismetSystemLibrary::LineTraceSingleByProfile(Self, Start, End, FName(L"Pawn"), false, Wall))
    {
        return Place;
    }
    const FVector ToPlace(Place.X - Middle.X, Place.Y - Middle.Y, 0.0f);
    const float ToWall = FVector(Wall.X - Middle.X, Wall.Y - Middle.Y, 0.0f).Size();
    // Room for a team side by side (TeleportPlayersToStormShields).
    const float Part = FMath::Max(ToWall - 1500.0f, ToWall * 0.5f) / FMath::Max(ToPlace.Size(), 1.0f);
    return FVector(Middle.X + ToPlace.X * Part, Middle.Y + ToPlace.Y * Part, Place.Z);
#else
    return Place;
#endif
}

// Core's: the teams still in the bracket that have a player state, in team order.
static TArray<uint8_t> GetAdvancingTeams(const AFortAthenaMutator_Cobalt* Mutator)
{
    TArray<uint8_t> Teams;
    AGameStateBase* GameState = Mutator->GetWorld() ? Mutator->GetWorld()->GetGameState() : nullptr;
    const uint8_t FirstTeam = EFortTeam::GetHumanPvP_Team1();
    const TArray<uint8_t>& Losers = Mutator->TeamLosers;
    for (APlayerState* State : GameState ? static_cast<TArray<APlayerState*>&>(GameState->PlayerArray) : TArray<APlayerState*>())
    {
        AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(State));
        const uint8_t Team = AthenaState ? static_cast<uint8_t>(AthenaState->TeamIndex) : 0;
        if (AthenaState && Team >= FirstTeam && AthenaState->GetOwningController() && !Losers.Contains(Team) && !Teams.Contains(Team))
        {
            Teams.Add(Team);
        }
    }
    return Teams;
}

void AFortAthenaMutator_Cobalt::OnGamePhaseChanged(uint8_t NewPhase)
{
#if WITH_SERVER_CODE
    // Core's choice of moment: Knockout skips the aircraft (bSkipAircraft, StartsWithNoAirCraft), so the game goes from the
    // warmup to the safe zones, and the bracket starts there, once.
    FCobaltMatchState& State = MatchStateOf(this);
    if (NewPhase == static_cast<uint8_t>(EAthenaGamePhase::GetEndGame()) && !bIsFinishedDisplayingRoundEndUI)
    {
        // Core's: the match ended outside a round's end (the other teams left), so no result is up to wait for.
        bIsFinishedDisplayingRoundEndUI = true;
        ForceNetUpdate();
    }
    if (NewPhase < static_cast<uint8_t>(EAthenaGamePhase::GetSafeZones()) || NewPhase >= static_cast<uint8_t>(EAthenaGamePhase::GetEndGame()) || State.bCobaltStarted)
    {
        return;
    }
    TArray<uint8_t> Teams = GetAdvancingTeams(this);
    if (Teams.Num() == 0)
    {
        UE_LOG(LogFortCobalt, Warning, TEXT("Knockout: no team has a player as the safe zones begin, the bracket doesn't start"));
        return;
    }
    State.bCobaltStarted = true;
    if (AFortAthenaMutator_CobaltHighTower* const HighTower = AFortAthenaMutator_CobaltHighTower::IsAvailable() ? Cast<AFortAthenaMutator_CobaltHighTower>(reinterpret_cast<UObject*>(this)) : nullptr)
    {
        HighTower->AllowBuilding();
    }
    // The bracket's first round is the one that leaves one team after the last round: 16 squads start at round 0, 3
    // squads at FinalRound - 1 (one has a bye), so the two teams' round is GetFinalRoundIndex(): the clients' round name
    // is UCobaltWidgetBase::GetRoundNameIndex (12.21 0xFFFF800962132820: RoundNames.Num() + Max(ActiveRound, 0) -
    // GetFinalRoundIndex() - 1), which showed "Invalid Round" for a fifth round from 0 (CoreV2 #1089).
    // The bracket holds the playlist's MaxTeamCount teams (Epic's BeginPlay caches it as NumOfTeams) and never starts
    // below round 0: the clients read ActiveRound as an unsigned byte (12.30 UCobaltRoundStartWidgetBase::
    // HandleUpdateRoundStartWidgetVisibility 0xFFFF800923062260 passes it + 1 to HandleUpdateVsInfo_BP), so round -1 was
    // round 256 on the versus screen (CoreV2 #1120). More teams than that only come from Core's forced
    // bots (a solo player and 63 bots make 17): the smallest bot-only teams over the bracket's size are out before it
    // starts, as the losers of a round are.
    const int32_t FinalRound = GetFinalRoundIndex();
    const int32_t BracketSize = 2 << FinalRound;
    TArray<uint8_t> LeftOut;
    if (Teams.Num() > BracketSize)
    {
        struct FTeamSeat
        {
            uint8_t Team = 0;
            bool bHasHuman = false;
            int32_t Players = 0;
        };
        TArray<FTeamSeat> Seats;
        for (const uint8_t Team : Teams)
        {
            FTeamSeat& Seat = Seats[Seats.AddDefaulted()];
            Seat.Team = Team;
            for (AFortPlayerStateAthena* const PlayerState : GetPlayerStatesForTeam(Team))
            {
                Seat.bHasHuman = Seat.bHasHuman || Cast<APlayerController>(reinterpret_cast<UObject*>(PlayerState->GetOwningController())) != nullptr;
                ++Seat.Players;
            }
        }
        Algo::Sort(Seats, [](const FTeamSeat& A, const FTeamSeat& B)
        {
            if (A.bHasHuman != B.bHasHuman)
            {
                return A.bHasHuman;
            }
            return A.Players != B.Players ? A.Players > B.Players : A.Team < B.Team;
        });
        TArray<uint8_t>& AllLosers = TeamLosers;
        for (int32_t Index = BracketSize; Index < Seats.Num(); ++Index)
        {
            LeftOut.Add(Seats[Index].Team);
            AllLosers.AddUnique(Seats[Index].Team);
            Teams.RemoveSingle(Seats[Index].Team);
        }
        UE_LOG(LogFortCobalt, Log, TEXT("Knockout: %d teams for a bracket of %d, %d bot team(s) left out"), Seats.Num(), BracketSize, LeftOut.Num());
    }
    FirstRound = static_cast<int8_t>(FMath::Max(FinalRound - RoundsToDecide(Teams.Num()) + 1, 0));
    ActiveRound = FirstRound;
    bIsCobaltFinished = false;
    UE_LOG(LogFortCobalt, Log, TEXT("Knockout: %d teams, rounds %d to %d (the final)"), Teams.Num(), static_cast<int32_t>(FirstRound), FinalRound);
    SetupStormShieldsForNextRound_Bracket();
    if (LeftOut.Num() > 0 && GetWorld())
    {
        // After the phase's restart of every player (see the first round's drop), so the kill isn't undone.
        const FWeakObjectPtr WeakThis(reinterpret_cast<UObject*>(this));
        GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis, LeftOut]()
        {
            if (AFortAthenaMutator_Cobalt* Mutator = reinterpret_cast<AFortAthenaMutator_Cobalt*>(WeakThis.Get()))
            {
                EliminateLosers(Mutator, LeftOut);
            }
        }));
    }
#endif
}

void AFortAthenaMutator_Cobalt::SetupStormShieldsForNextRound_Bracket()
{
#if WITH_SERVER_CODE
    UWorld* World = GetWorld();
    UClass* ShieldClass = StormShieldClass;
    if (!World || !ShieldClass)
    {
        return;
    }
    TArray<uint8_t> Teams = GetAdvancingTeams(this);
    // Core's: the pairs are drawn at random. With bUseStrictBracketStructure (14.10+) only the first round's are; from then on
    // the winners of two neighbouring fights meet, as the clients' bracket shows.
    TArray<uint8_t>& BracketTeams = MatchStateOf(this).BracketTeams;
    if (UsesStrictBracketStructure() && BracketTeams.Num() > 0)
    {
        TArray<uint8_t> Ordered = BracketTeams;
        Ordered.RemoveAll([&Teams](uint8_t Team) { return !Teams.Contains(Team); });
        for (const uint8_t Team : Teams)
        {
            Ordered.AddUnique(Team);
        }
        Teams = Ordered;
    }
    else
    {
        for (int32_t Index = Teams.Num() - 1; Index > 0; --Index)
        {
            SwapElements(Teams, Index, FMath::RandHelper(Index + 1));
        }
        BracketTeams = Teams;
    }
    const int32_t NumFights = (Teams.Num() + 1) / 2;

    // The POIs: enabled, on this map, and at least MinimumDistanceBetweenPOIs apart (21.40's RemoveOverlappingPOIs), with
    // closer ones taken only when there aren't enough.
    TStructArray<FTaggedPOI>& POIs = POIList;
    TArray<int32_t> Candidates;
    TArray<FVector> CandidateLocations;
    for (int32_t Index = 0; Index < POIs.Num(); ++Index)
    {
        FVector Location;
        const FTaggedPOI& POI = POIs[Index];
        if (static_cast<const FScalableFloat&>(POI.Enabled).GetValueAtLevel(0.0f) > 0.0f && AFortPoiVolume::FindTaggedLocation(World, POI.POITag, Location))
        {
            Candidates.Add(Index);
            CandidateLocations.Add(Location + static_cast<FVector>(POI.SpawnOffset));
        }
    }
    for (int32_t Index = Candidates.Num() - 1; Index > 0; --Index)
    {
        const int32_t Other = FMath::RandHelper(Index + 1);
        SwapElements(Candidates, Index, Other);
        SwapElements(CandidateLocations, Index, Other);
    }
    const float MinDistance = static_cast<const FScalableFloat&>(MinimumDistanceBetweenPOIs).GetValueAtLevel(0.0f);
    TArray<int32_t> Chosen;
    for (int32_t Pass = 0; Pass < 2 && Chosen.Num() < NumFights; ++Pass)
    {
        for (int32_t Index = 0; Index < Candidates.Num() && Chosen.Num() < NumFights; ++Index)
        {
            bool bFar = !Chosen.Contains(Index);
            for (int32_t Taken : Chosen)
            {
                bFar = bFar && (Pass > 0 || FVector::Dist(CandidateLocations[Index], CandidateLocations[Taken]) >= MinDistance);
            }
            if (bFar)
            {
                Chosen.Add(Index);
            }
        }
    }
    if (Chosen.Num() < NumFights)
    {
        UE_LOG(LogFortCobalt, Warning, TEXT("Knockout: %d of the %d POIs are on this map, %d fights need one each; the round doesn't start"), Candidates.Num(), POIs.Num(), NumFights);
        return;
    }

    const float RespawnRatio = static_cast<const FScalableFloat&>(RadiusRatioForRespawn).GetValueAtLevel(0.0f);
    const float MinOffset = static_cast<const FScalableFloat&>(StormShieldShrinkLocationMinOffset).GetValueAtLevel(0.0f);
    const float MaxOffset = static_cast<const FScalableFloat&>(StormShieldShrinkLocationMaxOffset).GetValueAtLevel(0.0f);
    FCobaltCombatStormShieldArray& Array = CombatStormShieldArray;
    TStructArray<FCobaltCombatStormShieldDataEntry>& Entries = Array.Entries;
    // A Cobalt shield isn't always relevant (its constructor clears AFortMissionStormShield's bAlwaysRelevant, 14.60 0x1FBE070) and
    // CobaltStormShield_C is culled at 35000, but Marvel Knockout's players come in at 30000 (12.30's: 13500), 0.8 of a
    // radius of 30720 to 40960 out: their own storm didn't exist on their client until well into the drop (#1247). Core's: the
    // class reaches the highest entry point. On the default object, since UFortReplicationGraph takes a class's cull distance
    // from there with its first actor (0x2A43130).
    if (AActor* const DefaultShield = reinterpret_cast<AActor*>(ShieldClass->GetDefaultObject()))
    {
        const float EntryHeight = static_cast<const FScalableFloat&>(HeightOfSpawnIntoNewStormShield).GetValueAtLevel(0.0f);
        float ReachSquared = 0.0f;
        for (int32_t Fight = 0; Fight < NumFights; ++Fight)
        {
            TArray<uint8_t> FightTeams;
            for (int32_t Slot = Fight * 2; Slot < FMath::Min(Fight * 2 + 2, Teams.Num()); ++Slot)
            {
                FightTeams.Add(Teams[Slot]);
            }
            const float EntryRadius = GetStormShieldRadiusForTeams(FightTeams) * RespawnRatio;
            ReachSquared = FMath::Max(ReachSquared, FMath::Square(EntryRadius) + FMath::Square(EntryHeight - CandidateLocations[Chosen[Fight]].Z));
        }
        const float CullDistanceSquared = DefaultShield->NetCullDistanceSquared;
        if (CullDistanceSquared > 0.0f && CullDistanceSquared < ReachSquared)
        {
            UE_LOG(LogFortCobalt, Log, TEXT("Knockout: the storm shields are seen from %.0f, not %.0f"), FMath::Sqrt(ReachSquared), FMath::Sqrt(CullDistanceSquared));
            DefaultShield->NetCullDistanceSquared = ReachSquared;
        }
    }
    for (int32_t Fight = 0; Fight < NumFights; ++Fight)
    {
        const FTaggedPOI& POI = POIs[Candidates[Chosen[Fight]]];
        const FVector Location = CandidateLocations[Chosen[Fight]];
        TArray<uint8_t> FightTeams;
        for (int32_t Slot = Fight * 2; Slot < FMath::Min(Fight * 2 + 2, Teams.Num()); ++Slot)
        {
            FightTeams.Add(Teams[Slot]);
        }
        const float Radius = GetStormShieldRadiusForTeams(FightTeams);

        FActorSpawnParameters SpawnParameters;
        SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        FTransform SpawnTransform;
        SpawnTransform.SetLocation(Location);
        AAthenaCobaltStormShield* Shield = Cast<AAthenaCobaltStormShield>(World->SpawnActor(ShieldClass, &SpawnTransform, SpawnParameters));
        if (!Shield)
        {
            UE_LOG(LogFortCobalt, Warning, TEXT("Knockout: %s wasn't spawned at %s"), *ShieldClass->GetName(), *POI.POITag.TagName.ToString());
            continue;
        }
        Shield->CachedMutator = this;
        // Where the shield shrinks to: one of the POI's AvailableShrinkLocations, else a random offset from its middle.
        const TArray<FVector2D>& ShrinkLocations = POI.AvailableShrinkLocations;
        FVector ShrinkLocation = Location;
        if (static_cast<const FScalableFloat&>(POI.SelectFromAvailableShrinkLocation).GetValueAtLevel(0.0f) > 0.0f && ShrinkLocations.Num() > 0)
        {
            const FVector2D& Picked = ShrinkLocations[FMath::RandHelper(ShrinkLocations.Num())];
            ShrinkLocation = FVector(Picked.X, Picked.Y, Location.Z);
        }
        else
        {
            const float Angle = RandomRange(0.0f, 2.0f * 3.1415926535897932f);
            const float Distance = RandomRange(MinOffset, FMath::Max(MinOffset, MaxOffset));
            ShrinkLocation = Location + FVector(FMath::Cos(Angle) * Distance, FMath::Sin(Angle) * Distance, 0.0f);
        }
        Shield->GetCachedShrinkLocation() = ShrinkLocation;
        Reflection::FParams RadiusParams(AFortMissionStormShield::StaticFunction_InitializeRadiusValue(), true);
        RadiusParams.Set(L"InRadius", Radius);
        RadiusParams.Call(Shield);
        Shield->SetCobaltStormShieldActive(true);

        // The two teams come in on opposite sides of the shield (Core's: RadiusRatioForRespawn of its radius out).
        const FVector2D Direction = PickEntryDirection(World, Location, Radius * RespawnRatio);

        FCobaltCombatStormShieldDataEntry& Entry = Entries.AddDefaulted();
        TArray<uint8_t>& EntryTeams = Entry.Teams;
        TArray<int32_t>& Scores = Entry.TeamScores;
        TArray<float>& DamageDealt = Entry.TotalDamageDealt;
        TArray<float>& DamageTaken = Entry.TotalDamageTaken;
        for (int32_t Slot = Fight * 2; Slot < FMath::Min(Fight * 2 + 2, Teams.Num()); ++Slot)
        {
            EntryTeams.Add(Teams[Slot]);
            Scores.Add(0);
            DamageDealt.Add(0.0f);
            DamageTaken.Add(0.0f);
        }
        Entry.bStormShieldActive = true;
        Entry.StormShieldActor = reinterpret_cast<AActor*>(Shield);
        Entry.StormShieldPOILocation = Location;
        Entry.POITag = POI.POITag;
        Entry.RoundIndex = ActiveRound;
        const FVector Team0Point = KeepInsideWalls(Location, Location + FVector(Direction.X, Direction.Y, 0.0f));
        const FVector Team1Point = KeepInsideWalls(Location, Location - FVector(Direction.X, Direction.Y, 0.0f));
        Entry.Team0RespawnPoint = FVector2D(Team0Point.X, Team0Point.Y);
        Entry.Team1RespawnPoint = FVector2D(Team1Point.X, Team1Point.Y);
        Array.MarkItemDirty(Entry);
        if (EntryTeams.Num() > 1)
        {
            UE_LOG(LogFortCobalt, Log, TEXT("Knockout: round %d, teams %d and %d fight at %s (%.0f, %.0f, %.0f), radius %.0f; they come in at (%.0f, %.0f) and (%.0f, %.0f)"), static_cast<int32_t>(ActiveRound),
                static_cast<int32_t>(EntryTeams[0]), static_cast<int32_t>(EntryTeams[1]), *POI.POITag.TagName.ToString(), Location.X, Location.Y, Location.Z, Radius, Team0Point.X, Team0Point.Y, Team1Point.X,
                Team1Point.Y);
        }
        else
        {
            UE_LOG(LogFortCobalt, Log, TEXT("Knockout: round %d, team %d has a bye at %s (%.0f, %.0f, %.0f), radius %.0f"), static_cast<int32_t>(ActiveRound),
                static_cast<int32_t>(EntryTeams[0]), *POI.POITag.TagName.ToString(), Location.X, Location.Y, Location.Z, Radius);
        }
    }
    // Marvel Knockout's Helicarrier (its POI: Coral Cove's tag, a SpawnOffset off the island, the deck at 21120). The intact
    // CalculateRespawnData (14.60 0x21BB2F0) finds no place of the island there and AdjustLocationToValidHeight (0x21B1F30)
    // falls back to RespawnFallbackHeight, 15000, under the deck: who was eliminated fell into the sea below it and the fight
    // had no opponents left (#1247). Core's: such a round falls back to the height its players came in from.
    if (const AFortAthenaMutator_Cobalt* const Defaults = HasRespawnFallbackHeight() ? reinterpret_cast<const AFortAthenaMutator_Cobalt*>(reinterpret_cast<UObject*>(this)->GetClass()->GetDefaultObject()) : nullptr)
    {
        float FallbackHeight = static_cast<float>(Defaults->RespawnFallbackHeight);
        for (int32_t Fight = 0; Fight < NumFights; ++Fight)
        {
            if (CandidateLocations[Chosen[Fight]].Z > static_cast<float>(Defaults->RespawnFallbackHeight))
            {
                FallbackHeight = FMath::Max(FallbackHeight, static_cast<const FScalableFloat&>(HeightOfSpawnIntoNewStormShield).GetValueAtLevel(0.0f));
            }
        }
        if (static_cast<float>(RespawnFallbackHeight) != FallbackHeight)
        {
            RespawnFallbackHeight = FallbackHeight;
            UE_LOG(LogFortCobalt, Log, TEXT("Knockout: round %d, a respawn off the island comes in from %.0f"), static_cast<int32_t>(ActiveRound), FallbackHeight);
        }
    }
    const bool bFirstRound = ActiveRound == FirstRound;
    bTeleportComplete = false;
    bRoundStartWidgetSequenceRunning = true;
    ForceNetUpdate();

    // Knockout's CobaltPerkSystemMutator (MaxPerksToUnlock 4, one per bracket round) has no trigger left in the build:
    // SpyRumble's UnlockPerk (0xFFFF80095F174CD0, at its bus phase) is the only caller of the perk mutator's, and Knockout
    // has neither SpyRumble nor a bus (CoreV2 #1077). Best guess at Epic's site: one perk for every player as each round's
    // versus screen begins, the first round's rolling the perks.
    UClass* const PerkMutatorClass = AFortAthenaMutator_PerkSystemMutator::StaticClass();
    for (AActor* const PerkMutator : PerkMutatorClass ? UGameplayStatics::GetAllActorsOfClass(this, PerkMutatorClass) : TArray<AActor*>())
    {
        static_cast<AFortAthenaMutator_PerkSystemMutator*>(reinterpret_cast<UObject*>(PerkMutator))->UnlockPerk(1, true, bFirstRound);
    }

    // Core's: the clients' versus screen (MinimumVersusScreenDuration) plays before the round, which 21.40's
    // AFortAthenaMutator_SynchronizedTeleport holds until every client has loaded (12.21 has no such state reflected).
    // The first round's players are on the spawn island, which no shield covers: the Cobalt safe zone override (slot
    // 256, 0xFFFF80095F0E2840) counts a pawn inside only within an active shield, so the island was all storm and open
    // to fights for the whole versus screen (CoreV2 #1078). They skydive into their fights at once and the screen plays
    // over the drop. Later rounds wait behind it in the last round's shields, which stay up until then.
    // The first round is set up from the phase's broadcast inside AFortGameModeAthena::SkipAircraft, which restarts every
    // player as soon as the broadcast returns: FinishRestartPlayer (12.21 0xFFFF80095EF88860 -> AGameModeBase's) possesses
    // the same pawn again, and the possession's Restart sets the default movement mode on the server and, through
    // ClientRestart, on the client. A skydive begun here was undone at once and the player fell from the sky (CoreV2 #1076:
    // "Possess" of the same pawn 3 ms after the teleport, server mode Falling). So the drop runs on the timer manager's
    // next tick, after the restart.
    // bTeleportComplete is set only when the versus screen's time is up, for the first round too (best guess at Epic's
    // order: 21.40 keeps a MinimumVersusScreenDurationTimerHandle and bMinimumVersusScreenDurationTimerActive beside it,
    // the server body is stripped). Its OnRep is the clients' only
    // hide of the versus screen (12.30 OnRep_TeleportComplete 0xFFFF80091FFD8BD0 broadcasts OnUpdateVsDisplayVisibility
    // with !bTeleportComplete), and LTMCobaltRoundStartWidget plays its Intro only once the round info's perk intro has
    // finished (Round0Intro, a 5 s Delay, Round0Outro, then OnPerkIntroFinished): set at the first round's drop, the hide
    // came 0.2 s after the show, before the Intro, so the screen came up after its hide and stayed (CoreV2 #1120).
    const FWeakObjectPtr WeakThis(reinterpret_cast<UObject*>(this));
    // Marvel Knockout's players wait over their fight in every round, so they go there before the versus screen's time.
    const bool bTeleportFirst = bFirstRound || GetHoldingTeleportMutator() != nullptr;
    if (bTeleportFirst)
    {
        World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis, bFirstRound]()
        {
            if (AFortAthenaMutator_Cobalt* Mutator = reinterpret_cast<AFortAthenaMutator_Cobalt*>(WeakThis.Get()))
            {
                if (!bFirstRound)
                {
                    DestroyStormShields(Mutator);
                }
                Mutator->TeleportPlayersToStormShields();
            }
        }));
    }
    const float Delay = FMath::Max(static_cast<const FScalableFloat&>(MinimumVersusScreenDuration).GetValueAtLevel(0.0f), 0.1f);
    // The screen has no way out but bTeleportComplete's OnRep, so it is shown only where the players are held for its time and
    // that time spans many net updates (6 s in 14.10's and 14.20's data). Elsewhere they are already dropping behind it.
    if (GetHoldingTeleportMutator() && Delay >= 1.0f)
    {
        UpdateWidgetRoundData();
    }
    World->GetTimerManager().SetTimer(MatchStateOf(this).TeleportTimerHandle, FTimerDelegate::CreateLambda([WeakThis, bTeleportFirst]()
    {
        if (AFortAthenaMutator_Cobalt* Mutator = reinterpret_cast<AFortAthenaMutator_Cobalt*>(WeakThis.Get()))
        {
            if (!bTeleportFirst)
            {
                DestroyStormShields(Mutator);
                Mutator->TeleportPlayersToStormShields();
            }
            if (AFortAthenaMutator_SynchronizedTeleport* const Teleport = Mutator->GetHoldingTeleportMutator())
            {
                const int32_t Released = Teleport->ReleasePlayersInStasis();
                UE_LOG(LogFortCobalt, Log, TEXT("Knockout: round %d, %d players let go"), static_cast<int32_t>(Mutator->ActiveRound), Released);
            }
            Mutator->bTeleportComplete = true;
            Mutator->CloseWidgetRoundData();
            Mutator->bRoundStartWidgetSequenceRunning = false;
            Mutator->ForceNetUpdate();
            Mutator->BeginRoundTimer();
        }
    }), Delay, false);
#endif
}

// Best guess at Epic's moment: the code that filled it is stripped, and the screen it shows is the one bTeleportComplete's
// OnRep hides, so it goes out in the net update that clears bTeleportComplete.
void AFortAthenaMutator_Cobalt::UpdateWidgetRoundData()
{
#if WITH_SERVER_CODE
    if (!Member_WidgetRoundData.IsAvailable() || !FCobaltWidgetRoundData::StaticStruct() || !FCobaltWidgetMatchData::StaticStruct())
    {
        return;
    }
    FCobaltWidgetRoundData& RoundData = WidgetRoundData;
    RoundData.RoundNumber = ActiveRound;
    RoundData.FirstRound = FirstRound;
    // Empty in the first round. The clients' GetWinningTeam (14.20 0x21641B0) looks up the round before RoundNumber here.
    TArray<uint8_t>& PreviousWinners = RoundData.PreviousRoundWinners;
    PreviousWinners.Empty();
    for (const uint8_t Team : static_cast<TArray<uint8_t>&>(TeamWinners))
    {
        PreviousWinners.Add(Team);
    }
    TStructArray<FCobaltWidgetMatchData>& Matches = RoundData.CurrentRoundMatches;
    Matches.Empty();
    TStructArray<FCobaltCombatStormShieldDataEntry>& Entries = static_cast<FCobaltCombatStormShieldArray&>(CombatStormShieldArray).Entries;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        FCobaltCombatStormShieldDataEntry& Entry = Entries[Index];
        if (static_cast<int8_t>(Entry.RoundIndex) != ActiveRound)
        {
            continue;
        }
        FCobaltWidgetMatchData& Match = Matches.AddDefaulted();
        TArray<uint8_t>& MatchTeams = Match.Teams;
        for (const uint8_t Team : static_cast<TArray<uint8_t>&>(Entry.Teams))
        {
            MatchTeams.Add(Team);
        }
        Match.POITag = Entry.POITag;
    }
    UE_LOG(LogFortCobalt, Log, TEXT("Knockout: round %d, the versus screen is up: %d fights, %d winners of the round before (round data %d, bTeleportComplete %d)"),
        static_cast<int32_t>(ActiveRound), Matches.Num(), PreviousWinners.Num(), static_cast<int32_t>(RoundData.RoundNumber), bTeleportComplete ? 1 : 0);
#endif
}

// Core's: a client that gets the round data only now (it joined late, or lost every packet of the screen's time) would show
// the screen with no hide to follow. The OnRep shows nothing for a round past GetFinalRoundIndex (14.20 0x216C090, 14.10
// 0x210FEF0), so the round number leaves the bracket in the same net update that sets bTeleportComplete.
void AFortAthenaMutator_Cobalt::CloseWidgetRoundData()
{
#if WITH_SERVER_CODE
    if (!Member_WidgetRoundData.IsAvailable() || !FCobaltWidgetRoundData::StaticStruct() || static_cast<TStructArray<FCobaltWidgetMatchData>&>(WidgetRoundData.CurrentRoundMatches).Num() == 0)
    {
        return;
    }
    WidgetRoundData.RoundNumber = INT8_MAX;
    UE_LOG(LogFortCobalt, Log, TEXT("Knockout: round %d, the versus screen is down (round data %d, bTeleportComplete %d)"), static_cast<int32_t>(ActiveRound),
        static_cast<int32_t>(WidgetRoundData.RoundNumber), bTeleportComplete ? 1 : 0);
#endif
}

AFortAthenaMutator_SynchronizedTeleport* AFortAthenaMutator_Cobalt::GetHoldingTeleportMutator()
{
    if (!Member_TeleportMutator.IsAvailable() || !AFortAthenaMutator_SynchronizedTeleport::IsAvailable() || !AFortAthenaMutator_CobaltHighTower::IsAvailable()
        || !Cast<AFortAthenaMutator_CobaltHighTower>(reinterpret_cast<UObject*>(this)))
    {
        return nullptr;
    }
    // As in AFortAthenaMutator_Uranium: what sets TeleportMutator is in the stripped server code.
    AFortAthenaMutator_SynchronizedTeleport* Teleport = TeleportMutator;
    if (!Teleport)
    {
        const TArray<AActor*> Mutators = UGameplayStatics::GetAllActorsOfClass(this, AFortAthenaMutator_SynchronizedTeleport::StaticClass());
        Teleport = Mutators.Num() > 0 ? static_cast<AFortAthenaMutator_SynchronizedTeleport*>(reinterpret_cast<UObject*>(Mutators[0])) : nullptr;
        TeleportMutator = Teleport;
    }
    return Teleport;
}

// A player's pawns share the player state's ability system, and SetInsideSafeZone (14.60 0x2B320C0, a pawn's virtual) writes
// Gameplay.InsideSafeZone there, which holds the storm's damage off, only as that pawn goes in or out. The last fight's shield
// goes with the teleport: a body still lying in it was then outside and took the tag from the living pawn, which had been
// inside all along and never got it back. Most who had come back less than 2.8 s before the teleport died of the storm 8 s into
// the round, in the middle of the new shield (CoreV2 #1247). Best guess: the build keeps no code of Epic's for it.
static void DestroyBodiesOf(const AFortPlayerPawnAthena* LivingPawn, const TArray<AActor*>& Pawns)
{
#if WITH_SERVER_CODE
    const UAbilitySystemComponent* const AbilitySystem = LivingPawn->AbilitySystemComponent;
    const APlayerState* const PlayerState = LivingPawn->PlayerState;
    for (AActor* const Actor : Pawns)
    {
        AFortPlayerPawnAthena* const Body = reinterpret_cast<AFortPlayerPawnAthena*>(Actor);
        if (Body == LivingPawn || Actor->IsPendingKill() || !Body->IsDead())
        {
            continue;
        }
        if ((AbilitySystem && static_cast<UAbilitySystemComponent*>(Body->AbilitySystemComponent) == AbilitySystem) || (PlayerState && static_cast<APlayerState*>(Body->PlayerState) == PlayerState))
        {
            static int32_t Logged = 0;
            if (Logged < 20)
            {
                ++Logged;
                UE_LOG(LogFortCobalt, Log, TEXT("Knockout: %s's body %s goes before its shield does"), *LivingPawn->GetName(), *Body->GetName());
            }
            Actor->Destroy();
        }
    }
#endif
}

void AFortAthenaMutator_Cobalt::TeleportPlayersToStormShields()
{
#if WITH_SERVER_CODE
    // Each team's players skydive in over their side of the shield, side by side. A player without a pawn comes back
    // through the respawn, which the intact CalculateRespawnData (slot 0xE7) puts in their fight's shield: the last round's
    // for one who died before ActiveRound changed, as the death stores the place, so theirs is stored anew.
    const float Height = static_cast<const FScalableFloat&>(HeightOfSpawnIntoNewStormShield).GetValueAtLevel(0.0f);
    const float TeamSpacing = static_cast<const FScalableFloat&>(DistanceBetweenPlayersOfSameTeamDuringRespawn).GetValueAtLevel(0.0f);
    float Spacing = TeamSpacing;
    int32_t Teleported = 0;
    // Best guess at Epic's site for the two: no build on hand keeps their caller.
    const bool bResetInventory = ActiveRound != FirstRound && HasInventoryReset() && static_cast<const FScalableFloat&>(ResetPlayerInventoryBetweenRounds).GetValueAtLevel(0.0f) != 0.0f;
    AFortAthenaMutator_InventoryOverride* const LoadoutMutator = ActiveRound != FirstRound
        ? AFortAthenaMutator_InventoryOverride::GetActiveLoadoutMutator(Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld() ? GetWorld()->GetGameState() : nullptr))) : nullptr;
    if (LoadoutMutator)
    {
        // 13.40's Knockout: Shuffle; the first round has the loadout the mutator's BeginPlay picked. Marvel Knockout's next hero.
        if (AFortAthenaMutator_InventoryOverride_CobaltHighTower* const HighTowerLoadouts = AFortAthenaMutator_InventoryOverride::GetHighTowerLoadouts(LoadoutMutator))
        {
            HighTowerLoadouts->ResetInventories();
        }
        else
        {
            LoadoutMutator->SelectRandomLoadoutForAll();
        }
    }
    UClass* const PerkMutatorClass = AFortAthenaMutator_PerkSystemMutator::StaticClass();
    const TArray<AActor*> PerkMutators = PerkMutatorClass ? UGameplayStatics::GetAllActorsOfClass(this, PerkMutatorClass) : TArray<AActor*>();
    AFortAthenaMutator_SynchronizedTeleport* const HoldingTeleport = GetHoldingTeleportMutator();
    // Whoever lives through a round keeps the pawn here, where Epic's respawns it (AFortAthenaMutator_SynchronizedTeleport::
    // HandlePlayerPawnPossessedPostRespawn), so each round starts with what AFortGameModeAthena::RestartPlayer's last step
    // gives a new pawn: the playlist's health and shield mutator's values (Marvel Knockout's: 200 of each, #1247).
    AFortGameStateAthena* const HealthGameState = ActiveRound != FirstRound ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld() ? GetWorld()->GetGameState() : nullptr)) : nullptr;
    const bool bResetHealthAndShield = HealthGameState && HealthGameState->HasActiveHealthAndShieldMutator();
    int32_t Restored = 0;
    TArray<FSynchronizedTeleportPlayer> HeldPlayers;
    const TArray<AActor*> Pawns = HoldingTeleport ? UGameplayStatics::GetAllActorsOfClass(this, AFortPlayerPawnAthena::StaticClass()) : TArray<AActor*>();
    TStructArray<FCobaltCombatStormShieldDataEntry>& Entries = static_cast<FCobaltCombatStormShieldArray&>(CombatStormShieldArray).Entries;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        FCobaltCombatStormShieldDataEntry& Entry = Entries[Index];
        const TArray<uint8_t>& Teams = Entry.Teams;
        if (static_cast<int8_t>(Entry.RoundIndex) != ActiveRound)
        {
            continue;
        }
        const FVector Center = Entry.StormShieldPOILocation;
        for (int32_t Side = 0; Side < Teams.Num(); ++Side)
        {
            const FVector2D Point = Side == 0 ? static_cast<FVector2D>(Entry.Team0RespawnPoint) : static_cast<FVector2D>(Entry.Team1RespawnPoint);
            const FVector ToCenter(Center.X - Point.X, Center.Y - Point.Y, 0.0f);
            const float Yaw = FMath::Atan2(ToCenter.Y, ToCenter.X) * (180.0f / 3.1415926535897932f);
            const float Length = FMath::Max(ToCenter.Size(), 1.0f);
            const FVector Across(-ToCenter.Y / Length, ToCenter.X / Length, 0.0f);
            const TArray<AFortPlayerStateAthena*> States = GetPlayerStatesForTeam(Teams[Side]);
            for (int32_t Member = 0; Member < States.Num(); ++Member)
            {
                AController* Controller = States[Member]->GetOwningController();
                if (bResetInventory)
                {
                    ResetPlayerInventory(Controller);
                }
                // A bot's FreeFalling evaluator knows no storm shield: left alone it falls to a place of the whole island, and all
                // 31 bots of 14.10's Operation: Knockout Duos died outside theirs within 20 s.
                AFortAthenaAIBotController* const Bot = Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(Controller));
                if (Bot && HoldingTeleport && !bResetInventory)
                {
                    // The first hero's powers: a player has them from the warmup, a bot is told of the match's loadout only here.
                    Bot->GivePlaylistLoadout(true);
                }
                if (Bot)
                {
                    Bot->SetCanBeRespawnedOnDeath(RespawnsPlayers());
                    // Core's: Operation: Knockout's weapons are the perks its players pick (UnlockPerk, as the versus screen begins).
                    for (AActor* const PerkMutator : PerkMutators)
                    {
                        UFortControllerComponent_PerkSystem::PickSpyTechForBot(Bot, static_cast<AFortAthenaMutator_PerkSystemMutator*>(reinterpret_cast<UObject*>(PerkMutator)));
                    }
                    Bot->SkydiveIntoStormShield(this);
                }
                AFortPlayerPawnAthena* Pawn = Controller ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
                const bool bWaitsToRespawn = !Pawn || Pawn->IsDead();
                AFortPlayerControllerAthena* const Player = bWaitsToRespawn ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller)) : nullptr;
                if (bWaitsToRespawn && !Player)
                {
                    continue;
                }
                if (bResetHealthAndShield && !bWaitsToRespawn)
                {
                    Restored += HealthGameState->EvaluateHealthAndShieldMutators(Controller) ? 1 : 0;
                }
                // The curve tables of 14.10's Operation: Knockout have no row for the distance, so it is the bare 1 there: a team's
                // third and fourth had no room, TeleportTo refused them and they died where they had stood. No closer than
                // two pawns wide.
                if (const UCapsuleComponent* const Capsule = !bWaitsToRespawn ? reinterpret_cast<ACharacter*>(Pawn)->CapsuleComponent : nullptr)
                {
                    Spacing = FMath::Max(TeamSpacing, Capsule->GetScaledCapsuleRadius() * 4.0f);
                }
                const float Offset = (static_cast<float>(Member) - static_cast<float>(States.Num() - 1) * 0.5f) * Spacing;
                const FVector Location = FVector(Point.X, Point.Y, Height) + Across * Offset;
                const FRotator Rotation(0.0f, Yaw, 0.0f);
                if (Player)
                {
                    if (Player->UpdateRespawnPlace(Location, Rotation))
                    {
                        UE_LOG(LogFortCobalt, Log, TEXT("Knockout: round %d, %s waits to respawn and comes back at (%.0f, %.0f, %.0f)"), static_cast<int32_t>(ActiveRound), *Player->GetName(), Location.X,
                            Location.Y, Location.Z);
                    }
                    continue;
                }
                if (HoldingTeleport)
                {
                    DestroyBodiesOf(Pawn, Pawns);
                    FSynchronizedTeleportPlayer& Held = HeldPlayers[HeldPlayers.AddDefaulted()];
                    Held.FortPlayerState = States[Member];
                    Held.TeleportLocation = Location;
                    Held.TeleportYaw = Yaw;
                    continue;
                }
                if (!reinterpret_cast<AActor*>(Pawn)->TeleportTo(Location, Rotation))
                {
                    UE_LOG(LogFortCobalt, Warning, TEXT("Knockout: %s can't be teleported into its fight"), *Controller->GetName());
                }
                // A player's client learns of a server teleport only from the correction of its next move, a round trip
                // later, while bIsSkydiving replicates with this frame's update: its pawn began the skydive where it
                // stood, under the auto-deploy height, opened the glider at once and glided against the server's skydive
                // until the server's own deploy (CoreV2 #1089; 182 of 218 moves rejected after a round's teleport). The
                // reliable RPC goes out before this frame's property update, so the client is up there first. Epic's
                // 12.21 Knockout respawns its players instead (AFortAthenaMutator_SynchronizedTeleport::
                // HandlePlayerPawnPossessedPostRespawn, 0xFFFF80095F16A650, whose teleport is stripped), as Core's
                // respawns in the air do: a new pawn skydives from its spawn. The teleport and skydive are
                // AFortPlayerPawnAthena::TeleportToSkyDive's (0xFFFF80095F06B950: TeleportTo, then BeginSkydiving(true)).
                if (APlayerController* PlayerController = Cast<APlayerController>(reinterpret_cast<UObject*>(Controller)))
                {
                    PlayerController->ClientSetLocation(Location, Rotation);
                }
                Pawn->BeginSkydiving(true);
                ++Teleported;
            }
        }
    }
    if (HoldingTeleport)
    {
        Teleported = HoldingTeleport->BeginGroupTeleport(HeldPlayers);
    }
    if (bResetHealthAndShield)
    {
        UE_LOG(LogFortCobalt, Log, TEXT("Knockout: round %d, %d players have the playlist's health and shield again"), static_cast<int32_t>(ActiveRound), Restored);
    }
    UE_LOG(LogFortCobalt, Log, TEXT("Knockout: round %d, %d players teleported into their fights%s"), static_cast<int32_t>(ActiveRound), Teleported, HoldingTeleport ? L", held there" : L"");
#endif
}

#if WITH_SERVER_CODE
// Core's, for #1247: which tags could refuse a hero's powers. The player state's ability system outlives the round and the
// pawn. 14.60's client says "Not Ready Yet" (0x2B6BCB0) for Activate.Failed.Cooldown and .OutOfCharges alone; a blocked tag
// (Granted.Athena.Power.Cancel) gives "Cannot Do That Now". A power refused with no such tag here is so on the client only.
static void LogHeroPowerTags(AFortPlayerController* PlayerController, const wchar_t* When, int32_t Round)
{
    AFortPlayerState* const PlayerState = PlayerController ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState))) : nullptr;
    UAbilitySystemComponent* const AbilitySystem = PlayerState ? static_cast<UAbilitySystemComponent*>(PlayerState->AbilitySystemComponent) : nullptr;
    if (!AbilitySystem)
    {
        return;
    }
    FGameplayTagContainer Owned;
    AbilitySystem->GetOwnedGameplayTags(Owned);
    FString Tags;
    const TArray<FGameplayTag>& OwnedTags = Owned.GameplayTags;
    for (const FGameplayTag& Tag : OwnedTags)
    {
        const FString Name = Tag.TagName.ToString();
        if (Name.StartsWith(L"Granted.") || Name.StartsWith(L"Gameplay."))
        {
            Tags += Tags.IsEmpty() ? L"" : L", ";
            Tags += Name;
        }
    }
    UE_LOG(LogFortCobalt, Log, TEXT("Marvel Knockout: %s, %s round %d's powers, owns: %s"), *PlayerController->GetName(), When, Round, Tags.IsEmpty() ? L"no granted tags" : *Tags);
}
#endif

#if WITH_SERVER_CODE
// A clearing of ClearClientPowerCancelTag on its way: one a player, as two of them would lose track of each other's effect.
struct FPowerCancelTagClearing
{
    TWeakObjectPtr<AFortPlayerState> PlayerState;
    FActiveGameplayEffectHandle Handle;
    // The effect among the player's active ones, which don't reflect their handles.
    int32_t ReplicationID = INDEX_NONE;
    int32_t Waits = 0;
    // Another fist came in the meantime.
    bool bAgain = false;
};
static TArray<FPowerCancelTagClearing> PowerCancelTagClearings;

static constexpr const wchar_t* PowerCancelTagName = L"Granted.Athena.Power.Cancel";
// The time for the client to get each step by itself.
static constexpr float PowerCancelTagStepSeconds = 0.4f;

static FActiveGameplayEffect* FindActiveEffect(UAbilitySystemComponent* AbilitySystem, int32_t ReplicationID)
{
    TStructArray<FActiveGameplayEffect>& Effects = static_cast<FActiveGameplayEffectsContainer&>(AbilitySystem->ActiveGameplayEffects).GameplayEffects_Internal;
    for (int32_t Index = 0; Index < Effects.Num(); ++Index)
    {
        if (Effects[Index].ReplicationID == ReplicationID)
        {
            return &Effects[Index];
        }
    }
    return nullptr;
}

// The newest of the player's active effects of exactly this class (others derive from it), or null.
static FActiveGameplayEffect* FindActiveEffect(UAbilitySystemComponent* AbilitySystem, const UClass* EffectClass)
{
    TStructArray<FActiveGameplayEffect>& Effects = static_cast<FActiveGameplayEffectsContainer&>(AbilitySystem->ActiveGameplayEffects).GameplayEffects_Internal;
    for (int32_t Index = Effects.Num() - 1; Index >= 0; --Index)
    {
        UObject* const Def = reinterpret_cast<UObject*>(static_cast<UGameplayEffect*>(static_cast<FGameplayEffectSpec&>(Effects[Index].Spec).Def));
        if (Def && Def->GetClass() == EffectClass)
        {
            return &Effects[Index];
        }
    }
    return nullptr;
}

static int32_t FindPowerCancelTagClearing(const AFortPlayerState* PlayerState)
{
    return PowerCancelTagClearings.IndexOfByPredicate([PlayerState](const FPowerCancelTagClearing& Clearing) { return Clearing.PlayerState.Get() == PlayerState; });
}

static void SetPowerCancelTagTimer(AFortPlayerState* PlayerState, void (*Step)(AFortPlayerState*))
{
    FTimerHandle Timer;
    PlayerState->GetWorld()->GetTimerManager().SetTimer(Timer, FTimerDelegate::CreateLambda([WeakPlayerState = TWeakObjectPtr<AFortPlayerState>(PlayerState), Step]()
    {
        if (AFortPlayerState* const Owner = WeakPlayerState.Get())
        {
            Step(Owner);
        }
    }), PowerCancelTagStepSeconds, false);
}

// The last step: the effect goes, with the tag still on it for the client.
static void RemovePowerCancelTagEffect(AFortPlayerState* PlayerState)
{
    const int32_t Index = FindPowerCancelTagClearing(PlayerState);
    if (Index == INDEX_NONE)
    {
        return;
    }
    const FPowerCancelTagClearing Clearing = PowerCancelTagClearings[Index];
    PowerCancelTagClearings.RemoveAtSwap(Index);
    UAbilitySystemComponent* const AbilitySystem = PlayerState->AbilitySystemComponent;
    FActiveGameplayEffect* const Effect = AbilitySystem ? FindActiveEffect(AbilitySystem, Clearing.ReplicationID) : nullptr;
    if (Effect)
    {
        // The server never counted the tag on, so it doesn't count it off; not marked dirty, the client only sees the removal.
        FGameplayTagContainer& Tags = static_cast<FGameplayEffectSpec&>(Effect->Spec).DynamicGrantedTags;
        const bool bChanged = Tags.Num() > 0;
        static_cast<TArray<FGameplayTag>&>(Tags.GameplayTags).Empty();
        static_cast<TArray<FGameplayTag>&>(Tags.ParentTags).Empty();
        const bool bRemoved = AbilitySystem->RemoveActiveGameplayEffect(Clearing.Handle);
        PlayerState->ForceNetUpdate();
        UE_LOG(LogFortCobalt, Log, TEXT("Marvel powers: %s's client is told to take a left-over %s off (changed %d, removed %d)"), *PlayerState->GetName(), PowerCancelTagName, bChanged ? 1 : 0, bRemoved ? 1 : 0);
    }
    if (Clearing.bAgain)
    {
        AFortAthenaMutator_Cobalt::ClearClientPowerCancelTag(Cast<AFortPlayerController>(reinterpret_cast<UObject*>(PlayerState->GetOwningController())));
    }
}

// The step between: the client has the effect, and gets the tag on it.
static void AddPowerCancelTagToEffect(AFortPlayerState* PlayerState)
{
    const int32_t Index = FindPowerCancelTagClearing(PlayerState);
    if (Index == INDEX_NONE)
    {
        return;
    }
    FPowerCancelTagClearing& Clearing = PowerCancelTagClearings[Index];
    UAbilitySystemComponent* const AbilitySystem = PlayerState->AbilitySystemComponent;
    FActiveGameplayEffect* const Effect = AbilitySystem ? FindActiveEffect(AbilitySystem, Clearing.ReplicationID) : nullptr;
    if (!Effect)
    {
        PowerCancelTagClearings.RemoveAtSwap(Index);
        return;
    }
    // While a grab blocks the powers on the server too, the client's count is right and stays.
    const FGameplayTag CancelTag{ FName(PowerCancelTagName) };
    FGameplayTagContainer OwnedTags;
    AbilitySystem->GetOwnedGameplayTags(OwnedTags);
    if (OwnedTags.HasTag(CancelTag) && Clearing.Waits < 5)
    {
        ++Clearing.Waits;
        SetPowerCancelTagTimer(PlayerState, &AddPowerCancelTagToEffect);
        return;
    }
    // Several times over: the client takes one count off for each, and every fist that hit it can have left one.
    FGameplayTagContainer& Tags = static_cast<FGameplayEffectSpec&>(Effect->Spec).DynamicGrantedTags;
    Tags.AddTag(CancelTag);
    for (int32_t Count = 1; Count < 4; ++Count)
    {
        static_cast<TArray<FGameplayTag>&>(Tags.GameplayTags).Add(CancelTag);
    }
    static_cast<FActiveGameplayEffectsContainer&>(AbilitySystem->ActiveGameplayEffects).MarkItemDirty(*Effect);
    PlayerState->ForceNetUpdate();
    SetPowerCancelTagTimer(PlayerState, &RemovePowerCancelTagEffect);
}
#endif

// Core's, for #1247 (14.60): powers dead on the client alone for the rest of the match. Venom's fist
// (Prj_HighTower_Vertigo_Punch) puts Granted.Athena.Power.Cancel on whoever it hits, on the client too and not replicated
// (AddNonReplicatedTagToPawn), and takes it off 0.3 s later through the pawn, by a timer of its own. The client's copy can hit
// a player the server's misses, and a fist that is destroyed before its timer leaves the tag. A pawn without a player state has
// no ability system (0x2B1C460 clears it), and a dead pawn's player state is gone from the client within a frame or two: a punch
// just before a death leaves the tag on the player state's ability system. Claws, fists and jumps refuse to start with it, and a
// power that does start is cancelled at once on the client only (GA_Athena_ActivePower_StandardActivation_Parent's
// WaitGameplayTagAdd), which leaves its pose and camera.
// Best guess: Epic clears the client with ClientResetAbilitySystemComponent, whose body is empty in 14.60, and
// MinimalReplicationTags skips the owner. An effect does reach it: the client takes a removed effect's
// Spec.DynamicGrantedTags off its counts (0xA63DA0), but counts them on only as the effect arrives (0xA2F740), not as it
// changes. So an effect goes on, gets the tag once the client has it, and is taken off. A count doesn't go under 0, so a client
// without the leftover loses nothing.
void AFortAthenaMutator_Cobalt::ClearClientPowerCancelTag(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    AFortPlayerState* const PlayerState = PlayerController ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState))) : nullptr;
    UAbilitySystemComponent* const AbilitySystem = PlayerState ? static_cast<UAbilitySystemComponent*>(PlayerState->AbilitySystemComponent) : nullptr;
    if (!AbilitySystem || !PlayerState->GetWorld() || !FActiveGameplayEffectsContainer::HasGameplayEffects())
    {
        return;
    }
    const int32_t Pending = FindPowerCancelTagClearing(PlayerState);
    if (Pending != INDEX_NONE)
    {
        PowerCancelTagClearings[Pending].bAgain = true;
        return;
    }
    // The parent of the powers' own tag effects, so loaded with any of them. It lasts until it is removed and does nothing itself:
    // no tag, no modifier.
    UClass* const EffectClass = FindObject<UClass>(nullptr, L"/HighTower/Items/Parents/GE_HighTower_GrantedTag_Parent.GE_HighTower_GrantedTag_Parent_C");
    const TOptional<FActiveGameplayEffectHandle> Handle = EffectClass ? AbilitySystem->BP_ApplyGameplayEffectToSelf(EffectClass, 1.0f) : TOptional<FActiveGameplayEffectHandle>();
    const FActiveGameplayEffect* const Effect = Handle.IsSet() && Handle.GetValue().IsValid() ? FindActiveEffect(AbilitySystem, EffectClass) : nullptr;
    if (!Effect)
    {
        return;
    }
    for (int32_t Index = PowerCancelTagClearings.Num() - 1; Index >= 0; --Index)
    {
        if (!PowerCancelTagClearings[Index].PlayerState.Get())
        {
            PowerCancelTagClearings.RemoveAtSwap(Index);
        }
    }
    FPowerCancelTagClearing Clearing;
    Clearing.PlayerState = TWeakObjectPtr<AFortPlayerState>(PlayerState);
    Clearing.Handle = Handle.GetValue();
    Clearing.ReplicationID = Effect->ReplicationID;
    PowerCancelTagClearings.Add(Clearing);
    PlayerState->ForceNetUpdate();
    SetPowerCancelTagTimer(PlayerState, &AddPowerCancelTagToEffect);
#endif
}

#if WITH_SERVER_CODE
// Core's handler for the fists' OnDestroyed, on the class of the game mode it is bound with.
static UFunction* PunchProjectileDestroyedHandler = nullptr;
static TWeakObjectPtr<UWorld> PunchProjectileWorld;
#endif

// The server doesn't see whom a client's copy of the fist hit, so its end is the moment: every player it could have hit is cleared.
void AFortAthenaMutator_Cobalt::HandlePunchProjectileDestroyed(AActor* Projectile)
{
#if WITH_SERVER_CODE
    UWorld* const World = Projectile ? Projectile->GetWorld() : nullptr;
    AGameStateBase* const GameState = World ? World->GetGameState() : nullptr;
    if (!GameState)
    {
        return;
    }
    const AActor* const Thrower = reinterpret_cast<const AActor*>(static_cast<APawn*>(Projectile->Instigator));
    for (APlayerState* const State : static_cast<TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerController* const Player = State ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(State->GetOwningController())) : nullptr;
        const AActor* const Pawn = Player ? reinterpret_cast<const AActor*>(static_cast<APawn*>(Player->Pawn)) : nullptr;
        // As the fist's ReceiveHit asks. A player without a pawn is cleared with the next one (GiveMutatorStartingItems).
        if (Pawn && Pawn != Thrower && (!Thrower || !UFortKismetLibrary::OnSameTeam(Thrower, Pawn)))
        {
            ClearClientPowerCancelTag(Player);
        }
    }
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_Cobalt::execHandlePunchProjectileDestroyed)
{
    P_GET_OBJECT(AActor, DestroyedActor);
    P_FINISH;
    P_NATIVE_BEGIN;
    HandlePunchProjectileDestroyed(DestroyedActor);
    P_NATIVE_END;
}

void AFortAthenaMutator_Cobalt::BindPowerCancelTagClearing(UWorld* World)
{
#if WITH_SERVER_CODE
    // The Marvel powers' builds, 14.10 on.
    static UClass* const HighTowerClass = FindObject<UClass>(nullptr, L"/Script/HighTowerCobaltRuntime.FortAthenaMutator_CobaltHighTower");
    if (!World || !HighTowerClass || PunchProjectileWorld.Get() == World || !AActor::HasOnDestroyed() || !FActiveGameplayEffectsContainer::HasGameplayEffects())
    {
        return;
    }
    PunchProjectileWorld = TWeakObjectPtr<UWorld>(World);
    if (!PunchProjectileDestroyedHandler)
    {
        const UFunction* const Signature = AActor::StaticClass()->FindDelegateSignature(L"OnDestroyed");
        PunchProjectileDestroyedHandler = Signature && AFortGameModeAthena::StaticClass()
            ? AFortGameModeAthena::StaticClass()->AddNativeFunction(L"HandlePunchProjectileDestroyed", &execHandlePunchProjectileDestroyed, Signature) : nullptr;
    }
    const FDelegateHandle Handle = PunchProjectileDestroyedHandler ? World->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateLambda([](AActor* Actor)
    {
        static const FName PunchProjectileName(L"Prj_HighTower_Vertigo_Punch_C");
        AFortGameModeAthena* const GameMode = Actor && reinterpret_cast<const UObject*>(Actor)->GetClass()->GetFName() == PunchProjectileName ? AFortGameModeAthena::GetCurrent(Actor) : nullptr;
        if (GameMode)
        {
            Actor->OnDestroyed.AddUniqueDynamic(GameMode, PunchProjectileDestroyedHandler->GetFName());
        }
    })) : FDelegateHandle();
    UE_LOG(LogFortCobalt, Log, TEXT("Marvel powers: the end of a Venom's fist %s"), Handle.IsValid() ? L"clears the players' left-over tags" : L"isn't heard, a left-over tag stays until the next respawn");
#endif
}

void AFortAthenaMutator_Cobalt::ResetPlayerInventory(AController* Controller) const
{
#if WITH_SERVER_CODE
    // The round's list, and the inventory override's own (13.40's Shuffle takes gadgets and consumables too).
    AFortAthenaMutator_InventoryOverride* const LoadoutMutator = AFortAthenaMutator_InventoryOverride::GetActiveLoadoutMutator(
        Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld() ? GetWorld()->GetGameState() : nullptr)));
    TArray<EFortItemType> ItemTypes = ItemTypesToRemove;
    if (LoadoutMutator && AFortAthenaMutator_InventoryOverride::HasItemTypesToRemoveOnReset())
    {
        for (const EFortItemType ItemType : static_cast<const TArray<EFortItemType>&>(LoadoutMutator->ItemTypesToRemoveOnReset))
        {
            ItemTypes.AddUnique(ItemType);
        }
    }
    // Best guess: Epic's bots (13.00+) as the players, so that they don't meet a pistol with the last round's weapons.
    if (AFortAthenaAIBotController* const Bot = Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(Controller)))
    {
        Bot->RemoveItemsOfTypes(ItemTypes);
        Bot->GivePlaylistLoadout(true);
        return;
    }
    AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Controller));
    AFortInventory* const Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(PlayerController);
    if (!Inventory || !GameMode)
    {
        return;
    }
    // Marvel Knockout's last hero: no list of item types names the powers.
    AFortAthenaMutator_InventoryOverride_CobaltHighTower* const HighTowerLoadouts = AFortAthenaMutator_InventoryOverride::GetHighTowerLoadouts(LoadoutMutator);
    if (HighTowerLoadouts)
    {
        LogHeroPowerTags(PlayerController, L"before", static_cast<int32_t>(ActiveRound));
    }
    const TArray<UFortGadgetItemDefinition*> RemovedGadgets = HighTowerLoadouts ? HighTowerLoadouts->GetGadgetsToRemoveOnReset() : TArray<UFortGadgetItemDefinition*>();
    TArray<FGuid> Removals;
    FFortItemList& ItemList = Inventory->Inventory;
    TArray<UFortWorldItem*>& Instances = ItemList.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        FFortItemEntry* const Entry = Instances[Index] ? &static_cast<FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
        UFortItemDefinition* const ItemDefinition = Entry ? static_cast<UFortItemDefinition*>(Entry->ItemDefinition) : nullptr;
        if (ItemDefinition && ItemTypes.Contains(ItemDefinition->ItemType))
        {
            Removals.Add(Entry->ItemGuid);
        }
        else if (Cast<UFortGadgetItemDefinition>(ItemDefinition) && RemovedGadgets.Contains(static_cast<UFortGadgetItemDefinition*>(ItemDefinition)))
        {
            Removals.Add(Entry->ItemGuid);
        }
    }
    for (const FGuid& ItemGuid : Removals)
    {
        PlayerController->RemoveInventoryItem(ItemGuid, -1, true);
    }
    // The loadout again, as at a match's first spawn, also for a player waiting to respawn: a respawn isn't an initial
    // spawn, and Knockout's loadout is IntialSpawn only. Without a pawn a gadget is left out, as its passive abilities need
    // one: an Always loadout's comes with the next pawn (AFortGameModeAthena's GiveMutatorStartingItems).
    if (LoadoutMutator && AFortGameModeZone::HasGetStartingItems())
    {
        TStructArray<FItemAndCount> Items;
        GameMode->GetStartingItems(Items, true, PlayerController);
        for (int32_t Index = 0; !static_cast<APawn*>(PlayerController->Pawn) && Index < Items.Num(); ++Index)
        {
            if (Cast<UFortGadgetItemDefinition>(static_cast<UFortItemDefinition*>(Items[Index].Item)))
            {
                Items[Index].Count = 0;
            }
        }
        PlayerController->GiveStartingItems(Items);
        Items.Empty();
    }
    if (HighTowerLoadouts)
    {
        LogHeroPowerTags(PlayerController, L"with", static_cast<int32_t>(ActiveRound));
        ClearClientPowerCancelTag(PlayerController);
    }
#endif
}

void AFortAthenaMutator_Cobalt::ScheduleSupplyDrop(FCobaltCombatStormShieldDataEntry& Entry)
{
#if WITH_SERVER_CODE
    // Core's: only for a playlist that lists its own supply drops, which of the Knockouts 13.40's Air Raid alone does.
    // MinSupplyDropSpawnTime and MaxSupplyDropSpawnTime have defaults (30 and 60) in every one.
    UWorld* const World = GetWorld();
    AFortGameStateAthena* const GameState = World && HasSupplyDrops() && UFortSupplyDropInfo::HasSupplyDropClass() && UFortPlaylistAthena::HasSupplyDropInfoList()
        ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    UFortPlaylistAthena* const Playlist = GameState ? GameState->GetCurrentPlaylist() : nullptr;
    const TArray<uint8_t>& Teams = Entry.Teams;
    if (!Playlist || static_cast<const TArray<TAssetPtr<UFortSupplyDropInfo>>&>(Playlist->SupplyDropInfoList).Num() == 0 || Teams.Num() < 2)
    {
        return;
    }
    const float Min = static_cast<const FScalableFloat&>(MinSupplyDropSpawnTime).GetValueAtLevel(0.0f);
    const float Max = static_cast<const FScalableFloat&>(MaxSupplyDropSpawnTime).GetValueAtLevel(0.0f);
    const float Delay = RandomRange(Min, FMath::Max(Min, Max));
    if (Delay <= 0.0f)
    {
        return;
    }
    Entry.NextSupplyDropSpawnTime = World->GetTimeSeconds() + Delay;
    const FWeakObjectPtr WeakThis(reinterpret_cast<UObject*>(this));
    const FWeakObjectPtr WeakShield(reinterpret_cast<UObject*>(static_cast<AActor*>(Entry.StormShieldActor)));
    FTimerHandle Handle;
    World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakThis, WeakShield]()
    {
        AFortAthenaMutator_Cobalt* const Mutator = reinterpret_cast<AFortAthenaMutator_Cobalt*>(WeakThis.Get());
        AAthenaCobaltStormShield* const Shield = reinterpret_cast<AAthenaCobaltStormShield*>(WeakShield.Get());
        if (Mutator && Shield)
        {
            Mutator->SpawnSupplyDrop(Shield);
        }
    }), Delay, false);
#endif
}

void AFortAthenaMutator_Cobalt::SpawnSupplyDrop(AAthenaCobaltStormShield* Shield)
{
#if WITH_SERVER_CODE
    // The fight, if it still runs.
    FCobaltCombatStormShieldDataEntry* Fight = nullptr;
    TStructArray<FCobaltCombatStormShieldDataEntry>& Entries = static_cast<FCobaltCombatStormShieldArray&>(CombatStormShieldArray).Entries;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        FCobaltCombatStormShieldDataEntry& Entry = Entries[Index];
        if (static_cast<int8_t>(Entry.RoundIndex) == ActiveRound && Entry.bStormShieldActive && static_cast<AActor*>(Entry.StormShieldActor) == reinterpret_cast<AActor*>(Shield))
        {
            Fight = &Entry;
        }
    }
    AFortGameStateAthena* const GameState = GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState())) : nullptr;
    UFortPlaylistAthena* const Playlist = GameState ? GameState->GetCurrentPlaylist() : nullptr;
    AFortAthenaMapInfo* const MapInfo = GameState ? static_cast<AFortAthenaMapInfo*>(GameState->MapInfo) : nullptr;
    // HasLlamas finds the map info's supply drop functions.
    if (!Fight || bIsCobaltFinished || !Playlist || !MapInfo || !AFortAthenaMapInfo::HasSupplyDropPlacementHeights() || !AFortAthenaMapInfo::HasLlamas())
    {
        return;
    }
    const TArray<TAssetPtr<UFortSupplyDropInfo>>& Infos = Playlist->SupplyDropInfoList;
    UFortSupplyDropInfo* const Info = Infos.Num() > 0 ? SoftElementAt(Infos, FMath::RandHelper(Infos.Num())).LoadSynchronous() : nullptr;
    UClass* const SupplyDropClass = Info ? static_cast<UClass*>(Info->SupplyDropClass) : nullptr;
    if (SupplyDropClass)
    {
        // Core's: anywhere in what is left of the shield.
        const FVector Center = reinterpret_cast<AActor*>(Shield)->GetTransform().GetLocation();
        const float Radius = AFortMissionStormShield::HasCurrentLocalRadius() && Shield->CurrentLocalRadius > 0.0f ? static_cast<float>(Shield->CurrentLocalRadius) : GetStormShieldRadiusForTeams(Fight->Teams);
        const FVector Location = MapInfo->PickSupplyDropLocation(Center, Radius);
        const FRotator Rotation(0.0f, FMath::FRand() * 360.0f, 0.0f);
        AFortAthenaSupplyDrop* const SupplyDrop = MapInfo->SpawnSupplyDropAtLocation(Location, Rotation, SupplyDropClass, static_cast<const FScalableFloat&>(MapInfo->SupplyDropMaxPlacementHeight).GetValueAtLevel(0.0f),
            static_cast<const FScalableFloat&>(MapInfo->SupplyDropMinPlacementHeight).GetValueAtLevel(0.0f));
        const FVector Placed = SupplyDrop ? SupplyDrop->GetTransform().GetLocation() : Location;
        UE_LOG(LogFortCobalt, Log, TEXT("Knockout: round %d, supply drop %s at (%.0f, %.0f, %.0f), within %.0f of its fight"), static_cast<int32_t>(ActiveRound), *GetNameSafe(SupplyDrop), Placed.X, Placed.Y, Placed.Z,
            Radius);
    }
    ScheduleSupplyDrop(*Fight);
#endif
}

bool AFortAthenaMutator_Cobalt::AwardTeamScore(int32_t Score, uint8_t Team)
{
#if WITH_SERVER_CODE
    // 15.30 0x22A3750, found by the line it logs.
    static void (*AwardTeamScoreNative)(AFortAthenaMutator_Cobalt* This, int32_t Score, uint8_t Team) = nullptr;
    static bool bResolved = false;
    if (!bResolved)
    {
        bResolved = true;
        TSet<uintptr_t> Functions;
        for (const uintptr_t Reference : Finder::StringRefs(L"AFortAthenaMutator_Cobalt::AwardTeamScore: Score for team index [%d] increased by [%d] to [%d] in round [%d] at POI [%s]."))
        {
            if (const uintptr_t Start = Finder::FunctionStart(Reference))
            {
                Functions.Add(Start);
            }
        }
        for (const uintptr_t Function : Functions)
        {
            AwardTeamScoreNative = Functions.Num() == 1 ? reinterpret_cast<decltype(AwardTeamScoreNative)>(Function) : nullptr;
        }
        UE_LOG(LogFortCobalt, Log, TEXT("Finder: AFortAthenaMutator_Cobalt::AwardTeamScore +0x%llX"), AwardTeamScoreNative ? reinterpret_cast<uintptr_t>(AwardTeamScoreNative) - Finder::ImageBase() : 0);
    }
    if (AwardTeamScoreNative)
    {
        AwardTeamScoreNative(this, Score, Team);
        return true;
    }
#endif
    return false;
}

// 14.40, the first build whose AwardTeamScore looks at TeamWinners.
static constexpr uint32_t FirstTeamWinnersScoreCheckChangelist = 14550713;

void AFortAthenaMutator_Cobalt::BeginRoundTimer()
{
#if WITH_SERVER_CODE
    UWorld* World = GetWorld();
    if (!World)
    {
        return;
    }
    // Each shield shrinks after DelayBeforeStormShrink (its intact StormShieldShrinkTimerComplete, on its own
    // ShrinkTimerHandle); the clients count down from ClientStormShieldShrinkTimerValue.
    const float ShrinkDelay = FMath::Max(static_cast<const FScalableFloat&>(DelayBeforeStormShrink).GetValueAtLevel(0.0f), 0.1f);
    TStructArray<FCobaltCombatStormShieldDataEntry>& Entries = static_cast<FCobaltCombatStormShieldArray&>(CombatStormShieldArray).Entries;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        FCobaltCombatStormShieldDataEntry& Entry = Entries[Index];
        AAthenaCobaltStormShield* Shield = static_cast<int8_t>(Entry.RoundIndex) == ActiveRound ? Cast<AAthenaCobaltStormShield>(reinterpret_cast<UObject*>(static_cast<AActor*>(Entry.StormShieldActor))) : nullptr;
        if (!Shield)
        {
            continue;
        }
        Shield->ClientStormShieldShrinkTimerValue = ShrinkDelay;
        reinterpret_cast<AActor*>(Shield)->ForceNetUpdate();
        const FWeakObjectPtr WeakShield(reinterpret_cast<UObject*>(Shield));
        World->GetTimerManager().SetTimer(Shield->GetMember_ShrinkTimerHandle(), FTimerDelegate::CreateLambda([WeakShield]()
        {
            if (AAthenaCobaltStormShield* Target = reinterpret_cast<AAthenaCobaltStormShield*>(WeakShield.Get()))
            {
                Target->StormShieldShrinkTimerComplete();
            }
        }), ShrinkDelay, false);
        ScheduleSupplyDrop(Entry);
    }
    // From 14.40 AwardTeamScore (14.60 0x21B2BB0) gives nothing while a team of the fight is in TeamWinners, so with the last
    // round's winners still there every fight after the first round stayed at 0 to 0 (CoreV2 #1247; 14.10 to 14.30 have no
    // such check). Best guess at Epic's site, whose round code is stripped: once the versus screen, which shows them, is
    // down. OnRep_TeamWinners (0x21CEB60) does nothing for an empty list.
    if (Packed::Changelist() >= FirstTeamWinnersScoreCheckChangelist)
    {
        static_cast<TArray<uint8_t>&>(TeamWinners).Empty();
    }
    bClientPlaylistTimerStarted = true;
    ForceNetUpdate();
    const float Duration = FMath::Max(static_cast<const FScalableFloat&>(RoundDuration).GetValueAtLevel(0.0f), 1.0f);
    // The round's clock is the game state's playlist timer: the countdown widget (LTMCobaltRoundCountdownWidget, an
    // UAthenaCountdownWidgetBase) shows its last FinalWinConditionTime seconds (Cobalt.FinalCountdown.Timer, 60), and the
    // mutator answers its end (FortGameStateAthena_OnMutatorControlledWinConditionTimeExpired, 14.60 slot 0x128 0xE8F830,
    // stripped to "handled"). Best guess at the site. Core's own timer below still ends the round.
    if (AFortGameStateAthena* const GameState = AFortGameStateAthena::HasPlaylistTimer() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr)
    {
        GameState->StartPlaylistTimer(Duration, false);
    }
    const FWeakObjectPtr WeakThis(reinterpret_cast<UObject*>(this));
    World->GetTimerManager().SetTimer(MatchStateOf(this).RoundTimerHandle, FTimerDelegate::CreateLambda([WeakThis]()
    {
        if (AFortAthenaMutator_Cobalt* Mutator = reinterpret_cast<AFortAthenaMutator_Cobalt*>(WeakThis.Get()))
        {
            Mutator->OnRoundTimerComplete();
        }
    }), Duration, false);
    UE_LOG(LogFortCobalt, Log, TEXT("Knockout: round %d runs %.0f s, the shields shrink after %.0f s"), static_cast<int32_t>(ActiveRound), Duration, ShrinkDelay);
#endif
}

// Core's: the round's winner of a fight (TeamScores, then TieBreakerTeam, then TotalDamageDealt); 0 when neither team has
// anyone left in the match.
static uint8_t DecideFightWinner(const AFortAthenaMutator_Cobalt* Mutator, const FCobaltCombatStormShieldDataEntry& Entry)
{
    const TArray<uint8_t>& Teams = Entry.Teams;
    if (Teams.Num() == 1)
    {
        return Teams[0];
    }
    // A team with nobody left in the match loses its fight.
    const bool bFirstPresent = Mutator->GetPlayerStatesForTeam(Teams[0]).Num() > 0;
    const bool bSecondPresent = Mutator->GetPlayerStatesForTeam(Teams[1]).Num() > 0;
    if (bFirstPresent != bSecondPresent)
    {
        return bFirstPresent ? Teams[0] : Teams[1];
    }
    if (!bFirstPresent)
    {
        return 0;
    }
    const TArray<int32_t>& Scores = Entry.TeamScores;
    if (Scores.Num() == 2 && Scores[0] != Scores[1])
    {
        return Scores[0] > Scores[1] ? Teams[0] : Teams[1];
    }
    // The first to score (AwardTeamScore sets TieBreakerTeam), then the damage dealt.
    const uint8_t TieBreaker = Entry.TieBreakerTeam;
    if (Teams.Contains(TieBreaker) && Scores.Num() == 2 && Scores[0] > 0)
    {
        return TieBreaker;
    }
    const TArray<float>& Damage = Entry.TotalDamageDealt;
    if (Damage.Num() == 2 && Damage[0] != Damage[1])
    {
        return Damage[0] > Damage[1] ? Teams[0] : Teams[1];
    }
    return Teams[FMath::RandHelper(2)];
}

// Core's: the round's accolades for a team, one for the round and one more for winning it. Which moment Epic gave them at
// isn't in any image; Operation: Infiltration's intact round end (12.61 0x1AFFF80) gives its two as the round is decided.
static void GrantRoundAccolades(AFortAthenaMutator_Cobalt* Mutator, uint8_t Team, bool bWonRound)
{
#if WITH_SERVER_CODE
    if (!AFortAthenaMutator_Cobalt::HasRoundAccolades())
    {
        return;
    }
    for (AFortPlayerStateAthena* State : Mutator->GetPlayerStatesForTeam(Team))
    {
        AFortPlayerControllerAthena* const Controller = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(State->GetOwningController()));
        if (!Controller)
        {
            continue;
        }
        UFortAthenaMutatorUtilities::GrantAccoladeToPlayer(Mutator, Mutator->RoundCompleteAccoladeTag, Controller);
        if (bWonRound)
        {
            UFortAthenaMutatorUtilities::GrantAccoladeToPlayer(Mutator, Mutator->RoundWinAccoladeTag, Controller);
        }
    }
#endif
}

void AFortAthenaMutator_Cobalt::OnRoundTimerComplete()
{
#if WITH_SERVER_CODE
    UWorld* World = GetWorld();
    // The match may have ended without the bracket, the other teams having left.
    const AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    if (!World || bIsCobaltFinished || (GameMode && GameMode->IsInEndGamePhase()))
    {
        return;
    }
    FCobaltCombatStormShieldArray& Array = CombatStormShieldArray;
    TStructArray<FCobaltCombatStormShieldDataEntry>& Entries = Array.Entries;
    TArray<uint8_t>& Winners = TeamWinners;
    TArray<uint8_t>& AllLosers = TeamLosers;
    TArray<uint8_t> Losers;
    Winners.Empty();
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        FCobaltCombatStormShieldDataEntry& Entry = Entries[Index];
        if (static_cast<int8_t>(Entry.RoundIndex) != ActiveRound || !Entry.bStormShieldActive)
        {
            continue;
        }
        const uint8_t Winner = DecideFightWinner(this, Entry);
        if (Winner != 0)
        {
            Winners.AddUnique(Winner);
        }
        for (uint8_t Team : static_cast<TArray<uint8_t>&>(Entry.Teams))
        {
            if (Team != Winner)
            {
                Losers.AddUnique(Team);
                AllLosers.AddUnique(Team);
            }
            GrantRoundAccolades(this, Team, Team == Winner);
        }
        Entry.bStormShieldActive = false;
        Array.MarkItemDirty(Entry);
        const TArray<int32_t>& Scores = Entry.TeamScores;
        UE_LOG(LogFortCobalt, Log, TEXT("Knockout: round %d at %s, %s (%d to %d)"), static_cast<int32_t>(ActiveRound), *static_cast<FGameplayTag>(Entry.POITag).TagName.ToString(),
            *(Winner != 0 ? FString::Printf(L"team %d wins", static_cast<int32_t>(Winner)) : FString(L"nobody is left")), Scores.Num() > 0 ? Scores[0] : 0, Scores.Num() > 1 ? Scores[1] : 0);
    }
    // The clients' OnRep_bClientPlaylistTimerStarted (14.60 0x21CF3E0) has a branch for false and tells the HUD of each new
    // round's clock (OnPlaylistTimerValueUpdated), so it goes back between two rounds. Set once, only the first round had one.
    bClientPlaylistTimerStarted = false;
    if (AFortGameStateAthena* const GameState = AFortGameStateAthena::HasPlaylistTimer() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr)
    {
        GameState->StopPlaylistTimer();
    }
    // Every team but one is out: the bracket is over (with respawns on, the mutator's CheckWinConditionOnPlayerRemoval
    // keeps the game's own last-team check from ending it).
    if (Winners.Num() <= 1)
    {
        bIsCobaltFinished = true;
    }
    // Cleared only here, not as a round starts, so a loser's post-game screen isn't held back by the next round.
    bIsFinishedDisplayingRoundEndUI = false;
    ForceNetUpdate();
    // Best guess at the moment. The timers from here on run in the slowed time.
    if (UFortAthenaCustomTimeDilationManager* const Manager = HasEndRoundTimeDilation() ? UFortAthenaCustomTimeDilationManager::FindOrCreate(this, TimeDilationManager) : nullptr)
    {
        const bool bSlowed = Manager->StartTimeDilation(EndRoundTimeDilationCurve, EndRoundTimeDilationDuration, nullptr);
        UE_LOG(LogFortCobalt, Log, TEXT("Knockout: the round's end is %s"), bSlowed ? TEXT("in slow motion") : TEXT("at normal speed"));
    }

    // The losers' screens show the round's result (OnRep_TeamWinners) before they go to spectate.
    const FWeakObjectPtr WeakThis(reinterpret_cast<UObject*>(this));
    const float SpectateDelay = FMath::Max(static_cast<const FScalableFloat&>(DelayBeforePushToSpectateMode).GetValueAtLevel(0.0f), 0.1f);
    World->GetTimerManager().SetTimer(MatchStateOf(this).RoundEndTimerHandle, FTimerDelegate::CreateLambda([WeakThis, Losers]()
    {
        AFortAthenaMutator_Cobalt* Mutator = reinterpret_cast<AFortAthenaMutator_Cobalt*>(WeakThis.Get());
        if (!Mutator)
        {
            return;
        }
        // Best guess at Epic's moment (the writer is stripped): the result's time is up as the losers go to spectate.
        Mutator->bIsFinishedDisplayingRoundEndUI = true;
        Mutator->ForceNetUpdate();
        EliminateLosers(Mutator, Losers);
        const TArray<uint8_t>& RoundWinners = Mutator->TeamWinners;
        if (Mutator->bIsCobaltFinished)
        {
            FinishCobalt(Mutator, RoundWinners.Num() > 0 ? RoundWinners[0] : 0);
            return;
        }
        UWorld* MutatorWorld = Mutator->GetWorld();
        const float NextRoundDelay = FMath::Max(static_cast<const FScalableFloat&>(Mutator->DelayBeforeNextRound).GetValueAtLevel(0.0f), 0.1f);
        if (MutatorWorld)
        {
            MutatorWorld->GetTimerManager().SetTimer(MatchStateOf(Mutator).RoundEndTimerHandle, FTimerDelegate::CreateLambda([WeakThis]()
            {
                AFortAthenaMutator_Cobalt* Next = reinterpret_cast<AFortAthenaMutator_Cobalt*>(WeakThis.Get());
                if (!Next)
                {
                    return;
                }
                // A team that left during the round can leave one team: it has won the bracket.
                const TArray<uint8_t> Left = GetAdvancingTeams(Next);
                if (Left.Num() <= 1)
                {
                    Next->bIsCobaltFinished = true;
                    Next->ForceNetUpdate();
                    FinishCobalt(Next, Left.Num() == 1 ? Left[0] : 0);
                    return;
                }
                Next->IncrementActiveRound();
                Next->SetupStormShieldsForNextRound_Bracket();
            }), NextRoundDelay, false);
        }
    }), SpectateDelay, false);
#endif
}

// Core's: the losers are out (their pawns die, the intact respawn answer refuses them), then the next round or the end.
static void EliminateLosers(AFortAthenaMutator_Cobalt* Mutator, const TArray<uint8_t>& Losers)
{
#if WITH_SERVER_CODE
    // Core's: a losing team's players die; the mutator's intact respawn answer (slot 0x108) refuses a team in TeamLosers,
    // so the game's death flow takes them out of the match and to spectating.
    int32_t Eliminated = 0;
    for (uint8_t Team : Losers)
    {
        for (AFortPlayerStateAthena* State : Mutator->GetPlayerStatesForTeam(Team))
        {
            AController* Controller = State->GetOwningController();
            AFortPawn* Pawn = Controller ? Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
            if (Pawn)
            {
                Pawn->ForceKillWithReason(FGameplayTag(), nullptr, nullptr);
                ++Eliminated;
            }
        }
    }
    UE_LOG(LogFortCobalt, Log, TEXT("Knockout: %d losing teams out, %d players eliminated"), Losers.Num(), Eliminated);
#endif
}

// WinningTeam 0: nobody is left of the bracket, the match ends without a winner.
static void FinishCobalt(AFortAthenaMutator_Cobalt* Mutator, uint8_t WinningTeam)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* GameMode = AFortGameModeAthena::GetCurrent(Mutator);
    if (!GameMode || !Natives::AFortGameModeAthena_StartEndGamePhase)
    {
        UE_LOG(LogFortCobalt, Warning, TEXT("Knockout: team %d wins the bracket, but StartEndGamePhase isn't found: the match doesn't end"), static_cast<int32_t>(WinningTeam));
        return;
    }
    if (GameMode->IsInEndGamePhase())
    {
        return;
    }
    UE_LOG(LogFortCobalt, Log, TEXT("Knockout: %s, the match ends"), *(WinningTeam != 0 ? FString::Printf(L"team %d wins the bracket", static_cast<int32_t>(WinningTeam)) : FString(L"nobody is left in the bracket")));
    TArray<uint8_t> WinningTeams;
    if (WinningTeam != 0)
    {
        WinningTeams.Add(WinningTeam);
    }
    GameMode->EndMatchForTeams(WinningTeams);
#endif
}

// Core's: removes the earlier rounds' shields (not ActiveRound's), as the next round's teleport starts.
static void DestroyStormShields(AFortAthenaMutator_Cobalt* Mutator)
{
#if WITH_SERVER_CODE
    TStructArray<FCobaltCombatStormShieldDataEntry>& Entries = static_cast<FCobaltCombatStormShieldArray&>(Mutator->CombatStormShieldArray).Entries;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        FCobaltCombatStormShieldDataEntry& Entry = Entries[Index];
        AActor* Shield = Entry.StormShieldActor;
        if (Shield && !Shield->IsPendingKill() && static_cast<int8_t>(Entry.RoundIndex) != Mutator->ActiveRound)
        {
            reinterpret_cast<AAthenaCobaltStormShield*>(Shield)->SetCobaltStormShieldActive(false);
            Reflection::FParams Params(AFortMissionStormShield::StaticFunction_DestroyStormShield(), true);
            Params.Call(reinterpret_cast<UObject*>(Shield));
        }
    }
#endif
}

void AFortAthenaMutator_Cobalt::IncrementActiveRound()
{
    // Core's: a team that left skips the bracket ahead, so the round of the last two teams stays GetFinalRoundIndex().
    // OnGamePhaseChanged caps the bracket's teams, so this never goes below 0 (the clients read the round unsigned).
    const int32_t Aligned = GetFinalRoundIndex() - RoundsToDecide(GetAdvancingTeams(this).Num()) + 1;
    ActiveRound = static_cast<int8_t>(FMath::Max(ActiveRound + 1, Aligned));
    ForceNetUpdate();
}

static void OnGamePhaseChangedHK(AFortAthenaMutator_Cobalt* This, uint8_t NewPhase)
{
    if (OnGamePhaseChangedSuper)
    {
        OnGamePhaseChangedSuper(This, NewPhase);
    }
    This->OnGamePhaseChanged(NewPhase);
}

// The round's first elimination ("First Score"): the mutator's FortGameStateAthena_OnPostEarnedKill, which
// AFortGameStateAthena::OnPostEarnedKill calls, is intact (12.61 slot 0x117, 0x1A9A110) up to its call of the stripped
// UFortAthenaMutatorUtilities::GrantAccoladeToPlayer, whose arguments are still set up: the mutator,
// FirstEliminationAccoladeTag and the killer's controller.
//
// 12.21 (0x19B7170) kept the rest of the handler but not the call: once bAwardedFirstElimination (Core's name: unreflected,
// the mutator's first elimination of the match, which only sets it) is set, a fight's first elimination just marks the
// fight. No call to redirect is left, so its slot is swapped and the accolade given where the handler marks one.
static ptrdiff_t bAwardedFirstElimination = -1;
static void (*OnPostEarnedKillOG)(AFortAthenaMutator_Cobalt* This, AActor* KillEarner) = nullptr;

static int32_t CountFirstEliminations(const AFortAthenaMutator_Cobalt* This)
{
    int32_t Count = 0;
    FCobaltCombatStormShieldArray& Shields = This->CombatStormShieldArray;
    for (int32_t Index = 0; Index < Shields.Entries.Num(); ++Index)
    {
        Count += Shields.Entries[Index].bAwardedFirstEliminationOfRound ? 1 : 0;
    }
    return Count;
}

static void OnPostEarnedKillHK(AFortAthenaMutator_Cobalt* This, AActor* KillEarner)
{
    const bool bAwardedBefore = *(reinterpret_cast<const uint8_t*>(This) + bAwardedFirstElimination) != 0;
    const int32_t Before = CountFirstEliminations(This);
    OnPostEarnedKillOG(This, KillEarner);
    if (bAwardedBefore && CountFirstEliminations(This) > Before)
    {
        // 12.21 hands over the killer's controller, 16.00 the player state, whose Owner the handler casts to a player's controller.
        AActor* const Earner = Natives::AFortAthenaMutator_OnPostEarnedKillTakesPlayerState && KillEarner ? KillEarner->GetOwner() : KillEarner;
        UFortAthenaMutatorUtilities::GrantAccoladeToPlayer(This, This->FirstEliminationAccoladeTag, Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Earner)));
    }
}

// The kill handler whose GrantAccoladeToPlayer call was redirected: a child class has the same one.
static void* RedirectedKillHandler = nullptr;

static bool RestoreRemovedFirstEliminationAccolade(void** VTable, int32_t Index)
{
    if (!VTable || Index < 0 || !AFortAthenaMutator_Cobalt::HasFirstEliminationAccolade())
    {
        return false;
    }
    const ptrdiff_t Offset = Finder::CobaltFirstEliminationOffset(reinterpret_cast<uintptr_t>(VTable[Index]), FCobaltCombatStormShieldDataEntry::GetAwardedFirstEliminationOffset());
    if (Offset < 0)
    {
        return false;
    }
    bAwardedFirstElimination = Offset;
    OnPostEarnedKillOG = reinterpret_cast<decltype(OnPostEarnedKillOG)>(VTable[Index]);
    Hooks::SwapVTable(L"AFortAthenaMutator_Cobalt::FortGameStateAthena_OnPostEarnedKill", VTable, Index, reinterpret_cast<void*>(&OnPostEarnedKillHK));
    UE_LOG(LogFortCobalt, Log, TEXT("Finder: AFortAthenaMutator_Cobalt's kill handler (slot 0x%X) lost its GrantAccoladeToPlayer call, restored (first elimination flag +0x%X)"), Index, static_cast<int32_t>(Offset));
    return true;
}

// Where the jumps (jmp rel32) at Address lead.
static uintptr_t FollowJumps(uintptr_t Address)
{
    for (int32_t Jumps = 0; Address && Jumps < 4 && *reinterpret_cast<const uint8_t*>(Address) == 0xE9; ++Jumps)
    {
        Address += 5 + *reinterpret_cast<const int32_t*>(Address + 1);
    }
    return Address;
}

static void RestoreFirstEliminationAccolade(void** VTable)
{
#if WITH_SERVER_CODE
    const int32_t Index = AFortAthenaMutator::HasOnPostEarnedKill() ? Natives::AFortAthenaMutator_OnPostEarnedKillIndex : -1;
    // 14.10's CobaltHighTower has a jmp to Cobalt's (0x12C0DD0 -> 0x2102720).
    void* const Handler = VTable && Index >= 0 ? reinterpret_cast<void*>(FollowJumps(reinterpret_cast<uintptr_t>(VTable[Index]))) : nullptr;
    if (Handler && RedirectedKillHandler && Handler == RedirectedKillHandler)
    {
        return;
    }
    uint8_t* const Call = Handler ? Finder::StrippedCallIn(reinterpret_cast<uintptr_t>(Handler), &Finder::IsStubFunction) : nullptr;
    if (!Call && RestoreRemovedFirstEliminationAccolade(VTable, Index))
    {
        return;
    }
    if (!Call)
    {
        UE_LOG(LogFortCobalt, Warning, TEXT("Finder: AFortAthenaMutator_Cobalt's stripped GrantAccoladeToPlayer call not found (kill slot %d), a round's first elimination gives no accolade"), Index);
        return;
    }
    RedirectedKillHandler = Handler;
    Hooks::RedirectCall(L"UFortAthenaMutatorUtilities::GrantAccoladeToPlayer", Call, reinterpret_cast<void*>(&UFortAthenaMutatorUtilities::GrantAccoladeToPlayer));
#endif
}

void AFortAthenaMutator_Cobalt::HookVTables()
{
    HookVTables(StaticClass());
}

void AFortAthenaMutator_Cobalt::HookVTables(UClass* Class)
{
#if WITH_SERVER_CODE
    // 12.20+ only: the class and its storm shield's members gate it.
    UClass* const BaseClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaMutator_GameModeBase");
    if (!Class || !BaseClass || !IsAvailable())
    {
        return;
    }
    UObject* const Default = Class->GetDefaultObject(false);
    UObject* const BaseDefault = BaseClass->GetDefaultObject(false);
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    void** const BaseVTable = BaseDefault ? *reinterpret_cast<void***>(BaseDefault) : nullptr;
    RestoreFirstEliminationAccolade(VTable);
    // The slot is the one the base's OnGamePhaseChanged UFunction calls (12.21 exec 0x26A1F10: call [rax+0xC70], 0x18E).
    UFunction* const Function = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortAthenaMutator_GameModeBase:OnGamePhaseChanged");
    const std::vector<int32_t> Calls = Function && Function->GetNativeFunc() ? Finder::DecodedVirtualCallDisplacements(reinterpret_cast<uintptr_t>(Function->GetNativeFunc())) : std::vector<int32_t>();
    const int32_t Index = Calls.size() == 1 && Calls.front() % 8 == 0 ? Calls.front() / 8 : -1;
    if (!VTable || !BaseVTable || Index < 0)
    {
        UE_LOG(LogFortCobalt, Warning, TEXT("Finder: AFortAthenaMutator_Cobalt::OnGamePhaseChanged's slot not found, Knockout's rounds aren't restored"));
        return;
    }
    // Stripped: Cobalt's override is a lone jmp to the base's (12.21 0x19BC750 -> 0x19EA320), 14.10's CobaltHighTower's a jmp
    // to Cobalt's (0x12C0F80 -> 0x12CEE70 -> 0x213A300).
    if (VTable[Index] != BaseVTable[Index] && FollowJumps(reinterpret_cast<uintptr_t>(VTable[Index])) != FollowJumps(reinterpret_cast<uintptr_t>(BaseVTable[Index])))
    {
        UE_LOG(LogFortCobalt, Log, TEXT("Finder: %s::OnGamePhaseChanged (slot 0x%X) has a body, left as it is"), *Class->GetName(), Index);
        return;
    }
    OnGamePhaseChangedSuper = reinterpret_cast<decltype(OnGamePhaseChangedSuper)>(BaseVTable[Index]);
    Hooks::SwapVTable(L"AFortAthenaMutator_Cobalt::OnGamePhaseChanged", VTable, Index, reinterpret_cast<void*>(&OnGamePhaseChangedHK));
    UE_LOG(LogFortCobalt, Log, TEXT("Finder: %s::OnGamePhaseChanged (slot 0x%X) is stripped, restored (Knockout's rounds)"), *Class->GetName(), Index);
#endif
}
