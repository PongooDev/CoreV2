#include "pch.h"
#include "GameplayEffect.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

// The row's curve at InXY (FCurveTableRowHandle::Eval, through DataTableFunctionLibrary::EvaluateCurveTableRow): unset when
// the handle has no table or the table no such row: the engine's body sets RowNotFound for both (5.41 0x2494BD0, 6.00 0x24F42C0,
// 7.40 0x28234A0), an empty table included, and RowFound only with a curve's value.
static TOptional<float> EvaluateCurveTableRow(const FCurveTableRowHandle& RowHandle, float InXY)
{
    UCurveTable* CurveTable = RowHandle.CurveTable;
    if (!CurveTable)
    {
        return {};
    }
    UFunction* Evaluate = FindObject<UFunction>(nullptr, L"/Script/Engine.DataTableFunctionLibrary:EvaluateCurveTableRow");
    UClass* Library = FindObject<UClass>(nullptr, L"/Script/Engine.DataTableFunctionLibrary");
    UObject* LibraryDefault = Library ? Library->GetDefaultObject() : nullptr;
    if (!Evaluate || !LibraryDefault)
    {
        return {};
    }
    Reflection::FParams Params(Evaluate, true);
    // EEvaluateCurveTableResult::RowFound is 0.
    if (!Params.Set(L"CurveTable", reinterpret_cast<UObject*>(CurveTable)) || !Params.Set(L"RowName", static_cast<FName>(RowHandle.RowName)) || !Params.Set(L"InXY", InXY)
        || !Params.Call(LibraryDefault))
    {
        return {};
    }
    const uint8_t* const OutResult = Params.Get<uint8_t>(L"OutResult");
    const float* const OutXY = Params.Get<float>(L"OutXY");
    return OutResult && OutXY && *OutResult == 0 ? TOptional<float>(*OutXY) : TOptional<float>();
}

float FScalableFloat::GetValueAtLevel(float Level) const
{
    const float BaseValue = Value;
    const TOptional<float> CurveValue = EvaluateCurveTableRow(Curve, Level);
    return CurveValue.IsSet() ? BaseValue * CurveValue.GetValue() : BaseValue;
}

TOptional<float> FAttributeBasedFloat::CalculateMagnitude(float Level, float BackingAttributeValue) const
{
    if (AttributeCalculationType != EAttributeBasedFloatCalculationType::GetAttributeMagnitude())
    {
        return {};
    }
    float AttributeValue = BackingAttributeValue;
    const FCurveTableRowHandle& Curve = AttributeCurve;
    if (static_cast<UCurveTable*>(Curve.CurveTable))
    {
        const TOptional<float> CurveValue = EvaluateCurveTableRow(Curve, AttributeValue);
        if (!CurveValue.IsSet())
        {
            return {};
        }
        AttributeValue = CurveValue.GetValue();
    }
    const FScalableFloat& Scale = Coefficient;
    const FScalableFloat& PreAdd = PreMultiplyAdditiveValue;
    const FScalableFloat& PostAdd = PostMultiplyAdditiveValue;
    return Scale.GetValueAtLevel(Level) * (AttributeValue + PreAdd.GetValueAtLevel(Level)) + PostAdd.GetValueAtLevel(Level);
}

TOptional<float> FGameplayEffectModifierMagnitude::AttemptCalculateMagnitude(float Level,
    TFunctionRef<TOptional<float>(const FGameplayEffectAttributeCaptureDefinition&)> BackingAttributeValue) const
{
    if (MagnitudeCalculationType == EGameplayEffectMagnitudeCalculation::GetScalableFloat())
    {
        return static_cast<const FScalableFloat&>(ScalableFloatMagnitude).GetValueAtLevel(Level);
    }
    if (MagnitudeCalculationType == EGameplayEffectMagnitudeCalculation::GetAttributeBased() && HasAttributeBasedMagnitude())
    {
        const FAttributeBasedFloat& AttributeBased = AttributeBasedMagnitude;
        const TOptional<float> Backing = BackingAttributeValue(AttributeBased.BackingAttribute);
        return Backing.IsSet() ? AttributeBased.CalculateMagnitude(Level, Backing.GetValue()) : TOptional<float>();
    }
    return {};
}

FOnGameplayAttributeChange* FActiveGameplayEffectsContainer::RegisterGameplayAttributeEvent(FGameplayAttribute Attribute)
{
    if (!Natives::FActiveGameplayEffectsContainer_RegisterGameplayAttributeEvent)
    {
        return nullptr;
    }
    // The attribute goes by value: a copy of the caller's, which the callee destroys (frees its name). The copy keeps the
    // name empty, so nothing of Core's is freed by the engine: the map matches and hashes an attribute by its property
    // alone (FGameplayAttribute's operator== and GetTypeHash, PointerHash(Attribute)).
    // 12.10's TFieldPath is matched and hashed through its resolved owner and path, so there the copy is a full one
    // (its name and path the engine's to free).
    alignas(8) uint8_t Argument[sizeof(FGameplayAttribute)] = {};
    if (ObjectLayout::Current.bFieldProperties)
    {
        new (Argument) FGameplayAttribute(Attribute);
    }
    else
    {
        memcpy(Argument, &Attribute, 0x20);
        memset(Argument, 0, sizeof(FString));
    }
    return static_cast<FOnGameplayAttributeChange*>(Natives::FActiveGameplayEffectsContainer_RegisterGameplayAttributeEvent(
        reinterpret_cast<uint8_t*>(this) - Natives::FActiveGameplayEffectsContainer_RegisterGameplayAttributeEventOwner, Argument));
}

float FGameplayModifierInfo::GetAdditiveConstant(const UProperty* InAttribute) const
{
    const FGameplayAttribute& ModifiedAttribute = Attribute;
    const FGameplayEffectModifierMagnitude& Magnitude = ModifierMagnitude;
    const FScalableFloat& ScalableFloat = Magnitude.ScalableFloatMagnitude;
    const FCurveTableRowHandle& Curve = ScalableFloat.Curve;
    if (!InAttribute || ModifiedAttribute.GetUProperty() != InAttribute || ModifierOp != EGameplayModOp::GetAdditive()
        || Magnitude.MagnitudeCalculationType != EGameplayEffectMagnitudeCalculation::GetScalableFloat() || Curve.CurveTable)
    {
        return 0.0f;
    }
    return ScalableFloat.Value;
}
