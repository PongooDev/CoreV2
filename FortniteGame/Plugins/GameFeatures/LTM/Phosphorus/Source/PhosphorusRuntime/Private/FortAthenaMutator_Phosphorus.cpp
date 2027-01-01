#include "pch.h"
#include "FortAthenaMutator_Phosphorus.h"
#include "Abilities/FortAbilitySet.h"
#include "AbilitySystemInterface.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/FortAthenaCustomTimeDilationManager.h"
#include "Athena/FortAthenaMapInfo.h"
#include "Athena/FortAthenaSupplyDrop.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/FortPoiVolume.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Athena/Mutators/FortAthenaMutator_ReroutePlayerEvent.h"
#include "Athena/Mutators/FortAthenaMutator_SynchronizedTeleport.h"
#include "Curves/CurveBase.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortAthenaMutator_PlayerSpawnPod.h"
#include "FortGameplayAbility_KnockbackMutator.h"
#include "FortKismetLibrary.h"
#include "GA_Wipeout_PlayerKnockBackNative.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "Hooks.h"
#include "Internationalization/Text.h"
#include "Items/FortInventory.h"
#include "Items/FortItemDefinition.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/ScriptInterface.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogPhosphorus, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogPhosphorus)

static void (*PhosphorusOnGamePhaseChanged)(AFortAthenaMutator_Phosphorus* This, uint8_t NewPhase) = nullptr;
static uint8_t (*PhosphorusShouldRemoveFromAlivePlayers)(AFortAthenaMutator_Phosphorus* This, bool& bShouldRemove) = nullptr;
static uint8_t (*PhosphorusShouldDeferPlayerTeamPlacement)(AFortAthenaMutator_Phosphorus* This, bool& bOutShouldDefer, AController* Controller) = nullptr;

// What the mutator reflects no member for.
struct FPhosphorusMatchState
{
    FWeakObjectPtr Mutator;
    bool bRoundsStarted = false;
    // The round's storm.
    FVector StartCenter;
    FVector EndCenter;
    float StartRadius = 0.0f;
    float EndRadius = 0.0f;
    FTimerHandle PhaseTimerHandle;
    FTimerHandle SupplyDropTimerHandle;
};
static FPhosphorusMatchState PhosphorusMatchState;
// The round's LeaderAbilitySet grants. Each names its ability system by a weak pointer: one of a match before does nothing.
static TStructArray<FFortAbilitySetHandle> PhosphorusLeaderAbilitySetHandles;

static FPhosphorusMatchState& MatchStateOf(const AFortAthenaMutator_Phosphorus* Mutator)
{
    if (PhosphorusMatchState.Mutator.Get() != reinterpret_cast<const UObject*>(Mutator))
    {
        PhosphorusMatchState = FPhosphorusMatchState();
        PhosphorusMatchState.Mutator = reinterpret_cast<const UObject*>(Mutator);
    }
    return PhosphorusMatchState;
}

static AFortGameStateAthena* GameStateOf(const AFortAthenaMutator_Phosphorus* Mutator)
{
    return Mutator->GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(Mutator->GetWorld()->GetGameState())) : nullptr;
}

static uint8_t TeamOf(const AFortPlayerStateAthena* PlayerState)
{
    return static_cast<uint8_t>(PlayerState->TeamIndex);
}

static AFortPlayerPawnAthena* LivingPawnOf(AController* Controller)
{
    AFortPlayerPawnAthena* const Pawn = Controller ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
    return Pawn && !Pawn->IsDead() ? Pawn : nullptr;
}

// Who is still in the match: every player, and a bot while it lives (nothing brings its pawn back).
static TArray<AFortPlayerStateAthena*> ParticipantsOf(const AFortAthenaMutator_Phosphorus* Mutator)
{
    TArray<AFortPlayerStateAthena*> Participants;
    AFortGameStateAthena* const GameState = GameStateOf(Mutator);
    if (!GameState)
    {
        return Participants;
    }
    for (APlayerState* const State : static_cast<TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* const PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(State));
        AController* const Controller = PlayerState ? PlayerState->GetOwningController() : nullptr;
        if (!Controller || UFortServerBotManagerAthena::IsNonParticipant(reinterpret_cast<const UObject*>(Controller)))
        {
            continue;
        }
        const AFortPlayerControllerAthena* const Player = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller));
        if (Player ? static_cast<bool>(Player->bMarkedAlive) : LivingPawnOf(Controller) != nullptr)
        {
            Participants.Add(PlayerState);
        }
    }
    return Participants;
}

static TArray<uint8_t> TeamsOf(const TArray<AFortPlayerStateAthena*>& Participants, bool bLivingOnly)
{
    TArray<uint8_t> Teams;
    for (AFortPlayerStateAthena* const PlayerState : Participants)
    {
        if (!bLivingOnly || LivingPawnOf(PlayerState->GetOwningController()))
        {
            Teams.AddUnique(TeamOf(PlayerState));
        }
    }
    return Teams;
}

// Epic's writes of the mutators the mode works with are stripped.
template <typename MutatorType>
static MutatorType* FindMutator(const AFortAthenaMutator_Phosphorus* Mutator)
{
    const TArray<AActor*> Mutators = MutatorType::IsAvailable() ? UGameplayStatics::GetAllActorsOfClass(Mutator, MutatorType::StaticClass()) : TArray<AActor*>();
    return Mutators.Num() > 0 ? static_cast<MutatorType*>(reinterpret_cast<UObject*>(Mutators[0])) : nullptr;
}

static float RandomRange(float Min, float Max)
{
    return Min + FMath::FRand() * (Max - Min);
}

