#include "pch.h"
#include "Curie/FortCurieSpatialManager.h"
#include "Building/BuildingActor.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "Hooks.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Log.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCurie, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortCurie)

// How many of a match's first ignitions and spreads are logged.
static constexpr int32_t LoggedFires = 20;

static bool GetCollidingBounds(const AActor* Actor, FBox& OutBounds)
{
    FVector Origin;
    FVector Extent;
    if (!Actor)
    {
        return false;
    }
    Actor->GetActorBounds(true, Origin, Extent);
    if (Extent.X <= 0.0f && Extent.Y <= 0.0f && Extent.Z <= 0.0f)
    {
        return false;
    }
    OutBounds = FBox(Origin - Extent, Origin + Extent);
    return true;
}

// UFortCurieFirePropagationManager's config DefaultFireBoundsExpansion (13.00's DefaultGame.ini: 30 each way).
static FVector DefaultFireBoundsExpansion()
{
    static const UClass* const ManagerClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortCurieFirePropagationManager");
    static UProperty* const Property = ManagerClass ? const_cast<UClass*>(ManagerClass)->FindPropertyByName(FName(L"DefaultFireBoundsExpansion", FNAME_Find)) : nullptr;
    if (!Property || Property->ElementSize != sizeof(FVector))
    {
        return FVector(0.0f, 0.0f, 0.0f);
    }
    return *reinterpret_cast<const FVector*>(reinterpret_cast<const uint8_t*>(const_cast<UClass*>(ManagerClass)->GetDefaultObject()) + Property->GetOffset_ForInternal());
}

bool UFortCurieSpatialManager::GetActorBounds(const AActor* Actor, const UObject* CurieComponent, const FGameplayTag* ElementIdentifier, FBox* OutBounds) const
{
#if WITH_SERVER_CODE
    return OutBounds && GetCollidingBounds(Actor, *OutBounds);
#else
    return false;
#endif
}

bool UFortCurieSpatialManager::GetActorsInBounds(const FBox* Bounds, TArray<AActor*>* OutActors) const
{
#if WITH_SERVER_CODE
    if (!Bounds || !Bounds->IsValid || !OutActors)
    {
        return false;
    }
    TArray<uint8_t> ObjectTypes;
    for (uint8_t ObjectType = 0; ObjectType < 32; ++ObjectType)
    {
        ObjectTypes.Add(ObjectType);
    }
    const TArray<AActor*> Found = UKismetSystemLibrary::BoxOverlapActors(const_cast<UFortCurieSpatialManager*>(this), Bounds->GetCenter(), Bounds->GetExtent(), ObjectTypes,
        ABuildingActor::StaticClass(), TArray<AActor*>());
    for (AActor* const Actor : Found)
    {
        const ABuildingActor* const Building = Cast<ABuildingActor>(reinterpret_cast<UObject*>(Actor));
        if (Building && !Building->bDestroyed)
        {
            OutActors->AddUnique(Actor);
        }
    }
    static int32_t Logged = 0;
    if (Logged < LoggedFires)
    {
        ++Logged;
        const FVector Center = Bounds->GetCenter();
        UE_LOG(LogFortCurie, Log, TEXT("Fire: a burning actor at (%.0f, %.0f, %.0f) has %d buildings around it"), Center.X, Center.Y, Center.Z, OutActors->Num());
    }
    return OutActors->Num() > 0;
#else
    return false;
#endif
}

bool UFortCurieSpatialManager::CanPropagateBetweenActors(const AActor* Actor, const AActor* OtherActor) const
{
#if WITH_SERVER_CODE
    FBox Bounds;
    FBox OtherBounds;
    if (Actor == OtherActor || !GetCollidingBounds(Actor, Bounds) || !GetCollidingBounds(OtherActor, OtherBounds))
    {
        return false;
    }
    const FVector Expansion = DefaultFireBoundsExpansion();
    const FVector Min = Bounds.Min - Expansion;
    const FVector Max = Bounds.Max + Expansion;
    const bool bReaches = Min.X <= OtherBounds.Max.X && OtherBounds.Min.X <= Max.X && Min.Y <= OtherBounds.Max.Y && OtherBounds.Min.Y <= Max.Y
        && Min.Z <= OtherBounds.Max.Z && OtherBounds.Min.Z <= Max.Z;
    static int32_t Logged = 0;
    if (bReaches && Logged < LoggedFires)
    {
        ++Logged;
        UE_LOG(LogFortCurie, Log, TEXT("Fire: %s burns and can spread to %s"), *Actor->GetName(), *OtherActor->GetName());
    }
    return bReaches;
#else
    return false;
#endif
}

void UFortCurieSpatialManager::HookCalls()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked || !StaticClass())
    {
        return;
    }
    bHooked = true;
    Finder::FFortCurieSpatialManagerCalls Calls;
    if (!Finder::ResolveFortCurieSpatialManagerLive(Calls))
    {
        return;
    }
    const auto GetActorBoundsCall = +[](const UFortCurieSpatialManager* This, const AActor* Actor, const UObject* CurieComponent, const FGameplayTag* ElementIdentifier, FBox* OutBounds)
    {
        return This->GetActorBounds(Actor, CurieComponent, ElementIdentifier, OutBounds);
    };
    const auto GetActorsInBoundsCall = +[](const UFortCurieSpatialManager* This, const FBox* Bounds, TArray<AActor*>* OutActors)
    {
        return This->GetActorsInBounds(Bounds, OutActors);
    };
    const auto CanPropagateCall = +[](const UFortCurieSpatialManager* This, const AActor* Actor, const AActor* OtherActor)
    {
        return This->CanPropagateBetweenActors(Actor, OtherActor);
    };
    const bool bBounds = Hooks::RedirectCall(L"UFortCurieSpatialManager::GetActorBounds", Calls.GetActorBounds, reinterpret_cast<void*>(GetActorBoundsCall));
    const bool bAttached = Hooks::RedirectCall(L"UFortCurieSpatialManager::GetActorsInBounds (fire's NotifyElementAttached)", Calls.GetActorsInBoundsAttached, reinterpret_cast<void*>(GetActorsInBoundsCall));
    const bool bTick = Hooks::RedirectCall(L"UFortCurieSpatialManager::GetActorsInBounds (fire's Tick)", Calls.GetActorsInBoundsTick, reinterpret_cast<void*>(GetActorsInBoundsCall));
    const bool bCanPropagate = Hooks::RedirectCall(L"UFortCurieSpatialManager::CanPropagateBetweenActors", Calls.CanPropagateBetweenActors, reinterpret_cast<void*>(CanPropagateCall));
    if (bBounds && bAttached && bTick && bCanPropagate)
    {
        Log::Info(L"Fire: a burning building finds the buildings around it again (UFortCurieSpatialManager's three stripped members)");
    }
    else
    {
        Log::Error(L"Fire: UFortCurieSpatialManager's stripped members are not all restored (bounds {}, attached {}, tick {}, propagate {}), fire doesn't spread as it should", bBounds, bAttached,
            bTick, bCanPropagate);
    }
#endif
}
