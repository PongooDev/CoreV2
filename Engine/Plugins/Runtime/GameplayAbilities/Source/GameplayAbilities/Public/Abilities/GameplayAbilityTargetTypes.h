#pragma once

#include "HAL/UnrealMemory.h"
#include "Reflection.h"
#include "Templates/SharedPointer.h"

#include <cstddef>
#include <cstdint>

// What an ability hit (Epic's virtual base; Core only tells the kinds apart, by vtable).
struct FGameplayAbilityTargetData
{
    void* VTable;
};

// One trace's hit.
struct FGameplayAbilityTargetData_SingleTargetHit : FGameplayAbilityTargetData
{
    DefineUnrealStruct(FGameplayAbilityTargetData_SingleTargetHit, GameplayAbilities)
    // From 8.30: another hit took the place of this one, so its marker does not show.
    DefineUProperty(bool, bHitReplaced)
    static bool HasHitReplaced() { return Member_bHitReplaced.IsAvailable(); }
};

// Unreflected; 8.30 (CL-5793395) to 11.11 (CL-10082788): 0x28 bytes. Its NetSerialize (8.30 0x80DFF0, 11.11 0x9F9600) starts
// with UniqueId, so the server has the number the client gave the shot.
struct FGameplayAbilityTargetDataHandle
{
    uint8_t UniqueId;

    int32_t Num() const { return ArrayNum; }
    const FGameplayAbilityTargetData* Get(int32_t Index) const
    {
        const FSharedTargetData* const Allocation = SecondaryData ? SecondaryData : &InlineData;
        return Index >= 0 && Index < ArrayNum ? Allocation[Index].Object : nullptr;
    }
    // Epic's: the handle shares the target data.
    void Add(const TSharedPtr<FGameplayAbilityTargetData>& DataPtr)
    {
        if (ArrayNum >= ArrayMax)
        {
            const int32_t NewMax = ArrayNum + 4;
            FSharedTargetData* const NewData = static_cast<FSharedTargetData*>(FMemory::Malloc(sizeof(FSharedTargetData) * NewMax, alignof(FSharedTargetData)));
            FMemory::Memcpy(NewData, SecondaryData ? SecondaryData : &InlineData, sizeof(FSharedTargetData) * ArrayNum);
            if (SecondaryData)
            {
                FMemory::Free(SecondaryData);
            }
            SecondaryData = NewData;
            ArrayMax = NewMax;
        }
        static_assert(sizeof(TSharedPtr<FGameplayAbilityTargetData>) == sizeof(FSharedTargetData));
        new (static_cast<void*>((SecondaryData ? SecondaryData : &InlineData) + ArrayNum)) TSharedPtr<FGameplayAbilityTargetData>(DataPtr);
        ++ArrayNum;
    }

private:
    // TArray<TSharedPtr<FGameplayAbilityTargetData>, TInlineAllocator<1>> Data.
    struct FSharedTargetData
    {
        FGameplayAbilityTargetData* Object;
        void* SharedReferenceCount;
    };
    FSharedTargetData InlineData;
    FSharedTargetData* SecondaryData;
    int32_t ArrayNum;
    int32_t ArrayMax;
};

static_assert(sizeof(FGameplayAbilityTargetDataHandle) == 0x28);
