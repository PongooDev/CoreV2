#include "pch.h"
#include "Athena/LivingWorld/FortAthenaPatrolPathPointProvider.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

static UFunction* FindInterfaceFunction(const wchar_t* Name)
{
    static UClass* const InterfaceClass = FindObject<UClass>(nullptr, L"/Script/LagerRuntime.FortAthenaLivingWorldPointProviderInterface");
    return InterfaceClass ? InterfaceClass->FindFunctionByName(FName(Name, FNAME_Find)) : nullptr;
}

void FFortAthenaLivingWorldPointProviderFilterRules::Set(Reflection::FParams& Params, bool bOnlyInSafeZone)
{
    if (Params.Has(L"PointFilter"))
    {
        *static_cast<bool*>(Params.GetAddress(L"PointFilter")) = bOnlyInSafeZone;
    }
}

bool AFortAthenaPatrolPathPointProvider::IsEnabled(bool bOnlyInSafeZone)
{
    static UFunction* const Function = FindInterfaceFunction(L"IsEnabled");
    Reflection::FParams Params(Function, true);
    FFortAthenaLivingWorldPointProviderFilterRules::Set(Params, bOnlyInSafeZone);
    return Function && Params.Call(reinterpret_cast<UObject*>(this)) && Params.Take<bool>(L"ReturnValue");
}

void AFortAthenaPatrolPathPointProvider::OnEventRequested()
{
    static UFunction* const Function = FindInterfaceFunction(L"OnEventRequested");
    if (Function)
    {
        Reflection::FParams(Function, true).Call(reinterpret_cast<UObject*>(this));
    }
}

void AFortAthenaPatrolPathPointProvider::OnSpawnedActor(AActor* SpawnedActor)
{
    static UFunction* const Function = FindInterfaceFunction(L"OnSpawnedActor");
    Reflection::FParams Params(Function, true);
    if (Function && Params.Set(L"SpawnedActor", SpawnedActor))
    {
        Params.Call(reinterpret_cast<UObject*>(this));
    }
}

void AFortAthenaPatrolPathPointProvider::OnSpawnedActorFailed()
{
    static UFunction* const Function = FindInterfaceFunction(L"OnSpawnedActorFailed");
    if (Function)
    {
        Reflection::FParams(Function, true).Call(reinterpret_cast<UObject*>(this));
    }
}
