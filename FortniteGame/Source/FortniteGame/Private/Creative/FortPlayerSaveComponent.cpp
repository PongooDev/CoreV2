#include "pch.h"
#include "Creative/FortPlayerSaveComponent.h"
#include "Containers/ScriptMap.h"
#include "Creative/CreativeQuickbarComponent.h"
#include "Creative/FortCreativePersistenceComponent.h"
#include "Creative/FortLevelSaveComponent.h"
#include "Creative/FortVolume.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortGameInstance.h"
#include "Logging/LogMacros.h"
#include "Minigame/FortMinigame.h"
#include "ReflectionParams.h"
#include "SidecarSys.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortPlayerSave, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPlayerSave)

// Epic's own numbers, as UVkPersistenceManager reads them (16.10 0x62015A8 and 0x6201CB8).
enum class EVkPersistenceEnvironment : int32_t
{
    Playtest = 0,
    Live = 1,
    // A checkout in this process alone: nothing is sent.
    LocalOnly = 2,
};

enum class EVkPersistenceFeatureType : uint32_t
{
    System = 0,
    Application = 1,
};

// What is registered for a feature: a saved document of a version below MinVersion goes through the migrations, one without is made
// by Initial. All but MinVersion is left zero here: no migrations, and a new save starts empty.
struct alignas(16) FVkPersistenceFeature
{
    int32_t MinVersion = 1;
    uint8_t Rest[0x7C] = {};
};

// UVkPersistenceManager's members, right after UObject's (0x28). Its class reflects none of them.
struct FVkPersistenceManagerMembers
{
    FString ProjectId;
    EVkPersistenceEnvironment Environment;
    TMap<FString, FVkPersistenceFeature> SystemFeatures;
    TMap<FString, FVkPersistenceFeature> ApplicationFeatures;
    uint8_t Persistences[0x50];
    FWeakObjectPtr InventorySys;
};
static_assert(offsetof(FVkPersistenceManagerMembers, Environment) == 0x10 && offsetof(FVkPersistenceManagerMembers, SystemFeatures) == 0x18
    && offsetof(FVkPersistenceManagerMembers, ApplicationFeatures) == 0x68 && offsetof(FVkPersistenceManagerMembers, InventorySys) == 0x108);

// 21.40's EVkInventoryState, of one inventory and of the two together (0x63651B4).
enum class EVkInventoryState : int32_t
{
    Error = 0,
    Downloading = 1,
    PendingMigration = 2,
    Ready = 3,
    CheckingIn = 4,
    Unloaded = 5,
};

struct FVkInventoryInfo
{
    EVkInventoryState State;
    FString Path;
};
static_assert(sizeof(FVkInventoryInfo) == 0x18);

// What UVkPersistence's constructor allocates (0x200331C).
struct FVkPersistenceImpl
{
    void* Unused;
    EVkInventoryState State;
    TArray<FVkInventoryInfo> Inventories;
};
static_assert(offsetof(FVkPersistenceImpl, State) == 8 && offsetof(FVkPersistenceImpl, Inventories) == 0x10);

// UVkPersistence's members, right after UObject's (0x28).
struct FVkPersistenceMembers
{
    TSharedPtr<FInventory> Inventories[2]; // the system's, the application's
    TSharedPtr<const FUniqueNetId> AccountId;
    EVkPersistenceEnvironment Environment;
    uint8_t OnLogoutComplete[0x44];
    FString DebugName;
    FVkPersistenceImpl* Impl;
};
static_assert(offsetof(FVkPersistenceMembers, Environment) == 0x58 - 0x28 && offsetof(FVkPersistenceMembers, DebugName) == 0xA0 - 0x28 && offsetof(FVkPersistenceMembers, Impl) == 0xB0 - 0x28);

// UFortPersistence's states, as 16.30 (0x2ED46C0) and 21.40 (0x14A224080) have them.
enum class EFortPersistenceState : int32_t
{
    None = 0,
    ReadyLocalOnly = 1,
    Initializing = 2,
    LogOutWhenInitialized = 3,
    Ready = 4,
    LoggingOut = 5,
    ReadyNonPersistent = 6,
    Failed = 7,
};

// UFortPersistence's members from Persistence on.
struct FFortPersistenceMembers
{
    UVkPersistence* Persistence;
    TSharedPtr<const FUniqueNetId> AccountId;
    uint8_t OnPersistenceReady[0x40];
    uint8_t OnLogoutComplete[0x40];
    EFortPersistenceState State;
    bool bLocalOnly;
};
static_assert(offsetof(FFortPersistenceMembers, State) == 0xC0 - 0x28);

