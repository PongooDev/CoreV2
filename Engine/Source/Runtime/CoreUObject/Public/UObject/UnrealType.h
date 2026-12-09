#pragma once

#include "UObject/Class.h"

// A property's class: a UClass, or from UE 4.25 (12.10) an FFieldClass. Core reads only its cast flags, which keep the
// CASTCLASS_ bits (FFieldClass::CastFlags +0x10; UClass::ClassCastFlags before).
class FFieldClass
{
public:
    EClassCastFlags GetCastFlags() const
    {
        const int32_t Offset = ObjectLayout::Current.UPropertyClass_CastFlags >= 0 ? ObjectLayout::Current.UPropertyClass_CastFlags : ObjectLayout::Current.UClass_ClassCastFlags;
        return *reinterpret_cast<const EClassCastFlags*>(reinterpret_cast<uintptr_t>(this) + Offset);
    }

    bool HasAnyCastFlag(EClassCastFlags FlagToCheck) const { return (GetCastFlags() & FlagToCheck) != 0; }
    bool HasAllCastFlags(EClassCastFlags FlagsToCheck) const { return (GetCastFlags() & FlagsToCheck) == FlagsToCheck; }
};

// UProperty up to 12.00, FProperty (an FField, not a UObject) from 12.10: GetClass, GetFName and Next read whichever the
// build has, so a property is never asked UObject questions (IsA, GetOuter) that an FField can't answer.
class UProperty : public UField
{
    DefineUnrealClass(UProperty, CoreUObject)
    DefinePropertyLayoutMember(int32_t, ArrayDim, UProperty_ArrayDim)
    DefinePropertyLayoutMember(int32_t, ElementSize, UProperty_ElementSize)
    DefinePropertyLayoutMember(uint64_t, PropertyFlags, UProperty_PropertyFlags)
    DefineLayoutMember(UProperty*, Next, UProperty_Next)

public:
    static constexpr EClassCastFlags StaticClassCastFlags = CASTCLASS_UProperty;

    const FFieldClass* GetClass() const
    {
        return *reinterpret_cast<const FFieldClass* const*>(reinterpret_cast<uintptr_t>(this) + ObjectLayout::Current.UProperty_Class);
    }

    FName GetFName() const
    {
        return *reinterpret_cast<const FName*>(reinterpret_cast<uintptr_t>(this) + ObjectLayout::Current.UProperty_Name);
    }

    FString GetName() const { return GetFName().ToString(); }

    bool IsA(const UClass* SomeBase) const = delete;
    template <class T>
    bool IsA() const = delete;
    UObject* GetOuter() const = delete;

    FString GetCPPType(FString* ExtendedTypeText = nullptr, uint32_t CPPExportFlags = 0) const;

    int32_t GetOffset_ForInternal() const
    {
        return *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(this) + ObjectLayout::Properties().UProperty_Offset_Internal);
    }

    int32_t GetSize() const { return ArrayDim * ElementSize; }

    template <typename ValueType>
    ValueType* ContainerPtrToValuePtr(const void* ContainerPtr, int32_t ArrayIndex = 0) const
    {
        return reinterpret_cast<ValueType*>(reinterpret_cast<uintptr_t>(ContainerPtr) + GetOffset_ForInternal() + ElementSize * ArrayIndex);
    }
};

class UBoolProperty : public UProperty
{
    DefineUnrealClass(UBoolProperty, CoreUObject)

public:
    static constexpr EClassCastFlags StaticClassCastFlags = CASTCLASS_UBoolProperty;
    DefinePropertyLayoutMember(uint8_t, FieldSize, UBoolProperty_FieldSize)
    DefinePropertyLayoutMember(uint8_t, ByteOffset, UBoolProperty_ByteOffset)
    DefinePropertyLayoutMember(uint8_t, ByteMask, UBoolProperty_ByteMask)
    DefinePropertyLayoutMember(uint8_t, FieldMask, UBoolProperty_FieldMask)

public:
    bool GetPropertyValue(const void* A) const
    {
        return (*(static_cast<const uint8_t*>(A) + ByteOffset) & FieldMask) != 0;
    }

    void SetPropertyValue(void* A, bool Value) const
    {
        uint8_t* ByteValue = static_cast<uint8_t*>(A) + ByteOffset;
        *ByteValue = static_cast<uint8_t>((*ByteValue & ~FieldMask) | (Value ? ByteMask : 0));
    }