#if WITH_SERVER_CODE
// OnRoundAdvanced's for the mode's loadout mutator, whose binding is stripped (15.10: AFortAthenaMutator_InventoryOverride_Phosphorus::
// OnAllGameplayModifiersRegistered is empty). SaveRoundNumber is intact (0xFA6270): in round 0 its FortGameStateAthena_
// GetInventoryOverride (0xFA4880) leaves a player the loadout they had in the warmup, unless
// bEnableRandomizingLoadoutsOnFirstRound, and from then on takes the base's, which is the one drawn for everyone. Best guess:
// each round after the first draws another; only the base's BeginPlay (0x226A8D0) still does.
static void AdvanceLoadoutRound(AFortAthenaMutator_Phosphorus* Mutator, int32_t Round)
{
    AFortAthenaMutator_InventoryOverride* const LoadoutMutator = AFortAthenaMutator_InventoryOverride::GetActiveLoadoutMutator(GameStateOf(Mutator));
    UClass* const RoundLoadoutClass = FindObject<UClass>(nullptr, L"/Script/PhosphorusRuntime.FortAthenaMutator_InventoryOverride_Phosphorus");
    UFunction* const SaveRoundNumber = FindObject<UFunction>(nullptr, L"/Script/PhosphorusRuntime.FortAthenaMutator_InventoryOverride_Phosphorus:SaveRoundNumber");
    if (!LoadoutMutator || !RoundLoadoutClass || !SaveRoundNumber || !reinterpret_cast<UObject*>(LoadoutMutator)->IsA(RoundLoadoutClass))
    {
        return;
    }
    Reflection::FParams Params(SaveRoundNumber);
    Params.Set(L"Mutator", reinterpret_cast<UObject*>(Mutator));
    Params.Set(L"Round", Round);
    Params.Call(reinterpret_cast<UObject*>(LoadoutMutator));
    if (Round > 0)
    {
        LoadoutMutator->SelectRandomLoadoutForAll();
    }
}

// Best guess: a round's loadout is a new one (AdvanceLoadoutRound) and nothing of the last
// round stays, but the pickaxe and what the playlist gives besides.
static void ResetPlayerInventory(AFortAthenaMutator_Phosphorus* Mutator, AFortPlayerControllerAthena* Player)
{
    AFortInventory* const Inventory = static_cast<AFortInventory*>(Player->WorldInventory);
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(Mutator);
    AFortAthenaMutator_InventoryOverride* const LoadoutMutator = AFortAthenaMutator_InventoryOverride::GetActiveLoadoutMutator(GameStateOf(Mutator));
    if (!Inventory || !GameMode || !LoadoutMutator || !AFortGameModeZone::HasGetStartingItems())
    {
        return;
    }
    TArray<EFortItemType> ItemTypes;
    if (AFortAthenaMutator_InventoryOverride::HasItemTypesToRemoveOnReset())
    {
        ItemTypes = LoadoutMutator->ItemTypesToRemoveOnReset;
    }
    ItemTypes.AddUnique(EFortItemType::GetWeaponRanged());
    ItemTypes.AddUnique(EFortItemType::GetConsumable());
    ItemTypes.AddUnique(EFortItemType::GetTrap());
    ItemTypes.AddUnique(EFortItemType::GetAmmo());
    ItemTypes.AddUnique(EFortItemType::GetWorldResource());
    TArray<FGuid> Removals;
    FFortItemList& ItemList = Inventory->Inventory;
    for (UFortWorldItem* const Item : static_cast<TArray<UFortWorldItem*>&>(ItemList.ItemInstances))
    {
        FFortItemEntry* const Entry = Item ? &static_cast<FFortItemEntry&>(Item->ItemEntry) : nullptr;
        UFortItemDefinition* const ItemDefinition = Entry ? static_cast<UFortItemDefinition*>(Entry->ItemDefinition) : nullptr;
        if (ItemDefinition && ItemTypes.Contains(ItemDefinition->ItemType))
        {
            Removals.Add(Entry->ItemGuid);
        }
    }
    for (const FGuid& ItemGuid : Removals)
    {
        Player->RemoveInventoryItem(ItemGuid, -1, true);
    }
    TStructArray<FItemAndCount> Items;
    GameMode->GetStartingItems(Items, true, Player);
    Player->GiveStartingItems(Items);
    Items.Empty();
}
#endif

bool AFortAthenaMutator_Phosphorus::IsAvailable()
{
    return StaticClass() && AFortAthenaMutator_PlayerSpawnPod::IsAvailable() && AFortAthenaMutator_CustomStormMovement::IsAvailable() && FPhosphorusTeamData::IsAvailable()
        && Member_PhosphorusPhase.IsAvailable() && Member_StormMutator.IsAvailable() && Member_TeamDataArray.IsAvailable() && Member_InnerLandRadiusPercent.IsAvailable()
        && Member_OuterLandRadiusPercent.IsAvailable() && Member_TeamLandWedgeAngleRandPercent.IsAvailable() && Member_PlayerSpawnPodMutator.IsAvailable()
        && Member_AdvanceRoundDelay.IsAvailable() && Member_EndRoundUIDuration.IsAvailable() && Member_PreFirstRoundFadeOutDuration.IsAvailable() && Member_CurrentRound.IsAvailable()
        && Member_EndRoundTimeDilationDuration.IsAvailable() && Member_NumRoundsToWin.IsAvailable() && Member_RoundWinningTeamNum.IsAvailable() && Member_DesiredSupplyDrops.IsAvailable()
        && Member_SupplyDropPercentSafeZoneRadiusToUse.IsAvailable() && Member_SupplyDropMinTimeUntilSpawn.IsAvailable() && Member_SupplyDropMaxTimeUntilSpawn.IsAvailable()
        && FindStaticFunction_OnRep_PhosphorusPhase() && AFortSafeZoneIndicator::HasLastCenter() && AFortSafeZoneIndicator::HasNextCenter() && AFortSafeZoneIndicator::HasLastRadius()
        && AFortSafeZoneIndicator::HasShrinkTimes();
}

FPhosphorusTeamData* AFortAthenaMutator_Phosphorus::GetTeamData(uint8_t Team) const
{
    TStructArray<FPhosphorusTeamData>& Teams = TeamDataArray;
    for (int32_t Index = 0; Index < Teams.Num(); ++Index)
    {
        if (Teams[Index].TeamNum == Team)
        {
            return &Teams[Index];
        }
    }
    return nullptr;
}

// As the build's GetLeadingTeamNums (0xFA43A0): the most rounds won of the teams with members, nobody before the first win.
bool AFortAthenaMutator_Phosphorus::IsLeadingTeam(uint8_t Team) const
{
    int32_t MostRounds = 0;
    for (const uint8_t Other : TeamsOf(ParticipantsOf(this), false))
    {
        const FPhosphorusTeamData* const Data = GetTeamData(Other);
        MostRounds = FMath::Max(MostRounds, Data ? static_cast<int32_t>(Data->NumRoundsWon) : 0);
    }
    const FPhosphorusTeamData* const Data = GetTeamData(Team);
    return MostRounds > 0 && Data && static_cast<int32_t>(Data->NumRoundsWon) == MostRounds;
}

