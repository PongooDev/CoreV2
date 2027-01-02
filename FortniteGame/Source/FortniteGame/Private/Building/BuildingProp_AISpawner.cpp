#include "pch.h"
#include "Building/BuildingProp_AISpawner.h"
#include "AI/FortAIDirector.h"
#include "AI/Navigation/NavigationData.h"
#include "AI/Navigation/NavigationSystem.h"
#include "Building/BuildingRift.h"
#include "Containers/UnrealString.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Hooks.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Math/Transform.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

DEFINE_LOG_CATEGORY_STATIC(LogFortBuilding, Log, All);

// After DestroyRift (10.10/10.31 0x1C8, 10.40 0x1C9): PopulateOverrideAssets +1, OnOverrideAssetsLoaded +2,
// NotifyAIPawnSpawned +3, NotifyAIPawnDespawned +4, then GetSpawnPosition and GetSpawnRotation (10.10 +5/+6). 10.31
// and 10.40 put NotifyAIPawnKilled (21.40's order) before them, so they are +6/+7 there.
static constexpr int32_t PopulateOverrideAssetsOffset = 1;
static constexpr int32_t OnOverrideAssetsLoadedOffset = 2;

static int32_t NextOverrideLoadId = 1;

// FStreamableHandle, as far as GetLoadedAssets reads it (10.10 0x34182D0, 14.20 0x4FB0CE0): a completed, released handle
// resolves each requested path itself (FSoftObjectPath::ResolveObject) instead of asking its OwningManager.
struct FStreamableHandleView
{
    uint8_t SharedFromThis[0x10] = {};
    bool bLoadCompleted = true;
    bool bReleased = true;
    bool bCanceled = false;
    uint8_t Pad13[0xA0 - 0x13] = {};
};

// Where the build's handle has its RequestedAssets: +0x60 up to 12.61, +0x68 on 13.40 to 14.20. OnOverrideAssetsLoaded's
// first call is GetLoadedAssets, which starts with cmp byte [rcx+10h], 0 (bLoadCompleted) and then takes the array's count,
// movsxd rax, [rcx+disp8].
static int32_t FindRequestedAssetsOffset(uintptr_t OnOverrideAssetsLoaded)
{
    for (uintptr_t Site = OnOverrideAssetsLoaded; Site < OnOverrideAssetsLoaded + 0x60; ++Site)
    {
        if (*reinterpret_cast<const uint8_t*>(Site) != 0xE8)
        {
            continue;
        }
        const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Finder::RelativeTarget(Site, 1, 5));
        if (!Finder::IsReadable(Code, 0x40))
        {
            continue;
        }
        static constexpr uint8_t ReadsLoadCompleted[] = { 0x80, 0x79, 0x10, 0x00 };
        static constexpr uint8_t ReadsCount[] = { 0x48, 0x63, 0x41 };
        bool bGetLoadedAssets = false;
        for (int32_t Index = 0; Index < 0x3C; ++Index)
        {
            bGetLoadedAssets = bGetLoadedAssets || memcmp(Code + Index, ReadsLoadCompleted, sizeof(ReadsLoadCompleted)) == 0;
            if (bGetLoadedAssets && memcmp(Code + Index, ReadsCount, sizeof(ReadsCount)) == 0)
            {
                return Code[Index + 3] - static_cast<int32_t>(sizeof(void*));
            }
        }
    }
    return -1;
}

static FString ToPathString(const FSoftObjectPtr::FSoftObjectPath& Path)
{
    FString Result = Path.AssetPathName.IsNone() ? FString() : Path.AssetPathName.ToString();
    return Path.SubPathString.Len() > 0 ? Result + L":" + Path.SubPathString : Result;
}

template <typename FunctionType>
static FunctionType Virtual(UObject* Object, int32_t Index)
{
    return reinterpret_cast<FunctionType>((*reinterpret_cast<void***>(Object))[Index]);
}

