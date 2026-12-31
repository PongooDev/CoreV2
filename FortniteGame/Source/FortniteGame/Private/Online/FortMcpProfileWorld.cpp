#include "pch.h"
#include "Online/FortMcpProfileWorld.h"
#include "Delegates/DelegateBase.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortGameState.h"
#include "Items/FortInventory.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"
#include "UObject/WeakObjectPtr.h"

#include <cstring>

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

void* UFortMcpProfileWorld::BindToPlayerController(AFortPlayerController* PlayerController, bool bUseOutpostInventory)
{
    void* const Result = BindToPlayerControllerOG(this, PlayerController, bUseOutpostInventory);

#if WITH_SERVER_CODE
    uint8_t* const Profile = reinterpret_cast<uint8_t*>(this);
    // 7.40 and later no longer clear the flag in the bind, so the finder has no offset (Natives stays -1), but the flag is
    // still there and reflected (8.20 +0x2C8). Nothing in the client exe sets it: the server code that did is stripped.
    // Leaving it false made AttemptUnregistrationSave (8.20 0x12BF4B0) skip the player's save at every unregistration
    // ("profile inventory wasn't initialized, skipped saved"): their backpack was unlocked unsaved (#628).
    if (*reinterpret_cast<void**>(Profile + Natives::UFortMcpProfileWorld_Inventory))
    {
        if (Natives::UFortMcpProfileWorld_bIsInventoryInitialized >= 0)
        {
            Profile[Natives::UFortMcpProfileWorld_bIsInventoryInitialized] = 1;
        }
        else
        {
            bIsInventoryInitialized = true;
        }
    }

    // Every world profile binds here: the theaters' backpacks (theater0, the event and Ventures ones) and the outpost.
    AFortInventory* const BoundInventory = *reinterpret_cast<AFortInventory**>(Profile + Natives::UFortMcpProfileWorld_Inventory);
    if (BoundInventory && !AFortPlayerController::HasServerModDurability())
    {
        int32_t Initialized = 0;
        TArray<UFortWorldItem*>& Items = static_cast<FFortItemList&>(BoundInventory->Inventory).ItemInstances;
        for (int32_t Index = 0; Index < Items.Num(); ++Index)
        {
            Initialized += BoundInventory->InitializeLoadedDurability(Items[Index]) ? 1 : 0;
        }
        if (Initialized > 0)
        {
            UE_LOG(LogFort, Log, TEXT("%s: %d of %d items came without a durability and start at full"), *static_cast<const FString&>(ProfileId), Initialized, Items.Num());
        }
    }

    FFortWorldPlayerLoadout& Loadout = CachedPlayerLoadout;
    const FString& Id = ProfileId;
    if (Loadout.bPlayerIsNew && Id.StartsWith(L"theater", ESearchCase::CaseSensitive))
    {
        UWorld* World = PlayerController ? PlayerController->GetWorld() : nullptr;
        AFortGameStateZone* GameState = World ? Cast<AFortGameStateZone>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
        InitializeTheater(GameState ? static_cast<const FString&>(GameState->TheaterUniqueId) : FString());
    }
#endif
    return Result;
}

void UFortMcpProfileWorld::InitializeTheater(const FString& TheaterGuid)
{
    Reflection::FParams Params(StaticFunction_InitializeTheater(), true);
    Params.Set(L"TheaterGuid", TheaterGuid);
    Params.Call(this);
}

