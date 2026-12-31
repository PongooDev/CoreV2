#pragma once

#include "Templates/SharedPointerInternals.h"

#include <cstdint>
#include <cstddef>
#include <intrin.h>
#include <new>
#include <type_traits>
#include <utility>

namespace SharedPointerInternals
{
    class FReferenceControllerBase
    {
    public:
        virtual void DestroyObject() = 0;
        virtual ~FReferenceControllerBase() = default;

        int32_t SharedReferenceCount = 1;
        int32_t WeakReferenceCount = 1;
    };

    template <ESPMode Mode>
    struct FReferenceControllerOps
    {
        static void AddSharedReference(FReferenceControllerBase* ReferenceController)
        {
            if constexpr (Mode == ESPMode::ThreadSafe)
            {
                _InterlockedIncrement(reinterpret_cast<volatile long*>(&ReferenceController->SharedReferenceCount));
            }
            else
            {
                ++ReferenceController->SharedReferenceCount;
            }
        }

        static void ReleaseSharedReference(FReferenceControllerBase* ReferenceController)
        {
            if (Decrement(ReferenceController->SharedReferenceCount) == 0)
            {
                ReferenceController->DestroyObject();
                ReleaseWeakReference(ReferenceController);
            }
        }

        static void ReleaseWeakReference(FReferenceControllerBase* ReferenceController)
        {
            if (Decrement(ReferenceController->WeakReferenceCount) == 0)
            {
                delete ReferenceController;
            }
        }

    private:
        static int32_t Decrement(int32_t& Count)
        {
            if constexpr (Mode == ESPMode::ThreadSafe)
            {
                return _InterlockedDecrement(reinterpret_cast<volatile long*>(&Count));
            }
            else
            {
                return --Count;
            }
        }
    };

    // Epic's TIntrusiveReferenceController (MakeShared's): the object kept with its counts, destroyed in place.
    template <typename ObjectType>
    class TIntrusiveReferenceController : public FReferenceControllerBase
    {
    public:
        template <typename... ArgTypes>
        explicit TIntrusiveReferenceController(ArgTypes&&... Args)
        {
            new (static_cast<void*>(ObjectStorage)) ObjectType(std::forward<ArgTypes>(Args)...);
        }

        ObjectType* GetObjectPtr()
        {
            return reinterpret_cast<ObjectType*>(ObjectStorage);
        }

        void DestroyObject() override
        {
            GetObjectPtr()->~ObjectType();
        }

    private:
        alignas(ObjectType) unsigned char ObjectStorage[sizeof(ObjectType)];
    };

    // Epic's TReferenceControllerWithDeleter: an object of its own allocation, handed to DeleterType at the end.
    template <typename ObjectType, typename DeleterType>
    class TReferenceControllerWithDeleter : public FReferenceControllerBase
    {
    public:
        TReferenceControllerWithDeleter(ObjectType* InObject, DeleterType&& InDeleter)
            : Object(InObject), Deleter(std::move(InDeleter))
        {
        }

        void DestroyObject() override
        {
            Deleter(Object);
        }

    private:
        ObjectType* Object;
        DeleterType Deleter;
    };

    // A reference already counted for the pointer made with it (MakeShared's first).
    struct FAdoptReferenceTag
    {
    };
}

template <typename InObjectType, ESPMode InMode = ESPMode::Fast, typename... ArgTypes>
TSharedRef<InObjectType, InMode> MakeShared(ArgTypes&&... Args);

template <class ObjectType, ESPMode Mode>
class TSharedPtr
{
    using FOps = SharedPointerInternals::FReferenceControllerOps<Mode>;

public:
    TSharedPtr() = default;

    TSharedPtr(std::nullptr_t)
    {
    }

    // Epic's: takes InObject over; InDeleter(InObject) destroys it with the last reference.
    template <class DeleterType, typename = std::enable_if_t<std::is_invocable_v<DeleterType&, ObjectType*>>>
    TSharedPtr(ObjectType* InObject, DeleterType InDeleter)
        : Object(InObject), ReferenceController(new SharedPointerInternals::TReferenceControllerWithDeleter<ObjectType, DeleterType>(InObject, std::move(InDeleter)))
    {
    }

    TSharedPtr(const TSharedPtr& Other)
        : Object(Other.Object), ReferenceController(Other.ReferenceController)
    {
        if (ReferenceController)
        {
            FOps::AddSharedReference(ReferenceController);
        }
    }

    TSharedPtr(TSharedPtr&& Other) noexcept
        : Object(Other.Object), ReferenceController(Other.ReferenceController)
    {
        Other.Object = nullptr;
        Other.ReferenceController = nullptr;
    }

    // Epic's: from a pointer to a derived or less const type.
    template <class OtherType, typename = std::enable_if_t<std::is_convertible_v<OtherType*, ObjectType*>>>
    TSharedPtr(const TSharedPtr<OtherType, Mode>& Other)
        : Object(Other.Object), ReferenceController(Other.ReferenceController)
    {
        if (ReferenceController)
        {
            FOps::AddSharedReference(ReferenceController);
        }
    }