// What USidecarInventorySys::Checkout reads (0x38E39E8).
struct FInventoryCheckoutOpts
{
    TSharedPtr<const FUniqueNetId> AccountId;
    FString InventoryName;
    uint8_t OnPostCheckoutError[0x10] = {};
    int32_t PersistenceMode = 0;
};
static_assert(offsetof(FInventoryCheckoutOpts, OnPostCheckoutError) == 0x20 && offsetof(FInventoryCheckoutOpts, PersistenceMode) == 0x30);

struct FOnlineError
{
    bool bSucceeded;
    uint8_t Unused[0x3F];
    uint8_t Result;
};

static Finder::FFortPersistenceFunctions PersistenceFunctions;

// The keys of 16.30's two maps of the players, hashed by the build's own function: the component's and the persistence manager's.
struct FPersistencePlayer : public FUniqueNetIdWrapper
{
    FPersistencePlayer(const FUniqueNetIdWrapper& Other)
        : FUniqueNetIdWrapper(Other)
    {
    }

    FPersistencePlayer(const TSharedPtr<const FUniqueNetId>& InUniqueNetId)
    {
        UniqueNetId = InUniqueNetId;
    }

    bool operator==(const FPersistencePlayer& Other) const
    {
        return ToString().Equals(Other.ToString());
    }

    friend uint32_t GetTypeHash(const FPersistencePlayer& Player)
    {
        return reinterpret_cast<uint32_t (*)(const FUniqueNetIdWrapper*)>(PersistenceFunctions.GetTypeHashOfUniqueNetIdWrapper)(&Player);
    }
};

struct FPersistenceAccount
{
    TSharedPtr<const FUniqueNetId> AccountId;

    bool operator==(const FPersistenceAccount& Other) const
    {
        return FPersistencePlayer(AccountId) == FPersistencePlayer(Other.AccountId);
    }

    friend uint32_t GetTypeHash(const FPersistenceAccount& Account)
    {
        return GetTypeHash(FPersistencePlayer(Account.AccountId));
    }
};
using FPerAccountPersistence = TMap<FPersistenceAccount, UVkPersistence*>;
static_assert(sizeof(FPersistencePlayer) == 0x18 && sizeof(FPersistenceAccount) == 0x10 && sizeof(FPerAccountPersistence) == sizeof(FVkPersistenceManagerMembers::Persistences));

// The component's unreflected members: the first three between UActorComponent's and PersistenceManager, the others after it.
struct FPlayerSaveMembers
{
    alignas(8) uint8_t OnReady[0x18]; // FOnPersistenceEvent, whose Core type is as large as the largest build's
    uint8_t OnFailed[0x18];
    FScriptMap Players;
};
static_assert(sizeof(FPlayerSaveMembers) == 0x80);

struct FPlayerSaveFeature
{
    UVkPersistenceManager* PersistenceManager;
    bool bPersistenceManagerInitialized;
    struct
    {
        EVkPersistenceFeatureType Type;
        FString Name;
    } Id;
};
static_assert(offsetof(FPlayerSaveFeature, Id.Type) == 0x10 && offsetof(FPlayerSaveFeature, Id.Name) == 0x18);

// 16.30 (CL-16163563) has FFortLevelPersistenceInfo, the project and its environment, before the feature.
struct FPlayerSaveFeatureWithInfo
{
    UVkPersistenceManager* PersistenceManager;
    uint8_t PersistenceInfo[0x18];
    decltype(FPlayerSaveFeature::Id) Id;
    bool bPersistenceManagerInitialized;
};
static_assert(offsetof(FPlayerSaveFeatureWithInfo, Id) == 0x20 && offsetof(FPlayerSaveFeatureWithInfo, bPersistenceManagerInitialized) == 0x38);

// A player let in without their save (UFortPlayerSaveComponent::GiveUpOnPlayer).
struct FPlayerWithoutSave
{
    TWeakObjectPtr<UFortPlayerSaveComponent> Component;
    FString PlayerId;
};
static TArray<FPlayerWithoutSave> PlayersWithoutSave;

static int32_t FindPlayerWithoutSave(const UFortPlayerSaveComponent* Component, const FString& PlayerId)
{
    for (int32_t Index = 0; Index < PlayersWithoutSave.Num(); ++Index)
    {
        if (PlayersWithoutSave[Index].Component.Get() == Component && PlayersWithoutSave[Index].PlayerId.Equals(PlayerId))
        {
            return Index;
        }
    }
    return INDEX_NONE;
}

