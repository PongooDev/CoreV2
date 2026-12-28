#include "pch.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "Abilities/GameplayAbilityTypes.h"
#include "AbilitySystemComponent.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

// FField::Owner (12.10): an FFieldVariant at +0x10, the owner at +0x10 and bIsUObject at +0x18.
static UObject* GetOwnerUObject(const UProperty* Property)
{
    const uint8_t* Field = reinterpret_cast<const uint8_t*>(Property);
    for (int32_t Depth = 0; Field && Depth < 8; ++Depth)
    {
        const uint8_t* Owner = *reinterpret_cast<const uint8_t* const*>(Field + 0x10);
        if (*reinterpret_cast<const bool*>(Field + 0x18))
        {
            return reinterpret_cast<UObject*>(const_cast<uint8_t*>(Owner));
        }
        Field = Owner;
    }
    return nullptr;
}

bool FGameplayAttribute::HasFieldPath()
{
    return ObjectLayout::Current.bFieldProperties;
}

FGameplayAttribute::FGameplayAttribute(UProperty* NewProperty)
    : Attribute(NewProperty)
{
    if (!Attribute)
    {
        return;
    }
    AttributeName = Attribute->GetName();
    if (HasFieldPath())
    {
        // FFieldPath::Generate: Path is the field's name, then each owner's up to the package ("WeaponRateOfFire",
        // "FortWeaponAttrSet", "/Script/FortniteGame"), and ResolvedOwner the struct. The engine's copy of a TFieldPath
        // keeps ResolvedField only while its serial matches (12.21's copy constructor, inlined in
        // execEvaluateAttributeValueWithTagsAndBase 0xFFFF80095DDEDEE0, compares it with a global); otherwise it resolves
        // Path again (TryToResolvePath 0xFFFF80096042BF20), which needs the owners' names: with the field's name alone
        // the copy came out empty and every attribute Core passed by value failed (#1074).
        UObject* Owner = GetOwnerUObject(Attribute);
        UStruct* const OwnerStruct = Owner && Owner->IsA(UStruct::StaticClass()) ? static_cast<UStruct*>(Owner) : nullptr;
        const FWeakObjectPtr ResolvedOwner(OwnerStruct);
        memcpy(&OwnerOrResolvedOwner, &ResolvedOwner, sizeof(OwnerOrResolvedOwner));
        TArray<FName>* const Path = new (FieldPath) TArray<FName>();
        Path->Add(Attribute->GetFName());
        for (UObject* Outer = Owner; Outer; Outer = Outer->GetOuter())
        {
            Path->Add(Outer->GetFName());
        }
        FieldPathAttributeOwner = OwnerStruct;
        return;
    }
    for (UObject* Outer = reinterpret_cast<UObject*>(Attribute)->GetOuter(); Outer; Outer = Outer->GetOuter())
    {
        if (Outer->IsA(UStruct::StaticClass()))
        {
            OwnerOrResolvedOwner = reinterpret_cast<uint64_t>(Outer);
            break;
        }
    }
}

FGameplayAttribute::FGameplayAttribute(const FGameplayAttribute& Other)
{
    CopyFrom(Other);
}

FGameplayAttribute& FGameplayAttribute::operator=(const FGameplayAttribute& Other)
{
    if (this != &Other)
    {
        DestroyFieldPath();
        CopyFrom(Other);
    }
    return *this;
}

FGameplayAttribute::~FGameplayAttribute()
{
    DestroyFieldPath();
}

void FGameplayAttribute::CopyFrom(const FGameplayAttribute& Other)
{
    AttributeName = Other.AttributeName;
    Attribute = Other.Attribute;
    OwnerOrResolvedOwner = Other.OwnerOrResolvedOwner;
    memset(FieldPath, 0, sizeof(FieldPath));
    FieldPathAttributeOwner = nullptr;
    if (HasFieldPath())
    {
        new (FieldPath) TArray<FName>(*reinterpret_cast<const TArray<FName>*>(Other.FieldPath));
        FieldPathAttributeOwner = Other.FieldPathAttributeOwner;
    }
}

void FGameplayAttribute::DestroyFieldPath()
{
    if (HasFieldPath())
    {
        reinterpret_cast<TArray<FName>*>(FieldPath)->~TArray<FName>();
        memset(FieldPath, 0, sizeof(FieldPath));
    }
}

UProperty* FGameplayAttribute::GetUProperty() const
{
    if (Attribute || !HasFieldPath())
    {
        return Attribute;
    }
    // TFieldPath resolves lazily (a loaded asset's holds only its path): the owner's property of the path's name.
    const TArray<FName>& Path = *reinterpret_cast<const TArray<FName>*>(FieldPath);
    const UStruct* const Owner = GetAttributeSetClass();
    return Owner && Path.Num() > 0 ? Owner->FindPropertyByName(Path[0]) : nullptr;
}

UStruct* FGameplayAttribute::GetAttributeSetClass() const
{
    return HasFieldPath() ? FieldPathAttributeOwner : reinterpret_cast<UStruct*>(OwnerOrResolvedOwner);
}

