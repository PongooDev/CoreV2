#pragma once

#include "AttributeSet.h"
#include "Delegates/Delegate.h"
#include "Engine/CurveTable.h"
#include "Engine/NetSerialization.h"
#include "GameplayTagContainer.h"
#include "Misc/Optional.h"
#include "StructArray.h"
#include "Templates/Function.h"
#include "UObject/Object.h"

class EGameplayModOp
{
    DefineUnrealEnum(EGameplayModOp, GameplayAbilities)
    DefineUEnumValue(Additive)
    DefineUEnumValue(Multiplicitive)
};

class EGameplayEffectMagnitudeCalculation
{
    DefineUnrealEnum(EGameplayEffectMagnitudeCalculation, GameplayAbilities)
    DefineUEnumValue(ScalableFloat)
    DefineUEnumValue(AttributeBased)
};

class EGameplayEffectAttributeCaptureSource
{
    DefineUnrealEnum(EGameplayEffectAttributeCaptureSource, GameplayAbilities)
    DefineUEnumValue(Target)
};

class EAttributeBasedFloatCalculationType
{
    DefineUnrealEnum(EAttributeBasedFloatCalculationType, GameplayAbilities)
    DefineUEnumValue(AttributeMagnitude)
};

// A float, scaled by the curve's row at the effect's level when it has one.
struct FScalableFloat
{
    DefineUnrealStruct(FScalableFloat, GameplayAbilities)
    DefineUProperty(float, Value)
    DefineUStructProperty(FCurveTableRowHandle, Curve)

    // Value, scaled by its curve table row at Level when it has one (Value alone when the row is missing).
    float GetValueAtLevel(float Level) const;
};

// Which attribute an effect reads, and off whom (the effect's source or its target).
struct FGameplayEffectAttributeCaptureDefinition
{
    DefineUnrealStruct(FGameplayEffectAttributeCaptureDefinition, GameplayAbilities)
    DefineUStructProperty(FGameplayAttribute, AttributeToCapture)
    DefineUProperty(EGameplayEffectAttributeCaptureSource, AttributeSource)
};

// A magnitude made from an attribute: Coefficient x (attribute + PreMultiplyAdditiveValue) + PostMultiplyAdditiveValue,
// the attribute first run through AttributeCurve when it has one.
struct FAttributeBasedFloat
{
    DefineUnrealStruct(FAttributeBasedFloat, GameplayAbilities)
    DefineUStructProperty(FScalableFloat, Coefficient)
    DefineUStructProperty(FScalableFloat, PreMultiplyAdditiveValue)
    DefineUStructProperty(FScalableFloat, PostMultiplyAdditiveValue)
    DefineUStructProperty(FGameplayEffectAttributeCaptureDefinition, BackingAttribute)
    DefineUStructProperty(FCurveTableRowHandle, AttributeCurve)
    DefineUProperty(EAttributeBasedFloatCalculationType, AttributeCalculationType)
    static bool IsAvailable()
    {
        return Member_Coefficient.IsAvailable() && Member_PreMultiplyAdditiveValue.IsAvailable() && Member_PostMultiplyAdditiveValue.IsAvailable()
            && Member_BackingAttribute.IsAvailable() && Member_AttributeCurve.IsAvailable() && Member_AttributeCalculationType.IsAvailable();
    }

    // Epic's CalculateMagnitude(const FGameplayEffectSpec&) with the spec's level and the captured backing attribute's
    // value given instead (Core has no spec to capture from). Only AttributeMagnitude reads are worked out: unset otherwise.
    TOptional<float> CalculateMagnitude(float Level, float BackingAttributeValue) const;
};

struct FGameplayEffectModifierMagnitude
{
    DefineUnrealStruct(FGameplayEffectModifierMagnitude, GameplayAbilities)
    DefineUProperty(EGameplayEffectMagnitudeCalculation, MagnitudeCalculationType)
    DefineUStructProperty(FScalableFloat, ScalableFloatMagnitude)
    DefineUStructProperty(FAttributeBasedFloat, AttributeBasedMagnitude)
    static bool HasAttributeBasedMagnitude() { return Member_AttributeBasedMagnitude.IsAvailable() && FAttributeBasedFloat::IsAvailable(); }

    // Epic's AttemptCalculateMagnitude(const FGameplayEffectSpec&, float&, ...) for a scalable float or an attribute
    // based magnitude, at Level; BackingAttributeValue gives the value of the attribute an attribute based one reads
    // (unset when Core can't read it). Unset for the other kinds (custom calculation classes, set by caller).
    TOptional<float> AttemptCalculateMagnitude(float Level, TFunctionRef<TOptional<float>(const FGameplayEffectAttributeCaptureDefinition&)> BackingAttributeValue) const;
};

// The tags a modifier needs on the source (or target) for it to count: a weapon perk's "weapon.ranged" or "weapon.melee".
struct FGameplayTagRequirements
{
    DefineUnrealStruct(FGameplayTagRequirements, GameplayAbilities)
    DefineUProperty(FGameplayTagContainer, RequireTags)
};

struct FGameplayModifierInfo
{
    DefineUnrealStruct(FGameplayModifierInfo, GameplayAbilities)
    DefineUStructProperty(FGameplayAttribute, Attribute)
    DefineUProperty(EGameplayModOp, ModifierOp)
    DefineUStructProperty(FGameplayEffectModifierMagnitude, ModifierMagnitude)
    DefineUStructProperty(FGameplayTagRequirements, SourceTags)