void ABuildingProp_AISpawner::SpawnRift()
{
#if WITH_SERVER_CODE
    UClass* RiftClass = CreativeRiftClass;
    if (Role != ROLE_Authority || !RiftClass || !RiftClass->IsChildOf(AAthenaCreativeRift::StaticClass()))
    {
        return;
    }
    FTransform SpawnTransform = GetTransform();
    SpawnTransform.Translation = GetSpawnPosition();
    SpawnTransform.Rotation = GetSpawnRotation();
    AAthenaCreativeRift* Rift = Cast<AAthenaCreativeRift>(UGameplayStatics::BeginDeferredActorSpawnFromClass(this, RiftClass, SpawnTransform, ESpawnActorCollisionHandlingMethod::AlwaysSpawn));
    if (!Rift)
    {
        UE_LOG(LogFortBuilding, Error, TEXT("SpawnRift: %s couldn't spawn its %s"), *GetName(), *RiftClass->GetName());
        return;
    }
    // The rift reports its pawns to its ParentTrap (NotifyAIPawnSpawned) and reads the device's knobs through it.
    Rift->ParentTrap = reinterpret_cast<ABuildingProp_DeimosSpawner*>(this);
    UGameplayStatics::FinishSpawningActor(Rift, SpawnTransform);
    CreativeRift = Rift;
    OnSpawnedRift(Rift);
    UE_LOG(LogFortBuilding, Log, TEXT("SpawnRift: %s spawned %s"), *GetName(), *Rift->GetName());

    // Epic's: PopulateOverrideAssets, then one FStreamableManager request for them whose handle goes to
    // OnOverrideAssetsLoaded (21.40 keeps it in LoadedAssetsHandle). Core can't make that request; the assets load
    // through UKismetSystemLibrary::LoadAsset one after another instead, a failed load moving on as a finished one does.
    if (!RequestOverrideAssetLoad(0))
    {
        OnOverrideAssetsLoaded();
    }
#endif
}

DEFINE_FUNCTION(ABuildingProp_AISpawner::execSpawnRift)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ABuildingProp_AISpawner*>(Context)->SpawnRift();
    P_NATIVE_END;
}

void ABuildingProp_AISpawner::OnSpawnedRift(ABuildingRift* SpawnedRift)
{
    UFunction* NativeEvent = FindStaticFunction_OnSpawnedRift();
    Reflection::FParams Params(NativeEvent ? FindFunction(NativeEvent->GetFName()) : nullptr, true);
    if (Params.Set(L"SpawnedRift", SpawnedRift))
    {
        Params.Call(this);
    }
}

void ABuildingProp_AISpawner::PopulateOverrideAssets(TArray<FSoftObjectPtr::FSoftObjectPath>& OutAssets)
{
    Virtual<void (*)(ABuildingProp_AISpawner*, TArray<FSoftObjectPtr::FSoftObjectPath>*)>(this, DestroyRiftIndex + PopulateOverrideAssetsOffset)(this, &OutAssets);
}

void ABuildingProp_AISpawner::OnOverrideAssetsLoaded()
{
    TArray<FSoftObjectPtr::FSoftObjectPath> RequestedAssets;
    PopulateOverrideAssets(RequestedAssets);
    // With the array 8 bytes off, no option reached the rift on 13.40 to 14.20, and a rift without its
    // InjectedOverrideCategories takes no player (14.20 0x1CB9A10): the creatures never came.
    static const int32_t FoundOffset = FindRequestedAssetsOffset(reinterpret_cast<uintptr_t>((*reinterpret_cast<void***>(this))[DestroyRiftIndex + OnOverrideAssetsLoadedOffset]));
    const int32_t RequestedAssetsOffset = FoundOffset >= static_cast<int32_t>(offsetof(FStreamableHandleView, Pad13)) && FoundOffset <= 0x80 ? FoundOffset : 0x60;
    FStreamableHandleView Handle;
    // The handle only borrows the array: GetLoadedAssets reads it and nothing frees it through the handle.
    memcpy(reinterpret_cast<uint8_t*>(&Handle) + RequestedAssetsOffset, &RequestedAssets, sizeof(RequestedAssets));
    struct FSharedHandle
    {
        FStreamableHandleView* Object;
        void* ReferenceController;
    } const SharedHandle{ &Handle, nullptr };
    Virtual<void (*)(ABuildingProp_AISpawner*, const FSharedHandle*)>(this, DestroyRiftIndex + OnOverrideAssetsLoadedOffset)(this, &SharedHandle);
    AAthenaCreativeRift* Rift = CreativeRift;
    UE_LOG(LogFortBuilding, Log, TEXT("ABuildingProp_AISpawner::OnOverrideAssetsLoaded: %s set %s up from %d assets (a handle's at +0x%X%s)"), *GetName(),
        Rift ? *Rift->GetName() : TEXT("no rift"), RequestedAssets.Num(), RequestedAssetsOffset, RequestedAssetsOffset == FoundOffset ? TEXT("") : TEXT(", not found"));
}

