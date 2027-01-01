#include "pch.h"
#include "Player/FortControllerComponent_InventoryService.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "BackendRequest.h"
#include "Containers/Map.h"
#include "Engine/CurveTable.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "GameFramework/PlayerState.h"
#include "GameThread.h"
#include "Items/FortInventory.h"
#include "Items/FortItemDefinition.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CString.h"
#include "Misc/Guid.h"
#include "Natives.h"
#include "Online/NotForLicensees/FortMcpConfig.h"
#include "Packed.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortPlayerController.h"
#include "Quests/FortQuestManager.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "Templates/SharedPointer.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/StructOnScope.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);

#if WITH_SERVER_CODE
// Epic keeps the balance in the stash inventory of the sidecar's inventory service. 15.00 (CL-14835335) holds the component's part
// (RequestGlobalCurrencyStash 0x1FCB660) and the sidecar's requests, but nothing makes the UFortInventoryManager they go
// through (UFortGameInstance::InventoryManager, +0x4B8, is only ever zeroed), so that request ends at its check for one and Core
// asks the same routes itself. The build's component has no member for what is below.
namespace
{
    enum class EGlobalCurrencyStashState : uint8_t
    {
        Locking,
        Locked,
        // Another server has it, or the backend has no such account or route: nothing is sent any more.
        Lost,
        Released
    };

    struct FGlobalCurrencyStash
    {
        FString AccountId;
        FWeakObjectPtr Component;
        FWeakObjectPtr World;
        EGlobalCurrencyStashState State = EGlobalCurrencyStashState::Locking;
        // What the backend had when it was locked, and what the match has added or taken since.
        int32_t StashBalance = 0;
        int32_t Change = 0;
        // Epic's TransientBonusCurrency: held on top of the balance, spent first and never kept. An unreflected member from 15.20
        // (15.21 +0x12C, which HandleOnItemCountChanged 0x2042620 takes off what is held).
        int32_t TransientBonusCurrency = 0;
        // The bars in the inventory when it was last looked at.
        int32_t HeldCount = 0;
        int32_t SentBalance = 0;
        int32_t Failures = 0;
        // The inventory changes by Core's own doing.
        bool bAdjusting = false;
        bool bRestoreDue = false;
        bool bUpdateDue = false;
        bool bUpdateInFlight = false;
        bool bReleasing = false;
    };

    using FGlobalCurrencyStashPtr = TSharedPtr<FGlobalCurrencyStash, ESPMode::ThreadSafe>;
}

static TMap<FString, FGlobalCurrencyStashPtr> GlobalCurrencyStashes;

// A few pickups in a row are one update.
static constexpr float StashUpdateDelay = 3.0f;
static constexpr float StashRetryDelay = 10.0f;
static constexpr int32_t StashReleaseTries = 6;

static void SendStashUpdate(const FGlobalCurrencyStashPtr& Stash);

static int32_t MaxGlobalCurrency()
{
    const UFortResourceItemDefinition* const Currency = UFortControllerComponent_InventoryService::GetDefaultGlobalCurrencyItemDefinition();
    return Currency ? Currency->GetMaxStackSize() : 0;
}

static int32_t StashTarget(const FGlobalCurrencyStash& Stash)
{
    return FMath::Clamp(Stash.StashBalance + Stash.Change, 0, MaxGlobalCurrency());
}

// What the inventory should hold.
static int32_t HeldTarget(const FGlobalCurrencyStash& Stash)
{
    return StashTarget(Stash) + Stash.TransientBonusCurrency;
}

static bool SetStashTimer(const FGlobalCurrencyStashPtr& Stash, float Delay, void (*Function)(const FGlobalCurrencyStashPtr&))
{
    UWorld* const World = static_cast<UWorld*>(Stash->World.Get());
    if (!World)
    {
        return false;
    }
    FTimerHandle TimerHandle;
    World->GetTimerManager().SetTimer(TimerHandle, FTimerDelegate::CreateLambda([Stash, Function]() { Function(Stash); }), Delay, false);
    return true;
}