static FVkPersistenceManagerMembers& MembersOf(UVkPersistenceManager* Manager)
{
    return *reinterpret_cast<FVkPersistenceManagerMembers*>(reinterpret_cast<uint8_t*>(Manager) + UObject::StaticClass()->GetPropertiesSize());
}

static FVkPersistenceMembers& MembersOf(const UVkPersistence* Persistence)
{
    return *reinterpret_cast<FVkPersistenceMembers*>(reinterpret_cast<uint8_t*>(const_cast<UVkPersistence*>(Persistence)) + UObject::StaticClass()->GetPropertiesSize());
}

static FFortPersistenceMembers& MembersOf(const UFortPersistence* Persistence)
{
    return *reinterpret_cast<FFortPersistenceMembers*>(&const_cast<UFortPersistence*>(Persistence)->GetMember_Persistence());
}

// FVkInventoriesHelper::SetInventoryState (0x63651B4) for the states a checkout goes through.
static void SetInventoryState(FVkPersistenceImpl& Impl, int32_t Category, EVkInventoryState State)
{
    Impl.Inventories[Category].State = State;
    bool bAll = true;
    for (int32_t Index = 0; Index < Impl.Inventories.Num(); ++Index)
    {
        bAll = bAll && Impl.Inventories[Index].State == State;
    }
    if (State == EVkInventoryState::Error || (bAll && Impl.State != EVkInventoryState::Error))
    {
        Impl.State = State;
    }
}

static void CheckinInventory(UVkPersistence* Persistence, int32_t Category, bool bAfterError)
{
    reinterpret_cast<void (*)(UVkPersistence*, int32_t, bool)>(PersistenceFunctions.CheckinInventory)(Persistence, Category, bAfterError);
}

bool UVkPersistence::IsReady() const
{
    return MembersOf(this).Impl->State == EVkInventoryState::Ready;
}

bool UVkPersistence::IsBusy() const
{
    const TArray<FVkInventoryInfo>& Inventories = MembersOf(this).Impl->Inventories;
    for (int32_t Index = 0; Index < Inventories.Num(); ++Index)
    {
        if (Inventories[Index].State != EVkInventoryState::Error && Inventories[Index].State != EVkInventoryState::Unloaded)
        {
            return true;
        }
    }
    return false;
}

// 16.20 0x62B4720 (21.40 0x15372D370).
void UVkPersistence::Initialize(const TSharedPtr<const FUniqueNetId>& InAccountId, UFortPersistence* Requester)
{
#if WITH_SERVER_CODE
    const FVkPersistenceManagerMembers& Manager = MembersOf(static_cast<UVkPersistenceManager*>(GetOuter()));
    const bool bLive = Manager.Environment == EVkPersistenceEnvironment::Live;
    FVkPersistenceMembers& Members = MembersOf(this);
    Members.Environment = Manager.Environment;
    Members.AccountId = InAccountId;
    Members.DebugName = FString::Printf(TEXT("%s.%s[%s]"), *Manager.ProjectId, bLive ? L"Live" : L"Playtest", *InAccountId->ToString());
    Members.Impl->State = EVkInventoryState::Downloading;
    Members.Impl->Inventories.Empty();
    Members.Impl->Inventories.Add(FVkInventoryInfo{ EVkInventoryState::Downloading, FString::Printf(TEXT("/vk/project/%s/system"), *Manager.ProjectId) });
    Members.Impl->Inventories.Add(FVkInventoryInfo{ EVkInventoryState::Downloading, FString::Printf(TEXT("/vk/project/%s/app/%s"), *Manager.ProjectId, bLive ? L"live" : L"playtest") });
    CheckoutInventory(0, Requester);
    CheckoutInventory(1, Requester);
#endif
}

void UVkPersistence::CheckoutInventory(int32_t Category, UFortPersistence* Requester)
{
    const FVkPersistenceMembers& Members = MembersOf(this);
    FInventoryCheckoutOpts Opts;
    Opts.AccountId = Members.AccountId;
    Opts.InventoryName = Members.Impl->Inventories[Category].Path;
    // Epic's asks with mode 1, which holds the writes back until MigrateFeatures is through and FInventory::SetPersistenceMode(0). Both
    // are stripped from 16.30, and Core's feature has no migrations (FVkPersistenceFeature), so it starts in mode 0.
    Opts.PersistenceMode = 0;
    const auto OnComplete = TBaseDelegate<void, const FOnlineError&, const TSharedPtr<FInventory>&>::CreateUObject(this, &UVkPersistence::HandleCheckoutComplete, Category, TWeakObjectPtr<UFortPersistence>(Requester));
    UObject* const InventorySys = MembersOf(static_cast<UVkPersistenceManager*>(GetOuter())).InventorySys.Get();
    reinterpret_cast<void (*)(UObject*, const FInventoryCheckoutOpts*, const void*)>(PersistenceFunctions.Checkout)(InventorySys, &Opts, &OnComplete);
}

