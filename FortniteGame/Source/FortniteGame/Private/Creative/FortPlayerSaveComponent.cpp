#include "pch.h"
#include "Creative/FortPlayerSaveComponent.h"
#include "Containers/ScriptMap.h"
#include "Creative/CreativeQuickbarComponent.h"
#include "Creative/FortCreativePersistenceComponent.h"
#include "Creative/FortLevelSaveComponent.h"
#include "Creative/FortVolume.h"
#include "Engine/World.h"
#include "FortGameInstance.h"
#include "Logging/LogMacros.h"
#include "Minigame/FortMinigame.h"
#include "ReflectionParams.h"
#include "SidecarSys.h"
#include "Templates/Casts.h"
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
            && UFortCreativePersistenceComponent::StaticClass() && UFortCreativePersistenceComponent::FindStaticFunction_RequireVolumeInventoryForAllPlayers()
            && AFortVolume::HasPlayerSaveComponent() && UFortGameInstance::HasSidecarSys() && USidecarSys::HasSidecarInventory()
            && UObject::StaticClass()->GetPropertiesSize() == 0x28
            && Member_PersistenceManager.GetOffsetChecked() == UActorComponent::StaticClass()->GetPropertiesSize() + static_cast<ptrdiff_t>(sizeof(FPlayerSaveMembers))
            && StaticClass()->GetPropertiesSize() >= Member_PersistenceManager.GetOffsetChecked() + static_cast<ptrdiff_t>(sizeof(FPlayerSaveFeature));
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
    FPlayerSaveFeature& Feature = *reinterpret_cast<FPlayerSaveFeature*>(&GetMember_PersistenceManager());
    if (Feature.Id.Name.IsEmpty())
    {
        // 🟡 Core's: the name was the stripped code's. Lower case: the inventory's paths take a-z, 0-9, '.', '-' and '_' alone (0x369A5F0),
        // and GetFeature (0x6201184) reads the null another one leaves.
        Feature.Id.Type = EVkPersistenceFeatureType::Application;
        Feature.Id.Name = FString(L"creative");
    }
    FVkPersistenceManagerMembers& Members = MembersOf(Manager);
    Members.Environment = GetLoadedProject(Volume, Members.ProjectId);
    (Feature.Id.Type == EVkPersistenceFeatureType::System ? Members.SystemFeatures : Members.ApplicationFeatures).Add(Feature.Id.Name, FVkPersistenceFeature());
    Members.InventorySys = FWeakObjectPtr(InventorySys);
    PersistenceManager = Manager;
    Feature.bPersistenceManagerInitialized = true;
    UE_LOG(LogFortPlayerSave, Log, TEXT("%s keeps its players' saves as project %s, %s, feature %s"), *Volume->GetName(), *Members.ProjectId,
        Members.Environment == EVkPersistenceEnvironment::Live ? L"live" : Members.Environment == EVkPersistenceEnvironment::Playtest ? L"playtest" : L"this server's only", *Feature.Id.Name);
    return true;
#else
    return false;
#endif
}

void UFortPlayerSaveComponent::RequireVolumeInventoryForAllPlayers(AFortMinigame* Minigame)
{
    // A member of the device's component that reads only the game (0x4E1F000).
    Reflection::FParams Params(UFortCreativePersistenceComponent::FindStaticFunction_RequireVolumeInventoryForAllPlayers(), true);
    if (Params.Set(L"Minigame", reinterpret_cast<UObject*>(Minigame)))
    {
        Params.Call(UFortCreativePersistenceComponent::StaticClass()->GetDefaultObject());
    }
}

UFortPlayerSaveComponent::FPlayerPersistence* UFortPlayerSaveComponent::FindPlayer(const FString& PlayerId) const
{
    const FScriptMap& Players = reinterpret_cast<const FPlayerSaveMembers*>(GetMembers())->Players;
    const FScriptMapLayout Layout = FScriptMap::GetScriptLayout(sizeof(FUniqueNetIdWrapper), alignof(FUniqueNetIdWrapper), sizeof(FPlayerPersistence), alignof(FPlayerPersistence));
    for (int32_t Index = 0; Index < Players.GetMaxIndex(); ++Index)
    {
        uint8_t* const Pair = Players.IsValidIndex(Index) ? Players.GetData(Index, Layout) : nullptr;
        if (Pair && reinterpret_cast<const FUniqueNetIdWrapper*>(Pair)->ToString().Equals(PlayerId))
        {
            return reinterpret_cast<FPlayerPersistence*>(Pair + Layout.ValueOffset);
        }
    }
    return nullptr;
}

bool UFortPlayerSaveComponent::IsLoadingForPlayer(const FUniqueNetIdRepl& PlayerId) const
{
    const FString Id = PlayerId.ToString();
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
    if (FPlayerPersistence* const Player = FindPlayer(Id))
    {
        Player->Document = nullptr;
        Player->State = Failed;
        UE_LOG(LogFortPlayerSave, Log, TEXT("%s's save came after they got in without it: it stays as it is until their next game"), *Id);
    }
    return true;
}