static void SendStashRequest(const FGlobalCurrencyStashPtr& Stash, const wchar_t* Verb, const wchar_t* What, const wchar_t* Route, const FString& Body,
    void (*OnAnswer)(const FGlobalCurrencyStashPtr&, uint32_t, const FString&))
{
    // The backend tells the servers apart by these (the sidecar's 0xFFE980 sends both).
    static const FString Headers = []
    {
        const FGuid Id = FGuid::NewGuid();
        return FString::Printf(TEXT("X-Epic-MachineID: %08X%08X\r\nX-Epic-ProcessID: %08X%08X"), Id.A, Id.B, Id.C, Id.D);
    }();
    BackendRequest::SendReport(Verb, FString::Printf(TEXT("%s of %s's bars"), What, *Stash->AccountId), FString::Printf(TEXT("/api/inventory/v1/%s/stash/%s?build=%u"), *Stash->AccountId, Route, Packed::Changelist()),
        Body, Headers, FFortMcpConfig::DedicatedServerClientId, FFortMcpConfig::DedicatedServerClientSecret, [Stash, OnAnswer](uint32_t Status, bool, const FString& Answer)
    {
        GameThread::Enqueue([Stash, OnAnswer, Status, Answer]() { OnAnswer(Stash, Status, Answer); });
    });
}

// No answer, and a backend in trouble, may answer later. Any other refusal is final.
static bool IsWorthRetrying(uint32_t Status)
{
    return Status == 0 || Status == 408 || Status == 429 || Status >= 500;
}

static void QueueStashUpdate(const FGlobalCurrencyStashPtr& Stash, float Delay)
{
    if (!Stash->bUpdateDue && Stash->State == EGlobalCurrencyStashState::Locked)
    {
        Stash->bUpdateDue = SetStashTimer(Stash, Delay, [](const FGlobalCurrencyStashPtr& Due)
        {
            Due->bUpdateDue = false;
            SendStashUpdate(Due);
        });
    }
}

static void OnStashUpdated(const FGlobalCurrencyStashPtr& Stash, uint32_t Status, const FString&)
{
    Stash->bUpdateInFlight = false;
    if (Stash->State != EGlobalCurrencyStashState::Locked)
    {
        return;
    }
    if (Status >= 200 && Status < 300)
    {
        Stash->Failures = 0;
        if (Stash->bReleasing || Stash->SentBalance != StashTarget(*Stash))
        {
            SendStashUpdate(Stash);
        }
        return;
    }
    // Not known to have arrived. The update names the balance, so it may be sent twice.
    Stash->SentBalance = -1;
    if (!IsWorthRetrying(Status) || (Stash->bReleasing && ++Stash->Failures >= StashReleaseTries))
    {
        UE_LOG(LogFort, Warning, TEXT("Bars: %s's balance of %d can't be kept (HTTP %u)"), *Stash->AccountId, StashTarget(*Stash), Status);
        Stash->State = EGlobalCurrencyStashState::Lost;
        return;
    }
    QueueStashUpdate(Stash, StashRetryDelay);
}

// Sends the balance if the backend hasn't got it, and else unlocks the stash of a player who left.
static void SendStashUpdate(const FGlobalCurrencyStashPtr& Stash)
{
    if (Stash->State != EGlobalCurrencyStashState::Locked || Stash->bUpdateInFlight)
    {
        return;
    }
    const int32_t Balance = StashTarget(*Stash);
    if (Balance != Stash->SentBalance)
    {
        Stash->SentBalance = Balance;
        Stash->bUpdateInFlight = true;
        SendStashRequest(Stash, L"POST", TEXT("update"), TEXT("update"), FString::Printf(TEXT("{\"updates\":{\"/globalcash\":%d}}"), Balance), &OnStashUpdated);
    }
    else if (Stash->bReleasing)
    {
        Stash->State = EGlobalCurrencyStashState::Released;
        SendStashRequest(Stash, L"DELETE", TEXT("unlock"), TEXT("lock"), FString(), [](const FGlobalCurrencyStashPtr&, uint32_t, const FString&) {});
        UE_LOG(LogFort, Log, TEXT("Bars: %s left with %d (%+d this match)"), *Stash->AccountId, Balance, Balance - Stash->StashBalance);
    }
}

