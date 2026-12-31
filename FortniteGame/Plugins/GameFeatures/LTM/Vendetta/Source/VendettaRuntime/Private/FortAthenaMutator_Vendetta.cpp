#include "pch.h"
#include "FortAthenaMutator_Vendetta.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Athena/AI/FortAthenaAISpawnerData.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/FortPoiVolume.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Athena/Mutators/FortAthenaMutatorUtilities.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Creative/CreativeQuickbarComponent.h"
#include "EnvQueryContext_VendettaLeadingPlayerLocation.h"
#include "Engine/World.h"
#include "EnvironmentQuery/EnvQueryInstanceBlueprintWrapper.h"
#include "EnvironmentQuery/EnvQueryManager.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPickup.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "Player/FortControllerComponent_TransientQuests.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "VendettaHunterAIBotController.h"

DEFINE_LOG_CATEGORY_STATIC(LogVendetta, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogVendetta)

static void (*VendettaOnGamePhaseChanged)(AFortAthenaMutator_Vendetta* This, uint8_t NewPhase) = nullptr;
static uint8_t (*VendettaOnClientPawnLoaded)(AFortAthenaMutator_Vendetta* This, AController* Controller) = nullptr;
static void (*VendettaCommonDeadPawn)(AFortAthenaMutator_Vendetta* This, AFortPawn* DeadPawn) = nullptr;
static UFunction* OnMasterHunterQueryFinishedFunction = nullptr;
static UFunction* OnWaxPickupQueryFinishedFunction = nullptr;

// Coins waiting for their place.
struct FVendettaPendingCoins
{
    FWeakObjectPtr Query;
    int32_t NumTokens = 0;
};

// What the mutator reflects no member for.
struct FVendettaMatchState
{
    FWeakObjectPtr Mutator;
    bool bBountiesStarted = false;
    FTimerHandle HuntedStatusTimer;
    // The owners who are near their target (the near distance to leave is longer than the one to enter).
    TSet<AFortPlayerStateAthena*> NearOwners;
    TMap<AFortPlayerStateAthena*, int32_t> TargetsEliminated;
    TMap<AFortPlayerStateAthena*, int32_t> HuntersEliminated;
    TArray<FVendettaPendingCoins> PendingCoins;
    // The Mandalorian: on his way, or not wanted before NextMasterHunterTime.
    bool bMasterHunterPending = false;
    float NextMasterHunterTime = 0.0f;
    FWeakObjectPtr MasterHunterTarget;
};
static FVendettaMatchState VendettaMatchState;

static FVendettaMatchState& MatchStateOf(const AFortAthenaMutator_Vendetta* Mutator)
{
    if (VendettaMatchState.Mutator.Get() != reinterpret_cast<const UObject*>(Mutator))
    {
        VendettaMatchState = FVendettaMatchState();
        VendettaMatchState.Mutator = reinterpret_cast<const UObject*>(Mutator);
    }
    return VendettaMatchState;
}

static AFortGameStateAthena* GameStateOf(const AFortAthenaMutator_Vendetta* Mutator)
{
    return Mutator->GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(Mutator->GetWorld()->GetGameState())) : nullptr;
}

static AController* ControllerOf(AFortPlayerStateAthena* PlayerState)
{
    return PlayerState ? Cast<AController>(reinterpret_cast<UObject*>(reinterpret_cast<AActor*>(PlayerState)->GetOwner())) : nullptr;
}

static AFortPlayerStateAthena* PlayerStateOf(AController* Controller)
{
    return Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
}

static AFortPlayerController* PlayerControllerOf(AFortPlayerStateAthena* PlayerState)
{
    return Cast<AFortPlayerController>(reinterpret_cast<UObject*>(ControllerOf(PlayerState)));
}

static AVendettaHunterAIBotController* HunterOf(AFortPlayerStateAthena* PlayerState)
{
    return Cast<AVendettaHunterAIBotController>(reinterpret_cast<UObject*>(ControllerOf(PlayerState)));
}

static AFortPlayerPawnAthena* LivingPawnOf(AFortPlayerStateAthena* PlayerState)
{
    AController* const Controller = ControllerOf(PlayerState);
    AFortPlayerPawnAthena* const Pawn = Controller ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
    return Pawn && !Pawn->IsDead() ? Pawn : nullptr;
}

static bool AreTeammates(const AFortPlayerStateAthena* First, const AFortPlayerStateAthena* Second)
{
    return static_cast<uint8_t>(First->TeamIndex) == static_cast<uint8_t>(Second->TeamIndex);
}

// The players and the hunters: whoever the mutator keeps credits for and still has a controller.
static TArray<AFortPlayerStateAthena*> GetCompetitors(AFortAthenaMutator_Vendetta* Mutator)
{
    TArray<AFortPlayerStateAthena*> Competitors;
    TStructArray<FWaxPlayerDataEntry>& Entries = Mutator->PlayerData.Entries;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        AFortPlayerStateAthena* const PlayerState = Entries[Index].PlayerState;
        if (ControllerOf(PlayerState))
        {
            Competitors.Add(PlayerState);
        }
    }
    return Competitors;
}

static bool HasOwnedTag(AActor* Actor, const FGameplayTag& Tag)
{
    UAbilitySystemComponent* const AbilitySystem = Actor ? UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Actor) : nullptr;
    if (!AbilitySystem || Tag.TagName.IsNone())
    {
        return false;
    }
    FGameplayTagContainer Tags;
    AbilitySystem->GetOwnedGameplayTags(Tags);
    return Tags.HasTag(Tag);
}

static float Distance2D(const FVector& First, const FVector& Second)
{
    return FMath::Sqrt((First.X - Second.X) * (First.X - Second.X) + (First.Y - Second.Y) * (First.Y - Second.Y));
}

static bool IsPlaying(const AFortAthenaMutator_Vendetta* Mutator)
{
    AFortGameStateAthena* const GameState = GameStateOf(Mutator);
    return GameState && static_cast<uint8_t>(GameState->GamePhase) >= EAthenaGamePhase::GetAircraft() && static_cast<uint8_t>(GameState->GamePhase) < EAthenaGamePhase::GetEndGame();
}

bool AFortAthenaMutator_Vendetta::IsAvailable()
{
    static const bool bAvailable = StaticClass() && IsPlayerSetupStripped() && UVendettaPlayerComponent::IsAvailable() && AVendettaHunterAIBotController::StaticClass() && FVendettaBountyPuckTargetData::IsAvailable()
        && FVendettaBountyPuckTargetingDataArray::StaticStruct() && FVendettaPlayerData::IsAvailable() && FVendettaEQSQueryData::IsAvailable() && FBountyQuestSettings::IsAvailable()
        && Member_BountyPuckTargetingData.IsAvailable() && Member_MasterHunterPlayerState.IsAvailable() && Member_VendettaPlayerDataList.IsAvailable() && Member_StartingBountyPuckGiveGamePhase.IsAvailable()
        && Member_BountyPuckItemDef.IsAvailable() && Member_BountyQuestSettings.IsAvailable() && Member_UpdateIntervalHuntedStatus.IsAvailable() && Member_MasterHunterAISpawnerData.IsAvailable()
        && Member_MasterHunterSpawnLocationQuery.IsAvailable() && Member_WaxPickupSpawnLocationQuery.IsAvailable() && Member_HunterAIGameplayTagToStartingTokenMap.IsAvailable()
        && Member_EliminateMarkedTargetAccoladeTag.IsAvailable();
    return bAvailable;
}

AFortAthenaMutator_Vendetta* AFortAthenaMutator_Vendetta::GetCurrent(UWorld* World)
{
    return IsAvailable() ? Cast<AFortAthenaMutator_Vendetta>(reinterpret_cast<UObject*>(AFortAthenaMutator_Wax::GetCurrent(World))) : nullptr;
}

void AFortAthenaMutator_Vendetta::HandleInitNewPlayerForAll(AFortPlayerController* NewPlayer)
{
#if WITH_SERVER_CODE
    if (AFortAthenaMutator_Vendetta* const Mutator = NewPlayer ? GetCurrent(NewPlayer->GetWorld()) : nullptr)
    {
        Mutator->HandleInitNewPlayer(reinterpret_cast<AController*>(NewPlayer));
    }
#endif
}