#if WITH_SERVER_CODE
static bool GiveAbilitySet(AFortPlayerStateAthena* PlayerState, UFortAbilitySet* AbilitySet, FFortAbilitySetHandle& OutHandle)
{
    static UClass* const InterfaceClass = FindObject<UClass>(nullptr, L"/Script/GameplayAbilities.AbilitySystemInterface");
    void* const Interface = InterfaceClass && Natives::UObject_GetInterfaceAddress ? Natives::UObject_GetInterfaceAddress(reinterpret_cast<UObject*>(PlayerState), InterfaceClass) : nullptr;
    if (!Interface || !AbilitySet || !UFortKismetLibrary::FindStaticFunction_EquipFortAbilitySet())
    {
        return false;
    }
    UFortKismetLibrary::EquipFortAbilitySet(TScriptInterface<IAbilitySystemInterface>(reinterpret_cast<UObject*>(PlayerState), static_cast<IAbilitySystemInterface*>(Interface)), AbilitySet, nullptr, OutHandle);
    return true;
}

static void TakeLeaderAbilitySets()
{
    if (FFortAbilitySetHandle::StaticStruct() && UFortKismetLibrary::FindStaticFunction_UnequipFortAbilitySet())
    {
        for (int32_t Index = 0; Index < PhosphorusLeaderAbilitySetHandles.Num(); ++Index)
        {
            UFortKismetLibrary::UnequipFortAbilitySet(PhosphorusLeaderAbilitySetHandles[Index]);
        }
        PhosphorusLeaderAbilitySetHandles.Empty();
    }
}
#endif

// Best guess, the handler's body is stripped: EjectAbilitySet is the screen effect of the shot out of the pod, and
// LeaderAbilitySet shows a player of a leading team to the others (GA_Phosphorus_ApplyLeaderMarker, 2 s later, until the
// ability ends). The round's end takes it.
void AFortAthenaMutator_Phosphorus::OnPawnEjectedFromPod(AFortPlayerPawnAthena* Pawn)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* const PlayerState = Pawn ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Pawn->PlayerState))) : nullptr;
    if (!PlayerState || !HasAbilitySets() || !FFortAbilitySetHandle::StaticStruct())
    {
        return;
    }
    TStructArray<FFortAbilitySetHandle> EjectHandle;
    GiveAbilitySet(PlayerState, EjectAbilitySet, EjectHandle.AddDefaulted());
    EjectHandle.Empty();
    if (IsLeadingTeam(TeamOf(PlayerState)) && GiveAbilitySet(PlayerState, LeaderAbilitySet, PhosphorusLeaderAbilitySetHandles.AddDefaulted()))
    {
        UE_LOG(LogPhosphorus, Log, TEXT("Shockwave: %s is of a leading team and is shown to the others"), *PlayerState->GetPlayerName());
    }
#endif
}

void AFortAthenaMutator_Phosphorus::SetPhosphorusPhase(EPhosphorusPhase NewPhase)
{
#if WITH_SERVER_CODE
    PhosphorusPhase = NewPhase;
    ProcessEvent(FindStaticFunction_OnRep_PhosphorusPhase(), nullptr);
    ForceNetUpdate();
    UE_LOG(LogPhosphorus, Log, TEXT("Shockwave: round %d, phase %d"), static_cast<int32_t>(CurrentRound), static_cast<int32_t>(NewPhase));
#endif
}

void AFortAthenaMutator_Phosphorus::SetPhaseTimer(void (AFortAthenaMutator_Phosphorus::*Next)(), float Delay)
{
#if WITH_SERVER_CODE
    if (UWorld* const World = GetWorld())
    {
        World->GetTimerManager().SetTimer(MatchStateOf(this).PhaseTimerHandle, FTimerDelegate::CreateUObject(this, Next), FMath::Max(Delay, 0.01f), false);
    }
#endif
}

void AFortAthenaMutator_Phosphorus::OnGamePhaseChanged(uint8_t NewPhase)
{
#if WITH_SERVER_CODE
    // Best guess: the playlist has no aircraft (bSkipAircraft), so the first round begins with the safe zones, as Knockout's
    // does. RoundSetup at once: the game mode restarts the players in this phase change, which the mode allows from then on.
    FPhosphorusMatchState& State = MatchStateOf(this);
    if (Role != ROLE_Authority || State.bRoundsStarted || NewPhase < static_cast<uint8_t>(EAthenaGamePhase::GetSafeZones()) || NewPhase >= static_cast<uint8_t>(EAthenaGamePhase::GetEndGame()))
    {
        return;
    }
    State.bRoundsStarted = true;
    StormMutator = FindMutator<AFortAthenaMutator_CustomStormMovement>(this);
    PlayerSpawnPodMutator = FindMutator<AFortAthenaMutator_PlayerSpawnPod>(this);
    AFortAthenaMutator_PlayerSpawnPod* const Pods = PlayerSpawnPodMutator;
    if (!HookPlayerRemoval())
    {
        UE_LOG(LogPhosphorus, Warning, TEXT("Shockwave: the mutators' slots for an eliminated player not found, the rounds don't begin"));
        return;
    }
    if (!StormMutator || !Pods)
    {
        UE_LOG(LogPhosphorus, Warning, TEXT("Shockwave: the playlist has no storm or no pod mutator, the rounds don't begin"));
        return;
    }
    Pods->TeleportMutator = FindMutator<AFortAthenaMutator_SynchronizedTeleport>(this);
    SetPhosphorusPhase(EPhosphorusPhase::RoundSetup);
    SetPhaseTimer(&AFortAthenaMutator_Phosphorus::AdvanceRound, PreFirstRoundFadeOutDuration.GetValueAtLevel(0.0f));
#endif
}