// 16.20 0x62B4444 (21.40 0x15372CB80), without its MigrateFeatures (see CheckoutInventory).
void UVkPersistence::HandleCheckoutComplete(const FOnlineError& Result, const TSharedPtr<FInventory>& Inventory, int32_t Category, TWeakObjectPtr<UFortPersistence> Requester)
{
#if WITH_SERVER_CODE
    FVkPersistenceMembers& Members = MembersOf(this);
    const bool bHadError = Members.Impl->State == EVkInventoryState::Error;
    const bool bCheckedOut = (Result.bSucceeded || Result.Result == 0) && Inventory.IsValid();
    SetInventoryState(*Members.Impl, Category, bCheckedOut ? EVkInventoryState::PendingMigration : EVkInventoryState::Error);
    if (bCheckedOut)
    {
        Members.Inventories[Category] = Inventory;
    }
    if (Members.Impl->State == EVkInventoryState::Error)
    {
        if (!bHadError)
        {
            UE_LOG(LogFortPlayerSave, Warning, TEXT("Inventory check-out failed for %s"), *Members.DebugName);
        }
        // What did come goes back.
        for (int32_t Index = 0; Index < Members.Impl->Inventories.Num(); ++Index)
        {
            if (Members.Impl->Inventories[Index].State == EVkInventoryState::PendingMigration)
            {
                CheckinInventory(this, Index, true);
            }
        }
        if (UFortPersistence* const Persistence = bHadError ? nullptr : Requester.Get())
        {
            Persistence->HandlePersistenceReady(nullptr);
        }
        return;
    }
    if (Members.Impl->State != EVkInventoryState::PendingMigration)
    {
        return;
    }
    SetInventoryState(*Members.Impl, 0, EVkInventoryState::Ready);
    SetInventoryState(*Members.Impl, 1, EVkInventoryState::Ready);
    if (UFortPersistence* const Persistence = Requester.Get())
    {
        Persistence->HandlePersistenceReady(this);
    }
#endif
}

// 16.20 0x62B404C (21.40 0x15372BFE0).
void UVkPersistenceManager::GetPersistence(const TSharedPtr<const FUniqueNetId>& AccountId, UFortPersistence* Requester)
{
#if WITH_SERVER_CODE
    FPerAccountPersistence& PerAccountPersistence = *reinterpret_cast<FPerAccountPersistence*>(MembersOf(this).Persistences);
    UVkPersistence*& Persistence = PerAccountPersistence.FindOrAdd(FPersistenceAccount{ AccountId });
    // One that failed stays in the map: its check-in is what takes it out (0x2FC4060).
    if (!Persistence || (!Persistence->IsReady() && !Persistence->IsBusy()))
    {
        UVkPersistence* const NewPersistence = NewObject<UVkPersistence>(this, UVkPersistence::StaticClass());
        Persistence = NewPersistence;
        if (NewPersistence && MembersOf(NewPersistence).Impl)
        {
            NewPersistence->Initialize(AccountId, Requester);
            return;
        }
    }
    // UVkPersistence::WhenReady answers on the next tick too. 🟡 It waits for one still on its way in, which Core's callers never ask for: a
    // player's last one is still being written out here, and they get in without.
    const TWeakObjectPtr<UVkPersistence> WeakPersistence(Persistence && Persistence->IsReady() ? Persistence : nullptr);
    const TWeakObjectPtr<UFortPersistence> WeakRequester(Requester);
    if (UWorld* const World = Cast<UActorComponent>(Requester->GetOuter())->GetOwner()->GetWorld())
    {
        World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakPersistence, WeakRequester]()
        {
            if (UFortPersistence* const Requester = WeakRequester.Get())
            {
                Requester->HandlePersistenceReady(WeakPersistence.Get());
            }
        }));
    }
#endif
}

bool UFortPersistence::IsAvailable()
{
    static const bool bAvailable = HasPersistence() && UVkPersistence::StaticClass() && DelegateInstance::IsLayoutResolved() && DelegateBase::UsesHeapAllocator()
        && Member_Persistence.GetOffsetChecked() == 0x28 && StaticClass()->GetPropertiesSize() >= 0x28 + static_cast<ptrdiff_t>(sizeof(FFortPersistenceMembers))
        && UVkPersistence::StaticClass()->GetPropertiesSize() >= 0x28 + static_cast<ptrdiff_t>(sizeof(FVkPersistenceMembers)) && Finder::ResolveFortPersistence(PersistenceFunctions);
    return bAvailable;
}