void AFortAthenaMutator_Vendetta::HandleInitNewPlayer(AController* NewPlayer)
{
#if WITH_SERVER_CODE
    if (!NewPlayer || UVendettaPlayerComponent::FindFor(NewPlayer))
    {
        return;
    }
    UVendettaPlayerComponent* const Component = static_cast<UVendettaPlayerComponent*>(UCreativeQuickbarComponent::CreateFor(reinterpret_cast<AActor*>(NewPlayer), UVendettaPlayerComponent::StaticClass()));
    if (!Component)
    {
        UE_LOG(LogVendetta, Warning, TEXT("Mando's Bounty: %s has no player component"), *NewPlayer->GetName());
        return;
    }
    Component->ManagingMutator = this;
    // The icons over the hunters near the player.
    UClass* const MarkClass = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(NewPlayer)) && Member_VendettaMarkAIComponentClass.IsAvailable() ? static_cast<UClass*>(VendettaMarkAIComponentClass) : nullptr;
    if (MarkClass)
    {
        UCreativeQuickbarComponent::CreateFor(reinterpret_cast<AActor*>(NewPlayer), MarkClass);
    }
    reinterpret_cast<AActor*>(NewPlayer)->ForceNetUpdate();
    UE_LOG(LogVendetta, Log, TEXT("Mando's Bounty: %s has its player component%s"), *NewPlayer->GetName(), MarkClass ? TEXT(" and the hunters' marks") : TEXT(""));
#endif
}

void AFortAthenaMutator_Vendetta::SetPlayerSpawned(AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = GameStateOf(this);
    if (!PlayerState || !GameState)
    {
        return;
    }
    TStructArray<FVendettaPlayerData>& List = VendettaPlayerDataList;
    FVendettaPlayerData* Data = nullptr;
    for (int32_t Index = 0; Index < List.Num() && !Data; ++Index)
    {
        Data = static_cast<AFortPlayerStateAthena*>(List[Index].PlayerState) == PlayerState ? &List[Index] : nullptr;
    }
    if (!Data)
    {
        Data = &List.AddDefaulted();
        Data->PlayerState = PlayerState;
    }
    Data->LastPlayerSpawnTime = GameState->GetServerWorldTimeSeconds();
    ForceNetUpdate();
#endif
}

// As the client's (15.30 0xFC4CB0): a base, and for each minute the target lives, up to the last that counts, so much for each
// interval of it. A hunter gives the base alone.
int32_t AFortAthenaMutator_Vendetta::GetBountyBonus(const AFortPlayerStateAthena* Target)
{
    int32_t Bonus = static_cast<int32_t>(BountyBonusGained_BaseBonusValue.GetValueAtLevel(0.0f));
    AFortGameStateAthena* const GameState = GameStateOf(this);
    TStructArray<FVendettaPlayerData>& List = VendettaPlayerDataList;
    int32_t Seconds = 0;
    for (int32_t Index = 0; GameState && Index < List.Num(); ++Index)
    {
        if (static_cast<AFortPlayerStateAthena*>(List[Index].PlayerState) == Target)
        {
            Seconds = static_cast<int32_t>(GameState->GetServerWorldTimeSeconds() - static_cast<float>(List[Index].LastPlayerSpawnTime));
        }
    }
    Seconds = FMath::Clamp(Seconds, 0, static_cast<int32_t>(BountyBonusGained_BonusAccrualStopMinute.GetValueAtLevel(0.0f) * 60.0f));
    for (int32_t Minute = 0; Seconds > 0; ++Minute, Seconds -= 60)
    {
        const int32_t Interval = static_cast<int32_t>(BountyBonusGained_TimeIntervalKeyedPerMinute.GetValueAtLevel(static_cast<float>(Minute)));
        if (Interval > 0)
        {
            Bonus += static_cast<int32_t>(BountyBonusGained_BonusPerIntervalKeyedPerMinute.GetValueAtLevel(static_cast<float>(Minute))) * (FMath::Min(Seconds, 60) / Interval);
        }
    }
    return Bonus;
}

FVendettaBountyPuckTargetData* AFortAthenaMutator_Vendetta::FindBounty(const AFortPlayerStateAthena* Owner)
{
    TStructArray<FVendettaBountyPuckTargetData>& Entries = BountyPuckTargetingData.Entries;
    for (int32_t Index = 0; Owner && Index < Entries.Num(); ++Index)
    {
        if (static_cast<AFortPlayerStateAthena*>(Entries[Index].OwnerPlayerState) == Owner)
        {
            return &Entries[Index];
        }
    }
    return nullptr;
}

AFortPlayerStateAthena* AFortAthenaMutator_Vendetta::GetBountyPuckTarget(const FGuid& TrackerGuid)
{
    TStructArray<FVendettaBountyPuckTargetData>& Entries = BountyPuckTargetingData.Entries;
    for (int32_t Index = 0; TrackerGuid.IsValid() && Index < Entries.Num(); ++Index)
    {
        if (static_cast<const FGuid&>(Entries[Index].TrackerGuid) == TrackerGuid)
        {
            return Entries[Index].TargetPlayerState;
        }
    }
    return nullptr;
}

void AFortAthenaMutator_Vendetta::RemoveBounty(const AFortPlayerStateAthena* Owner)
{
#if WITH_SERVER_CODE
    FVendettaBountyPuckTargetingDataArray& Data = BountyPuckTargetingData;
    TStructArray<FVendettaBountyPuckTargetData>& Entries = Data.Entries;
    for (int32_t Index = Entries.Num() - 1; Index >= 0; --Index)
    {
        if (static_cast<AFortPlayerStateAthena*>(Entries[Index].OwnerPlayerState) == Owner)
        {
            Entries.RemoveAt(Index);
            Data.MarkArrayDirty();
        }
    }
    MatchStateOf(this).NearOwners.Remove(const_cast<AFortPlayerStateAthena*>(Owner));
#endif
}

void AFortAthenaMutator_Vendetta::SetBounty(AFortPlayerStateAthena* Owner, AFortPlayerStateAthena* Target, const FGuid& TrackerGuid)
{
#if WITH_SERVER_CODE
    RemoveBounty(Owner);
    FVendettaBountyPuckTargetingDataArray& Data = BountyPuckTargetingData;
    FVendettaBountyPuckTargetData& Entry = static_cast<TStructArray<FVendettaBountyPuckTargetData>&>(Data.Entries).AddDefaulted();
    Entry.ReplicationID = INDEX_NONE;
    Entry.ReplicationKey = INDEX_NONE;
    Entry.TrackerGuid = TrackerGuid;
    Entry.TargetPlayerState = Target;
    Entry.OwnerPlayerState = Owner;
    Entry.BonusReward = GetBountyBonus(Target);
    Data.MarkItemDirty(Entry);
    ForceNetUpdate();
#endif
}

// The settings call these the hunters' scores; the players' targets are picked by the same ones, as there are no others. Best guess
// at what they multiply: the distance (-1 a unit), each puck already on the target (-20000), the target's credits (0.05). Not used:
// HunterAIPreferredTargetScore and HunterAITargetEloScore, as what makes a target preferred isn't in the build and its rating isn't known.
AFortPlayerStateAthena* AFortAthenaMutator_Vendetta::SelectBountyTarget(AFortPlayerStateAthena* Owner)
{
#if WITH_SERVER_CODE
    AFortPlayerPawnAthena* const OwnerPawn = LivingPawnOf(Owner);
    if (!OwnerPawn)
    {
        return nullptr;
    }
    const bool bOwnerIsHunter = HunterOf(Owner) != nullptr;
    const FVector OwnerLocation = OwnerPawn->GetTransform().GetLocation();
    const float DistanceScore = HunterAITargetDistanceScore.GetValueAtLevel(0.0f);
    const float ExistingScore = HunterAIExistingTargetingBountyPuckScore.GetValueAtLevel(0.0f);
    const float CreditScore = HunterAITargetCreditValueScore.GetValueAtLevel(0.0f);
    TStructArray<FVendettaBountyPuckTargetData>& Entries = BountyPuckTargetingData.Entries;
    AFortPlayerStateAthena* Best = nullptr;
    float BestScore = 0.0f;
    for (AFortPlayerStateAthena* const Candidate : GetCompetitors(this))
    {
        AFortPlayerPawnAthena* const Pawn = Candidate != Owner && !AreTeammates(Candidate, Owner) ? LivingPawnOf(Candidate) : nullptr;
        if (!Pawn || (bOwnerIsHunter && HunterOf(Candidate)))
        {
            continue;
        }
        int32_t NumPucks = 0;
        for (int32_t Index = 0; Index < Entries.Num(); ++Index)
        {
            NumPucks += static_cast<AFortPlayerStateAthena*>(Entries[Index].TargetPlayerState) == Candidate ? 1 : 0;
        }
        const float Score = Distance2D(OwnerLocation, Pawn->GetTransform().GetLocation()) * DistanceScore + static_cast<float>(NumPucks) * ExistingScore + static_cast<float>(GetTokensForPlayer(Candidate)) * CreditScore;
        if (!Best || Score > BestScore)
        {
            Best = Candidate;
            BestScore = Score;
        }
    }
    return Best;
#else
    return nullptr;
#endif
}