void AFortAthenaMutator_Phosphorus::AdvanceRound()
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    if (!GameMode || GameMode->IsInEndGamePhase())
    {
        return;
    }
    const TArray<AFortPlayerStateAthena*> Participants = ParticipantsOf(this);
    // A team that joined late has no rounds yet; one whose players all left stays, with what it won.
    TStructArray<FPhosphorusTeamData>& Teams = TeamDataArray;
    for (const uint8_t Team : TeamsOf(Participants, false))
    {
        if (!GetTeamData(Team))
        {
            FPhosphorusTeamData& Data = Teams.AddDefaulted();
            Data.TeamNum = Team;
            Data.NumRoundsWon = 0;
        }
    }
    // The clients show a round's end once CurrentRound is past the last one they showed, which starts at -1.
    CurrentRound = CurrentRound + 1;
    ProcessEvent(FindStaticFunction_OnRep_CurrentRound(), nullptr);
    AdvanceLoadoutRound(this, CurrentRound);
    RoundWinningTeamNum = 0;
    if (PhosphorusPhase != EPhosphorusPhase::RoundSetup)
    {
        SetPhosphorusPhase(EPhosphorusPhase::RoundSetup);
    }
    // Best guess: 15.20's new member is there to take a round's supply drops away before the next one (only the constructor
    // and the destructor use it in the build). 15.10 has no such list and leaves them.
    if (HasSupplyDrops())
    {
        TArray<AFortAthenaSupplyDrop*>& Drops = SupplyDrops;
        for (AFortAthenaSupplyDrop* const SupplyDrop : Drops)
        {
            if (SupplyDrop && !SupplyDrop->IsPendingKill())
            {
                SupplyDrop->Destroy();
            }
        }
        Drops.Empty();
    }
    if (!SelectRoute())
    {
        UE_LOG(LogPhosphorus, Warning, TEXT("Shockwave: no enabled route of the storm, the round doesn't begin"));
        return;
    }
    HoldStorm();

    int32_t Restarted = 0;
    for (AFortPlayerStateAthena* const PlayerState : Participants)
    {
        AFortPlayerControllerAthena* const Player = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(PlayerState->GetOwningController()));
        if (!Player)
        {
            continue;
        }
        const bool bWasOut = !LivingPawnOf(reinterpret_cast<AController*>(Player));
        if (bWasOut)
        {
            // The dead pawn may still lie there; RestartPlayer keeps a controller's pawn.
            if (Player->GetPawn())
            {
                Player->UnPossess();
            }
            // It goes on for a player who is back: it takes a view target that is no living pawn, which a pod's camera is, for a
            // dead one's, and the player spectates again without their pawn.
            Player->ClearSpectateAfterDeathTimer();
            // Before the restart: FinishRestartPlayer moves the pawn of a player with a stored death to that death's respawn place.
            if (AFortPlayerStateAthena::HasEliminator() && FDeathInfo::HasInitialized() && PlayerState->DeathInfo.bInitialized)
            {
                PlayerState->ClearDeathInfo();
            }
            GameMode->RestartPlayer(reinterpret_cast<AController*>(Player));
            Restarted += LivingPawnOf(reinterpret_cast<AController*>(Player)) ? 1 : 0;
        }
        if (CurrentRound > 0)
        {
            ResetPlayerInventory(this, Player);
        }
        if (AFortPlayerPawnAthena* const Pawn = LivingPawnOf(reinterpret_cast<AController*>(Player)))
        {
            Pawn->SetHealth(Pawn->GetMaxHealth());
            Pawn->SetShield(Pawn->GetMaxShield());
        }
    }
    // Best guess at the place: every pawn is there, a bot's as well.
    if (AFortAthenaMutator_ReroutePlayerEvent* const Reroute = FindMutator<AFortAthenaMutator_ReroutePlayerEvent>(this))
    {
        for (AFortPlayerStateAthena* const PlayerState : Participants)
        {
            Reroute->ListenToPlayer(LivingPawnOf(PlayerState->GetOwningController()));
        }
    }
    UE_LOG(LogPhosphorus, Log, TEXT("Shockwave: round %d, %d players in %d teams, %d of them brought back"), static_cast<int32_t>(CurrentRound), Participants.Num(),
        TeamsOf(Participants, false).Num(), Restarted);
    for (AFortPlayerStateAthena* const PlayerState : Participants)
    {
        ListenForDeath(LivingPawnOf(PlayerState->GetOwningController()));
    }
    TeleportPlayersToPods();
#endif
}

// Best guess: one of the enabled routes at random, not the last one again.
bool AFortAthenaMutator_Phosphorus::SelectRoute()
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_CustomStormMovement* const Storm = StormMutator;
    if (!Storm)
    {
        return false;
    }
    TStructArray<FSafeZoneRoute>& Routes = Storm->SafeZoneRoutes;
    TArray<int32_t> Enabled;
    for (int32_t Index = 0; Index < Routes.Num(); ++Index)
    {
        if (Routes[Index].bIsEnabled.GetValueAtLevel(0.0f) > 0.0f)
        {
            Enabled.Add(Index);
        }
    }
    if (Enabled.Num() > 1)
    {
        Enabled.RemoveSingle(Storm->SafeZoneRouteIndex);
    }
    if (Enabled.Num() == 0)
    {
        return false;
    }
    const int32_t RouteIndex = Enabled[FMath::RandHelper(Enabled.Num())];
    const FSafeZoneRoute& Route = Routes[RouteIndex];
    FPhosphorusMatchState& State = MatchStateOf(this);
    State.StartCenter = Route.StartLocation;
    State.EndCenter = Route.EndLocation;
    if (Route.bUsePOIStartLocation.GetValueAtLevel(0.0f) > 0.0f)
    {
        FVector Location;
        if (AFortPoiVolume::FindTaggedLocation(GetWorld(), Route.StartPOITag, Location))
        {
            State.StartCenter = Location;
        }
    }
    // The playlist's own circles where a route has no radius: its first one's size (SafeZoneDefinition's Radius row).
    State.StartRadius = Route.StartRadius.GetValueAtLevel(0.0f);
    State.EndRadius = Route.EndRadius.GetValueAtLevel(0.0f);
    Storm->SafeZoneRouteIndex = RouteIndex;
    Storm->ForceNetUpdate();
    UE_LOG(LogPhosphorus, Log, TEXT("Shockwave: round %d is at route %d of %d (%s), (%.0f, %.0f) radius %.0f to (%.0f, %.0f) radius %.0f"), static_cast<int32_t>(CurrentRound), RouteIndex, Routes.Num(),
        *Route.StartPOITag.TagName.ToString(), State.StartCenter.X, State.StartCenter.Y, State.StartRadius, State.EndCenter.X, State.EndCenter.Y, State.EndRadius);
    return State.StartRadius > 0.0f;
#else
    return false;
#endif
}