FVector ABuildingProp_AISpawner::GetSpawnPosition()
{
    FVector Result;
    Virtual<FVector* (*)(ABuildingProp_AISpawner*, FVector*)>(this, DestroyRiftIndex + GetSpawnPositionOffset)(this, &Result);
    return Result;
}

FQuat ABuildingProp_AISpawner::GetSpawnRotation()
{
    FQuat Result;
    Virtual<FQuat* (*)(ABuildingProp_AISpawner*, FQuat*)>(this, DestroyRiftIndex + GetSpawnPositionOffset + 1)(this, &Result);
    return Result;
}

bool ABuildingProp_AISpawner::RequestOverrideAssetLoad(int32_t Index)
{
#if WITH_SERVER_CODE
    TArray<FSoftObjectPtr::FSoftObjectPath> Assets;
    PopulateOverrideAssets(Assets);
    for (; HandleOverrideAssetLoadedFunction && Index < Assets.Num(); ++Index)
    {
        const FString Path = ToPathString(Assets[Index]);
        if (Path.Len() == 0)
        {
            continue;
        }
        const FLatentActionInfo LatentInfo{ Index + 1, NextOverrideLoadId++, HandleOverrideAssetLoadedFunction->GetFName(), this };
        if (UKismetSystemLibrary::LoadAsset(this, Path, LatentInfo))
        {
            return true;
        }
    }
#endif
    return false;
}

DEFINE_FUNCTION(ABuildingProp_AISpawner::execHandleOverrideAssetLoaded)
{
    P_GET_PROPERTY(UIntProperty, Linkage);
    P_FINISH;
    P_NATIVE_BEGIN;
    ABuildingProp_AISpawner* This = static_cast<ABuildingProp_AISpawner*>(Context);
    if (This->CreativeRift && !This->RequestOverrideAssetLoad(Linkage))
    {
        This->OnOverrideAssetsLoaded();
    }
    P_NATIVE_END;
}

bool ABuildingProp_AISpawner::HookNatives()
{
#if WITH_SERVER_CODE
    // Both of its subclasses' restores ask for it (the creature spawner's and the creature placer's).
    static const bool bRestored = RestoreNatives();
    return bRestored;
#else
    return false;
#endif
}

void ABuildingProp_AISpawner::HookCallSites()
{
#if WITH_SERVER_CODE
    // The AI director keeps the placed spawners, and where the navigation system has bPrioritizeNavigationAroundSpawners
    // the nav mesh builds the tiles around them first. Without the director's getter the list stays empty.
    uint8_t* BeginPlayCall = nullptr;
    uint8_t* EndPlayCall = nullptr;
    uint8_t* NavMeshCall = nullptr;
    if (!StaticClass() || !Finder::AISpawnerGetCurrentCalls(BeginPlayCall, EndPlayCall, NavMeshCall))
    {
        return;
    }
    // EndPlay first: the director keeps raw pointers.
    void* const GetCurrent = reinterpret_cast<void*>(&AFortAIDirector::GetCurrent);
    if (Hooks::RedirectCall(L"ABuildingProp_AISpawner::EndPlay AFortAIDirector::GetCurrent", EndPlayCall, GetCurrent)
        && Hooks::RedirectCall(L"ABuildingProp_AISpawner::BeginPlay AFortAIDirector::GetCurrent", BeginPlayCall, GetCurrent))
    {
        Hooks::RedirectCall(L"AAthenaNavMesh AFortAIDirector::GetCurrent", NavMeshCall, GetCurrent);
    }
#endif
}