void AFortAthenaMutator_Vendetta::GiveBountyPuckItem(AFortPlayerStateAthena* Owner, const FGuid& TrackerGuid)
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = PlayerControllerOf(Owner);
    AFortInventory* const Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    UFortWorldItemDefinition* const Definition = BountyPuckItemDef;
    if (!Inventory || !Definition || !FFortItemEntry::HasTrackerGuid())
    {
        return;
    }
    TArray<FGuid> OldPucks;
    for (UFortWorldItem* const Item : static_cast<TArray<UFortWorldItem*>&>(static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances))
    {
        FFortItemEntry* const Entry = Item ? &static_cast<FFortItemEntry&>(Item->ItemEntry) : nullptr;
        if (!Entry || static_cast<UFortItemDefinition*>(Entry->ItemDefinition) != static_cast<UFortItemDefinition*>(Definition))
        {
            continue;
        }
        if (static_cast<const FGuid&>(Entry->TrackerGuid) == TrackerGuid)
        {
            return;
        }
        OldPucks.Add(Entry->ItemGuid);
    }
    for (const FGuid& OldPuck : OldPucks)
    {
        PlayerController->RemoveInventoryItem(OldPuck, -1, false, true);
    }
    if (!TrackerGuid.IsValid())
    {
        return;
    }
    UFortWorldItem* const Puck = Cast<UFortWorldItem>(Definition->CreateTemporaryItemInstanceBP(1, 1));
    if (!Puck)
    {
        return;
    }
    // The weapon takes the item's TrackerGuid as it is equipped, and asks the mutator about it (B_Weapon_BountyPuck).
    static_cast<FFortItemEntry&>(Puck->ItemEntry).TrackerGuid = TrackerGuid;
    Puck->SetOwningControllerForTemporaryItem(PlayerController);
    Inventory->AddWorldItem(Puck);
#endif
}

// As UFortConversationTaskNode_GrantPlayerBounty::GrantPlayerBounty: who is tracked first, then the quests, whose abilities read it
// and end by themselves with the target.
void AFortAthenaMutator_Vendetta::GrantBountyQuests(AFortPlayerStateAthena* Owner, AFortPlayerStateAthena* Target, UFortItemDefinition* TargetQuest)
{
#if WITH_SERVER_CODE
    UFortControllerComponent_TransientQuests* const OwnerQuests = UFortControllerComponent_TransientQuests::Get(PlayerControllerOf(Owner));
    if (OwnerQuests && LivingPawnOf(Owner))
    {
        OwnerQuests->SetTrackedHunterBountyTarget(Target, Owner, GetBountyBonus(Target), static_cast<FBountyQuestSettings&>(BountyQuestSettings).ThreatRefreshRate.GetValueAtLevel(0.0f));
        OwnerQuests->GrantTransientQuest(ActiveBountyQuestToGrantDef);
    }
    UFortControllerComponent_TransientQuests* const TargetQuests = UFortControllerComponent_TransientQuests::Get(PlayerControllerOf(Target));
    if (!TargetQuests || !TargetQuest || !LivingPawnOf(Target))
    {
        return;
    }
    TArray<AFortPlayerStateAthena*>& Hunters = TargetQuests->TrackedBountyHunters;
    const bool bFirst = Hunters.Num() == 0;
    Hunters.AddUnique(Owner);
    if (bFirst)
    {
        FBountyQuestSettings& Settings = BountyQuestSettings;
        TargetQuests->GrantTransientQuest(TargetQuest);
        TargetQuests->StartPlayerBountyThreatLevelUpdates(Settings.MediumThreatRange.GetValueAtLevel(0.0f), Settings.HighThreatRange.GetValueAtLevel(0.0f), Settings.ThreatRefreshRate.GetValueAtLevel(0.0f));
    }
#endif
}

void AFortAthenaMutator_Vendetta::GiveBountyPuck(AFortPlayerStateAthena* Owner, bool bPreviousBountyWasCompleted)
{
#if WITH_SERVER_CODE
    if (!Owner || !IsPlaying(this) || !LivingPawnOf(Owner))
    {
        return;
    }
    AFortPlayerStateAthena* const Target = SelectBountyTarget(Owner);
    UVendettaPlayerComponent* const Component = UVendettaPlayerComponent::FindFor(ControllerOf(Owner));
    if (!Target)
    {
        // The timer asks again.
        RemoveBounty(Owner);
        if (Component)
        {
            Component->ClearActiveBountyPuckGuid();
            GiveBountyPuckItem(Owner, FGuid());
        }
        return;
    }
    const FGuid TrackerGuid = FGuid::NewGuid();
    SetBounty(Owner, Target, TrackerGuid);
    if (Component)
    {
        Component->SetActiveBountyPuckGuid(TrackerGuid, bPreviousBountyWasCompleted);
        GiveBountyPuckItem(Owner, TrackerGuid);
        if (HunterOf(Target))
        {
            UFortAthenaMutatorUtilities::GrantAccoladeToPlayer(this, HunterAIAsTargetAccoladeTag, PlayerControllerOf(Owner));
        }
    }
    if (AVendettaHunterAIBotController* const Hunter = HunterOf(Owner))
    {
        Hunter->SetBountyTarget(Target);
    }
    // On the next tick: the last bounty's quests end within the death that brings this one.
    const TWeakObjectPtr<AFortPlayerStateAthena> WeakOwner = Owner;
    const TWeakObjectPtr<AFortPlayerStateAthena> WeakTarget = Target;
    GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(reinterpret_cast<UObject*>(this), [this, WeakOwner, WeakTarget]
    {
        if (WeakOwner.Get() && WeakTarget.Get())
        {
            GrantBountyQuests(WeakOwner.Get(), WeakTarget.Get(), BountyTargetQuestToGrantDef);
        }
    }));
    UE_LOG(LogVendetta, Log, TEXT("Mando's Bounty: %s hunts %s, worth %d"), *ControllerOf(Owner)->GetName(), *ControllerOf(Target)->GetName(), GetBountyBonus(Target));
#endif
}

void AFortAthenaMutator_Vendetta::RegisterBountyPuckWeaponComponent(const FGuid& TrackerGuid, UActorComponent* BountyPuckWeaponComponent)
{
#if WITH_SERVER_CODE
    TStructArray<FVendettaBountyPuckTargetData>& Entries = BountyPuckTargetingData.Entries;
    bool bFound = false;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        if (static_cast<const FGuid&>(Entries[Index].TrackerGuid) == TrackerGuid)
        {
            Entries[Index].BountyPuckWeaponComponent = BountyPuckWeaponComponent;
            bFound = true;
        }
    }
    UE_LOG(LogVendetta, Log, TEXT("Mando's Bounty: a puck is out, its bounty is %s"), bFound ? TEXT("known") : TEXT("not known"));
#endif
}

void AFortAthenaMutator_Vendetta::UnregisterBountyPuckWeaponComponent(const FGuid& TrackerGuid, UActorComponent* BountyPuckWeaponComponent)
{
#if WITH_SERVER_CODE
    TStructArray<FVendettaBountyPuckTargetData>& Entries = BountyPuckTargetingData.Entries;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        if (static_cast<UActorComponent*>(Entries[Index].BountyPuckWeaponComponent) == BountyPuckWeaponComponent)
        {
            Entries[Index].BountyPuckWeaponComponent = nullptr;
        }
    }
#endif
}

