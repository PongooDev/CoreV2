#include "pch.h"
#include "Creative/FortPropertyOverrideReplComponent.h"
#include "Engine/ActorChannel.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/PlayerController.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

DEFINE_LOG_CATEGORY_STATIC(LogFortCreative, Log, All);

// The server's half (its body under GetOwnerRole() == ROLE_Authority is gone, see HookVTables): the island's holder,
// owned by the island so each client's holder links itself to the island's component, takes the values set before it
// existed.
void UFortPropertyOverrideReplComponent::BeginPlay()
{
    BeginPlayOG(this);
    AActor* Owner = GetOwner();
    UWorld* World = Owner ? Owner->GetWorld() : nullptr;
    if (!World || Owner->Role != ROLE_Authority || ReplOverrideData)
    {
        return;
    }
    FActorSpawnParameters SpawnInfo;
    SpawnInfo.Owner = Owner;
    SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AFortPropertyOverrideReplShared* Shared = World->SpawnActor<AFortPropertyOverrideReplShared>(AFortPropertyOverrideReplShared::StaticClass(), SpawnInfo);
    if (!Shared)
    {
        UE_LOG(LogFortCreative, Warning, TEXT("PLAYER OPTIONS: %s couldn't spawn its island's shared override values"), *Owner->GetName());
        return;
    }
    ReplOverrideData = Shared;
    IslandHolders.Add(Shared);
    // Core's guess (#830): the holder's constructor (0x163F110) makes it DORM_DormantAll. On 10.40 a client accepts its
    // list only up to the first dormancy flush after joining. Entries from later flushes never resolve there, although
    // the channel reopens. 9.30's holder (the game state's, constructor 0x15596C0) stays awake. Woken here, before any
    // connection has replicated it, so the graph never marks it dormant on a connection.
    if (Shared->NetDormancy > DORM_Awake)
    {
        Shared->SetNetDormancy(DORM_Awake);
    }

    FPropertyOverrideDataRepl& Pending = PendingReplOverrides;
    FPropertyOverrideDataRepl& Repl = Shared->ReplOverrides;
    TArray<FPropertyOverrideRepl>& PendingEntries = Pending.GetPropertyOverridesRepl();
    TArray<FPropertyOverrideRepl>& Entries = Repl.GetPropertyOverridesRepl();
    for (const FPropertyOverrideRepl& PendingEntry : PendingEntries)
    {
        FPropertyOverrideRepl& Entry = Entries[Entries.Emplace(PendingEntry.PropertyId, PendingEntry.PropertyScopedName, PendingEntry.PropertyData)];
        for (const FObjectKey& ReferenceObj : PendingEntry.ReferenceObjs)
        {
            Entry.ReferenceObjs.Add(ReferenceObj);
        }
        Repl.MarkItemDirty(*reinterpret_cast<FFastArraySerializerItem*>(&Entry));
    }
    const int32_t Moved = PendingEntries.Num();
    PendingEntries.Empty();
    Repl.MarkArrayDirty();
    Shared->FlushNetDormancy();
    UE_LOG(LogFortCreative, Log, TEXT("PLAYER OPTIONS: %s shares its island's override values through %s (%d pending; IDCounter %d, ArrayReplicationKey %d, dormancy %d)"),
        *Owner->GetName(), *Shared->GetName(), Moved, Repl.IDCounter, Repl.ArrayReplicationKey, Natives::AActor_NetDormancy >= 0 ? static_cast<int32_t>(Shared->NetDormancy.GetValue()) : -1);
}