// Makes the inventory hold what the player has.
static void RestoreHeldCurrency(const FGlobalCurrencyStashPtr& Stash)
{
    Stash->bRestoreDue = false;
    UFortControllerComponent_InventoryService* const Component = static_cast<UFortControllerComponent_InventoryService*>(Stash->Component.Get());
    AFortPlayerController* const Controller = Component ? Cast<AFortPlayerController>(Component->GetOwner()) : nullptr;
    UFortResourceItemDefinition* const Currency = UFortControllerComponent_InventoryService::GetDefaultGlobalCurrencyItemDefinition();
    if (!Controller || !Currency || !static_cast<AFortInventory*>(Controller->WorldInventory))
    {
        return;
    }
    // A player who is out has no inventory to show them in. One on the bus has no pawn either.
    AFortPawn* const Pawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(Controller->GetPawn()));
    UClass* const AircraftClass = UFortControllerComponent_Aircraft::StaticClass();
    const TArray<UActorComponent*> Aircraft = !Pawn && AircraftClass ? Controller->GetComponentsByClass(AircraftClass) : TArray<UActorComponent*>();
    if (Pawn ? Pawn->IsDead() : Aircraft.Num() == 0 || !static_cast<UFortControllerComponent_Aircraft*>(Aircraft[0])->IsInAircraft())
    {
        return;
    }
    const int32_t Missing = HeldTarget(*Stash) - Component->GetGlobalCurrencyBalance();
    Stash->bAdjusting = true;
    if (Missing > 0)
    {
        UFortKismetLibrary::K2_GiveItemToPlayer(Controller, Currency, Missing, false);
    }
    else if (Missing < 0)
    {
        UFortKismetLibrary::K2_RemoveItemFromPlayer(Controller, Currency, -Missing, true);
    }
    Stash->bAdjusting = false;
    Stash->HeldCount = Component->GetGlobalCurrencyBalance();
}

static void ChangeStash(const FGlobalCurrencyStashPtr& Stash, int32_t Delta)
{
    Stash->Change += Delta;
    if (Stash->State == EGlobalCurrencyStashState::Locked)
    {
        Stash->Change = StashTarget(*Stash) - Stash->StashBalance;
    }
    // A player holds no more than a stack of both.
    Stash->TransientBonusCurrency = FMath::Clamp(Stash->TransientBonusCurrency, 0, MaxGlobalCurrency() - StashTarget(*Stash));
    QueueStashUpdate(Stash, StashUpdateDelay);
}

static void LockStash(const FGlobalCurrencyStashPtr& Stash);

// Bars picked up or paid out to the player: Athena.GoldBars.Collected (Quest_S15_W1_VR_Q03, Quest_S15_Cosmos_Q03b,
// Milestone_CollectGold), and bars the player pays: Athena.GoldBars.Spent (Quest_S15_Transient_Guide_Spend). The count is the
// bars'. No Blueprint sends them, and of the build's code only the native tags (15.00 CL-14835335 0x267185D, 0x267187B) are left.
static void SendCurrencyStatEvent(const AFortPlayerController* Controller, const wchar_t* TagName, int32_t Count)
{
    UFortRegisteredPlayerInfo* const PlayerInfo = Controller ? static_cast<UFortRegisteredPlayerInfo*>(Controller->MyPlayerInfo) : nullptr;
    UFortQuestManager* const QuestManager = PlayerInfo && Count > 0 ? PlayerInfo->GetAthenaQuestManager() : nullptr;
    const FName Tag(TagName, FNAME_Find);
    if (!QuestManager || Tag.IsNone())
    {
        return;
    }
    FGameplayTagContainer TargetTags;
    TargetTags.AddTag(FGameplayTag{ Tag });
    bool QuestActive = false;
    bool QuestCompleted = false;
    QuestManager->SendComplexCustomStatEvent(nullptr, FGameplayTagContainer(), TargetTags, QuestActive, QuestCompleted, Count);
    UE_LOG(LogFort, Log, TEXT("Bars: %s, %d by %s: %s"), TagName, Count, *Controller->GetName(), QuestCompleted ? TEXT("completes a quest's objective") : QuestActive ? TEXT("counts for a quest") : TEXT("no quest asks for it"));
}