// The intact body (15.30 0xFC6D20) leaves a dedicated server out of all it does.
void AFortAthenaMutator_Vendetta::OnGamePhaseChanged(uint8_t NewPhase)
{
#if WITH_SERVER_CODE
    FVendettaMatchState& State = MatchStateOf(this);
    UWorld* const World = GetWorld();
    if (!World)
    {
        return;
    }
    if (NewPhase >= EAthenaGamePhase::GetEndGame())
    {
        World->GetTimerManager().ClearTimer(State.HuntedStatusTimer);
        return;
    }
    // The playlist names no bot manager, and the storm phases' hunters are spawned through it.
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    if (GameMode && NewPhase >= EAthenaGamePhase::GetWarmup() && !GameMode->GetServerBotManager())
    {
        GameMode->CreateServerBotManager(nullptr, nullptr);
    }
    if (NewPhase < static_cast<uint8_t>(StartingBountyPuckGiveGamePhase) || State.bBountiesStarted)
    {
        return;
    }
    State.bBountiesStarted = true;
    for (AFortPlayerStateAthena* const PlayerState : GetCompetitors(this))
    {
        if (!HunterOf(PlayerState))
        {
            HandleInitNewPlayer(ControllerOf(PlayerState));
            GiveBountyPuck(PlayerState, false);
        }
    }
    World->GetTimerManager().SetTimer(State.HuntedStatusTimer, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Vendetta::UpdateHuntedStatuses), FMath::Max(UpdateIntervalHuntedStatus.GetValueAtLevel(0.0f), 0.1f), true);
    UE_LOG(LogVendetta, Log, TEXT("Mando's Bounty: the bounties start, %d of them"), static_cast<TStructArray<FVendettaBountyPuckTargetData>&>(BountyPuckTargetingData.Entries).Num());
#endif
}

void AFortAthenaMutator_Vendetta::FortGameStateAthena_OnClientPawnLoaded(AController* Controller)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* const PlayerState = PlayerStateOf(Controller);
    if (!PlayerState || HunterOf(PlayerState) || !IsPlaying(this))
    {
        return;
    }
    HandleInitNewPlayer(Controller);
    SetPlayerSpawned(PlayerState);
    if (!MatchStateOf(this).bBountiesStarted)
    {
        return;
    }
    // Back in the match: the bounty is still theirs, the puck was lost with the old pawn.
    if (const FVendettaBountyPuckTargetData* const Bounty = FindBounty(PlayerState))
    {
        const FGuid TrackerGuid = Bounty->TrackerGuid;
        GiveBountyPuckItem(PlayerState, TrackerGuid);
        GrantBountyQuests(PlayerState, Bounty->TargetPlayerState, BountyTargetQuestToGrantDef);
    }
    else
    {
        GiveBountyPuck(PlayerState, false);
    }
#endif
}

void AFortAthenaMutator_Vendetta::GrantEliminationAccolades(AFortPlayerStateAthena* Killer, AFortPlayerStateAthena* Victim, bool bWasTarget, bool bWasAllysTarget, bool bVictimHuntedKiller, int32_t VictimPlacement)
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = PlayerControllerOf(Killer);
    if (!PlayerController)
    {
        return;
    }
    FVendettaMatchState& State = MatchStateOf(this);
    const auto Grant = [this, PlayerController](const FGameplayTag& Tag) { UFortAthenaMutatorUtilities::GrantAccoladeToPlayer(this, Tag, PlayerController); };
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    if (bWasTarget)
    {
        Grant(EliminateMarkedTargetAccoladeTag);
        if (++State.TargetsEliminated.FindOrAdd(Killer) % 3 == 0)
        {
            Grant(EliminateThreeMarkedTargetAccoladeTag);
        }
        if (GameMode && static_cast<int32_t>(GameMode->SafeZonePhase) <= 1)
        {
            Grant(FirstStormPhaseTargetEliminationAccoladeTag);
        }
        const float StopMinute = BountyBonusGained_BonusAccrualStopMinute.GetValueAtLevel(0.0f);
        int32_t MaxBonus = static_cast<int32_t>(BountyBonusGained_BaseBonusValue.GetValueAtLevel(0.0f));
        for (int32_t Minute = 0; Minute < static_cast<int32_t>(StopMinute); ++Minute)
        {
            const int32_t Interval = static_cast<int32_t>(BountyBonusGained_TimeIntervalKeyedPerMinute.GetValueAtLevel(static_cast<float>(Minute)));
            MaxBonus += Interval > 0 ? static_cast<int32_t>(BountyBonusGained_BonusPerIntervalKeyedPerMinute.GetValueAtLevel(static_cast<float>(Minute))) * (60 / Interval) : 0;
        }
        if (GetBountyBonus(Victim) >= MaxBonus)
        {
            Grant(MaxBountyBonusTargetEliminationAccoladeTag);
        }
    }
    else if (bWasAllysTarget)
    {
        Grant(ClearFriendlyBountyAccoladeTag);
    }
    if (HunterOf(Victim))
    {
        if (Victim == MasterHunterPlayerState.Get())
        {
            Grant(EliminateMasterHunterAccoladeTag);
        }
        else
        {
            Grant(EliminateHunterAIAccoladeTag);
        }
        if (++State.HuntersEliminated.FindOrAdd(Killer) % 3 == 0)
        {
            Grant(EliminateThreeHunterAIsAccoladeTag);
        }
        if (bVictimHuntedKiller)
        {
            Grant(EliminateYourHunterHunterAIAccoladeTag);
        }
    }
    else if (VictimPlacement == 1)
    {
        Grant(EliminateTopPlayerAccoladeTag);
    }
    else if (VictimPlacement > 1 && VictimPlacement <= 3)
    {
        Grant(EliminateATopThreePlayerAccoladeTag);
    }
#endif
}

// The build's (15.30 0xFC32C0) only goes on to Wick's Bounty's, which takes the life and pays the credits out. The bounty itself is
// what is missing after it.
void AFortAthenaMutator_Vendetta::CommonDeadPawn(AFortPawn* DeadPawn)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* const Victim = DeadPawn ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(DeadPawn->PlayerState))) : nullptr;
    AFortPlayerStateAthena* const Killer = Victim ? GetKillerOfDeadPlayerIfEnemy(Victim) : nullptr;
    const FWaxPlayerDataEntry* const VictimData = FindPlayerData(Victim);
    const int32_t VictimPlacement = VictimData ? static_cast<int32_t>(VictimData->TokenBasedPlacement) : 0;
    const int32_t KillerTokens = GetTokensForPlayer(Killer);
    // A dead player's own standing, before the life is gone from it.
    const int32_t Bonus = GetBountyBonus(Victim);
    VendettaCommonDeadPawn(this, DeadPawn);
    if (!Victim || !VictimData)
    {
        return;
    }
    const int32_t Reward = Killer ? GetTokensForPlayer(Killer) - KillerTokens : 0;
    const bool bIsMasterHunter = Victim == MasterHunterPlayerState.Get();
    const FVendettaBountyPuckTargetData* const VictimBounty = FindBounty(Victim);
    const bool bVictimHuntedKiller = Killer && VictimBounty && static_cast<AFortPlayerStateAthena*>(VictimBounty->TargetPlayerState) == Killer;

    TArray<AFortPlayerStateAthena*> Owners;
    TStructArray<FVendettaBountyPuckTargetData>& Entries = BountyPuckTargetingData.Entries;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        // Whoever is gone from the match leaves an entry without an owner; UpdateHuntedStatuses, which takes those out, stops
        // with the end game.
        AFortPlayerStateAthena* const Owner = Entries[Index].OwnerPlayerState;
        if (Owner && static_cast<AFortPlayerStateAthena*>(Entries[Index].TargetPlayerState) == Victim)
        {
            Owners.Add(Owner);
        }
    }
    const bool bWasTarget = Killer && Owners.Contains(Killer);
    bool bWasAllysTarget = false;
    for (AFortPlayerStateAthena* const Owner : Owners)
    {
        bWasAllysTarget = bWasAllysTarget || (Killer && !bWasTarget && AreTeammates(Owner, Killer));
    }
    if (bWasTarget || bWasAllysTarget)
    {
        SetTokensForPlayer(Killer, GetTokensForPlayer(Killer) + Bonus);
        UE_LOG(LogVendetta, Log, TEXT("Mando's Bounty: %s takes the bounty on %s, %d and %d more, and has %d"), *GetNameSafe(ControllerOf(Killer)), *GetNameSafe(ControllerOf(Victim)), Reward, Bonus, GetTokensForPlayer(Killer));
    }
    GrantEliminationAccolades(Killer, Victim, bWasTarget, bWasAllysTarget, bVictimHuntedKiller, VictimPlacement);

    // The next bounty of whoever hunted the dead player.
    for (AFortPlayerStateAthena* const Owner : Owners)
    {
        RemoveBounty(Owner);
        GiveBountyPuck(Owner, Owner == Killer);
        UVendettaPlayerComponent* const Component = UVendettaPlayerComponent::FindFor(ControllerOf(Owner));
        if (!Component)
        {
            continue;
        }
        const FVendettaBountyPuckTargetData* const Next = FindBounty(Owner);
        const bool bTeamsBounty = Killer && AreTeammates(Owner, Killer);
        Component->ClientOnBountyPuckTargetDied(Victim, Killer, Next ? static_cast<AFortPlayerStateAthena*>(Next->TargetPlayerState) : nullptr, bTeamsBounty ? Reward : 0, bTeamsBounty ? Bonus : 0);
        if (bTeamsBounty && Owner != Killer)
        {
            Component->ClientOnBountyPuckReceivedByAlly(Victim, Killer, Bonus);
        }
    }
    UVendettaPlayerComponent* const KillerComponent = Killer ? UVendettaPlayerComponent::FindFor(ControllerOf(Killer)) : nullptr;
    if (KillerComponent && bWasAllysTarget)
    {
        KillerComponent->ClientOnBountyPuckReceivedByAlly(Victim, Killer, Bonus);
    }
    else if (KillerComponent && !bWasTarget)
    {
        KillerComponent->ClientOnKilledNonTarget(Victim, Reward);
    }

    if (HunterOf(Victim))
    {
        // A hunter doesn't come back (its IsRespawningAllowed).
        RemoveBounty(Victim);
        if (bIsMasterHunter)
        {
            OnMasterHunterDied(Killer);
        }
    }
    else if (UVendettaPlayerComponent* const VictimComponent = UVendettaPlayerComponent::FindFor(ControllerOf(Victim)))
    {
        VictimComponent->ClientPlayDeathMusic(Killer && Killer == MasterHunterPlayerState.Get() ? static_cast<UObject*>(LocalPlayerKilledByMasterHunterSound) : static_cast<UObject*>(LocalPlayerKilledSound));
    }
