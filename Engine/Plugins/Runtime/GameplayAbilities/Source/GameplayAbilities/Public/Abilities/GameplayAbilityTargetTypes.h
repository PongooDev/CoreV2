#pragma once

#include "HAL/UnrealMemory.h"
#include "Natives.h"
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

// Unreflected; 8.30 (CL-5793395) to 15.50: 0x28 bytes. Its NetSerialize (8.30 0x80DFF0, 11.11 0x9F9600) starts with UniqueId,
// so the server has the number the client gave the shot. Before it (7.40) the handle is Data alone, 0x20 bytes
// (Natives::FGameplayAbilityTargetDataHandle_Data): Core only ever refers to the engine's.
struct FGameplayAbilityTargetDataHandle
{
    // Only where the build has it (from 8.30).
    uint8_t UniqueId;

    FGameplayAbilityTargetDataHandle() = delete;
    FGameplayAbilityTargetDataHandle(const FGameplayAbilityTargetDataHandle&) = delete;

    static ptrdiff_t BuildSize() { return Natives::FGameplayAbilityTargetDataHandle_Data + static_cast<ptrdiff_t>(sizeof(FDataArray)); }
    int32_t Num() const { return Data().ArrayNum; }
    const FGameplayAbilityTargetData* Get(int32_t Index) const
    {
        const FDataArray& Array = Data();
        const FSharedTargetData* const Allocation = Array.SecondaryData ? Array.SecondaryData : &Array.InlineData;
        return Index >= 0 && Index < Array.ArrayNum ? Allocation[Index].Object : nullptr;
    }
    // Epic's: the handle shares the target data.
    void Add(const TSharedPtr<FGameplayAbilityTargetData>& DataPtr)
    {
        FDataArray& Array = const_cast<FDataArray&>(Data());
        if (Array.ArrayNum >= Array.ArrayMax)
        {
            const int32_t NewMax = Array.ArrayNum + 4;
            FSharedTargetData* const NewData = static_cast<FSharedTargetData*>(FMemory::Malloc(sizeof(FSharedTargetData) * NewMax, alignof(FSharedTargetData)));
            FMemory::Memcpy(NewData, Array.SecondaryData ? Array.SecondaryData : &Array.InlineData, sizeof(FSharedTargetData) * Array.ArrayNum);
            if (Array.SecondaryData)
            {
                FMemory::Free(Array.SecondaryData);
            }
            Array.SecondaryData = NewData;
            Array.ArrayMax = NewMax;
        }
        static_assert(sizeof(TSharedPtr<FGameplayAbilityTargetData>) == sizeof(FSharedTargetData));
        new (static_cast<void*>((Array.SecondaryData ? Array.SecondaryData : &Array.InlineData) + Array.ArrayNum)) TSharedPtr<FGameplayAbilityTargetData>(DataPtr);
        ++Array.ArrayNum;
    }

private:
    // TArray<TSharedPtr<FGameplayAbilityTargetData>, TInlineAllocator<1>> Data.
    struct FSharedTargetData
    {
        FGameplayAbilityTargetData* Object;
        void* SharedReferenceCount;
    };
    struct FDataArray
    {
        FSharedTargetData InlineData;
        FSharedTargetData* SecondaryData;
        int32_t ArrayNum;
        int32_t ArrayMax;
    };
    static_assert(sizeof(FDataArray) == 0x20);

    const FDataArray& Data() const { return *reinterpret_cast<const FDataArray*>(reinterpret_cast<const uint8_t*>(this) + Natives::FGameplayAbilityTargetDataHandle_Data); }
};