// The game mode's circle, which the build moves from LastCenter and LastRadius to the next ones between its two times. It
// stands still until the round's times are set (StartStorm).
void AFortAthenaMutator_Phosphorus::HoldStorm()
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    AFortSafeZoneIndicator* const Indicator = GameMode ? static_cast<AFortSafeZoneIndicator*>(GameMode->SafeZoneIndicator) : nullptr;
    if (!Indicator || !GetWorld())
    {
        UE_LOG(LogPhosphorus, Warning, TEXT("Shockwave: the game mode has no storm circle"));
        return;
    }
    // The playlist's last circle, so that the game mode's own timer starts none after it over the round's.
    const UFortPlaylistAthena* const Playlist = GameStateOf(this) ? GameStateOf(this)->GetCurrentPlaylist() : nullptr;
    if (Playlist && UFortPlaylistAthena::HasLastSafeZoneIndex() && static_cast<int32_t>(GameMode->SafeZonePhase) < static_cast<int32_t>(Playlist->LastSafeZoneIndex))
    {
        GameMode->SafeZonePhase = static_cast<int32_t>(Playlist->LastSafeZoneIndex);
    }
    const FPhosphorusMatchState& State = MatchStateOf(this);
    constexpr float NotYet = 3600.0f;
    Indicator->SafeZoneStartShrinkTime = GetWorld()->GetTimeSeconds() + NotYet;
    Indicator->SafeZoneFinishShrinkTime = GetWorld()->GetTimeSeconds() + NotYet * 2.0f;
    Indicator->LastCenter = State.StartCenter;
    Indicator->LastRadius = State.StartRadius;
    Indicator->NextCenter = State.EndCenter;
    Indicator->NextRadius = State.EndRadius;
    Indicator->Radius = State.StartRadius;
    reinterpret_cast<AActor*>(Indicator)->SetActorLocation(State.StartCenter);
    Indicator->ForceNetUpdate();
#endif
}

// As the pods start: the wait and the shrink of the playlist's last circle, the only one with times, from the landing on.
void AFortAthenaMutator_Phosphorus::StartStorm()
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    AFortGameStateAthena* const GameState = GameStateOf(this);
    AFortSafeZoneIndicator* const Indicator = GameMode ? static_cast<AFortSafeZoneIndicator*>(GameMode->SafeZoneIndicator) : nullptr;
    AFortAthenaMapInfo* const MapInfo = GameState ? static_cast<AFortAthenaMapInfo*>(GameState->MapInfo) : nullptr;
    AFortAthenaMutator_PlayerSpawnPod* const Pods = PlayerSpawnPodMutator;
    if (!Indicator || !MapInfo || !Pods || !AFortAthenaMapInfo::HasSafeZoneDefinition())
    {
        return;
    }
    const UFortPlaylistAthena* const Playlist = GameState->GetCurrentPlaylist();
    const float Circle = Playlist && UFortPlaylistAthena::HasLastSafeZoneIndex() ? static_cast<float>(FMath::Max(static_cast<int32_t>(Playlist->LastSafeZoneIndex), 0)) : 1.0f;
    const FFortSafeZoneDefinition& Definition = MapInfo->SafeZoneDefinition;
    const float Wait = Definition.WaitTime.GetValueAtLevel(Circle);
    const float Shrink = Definition.ShrinkTime.GetValueAtLevel(Circle);
    const float Landing = GetWorld()->GetTimeSeconds() + Pods->PreLaunchDelay.GetValueAtLevel(0.0f) + Pods->FallDuration.GetValueAtLevel(0.0f);
    Indicator->SafeZoneStartShrinkTime = Landing + Wait;
    Indicator->SafeZoneFinishShrinkTime = Landing + Wait + Shrink;
    Indicator->ForceNetUpdate();
    UE_LOG(LogPhosphorus, Log, TEXT("Shockwave: the storm waits %.0f s from the landing and closes in %.0f s (circle %.0f)"), Wait, Shrink, Circle);
#endif
}

// Best guess: each team has a wedge of the ring between the two radii, and one pod.
void AFortAthenaMutator_Phosphorus::TeleportPlayersToPods()
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_PlayerSpawnPod* const Pods = PlayerSpawnPodMutator;
    const FPhosphorusMatchState& State = MatchStateOf(this);
    const TArray<AFortPlayerStateAthena*> Participants = ParticipantsOf(this);
    const TArray<uint8_t> Teams = TeamsOf(Participants, true);
    Pods->ResetPods();
    TArray<FSynchronizedTeleportPlayer> Players;
    const float FirstAngle = RandomRange(0.0f, 2.0f * 3.1415926535897932f);
    const float Wedge = 2.0f * 3.1415926535897932f / static_cast<float>(FMath::Max(Teams.Num(), 1));
    for (int32_t Index = 0; Index < Teams.Num(); ++Index)
    {
        TArray<AActor*> Controllers;
        TArray<AFortPlayerStateAthena*> Members;
        for (AFortPlayerStateAthena* const PlayerState : Participants)
        {
            if (TeamOf(PlayerState) == Teams[Index] && LivingPawnOf(PlayerState->GetOwningController()))
            {
                Members.Add(PlayerState);
                Controllers.Add(reinterpret_cast<AActor*>(PlayerState->GetOwningController()));
            }
        }
        const float Angle = FirstAngle + Wedge * (static_cast<float>(Index) + RandomRange(-0.5f, 0.5f) * TeamLandWedgeAngleRandPercent.GetValueAtLevel(0.0f));
        const float Distance = State.StartRadius * RandomRange(InnerLandRadiusPercent.GetValueAtLevel(0.0f), OuterLandRadiusPercent.GetValueAtLevel(0.0f));
        const FPlayerSpawnPodData& Pod = Pods->AddPod(Controllers, State.StartCenter + FVector(FMath::Cos(Angle) * Distance, FMath::Sin(Angle) * Distance, 0.0f), State.StartCenter);
        const FVector StartLocation = Pod.StartLocation;
        for (int32_t Seat = 0; Seat < Members.Num(); ++Seat)
        {
            // Where the pod starts, out of everyone's sight: the camera shows the way down.
            FSynchronizedTeleportPlayer Player;
            Player.FortPlayerState = Members[Seat];
            Player.TeleportLocation = StartLocation + FVector(static_cast<float>(Seat) * 200.0f, 0.0f, 1000.0f);
            Players.Add(Player);
        }
    }
    AFortAthenaMutator_SynchronizedTeleport* const Teleport = Pods->TeleportMutator;
    if (!Teleport)
    {
        OnPrePodLaunch();
        return;
    }
    const FWeakObjectPtr WeakThis(reinterpret_cast<const UObject*>(this));
    Teleport->BeginGroupTeleport(Players, FText(), [](AFortPlayerStateAthena*) {},
        [WeakThis]()
        {
            if (AFortAthenaMutator_Phosphorus* const Mutator = reinterpret_cast<AFortAthenaMutator_Phosphorus*>(WeakThis.Get()))
            {
                Mutator->OnPrePodLaunch();
            }
        });