bool ABuildingProp_AISpawner::RestoreNatives()
{
#if WITH_SERVER_CODE
    UClass* Class = StaticClass();
    UFunction* SpawnRiftFunction = Class ? FindStaticFunction_SpawnRift() : nullptr;
    UFunction* DestroyRiftFunction = Class ? FindStaticFunction_DestroyRift() : nullptr;
    if (!SpawnRiftFunction || !DestroyRiftFunction || !IsAvailable() || !AAthenaCreativeRift::HasEncounterSettings() || !UKismetSystemLibrary::HasLoadAsset()
        || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return false;
    }
    // SpawnRift takes no parameters, so its exec only steps the code pointer and tail-jumps to the native: on 10.10 it
    // is a shared exec (0xB78920) whose jmp goes to nullsub_1.
    const uintptr_t Exec = reinterpret_cast<uintptr_t>(SpawnRiftFunction->GetNativeFunc());
    bool bStripped = Finder::ExecHasNoBody(SpawnRiftFunction);
    for (uintptr_t Site = Exec; Exec && Site < Exec + 0x20 && !bStripped; ++Site)
    {
        const uint8_t Opcode = *reinterpret_cast<const uint8_t*>(Site);
        bStripped = (Opcode == 0xE9 || Opcode == 0xE8) && Finder::IsStubFunction(Finder::RelativeTarget(Site, 1, 5));
    }
    if (!bStripped)
    {
        UE_LOG(LogFort, Log, TEXT("Finder: ABuildingProp_AISpawner::SpawnRift is native in this build"));
        return false;
    }

    // DestroyRift's exec calls its virtual; its body destroys CreativeRift and clears it (10.10 0x13EE600: 0x2E1DC00 on the rift with false, true,
    // then mov qword [this+0B48h], 0), and
    // GetSpawnPosition reads SpawnLocation's component transform (10.10 0x13F7C60 at +5; 10.31 0x13C53D0 and 10.40
    // 0x139B180 at +6, after NotifyAIPawnKilled's empty slot). Both checked so the slots are taken only in these orders.
    UObject* Default = Class->GetDefaultObject(false);
    void** VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    const int32_t Index = Finder::ImplementationIndex(DestroyRiftFunction);
    int32_t PositionOffset = -1;
    for (int32_t Offset = 5; VTable && Index >= 0 && Member_SpawnLocation.IsAvailable() && Offset <= 6 && PositionOffset < 0; ++Offset)
    {
        PositionOffset = Finder::ReadsMemberAt(reinterpret_cast<uintptr_t>(VTable[Index + Offset]), Member_SpawnLocation.GetOffsetChecked()) ? Offset : -1;
    }
    if (PositionOffset < 0 || !Finder::ReadsMemberAt(reinterpret_cast<uintptr_t>(VTable[Index]), Member_CreativeRift.GetOffsetChecked()))
    {
        UE_LOG(LogFort, Error, TEXT("Finder: ABuildingProp_AISpawner's virtuals not found (DestroyRift slot 0x%X), so no creature spawner gets its rift"), Index);
        return false;
    }
    DestroyRiftIndex = Index;
    GetSpawnPositionOffset = PositionOffset;

    // A finished UKismetSystemLibrary::LoadAsset resumes its FLatentActionInfo: the callback target's ExecutionFunction
    // with the Linkage as its one int32 parameter, UObject::ExecuteUbergraph's signature.
    UFunction* Signature = UObject::StaticClass()->FindFunctionByName(FName(L"ExecuteUbergraph", FNAME_Find));
    HandleOverrideAssetLoadedFunction = Signature && Signature->ParmsSize == sizeof(int32_t) ? Class->AddNativeFunction(L"HandleOverrideAssetLoaded", &execHandleOverrideAssetLoaded, Signature) : nullptr;
    if (!HandleOverrideAssetLoadedFunction)
    {
        UE_LOG(LogFort, Error, TEXT("Hook ABuildingProp_AISpawner::HandleOverrideAssetLoaded: native not added, so no creature spawner gets its rift"));
        return false;
    }
    SpawnRiftFunction->SetNativeFunc(&execSpawnRift);
    UE_LOG(LogFort, Log, TEXT("Finder: ABuildingProp_AISpawner::SpawnRift is stripped, restored (DestroyRift slot 0x%X, PopulateOverrideAssets 0x%X, OnOverrideAssetsLoaded 0x%X, GetSpawnPosition 0x%X)"),
        Index, Index + PopulateOverrideAssetsOffset, Index + OnOverrideAssetsLoadedOffset, Index + PositionOffset);
    return true;
#else
    return false;
#endif
}
