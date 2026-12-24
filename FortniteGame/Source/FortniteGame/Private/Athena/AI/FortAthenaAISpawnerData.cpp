#include "pch.h"
#include "Athena/AI/FortAthenaAISpawnerData.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"

UObject* UFortAthenaAISpawnerDataComponentList::OverrideComponentClass(UClass* NewComponentSubClass)
{
    UFunction* const Function = StaticClass() && NewComponentSubClass ? FindStaticFunction_OverrideComponentClass() : nullptr;
    Reflection::FParams Params(Function);
    return Function && Params.Set(L"NewComponentSubClass", NewComponentSubClass) && Params.Call(this) ? Params.Take<UObject*>(L"ReturnValue") : nullptr;
}

UObject* UFortAthenaAISpawnerData::CreateComponentListFromClass(UClass* AISpawnerDataClass, UObject* OuterObject)
{
    UFunction* const Function = StaticClass() && AISpawnerDataClass && OuterObject ? FindStaticFunction_CreateComponentListFromClass() : nullptr;
    Reflection::FParams Params(Function);
    return Function && Params.Set(L"AISpawnerDataClass", AISpawnerDataClass) && Params.Set(L"OuterObject", OuterObject)
        && Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<UObject*>(L"ReturnValue") : nullptr;
}