static void OnStashLocked(const FGlobalCurrencyStashPtr& Stash, uint32_t Status, const FString& Answer)
{
    if (Stash->State != EGlobalCurrencyStashState::Locking)
    {
        return;
    }
    const FString Balance = Status >= 200 && Status < 300 ? BackendRequest::JsonField(Answer, TEXT("globalcash")) : FString();
    if (Balance.IsEmpty())
    {
        // Nothing is sent before the balance is known, so what the backend has can't be written over.
        if (!Stash->bReleasing && IsWorthRetrying(Status) && SetStashTimer(Stash, StashRetryDelay, &LockStash))
        {
            return;
        }
        UE_LOG(LogFort, Warning, TEXT("Bars: %s's balance can't be read (HTTP %u), this match's bars aren't kept"), *Stash->AccountId, Status);
        Stash->State = EGlobalCurrencyStashState::Lost;
        return;
    }
    Stash->State = EGlobalCurrencyStashState::Locked;
    Stash->StashBalance = FCString::Atoi(*Balance);
    Stash->SentBalance = Stash->StashBalance;
    ChangeStash(Stash, 0);
    UE_LOG(LogFort, Log, TEXT("Bars: %s has %d, and %+d from the match so far"), *Stash->AccountId, Stash->StashBalance, Stash->Change);
    RestoreHeldCurrency(Stash);
}

static void LockStash(const FGlobalCurrencyStashPtr& Stash)
{
    if (Stash->State == EGlobalCurrencyStashState::Locking)
    {
        SendStashRequest(Stash, L"POST", TEXT("lock"), TEXT("lock"), TEXT("{}"), &OnStashLocked);
    }
}

// The player's stash in this match, locked when first asked for. None for a bot, and none where Epic's setup (0x1FCD490) leaves
// the component off: in Creative and in Party Royale.
static FGlobalCurrencyStashPtr StashOf(UFortControllerComponent_InventoryService* Component)
{
    const AFortPlayerController* const Controller = Cast<AFortPlayerController>(Component->GetOwner());
    const APlayerState* const PlayerState = Controller ? static_cast<APlayerState*>(Controller->PlayerState) : nullptr;
    const FString AccountId = PlayerState && !PlayerState->bIsABot ? PlayerState->UniqueId.ToString() : FString();
    AFortGameModeAthena* const GameMode = BackendRequest::IsAccountId(AccountId) ? AFortGameModeAthena::GetCurrent(Component) : nullptr;
    UWorld* const World = GameMode ? GameMode->GetWorld() : nullptr;
    if (!World)
    {
        return FGlobalCurrencyStashPtr();
    }
    if (const FGlobalCurrencyStashPtr* const Known = GlobalCurrencyStashes.Find(AccountId); Known && (*Known)->State != EGlobalCurrencyStashState::Released && (*Known)->World.Get() == World)
    {
        if ((*Known)->Component.Get() != Component)
        {
            // The player is back before the stash was unlocked.
            (*Known)->Component = Component;
            (*Known)->bReleasing = false;
            (*Known)->HeldCount = Component->GetGlobalCurrencyBalance();
        }
        return *Known;
    }
    const AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    const UFortPlaylistAthena* const Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    if (!Playlist || Playlist->IsSocialGameType() || AFortPlayerControllerAthena::IsCreativeMatch(GameMode))
    {
        return FGlobalCurrencyStashPtr();
    }
    const FGlobalCurrencyStashPtr Stash = MakeShared<FGlobalCurrencyStash, ESPMode::ThreadSafe>();
    Stash->AccountId = AccountId;
    Stash->Component = Component;
    Stash->World = World;
    Stash->HeldCount = Component->GetGlobalCurrencyBalance();
    GlobalCurrencyStashes.Add(AccountId, Stash);
    LockStash(Stash);
    return Stash;
}
#endif

UFortControllerComponent_InventoryService* UFortControllerComponent_InventoryService::GetInventoryServiceComponent(const AFortPlayerController* FortPC)
{
    if (!FortPC || !StaticClass())
    {
        return nullptr;
    }
    const TArray<UActorComponent*> Components = FortPC->GetComponentsByClass(StaticClass());
    return Components.Num() > 0 ? static_cast<UFortControllerComponent_InventoryService*>(Components[0]) : nullptr;
}

UFortResourceItemDefinition* UFortControllerComponent_InventoryService::GetDefaultGlobalCurrencyItemDefinition()
{
    UFunction* const Function = StaticClass() ? FindStaticFunction_GetDefaultGlobalCurrencyItemDefinition() : nullptr;
    if (!Function)
    {
        return nullptr;
    }
    Reflection::FParams Params(Function);
    return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<UFortResourceItemDefinition*>(L"ReturnValue") : nullptr;
}

