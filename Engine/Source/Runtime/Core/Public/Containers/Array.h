#pragma once

#include "HAL/UnrealMemory.h"

#include <cstring>
#include <initializer_list>
#include <new>
#include <type_traits>
#include <utility>

template <typename T>
class TArray
{
public:
    TArray() = default;

    TArray(std::initializer_list<T> Items)
    {
        Reserve(static_cast<int32_t>(Items.size()));
        for (const T& Item : Items)
        {
            Add(Item);
        }
    }

    TArray(const TArray& Other)
    {
        Append(Other);
    }

    TArray(TArray&& Other) noexcept
        : Data(Other.Data), ArrayNum(Other.ArrayNum), ArrayMax(Other.ArrayMax)
    {
        Other.Data = nullptr;
        Other.ArrayNum = 0;
        Other.ArrayMax = 0;
    }

    ~TArray()
    {
        Empty();
    }

    TArray& operator=(const TArray& Other)
    {
        if (this != &Other)
        {
            Reset();
            Append(Other);
        }
        return *this;
    }

    TArray& operator=(TArray&& Other) noexcept
    {
        if (this != &Other)
        {
            Empty();
            Data = Other.Data;
            ArrayNum = Other.ArrayNum;
            ArrayMax = Other.ArrayMax;
            Other.Data = nullptr;
            Other.ArrayNum = 0;
            Other.ArrayMax = 0;
        }
        return *this;
    }

    T* GetData() { return Data; }
    const T* GetData() const { return Data; }
    int32_t Num() const { return ArrayNum; }
    int32_t Max() const { return ArrayMax; }
    bool IsValidIndex(int32_t Index) const { return Index >= 0 && Index < ArrayNum; }

    T& operator[](int32_t Index) { return Data[Index]; }
    const T& operator[](int32_t Index) const { return Data[Index]; }

    T* begin() { return Data; }
    T* end() { return Data + ArrayNum; }
    const T* begin() const { return Data; }
    const T* end() const { return Data + ArrayNum; }

    void Reserve(int32_t Count)
    {
        if (Count > ArrayMax)
        {
            ResizeTo(Count);
        }
    }

    int32_t Add(const T& Item)
    {
        return Emplace(Item);
    }

    int32_t Add(T&& Item)
    {
        return Emplace(std::move(Item));
    }

    template <typename... TArgs>
    int32_t Emplace(TArgs&&... Args)
    {
        if (ArrayNum == ArrayMax)
        {
            ResizeTo(ArrayMax ? ArrayMax * 2 : 4);
        }
        new (Data + ArrayNum) T(std::forward<TArgs>(Args)...);
        return ArrayNum++;
    }

    int32_t AddUninitialized(int32_t Count = 1)
    {
        const int32_t Index = ArrayNum;
        if (ArrayNum + Count > ArrayMax)
        {
            const int32_t Grown = ArrayMax ? ArrayMax * 2 : 4;
            ResizeTo(ArrayNum + Count > Grown ? ArrayNum + Count : Grown);
        }
        ArrayNum += Count;
        return Index;
    }

    int32_t AddDefaulted(int32_t Count = 1)
    {
        const int32_t Index = ArrayNum;
        Reserve(ArrayNum + Count);
        for (int32_t Added = 0; Added < Count; ++Added)
        {
            new (Data + ArrayNum) T();
            ++ArrayNum;
        }
        return Index;
    }

    int32_t AddZeroed(int32_t Count = 1)
    {
        const int32_t Index = ArrayNum;
        Reserve(ArrayNum + Count);
        FMemory::Memzero(static_cast<void*>(Data + ArrayNum), sizeof(T) * Count);
        ArrayNum += Count;
        return Index;
    }

    void InsertDefaulted(int32_t Index, int32_t Count = 1)
    {
        const int32_t OldNum = ArrayNum;
        AddDefaulted(Count);
        for (int32_t Move = OldNum - 1; Move >= Index; --Move)
        {
            std::swap(Data[Move], Data[Move + Count]);
        }
    }

    void Append(const TArray& Other)
    {
        Reserve(ArrayNum + Other.ArrayNum);
        for (const T& Item : Other)
        {
            Add(Item);
        }
    }

    bool Contains(const T& Item) const
    {
        for (const T& Element : *this)
        {
            if (Element == Item)
            {
                return true;
            }
        }
        return false;
    }

    // Epic's Find: the first matching element's index, else INDEX_NONE (-1).
    int32_t Find(const T& Item) const
    {
        for (int32_t Index = 0; Index < ArrayNum; ++Index)
        {
            if (Data[Index] == Item)
            {
                return Index;
            }
        }
        return -1;
    }

    // Epic's IndexOfByPredicate / FindByPredicate / ContainsByPredicate.
    template <typename PREDICATE_CLASS>
    int32_t IndexOfByPredicate(const PREDICATE_CLASS& Pred) const
    {
        for (int32_t Index = 0; Index < ArrayNum; ++Index)
        {
            if (Pred(Data[Index]))
            {
                return Index;
            }
        }
        return -1;
    }

    template <typename PREDICATE_CLASS>
    T* FindByPredicate(const PREDICATE_CLASS& Pred)
    {
        const int32_t Index = IndexOfByPredicate(Pred);
        return Index >= 0 ? Data + Index : nullptr;
    }

    template <typename PREDICATE_CLASS>
    const T* FindByPredicate(const PREDICATE_CLASS& Pred) const
    {
        const int32_t Index = IndexOfByPredicate(Pred);
        return Index >= 0 ? Data + Index : nullptr;
    }

