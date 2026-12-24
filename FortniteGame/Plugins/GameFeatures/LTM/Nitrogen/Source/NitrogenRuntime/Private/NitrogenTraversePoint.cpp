#include "pch.h"
#include "NitrogenTraversePoint.h"
#include "Athena/FortAthenaVehicle.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Finder.h"
#include "FortAthenaMutator_Nitrogen.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerState.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "NitrogenFare.h"
#include "NitrogenPlayerComponent.h"
#include "Pawns/FortPawn.h"
#include "Templates/Casts.h"

DEFINE_LOG_CATEGORY_STATIC(LogNitrogenTraversePoint, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogNitrogenTraversePoint)

void ANitrogenTraversePoint::OnStartOverlap(AActor* OverlappedActor, AActor* OtherActor)
{
#if WITH_SERVER_CODE
    AFortAthenaVehicle* const Vehicle = CurrentState == EAthenaTraversePointState::Active ? Cast<AFortAthenaVehicle>(reinterpret_cast<UObject*>(OtherActor)) : nullptr;
    AFortPlayerStateAthena* const Driver = AFortAthenaMutator_Nitrogen::GetDriverOf(Vehicle);
    UNitrogenPlayerComponent* const Component = UNitrogenPlayerComponent::FindFor(Driver);
    if (!Component)
    {
        return;
    }
    if (CurrentNitrogenTraversePointMode == ENitrogenTraversePointMode::DropOff)
    {
        ANitrogenFare* const Fare = Component->GetCurrentFare();
        if (Fare && Fare->DropOffPoint == this)
        {
            Fare->DropOffPointOverlapped(this, Driver);
        }
        return;
    }
    AFortAthenaMutator_Nitrogen* const Mutator = static_cast<TWeakObjectPtr<AFortAthenaMutator_Nitrogen>&>(Component->CachedMutator).Get();
    if (ANitrogenFare* const Fare = Mutator ? Mutator->FindWaitingFareAt(this) : nullptr)
    {
        Fare->PickUpPointOverlapped(this, Driver);
    }
#endif
}

void ANitrogenTraversePoint::SetTraversePointActive(bool bActive)
{
#if WITH_SERVER_CODE
    // The levels' points start with RemoteRole None. Hidden's server half hides the actor and turns its collision off,
    // Active's (13.40 0x1232C90) turns the collision on and wakes the actor for replication.
    if (bActive)
    {
        SetReplicates(true);
        SetActorHiddenInGame(false);
    }
    CurrentState = bActive ? EAthenaTraversePointState::Active : EAthenaTraversePointState::Hidden;
    ProcessEvent(bActive ? FindStaticFunction_OnNewState_Active_Server() : FindStaticFunction_OnNewState_Hidden_Server(), nullptr);
    ForceNetUpdate();
#endif
}

ptrdiff_t ANitrogenTraversePoint::GetOnPlayerEndOverlapOffset()
{
    static const ptrdiff_t Offset = []() -> ptrdiff_t
    {
        UFunction* const Function = IsAvailable() ? FindStaticFunction_OnEndOverlap() : nullptr;
        UObject* const Default = Function ? StaticClass()->GetDefaultObject(false) : nullptr;
        if (!Default)
        {
            return -1;
        }
        const std::vector<std::pair<uintptr_t, uintptr_t>> Calls = Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(Function->GetNativeFunc()));
        const ptrdiff_t Found = Calls.empty() ? -1 : Finder::LastBroadcastDelegateOffset(Calls.back().second);
        const bool bValid = Found > Member_CurrentNitrogenTraversePointMode.GetOffsetChecked() && Found < StaticClass()->GetPropertiesSize()
            && FMulticastDelegateBase::IsDefaultConstructedAt(reinterpret_cast<const uint8_t*>(Default) + Found);
        UE_LOG(LogNitrogenTraversePoint, Log, TEXT("Finder: ANitrogenTraversePoint::OnEndOverlap's delegate %s (+0x%llX)"), bValid ? TEXT("found") : TEXT("not found, the stops take no time"), Found);
        return bValid ? Found : -1;
    }();
    return Offset;
}

ANitrogenTraversePoint::FOnPlayerEndOverlap* ANitrogenTraversePoint::GetOnPlayerEndOverlapDelegate()
{
    const ptrdiff_t Offset = GetOnPlayerEndOverlapOffset();
    return Offset > 0 ? reinterpret_cast<FOnPlayerEndOverlap*>(reinterpret_cast<uint8_t*>(this) + Offset) : nullptr;
}

void ANitrogenTraversePoint::OnStartOverlapHK(ANitrogenTraversePoint* This, AActor* OverlappedActor, AActor* OtherActor)
{
    This->OnStartOverlap(OverlappedActor, OtherActor);
}

bool ANitrogenTraversePoint::HookVTable()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked)
    {
        return true;
    }
    UObject* const Default = IsAvailable() ? StaticClass()->GetDefaultObject(false) : nullptr;
    UFunction* const Function = Default ? FindStaticFunction_OnStartOverlap() : nullptr;
    const std::vector<int32_t> Calls = Function && Function->GetNativeFunc() ? Finder::DecodedVirtualCallDisplacements(reinterpret_cast<uintptr_t>(Function->GetNativeFunc())) : std::vector<int32_t>();
    const int32_t Index = Calls.size() == 1 && Calls.front() % 8 == 0 ? Calls.front() / 8 : -1;
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    if (Index < 0 || !Finder::IsStubFunction(Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[Index]))))
    {
        UE_LOG(LogNitrogenTraversePoint, Warning, TEXT("Finder: ANitrogenTraversePoint::OnStartOverlap's slot not found or not stripped (slot 0x%X), no fares"), Index);
        return false;
    }
    Hooks::SwapVTable(L"ANitrogenTraversePoint::OnStartOverlap", VTable, Index, reinterpret_cast<void*>(&OnStartOverlapHK));
    bHooked = true;
    UE_LOG(LogNitrogenTraversePoint, Log, TEXT("Finder: ANitrogenTraversePoint::OnStartOverlap is stripped, restored (slot 0x%X)"), Index);
    return true;
#else
    return false;
#endif
}