void FDedicatedServerUrlContext::Bind(UObject* Object, void (*Completed)(UObject* Object, const void* Result))
{
    uint8_t* const Bytes = reinterpret_cast<uint8_t*>(this);
    *reinterpret_cast<FString*>(Bytes + Natives::FBaseUrlContext_UrlConfigName) = FString(L"McpDedicatedServerCommandUrl");
    *reinterpret_cast<int32_t*>(Bytes + Natives::FBaseUrlContext_ContextCredentials) = 1;
    if (!Object || !Completed)
    {
        return;
    }

    // FDelegateBase::Allocate(0x30): up to 4.1 the build's own. 4.2 inlines it into each CreateCopy (0x29824B0): its
    // FHeapAllocator delegate (Data, DelegateSize) is resized to 3 FAlignedInlineDelegateType when it isn't already.
    // The command's parameters are freshly initialized, so the delegate holds no instance to destroy first.
    uint8_t* Instance = nullptr;
    if (Natives::FBaseUrlContext_bHeapDelegate)
    {
        constexpr int32_t NewDelegateSize = 0x30 / sizeof(FAlignedInlineDelegateType);
        void*& Data = *reinterpret_cast<void**>(Bytes + Natives::FBaseUrlContext_Delegate);
        int32_t& DelegateSize = *reinterpret_cast<int32_t*>(Bytes + Natives::FBaseUrlContext_Delegate + 8);
        if (DelegateSize != NewDelegateSize)
        {
            Data = FMemory::Realloc(Data, NewDelegateSize * sizeof(FAlignedInlineDelegateType));
            DelegateSize = NewDelegateSize;
        }
        Instance = static_cast<uint8_t*>(Data);
    }
    else
    {
        Instance = static_cast<uint8_t*>(Natives::FDelegateBase_Allocate(Bytes + Natives::FBaseUrlContext_Delegate, 0x30));
    }
    if (!Instance)
    {
        return;
    }
    FMemory::Memzero(Instance, 0x30);
    *reinterpret_cast<void**>(Instance) = Natives::McpRequestDelegateInstanceVTable;
    if (DelegateInstance::UsesDestructorFirstLayout())
    {
        // 16.00 (CL 15685441, 0xBC459C and 0x35190F4): the handle comes before the object and the method.
        *reinterpret_cast<FDelegateHandle*>(Instance + 0x10) = FDelegateHandle(FDelegateHandle::GenerateNewHandle);
        *reinterpret_cast<FWeakObjectPtr*>(Instance + 0x18) = Object;
        *reinterpret_cast<void**>(Instance + 0x20) = reinterpret_cast<void*>(Completed);
        return;
    }
    *reinterpret_cast<FWeakObjectPtr*>(Instance + 0x08) = Object;
    *reinterpret_cast<void**>(Instance + 0x10) = reinterpret_cast<void*>(Completed);
    *reinterpret_cast<uint64_t*>(Instance + 0x28) = Natives::FDelegateHandle_GenerateNewID();
}

static bool SendCommand(UFortMcpProfileWorld* Profile, Reflection::FParams& Params, UObject* Object, void (*Completed)(UObject* Object, const void* Result))
{
    FDedicatedServerUrlContext* Context = static_cast<FDedicatedServerUrlContext*>(Params.GetAddress(L"Context"));
    if (!Context || !Finder::ResolveOutpostMcpRequestLive())
    {
        return false;
    }
    Context->Bind(Object, Completed);
    return Params.Call(Profile);
}

bool UFortMcpProfileWorld::DisintegrateItems(const TArray<FString>& ItemIds, const TArray<int32_t>& ItemCounts, UObject* Object, void (*Completed)(UObject* Object, const void* Result))
{
    Reflection::FParams Params(StaticFunction_DisintegrateItems(), true);
    Params.Set(L"itemsToDisintegrateIds", ItemIds);
    Params.Set(L"itemCountsToDisintegrate", ItemCounts);
    return SendCommand(this, Params, Object, Completed);
}

bool UFortMcpProfileWorld::DepositPostResources(const TArray<FString>& ItemIds, const TArray<int32_t>& ItemCounts, UObject* Object, void (*Completed)(UObject* Object, const void* Result))
{
    Reflection::FParams Params(StaticFunction_DepositPostResources(), true);
    Params.Set(L"itemsToDepositIds", ItemIds);
    Params.Set(L"itemCountsToDeposit", ItemCounts);
    return SendCommand(this, Params, Object, Completed);
}

bool UFortMcpProfileWorld::FabricateItem(const FString& TemplateId, UObject* Object, void (*Completed)(UObject* Object, const void* Result))
{
    Reflection::FParams Params(StaticFunction_FabricateItem(), true);
    Params.Set(L"TemplateId", TemplateId);
    return SendCommand(this, Params, Object, Completed);
}

void UFortMcpProfileWorld::HookVTables()
{
    UObject* ProfileDefault = StaticClass()->GetDefaultObject(false);
    void** ProfileVTable = ProfileDefault ? *reinterpret_cast<void***>(ProfileDefault) : nullptr;
    if (!ProfileVTable || !Finder::ResolveMcpProfileWorldLive(ProfileVTable))
    {
        return;
    }

    const int32_t Index = Natives::UFortMcpProfileWorld_BindToPlayerControllerIndex;
    void* const Bind = ProfileVTable[Index];
    BindToPlayerControllerOG = reinterpret_cast<decltype(BindToPlayerControllerOG)>(Bind);
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Bind)
        {
            Hooks::SwapVTable(L"UFortMcpProfileWorld::BindToPlayerController", VTable, Index, reinterpret_cast<void*>(&BindToPlayerControllerHK));
        }
    }
}

void* UFortMcpProfileWorld::BindToPlayerControllerHK(UFortMcpProfileWorld* This, AFortPlayerController* PlayerController, bool bUseOutpostInventory)
{
    return This->BindToPlayerController(PlayerController, bUseOutpostInventory);
}