#endif
}

void AFortAthenaMutator_Vendetta::UpdateHuntedStatuses()
{
#if WITH_SERVER_CODE
    if (!IsPlaying(this))
    {
        return;
    }
    FVendettaMatchState& State = MatchStateOf(this);
    const TArray<AFortPlayerStateAthena*> Competitors = GetCompetitors(this);
    // The entries of who is gone.
    RemoveBounty(nullptr);

    // Who left, or has nobody to hunt: another bounty. A dead target who comes back keeps the one on them, and one on the last
    // life has no lives left and is still in.
    TArray<AFortPlayerStateAthena*> Without;
    for (AFortPlayerStateAthena* const Owner : Competitors)
    {
        const FVendettaBountyPuckTargetData* const Bounty = FindBounty(Owner);
        const FWaxPlayerDataEntry* const TargetData = Bounty ? FindPlayerData(Bounty->TargetPlayerState) : nullptr;
        const bool bTargetIsIn = TargetData && ControllerOf(Bounty->TargetPlayerState)
            && (LivingPawnOf(Bounty->TargetPlayerState) || (!HunterOf(Bounty->TargetPlayerState) && static_cast<int32_t>(TargetData->CurrentLives) > 0));
        if (!bTargetIsIn && LivingPawnOf(Owner) && Owner != MasterHunterPlayerState.Get())
        {
            Without.Add(Owner);
        }
    }
    for (AFortPlayerStateAthena* const Owner : Without)
    {
        AVendettaHunterAIBotController* const Hunter = HunterOf(Owner);
        if (!Hunter || !HasOwnedTag(reinterpret_cast<AActor*>(LivingPawnOf(Owner)), CantinaHunterAIGameplayTag) || bGiveCantinaHunterAIBountyPuck.GetValueAtLevel(0.0f) > 0.0f)
        {
            GiveBountyPuck(Owner, false);
        }
    }

    struct FStatus
    {
        EVendettaHuntedStatus Hunted = EVendettaHuntedStatus::NotHunted;
        EVendettaHuntedStatus ByMaster = EVendettaHuntedStatus::NotHunted;
    };
    TMap<AFortPlayerStateAthena*, FStatus> Statuses;
    const float EnterDistance = HunterEnterNearDistance.GetValueAtLevel(0.0f);
    const float ExitDistance = HunterExitNearDistance.GetValueAtLevel(0.0f);
    TStructArray<FVendettaBountyPuckTargetData>& Entries = BountyPuckTargetingData.Entries;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        AFortPlayerStateAthena* const Owner = Entries[Index].OwnerPlayerState;
        AFortPlayerStateAthena* const Target = Entries[Index].TargetPlayerState;
        AFortPlayerPawnAthena* const OwnerPawn = LivingPawnOf(Owner);
        AFortPlayerPawnAthena* const TargetPawn = LivingPawnOf(Target);
        Entries[Index].BonusReward = GetBountyBonus(Target);
        EVendettaHuntedStatus Status = EVendettaHuntedStatus::NotHunted;
        if (OwnerPawn && TargetPawn)
        {
            const float Distance = Distance2D(OwnerPawn->GetTransform().GetLocation(), TargetPawn->GetTransform().GetLocation());
            const bool bNear = Distance <= (State.NearOwners.Contains(Owner) ? ExitDistance : EnterDistance);
            Status = bNear ? EVendettaHuntedStatus::Hunted_Near : EVendettaHuntedStatus::Hunted_Far;
            if (bNear)
            {
                State.NearOwners.Add(Owner);
            }
            else
            {
                State.NearOwners.Remove(Owner);
            }
            FStatus& TargetStatus = Statuses.FindOrAdd(Target);
            EVendettaHuntedStatus& Kind = Owner == MasterHunterPlayerState.Get() ? TargetStatus.ByMaster : TargetStatus.Hunted;
            Kind = FMath::Max(Kind, Status);
        }
        if (UVendettaPlayerComponent* const Component = UVendettaPlayerComponent::FindFor(ControllerOf(Owner)))
        {
            Component->SetHunterStatus(Status);
        }
    }

    // Each player hears of the squad's, their own among them.
    for (AFortPlayerStateAthena* const Viewer : Competitors)
    {
        UVendettaPlayerComponent* const Component = UVendettaPlayerComponent::FindFor(ControllerOf(Viewer));
        for (AFortPlayerStateAthena* const Member : Component ? Competitors : TArray<AFortPlayerStateAthena*>())
        {
            if (!AreTeammates(Viewer, Member))
            {
                continue;
            }
            const FStatus* const Status = Statuses.Find(Member);
            Component->SetHuntedStatus(Member, Status ? Status->Hunted : EVendettaHuntedStatus::NotHunted, Status ? Status->ByMaster : EVendettaHuntedStatus::NotHunted);
            const FVendettaBountyPuckTargetData* const Bounty = FindBounty(Member);
            AFortPlayerPawnAthena* const TargetPawn = Bounty ? LivingPawnOf(Bounty->TargetPlayerState) : nullptr;
            const FVector Location = TargetPawn ? TargetPawn->GetTransform().GetLocation() : FVector();
            const FVector2D Location2D(Location.X, Location.Y);
            Component->SetBountyTargetLocation(Member, TargetPawn ? &Location2D : nullptr);
        }
        if (Component)
        {
            Component->GetOwner()->ForceNetUpdate();
        }
    }
    TrySpawnMasterHunter();
#endif
}

UEnvQueryInstanceBlueprintWrapper* AFortAthenaMutator_Vendetta::RunSpawnQuery(UEnvQuery* Query, UFunction* Handler)
{
#if WITH_SERVER_CODE
    UEnvQueryInstanceBlueprintWrapper* const Instance = Query && Handler ? UEnvQueryManager::RunEQSQuery(this, Query, this, EEnvQueryRunMode::RandomBest25Pct, nullptr) : nullptr;
    if (!Instance || UEnvQueryManager::IsQueryRunning(Instance) == TOptional<bool>(false))
    {
        return nullptr;
    }
    FMulticastScriptDelegate& Finished = Instance->OnQueryFinishedEvent;
    Finished.AddUniqueDynamic(this, Handler->GetFName());
    return Instance;
#else
    return nullptr;
#endif
}

void AFortAthenaMutator_Vendetta::SetQueryParam(UEnvQueryInstanceBlueprintWrapper* Query, FVendettaEQSQueryData& Data, float Scale)
{
    Query->SetNamedParam(Data.ParameterName, Data.ParameterValue.GetValueAtLevel(0.0f) * Scale);
}