    // The fixed amount this modifier adds to Attribute: an additive, curveless scalable float, else 0.
    float GetAdditiveConstant(const UProperty* InAttribute) const;
};

// A modifier an execution calculation is given for one of the attributes it captures (the storm's OutgoingBaseDamage).
struct FGameplayEffectExecutionScopedModifierInfo
{
    DefineUnrealStruct(FGameplayEffectExecutionScopedModifierInfo, GameplayAbilities)
    DefineUStructProperty(FGameplayEffectAttributeCaptureDefinition, CapturedAttribute)
    DefineUStructProperty(FGameplayEffectModifierMagnitude, ModifierMagnitude)
};

// One of an effect's execution calculations (FortDamageFormulaExecutionCalculation) with the modifiers it's given.
struct FGameplayEffectExecutionDefinition
{
    DefineUnrealStruct(FGameplayEffectExecutionDefinition, GameplayAbilities)
    DefineUStructArrayProperty(FGameplayEffectExecutionScopedModifierInfo, CalculationModifiers)
};

class UGameplayEffect : public UObject
{
    DefineUnrealClass(UGameplayEffect, GameplayAbilities)

public:
    DefineUStructArrayProperty(FGameplayModifierInfo, Modifiers)
    // The seconds between a periodic effect's executions (0: not periodic).
    DefineUStructProperty(FScalableFloat, Period)
    DefineUStructArrayProperty(FGameplayEffectExecutionDefinition, Executions)
    static bool HasExecutions()
    {
        return Member_Period.IsAvailable() && Member_Executions.IsAvailable() && FGameplayEffectExecutionDefinition::StaticStruct()
            && FGameplayEffectExecutionScopedModifierInfo::StaticStruct();
    }
};

struct FGameplayEffectModCallbackData;

// Epic's FActiveGameplayEffectHandle: an active effect's handle. 8 bytes, so it goes by value in a register.
struct FActiveGameplayEffectHandle
{
    int32_t Handle = -1;
    bool bPassedFiltersAndWasExecuted = false;

    bool IsValid() const { return Handle != -1; }
};

static_assert(sizeof(FActiveGameplayEffectHandle) == 8);

// Epic's FGameplayEffectModifiedAttribute: an attribute an executed effect changed, and by how much in all.
struct FGameplayEffectModifiedAttribute
{
    DefineUnrealStruct(FGameplayEffectModifiedAttribute, GameplayAbilities)
    DefineUStructProperty(FGameplayAttribute, Attribute)
    DefineUProperty(float, TotalMagnitude)
};

// Epic's FGameplayEffectSpec: an effect to apply or applied, its definition (Def, the effect class's default object) with
// the level, context and magnitudes it was made with.
struct FGameplayEffectSpec
{
    DefineUnrealStruct(FGameplayEffectSpec, GameplayAbilities)
    DefineUProperty(UGameplayEffect*, Def)
    DefineUStructArrayProperty(FGameplayEffectModifiedAttribute, ModifiedAttributes)
    // Tags the effect grants beside its definition's, replicated with the spec.
    DefineUProperty(FGameplayTagContainer, DynamicGrantedTags)
    static bool HasDynamicGrantedTags() { return Member_Def.IsAvailable() && Member_DynamicGrantedTags.IsAvailable(); }
    static bool HasModifiedAttributes()
    {
        return Member_ModifiedAttributes.IsAvailable() && FGameplayEffectModifiedAttribute::StaticStruct();
    }
};

// DECLARE_MULTICAST_DELEGATE_TwoParams(FOnGameplayAttributeChange, float, const FGameplayEffectModCallbackData*): an
// attribute's current value was worked out again (FActiveGameplayEffectsContainer::InternalUpdateNumericalAttribute, after
// SetNumericAttribute_Internal), with the new value. The one UE 4.16 has; 4.17 adds FOnGameplayAttributeValueChange
// beside it, and every build up to 5.40 broadcasts both.
using FOnGameplayAttributeChange = TMulticastDelegate<float, const FGameplayEffectModCallbackData*>;

// Epic's FActiveGameplayEffect: an effect that is on, an item of the container's fast array.
struct FActiveGameplayEffect : public FFastArraySerializerItem
{
    DefineUnrealStruct(FActiveGameplayEffect, GameplayAbilities)
    DefineUStructProperty(FGameplayEffectSpec, Spec)
    static bool HasSpec() { return Member_Spec.IsAvailable() && FGameplayEffectSpec::HasDynamicGrantedTags(); }
};

// Epic's FActiveGameplayEffectsContainer (UAbilitySystemComponent::ActiveGameplayEffects): the active effects, the
// attributes' aggregators and the delegates their changes broadcast.
struct FActiveGameplayEffectsContainer : public FFastArraySerializer
{
    DefineUnrealStruct(FActiveGameplayEffectsContainer, GameplayAbilities)
    DefineUStructArrayProperty(FActiveGameplayEffect, GameplayEffects_Internal)
    static bool HasGameplayEffects() { return Member_GameplayEffects_Internal.IsAvailable() && FActiveGameplayEffect::HasSpec(); }

public:
    // AttributeChangeDelegates.FindOrAdd(Attribute), through the build's own (UAbilitySystemComponent::ResolveNatives):
    // the delegate InternalUpdateNumericalAttribute broadcasts each time the attribute's current value is worked out
    // again. Null where it wasn't found.
    FOnGameplayAttributeChange* RegisterGameplayAttributeEvent(FGameplayAttribute Attribute);
};