// 21.40 0x14A2251E0.
void UFortPersistence::Initialize(UVkPersistenceManager* Manager, const TSharedPtr<const FUniqueNetId>& InAccountId)
{
    FFortPersistenceMembers& Members = MembersOf(this);
    Members.AccountId = InAccountId;
    Members.bLocalOnly = false;
    Members.State = EFortPersistenceState::Initializing;
    Manager->GetPersistence(InAccountId, this);
}

// 21.40 0x14A224080. Its player state's bInventoriesInNonPersistenceMode is for a persistence that isn't written, which Core never asks for.
void UFortPersistence::HandlePersistenceReady(UVkPersistence* InPersistence)
{
#if WITH_SERVER_CODE
    FFortPersistenceMembers& Members = MembersOf(this);
    const EFortPersistenceState LastState = Members.State;
    if (LastState != EFortPersistenceState::Initializing && LastState != EFortPersistenceState::LogOutWhenInitialized)
    {
        return;
    }
    Members.Persistence = InPersistence;
    Members.State = InPersistence ? EFortPersistenceState::Ready : EFortPersistenceState::Failed;
    if (LastState == EFortPersistenceState::LogOutWhenInitialized)
    {
        LogOutImpl();
        return;
    }
    // Epic calls OnPersistenceReady, the TFunction the component gave Initialize.
    if (UFortPlayerSaveComponent* const Component = Cast<UFortPlayerSaveComponent>(GetOuter()))
    {
        Component->OnPersistenceLoaded(this);
    }
#endif
}

void UFortPersistence::LogOutImpl()
{
    reinterpret_cast<void (*)(UFortPersistence*)>(PersistenceFunctions.LogOutImpl)(this);
}

bool UFortPersistence::IsInitializing() const
{
    return MembersOf(this).State == EFortPersistenceState::Initializing;
}

bool UFortPersistence::CanInitialize() const
{
    return MembersOf(this).State == EFortPersistenceState::None || MembersOf(this).State == EFortPersistenceState::Failed;
}

// The project a player's save on the island belongs to. 🟡 Epic's server code that named it is gone: a published island's is its code,
// the same for all its versions, and what the island's own people do on it before is kept apart, by the island's plot.
static EVkPersistenceEnvironment GetLoadedProject(const AFortVolume* Volume, FString& OutProjectId)
{
    const UFortLevelSaveComponent* const LevelSave = UFortLevelSaveComponent::GetForVolume(reinterpret_cast<AActor*>(const_cast<AFortVolume*>(Volume)));
    const FString Plot = LevelSave ? static_cast<FString>(LevelSave->LoadedPlotInstanceId) : FString();
    const FString Mnemonic = LevelSave ? LevelSave->GetLoadedMnemonic() : FString();
    if (!Plot.IsEmpty())
    {
        OutProjectId = Plot.ToLower();
        return EVkPersistenceEnvironment::Playtest;
    }
    if (!Mnemonic.IsEmpty())
    {
        OutProjectId = Mnemonic.ToLower();
        return EVkPersistenceEnvironment::Live;
    }
    OutProjectId = FString(L"local");
    return EVkPersistenceEnvironment::LocalOnly;
}

bool UFortPlayerSaveComponent::IsAvailable()
{
    static const bool bAvailable = []()
    {
        // 16.00 has the class with an InventoryManager and none of the rest.
        return StaticClass() && Member_PersistenceManager.IsAvailable() && UVkPersistenceManager::StaticClass() && UFortVolumePersistenceOptions::StaticClass()
            && UFortCreativePersistenceComponent::StaticClass() && (UFortCreativePersistenceComponent::FindStaticFunction_RequireVolumeInventoryForAllPlayers() || UFortPersistence::HasPersistence())
            && AFortVolume::HasPlayerSaveComponent() && UFortGameInstance::HasSidecarSys() && USidecarSys::HasSidecarInventory()
            && UObject::StaticClass()->GetPropertiesSize() == 0x28
            && Member_PersistenceManager.GetOffsetChecked() == UActorComponent::StaticClass()->GetPropertiesSize() + static_cast<ptrdiff_t>(sizeof(FPlayerSaveMembers))
            && StaticClass()->GetPropertiesSize() >= Member_PersistenceManager.GetOffsetChecked() + static_cast<ptrdiff_t>(sizeof(FPlayerSaveFeature))
            && (!UFortPersistence::HasPersistence() || (UFortPersistence::IsAvailable()
                && PersistenceFunctions.PlayersOffset == Member_PersistenceManager.GetOffsetChecked() - static_cast<ptrdiff_t>(sizeof(FScriptMap))
                && PersistenceFunctions.FeatureOffset == Member_PersistenceManager.GetOffsetChecked() + static_cast<ptrdiff_t>(offsetof(FPlayerSaveFeatureWithInfo, Id))));
    }();
    return bAvailable;
}

