#include "pch.h"
#include "Creative/FortVolume.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "Items/FortPickup.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Math/Vector.h"
#include "Natives.h"
#include "UObject/Class.h"
#include "UObject/Stack.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortVolume, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortVolume)

// 11.50 CL-11265652 0x1CDE000 and 0x1CF9D60 open with a global check (0x1CE3020) the dump doesn't decode; the volume's own
// authority (Role, +0xF0 there) is the one both test.
static bool IsBudgetedOnVolume(const AFortVolume* Volume, const AActor* Actor)
{
    // An actor the island doesn't save (players, pickups, projectiles), or any actor while the island is read-only or
    // never saved, goes to the TransientTracker's class limits instead (AddTransientInstance).
    return Volume && Volume->Role == ROLE_Authority && Actor && Natives::FortVolume_ShouldSaveActor(Actor) && Volume->VolumeState != EVolumeState::ReadOnly
        && !Volume->bNeverAllowSaving;
}

// One of the ini's transient limits, and an island's pickups that count against it, the oldest first.
struct FTransientInstanceLimit
{
    UClass* ActorClass = nullptr;
    // A limit on pickups of one item instead (TransientPickupLimits).
    FName ItemDefinition;
    int32_t MaxNumberOfInstances = 0;
};

struct FTransientInstance
{
    TWeakObjectPtr<AActor> Actor;
    float CreationTime = 0.0f;
};

// The TransientTracker's counts: TMap<UClass*, {UClass*, int32 Max, TArray<TWeakObjectPtr<AActor>>}> at its start in 12.00
// (CL-11556442), unreflected, and with a second map before ChildClassesAtLimit from 13.20 (CL-13777676).
struct FTransientInstances
{
    TWeakObjectPtr<UFortVolumeObjectTrackingComponent> Component;
    // One list for each of TransientLimits().
    TArray<TArray<FTransientInstance>> Instances;
};
static TArray<FTransientInstances> TransientTrackers;

// The ini's limits Core keeps. 12.00's tracker (0x1BFEA40) destroys the oldest over the limit through 0x1A81C00, which knows
// buildings, pickups, vehicles, AI pawns and physics objects, and does nothing for the list's other class
// (FortPlayerPawnAthena). Only pickups are kept here: a class whose actors an island may save stays unlimited, as the
// SavedClassLimits do (islands built without them would lose their extra devices when they load).
static const TArray<FTransientInstanceLimit>& TransientLimits()
{
    static const TArray<FTransientInstanceLimit> Limits = []
    {
        TArray<FTransientInstanceLimit> Result;
        UFortCreativeBudgeterData* Data = GetMutableDefault<UFortCreativeBudgeterData>();
        UClass* PickupClass = AFortPickup::StaticClass();
        if (!Data || !PickupClass)
        {
            return Result;
        }
        if (UFortCreativeBudgeterData::HasTransientClassLimits())
        {
            TStructArray<FFortCreativeBudgetClassInstanceLimit>& ClassLimits = Data->GetMember_TransientClassLimits();
            for (int32_t Index = 0; Index < ClassLimits.Num(); ++Index)
            {
                const FString Path = ClassLimits[Index].GetMember_ActorClass().ObjectID.AssetPathName.ToString();
                const int32_t Max = ClassLimits[Index].MaxNumberOfInstances;
                UClass* Class = FindObject<UClass>(nullptr, *Path);
                const bool bPickup = Class && Class->IsChildOf(PickupClass);
                const bool bSaved = bPickup && Natives::FortVolume_ShouldSaveActor(static_cast<AActor*>(static_cast<void*>(Class->GetDefaultObject())));
                const bool bKept = bPickup && !bSaved && Max > 0;
                UE_LOG(LogFortVolume, Log, TEXT("Creative: island limit of %d %s: %s"), Max, *Path,
                    bKept ? TEXT("kept") : bSaved ? TEXT("not kept, the island saves them") : TEXT("not kept, not a pickup"));
                if (bKept)
                {
                    FTransientInstanceLimit Limit;
                    Limit.ActorClass = Class;
                    Limit.MaxNumberOfInstances = Max;
                    Result.Add(Limit);
                }
            }
        }
        // 13.20's: its counting is stripped and no earlier build has it. Best guess from the names: as the class limits, for the
        // pickups of one item.
        if (UFortCreativeBudgeterData::HasTransientPickupLimits())
        {
            TStructArray<FFortCreativeBudgetPickupInstanceLimit>& PickupLimits = Data->GetMember_TransientPickupLimits();
            for (int32_t Index = 0; Index < PickupLimits.Num(); ++Index)
            {
                const FName Item = PickupLimits[Index].GetMember_ItemDefinition().ObjectID.AssetPathName;
                const int32_t Max = PickupLimits[Index].MaxNumberOfInstances;
                UE_LOG(LogFortVolume, Log, TEXT("Creative: island limit of %d pickups of %s: %s"), Max, *Item.ToString(), Max > 0 ? TEXT("kept") : TEXT("not kept"));
                if (Max > 0)
                {
                    FTransientInstanceLimit Limit;
                    Limit.ActorClass = PickupClass;
                    Limit.ItemDefinition = Item;
                    Limit.MaxNumberOfInstances = Max;
                    Result.Add(Limit);
                }
            }
        }
        return Result;
    }();
    return Limits;
}