UCurveTable* UFortControllerComponent_InventoryService::GetDefaultCurrencyPayoutTable()
{
    UFunction* const Function = StaticClass() ? FindStaticFunction_GetDefaultCurrencyPayoutTable() : nullptr;
    if (!Function)
    {
        return nullptr;
    }
    Reflection::FParams Params(Function);
    return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<UCurveTable*>(L"ReturnValue") : nullptr;
}

int32_t UFortControllerComponent_InventoryService::GetGlobalCurrencyBalance() const
{
    const AFortPlayerController* const Controller = Cast<AFortPlayerController>(GetOwner());
    AFortInventory* const Inventory = Controller ? static_cast<AFortInventory*>(Controller->WorldInventory) : nullptr;
    const UFortResourceItemDefinition* const Currency = GetDefaultGlobalCurrencyItemDefinition();
    return Inventory && Currency ? Inventory->GetItemQuantity(Currency) : 0;
}

bool UFortControllerComponent_InventoryService::ModifyGlobalCurrency(int32_t Delta)
{
#if WITH_SERVER_CODE
    AFortPlayerController* const Controller = Cast<AFortPlayerController>(GetOwner());
    UFortResourceItemDefinition* const Currency = GetDefaultGlobalCurrencyItemDefinition();
    if (!Controller || !static_cast<AFortInventory*>(Controller->WorldInventory) || !Currency || Controller->Role != ROLE_Authority)
    {
        return false;
    }
    const int32_t Balance = GetGlobalCurrencyBalance();
    const FGlobalCurrencyStashPtr Stash = StashOf(this);
    const auto Changed = [&]
    {
        const int32_t Now = GetGlobalCurrencyBalance();
        if (Stash)
        {
            Stash->bAdjusting = false;
            Stash->HeldCount = Now;
            const int32_t FromBonus = FMath::Clamp(Balance - Now, 0, Stash->TransientBonusCurrency);
            Stash->TransientBonusCurrency -= FromBonus;
            ChangeStash(Stash, Now - Balance + FromBonus);
        }
        return Now - Balance;
    };
    if (Delta < 0)
    {
        if (Balance < -Delta)
        {
            return false;
        }
        if (Stash)
        {
            Stash->bAdjusting = true;
        }
        // Forced: the definition's bCanBeDropped is false.
        UFortKismetLibrary::K2_RemoveItemFromPlayer(Controller, Currency, -Delta, true);
        const int32_t Paid = -Changed();
        SendCurrencyStatEvent(Controller, L"Athena.GoldBars.Spent", Paid);
        return Paid == -Delta;
    }
    // Default.ResourceWadCap: what is above it isn't given, or it would lie on the ground as a second stack.
    const int32_t Given = FMath::Min(Delta, Currency->GetMaxStackSize() - Balance);
    if (Given <= 0)
    {
        return Delta == 0;
    }
    if (Stash)
    {
        Stash->bAdjusting = true;
    }
    UFortKismetLibrary::K2_GiveItemToPlayer(Controller, Currency, Given, true);
    const int32_t Added = Changed();
    OnGlobalCurrencyEarned(Added);
    return Added > 0;
#else
    return false;
#endif
}

void UFortControllerComponent_InventoryService::OnGlobalCurrencyEarned(int32_t Count)
{
#if WITH_SERVER_CODE
    if (Count > 0 && Member_TotalCurrencyEarnedData.IsAvailable() && FGlobalCurrencyTrackedData::HasTotalCurrencyEarnedInMatch())
    {
        TotalCurrencyEarnedData.TotalCurrencyEarnedInMatch += Count;
    }
    SendCurrencyStatEvent(Cast<AFortPlayerController>(GetOwner()), L"Athena.GoldBars.Collected", Count);
#endif
}

void UFortControllerComponent_InventoryService::PayGlobalCurrency(int32_t Payout)
{
#if WITH_SERVER_CODE
    const AFortPlayerController* const Controller = Cast<AFortPlayerController>(GetOwner());
    AFortPawn* const Pawn = Controller && Payout > 0 ? Cast<AFortPawn>(reinterpret_cast<UObject*>(Controller->GetPawn())) : nullptr;
    if (Pawn && !Pawn->IsDead())
    {
        ModifyGlobalCurrency(Payout);
    }
    else if (const FGlobalCurrencyStashPtr Stash = Controller && Payout > 0 ? StashOf(this) : FGlobalCurrencyStashPtr())
    {
        ChangeStash(Stash, Payout);
        OnGlobalCurrencyEarned(Payout);
    }
#endif
}