    template <class OtherType, typename = std::enable_if_t<std::is_convertible_v<OtherType*, ObjectType*>>>
    TSharedPtr(const TSharedRef<OtherType, Mode>& Other)
        : Object(Other.Object), ReferenceController(Other.ReferenceController)
    {
        FOps::AddSharedReference(ReferenceController);
    }

    // Epic's aliasing constructor: InObject, kept alive by what OtherSharedPtr owns (nothing, for an empty one).
    template <class OtherType>
    TSharedPtr(const TSharedPtr<OtherType, Mode>& OtherSharedPtr, ObjectType* InObject)
        : Object(InObject), ReferenceController(OtherSharedPtr.ReferenceController)
    {
        if (ReferenceController)
        {
            FOps::AddSharedReference(ReferenceController);
        }
    }

    ~TSharedPtr()
    {
        if (ReferenceController)
        {
            FOps::ReleaseSharedReference(ReferenceController);
        }
    }

    TSharedPtr& operator=(TSharedPtr Other) noexcept
    {
        std::swap(Object, Other.Object);
        std::swap(ReferenceController, Other.ReferenceController);
        return *this;
    }

    ObjectType* Get() const
    {
        return Object;
    }

    bool IsValid() const
    {
        return Object != nullptr;
    }

    explicit operator bool() const
    {
        return Object != nullptr;
    }

    void Reset()
    {
        *this = TSharedPtr();
    }

    ObjectType* operator->() const
    {
        return Object;
    }

    ObjectType& operator*() const
    {
        return *Object;
    }

    TSharedRef<ObjectType, Mode> ToSharedRef() const
    {
        return TSharedRef<ObjectType, Mode>(Object, ReferenceController);
    }

private:
    template <class OtherType, ESPMode OtherMode>
    friend class TSharedPtr;

    ObjectType* Object = nullptr;
    SharedPointerInternals::FReferenceControllerBase* ReferenceController = nullptr;
};

template <class ObjectType, ESPMode Mode>
class TSharedRef
{
    using FOps = SharedPointerInternals::FReferenceControllerOps<Mode>;

public:
    TSharedRef(const TSharedRef& Other)
        : Object(Other.Object), ReferenceController(Other.ReferenceController)
    {
        FOps::AddSharedReference(ReferenceController);
    }

    ~TSharedRef()
    {
        FOps::ReleaseSharedReference(ReferenceController);
    }

    TSharedRef& operator=(TSharedRef Other) noexcept
    {
        std::swap(Object, Other.Object);
        std::swap(ReferenceController, Other.ReferenceController);
        return *this;
    }

    ObjectType& Get() const
    {
        return *Object;
    }

    ObjectType* operator->() const
    {
        return Object;
    }

    ObjectType& operator*() const
    {
        return *Object;
    }

private:
    template <class OtherType, ESPMode OtherMode>
    friend class TSharedPtr;
    template <typename InObjectType, ESPMode InMode, typename... ArgTypes>
    friend TSharedRef<InObjectType, InMode> MakeShared(ArgTypes&&... Args);

    TSharedRef(ObjectType* InObject, SharedPointerInternals::FReferenceControllerBase* InReferenceController)
        : Object(InObject), ReferenceController(InReferenceController)
    {
        FOps::AddSharedReference(ReferenceController);
    }

    TSharedRef(ObjectType* InObject, SharedPointerInternals::FReferenceControllerBase* InReferenceController, SharedPointerInternals::FAdoptReferenceTag)
        : Object(InObject), ReferenceController(InReferenceController)
    {
    }

    ObjectType* Object;
    SharedPointerInternals::FReferenceControllerBase* ReferenceController;
};

// Epic's MakeShared: the object and its counts in one allocation (Core's heap, not the game's FMalloc).
template <typename InObjectType, ESPMode InMode, typename... ArgTypes>
TSharedRef<InObjectType, InMode> MakeShared(ArgTypes&&... Args)
{
    auto* const Controller = new SharedPointerInternals::TIntrusiveReferenceController<InObjectType>(std::forward<ArgTypes>(Args)...);
    return TSharedRef<InObjectType, InMode>(Controller->GetObjectPtr(), Controller, SharedPointerInternals::FAdoptReferenceTag());
}

template <class ObjectTypeA, class ObjectTypeB, ESPMode Mode>
bool operator==(const TSharedPtr<ObjectTypeA, Mode>& InSharedPtrA, const TSharedPtr<ObjectTypeB, Mode>& InSharedPtrB)
{
    return InSharedPtrA.Get() == InSharedPtrB.Get();
}

template <class ObjectTypeA, class ObjectTypeB, ESPMode Mode>
bool operator!=(const TSharedPtr<ObjectTypeA, Mode>& InSharedPtrA, const TSharedPtr<ObjectTypeB, Mode>& InSharedPtrB)
{
    return InSharedPtrA.Get() != InSharedPtrB.Get();
}

static_assert(sizeof(TSharedPtr<int, ESPMode::Fast>) == 0x10);
static_assert(sizeof(TSharedRef<int, ESPMode::Fast>) == 0x10);