static FTransientInstances* FindTransientInstances(const UFortVolumeObjectTrackingComponent* Component)
{
    for (FTransientInstances& Tracker : TransientTrackers)
    {
        if (Tracker.Component.Get() == Component)
        {
            return &Tracker;
        }
    }
    return nullptr;
}

void UFortVolumeObjectTrackingComponent::AddTransientInstance(AActor* Actor)
{
    // The build turns the limits on for the Creative and Playground playlists (13.20 0x2115260); Core keeps them to Creative.
    const TArray<FTransientInstanceLimit>& Limits = TransientLimits();
    if (Limits.Num() == 0 || !HasTransientTracker() || !Actor || !Actor->IsA(AFortPickup::StaticClass()) || Actor->IsPendingKill() || Actor->Role != ROLE_Authority
        || Natives::FortVolume_ShouldSaveActor(Actor) || !AFortPlayerControllerAthena::IsCreativeMatch(Actor))
    {
        return;
    }
    FTransientInstances* Tracker = FindTransientInstances(this);
    if (!Tracker)
    {
        for (int32_t Index = TransientTrackers.Num() - 1; Index >= 0; --Index)
        {
            if (!TransientTrackers[Index].Component.IsValid())
            {
                TransientTrackers.RemoveAt(Index);
            }
        }
        TransientTrackers.InsertDefaulted(TransientTrackers.Num());
        Tracker = &TransientTrackers[TransientTrackers.Num() - 1];
        Tracker->Component = this;
        Tracker->Instances.InsertDefaulted(0, Limits.Num());
    }

    UWorld* World = Actor->GetWorld();
    const float CreationTime = (World ? World->GetTimeSeconds() : 0.0f) - Actor->GetGameTimeSinceCreation();
    const UObject* Item = static_cast<UObject*>(static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(static_cast<AFortPickup*>(Actor)->PrimaryPickupItemEntry).ItemDefinition));
    const FName ItemPath = Item ? FName(*Item->GetPathName()) : FName();
    TArray<AActor*> OverLimit;
    for (int32_t LimitIndex = 0; LimitIndex < Limits.Num(); ++LimitIndex)
    {
        const FTransientInstanceLimit& Limit = Limits[LimitIndex];
        if (!Actor->IsA(Limit.ActorClass) || (Limit.ItemDefinition != FName() && Limit.ItemDefinition != ItemPath))
        {
            continue;
        }
        TArray<FTransientInstance>& Instances = Tracker->Instances[LimitIndex];
        int32_t InsertAt = 0;
        for (int32_t Index = Instances.Num() - 1; Index >= 0; --Index)
        {
            const AActor* Instance = Instances[Index].Actor.Get();
            if (!Instance || Instance == Actor)
            {
                Instances.RemoveAt(Index);
                InsertAt -= InsertAt > 0 ? 1 : 0;
            }
            else if (InsertAt == 0 && Instances[Index].CreationTime <= CreationTime)
            {
                InsertAt = Index + 1;
            }
        }
        Instances.InsertDefaulted(InsertAt);
        Instances[InsertAt].Actor = Actor;
        Instances[InsertAt].CreationTime = CreationTime;
        for (int32_t Index = 0; Index < Instances.Num() - Limit.MaxNumberOfInstances; ++Index)
        {
            OverLimit.AddUnique(Instances[Index].Actor.Get());
        }
    }
    // Last: a destroyed pickup leaves the island, which comes back here through RemoveActor.
    for (AActor* Oldest : OverLimit)
    {
        if (Oldest->IsPendingKill())
        {
            continue;
        }
        UE_LOG(LogFortVolume, Log, TEXT("Creative: the island is over its limit of pickups, its oldest goes: %s"), *Oldest->GetName());
        Oldest->Destroy(true, true);
    }
}

void UFortVolumeObjectTrackingComponent::RemoveTransientInstance(AActor* Actor)
{
    FTransientInstances* Tracker = Actor ? FindTransientInstances(this) : nullptr;
    if (!Tracker)
    {
        return;
    }
    for (TArray<FTransientInstance>& Instances : Tracker->Instances)
    {
        for (int32_t Index = Instances.Num() - 1; Index >= 0; --Index)
        {
            if (Instances[Index].Actor.Get(true) == Actor)
            {
                Instances.RemoveAt(Index);
            }
        }
    }
}

