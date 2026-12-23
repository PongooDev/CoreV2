#pragma once

#include "HAL/PlatformMisc.h"
#include "Natives.h"
#include "UObject/Object.h"
#include "UObject/UObjectArray.h"

template <class T>
class TObjectIterator
{
public:
    explicit TObjectIterator(EObjectFlags AdditionalExclusionFlags = RF_ClassDefaultObject)
        : ExclusionFlags(AdditionalExclusionFlags)
    {
        Advance();
    }

    explicit operator bool() const
    {
        return Current != nullptr;
    }

    T* operator*() const
    {
        return Current;
    }

    T* operator->() const
    {
        return Current;
    }

    TObjectIterator& operator++()
    {
        Advance();
        return *this;
    }

private:
    void Advance()
    {
        Current = nullptr;
        const FUObjectArray* Array = Natives::GUObjectArray;
        const UClass* const Class = T::StaticClass();
        if (!Array || !Class)
        {
            return;
        }
        const UClass* OtherClass = nullptr;
        while (++Index < Array->GetObjectArrayNum())
        {
            // A match has about 700,000 objects, spread over the heap: nearly all of a walk's time (45 ms on 13.20) is the wait for
            // each one's memory.
            if (const FUObjectItem* const Ahead = Array->IndexToObject(Index + PrefetchDistance))
            {
                FPlatformMisc::Prefetch(Ahead->Object);
            }
            const FUObjectItem* Item = Array->IndexToObject(Index);
            UObject* Object = Item ? reinterpret_cast<UObject*>(Item->Object) : nullptr;
            if (!Object || Item->IsUnreachable() || Item->IsPendingKill() || Object->GetClass() == OtherClass || Object->HasAnyFlags(ExclusionFlags))
            {
                continue;
            }
            if (Object->IsA(Class))
            {
                Current = static_cast<T*>(Object);
                return;
            }
            OtherClass = Object->GetClass();
        }
    }

    static constexpr int32_t PrefetchDistance = 16;

    EObjectFlags ExclusionFlags;
    int32_t Index = -1;
    T* Current = nullptr;
};
