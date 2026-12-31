#include "pch.h"
#include "Vehicles/FortVehicleManager.h"
#include "Athena/FortAthenaVehicle.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortVehicleManager, Log, All);

// AFortVehicleManager's own list in 21.40 (+0x388, the oldest first), which no build reflects.
static TArray<TWeakObjectPtr<AFortAthenaVehicle>> VehiclesInSkyTubes;

static IConsoleVariable* FindManagerVariable(const wchar_t* Name)
{
    return Natives::IConsoleManager_Singleton ? IConsoleManager::Get().FindConsoleVariable(Name) : nullptr;
}

static UFunction* FindSkyTubeFunction(const AFortAthenaVehicle* Vehicle, const wchar_t* Name)
{
    const FName FunctionName(Name, FNAME_Find);
    return FunctionName.IsNone() ? nullptr : const_cast<AFortAthenaVehicle*>(Vehicle)->FindFunction(FunctionName);
}

static bool AskVehicle(const AFortAthenaVehicle* Vehicle, const wchar_t* Name)
{
    UFunction* const Function = FindSkyTubeFunction(Vehicle, Name);
    Reflection::FParams Params(Function, true);
    return Function && Params.Call(const_cast<AFortAthenaVehicle*>(Vehicle)) && Params.Take<bool>(L"ReturnValue");
}

// 9.41 (CL-7463579) on register Athena.MaxVehiclesInSkyTubes (3) and Athena.SkyTubeEmptyVehicleEjectPeriod (1 s), and nothing
// reads them before 21.40, whose EjectExcessEmptyVehiclesInSkyTubes (0x14A09B4E0) is whole: every period it drops the vehicles
// that are gone, out of the slipstream, no longer held by it or have riders, and lets go of the oldest past the limit. So
// each hoverboard or Baller its rider left in a slipstream went round it for the rest of the match. 21.40's comes from the
// manager's tick; Core looks one period after a rider got out in a slipstream, the only way a new one gets on the list.
void AFortVehicleManager::OnVehicleLeftByRider(AFortAthenaVehicle* Vehicle)
{
#if WITH_SERVER_CODE
    static IConsoleVariable* const MaxVehicles = FindManagerVariable(L"Athena.MaxVehiclesInSkyTubes");
    static IConsoleVariable* const EjectPeriod = FindManagerVariable(L"Athena.SkyTubeEmptyVehicleEjectPeriod");
    UWorld* const World = MaxVehicles && Vehicle && Vehicle->Role == ROLE_Authority ? Vehicle->GetWorld() : nullptr;
    if (!World || !FindSkyTubeFunction(Vehicle, L"DemagnetizeFromSkyTube") || !AskVehicle(Vehicle, L"IsInSkyTube"))
    {
        return;
    }
    const TWeakObjectPtr<AFortAthenaVehicle> Left(Vehicle);
    VehiclesInSkyTubes.RemoveSingle(Left);
    VehiclesInSkyTubes.Add(Left);
    FTimerHandle Handle;
    World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([]() { EjectExcessEmptyVehiclesInSkyTubes(); }),
        FMath::Max(EjectPeriod ? EjectPeriod->GetFloat() : 1.0f, 0.1f), false);
#endif
}

void AFortVehicleManager::EjectExcessEmptyVehiclesInSkyTubes()
{
#if WITH_SERVER_CODE
    IConsoleVariable* const MaxVehicles = FindManagerVariable(L"Athena.MaxVehiclesInSkyTubes");
    if (!MaxVehicles)
    {
        return;
    }
    for (int32_t Index = VehiclesInSkyTubes.Num() - 1; Index >= 0; --Index)
    {
        const AFortAthenaVehicle* const Vehicle = VehiclesInSkyTubes[Index].Get();
        if (!Vehicle || !AskVehicle(Vehicle, L"IsInSkyTube") || !AskVehicle(Vehicle, L"IsMagnetizedForSkyTubes") || Vehicle->GetAllPassengers().Num() > 0)
        {
            VehiclesInSkyTubes.RemoveAt(Index);
        }
    }
    const int32_t Excess = VehiclesInSkyTubes.Num() - MaxVehicles->GetInt();
    for (int32_t Index = 0; Index < Excess; ++Index)
    {
        AFortAthenaVehicle* const Vehicle = VehiclesInSkyTubes[Index].Get();
        Vehicle->ProcessEvent(FindSkyTubeFunction(Vehicle, L"DemagnetizeFromSkyTube"), nullptr);
        UE_LOG(LogFortVehicleManager, Log, TEXT("Slipstream: %s is let go, %d empty vehicles are in slipstreams and %d may be"), *Vehicle->GetName(), VehiclesInSkyTubes.Num(), MaxVehicles->GetInt());
    }
#endif
}