int32_t FGameplayAttribute::GetBuildStructureSize()
{
    // The build's own struct: 0x18 on UE 4.16 (1.7.2: AttributeName and Attribute only), 0x20 once AttributeOwner
    // follows them, 0x38 with 12.10's field path.
    const UScriptStruct* const Struct = StaticStruct();
    const int32_t Size = Struct ? Struct->GetStructureSize() : 0;
    if (Size > 0 && Size <= static_cast<int32_t>(sizeof(FGameplayAttribute)))
    {
        return Size;
    }
    return HasFieldPath() ? static_cast<int32_t>(sizeof(FGameplayAttribute)) : 0x20;
}

const FGameplayAttribute& FGameplayAttribute::At(const TArray<FGameplayAttribute>& Array, int32_t Index)
{
    const int32_t Stride = GetBuildStructureSize();
    return *reinterpret_cast<const FGameplayAttribute*>(reinterpret_cast<const uint8_t*>(Array.GetData()) + static_cast<size_t>(Index) * Stride);
}

// The Attribute parameter is the build's FGameplayAttribute, shorter than Core's before 12.10: there it is filled with
// the struct's own copy (UScriptStruct::CopyScriptStruct), which reads only the build's members, the head of Core's.
// A sized Set matched only 12.10's 0x38 bytes, so earlier builds evaluated an empty attribute (bSuccess false).
static void SetAttributeParam(Reflection::FParams& Params, const FGameplayAttribute& Attribute)
{
    if (FGameplayAttribute::GetBuildStructureSize() == static_cast<int32_t>(sizeof(FGameplayAttribute)))
    {
        Params.Set(L"Attribute", Attribute);
        return;
    }
    Params.CopyStruct(L"Attribute", &Attribute);
}

void UAbilitySystemBlueprintLibrary::SendGameplayEventToActor(AActor* Actor, const FGameplayTag& EventTag, TFunctionRef<void(FGameplayEventData&)> FillPayload)
{
    UFunction* const Send = StaticClass() ? FindStaticFunction_SendGameplayEventToActor() : nullptr;
    Reflection::FParams Params(Send, true);
    FGameplayEventData* const Payload = Send ? static_cast<FGameplayEventData*>(Params.GetAddress(L"Payload")) : nullptr;
    if (!Payload || EventTag.TagName.IsNone() || !Params.Set(L"Actor", Actor) || !Params.Set(L"EventTag", EventTag))
    {
        return;
    }
    FillPayload(*Payload);
    Params.Call(StaticClass()->GetDefaultObject());
}

UAbilitySystemComponent* UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(AActor* Actor)
{
    Reflection::FParams Params(StaticFunction_GetAbilitySystemComponent());
    Params.Set(L"Actor", Actor);
    return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<UAbilitySystemComponent*>(L"ReturnValue") : nullptr;
}

float UAbilitySystemBlueprintLibrary::EvaluateAttributeValueWithTags(UAbilitySystemComponent* AbilitySystem, const FGameplayAttribute& Attribute, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& TargetTags, bool& bSuccess)
{
    Reflection::FParams Params(StaticFunction_EvaluateAttributeValueWithTags(), true);
    Params.Set(L"AbilitySystem", AbilitySystem);
    SetAttributeParam(Params, Attribute);
    Params.Set(L"SourceTags", SourceTags);
    Params.Set(L"TargetTags", TargetTags);
    bSuccess = false;
    if (!Params.Call(StaticClass()->GetDefaultObject()))
    {
        return 0.0f;
    }
    bSuccess = Params.Take<bool>(L"bSuccess");
    return Params.Take<float>(L"ReturnValue");
}

float UAbilitySystemBlueprintLibrary::EvaluateAttributeValueWithTagsAndBase(UAbilitySystemComponent* AbilitySystem, const FGameplayAttribute& Attribute, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& TargetTags, float BaseValue, bool& bSuccess)
{
    Reflection::FParams Params(StaticFunction_EvaluateAttributeValueWithTagsAndBase(), true);
    Params.Set(L"AbilitySystem", AbilitySystem);
    SetAttributeParam(Params, Attribute);
    Params.Set(L"SourceTags", SourceTags);
    Params.Set(L"TargetTags", TargetTags);
    Params.Set(L"BaseValue", BaseValue);
    bSuccess = false;
    if (!Params.Call(StaticClass()->GetDefaultObject()))
    {
        return 0.0f;
    }
    bSuccess = Params.Take<bool>(L"bSuccess");
    return Params.Take<float>(L"ReturnValue");
}

void UAbilitySystemBlueprintLibrary::EffectContextGetHitResult(const FGameplayEffectContextHandle& EffectContext, TFunctionRef<void(const FHitResult&)> Function)
{
    // The build's FHitResult, whose size Core doesn't know: it stays in the call's own frame.
    Reflection::FParams Params(FindStaticFunction_EffectContextGetHitResult(), true);
    if (!Params.CopyStruct(L"EffectContext", &EffectContext) || !Params.Call(StaticClass()->GetDefaultObject()))
    {
        return;
    }
    if (const void* const Hit = Params.GetAddress(L"ReturnValue"))
    {
        Function(*static_cast<const FHitResult*>(Hit));
    }
}
