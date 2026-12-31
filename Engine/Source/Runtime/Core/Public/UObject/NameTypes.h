#pragma once

#include "Containers/UnrealString.h"
#include "UObject/UnrealNames.h"
#include "Natives.h"

#include <string>

#define INVALID_LONGPACKAGE_CHARACTERS TEXT("\\:*?\"<>|' ,.&!~\n\r\t@#")

enum EFindName
{
    FNAME_Find,
    FNAME_Add,
    FNAME_Replace_Not_Safe_For_Threading,
};

struct alignas(8) FName
{
    int32_t ComparisonIndex = 0;
    int32_t Number = 0;

    FName() = default;

    FName(EName N)
        : ComparisonIndex(N)
    {
        if (Natives::FName_FromEName)
        {
            Natives::FName_FromEName(this, N);
        }
        else if (Natives::FNamePool_ENameToEntry && N != NAME_None && Natives::bNamePoolInitialized && *Natives::bNamePoolInitialized)
        {
            ComparisonIndex = Natives::FNamePool_ENameToEntry[N];
        }
    }

    FName(const wchar_t* Name, EFindName FindType = FNAME_Add);

    // Whether the exe's static initialisers are far enough for names: the first of them to allocate creates GMalloc. Names
    // work from there on, before the first UObject exists. Before it, FName(Name) is None and ToString is empty.
    static bool GetIsInitialized();

    FString ToString() const;
    // For Core's Log and crash log (std::format), which also write before GMalloc exists; gameplay code uses ToString.
    std::wstring ToStdString() const;

    bool IsNone() const
    {
        return ComparisonIndex == 0 && Number == 0;
    }

    bool operator==(const FName& Other) const = default;
};

// GetTypeHash(FNameEntryId) is the index itself until UE 4.24's FNamePool, which mixes the handle's block and offset.
inline uint32_t GetTypeHash(const FName& Name)
{
    if (Natives::bNamePool)
    {
        const uint32_t Offset = static_cast<uint32_t>(Name.ComparisonIndex) & 0xFFFF;
        const uint32_t Block = static_cast<uint32_t>(Name.ComparisonIndex) >> 16;
        return (Offset >> 4) + Offset * 0x10001 + Block * 0x80001 + static_cast<uint32_t>(Name.Number);
    }
    return static_cast<uint32_t>(Name.ComparisonIndex + Name.Number);
}

// An FName as UE 4.22 lays it out (7.00, CL-4629139): its two int32s with no uint64 beside them, so 4-byte aligned. Up to
// UE 4.21 a union with a uint64 made it 8-byte aligned, as Core's FName is. Only for reading an engine container whose
// elements hold an FName next to 4-byte members (TMap<FName, int32>: 0x14-byte elements there, 0x18 before), on the
// builds ObjectLayout::IsNameAligned4 says so.
struct FPackedName
{
    int32_t ComparisonIndex = 0;
    int32_t Number = 0;

    FPackedName() = default;

    FPackedName(const FName& Name)
        : ComparisonIndex(Name.ComparisonIndex), Number(Name.Number)
    {
    }

    bool operator==(const FPackedName& Other) const = default;
};

inline uint32_t GetTypeHash(const FPackedName& Name)
{
    FName Unpacked;
    Unpacked.ComparisonIndex = Name.ComparisonIndex;
    Unpacked.Number = Name.Number;
    return GetTypeHash(Unpacked);
}
