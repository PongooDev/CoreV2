#include "pch.h"
#include "Building/BuildingProp_AISpawner.h"
#include "AI/Navigation/NavigationData.h"
#include "AI/Navigation/NavigationSystem.h"
#include "Building/BuildingRift.h"
#include "Containers/UnrealString.h"
#include "Engine/World.h"
#include "Finder.h"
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
namespace
{

    // UE 4.23's FStreamableHandle, as far as GetLoadedAssets reads it (10.10 0x34182D0): bLoadCompleted +0x10,
    // bReleased +0x11, bCanceled +0x12, RequestedAssets +0x60, ChildHandles +0x70, OwningManager +0x90. A completed,
    // released handle resolves each requested path itself (FSoftObjectPath::ResolveObject) instead of asking a manager.
    struct FStreamableHandleView
    {
        uint8_t SharedFromThis[0x10] = {};
        bool bLoadCompleted = true;
        bool bReleased = true;
        bool bCanceled = false;
        uint8_t Pad13[0x60 - 0x13] = {};
        TArray<FSoftObjectPtr::FSoftObjectPath> RequestedAssets;
        uint8_t ChildHandles[0x10] = {};
        uint8_t ParentHandles[0x10] = {};
        void* OwningManager = nullptr;
    };
    static_assert(offsetof(FStreamableHandleView, RequestedAssets) == 0x60 && offsetof(FStreamableHandleView, OwningManager) == 0x90);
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

// Core's check for 11.00 Creative's creatures, which only fight back when hit and never chase: the world's navigation
// data and whether the rift's spot is on it. Fiends path on it (BT_AthenaHuskBase's FortBTTask_GameMoveTo to
// GoalActor). 11.00's Apollo_Nav_Gameplay brings only AthenaNavMesh-Phoebe (its config: Phoebe alone, no
// bAutoSpawnMissingNavData), 10.40's Athena_Nav_Mall an AthenaNavMesh-Deimos; and on 11.00 the hub volume's nav
// generation observer (AFortMinigame::RegisterVolumeAsNavigationObserver) never fired, so UAthenaNavSystem's check
// (0x7FF6F965C7F0 in the 13338 IDB: no MainNavData, or dirty tiles in the volume) never passed.
static void LogRiftNavigation(AActor* Rift, const wchar_t* Moment)
{
    UWorld* const World = Rift ? Rift->GetWorld() : nullptr;
    UNavigationSystem* const NavSys = World ? World->GetNavigationSystem() : nullptr;
    if (!NavSys)
    {
        UE_LOG(LogFort, Log, TEXT("Creative creatures: %s %s: the world has no navigation system"), *(Rift ? Rift->GetName() : FString(L"no rift")), Moment);
        return;
    }
    ANavigationData* const Main = NavSys->GetDefaultNavDataInstance();
    FString DataText;
    for (ANavigationData* NavData : NavSys->NavDataSet)
    {
        DataText += FString::Printf(L"%s%s%s", DataText.IsEmpty() ? L"" : L", ", *(NavData ? NavData->GetName() : FString(L"null")),
            *(NavData && ANavigationData::HasRuntimeGeneration() ? FString::Printf(L" (runtime generation %d)", static_cast<int32_t>(NavData->RuntimeGeneration)) : FString()));
    }
    const FVector Location = Rift->GetTransform().Translation;
    // The data's DefaultQueryExtent (ANavigationData::GetDefaultQueryExtent), what the fiends' moves project with;
    // 300 x 300 x 500 where the build has none.
    FVector Extent = Main ? Main->GetDefaultQueryExtent() : FVector(0.0f, 0.0f, 0.0f);
    if (Extent.X <= 0.0f || Extent.Y <= 0.0f || Extent.Z <= 0.0f)
    {
        Extent = FVector(300.0f, 300.0f, 500.0f);
    }
    FVector Projected(0.0f, 0.0f, 0.0f);
    const bool bOnNavigation = Main && UNavigationSystem::K2_ProjectPointToNavigation(reinterpret_cast<UObject*>(World), Location, Projected, Main, Extent);
    UE_LOG(LogFort, Log, TEXT("Creative creatures: %s %s: %s has main navigation data %s, %d in all (%s); the rift at (%.0f, %.0f, %.0f) %s"),
        *Rift->GetName(), Moment, *reinterpret_cast<UObject*>(NavSys)->GetName(), *(Main ? Main->GetName() : FString(L"none")),
        NavSys->NavDataSet.Num(), *DataText, Location.X, Location.Y, Location.Z,
        *(bOnNavigation ? FString::Printf(L"projects onto it at (%.0f, %.0f, %.0f)", Projected.X, Projected.Y, Projected.Z) : FString(L"doesn't project onto it")));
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
    FStreamableHandleView Handle;
    PopulateOverrideAssets(Handle.RequestedAssets);
    struct FSharedHandle
    {
        FStreamableHandleView* Object;
        void* ReferenceController;
    } const SharedHandle{ &Handle, nullptr };
    Virtual<void (*)(ABuildingProp_AISpawner*, const FSharedHandle*)>(this, DestroyRiftIndex + OnOverrideAssetsLoadedOffset)(this, &SharedHandle);
    AAthenaCreativeRift* Rift = CreativeRift;
    UE_LOG(LogFortBuilding, Log, TEXT("ABuildingProp_AISpawner::OnOverrideAssetsLoaded: %s set %s up from %d assets"), *GetName(),
        Rift ? *Rift->GetName() : TEXT("no rift"), Handle.RequestedAssets.Num());
    if (UWorld* World = Rift ? Rift->GetWorld() : nullptr)
    {
        LogRiftNavigation(Rift, L"as its encounter starts");
        const FWeakObjectPtr WeakRift(reinterpret_cast<UObject*>(Rift));
        FTimerHandle TimerHandle;
        World->GetTimerManager().SetTimer(TimerHandle, FTimerDelegate::CreateLambda([WeakRift]()
        {
            LogRiftNavigation(static_cast<AActor*>(WeakRift.Get()), L"30 s later");
        }), 30.0f, false);
    }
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
    bool bStripped = false;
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
