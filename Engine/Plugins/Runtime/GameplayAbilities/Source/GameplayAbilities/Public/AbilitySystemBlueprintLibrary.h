#pragma once

#include "AttributeSet.h"
#include "GameplayTagContainer.h"
#include "Templates/Function.h"
#include "UObject/Object.h"

class AActor;
class UAbilitySystemComponent;
struct FGameplayEffectContextHandle;
struct FGameplayEventData;
struct FHitResult;

class UAbilitySystemBlueprintLibrary : public UObject
{
    DefineUnrealClass(UAbilitySystemBlueprintLibrary, GameplayAbilities)
    DefineUFunction(GetAbilitySystemComponent)
    DefineUFunction(EvaluateAttributeValueWithTags)
    DefineUFunction(EvaluateAttributeValueWithTagsAndBase)
    DefineUFunction(EffectContextGetHitResult)
    DefineUFunction(SendGameplayEventToActor)

public:
    // FillPayload gets the empty payload of the call (Epic's takes it by value; Core doesn't know its size).
    static void SendGameplayEventToActor(AActor* Actor, const FGameplayTag& EventTag, TFunctionRef<void(FGameplayEventData&)> FillPayload);
    // Runs Function on the context's hit (an empty one when it has none), which lives only as long as the call.
    static void EffectContextGetHitResult(const FGameplayEffectContextHandle& EffectContext, TFunctionRef<void(const FHitResult&)> Function);
    static bool HasEffectContextGetHitResult() { return StaticClass() && FindStaticFunction_EffectContextGetHitResult(); }
    static UAbilitySystemComponent* GetAbilitySystemComponent(AActor* Actor);
    static float EvaluateAttributeValueWithTags(UAbilitySystemComponent* AbilitySystem, const FGameplayAttribute& Attribute, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& TargetTags, bool& bSuccess);
    static float EvaluateAttributeValueWithTagsAndBase(UAbilitySystemComponent* AbilitySystem, const FGameplayAttribute& Attribute, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& TargetTags, float BaseValue, bool& bSuccess);
};