uint8_t* UFortPlayerSaveComponent::GetMembers() const
{
    return reinterpret_cast<uint8_t*>(&GetMember_PersistenceManager()) - sizeof(FPlayerSaveMembers);
}

UFortPlayerSaveComponent::FOnPersistenceEvent& UFortPlayerSaveComponent::OnPersistenceReady() const
{
    return *reinterpret_cast<FOnPersistenceEvent*>(reinterpret_cast<FPlayerSaveMembers*>(GetMembers())->OnReady);
}

UFortPlayerSaveComponent::FOnPersistenceEvent& UFortPlayerSaveComponent::OnPersistenceFailed() const
{
    return *reinterpret_cast<FOnPersistenceEvent*>(reinterpret_cast<FPlayerSaveMembers*>(GetMembers())->OnFailed);
}

UFortPlayerSaveComponent* UFortPlayerSaveComponent::GetForLoadedIsland(AFortVolume* Volume)
{
#if WITH_SERVER_CODE
    UFortPlayerSaveComponent* Component = Volume && IsAvailable() ? static_cast<UFortPlayerSaveComponent*>(Volume->PlayerSaveComponent) : nullptr;
    if (!Component)
    {
        return nullptr;
    }
    FString LoadedProject;
    if (UFortPersistence::HasPersistence() && GetLoadedProject(Volume, LoadedProject) == EVkPersistenceEnvironment::LocalOnly)
    {
        // 16.30 has no checkout in this process alone left (USidecarInventorySys::CheckoutLocal, 16.20 0x37B217C).
        return nullptr;
    }
    if (UVkPersistenceManager* const Manager = Component->PersistenceManager)
    {
        FString ProjectId;
        const EVkPersistenceEnvironment Environment = GetLoadedProject(Volume, ProjectId);
        const FVkPersistenceManagerMembers& Members = MembersOf(Manager);
        if (Members.Environment == Environment && Members.ProjectId.Equals(ProjectId))
        {
            return Component;
        }
        // Another island was loaded since. Those who played on the last one left the volume with it, which wrote their saves out.
        Component = static_cast<UFortPlayerSaveComponent*>(UCreativeQuickbarComponent::CreateFor(reinterpret_cast<AActor*>(Volume), StaticClass(), false));
        if (!Component)
        {
            return nullptr;
        }
        Volume->PlayerSaveComponent = Component;
    }
    return Component->LazyInitPersistenceManager() ? Component : nullptr;
#else
    return nullptr;
#endif
}

bool UFortPlayerSaveComponent::LazyInitPersistenceManager()
{
#if WITH_SERVER_CODE
    const AFortVolume* const Volume = Cast<AFortVolume>(reinterpret_cast<UObject*>(GetOwner()));
    UWorld* const World = Volume ? GetOwner()->GetWorld() : nullptr;
    UFortGameInstance* const GameInstance = World ? Cast<UFortGameInstance>(reinterpret_cast<UObject*>(static_cast<UGameInstance*>(World->OwningGameInstance))) : nullptr;
    USidecarSys* const Sidecar = GameInstance ? static_cast<USidecarSys*>(GameInstance->SidecarSys) : nullptr;
    UObject* const InventorySys = Sidecar ? static_cast<UObject*>(Sidecar->SidecarInventory) : nullptr;
    // Without it the manager never answers (0x6201CB8 returns at once).
    UVkPersistenceManager* const Manager = InventorySys ? NewObject<UVkPersistenceManager>(this, UVkPersistenceManager::StaticClass()) : nullptr;
    if (!Manager)
    {
        UE_LOG(LogFortPlayerSave, Warning, TEXT("The players' saves of %s can't be reached (%s), and its players get in without them"), Volume ? *Volume->GetName() : L"(no volume)",
            InventorySys ? L"no persistence manager" : L"no sidecar inventory");
        return false;
    }
    FPlayerSaveFeature& OldFeature = *reinterpret_cast<FPlayerSaveFeature*>(&GetMember_PersistenceManager());
    FPlayerSaveFeatureWithInfo& NewFeature = *reinterpret_cast<FPlayerSaveFeatureWithInfo*>(&OldFeature);
    auto& Id = UFortPersistence::HasPersistence() ? NewFeature.Id : OldFeature.Id;
    if (Id.Name.IsEmpty())
    {
        // 🟡 Core's: the name was the stripped code's. Lower case: the inventory's paths take a-z, 0-9, '.', '-' and '_' alone (0x369A5F0),
        // and GetFeature (0x6201184) reads the null another one leaves.
        Id.Type = EVkPersistenceFeatureType::Application;
        Id.Name = FString(L"creative");
    }
    FVkPersistenceManagerMembers& Members = MembersOf(Manager);
    Members.Environment = GetLoadedProject(Volume, Members.ProjectId);
    (Id.Type == EVkPersistenceFeatureType::System ? Members.SystemFeatures : Members.ApplicationFeatures).Add(Id.Name, FVkPersistenceFeature());
    Members.InventorySys = FWeakObjectPtr(InventorySys);
    PersistenceManager = Manager;
    (UFortPersistence::HasPersistence() ? NewFeature.bPersistenceManagerInitialized : OldFeature.bPersistenceManagerInitialized) = true;
    UE_LOG(LogFortPlayerSave, Log, TEXT("%s keeps its players' saves as project %s, %s, feature %s"), *Volume->GetName(), *Members.ProjectId,
        Members.Environment == EVkPersistenceEnvironment::Live ? L"live" : Members.Environment == EVkPersistenceEnvironment::Playtest ? L"playtest" : L"this server's only", *Id.Name);
    return true;
#else
    return false;
#endif
}