#endif
}

void AFortAthenaMutator_Phosphorus::OnPrePodLaunch()
{
#if WITH_SERVER_CODE
    SetPhosphorusPhase(EPhosphorusPhase::PrePodLaunch);
    StartStorm();
    SetPhaseTimer(&AFortAthenaMutator_Phosphorus::OnAllPodsLaunched, static_cast<AFortAthenaMutator_PlayerSpawnPod*>(PlayerSpawnPodMutator)->PreLaunchDelay.GetValueAtLevel(0.0f));
#endif
}

void AFortAthenaMutator_Phosphorus::OnAllPodsLaunched()
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_PlayerSpawnPod* const Pods = PlayerSpawnPodMutator;
    SetPhosphorusPhase(EPhosphorusPhase::PodsLaunched);
    Pods->LaunchPods();
    // The pod's Blueprint flies from start to end in this time.
    SetPhaseTimer(&AFortAthenaMutator_Phosphorus::OnAllPodsLanded, Pods->FallDuration.GetValueAtLevel(0.0f));
#endif
}

void AFortAthenaMutator_Phosphorus::OnAllPodsLanded()
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_PlayerSpawnPod* const Pods = PlayerSpawnPodMutator;
    FPhosphorusMatchState& State = MatchStateOf(this);
    if (AFortAthenaMutator_SynchronizedTeleport* const Teleport = Pods->TeleportMutator)
    {
        Teleport->ReleasePlayersInStasis(false);
    }
    int32_t Ejected = 0;
    Pods->EjectPlayers(State.StartCenter, Ejected);
    for (AFortPlayerStateAthena* const PlayerState : ParticipantsOf(this))
    {
        OnPawnEjectedFromPod(LivingPawnOf(PlayerState->GetOwningController()));
    }
    SetPhosphorusPhase(EPhosphorusPhase::RoundInProgress);
    UE_LOG(LogPhosphorus, Log, TEXT("Shockwave: round %d is on, %d players out of their pods"), static_cast<int32_t>(CurrentRound), Ejected);
    if (DesiredSupplyDrops.GetValueAtLevel(0.0f) >= 1.0f)
    {
        GetWorld()->GetTimerManager().SetTimer(State.SupplyDropTimerHandle, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Phosphorus::SpawnSupplyDrop),
            FMath::Max(RandomRange(SupplyDropMinTimeUntilSpawn.GetValueAtLevel(0.0f), SupplyDropMaxTimeUntilSpawn.GetValueAtLevel(0.0f)), 0.01f), false);
    }
    // Who fell or left on the way.
    CheckForEndOfRound();
#endif
}

void AFortAthenaMutator_Phosphorus::SpawnSupplyDrop()
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = GameStateOf(this);
    UFortPlaylistAthena* const Playlist = GameState ? GameState->GetCurrentPlaylist() : nullptr;
    AFortAthenaMapInfo* const MapInfo = GameState ? static_cast<AFortAthenaMapInfo*>(GameState->MapInfo) : nullptr;
    // HasLlamas finds the map info's supply drop functions.
    if (PhosphorusPhase != EPhosphorusPhase::RoundInProgress || !Playlist || !MapInfo || !AFortAthenaMapInfo::HasSupplyDropPlacementHeights() || !AFortAthenaMapInfo::HasLlamas())
    {
        return;
    }
    const FPhosphorusMatchState& State = MatchStateOf(this);
    const TArray<TAssetPtr<UFortSupplyDropInfo>>& Infos = Playlist->SupplyDropInfoList;
    const int32_t NumDrops = static_cast<int32_t>(DesiredSupplyDrops.GetValueAtLevel(0.0f));
    for (int32_t Drop = 0; Drop < NumDrops && Infos.Num() > 0; ++Drop)
    {
        UFortSupplyDropInfo* const Info = SoftElementAt(Infos, FMath::RandHelper(Infos.Num())).LoadSynchronous();
        UClass* const SupplyDropClass = Info ? static_cast<UClass*>(Info->SupplyDropClass) : nullptr;
        if (!SupplyDropClass)
        {
            continue;
        }
        const FVector Location = MapInfo->PickSupplyDropLocation(State.EndCenter, State.StartRadius * SupplyDropPercentSafeZoneRadiusToUse.GetValueAtLevel(0.0f));
        AFortAthenaSupplyDrop* const SupplyDrop = MapInfo->SpawnSupplyDropAtLocation(Location, FRotator(0.0f, FMath::FRand() * 360.0f, 0.0f), SupplyDropClass,
            MapInfo->SupplyDropMaxPlacementHeight.GetValueAtLevel(0.0f), MapInfo->SupplyDropMinPlacementHeight.GetValueAtLevel(0.0f));
        if (SupplyDrop && HasSupplyDrops())
        {
            TArray<AFortAthenaSupplyDrop*>& Drops = SupplyDrops;
            Drops.Add(SupplyDrop);
        }
        UE_LOG(LogPhosphorus, Log, TEXT("Shockwave: round %d, supply drop %s at (%.0f, %.0f)"), static_cast<int32_t>(CurrentRound), *GetNameSafe(SupplyDrop), Location.X, Location.Y);
    }
#endif
}

void AFortAthenaMutator_Phosphorus::CheckForEndOfRound()
{
#if WITH_SERVER_CODE
    if (PhosphorusPhase != EPhosphorusPhase::RoundInProgress)
    {
        return;
    }
    const TArray<uint8_t> Living = TeamsOf(ParticipantsOf(this), true);
    if (Living.Num() <= 1)
    {
        EndRound(Living.Num() == 1 ? Living[0] : 0);
    }
#endif
}