    bool GetPropertyValue_InContainer(const void* A, int32_t ArrayIndex = 0) const
    {
        return GetPropertyValue(ContainerPtrToValuePtr<void>(A, ArrayIndex));
    }

    void SetPropertyValue_InContainer(void* A, bool Value, int32_t ArrayIndex = 0) const
    {
        SetPropertyValue(ContainerPtrToValuePtr<void>(A, ArrayIndex), Value);
    }
};

class UObjectPropertyBase : public UProperty
{
    DefineUnrealClass(UObjectPropertyBase, CoreUObject)

public:
    static constexpr EClassCastFlags StaticClassCastFlags = CASTCLASS_UObjectPropertyBase;
    DefinePropertyLayoutMember(UClass*, PropertyClass, UObjectPropertyBase_PropertyClass)
};

// A hard object reference (UClassProperty is one too): its value is the object pointer itself.
class UObjectProperty : public UObjectPropertyBase
{
    DefineUnrealClass(UObjectProperty, CoreUObject)

public:
    static constexpr EClassCastFlags StaticClassCastFlags = CASTCLASS_UObjectProperty;

public:
    UObject* GetObjectPropertyValue(const void* PropertyValueAddress) const
    {
        return *static_cast<UObject* const*>(PropertyValueAddress);
    }

    void SetObjectPropertyValue(void* PropertyValueAddress, UObject* Value) const
    {
        *static_cast<UObject**>(PropertyValueAddress) = Value;
    }
};

class UStructProperty : public UProperty
{
    DefineUnrealClass(UStructProperty, CoreUObject)

public:
    static constexpr EClassCastFlags StaticClassCastFlags = CASTCLASS_UStructProperty;
    DefinePropertyLayoutMember(UScriptStruct*, Struct, UStructProperty_Struct)
};

class UArrayProperty : public UProperty
{
    DefineUnrealClass(UArrayProperty, CoreUObject)

public:
    static constexpr EClassCastFlags StaticClassCastFlags = CASTCLASS_UArrayProperty;
    DefinePropertyLayoutMember(UProperty*, Inner, UArrayProperty_Inner)
};

// A dynamic delegate (FScriptDelegate) and a BlueprintAssignable one (FMulticastScriptDelegate). SignatureFunction, the
// delegate's __DelegateSignature, is their first member past UProperty's, as each property class's is.
class UDelegateProperty : public UProperty
{
    DefineUnrealClass(UDelegateProperty, CoreUObject)

public:
    static constexpr EClassCastFlags StaticClassCastFlags = CASTCLASS_UDelegateProperty;
    DefinePropertyLayoutMember(UFunction*, SignatureFunction, UObjectPropertyBase_PropertyClass)
};

class UMulticastDelegateProperty : public UProperty
{
    DefineUnrealClass(UMulticastDelegateProperty, CoreUObject)

public:
    static constexpr EClassCastFlags StaticClassCastFlags = CASTCLASS_UMulticastDelegateProperty;
    DefinePropertyLayoutMember(UFunction*, SignatureFunction, UObjectPropertyBase_PropertyClass)
};

// The properties of a struct and its supers that are a T (by T's cast flag, as Epic's TFieldIterator<FProperty>): the
// UFields in Children up to 12.00, the FFields in ChildProperties from 12.10.
template <class T>
class TFieldIterator
{
public:
    explicit TFieldIterator(const UStruct* InStruct)
        : Struct(InStruct), Field(InStruct ? InStruct->GetChildProperties() : nullptr)
    {
        IterateToNext();
    }

    explicit operator bool() const
    {
        return Field != nullptr;
    }

    T* operator*() const
    {
        return static_cast<T*>(Field);
    }

    T* operator->() const
    {
        return static_cast<T*>(Field);
    }

    TFieldIterator& operator++()
    {
        Field = Field->Next;
        IterateToNext();
        return *this;
    }

private:
    void IterateToNext()
    {
        while (Struct)
        {
            while (Field)
            {
                if (Field->GetClass()->HasAnyCastFlag(T::StaticClassCastFlags))
                {
                    return;
                }
                Field = Field->Next;
            }
            Struct = Struct->GetSuperStruct();
            Field = Struct ? Struct->GetChildProperties() : nullptr;
        }
    }

    const UStruct* Struct;
    UProperty* Field;
};