// Its holder goes with it. Only when the island itself goes: at a world's teardown the world destroys both.
void UFortPropertyOverrideReplComponent::EndPlay(EEndPlayReason::Type EndPlayReason)
{
    if (AFortPropertyOverrideReplShared* Shared = ReplOverrideData; Shared && GetOwner() && GetOwner()->Role == ROLE_Authority)
    {
        IslandHolders.RemoveSingle(TWeakObjectPtr<AFortPropertyOverrideReplShared>(Shared));
        ReplOverrideData = nullptr;
        if (EndPlayReason == EEndPlayReason::Destroyed || EndPlayReason == EEndPlayReason::RemovedFromWorld)
        {
            Shared->Destroy();
        }
    }
    EndPlayOG(this, EndPlayReason);
}

AFortPropertyOverrideReplShared* UFortPropertyOverrideReplComponent::FindReplOverrideData(const FPropertyOverrideDataRepl* Repl)
{
    for (const TWeakObjectPtr<AFortPropertyOverrideReplShared>& Holder : IslandHolders)
    {
        AFortPropertyOverrideReplShared* Shared = Holder.Get();
        if (Shared && &Shared->ReplOverrides == Repl)
        {
            return Shared;
        }
    }
    return nullptr;
}

// The holders each connection has been sent after their volume.
struct FHolderSentAfterVolume
{
    TWeakObjectPtr<AFortPropertyOverrideReplShared> Holder;
    TWeakObjectPtr<UNetConnection> Connection;
};
static TArray<FHolderSentAfterVolume> HoldersSentAfterVolume;

// A client links a holder to its volume's component only in the holder's BeginPlay, and only if Owner is resolved by then
// (14.40 0x271E2D0; the holder has no OnRep_Owner of its own). Epic's island volumes are in the map, so theirs always is.
// The Battle Royale map's volume (AFortCreativePortalManager::SpawnBattleRoyaleIsland) is spawned, so a client knows it
// only once its channel opens, and the replication graph doesn't order the two for a joining client (14.40 0x16FEC60:
// both tie on distance and starvation, the one with a ForceNetUpdate goes first, the rest wait once the connection is
// full). With the holder first, no device on the island has its option values on that client: Customize shows
// "[Parameter name]" / "Option" (Core-Backend #613). The crash on saving in that report isn't shown to come from this.
//
// So the holder's channel is closed once per connection when the volume's is open, as the engine closes that of an actor
// out of relevancy. The client destroys its holder, and the graph opens the channel again (NotifyActorChannelCleanedUp,
// 14.40 0x16F63F0, forgets it), now after the volume's. Until then the client's list is null and its devices ask again
// each tick (OnRep_PlayerOptionData, 14.40 0x25B3EA0). Epic has nothing for this.
void UFortPropertyOverrideReplComponent::ResendHoldersAfterVolumes(const APlayerController* Controller)
{
#if WITH_SERVER_CODE
    if (!Controller || IslandHolders.Num() == 0 || Natives::UNetConnection_ActorChannels < 0 || Natives::UChannel_CloseIndex < 0 || Natives::UChannel_Bits < 0)
    {
        return;
    }
    UWorld* const World = Controller->GetWorld();
    UNetDriver* const Driver = World ? World->GetNetDriver() : nullptr;
    if (!Driver)
    {
        return;
    }
    UNetConnection* Connection = nullptr;
    for (UNetConnection* const Client : static_cast<const TArray<UNetConnection*>&>(Driver->ClientConnections))
    {
        if (Client && Client->State == USOCK_Open && static_cast<AActor*>(Client->OwningActor) == Controller)
        {
            Connection = Client;
            break;
        }
    }
    if (!Connection)
    {
        return;
    }
    for (int32_t Index = HoldersSentAfterVolume.Num() - 1; Index >= 0; --Index)
    {
        if (!HoldersSentAfterVolume[Index].Holder.Get() || !HoldersSentAfterVolume[Index].Connection.Get())
        {
            HoldersSentAfterVolume.RemoveAt(Index);
        }
    }
    for (const TWeakObjectPtr<AFortPropertyOverrideReplShared>& IslandHolder : IslandHolders)
    {
        AFortPropertyOverrideReplShared* const Holder = IslandHolder.Get();
        AActor* const Volume = Holder && Holder->GetWorld() == World ? static_cast<AActor*>(Holder->Owner) : nullptr;
        if (!Volume || Volume->IsNetStartupActor())
        {
            continue;
        }
        bool bSent = false;
        for (const FHolderSentAfterVolume& Sent : HoldersSentAfterVolume)
        {
            bSent |= Sent.Holder.Get() == Holder && Sent.Connection.Get() == Connection;
        }
        // Without the volume's channel the holder would only come first again: the next call does it.
        UActorChannel* const VolumeChannel = bSent ? nullptr : Connection->ActorChannels.FindRef(Volume);
        if (!VolumeChannel || VolumeChannel->Closing)
        {
            continue;
        }
        FHolderSentAfterVolume Sent;
        Sent.Holder = Holder;
        Sent.Connection = Connection;
        HoldersSentAfterVolume.Add(Sent);
        UActorChannel* const HolderChannel = Connection->ActorChannels.FindRef(Holder);
        if (HolderChannel && !HolderChannel->Closing)
        {
            HolderChannel->Close(EChannelCloseReason::Relevancy);
        }
        UE_LOG(LogFortCreative, Log, TEXT("PLAYER OPTIONS: %s's client gets %s %s"), *Controller->GetName(), *Holder->GetName(),
            HolderChannel ? L"again, now that it has the island's volume" : L"after the island's volume");
    }
#endif
}

