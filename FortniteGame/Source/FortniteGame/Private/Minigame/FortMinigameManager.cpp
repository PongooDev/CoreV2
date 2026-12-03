#include "pch.h"
#include "Minigame/FortMinigameManager.h"
#include "GameplayTagContainer.h"
#include "ReflectionParams.h"

void UFortMinigameManager::SendStatEventWithTags(uint8_t Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags,
    const FGameplayTagContainer& ContextTags, int32_t Count)
{
    UFunction* const Function = FindStaticFunction_SendStatEventWithTags();
    if (!Function)
    {
        return;
    }
    Reflection::FParams Params(Function, true);
    if (Params.Set(L"Type", Type) && Params.Set(L"TargetObject", TargetObject) && Params.Set(L"TargetTags", TargetTags) && Params.Set(L"SourceTags", SourceTags)
        && Params.Set(L"ContextTags", ContextTags) && Params.Set(L"Count", Count))
    {
        Params.Call(this);
    }
}

void UFortMinigameManager::GetSourceAndContextTags(FGameplayTagContainer& OutSourceTags, FGameplayTagContainer& OutContextTags) const
{
    UFunction* const Function = FindStaticFunction_GetSourceAndContextTags();
    if (!Function)
    {
        return;
    }
    Reflection::FParams Params(Function, true);
    if (Params.Call(const_cast<UFortMinigameManager*>(this)))
    {
        OutSourceTags = Params.Take<FGameplayTagContainer>(L"OutSourceTags");
        OutContextTags = Params.Take<FGameplayTagContainer>(L"OutContextTags");
    }
}
