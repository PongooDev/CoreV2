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

bool UFortMutatorListComponent::RemovePropertyOverride(const FString& Property)
{
#if WITH_SERVER_CODE
    FString PropertyScope;
    FString PropertyName;
    if (!Property.Split(L":", &PropertyScope, &PropertyName))
    {
        PropertyScope = FString();
        PropertyName = Property;
    }
    return GetMember_PropertyOverrideArray().RemovePropertyOverride(PropertyName, PropertyScope);
#else
    return false;
#endif
}

// The rest of SetPropertyOverrides is AddOrUpdatePropertyOverrides, whose exec 16.00 gives both UFunctions (0x4DFCB38).
DEFINE_FUNCTION(UFortMutatorListComponent::execSetPropertyOverrides)
{
#if WITH_SERVER_CODE
    static_cast<UFortMutatorListComponent*>(Context)->GetMember_PropertyOverrideArray().RevertToDefaults();
#endif
    execSetPropertyOverridesOG(Context, TheStack, RESULT_PARAM);
}

bool UFortMutatorListComponent::HookSetPropertyOverridesNative()
{
    UFunction* const Function = FindStaticFunction_SetPropertyOverrides();
    if (!Function || !Function->GetNativeFunc() || execSetPropertyOverridesOG)
    {
        return false;
    }
    execSetPropertyOverridesOG = Function->GetNativeFunc();
    Function->SetNativeFunc(&execSetPropertyOverrides);
    return true;
}

DEFINE_FUNCTION(UFortMutatorListComponent::execRemovePropertyOverride)
{
    P_GET_PROPERTY(UStrProperty, Z_Param_Property);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<bool*>(RESULT_PARAM) = static_cast<UFortMutatorListComponent*>(Context)->RemovePropertyOverride(Z_Param_Property);
    P_NATIVE_END;
}

bool UFortMutatorListComponent::HookRemovePropertyOverrideNative()
{
    UFunction* const Function = FindStaticFunction_RemovePropertyOverride();
    if (!Function)
    {
        return false;
    }
    Function->SetNativeFunc(&execRemovePropertyOverride);
    return true;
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