void UFortPlayerSaveComponent::RequireVolumeInventoryForAllPlayers(AFortMinigame* Minigame)
{
    if (UFortPersistence::HasPersistence())
    {
        // Gone from 16.30, and RequireVolumeInventoryForPlayer with it.
        AFortVolume* const Volume = Minigame->Volume;
        if (UFortPlayerSaveComponent* const Component = Volume ? static_cast<UFortPlayerSaveComponent*>(Volume->PlayerSaveComponent) : nullptr)
        {
            const TStructArray<FMinigamePlayer>& Players = Minigame->PlayerArray.Players;
            for (int32_t Index = 0; Index < Players.Num(); ++Index)
            {
                Component->RequireVolumeInventoryForPlayer(Players[Index].UniquePlayerId);
            }
        }
        return;
    }
    // A member of the device's component that reads only the game (0x4E1F000).
    Reflection::FParams Params(UFortCreativePersistenceComponent::FindStaticFunction_RequireVolumeInventoryForAllPlayers(), true);
    if (Params.Set(L"Minigame", reinterpret_cast<UObject*>(Minigame)))
    {
        Params.Call(UFortCreativePersistenceComponent::StaticClass()->GetDefaultObject());
    }
}

// 16.20 0x480C954, in UFortPersistence's terms as 21.40 has it.
void UFortPlayerSaveComponent::RequireVolumeInventoryForPlayer(const FUniqueNetIdRepl& PlayerId)
{
#if WITH_SERVER_CODE
    UVkPersistenceManager* const Manager = PersistenceManager;
    const UFortPersistence* const LastPersistence = Manager && PlayerId.IsValid() ? FindPersistence(PlayerId.ToString()) : nullptr;
    if (!Manager || !PlayerId.IsValid() || (LastPersistence && !LastPersistence->CanInitialize()))
    {
        return;
    }
    UFortPersistence* const Persistence = NewObject<UFortPersistence>(this, UFortPersistence::StaticClass());
    if (!Persistence)
    {
        return;
    }
    auto& Players = *reinterpret_cast<TMap<FPersistencePlayer, UFortPersistence*>*>(&reinterpret_cast<FPlayerSaveMembers*>(GetMembers())->Players);
    Players.FindOrAdd(FPersistencePlayer(PlayerId)) = Persistence;
    Persistence->Initialize(Manager, PlayerId.GetUniqueNetId());
    UE_LOG(LogFortPlayerSave, Log, TEXT("Asked for the save of %s"), *PlayerId.ToString());
#endif
}

void UFortPlayerSaveComponent::OnPersistenceLoaded(const UFortPersistence* Persistence)
{
#if WITH_SERVER_CODE
    const FPersistencePlayer PlayerId(MembersOf(Persistence).AccountId);
    const bool bReady = MembersOf(Persistence).State == EFortPersistenceState::Ready;
    UE_LOG(LogFortPlayerSave, Log, TEXT("The save of %s %s"), *PlayerId.ToString(), bReady ? L"is there" : L"couldn't be had");
    (bReady ? OnPersistenceReady() : OnPersistenceFailed()).Broadcast(PlayerId);
#endif
}

