#include "pch.h"
#include "FortAffiliationFunctionLibrary.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"

bool UFortAffiliationFunctionLibrary::ChangeAttitudeBetweenActors(UObject* WorldContextObject, AActor* FactionOwner, AActor* TowardsActor, uint8_t Attitude)
{
    UFunction* const Function = StaticClass() && Attitude != Reflection::InvalidEnumValue ? FindStaticFunction_ChangeAttitudeBetweenActors() : nullptr;
    Reflection::FParams Params(Function, true);
    return Function && Params.Set(L"WorldContextObject", WorldContextObject) && Params.Set(L"FactionOwner", FactionOwner) && Params.Set(L"TowardsActor", TowardsActor)
        && Params.Set(L"Attitude", Attitude) && Params.Call(StaticClass()->GetDefaultObject());
}