    template <typename PREDICATE_CLASS>
    bool ContainsByPredicate(const PREDICATE_CLASS& Pred) const
    {
        return IndexOfByPredicate(Pred) >= 0;
    }

    // Epic's AddUnique: the index of Item, added at the end when the array doesn't hold it yet.
    int32_t AddUnique(const T& Item)
    {
        const int32_t Index = Find(Item);
        return Index >= 0 ? Index : Add(Item);
    }

    // Epic's RemoveSingle: the first matching element goes, the order kept. How many went (0 or 1).
    int32_t RemoveSingle(const T& Item)
    {
        const int32_t Index = Find(Item);
        if (Index < 0)
        {
            return 0;
        }
        RemoveAt(Index);
        return 1;
    }

    void RemoveAt(int32_t Index, int32_t Count = 1)
    {
        if (Count <= 0)
        {
            return;
        }

        for (int32_t Removed = Index; Removed < Index + Count; ++Removed)
        {
            Data[Removed].~T();
        }

        const int32_t NumToMove = ArrayNum - Index - Count;
        if constexpr (std::is_trivially_copyable_v<T>)
        {
            FMemory::Memmove(Data + Index, Data + Index + Count, sizeof(T) * NumToMove);
        }
        else
        {
            for (int32_t Move = 0; Move < NumToMove; ++Move)
            {
                new (Data + Index + Move) T(std::move(Data[Index + Count + Move]));
                Data[Index + Count + Move].~T();
            }
        }
        ArrayNum -= Count;
    }

    // Epic's RemoveAtSwap: the last elements move into the hole, so the order isn't kept (elements relocate bitwise, as
    // UE's containers relocate them).
    void RemoveAtSwap(int32_t Index, int32_t Count = 1)
    {
        if (Count <= 0)
        {
            return;
        }

        for (int32_t Removed = Index; Removed < Index + Count; ++Removed)
        {
            Data[Removed].~T();
        }

        const int32_t NumElementsAfterHole = ArrayNum - (Index + Count);
        const int32_t NumElementsToMoveIntoHole = Count < NumElementsAfterHole ? Count : NumElementsAfterHole;
        if (NumElementsToMoveIntoHole > 0)
        {
            FMemory::Memcpy(static_cast<void*>(Data + Index), Data + (ArrayNum - NumElementsToMoveIntoHole), sizeof(T) * NumElementsToMoveIntoHole);
        }
        ArrayNum -= Count;
    }

    // Epic's RemoveAll: every element Predicate holds for goes, the order of the rest kept. How many went.
    template <typename PREDICATE_CLASS>
    int32_t RemoveAll(const PREDICATE_CLASS& Predicate)
    {
        int32_t WriteIndex = 0;
        for (int32_t ReadIndex = 0; ReadIndex < ArrayNum; ++ReadIndex)
        {
            if (Predicate(Data[ReadIndex]))
            {
                continue;
            }
            if (WriteIndex != ReadIndex)
            {
                Data[WriteIndex] = std::move(Data[ReadIndex]);
            }
            ++WriteIndex;
        }
        const int32_t Removed = ArrayNum - WriteIndex;
        for (int32_t Index = WriteIndex; Index < ArrayNum; ++Index)
        {
            Data[Index].~T();
        }
        ArrayNum = WriteIndex;
        return Removed;
    }

    // Epic's Insert of one element at Index (the ones from there move up).
    int32_t Insert(const T& Item, int32_t Index)
    {
        InsertDefaulted(Index);
        Data[Index] = Item;
        return Index;
    }

    // Epic's Last: the element IndexFromTheEnd from the end.
    T& Last(int32_t IndexFromTheEnd = 0) { return Data[ArrayNum - IndexFromTheEnd - 1]; }
    const T& Last(int32_t IndexFromTheEnd = 0) const { return Data[ArrayNum - IndexFromTheEnd - 1]; }

    // Epic's Pop: the last element, taken out.
    T Pop()
    {
        T Result = std::move(Data[ArrayNum - 1]);
        RemoveAt(ArrayNum - 1);
        return Result;
    }

    void Reset()
    {
        for (int32_t Index = 0; Index < ArrayNum; ++Index)
        {
            Data[Index].~T();
        }
        ArrayNum = 0;
    }

    void Empty()
    {
        Reset();
        FMemory::Free(Data);
        Data = nullptr;
        ArrayMax = 0;
    }

protected:
    void ResizeTo(int32_t NewMax)
    {
        if constexpr (std::is_trivially_copyable_v<T>)
        {
            Data = static_cast<T*>(FMemory::Realloc(Data, sizeof(T) * NewMax, alignof(T)));
        }
        else
        {
            T* NewData = static_cast<T*>(FMemory::Malloc(sizeof(T) * NewMax, alignof(T)));
            for (int32_t Index = 0; Index < ArrayNum; ++Index)
            {
                new (NewData + Index) T(std::move(Data[Index]));
                Data[Index].~T();
            }
            FMemory::Free(Data);
            Data = NewData;
        }
        ArrayMax = NewMax;
    }

    T* Data = nullptr;
    int32_t ArrayNum = 0;
    int32_t ArrayMax = 0;
};

template <typename T>
void* operator new(size_t Size, TArray<T>& Array)
{
    const int32_t Index = Array.AddUninitialized(1);
    return &Array[Index];
}

template <typename T>
void operator delete(void*, TArray<T>&)
{
}