void AFortAthenaMutator_Phosphorus::EndRound(uint8_t WinningTeam)
{
#if WITH_SERVER_CODE
    if (GetWorld())
    {
        GetWorld()->GetTimerManager().ClearTimer(MatchStateOf(this).SupplyDropTimerHandle);
    }
    FPhosphorusTeamData* const Data = WinningTeam != 0 ? GetTeamData(WinningTeam) : nullptr;
    if (Data)
    {
        Data->NumRoundsWon = static_cast<uint8_t>(Data->NumRoundsWon + 1);
    }
    RoundWinningTeamNum = WinningTeam;
    TakeLeaderAbilitySets();
    UE_LOG(LogPhosphorus, Log, TEXT("Shockwave: team %d wins round %d, its %d. of %.0f"), static_cast<int32_t>(WinningTeam), static_cast<int32_t>(CurrentRound), Data ? static_cast<int32_t>(Data->NumRoundsWon) : 0,
        NumRoundsToWin.GetValueAtLevel(0.0f));
    SetPhosphorusPhase(EPhosphorusPhase::RoundEnd);
    const float Duration = EndRoundTimeDilationDuration.GetValueAtLevel(0.0f);
    const float Rest = Member_EndRoundDuration.IsAvailable() ? FMath::Max(EndRoundDuration.GetValueAtLevel(0.0f) - Duration, 0.0f) : 0.0f;
    UFortAthenaCustomTimeDilationManager* const Manager = HasEndRoundTimeDilation() ? UFortAthenaCustomTimeDilationManager::FindOrCreate(this, TimeDilationManager) : nullptr;
    // The next step comes at the slow motion's end: a timer of the same length would run in the slowed time.
    const FWeakObjectPtr WeakThis(reinterpret_cast<const UObject*>(this));
    const bool bSlowed = Manager && Duration > 0.0f && Manager->StartTimeDilation(EndRoundTimeDilationCurve, Duration, [WeakThis, Rest]()
    {
        if (AFortAthenaMutator_Phosphorus* const Mutator = reinterpret_cast<AFortAthenaMutator_Phosphorus*>(WeakThis.Get()))
        {
            if (Rest > 0.0f)
            {
                Mutator->SetPhaseTimer(&AFortAthenaMutator_Phosphorus::ShowRoundEnd, Rest);
                return;
            }
            Mutator->ShowRoundEnd();
        }
    });
    UE_LOG(LogPhosphorus, Log, TEXT("Shockwave: the round's end takes %.1f s%s"), Duration + Rest, bSlowed ? TEXT(", first in slow motion") : TEXT(""));
    if (!bSlowed)
    {
        SetPhaseTimer(&AFortAthenaMutator_Phosphorus::ShowRoundEnd, Duration + Rest);
    }
#endif
}

void AFortAthenaMutator_Phosphorus::ShowRoundEnd()
{
#if WITH_SERVER_CODE
    SetPhosphorusPhase(EPhosphorusPhase::RoundEndUI);
    SetPhaseTimer(&AFortAthenaMutator_Phosphorus::FinishRound, EndRoundUIDuration.GetValueAtLevel(0.0f));
#endif
}

void AFortAthenaMutator_Phosphorus::FinishRound()
{
#if WITH_SERVER_CODE
    const FPhosphorusTeamData* const Data = RoundWinningTeamNum != 0 ? GetTeamData(RoundWinningTeamNum) : nullptr;
    const TArray<uint8_t> Remaining = TeamsOf(ParticipantsOf(this), false);
    uint8_t Winner = Data && static_cast<float>(Data->NumRoundsWon) >= NumRoundsToWin.GetValueAtLevel(0.0f) ? static_cast<uint8_t>(RoundWinningTeamNum) : 0;
    if (Winner == 0 && Remaining.Num() == 1)
    {
        // The others have left.
        Winner = Remaining[0];
    }
    if (Winner == 0 && Remaining.Num() > 0)
    {
        SetPhaseTimer(&AFortAthenaMutator_Phosphorus::AdvanceRound, AdvanceRoundDelay.GetValueAtLevel(0.0f));
        return;
    }
    SetPhosphorusPhase(EPhosphorusPhase::MatchEnd);
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    TArray<uint8_t> WinningTeams;
    if (Winner != 0)
    {
        WinningTeams.Add(Winner);
    }
    const bool bEnded = GameMode && GameMode->EndMatchForTeams(WinningTeams);
    if (Member_EndRoundDuration.IsAvailable())
    {
        SetPhosphorusPhase(EPhosphorusPhase::MatchEndUI);
    }
    UE_LOG(LogPhosphorus, Log, TEXT("Shockwave: team %d wins the match after round %d%s"), static_cast<int32_t>(Winner), static_cast<int32_t>(CurrentRound), bEnded ? TEXT("") : TEXT(", which didn't end"));
#endif
}

void AFortAthenaMutator_Phosphorus::OnGamePhaseChangedHK(AFortAthenaMutator_Phosphorus* This, uint8_t NewPhase)
{
    PhosphorusOnGamePhaseChanged(This, NewPhase);
    This->OnGamePhaseChanged(NewPhase);
}

// The mutators' AFortGameModeAthena_OnPawnDeathBeforeRespawning is only asked for a player who comes back, which nobody does
// here: the pawn's own broadcast covers every death, a bot's as well.
void AFortAthenaMutator_Phosphorus::ListenForDeath(AFortPlayerPawnAthena* Pawn)
{
#if WITH_SERVER_CODE
    static UFunction* const PawnDiedFunction = []() -> UFunction*
    {
        const UFunction* const Signature = AFortPlayerPawnAthena::HasOnFortPlayerDied() ? AFortPlayerPawnAthena::StaticClass()->FindDelegateSignature(L"OnFortPlayerDied") : nullptr;
        return Signature ? StaticClass()->AddNativeFunction(L"CoreOnPawnDied", &execCoreOnPawnDied, Signature) : nullptr;
    }();
    if (Pawn && PawnDiedFunction)
    {
        FMulticastScriptDelegate& OnFortPlayerDied = Pawn->OnFortPlayerDied;
        OnFortPlayerDied.AddUniqueDynamic(this, PawnDiedFunction->GetFName());
    }
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_Phosphorus::execCoreOnPawnDied)
{
    P_GET_OBJECT(AFortPlayerPawnAthena, Z_Param_DeadPawn);
    P_FINISH;
    P_NATIVE_BEGIN;
#if WITH_SERVER_CODE
    // On the next tick: two teams may go in the same one.
    AFortAthenaMutator_Phosphorus* const This = static_cast<AFortAthenaMutator_Phosphorus*>(Context);
    if (This->PhosphorusPhase == EPhosphorusPhase::RoundInProgress && This->GetWorld())
    {
        This->GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(This, &AFortAthenaMutator_Phosphorus::CheckForEndOfRound));
    }
#endif
    P_NATIVE_END;
}