void UFortPropertyOverrideReplComponent::BeginPlayHK(UFortPropertyOverrideReplComponent* This)
{
    This->BeginPlay();
}

void UFortPropertyOverrideReplComponent::EndPlayHK(UFortPropertyOverrideReplComponent* This, EEndPlayReason::Type EndPlayReason)
{
    This->EndPlay(EndPlayReason);
}

// 10.40 (CL-9380822) strips the server's half of BeginPlay and EndPlay (slots 0x60/0x61, 0x16459A0 / 0x164AAD0): each is
// UActorComponent's and a GetOwnerRole() call whose result is unused. Nothing else spawns an island's holder, so the
// server's values stay in PendingReplOverrides and the clients' GetPropertyOverrideRepl finds none: their devices'
// and islands' options never resolve (the options menu shows the old values, the client-side visuals don't change).
bool UFortPropertyOverrideReplComponent::HookVTables()
{
#if WITH_SERVER_CODE
    UClass* const Class = StaticClass();
    if (!Class || !Member_PendingReplOverrides.IsAvailable() || !Member_ReplOverrideData.IsAvailable() || !AFortPropertyOverrideReplShared::StaticClass()
        || !Natives::AActor_FlushNetDormancy)
    {
        UE_LOG(LogFort, Error, TEXT("Finder: UFortPropertyOverrideReplComponent's members, its holder class or FlushNetDormancy are missing, so the islands' shared override values aren't restored"));
        return false;
    }
    UObject* const ComponentDefault = UActorComponent::StaticClass()->GetDefaultObject(false);
    UObject* const Default = Class->GetDefaultObject(false);
    void** const ComponentVTable = ComponentDefault ? *reinterpret_cast<void***>(ComponentDefault) : nullptr;
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    const auto IsCode = [](const void* Address)
    {
        return reinterpret_cast<uintptr_t>(Address) >= Finder::TextBegin() && reinterpret_cast<uintptr_t>(Address) < Finder::TextEnd();
    };
    // BeginPlay and EndPlay: the two adjacent overrides whose first and last branches are UActorComponent's own of the
    // slot. Stripped, each has one more, to the same GetOwnerRole (BeginPlay tail-jumps to it, EndPlay calls it first).
    int32_t BeginPlayIndex = -1;
    bool bStripped = false;
    for (int32_t Index = 1; ComponentVTable && VTable && Index + 1 < 0x100 && IsCode(ComponentVTable[Index + 1]) && BeginPlayIndex < 0; ++Index)
    {
        if (VTable[Index] == ComponentVTable[Index] || VTable[Index + 1] == ComponentVTable[Index + 1] || !IsCode(VTable[Index]) || !IsCode(VTable[Index + 1]))
        {
            continue;
        }
        // 16.00 (CL-15685441) drops the unused GetOwnerRole: each is only the jump to UActorComponent's (0x1D789A8, 0x2404D10).
        const auto OnlyJumpsTo = [](const void* Function, const void* Target)
        {
            return *static_cast<const uint8_t*>(Function) == 0xE9 && Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Function), 1, 5) == reinterpret_cast<uintptr_t>(Target);
        };
        if (Finder::HasColdPieces() && OnlyJumpsTo(VTable[Index], ComponentVTable[Index]) && OnlyJumpsTo(VTable[Index + 1], ComponentVTable[Index + 1]))
        {
            BeginPlayIndex = Index;
            bStripped = true;
            break;
        }
        const auto BeginBranches = Finder::DecodedDirectBranches(reinterpret_cast<uintptr_t>(VTable[Index]));
        const auto EndBranches = Finder::DecodedDirectBranches(reinterpret_cast<uintptr_t>(VTable[Index + 1]));
        if (!BeginBranches.empty() && BeginBranches.front().second == reinterpret_cast<uintptr_t>(ComponentVTable[Index])
            && !EndBranches.empty() && EndBranches.back().second == reinterpret_cast<uintptr_t>(ComponentVTable[Index + 1]))
        {
            BeginPlayIndex = Index;
            bStripped = BeginBranches.size() == 2 && EndBranches.size() == 2 && BeginBranches.back().second == EndBranches.front().second;
        }
    }
    if (BeginPlayIndex < 0)
    {
        UE_LOG(LogFort, Error, TEXT("Finder: UFortPropertyOverrideReplComponent::BeginPlay not found, so the islands' shared override values aren't restored"));
        return false;
    }
    if (!bStripped)
    {
        UE_LOG(LogFort, Log, TEXT("Finder: UFortPropertyOverrideReplComponent::BeginPlay is native in this build (slot 0x%X)"), BeginPlayIndex);
        return false;
    }
    BeginPlayOG = reinterpret_cast<decltype(BeginPlayOG)>(VTable[BeginPlayIndex]);
    EndPlayOG = reinterpret_cast<decltype(EndPlayOG)>(VTable[BeginPlayIndex + 1]);
    int32_t Swapped = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UObject* const ClassDefault = It->IsChildOf(Class) ? It->GetDefaultObject(false) : nullptr;
        void** const ClassVTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (ClassVTable && ClassVTable[BeginPlayIndex] == reinterpret_cast<void*>(BeginPlayOG) && ClassVTable[BeginPlayIndex + 1] == reinterpret_cast<void*>(EndPlayOG))
        {
            Hooks::SwapVTable(L"UFortPropertyOverrideReplComponent::BeginPlay", ClassVTable, BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK));
            Hooks::SwapVTable(L"UFortPropertyOverrideReplComponent::EndPlay", ClassVTable, BeginPlayIndex + 1, reinterpret_cast<void*>(&EndPlayHK));
            ++Swapped;
        }
    }
    UE_LOG(LogFort, Log, TEXT("Finder: UFortPropertyOverrideReplComponent's server half is stripped: BeginPlay/EndPlay (slots 0x%X/0x%X, 0x%llX/0x%llX) spawn and destroy the island's shared override values (in %d classes)"),
        BeginPlayIndex, BeginPlayIndex + 1, reinterpret_cast<uintptr_t>(BeginPlayOG) - Finder::ImageBase(), reinterpret_cast<uintptr_t>(EndPlayOG) - Finder::ImageBase(), Swapped);
    return Swapped > 0;
#else
    return false;
#endif
}
