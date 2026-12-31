#pragma once

#include "ObjectLayout.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/ScriptInterface.h"

#include <cstdint>

class UBoolProperty;
class UByteProperty;
class UFloatProperty;
class UIntProperty;
class UMapProperty;
class UNameProperty;
class UInterfaceProperty;
class UObject;
class UProperty;
class UStrProperty;
class UStructProperty;

template <class PropertyType>
struct TPropertyCppType;

template <>
struct TPropertyCppType<UStrProperty>
{
    using Type = FString;
};

template <>
struct TPropertyCppType<UIntProperty>
{
    using Type = int32_t;
};

template <>
struct TPropertyCppType<UByteProperty>
{
    using Type = uint8_t;
};

template <>
struct TPropertyCppType<UFloatProperty>
{
    using Type = float;
};

template <>
struct TPropertyCppType<UNameProperty>
{
    using Type = FName;
};

#define RESULT_PARAM Z_Param__Result
#define RESULT_DECL void* const RESULT_PARAM

struct FFrame
{
    DefineNativeMember(UObject*, Object, FFrame_Object)
    DefineNativeMember(uint8_t*, Code, FFrame_Code)
    // The frame's local variables; a native's parameters, which ProcessEvent copied in (a delegate's: its signature's
    // parameter struct, as the broadcast passed it).
    DefineNativeMember(uint8_t*, Locals, FFrame_Locals)
    // Where the parameter last stepped lives: the caller's own variable for one passed by reference.
    DefineNativeMember(uint8_t*, MostRecentPropertyAddress, FFrame_MostRecentPropertyAddress)
    // A UProperty up to 12.00, an FProperty (FField) from 12.10.
    DefineNativeMember(UProperty*, PropertyChainForCompiledIn, FFrame_PropertyChainForCompiledIn)

public:
    void Step(UObject* Context, RESULT_DECL);
    void StepExplicitProperty(void* const Result, UProperty* Property);
    // The compiled-in branch of StepCompiledIn: the next property of PropertyChainForCompiledIn.
    void StepCompiledInChain(void* const Result);

    template <class TProperty>
    void StepCompiledIn(void* const Result)
    {
        if (Code)
        {
            Step(Object, Result);
        }
        else
        {
            StepCompiledInChain(Result);
        }
    }

    // Epic's StepCompiledInRef (P_GET_STRUCT_REF): the caller's variable, or TemporaryBuffer for a value without one.
    template <class TProperty, class TNativeType>
    TNativeType& StepCompiledInRef(void* const TemporaryBuffer)
    {
        MostRecentPropertyAddress = nullptr;
        StepCompiledIn<TProperty>(TemporaryBuffer);
        uint8_t* const Address = MostRecentPropertyAddress;
        return *reinterpret_cast<TNativeType*>(Address ? Address : static_cast<uint8_t*>(TemporaryBuffer));
    }
};

#define DECLARE_FUNCTION(func) static void func(UObject* Context, void* TheStack, RESULT_DECL)
#define DEFINE_FUNCTION(func) void func(UObject* Context, void* TheStack, RESULT_DECL)
#define P_STACK (*static_cast<FFrame*>(TheStack))
#define P_GET_OBJECT(ObjectType, ParamName) ObjectType* ParamName = nullptr; P_STACK.StepCompiledIn<UObjectPropertyBase>(&ParamName);
#define P_GET_PROPERTY(PropertyType, ParamName) typename TPropertyCppType<PropertyType>::Type ParamName{}; P_STACK.StepCompiledIn<PropertyType>(&ParamName);
#define P_GET_STRUCT(StructType, ParamName) StructType ParamName{}; P_STACK.StepCompiledIn<UStructProperty>(&ParamName);
#define P_GET_UBOOL(ParamName) uint32_t ParamName##32 = 0; P_STACK.StepCompiledIn<UBoolProperty>(&ParamName##32); bool ParamName = !!ParamName##32;
#define P_GET_UBOOL_REF(ParamName) uint32_t ParamName##Temp = 0; bool& ParamName = P_STACK.StepCompiledInRef<UBoolProperty, bool>(&ParamName##Temp);
#define P_GET_TINTERFACE(InterfaceType, ParamName) TScriptInterface<InterfaceType> ParamName; P_STACK.StepCompiledIn<UInterfaceProperty>(&ParamName);
#define P_FINISH P_STACK.Code += !!P_STACK.Code;
#define P_NATIVE_BEGIN
#define P_NATIVE_END
