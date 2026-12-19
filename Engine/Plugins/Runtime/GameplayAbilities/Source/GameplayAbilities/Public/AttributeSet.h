#pragma once

#include "Containers/UnrealString.h"
#include "Reflection.h"
#include "UObject/Object.h"

struct FGameplayAttributeData
{
    DefineUnrealStruct(FGameplayAttributeData, GameplayAbilities)
    DefineUProperty(float, BaseValue)
    DefineUProperty(float, CurrentValue)

    float GetBaseValue() const { return BaseValue; }
    float GetCurrentValue() const { return CurrentValue; }
};

class UAttributeSet : public UObject
{
    DefineUnrealClass(UAttributeSet, GameplayAbilities)
};

class UProperty;
class UStruct;

// UE 4.16 (1.7.2, from the engine source, not read from the build): FString AttributeName, UProperty* Attribute
// (+0x10), 0x18 bytes. Later, up to 12.00: UStruct* AttributeOwner follows (+0x18), 0x20 bytes. 12.10
// (UE 4.25) makes Attribute a TFieldPath<FProperty>: ResolvedField +0x10 (where the property was), TWeakObjectPtr<UStruct>
// ResolvedOwner +0x18, TArray<FName> Path +0x20, then AttributeOwner +0x30: 0x38 bytes. A game-owned one is only as long
// as the build's, so its tail is touched only on 12.10, and a game TArray of them is walked with At (the build's stride).
struct FGameplayAttribute
{
    DefineUnrealStruct(FGameplayAttribute, GameplayAbilities)

public:
    FGameplayAttribute() = default;
    explicit FGameplayAttribute(UProperty* NewProperty);
    FGameplayAttribute(const FGameplayAttribute& Other);
    FGameplayAttribute& operator=(const FGameplayAttribute& Other);
    ~FGameplayAttribute();

    bool IsValid() const { return GetUProperty() != nullptr; }

    // The property (12.10: the field path's resolved field, else the property of its owner named by its path).
    UProperty* GetUProperty() const;
    // The attribute set class (UStruct) the property belongs to.
    UStruct* GetAttributeSetClass() const;

    static const FGameplayAttribute& At(const TArray<FGameplayAttribute>& Array, int32_t Index);
    // The size of the build's FGameplayAttribute, from its reflected struct: a game array's stride, a parameter's size.
    static int32_t GetBuildStructureSize();

    FString AttributeName;

private:
    static bool HasFieldPath();
    void CopyFrom(const FGameplayAttribute& Other);
    void DestroyFieldPath();

    UProperty* Attribute = nullptr;
    // UStruct* AttributeOwner up to 12.00; TFieldPath::ResolvedOwner (FWeakObjectPtr) on 12.10.
    uint64_t OwnerOrResolvedOwner = 0;
    // 12.10 only: TFieldPath::Path (TArray<FName>) and AttributeOwner.
    alignas(8) uint8_t FieldPath[0x10] = {};
    UStruct* FieldPathAttributeOwner = nullptr;
};

static_assert(sizeof(FGameplayAttribute) == 0x38);
