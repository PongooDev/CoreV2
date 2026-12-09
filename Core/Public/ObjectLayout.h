#pragma once

#include "Natives.h"

#include <cstdint>

struct FObjectLayout
{
    int32_t FUObjectArray_Members = 0;
    // UE 4.21 (5.0): ObjObjects is a FChunkedFixedUObjectArray.
    bool bChunkedObjectArray = false;
    // Items per chunk: UE's 64K, Fortnite 5.0's 0x10400.
    int32_t ObjectArrayElementsPerChunk = 64 * 1024;
    bool bSoftObjectPaths = false;
    int32_t UField_Next = 0x28;
    int32_t UStruct_SuperStruct = 0x30;
    int32_t UStruct_Children = 0x38;
    int32_t UStruct_PropertiesSize = 0x40;
    int32_t UStruct_MinAlignment = 0x44;
    int32_t UClass_ClassCastFlags = 0xB8;
    int32_t UClass_ClassDefaultObject = 0x100;
    // TMap<FName, UFunction*> FuncMap, after ClassDefaultObject (5.40 +0x100): -1 until Finder::ResolveClassFunctionMap.
    int32_t UClass_FuncMap = -1;
    int32_t UFunction_FunctionFlags = 0x88;
    // NumParms, ParmsSize and ReturnValueOffset after a RepOffset (+0x8C), as Core has always read them. 2.4.2, 3.3 and
    // 5.40 have no RepOffset (+0x8C, +0x8E, +0x90, as 21.40): the server reads which from the build before it makes a
    // UFunction of its own (Finder::ResolveClassFunctionMap); the client keeps these.
    int32_t UFunction_NumParms = 0x8E;
    int32_t UFunction_ParmsSize = 0x90;
    int32_t UFunction_ReturnValueOffset = 0x92;
    int32_t UFunction_Func = 0xB0;
    // UE 4.25's FProperty (12.10): properties are FFields in UStruct::ChildProperties (Finder's ResolveFieldProperties).
    // UProperty's own members below then address an FProperty: its class (an FFieldClass), Next and name sit elsewhere.
    bool bFieldProperties = false;
    int32_t UStruct_ChildProperties = -1;
    int32_t UProperty_Class = 0x10;
    int32_t UProperty_Next = 0x28;
    int32_t UProperty_Name = 0x18;
    // The property class's cast flags: -1 for UClass::ClassCastFlags, FFieldClass::CastFlags (+0x10) on 4.25.
    int32_t UPropertyClass_CastFlags = -1;
    int32_t UProperty_ArrayDim = 0x30;
    int32_t UProperty_ElementSize = 0x34;
    int32_t UProperty_PropertyFlags = 0x38;
    int32_t UProperty_Offset_Internal = 0x50;
    int32_t UBoolProperty_FieldSize = 0x78;
    int32_t UBoolProperty_ByteOffset = 0x79;
    int32_t UBoolProperty_ByteMask = 0x7A;
    int32_t UBoolProperty_FieldMask = 0x7B;
    int32_t UObjectPropertyBase_PropertyClass = 0x78;
    int32_t UStructProperty_Struct = 0x78;
    int32_t UArrayProperty_Inner = 0x78;
};

namespace ObjectLayout
{
    inline FObjectLayout Current;

    // Current with the UProperty members read from the build's own reflection data, the first time a property is read
    // (UProperty is 0x78 bytes with Offset_Internal at +0x50 on 1.1 and 1.2, 0x70 with it at +0x44 on 1.7.2).
    const FObjectLayout& Properties();

    // Whether the build's FName is 4-byte aligned (UE 4.22, 7.00 on) rather than 8 (FPackedName).
    bool IsNameAligned4();
}

#define DefineLayoutMember(Type, Name, LayoutField) \
public: \
    Type& GetLayout_##Name() const { return *reinterpret_cast<Type*>(reinterpret_cast<uintptr_t>(this) + ObjectLayout::Current.LayoutField); } \
    void SetLayout_##Name(Type const& Value) { GetLayout_##Name() = Value; } \
    __declspec(property(get = GetLayout_##Name, put = SetLayout_##Name)) Type Name;

#define DefinePropertyLayoutMember(Type, Name, LayoutField) \
public: \
    Type& GetLayout_##Name() const { return *reinterpret_cast<Type*>(reinterpret_cast<uintptr_t>(this) + ObjectLayout::Properties().LayoutField); } \
    void SetLayout_##Name(Type const& Value) { GetLayout_##Name() = Value; } \
    __declspec(property(get = GetLayout_##Name, put = SetLayout_##Name)) Type Name;

#define DefineNativeMember(Type, Name, Offset) \
public: \
    Type& GetNative_##Name() const { return *reinterpret_cast<Type*>(reinterpret_cast<uintptr_t>(this) + Natives::Offset); } \
    void SetNative_##Name(Type const& Value) { GetNative_##Name() = Value; } \
    __declspec(property(get = GetNative_##Name, put = SetNative_##Name)) Type Name;

#define DefineNativeObject(Type, Name, Offset) \
public: \
    Type& GetNative_##Name() const { return *reinterpret_cast<Type*>(reinterpret_cast<uintptr_t>(this) + Natives::Offset); } \
    __declspec(property(get = GetNative_##Name)) Type Name;

#define DefineNativeArray(Type, Name, Offset) \
public: \
    Type* GetNative_##Name() const { return reinterpret_cast<Type*>(reinterpret_cast<uintptr_t>(this) + Natives::Offset); } \
    __declspec(property(get = GetNative_##Name)) Type* Name;

#define DefineNativeBitfield(Name, Offset, Mask) \
public: \
    bool GetNative_##Name() const { return (*reinterpret_cast<const uint32_t*>(reinterpret_cast<uintptr_t>(this) + Natives::Offset) & (Mask)) != 0; } \
    void SetNative_##Name(bool bValue) { uint32_t& Bits = *reinterpret_cast<uint32_t*>(reinterpret_cast<uintptr_t>(this) + Natives::Offset); Bits = bValue ? (Bits | (Mask)) : (Bits & ~(Mask)); } \
    __declspec(property(get = GetNative_##Name, put = SetNative_##Name)) bool Name;

template <typename ReturnType, typename ObjectType, typename... ArgTypes>
ReturnType CallVirtual(ObjectType* Object, int32_t Index, ArgTypes... Args)
{
    using FFunction = ReturnType (*)(ObjectType*, ArgTypes...);
    return reinterpret_cast<FFunction>((*reinterpret_cast<void* const* const*>(Object))[Index])(Object, Args...);
}