UFortPersistence* UFortPlayerSaveComponent::FindPersistence(const FString& PlayerId) const
{
    uint8_t* const Pair = FindPair(PlayerId, sizeof(UFortPersistence*));
    return Pair ? *reinterpret_cast<UFortPersistence**>(Pair + sizeof(FUniqueNetIdWrapper)) : nullptr;
}

UFortPlayerSaveComponent::FPlayerPersistence* UFortPlayerSaveComponent::FindPlayer(const FString& PlayerId) const
{
    uint8_t* const Pair = FindPair(PlayerId, sizeof(FPlayerPersistence));
    return Pair ? reinterpret_cast<FPlayerPersistence*>(Pair + sizeof(FUniqueNetIdWrapper)) : nullptr;
}

uint8_t* UFortPlayerSaveComponent::FindPair(const FString& PlayerId, int32_t ValueSize) const
{
    const FScriptMap& Players = reinterpret_cast<const FPlayerSaveMembers*>(GetMembers())->Players;
    const FScriptMapLayout Layout = FScriptMap::GetScriptLayout(sizeof(FUniqueNetIdWrapper), alignof(FUniqueNetIdWrapper), ValueSize, alignof(FPlayerPersistence));
    for (int32_t Index = 0; Index < Players.GetMaxIndex(); ++Index)
    {
        uint8_t* const Pair = Players.IsValidIndex(Index) ? Players.GetData(Index, Layout) : nullptr;
        if (Pair && reinterpret_cast<const FUniqueNetIdWrapper*>(Pair)->ToString().Equals(PlayerId))
        {
            return Pair;
        }
    }
    return nullptr;
}

bool UFortPlayerSaveComponent::IsLoadingForPlayer(const FUniqueNetIdRepl& PlayerId) const
{
    const FString Id = PlayerId.ToString();
    if (UFortPersistence::HasPersistence())
    {
        const UFortPersistence* const Persistence = FindPersistence(Id);
        return Persistence && Persistence->IsInitializing() && FindPlayerWithoutSave(this, Id) == INDEX_NONE;
    }
    const FPlayerPersistence* const Player = FindPlayer(Id);
    return Player && Player->State == Loading && FindPlayerWithoutSave(this, Id) == INDEX_NONE;
}

void UFortPlayerSaveComponent::GiveUpOnPlayer(const FUniqueNetIdRepl& PlayerId)
{
    if (!IsLoadingForPlayer(PlayerId))
    {
        return;
    }
    for (int32_t Index = PlayersWithoutSave.Num() - 1; Index >= 0; --Index)
    {
        if (!PlayersWithoutSave[Index].Component.Get())
        {
            PlayersWithoutSave.RemoveAtSwap(Index);
        }
    }
    const FString Id = PlayerId.ToString();
    PlayersWithoutSave.Add(FPlayerWithoutSave{ TWeakObjectPtr<UFortPlayerSaveComponent>(this), Id });
    UE_LOG(LogFortPlayerSave, Warning, TEXT("%s's save hasn't come, and they get in without it"), *Id);
}

void UFortPlayerSaveComponent::ExpectPlayer(const FUniqueNetIdRepl& PlayerId)
{
    const int32_t Index = FindPlayerWithoutSave(this, PlayerId.ToString());
    if (Index != INDEX_NONE)
    {
        PlayersWithoutSave.RemoveAtSwap(Index);
    }
}

// Without its document the build neither reads nor writes the player's save (0x46AF5BC), and asks for it again at the next game. The
// player stays noted until then: each game that asked in vain has an answer coming.
bool UFortPlayerSaveComponent::LetGoOfLateSave(const FUniqueNetIdWrapper& PlayerId)
{
    const FString Id = PlayerId.ToString();
    if (FindPlayerWithoutSave(this, Id) == INDEX_NONE)
    {
        return false;
    }
    if (UFortPersistence::HasPersistence())
    {
        // Checked in again as it came.
        UFortPersistence* const Persistence = FindPersistence(Id);
        if (Persistence && MembersOf(Persistence).State == EFortPersistenceState::Ready)
        {
            Persistence->LogOutImpl();
            UE_LOG(LogFortPlayerSave, Log, TEXT("%s's save came after they got in without it: it stays as it is until their next game"), *Id);
        }
        return true;
    }
    if (FPlayerPersistence* const Player = FindPlayer(Id))
    {
        Player->Document = nullptr;
        Player->State = Failed;
        UE_LOG(LogFortPlayerSave, Log, TEXT("%s's save came after they got in without it: it stays as it is until their next game"), *Id);
    }
    return true;
}