void UFortVolumeObjectTrackingComponent::AddActorAtLocation(AActor* Actor, const FVector& Location)
{
    AFortVolume* Volume = ParentVolume;
    if (!Volume || !Volume->IsA(AFortVolume::StaticClass()))
    {
        return;
    }
    if (!IsBudgetedOnVolume(Volume, Actor))
    {
        if (Volume->Role == ROLE_Authority)
        {
            AddTransientInstance(Actor);
        }
        return;
    }
    // 11.50 also takes this path with bRunNewVersion and no ObjectTracker yet; the constructor leaves bRunNewVersion off
    // (12.21 0x1FFA92F), and the ObjectTracker (heatmap) isn't restored.
    if (!bRunNewVersion)
    {
        GetMember_BudgetTracker().AddActorInternal(Actor);
    }
}

void UFortVolumeObjectTrackingComponent::RemoveActor(AActor* Actor, UActorComponent* ActorComponent, APawn* InstigatorPawn, AFortVolume* Volume)
{
    if (!IsBudgetedOnVolume(Volume, Actor))
    {
        RemoveTransientInstance(Actor);
    }
    else if (!bRunNewVersion)
    {
        GetMember_BudgetTracker().RemoveActorInternal(Actor);
    }
}

DEFINE_FUNCTION(UFortVolumeObjectTrackingComponent::execAddActorAtLocation)
{
    P_GET_OBJECT(AActor, Z_Param_Actor);
    P_GET_STRUCT(FVector, Z_Param_Location);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortVolumeObjectTrackingComponent*>(Context)->AddActorAtLocation(Z_Param_Actor, Z_Param_Location);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortVolumeObjectTrackingComponent::execRemoveActor)
{
    P_GET_OBJECT(AActor, Z_Param_Actor);
    P_GET_OBJECT(UActorComponent, Z_Param_ActorComponent);
    P_GET_OBJECT(APawn, Z_Param_InstigatorPawn);
    P_GET_OBJECT(AFortVolume, Z_Param_Volume);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortVolumeObjectTrackingComponent*>(Context)->RemoveActor(Z_Param_Actor, Z_Param_ActorComponent, Z_Param_InstigatorPawn, Z_Param_Volume);
    P_NATIVE_END;
}

void UFortVolumeObjectTrackingComponent::HookNatives()
{
#if WITH_SERVER_CODE
    UFunction* Add = StaticClass() ? FindStaticFunction_AddActorAtLocation() : nullptr;
    UFunction* Remove = Add ? FindStaticFunction_RemoveActor() : nullptr;
    if (!Remove)
    {
        return;
    }
    // 11.30-11.50 have the bodies (11.50 0x1CDE000 / 0x1CF9D60); 12.00 on runs the shared empty function.
    if (!Finder::ExecRunsStub(Add) || !Finder::ExecRunsStub(Remove))
    {
        UE_LOG(LogFortVolume, Log, TEXT("Finder: UFortVolumeObjectTrackingComponent::AddActorAtLocation and RemoveActor are intact in this build"));
        return;
    }
    if (Natives::bFortCreativeBudgetCutOut)
    {
        UE_LOG(LogFortVolume, Log, TEXT("Finder: this build has no Creative budget costs or checks left, so the island's memory stays at 0 and limits nothing"));
        return;
    }
    if (Add->NumParms != 2 || Remove->NumParms != 4 || !Member_ParentVolume.IsAvailable() || !Member_bRunNewVersion.IsAvailable() || !FFortCreativeBudgetTracker::HasBudgets()
        || !FFortCreativeBudget::StaticStruct() || !AFortVolume::HasNeverAllowSaving() || AFortVolume::VolumeStateOffset() < 0 || !Finder::ResolveCreativeBudgetTrackingLive())
    {
        UE_LOG(LogFortVolume, Error, TEXT("Finder: UFortVolumeObjectTrackingComponent::AddActorAtLocation/RemoveActor are stripped but not restored (a piece wasn't found), so the island's memory stays at 0"));
        return;
    }
    if (HasTransientTracker())
    {
        TransientLimits();
    }
    Add->SetNativeFunc(&execAddActorAtLocation);
    Remove->SetNativeFunc(&execRemoveActor);
    UE_LOG(LogFortVolume, Log, TEXT("Hook UFortVolumeObjectTrackingComponent: AddActorAtLocation, RemoveActor natives (the island's budget takes its actors)"));
#endif
}