APawn* AFortAthenaMutator_Vendetta::SpawnHunterAI(UClass* SpawnerData, const FVector& Location)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    if (!GameMode || !SpawnerData || !UFortServerBotManagerAthena::HasSpawnAI() || !UFortAthenaAISpawnerData::HasCreateComponentListFromClass())
    {
        return nullptr;
    }
    if (!GameMode->GetServerBotManager())
    {
        GameMode->CreateServerBotManager(nullptr, nullptr);
    }
    UFortServerBotManagerAthena* const BotManager = UFortServerBotManagerAthena::GetServerBotManager(reinterpret_cast<UObject*>(this));
    UObject* const Components = BotManager ? UFortAthenaAISpawnerData::CreateComponentListFromClass(SpawnerData, reinterpret_cast<UObject*>(BotManager)) : nullptr;
    // SpawnAI turns a zero rotation down.
    return Components ? BotManager->SpawnAI(Location, FRotator(0.0f, 1.0f, 0.0f), Components) : nullptr;
#else
    return nullptr;
#endif
}

bool AFortAthenaMutator_Vendetta::GetMasterHunterTargetLocation(FVector& OutLocation)
{
    AFortPlayerPawnAthena* const Pawn = LivingPawnOf(Cast<AFortPlayerStateAthena>(VendettaMatchState.MasterHunterTarget.Get()));
    if (!Pawn)
    {
        return false;
    }
    OutLocation = Pawn->GetTransform().GetLocation();
    return true;
}

// The Mandalorian comes for the player with the most credits, once those are enough.
void AFortAthenaMutator_Vendetta::TrySpawnMasterHunter()
{
#if WITH_SERVER_CODE
    FVendettaMatchState& State = MatchStateOf(this);
    AFortGameStateAthena* const GameState = GameStateOf(this);
    if (!GameState || State.bMasterHunterPending || MasterHunterPlayerState.Get() || GameState->GetServerWorldTimeSeconds() < State.NextMasterHunterTime)
    {
        return;
    }
    AFortPlayerStateAthena* Leader = nullptr;
    for (AFortPlayerStateAthena* const PlayerState : GetCompetitors(this))
    {
        if (!HunterOf(PlayerState) && LivingPawnOf(PlayerState) && GetTokensForPlayer(PlayerState) > GetTokensForPlayer(Leader))
        {
            Leader = PlayerState;
        }
    }
    // Not by the level of the goal and the first credits (0 to 3): its row goes on to 4 (8000, 10000, 12500, 15000 from 1), the team size.
    if (!Leader || static_cast<float>(GetTokensForPlayer(Leader)) < MasterHunterSpawnScoreThreshold.GetValueAtLevel(static_cast<float>(GetTeamSize())))
    {
        return;
    }
    State.MasterHunterTarget = reinterpret_cast<UObject*>(Leader);
    UEnvQueryInstanceBlueprintWrapper* const Query = RunSpawnQuery(MasterHunterSpawnLocationQuery, OnMasterHunterQueryFinishedFunction);
    if (!Query)
    {
        State.NextMasterHunterTime = GameState->GetServerWorldTimeSeconds() + MasterHunterRetrySpawnDelayDuration.GetValueAtLevel(0.0f);
        UE_LOG(LogVendetta, Warning, TEXT("Mando's Bounty: the Mandalorian's spawn query didn't run"));
        return;
    }
    State.bMasterHunterPending = true;
    SetQueryParam(Query, MasterHunterSpawnLocationQueryGridHalfSizeData, 1.0f);
    SetQueryParam(Query, MasterHunterSpawnDistanceFromLeadingPlayerLocationMinData, 1.0f);
    SetQueryParam(Query, MasterHunterSpawnDistanceFromLeadingPlayerLocationMaxData, 1.0f);
    // The query's storm test takes the circle by it, and the mutator has no setting for it.
    const AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    Query->SetNamedParam(FName(L"SafeZoneIndex"), GameMode ? static_cast<float>(static_cast<int32_t>(GameMode->SafeZonePhase)) : 0.0f);
#endif
}

void AFortAthenaMutator_Vendetta::SpawnMasterHunter(const FVector& Location)
{
#if WITH_SERVER_CODE
    FVendettaMatchState& State = MatchStateOf(this);
    AFortPlayerStateAthena* const Target = Cast<AFortPlayerStateAthena>(State.MasterHunterTarget.Get());
    APawn* const Pawn = LivingPawnOf(Target) ? SpawnHunterAI(MasterHunterAISpawnerData, Location) : nullptr;
    AFortPlayerStateAthena* const Master = Pawn ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Pawn->PlayerState))) : nullptr;
    if (!Master)
    {
        State.NextMasterHunterTime = GameStateOf(this)->GetServerWorldTimeSeconds() + MasterHunterRetrySpawnDelayDuration.GetValueAtLevel(0.0f);
        UE_LOG(LogVendetta, Log, TEXT("Mando's Bounty: the Mandalorian didn't come (%s)"), !LivingPawnOf(Target) ? TEXT("the leader is dead") : Pawn ? TEXT("he has no player state") : TEXT("SpawnAI made no pawn"));
        return;
    }
    // The client's OnRep (15.30 0xFC8790) announces him.
    MasterHunterPlayerState = Master;
    SetBounty(Master, Target, FGuid::NewGuid());
    if (AVendettaHunterAIBotController* const Hunter = HunterOf(Master))
    {
        Hunter->SetBountyTarget(Target);
    }
    GrantBountyQuests(Master, Target, MasterHunterTargetQuestToGrantDef);
    UFortAthenaMutatorUtilities::GrantAccoladeToPlayer(this, LeadingPlayerAtMasterHunterSpawnAccoladeTag, PlayerControllerOf(Target));
    ForceNetUpdate();
    UE_LOG(LogVendetta, Log, TEXT("Mando's Bounty: the Mandalorian comes for %s, who has %d credits"), *ControllerOf(Target)->GetName(), GetTokensForPlayer(Target));
#endif
}

void AFortAthenaMutator_Vendetta::OnMasterHunterDied(AFortPlayerStateAthena* Killer)
{
#if WITH_SERVER_CODE
    FVendettaMatchState& State = MatchStateOf(this);
    MasterHunterPlayerState = nullptr;
    State.NextMasterHunterTime = GameStateOf(this)->GetServerWorldTimeSeconds() + MasterHunterRespawnDelayDuration.GetValueAtLevel(0.0f);
    if (UFunction* const Function = FindStaticFunction_MulticastOnMasterHunterDied())
    {
        Reflection::FParams Params(Function);
        Params.Set(L"MasterHuntersKiller", Killer);
        Params.Call(this);
    }
    ForceNetUpdate();
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_Vendetta::execOnMasterHunterQueryFinished)
{
    P_GET_OBJECT(UEnvQueryInstanceBlueprintWrapper, QueryInstance);
    P_GET_PROPERTY(UByteProperty, QueryStatus);
    P_FINISH;
    P_NATIVE_BEGIN;
    AFortAthenaMutator_Vendetta* const This = static_cast<AFortAthenaMutator_Vendetta*>(Context);
    FVendettaMatchState& State = MatchStateOf(This);
    State.bMasterHunterPending = false;
    const TArray<FVector> Locations = QueryInstance ? QueryInstance->GetResultsAsLocations() : TArray<FVector>();
    if (Locations.Num() > 0 && IsPlaying(This))
    {
        This->SpawnMasterHunter(Locations[0]);
    }
    else if (AFortGameStateAthena* const GameState = GameStateOf(This))
    {
        State.NextMasterHunterTime = GameState->GetServerWorldTimeSeconds() + This->MasterHunterRetrySpawnDelayDuration.GetValueAtLevel(0.0f);
        UE_LOG(LogVendetta, Log, TEXT("Mando's Bounty: no place for the Mandalorian yet"));
    }
    P_NATIVE_END;
}