int32_t UFortControllerComponent_InventoryService::GetCurrencyPayoutsValueForRow(FName RowName, float EvalInput) const
{
    UCurveTable* const Table = GetDefaultCurrencyPayoutTable();
    if (!Table || !FCurveTableRowHandle::StaticStruct())
    {
        return 0;
    }
    // The C++ handle is a reflection shell, so its memory is the build's struct's.
    FStructOnScope RowOnScope(FCurveTableRowHandle::StaticStruct());
    FCurveTableRowHandle& Row = *reinterpret_cast<FCurveTableRowHandle*>(RowOnScope.GetStructMemory());
    Row.CurveTable = Table;
    Row.RowName = RowName;
    float Value = 0.0f;
    return Row.Eval(EvalInput, &Value, L"GetCurrencyPayoutsValueForRow") ? FMath::TruncToInt(Value) : 0;
}

void UFortControllerComponent_InventoryService::OnInventoryUpdated()
{
#if WITH_SERVER_CODE
    const FGlobalCurrencyStashPtr Stash = StashOf(this);
    if (!Stash || Stash->bAdjusting)
    {
        return;
    }
    const int32_t Held = GetGlobalCurrencyBalance();
    const int32_t Before = Stash->HeldCount;
    Stash->HeldCount = Held;
    if (Held > Before)
    {
        ChangeStash(Stash, Held - Before);
        OnGlobalCurrencyEarned(Held - Before);
    }
    // Bars only go through ModifyGlobalCurrency. An inventory emptied by the match (the bus, an elimination) keeps the account's:
    // they come back once the player has a pawn.
    if (Held < HeldTarget(*Stash) && !Stash->bRestoreDue)
    {
        Stash->bRestoreDue = SetStashTimer(Stash, 0.000001f, &RestoreHeldCurrency);
    }
#endif
}

void UFortControllerComponent_InventoryService::GrantTransientMatchStartBonusCurrency(const AFortGameStateAthena& GameState)
{
#if WITH_SERVER_CODE
    const UFortPlaylistAthena* const Playlist = AFortGameStateAthena::HasCurrentPlaylist() ? GameState.GetCurrentPlaylist() : nullptr;
    const int32_t Bonus = Playlist && UFortPlaylistAthena::HasTransientMatchStartBonusCurrency() ? FMath::TruncToInt(Playlist->TransientMatchStartBonusCurrency.GetValueAtLevel(0.0f)) : 0;
    const FGlobalCurrencyStashPtr Stash = Bonus > 0 ? StashOf(this) : FGlobalCurrencyStashPtr();
    if (!Stash)
    {
        return;
    }
    Stash->TransientBonusCurrency = Bonus;
    ChangeStash(Stash, 0);
    if (!Stash->bRestoreDue)
    {
        Stash->bRestoreDue = SetStashTimer(Stash, 0.000001f, &RestoreHeldCurrency);
    }
    UE_LOG(LogFort, Log, TEXT("Bars: %s starts the match with %d more"), *Stash->AccountId, Stash->TransientBonusCurrency);
#endif
}

void UFortControllerComponent_InventoryService::ReleaseGlobalCurrencyStash()
{
#if WITH_SERVER_CODE
    for (const TPair<FString, FGlobalCurrencyStashPtr>& Entry : GlobalCurrencyStashes)
    {
        const FGlobalCurrencyStashPtr& Stash = Entry.Value;
        if (Stash->Component.Get() == this)
        {
            // After the leaving, which may give the player their place and its bars.
            Stash->bReleasing = true;
            SetStashTimer(Stash, 1.0f, &SendStashUpdate);
            return;
        }
    }
#endif
}

