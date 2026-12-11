#include "pch.h"
#include "Creative/FortVolume.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Math/Vector.h"
#include "Natives.h"
#include "UObject/Class.h"
#include "UObject/Stack.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortVolume, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortVolume)

// 11.50 CL-11265652 0x1CDE000 and 0x1CF9D60 open with a global check (0x1CE3020) the dump doesn't decode; the volume's own
// authority (Role, +0xF0 there) is the one both test.
static bool IsBudgetedOnVolume(const AFortVolume* Volume, const AActor* Actor)
{
    // An actor the island doesn't save (players, pickups, projectiles), or any actor while the island is read-only or
    // never saved, goes to the TransientTracker's class limits instead (behind a cvar; not restored).
    return Volume && Volume->Role == ROLE_Authority && Actor && Natives::FortVolume_ShouldSaveActor(Actor) && Volume->VolumeState != EVolumeState::ReadOnly
        && !Volume->bNeverAllowSaving;
}

void UFortVolumeObjectTrackingComponent::AddActorAtLocation(AActor* Actor, const FVector& Location)
{
    AFortVolume* Volume = ParentVolume;
    if (!Volume || !Volume->IsA(AFortVolume::StaticClass()) || !IsBudgetedOnVolume(Volume, Actor))
    {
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
    if (IsBudgetedOnVolume(Volume, Actor) && !bRunNewVersion)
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
    if (Add->NumParms != 2 || Remove->NumParms != 4 || !Member_ParentVolume.IsAvailable() || !Member_bRunNewVersion.IsAvailable() || !FFortCreativeBudgetTracker::HasBudgets()
        || !FFortCreativeBudget::StaticStruct() || !AFortVolume::HasNeverAllowSaving() || AFortVolume::VolumeStateOffset() < 0 || !Finder::ResolveCreativeBudgetTrackingLive())
    {
        UE_LOG(LogFortVolume, Error, TEXT("Finder: UFortVolumeObjectTrackingComponent::AddActorAtLocation/RemoveActor are stripped but not restored (a piece wasn't found), so the island's memory stays at 0"));
        return;
    }
    Add->SetNativeFunc(&execAddActorAtLocation);
    Remove->SetNativeFunc(&execRemoveActor);
    UE_LOG(LogFortVolume, Log, TEXT("Hook UFortVolumeObjectTrackingComponent: AddActorAtLocation, RemoveActor natives (the island's budget takes its actors)"));
#endif
}
