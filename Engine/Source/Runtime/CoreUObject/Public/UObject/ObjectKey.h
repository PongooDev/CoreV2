#pragma once

#include "Templates/TypeHash.h"
#include "UObject/WeakObjectPtr.h"

#include <cstdint>

class UObject;

// An object's index and serial number (a weak pointer's), for keying sets and maps by object.
struct FObjectKey
{
    FObjectKey() = default;

    FObjectKey(const UObject* Object)
    {
        if (Object)
        {
            const FWeakObjectPtr Weak(Object);
            ObjectIndex = Weak.ObjectIndex;
            ObjectSerialNumber = Weak.ObjectSerialNumber;
        }
    }

    bool operator==(const FObjectKey& Other) const
    {
        return ObjectIndex == Other.ObjectIndex && ObjectSerialNumber == Other.ObjectSerialNumber;
    }

    // The object, null once it is gone.
    UObject* ResolveObjectPtr() const
    {
        FWeakObjectPtr Weak;
        Weak.ObjectIndex = ObjectIndex;
        Weak.ObjectSerialNumber = ObjectSerialNumber;
        return Weak.Get();
    }

    friend uint32_t GetTypeHash(const FObjectKey& Key)
    {
        return HashCombine(static_cast<uint32_t>(Key.ObjectIndex), static_cast<uint32_t>(Key.ObjectSerialNumber));
    }

private:
    int32_t ObjectIndex = -1;
    int32_t ObjectSerialNumber = 0;
};

static_assert(sizeof(FObjectKey) == 0x8);