// Best guess: the row's keys go from the first place to the tenth (20 bars down to 8), so places beyond the last key's pay
// nothing. The place is set once (AFortPlayerStateAthena::SetPlace 0x2167060).
void UFortControllerComponent_InventoryService::HandlePlacementChanged(AFortPlayerStateAthena* FortPlayerState, int32_t NewPlacement)
{
#if WITH_SERVER_CODE
    // Epic's limit is in GetCurrencyPayoutsValueForRow (21.40 0x148D8A4F0): 0 for an EvalInput above the row's number of keys. Core's
    // evaluates past the last key, so the last paid place is fixed here.
    constexpr int32_t LastPaidPlacement = 10;
    const AFortPlayerController* const Controller = Cast<AFortPlayerController>(GetOwner());
    if (!Controller || !FortPlayerState || static_cast<APlayerState*>(Controller->PlayerState) != FortPlayerState || NewPlacement < 1 || NewPlacement > LastPaidPlacement)
    {
        return;
    }
    const int32_t Payout = GetCurrencyPayoutsValueForRow(FName(L"MatchTopPlacement"), static_cast<float>(NewPlacement));
    if (Payout <= 0)
    {
        return;
    }
    PayGlobalCurrency(Payout);
    UE_LOG(LogFort, Log, TEXT("Bars: place %d pays %s %d"), NewPlacement, *Controller->GetName(), Payout);
#endif
}

UObject* UFortAthenaAIRuntimeParametersComponent::GetOrCreateAIRuntimeParameters(UClass* InParametersClass)
{
    if (Natives::UFortAthenaAIRuntimeParametersComponent_GetOrCreateAIRuntimeParameters)
    {
        // Level 0 and conflict behaviour 2, as DropLootOnDeath (15.21 0x1DC2580) and 21.40's payout pass.
        // Without a CRC it uses a zeroed one of its own; 16.20's has that inlined away and writes through the pointer.
        uint32_t CRC = 0;
        return Natives::UFortAthenaAIRuntimeParametersComponent_GetOrCreateAIRuntimeParameters(this, &InParametersClass, 0, 2, &CRC);
    }
    const TArray<UObject*>& Extracted = ExtractedRuntimeParameters;
    for (UObject* const Parameters : Extracted)
    {
        if (Parameters && Parameters->IsA(InParametersClass))
        {
            return Parameters;
        }
    }
    return nullptr;
}

void UFortAthenaAIRuntimeParametersComponent::ResolveNatives()
{
    if (StaticClass() && HasExtractedRuntimeParameters())
    {
        Finder::ResolveGetOrCreateAIRuntimeParametersLive(Member_ExtractedRuntimeParameters.GetOffsetChecked());
    }
}

FName UFortControllerComponent_InventoryService::GetKilledPawnCurrencyPayoutRowName(const AFortPlayerPawn& KilledPawn)
{
    // As 21.40's (0x148D8B490): an AI that isn't one of the match's players has its own, or none.
    AController* const Controller = KilledPawn.Controller;
    const AFortAthenaAIBotController* const Bot = Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(Controller));
    if (!Bot || Bot->IsAnAthenaGameParticipant())
    {
        return FName(L"PlayerKill");
    }
    UClass* const ParametersClass = UFortAthenaAIRuntimeParameters_Inventory::StaticClass();
    UClass* const ComponentClass = UFortAthenaAIRuntimeParametersComponent::HasExtractedRuntimeParameters() ? UFortAthenaAIRuntimeParametersComponent::StaticClass() : nullptr;
    const TArray<UActorComponent*> Components = ParametersClass && ComponentClass ? reinterpret_cast<const AActor*>(Bot)->GetComponentsByClass(ComponentClass) : TArray<UActorComponent*>();
    UObject* const Parameters = Components.Num() > 0 ? static_cast<UFortAthenaAIRuntimeParametersComponent*>(Components[0])->GetOrCreateAIRuntimeParameters(ParametersClass) : nullptr;
    const UFortAthenaAIRuntimeParameters_Inventory* const Inventory = Parameters && Parameters->IsA(ParametersClass) ? static_cast<UFortAthenaAIRuntimeParameters_Inventory*>(Parameters) : nullptr;
    return Inventory && Inventory->bShouldDropCurrencyOnDeath ? static_cast<FName>(Inventory->CurrencyPayoutRowName) : FName();
}

