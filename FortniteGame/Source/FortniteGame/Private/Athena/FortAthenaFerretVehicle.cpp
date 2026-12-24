#include "pch.h"
#include "Athena/FortAthenaFerretVehicle.h"
#include "Finder.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "ReflectionParams.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortVehicle, Log, All);

static Finder::FFerretSmashedThroughCalls SmashedThroughCalls;

bool AFortAthenaFerretVehicle::IsBoosting() const
{
    Reflection::FParams Params(StaticFunction_IsBoosting());
    const bool* const Result = Params.Call(const_cast<AFortAthenaFerretVehicle*>(this)) ? Params.Get<bool>(L"ReturnValue") : nullptr;
    return Result && *Result;
}

// The compiler left bIsFallingImpact out of the call to the empty function (13.00 0x1CE0BAA writes no fifth argument). It is true on
// 21.40 (0x148E187A0).
bool AFortAthenaFerretVehicle::AddImpactCall(AFortAthenaVehicle* This, float ImpactMagnitude, const FVector& ImpactNormal, float TransverseSpeed)
{
    return This->AddImpact(ImpactMagnitude, ImpactNormal, TransverseSpeed, true);
}

// 21.40 0x148E187A0: this, then the event, which 12.00's (0x176C5C0) still runs.
void AFortAthenaFerretVehicle::HandleSmashedThroughBuildingPiece(const FVector& ImpactPoint, const FVector& ImpactNormal, bool bDoBoostDamage, const ABuildingActor* BuildingHitActor)
{
#if WITH_SERVER_CODE
    if (const UFortFerretVehicleConfigs* const Configs = FortFerretVehicleConfigs)
    {
        AddImpact(CachedSpeed * (bDoBoostDamage ? Configs->ImpactScaleWhenBoosting : 1.0f), ImpactNormal, 0.0f, true);
    }
#endif
}

void AFortAthenaFerretVehicle::HandleSmashedThroughBuildingPieceHK(AFortAthenaFerretVehicle* This, const FVector& ImpactPoint, const FVector& ImpactNormal, bool bDoBoostDamage, const ABuildingActor* BuildingHitActor)
{
    This->HandleSmashedThroughBuildingPiece(ImpactPoint, ImpactNormal, bDoBoostDamage, BuildingHitActor);
    HandleSmashedThroughBuildingPieceOG(This, ImpactPoint, ImpactNormal, bDoBoostDamage, BuildingHitActor);
}

// 7.40 and 9.41, whose compiler dropped the empty AddImpact from the hit handler: the call beside it. 7.40's event takes no
// building: the argument is only passed on.
void AFortAthenaFerretVehicle::SmashedThroughBuildingPieceCall(AFortAthenaFerretVehicle* This, const FVector& ImpactPoint, const FVector& ImpactNormal, const ABuildingActor* BuildingHitActor)
{
    using FSmashedThroughBuildingPiece = void (*)(AFortAthenaFerretVehicle*, const FVector&, const FVector&, const ABuildingActor*);
    reinterpret_cast<FSmashedThroughBuildingPiece>(SmashedThroughCalls.SmashedThroughBuildingPieceFunction)(This, ImpactPoint, ImpactNormal, BuildingHitActor);
    This->HandleSmashedThroughBuildingPiece(ImpactPoint, ImpactNormal, This->IsBoosting(), BuildingHitActor);
}

// The plane flies through building pieces: its hit handler (8.51 0xF47250) destroys each piece on the server, runs the Blueprint
// event SmashedThroughBuildingPiece, and gives the impact to AFortAthenaVehicle::AddImpact, which is empty, so the plane took no
// damage from it. From 12.00 on both are in HandleSmashedThroughBuildingPiece, AddImpact's only caller on 21.40.
void AFortAthenaFerretVehicle::HookCallSites()
{
#if WITH_SERVER_CODE
    // 7.00+
    if (!StaticClass())
    {
        return;
    }
    if (!HasAddImpact() || !UFortFerretVehicleConfigs::HasImpactScaleWhenBoosting() || !Member_FortFerretVehicleConfigs.IsAvailable() || !FindStaticFunction_IsBoosting())
    {
        UE_LOG(LogFortVehicle, Warning, TEXT("The Stormwing takes no damage from buildings: this build lacks a class, member or function it needs"));
        return;
    }
    if (!Finder::ResolveFerretSmashedThroughLive(SmashedThroughCalls))
    {
        return;
    }
    if (SmashedThroughCalls.AddImpact)
    {
        Hooks::RedirectCall(L"AFortAthenaFerretVehicle::HandleSmashedThroughBuildingPiece -> AFortAthenaVehicle::AddImpact", SmashedThroughCalls.AddImpact, reinterpret_cast<void*>(&AddImpactCall));
    }
    else if (SmashedThroughCalls.HandleSmashedThroughBuildingPieceIndex >= 0)
    {
        void** const VTable = *reinterpret_cast<void***>(StaticClass()->GetDefaultObject());
        Hooks::SwapVTable(L"AFortAthenaFerretVehicle::HandleSmashedThroughBuildingPiece", VTable, SmashedThroughCalls.HandleSmashedThroughBuildingPieceIndex,
            reinterpret_cast<void*>(&HandleSmashedThroughBuildingPieceHK), reinterpret_cast<void**>(&HandleSmashedThroughBuildingPieceOG));
    }
    else
    {
        Hooks::RedirectCall(L"AFortAthenaFerretVehicle::SmashedThroughBuildingPiece -> AFortAthenaVehicle::AddImpact", SmashedThroughCalls.SmashedThroughBuildingPiece,
            reinterpret_cast<void*>(&SmashedThroughBuildingPieceCall));
    }
#endif
}
