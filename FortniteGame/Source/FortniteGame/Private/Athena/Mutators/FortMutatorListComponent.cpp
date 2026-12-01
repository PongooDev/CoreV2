#include "pch.h"
#include "Athena/Mutators/FortMutatorListComponent.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"

UObject* UFortMutatorListComponent::GetMutatorByClass(UClass* MutatorClass) const
{
    if (!FindStaticFunction_GetMutatorByClass())
    {
        // 8.00 (CL-5203069) has no GetMutatorByClass on the list; 8.20 adds it as a lookup in Mutators.
        if (!MutatorClass || !HasMutators())
        {
            return nullptr;
        }
        for (UObject* const Mutator : Mutators)
        {
            if (Mutator && Mutator->IsA(MutatorClass))
            {
                return Mutator;
            }
        }
        return nullptr;
    }
    Reflection::FParams Params(FindStaticFunction_GetMutatorByClass());
    if (!Params.Set(L"MutatorClass", MutatorClass) || !Params.Call(const_cast<UFortMutatorListComponent*>(this)))
    {
        return nullptr;
    }
    return Params.Take<UObject*>(L"ReturnValue");
}

void UFortMutatorListComponent::SetPropertyOverrides(const TMap<FString, FString>& Properties)
{
    // TMap can't be copied: the parameter's own map, made by the initialized buffer, takes the pairs.
    Reflection::FParams Params(FindStaticFunction_SetPropertyOverrides(), true);
    TMap<FString, FString>* const Parameter = Params.Get<TMap<FString, FString>>(L"Properties");
    if (!Parameter)
    {
        return;
    }
    for (const TPair<FString, FString>& Property : Properties)
    {
        Parameter->Add(Property.Key, Property.Value);
    }
    Params.Call(this);
}