// Nothing reads the two settings in the build. A player's come from the playlist's game data: Default.Currency.GenerateOnDeath (0 in
// Battle Lab, Creative and Air Royale) and, from 15.10, Default.Currency.NumDeathsThatDrop (1: one who comes back leaves
// none the next time). The class's own, which the bots have, are 1 and -1, for every death.
bool UFortControllerComponent_InventoryService::TakeDeathThatDropsCurrency() const
{
    if (Member_ShouldDropCurrencyOnDeath.IsAvailable() && static_cast<const FScalableFloat&>(ShouldDropCurrencyOnDeath).GetValueAtLevel(0.0f) <= 0.0f)
    {
        return false;
    }
    const float NumDeaths = Member_NumDeathsThatDropCurrency.IsAvailable() ? static_cast<const FScalableFloat&>(NumDeathsThatDropCurrency).GetValueAtLevel(0.0f) : -1.0f;
    if (NumDeaths < 0.0f)
    {
        return true;
    }
    // Epic's count isn't a reflected member.
    static TMap<FWeakObjectPtr, int32_t> DeathsThatDroppedCurrency;
    int32_t& Deaths = DeathsThatDroppedCurrency.FindOrAdd(FWeakObjectPtr(this));
    if (static_cast<float>(Deaths) >= NumDeaths)
    {
        return false;
    }
    ++Deaths;
    return true;
}

// Best guess: Epic's caller (the CVar Athena.GenerateCurrencyOnPawnDeath's reader) is stripped. The bars are new ones: the
// eliminated player keeps their own.
void UFortControllerComponent_InventoryService::GenerateCurrencyOnPawnDeath(AFortPlayerPawn* KilledPawn, const AController* KilledController)
{
#if WITH_SERVER_CODE
    UFortResourceItemDefinition* const Currency = KilledPawn && StaticClass() ? GetDefaultGlobalCurrencyItemDefinition() : nullptr;
    const FName RowName = Currency ? GetKilledPawnCurrencyPayoutRowName(*KilledPawn) : FName();
    if (RowName == FName())
    {
        return;
    }
    const TArray<UActorComponent*> Components = KilledController ? KilledController->GetComponentsByClass(StaticClass()) : TArray<UActorComponent*>();
    if (Components.Num() > 0 && !static_cast<const UFortControllerComponent_InventoryService*>(Components[0])->TakeDeathThatDropsCurrency())
    {
        UE_LOG(LogFort, Log, TEXT("Bars: %s leaves none (this mode or this death)"), *KilledPawn->GetName());
        return;
    }
    const int32_t Payout = static_cast<const UFortControllerComponent_InventoryService*>(StaticClass()->GetDefaultObject())->GetCurrencyPayoutsValueForRow(RowName);
    if (Payout > 0)
    {
        UFortKismetLibrary::K2_SpawnPickupInWorld(KilledPawn, Currency, Payout, KilledPawn->GetTransform().GetLocation(), FVector(0.0f, 0.0f, 0.0f), 0, true, true, false);
        UE_LOG(LogFort, Log, TEXT("Bars: %s leaves %d (%s)"), *KilledPawn->GetName(), Payout, *RowName.ToString());
    }
#endif
}

DEFINE_FUNCTION(UFortControllerComponent_InventoryService::execHandlePlacementChanged)
{
    P_GET_OBJECT(AFortPlayerStateAthena, Z_Param_FortPlayerState);
    P_GET_PROPERTY(UIntProperty, Z_Param_NewPlacement);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortControllerComponent_InventoryService*>(Context)->HandlePlacementChanged(Z_Param_FortPlayerState, Z_Param_NewPlacement);
    P_NATIVE_END;
}

void UFortControllerComponent_InventoryService::HookNatives()
{
#if WITH_SERVER_CODE
    // 15.00 (CL-14835335): the exec (0x2F85A20) is shared by six functions with these parameters, so only this one's native is set.
    UFunction* const Function = StaticClass() ? FindStaticFunction_HandlePlacementChanged() : nullptr;
    if (!Function)
    {
        return;
    }
    UFortAthenaAIRuntimeParametersComponent::ResolveNatives();
    if (!Finder::ExecHasNoBody(Function) && !Finder::StrippedCallIn(reinterpret_cast<uintptr_t>(Function->GetNativeFunc()), &Finder::IsStubFunction))
    {
        UE_LOG(LogFort, Log, TEXT("Finder: UFortControllerComponent_InventoryService::HandlePlacementChanged is native in this build"));
        return;
    }
    Function->SetNativeFunc(&execHandlePlacementChanged);
    UE_LOG(LogFort, Log, TEXT("Hook UFortControllerComponent_InventoryService::HandlePlacementChanged: native"));
#endif
}