// Coins nobody earned go to a place in the storm circle away from the players, in heaps of MaxWaxPickupValue at most.
void AFortAthenaMutator_Vendetta::SpawnWaxPickup(const FVector& Location, const FRotator& Rotation, int32_t NumTokens, AFortPlayerPawnAthena* DeadPawn)
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = GameStateOf(this);
    // Before the first circle the query has nothing to look around.
    if (!GameState || !AFortGameStateAthena::HasSafeZoneIndicator() || !static_cast<AFortSafeZoneIndicator*>(GameState->SafeZoneIndicator))
    {
        SpawnOneWaxPickup(Location, Rotation, NumTokens, DeadPawn);
        return;
    }
    const int32_t MaxValue = bAllowWaxPickupSplit.GetValueAtLevel(0.0f) > 0.0f ? static_cast<int32_t>(MaxWaxPickupValue.GetValueAtLevel(0.0f)) : 0;
    for (int32_t Left = NumTokens; Left > 0;)
    {
        const int32_t Heap = MaxValue > 0 ? FMath::Min(Left, MaxValue) : Left;
        Left -= Heap;
        FindWaxPickupLocation(Heap);
    }
#endif
}

void AFortAthenaMutator_Vendetta::FindWaxPickupLocation(int32_t NumTokens)
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = GameStateOf(this);
    AFortSafeZoneIndicator* const Indicator = GameState && IsPlaying(this) ? static_cast<AFortSafeZoneIndicator*>(GameState->SafeZoneIndicator) : nullptr;
    if (!Indicator)
    {
        return;
    }
    UEnvQuery* const Template = bUsePerfAlternateWaxPickupSpawnLocationQuery.GetValueAtLevel(0.0f) > 0.0f ? WaxPickupSpawnLocationQueryPerfAlternate : WaxPickupSpawnLocationQuery;
    UEnvQueryInstanceBlueprintWrapper* const Query = RunSpawnQuery(Template, OnWaxPickupQueryFinishedFunction);
    if (!Query)
    {
        const FVector Center = Indicator->GetSafeZoneCenter();
        SpawnOneWaxPickup(Center, FRotator(), NumTokens, nullptr);
        return;
    }
    // Best guess at what the multipliers (0.2 to 0.75) are of: the circle's radius.
    const float Radius = Indicator->Radius;
    SetQueryParam(Query, WaxPickupSpawnLocationQueryGridSpaceBetweenMultiplierData, Radius);
    SetQueryParam(Query, WaxPickupSpawnLocationQueryGridHalfSizeMultiplierData, Radius);
    SetQueryParam(Query, WaxPickupMaxDistFromSafeZoneIndicatorCenterMultiplierData, Radius);
    SetQueryParam(Query, WaxPickupMinDistFromAllPlayersMultiplierData, Radius);
    SetQueryParam(Query, WaxPickupMinDistFromAllOtherWaxPickupsMultiplierData, Radius);
    FVendettaPendingCoins Pending;
    Pending.Query = reinterpret_cast<UObject*>(Query);
    Pending.NumTokens = NumTokens;
    MatchStateOf(this).PendingCoins.Add(Pending);
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_Vendetta::execOnWaxPickupQueryFinished)
{
    P_GET_OBJECT(UEnvQueryInstanceBlueprintWrapper, QueryInstance);
    P_GET_PROPERTY(UByteProperty, QueryStatus);
    P_FINISH;
    P_NATIVE_BEGIN;
    AFortAthenaMutator_Vendetta* const This = static_cast<AFortAthenaMutator_Vendetta*>(Context);
    TArray<FVendettaPendingCoins>& PendingCoins = MatchStateOf(This).PendingCoins;
    int32_t NumTokens = 0;
    for (int32_t Index = PendingCoins.Num() - 1; Index >= 0; --Index)
    {
        if (PendingCoins[Index].Query.Get() == reinterpret_cast<UObject*>(QueryInstance))
        {
            NumTokens = PendingCoins[Index].NumTokens;
            PendingCoins.RemoveAt(Index);
        }
    }
    const TArray<FVector> Locations = QueryInstance ? QueryInstance->GetResultsAsLocations() : TArray<FVector>();
    if (NumTokens > 0 && Locations.Num() > 0)
    {
        This->SpawnOneWaxPickup(Locations[0], FRotator(), NumTokens, nullptr);
        UE_LOG(LogVendetta, Log, TEXT("Mando's Bounty: %d credits lie at (%.0f, %.0f, %.0f)"), NumTokens, Locations[0].X, Locations[0].Y, Locations[0].Z);
    }
    else if (NumTokens > 0 && This->GetWorld())
    {
        FTimerHandle RetryTimer;
        This->GetWorld()->GetTimerManager().SetTimer(RetryTimer, FTimerDelegate::CreateUObject(This, &AFortAthenaMutator_Vendetta::FindWaxPickupLocation, NumTokens),
            FMath::Max(This->WaxPickupRetrySpawnDelayDuration.GetValueAtLevel(0.0f), 0.1f), false);
    }
    P_NATIVE_END;
}

// The hunters at Kit's Cantina stay there. Best guess: the mutator's tree for them and its radii, around the place's volume.
void AFortAthenaMutator_Vendetta::SetupCantinaHunterAI(AVendettaHunterAIBotController* Hunter)
{
#if WITH_SERVER_CODE
    AActor* Cantina = nullptr;
    const FGameplayTag PlaceTag = CantinaPOILocationTag;
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(this, AFortPoiVolume::StaticClass()))
    {
        AFortPoiVolume* const Volume = static_cast<AFortPoiVolume*>(Actor);
        Cantina = !Cantina && static_cast<const FGameplayTagContainer&>(Volume->LocationTags).HasTag(PlaceTag) ? Actor : Cantina;
    }
    const auto SetFloat = [Hunter](const wchar_t* FunctionName, const wchar_t* ParameterName, float Value)
    {
        if (UFunction* const Function = FindObject<UFunction>(nullptr, FunctionName))
        {
            Reflection::FParams Params(Function);
            Params.Set(ParameterName, Value);
            Params.Call(Hunter);
        }
    };
    UFunction* const FollowFunction = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotController:SetLeashActorToFollow");
    if (Cantina && FollowFunction)
    {
        Reflection::FParams Params(FollowFunction);
        Params.Set(L"ActorToFollow", Cantina);
        Params.Set(L"LeashLocationUpdateRate", 0.0f);
        Params.Set(L"LocalOffset", FVector());
        Params.Call(Hunter);
        SetFloat(L"/Script/FortniteGame.FortAthenaAIBotController:SetRadialLeashInnerRadius", L"InnerRadius", HunterAICantinaPOIRadialInnerLeashRadius.GetValueAtLevel(0.0f));
        SetFloat(L"/Script/FortniteGame.FortAthenaAIBotController:SetRadialLeashOuterRadius", L"OuterRadius", HunterAICantinaPOIRadialOuterLeashRadius.GetValueAtLevel(0.0f));
    }
    if (UObject* const Tree = HunterAICantinaBehaviorTree)
    {
        Hunter->RunBehaviorTree(Tree);
    }
    UE_LOG(LogVendetta, Log, TEXT("Mando's Bounty: %s stays at the Cantina (%s)"), *Hunter->GetName(), Cantina ? *Cantina->GetName() : TEXT("no volume"));
#endif
}