// Core's choice: a player out of a round stays in the match, as Operation: Payload's do between rounds (Uranium's answer,
// intact there). 15.10's Phosphorus leaves both questions to the game, so what brought its players back into AlivePlayers
// was in the stripped flow.
uint8_t AFortAthenaMutator_Phosphorus::ShouldRemoveFromAlivePlayersHK(AFortAthenaMutator_Phosphorus* This, bool& bShouldRemove)
{
    if (This->PhosphorusPhase >= EPhosphorusPhase::MatchEnd)
    {
        return PhosphorusShouldRemoveFromAlivePlayers(This, bShouldRemove);
    }
    bShouldRemove = false;
    return 2;
}

// The places are given at the match's end.
uint8_t AFortAthenaMutator_Phosphorus::ShouldDeferPlayerTeamPlacementOnPawnDiedHK(AFortAthenaMutator_Phosphorus* This, bool& bOutShouldDefer, AController* Controller)
{
    if (This->PhosphorusPhase >= EPhosphorusPhase::MatchEnd)
    {
        return PhosphorusShouldDeferPlayerTeamPlacement(This, bOutShouldDefer, Controller);
    }
    bOutShouldDefer = true;
    return 2;
}

// As the rounds begin: the two slots are read from RemoveFromAlivePlayers, which is found after HookVTables runs.
bool AFortAthenaMutator_Phosphorus::HookPlayerRemoval()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked)
    {
        return true;
    }
    const int32_t RemoveIndex = Finder::ResolveCheckWinConditionOnPlayerRemovalLive() ? Natives::AFortAthenaMutator_ShouldRemoveFromAlivePlayersIndex : -1;
    const int32_t DeferIndex = Finder::ResolveShouldDeferPlayerTeamPlacementOnPawnDiedLive() ? Natives::AFortAthenaMutator_ShouldDeferPlayerTeamPlacementOnPawnDiedIndex : -1;
    if (RemoveIndex < 0 || DeferIndex < 0)
    {
        return false;
    }
    bHooked = true;
    UClass* const Classes[] = { StaticClass(), FindObject<UClass>(nullptr, L"/Script/PhosphorusWipeoutRuntime.FortAthenaMutator_PhosphorusWipeout") };
    void** const VTable = *reinterpret_cast<void***>(StaticClass()->GetDefaultObject(false));
    PhosphorusShouldRemoveFromAlivePlayers = reinterpret_cast<decltype(PhosphorusShouldRemoveFromAlivePlayers)>(VTable[RemoveIndex]);
    PhosphorusShouldDeferPlayerTeamPlacement = reinterpret_cast<decltype(PhosphorusShouldDeferPlayerTeamPlacement)>(VTable[DeferIndex]);
    for (UClass* const Class : Classes)
    {
        if (void** const ClassVTable = Class ? *reinterpret_cast<void***>(Class->GetDefaultObject(false)) : nullptr)
        {
            Hooks::SwapVTable(L"AFortAthenaMutator_Phosphorus::FortGameModeAthena_ShouldRemoveFromAlivePlayers", ClassVTable, RemoveIndex, reinterpret_cast<void*>(&ShouldRemoveFromAlivePlayersHK));
            Hooks::SwapVTable(L"AFortAthenaMutator_Phosphorus::FortGameModeAthena_ShouldDeferPlayerTeamPlacementOnPawnDied", ClassVTable, DeferIndex, reinterpret_cast<void*>(&ShouldDeferPlayerTeamPlacementOnPawnDiedHK));
        }
    }
    return true;
#else
    return false;
#endif
}

void AFortAthenaMutator_Phosphorus::HookVTables()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked || !IsAvailable())
    {
        return;
    }
    bHooked = true;
    if (!Finder::ExecRunsStub(FindObject<UFunction>(nullptr, L"/Script/PhosphorusRuntime.FortAthenaMutator_Phosphorus:OnAllPodsLanded")))
    {
        UE_LOG(LogPhosphorus, Log, TEXT("Finder: AFortAthenaMutator_Phosphorus's rounds have a body in this build, left alone"));
        return;
    }
    // OnGamePhaseChanged's slot is the one the base's UFunction calls.
    UFunction* const PhaseFunction = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortAthenaMutator_GameModeBase:OnGamePhaseChanged");
    const auto Calls = PhaseFunction && PhaseFunction->GetNativeFunc() ? Finder::DecodedVirtualCallDisplacements(reinterpret_cast<uintptr_t>(PhaseFunction->GetNativeFunc())) : std::vector<int32_t>();
    const int32_t PhaseIndex = Calls.size() == 1 && Calls.front() % 8 == 0 ? Calls.front() / 8 : -1;
    if (PhaseIndex < 0)
    {
        UE_LOG(LogPhosphorus, Warning, TEXT("Finder: AFortAthenaMutator_Phosphorus's OnGamePhaseChanged slot not found, Shockwave's rounds aren't restored"));
        return;
    }
    // The playlists' mutator is a Blueprint child of the native child, which has a vtable of its own with the same one.
    UClass* const Classes[] = { StaticClass(), FindObject<UClass>(nullptr, L"/Script/PhosphorusWipeoutRuntime.FortAthenaMutator_PhosphorusWipeout") };
    void** const VTable = *reinterpret_cast<void***>(StaticClass()->GetDefaultObject(false));
    PhosphorusOnGamePhaseChanged = reinterpret_cast<decltype(PhosphorusOnGamePhaseChanged)>(VTable[PhaseIndex]);
    for (UClass* const Class : Classes)
    {
        void** const ClassVTable = Class ? *reinterpret_cast<void***>(Class->GetDefaultObject(false)) : nullptr;
        if (!ClassVTable || ClassVTable[PhaseIndex] != reinterpret_cast<void*>(PhosphorusOnGamePhaseChanged))
        {
            continue;
        }
        Hooks::SwapVTable(L"AFortAthenaMutator_Phosphorus::OnGamePhaseChanged", ClassVTable, PhaseIndex, reinterpret_cast<void*>(&OnGamePhaseChangedHK));
    }
    AFortAthenaMutator_PlayerSpawnPod::HookNatives();
    UGA_Wipeout_PlayerKnockBackNative::HookNatives();
    UFortGameplayAbility_KnockbackMutator::HookNatives();
    UE_LOG(LogPhosphorus, Log, TEXT("Finder: AFortAthenaMutator_Phosphorus's rounds are stripped, restored (OnGamePhaseChanged slot 0x%X)"), PhaseIndex);
#endif
}
