#include "pch.h"
#include "GameplayEffect.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

float FScalableFloat::GetValueAtLevel(float Level) const
{
    const float BaseValue = Value;
    const FCurveTableRowHandle& RowHandle = Curve;
    UCurveTable* CurveTable = RowHandle.CurveTable;
    if (!CurveTable)
    {
        return BaseValue;
    }
    UFunction* Evaluate = FindObject<UFunction>(nullptr, L"/Script/Engine.DataTableFunctionLibrary:EvaluateCurveTableRow");
    UClass* Library = FindObject<UClass>(nullptr, L"/Script/Engine.DataTableFunctionLibrary");
    UObject* LibraryDefault = Library ? Library->GetDefaultObject() : nullptr;
    if (!Evaluate || !LibraryDefault)
    {
        return BaseValue;
    }
    Reflection::FParams Params(Evaluate, true);
    // EEvaluateCurveTableResult::RowFound is 0.
    if (!Params.Set(L"CurveTable", reinterpret_cast<UObject*>(CurveTable)) || !Params.Set(L"RowName", static_cast<FName>(RowHandle.RowName)) || !Params.Set(L"InXY", Level)
        || !Params.Call(LibraryDefault) || Params.Take<uint8_t>(L"OutResult") != 0)
    {
        return BaseValue;
    }
    return BaseValue * Params.Take<float>(L"OutXY");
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
    return static_cast<FOnGameplayAttributeChange*>(Natives::FActiveGameplayEffectsContainer_RegisterGameplayAttributeEvent(this, Argument));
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
