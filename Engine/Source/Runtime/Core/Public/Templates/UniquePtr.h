#pragma once

#include "Templates/UnrealTemplate.h"

#include <cstddef>
#include <type_traits>
#include <utility>

// Epic's TDefaultDelete (Templates/UniquePtr.h): what a TUniquePtr frees its object with.
template <typename T>
struct TDefaultDelete
{
    TDefaultDelete() = default;

    template <typename U, typename = std::enable_if_t<std::is_convertible_v<U*, T*>>>
    TDefaultDelete(const TDefaultDelete<U>&)
    {
    }

    void operator()(T* Ptr) const
    {
        delete Ptr;
    }
};

// Epic's TUniquePtr: sole owner of an object, freed with it; moved, never copied. The deleter is a base, so an empty one
// takes no room (8 bytes, as Epic's).
template <typename T, typename Deleter = TDefaultDelete<T>>
class TUniquePtr : private Deleter
{
    template <typename OtherT, typename OtherDeleter>
    friend class TUniquePtr;

public:
    using ElementType = T;

    TUniquePtr()
        : Ptr(nullptr)
    {
    }

    explicit TUniquePtr(T* InPtr)
        : Ptr(InPtr)
    {
    }

    TUniquePtr(std::nullptr_t)
        : Ptr(nullptr)
    {
    }

    TUniquePtr(TUniquePtr&& Other)
        : Deleter(MoveTemp(Other.GetDeleter()))
        , Ptr(Other.Ptr)
    {
        Other.Ptr = nullptr;
    }

    template <typename OtherT, typename OtherDeleter, typename = std::enable_if_t<std::is_convertible_v<OtherT*, T*>>>
    TUniquePtr(TUniquePtr<OtherT, OtherDeleter>&& Other)
        : Deleter(MoveTemp(Other.GetDeleter()))
        , Ptr(Other.Ptr)
    {
        Other.Ptr = nullptr;
    }

    TUniquePtr(const TUniquePtr&) = delete;
    TUniquePtr& operator=(const TUniquePtr&) = delete;

    TUniquePtr& operator=(TUniquePtr&& Other)
    {
        if (this != &Other)
        {
            T* OldPtr = Ptr;
            Ptr = Other.Ptr;
            Other.Ptr = nullptr;
            GetDeleter()(OldPtr);
            GetDeleter() = MoveTemp(Other.GetDeleter());
        }
        return *this;
    }

    template <typename OtherT, typename OtherDeleter, typename = std::enable_if_t<std::is_convertible_v<OtherT*, T*>>>
    TUniquePtr& operator=(TUniquePtr<OtherT, OtherDeleter>&& Other)
    {
        T* OldPtr = Ptr;
        Ptr = Other.Ptr;
        Other.Ptr = nullptr;
        GetDeleter()(OldPtr);
        GetDeleter() = MoveTemp(Other.GetDeleter());
        return *this;
    }

    TUniquePtr& operator=(std::nullptr_t)
    {
        T* OldPtr = Ptr;
        Ptr = nullptr;
        GetDeleter()(OldPtr);
        return *this;
    }

    ~TUniquePtr()
    {
        GetDeleter()(Ptr);
    }

    bool IsValid() const
    {
        return Ptr != nullptr;
    }

    explicit operator bool() const
    {
        return IsValid();
    }

    bool operator!() const
    {
        return !IsValid();
    }

    T* operator->() const
    {
        return Ptr;
    }

    T& operator*() const
    {
        return *Ptr;
    }

    T* Get() const
    {
        return Ptr;
    }

    // The object is no longer owned; the caller frees it.
    T* Release()
    {
        T* Result = Ptr;
        Ptr = nullptr;
        return Result;
    }

    void Reset(T* InPtr = nullptr)
    {
        T* OldPtr = Ptr;
        Ptr = InPtr;
        GetDeleter()(OldPtr);
    }

    Deleter& GetDeleter()
    {
        return static_cast<Deleter&>(*this);
    }

    const Deleter& GetDeleter() const
    {
        return static_cast<const Deleter&>(*this);
    }

private:
    T* Ptr;
};

template <typename LhsT, typename RhsT>
bool operator==(const TUniquePtr<LhsT>& Lhs, const TUniquePtr<RhsT>& Rhs)
{
    return Lhs.Get() == Rhs.Get();
}

template <typename LhsT, typename RhsT>
bool operator!=(const TUniquePtr<LhsT>& Lhs, const TUniquePtr<RhsT>& Rhs)
{
    return Lhs.Get() != Rhs.Get();
}

template <typename T>
bool operator==(const TUniquePtr<T>& Lhs, std::nullptr_t)
{
    return !Lhs.IsValid();
}

template <typename T>
bool operator!=(const TUniquePtr<T>& Lhs, std::nullptr_t)
{
    return Lhs.IsValid();
}

// Epic's MakeUnique: a TUniquePtr to a new T built from Args (the CRT heap through operator new, as std::make_unique).
template <typename T, typename... TArgs>
TUniquePtr<T> MakeUnique(TArgs&&... Args)
{
    static_assert(!std::is_array_v<T>, "MakeUnique of an array isn't supported here");
    return TUniquePtr<T>(new T(std::forward<TArgs>(Args)...));
}

static_assert(sizeof(TUniquePtr<int>) == sizeof(int*));