void AFortAthenaMutator_Vendetta::OnHunterAIPawnLoaded(AVendettaHunterAIBotController* Hunter)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* const PlayerState = PlayerStateOf(reinterpret_cast<AController*>(Hunter));
    if (!PlayerState || !IsPlaying(this) || FindPlayerData(PlayerState))
    {
        return;
    }
    SetupInitialPlayerDataForPlayer(PlayerState);
    // Which hunter it is: a tag of its spawner's gameplay effect (GE_Vendetta_Closer_SetupTag), which the pawn has once the spawn is
    // through.
    const TWeakObjectPtr<AVendettaHunterAIBotController> WeakHunter = Hunter;
    GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(reinterpret_cast<UObject*>(this), [this, WeakHunter]
    {
        AVendettaHunterAIBotController* const Spawned = WeakHunter.Get();
        AFortPlayerStateAthena* const SpawnedState = PlayerStateOf(reinterpret_cast<AController*>(Spawned));
        AActor* const Pawn = reinterpret_cast<AActor*>(LivingPawnOf(SpawnedState));
        if (!Spawned || !Pawn)
        {
            return;
        }
        int32_t Tokens = 0;
        const int32_t ValueSize = FScalableFloat::StaticStruct()->GetStructureSize();
        const FScriptMapLayout Layout = FScriptMap::GetScriptLayout(sizeof(FGameplayTag), alignof(FGameplayTag), ValueSize, alignof(void*));
        const FScriptMap& StartingTokens = HunterAIGameplayTagToStartingTokenMap;
        for (int32_t Index = 0; Index < StartingTokens.GetMaxIndex(); ++Index)
        {
            uint8_t* const Pair = StartingTokens.IsValidIndex(Index) ? StartingTokens.GetData(Index, Layout) : nullptr;
            if (Pair && HasOwnedTag(Pawn, *reinterpret_cast<const FGameplayTag*>(Pair)))
            {
                Tokens = static_cast<int32_t>(reinterpret_cast<FScalableFloat*>(Pair + Layout.ValueOffset)->GetValueAtLevel(0.0f));
            }
        }
        SetTokensForPlayer(SpawnedState, Tokens);
        const bool bCantina = HasOwnedTag(Pawn, CantinaHunterAIGameplayTag);
        UE_LOG(LogVendetta, Log, TEXT("Mando's Bounty: the hunter %s is in, worth %d credits%s"), *Spawned->GetName(), Tokens, bCantina ? TEXT(", at the Cantina") : TEXT(""));
        if (bCantina)
        {
            SetupCantinaHunterAI(Spawned);
        }
        if (!FindBounty(SpawnedState) && (!bCantina || bGiveCantinaHunterAIBountyPuck.GetValueAtLevel(0.0f) > 0.0f))
        {
            GiveBountyPuck(SpawnedState, false);
        }
        FTimerHandle TargetTimer;
        GetWorld()->GetTimerManager().SetTimer(TargetTimer, FTimerDelegate::CreateUObject(Spawned, &AVendettaHunterAIBotController::UpdateBountyTarget), FMath::Max(static_cast<float>(Spawned->UpdateBountyTargetInterval), 1.0f), true);
    }));
#endif
}

void AFortAthenaMutator_Vendetta::OnGamePhaseChangedHK(AFortAthenaMutator_Vendetta* This, uint8_t NewPhase)
{
    VendettaOnGamePhaseChanged(This, NewPhase);
    This->OnGamePhaseChanged(NewPhase);
}

uint8_t AFortAthenaMutator_Vendetta::FortGameStateAthena_OnClientPawnLoadedHK(AFortAthenaMutator_Vendetta* This, AController* Controller)
{
    const uint8_t Answer = VendettaOnClientPawnLoaded(This, Controller);
    This->FortGameStateAthena_OnClientPawnLoaded(Controller);
    return Answer;
}

void AFortAthenaMutator_Vendetta::CommonDeadPawnHK(AFortAthenaMutator_Vendetta* This, AFortPawn* DeadPawn)
{
    This->CommonDeadPawn(DeadPawn);
}

void AFortAthenaMutator_Vendetta::SpawnWaxPickupHK(AFortAthenaMutator_Vendetta* This, const FVector& Location, const FRotator& Rotation, int32_t NumTokens, AFortPlayerPawnAthena* DeadPawn)
{
    This->SpawnWaxPickup(Location, Rotation, NumTokens, DeadPawn);
}

DEFINE_FUNCTION(AFortAthenaMutator_Vendetta::execRegisterBountyPuckWeaponComponent)
{
    P_GET_STRUCT(FGuid, TrackerGuid);
    P_GET_OBJECT(UActorComponent, BountyPuckWeaponComponent);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Vendetta*>(Context)->RegisterBountyPuckWeaponComponent(TrackerGuid, BountyPuckWeaponComponent);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Vendetta::execUnregisterBountyPuckWeaponComponent)
{
    P_GET_STRUCT(FGuid, TrackerGuid);
    P_GET_OBJECT(UActorComponent, BountyPuckWeaponComponent);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Vendetta*>(Context)->UnregisterBountyPuckWeaponComponent(TrackerGuid, BountyPuckWeaponComponent);
    P_NATIVE_END;
}

void AFortAthenaMutator_Vendetta::HookVTables()
{
#if WITH_SERVER_CODE
    UObject* const Default = StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default)
    {
        return;
    }
    if (!IsAvailable() || Natives::AFortAthenaMutator_Wax_OnClientPawnLoadedIndex < 0 || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        UE_LOG(LogVendetta, Warning, TEXT("Finder: Mando's Bounty isn't restored (a member, Wick's Bounty's setup, the loaded pawn's slot or FFrame::Step is missing)"));
        return;
    }
    // OnGamePhaseChanged's slot is the one the base's UFunction calls.
    UFunction* const PhaseFunction = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortAthenaMutator_GameModeBase:OnGamePhaseChanged");
    const auto Calls = PhaseFunction && PhaseFunction->GetNativeFunc() ? Finder::DecodedVirtualCallDisplacements(reinterpret_cast<uintptr_t>(PhaseFunction->GetNativeFunc())) : std::vector<int32_t>();
    const int32_t PhaseIndex = Calls.size() == 1 && Calls.front() % 8 == 0 ? Calls.front() / 8 : -1;
    if (PhaseIndex < 0)
    {
        UE_LOG(LogVendetta, Warning, TEXT("Finder: OnGamePhaseChanged's slot not found, Mando's Bounty isn't restored"));
        return;
    }
    // The playlists' mutator is a Blueprint child, which shares the native class's vtable.
    void** const VTable = *reinterpret_cast<void***>(Default);
    const int32_t LoadedIndex = Natives::AFortAthenaMutator_Wax_OnClientPawnLoadedIndex;
    VendettaOnGamePhaseChanged = reinterpret_cast<decltype(VendettaOnGamePhaseChanged)>(VTable[PhaseIndex]);
    VendettaOnClientPawnLoaded = reinterpret_cast<decltype(VendettaOnClientPawnLoaded)>(VTable[LoadedIndex]);
    VendettaCommonDeadPawn = reinterpret_cast<decltype(VendettaCommonDeadPawn)>(VTable[CommonDeadPawnIndex]);
    Hooks::SwapVTable(L"AFortAthenaMutator_Vendetta::OnGamePhaseChanged", VTable, PhaseIndex, reinterpret_cast<void*>(&OnGamePhaseChangedHK));
    Hooks::SwapVTable(L"AFortAthenaMutator_Vendetta::FortGameStateAthena_OnClientPawnLoaded", VTable, LoadedIndex, reinterpret_cast<void*>(&FortGameStateAthena_OnClientPawnLoadedHK));
    Hooks::SwapVTable(L"AFortAthenaMutator_Vendetta::CommonDeadPawn", VTable, CommonDeadPawnIndex, reinterpret_cast<void*>(&CommonDeadPawnHK));
    Hooks::SwapVTable(L"AFortAthenaMutator_Vendetta::SpawnWaxPickup", VTable, SpawnWaxPickupIndex(), reinterpret_cast<void*>(&SpawnWaxPickupHK));
    // Their execs are the build's shared stub: each gets a native of its own.
    if (UFunction* const Function = FindStaticFunction_RegisterBountyPuckWeaponComponent())
    {
        Function->SetNativeFunc(&execRegisterBountyPuckWeaponComponent);
    }
    if (UFunction* const Function = FindStaticFunction_UnregisterBountyPuckWeaponComponent())
    {
        Function->SetNativeFunc(&execUnregisterBountyPuckWeaponComponent);
    }
    UVendettaPlayerComponent::HookNatives();
    UEnvQueryContext_VendettaLeadingPlayerLocation::HookVTables();
    const UFunction* const Signature = Finder::ResolveClassFunctionMap() && UEnvQueryInstanceBlueprintWrapper::HasOnQueryFinishedEvent() ? UEnvQueryInstanceBlueprintWrapper::GetQueryFinishedSignature() : nullptr;
    if (Signature)
    {
        OnMasterHunterQueryFinishedFunction = StaticClass()->AddNativeFunction(L"OnMasterHunterQueryFinished", &execOnMasterHunterQueryFinished, Signature);
        OnWaxPickupQueryFinishedFunction = StaticClass()->AddNativeFunction(L"OnWaxPickupQueryFinished", &execOnWaxPickupQueryFinished, Signature);
    }
    UE_LOG(LogVendetta, Log, TEXT("Finder: Mando's Bounty's server half is stripped, restored (OnGamePhaseChanged slot 0x%X, loaded pawn slot 0x%X, CommonDeadPawn slot 0x%X, spawn queries %s)"), PhaseIndex, LoadedIndex, CommonDeadPawnIndex,
        OnMasterHunterQueryFinishedFunction && OnWaxPickupQueryFinishedFunction ? TEXT("bound") : TEXT("not bound"));
#endif
}
