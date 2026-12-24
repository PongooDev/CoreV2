#include "pch.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectArray.h"
#include "Finder.h"
#include "Logging/LogMacros.h"
#include "Misc/CoreDelegates.h"
#include "Natives.h"
#include "UObject/UObjectGlobals.h"
#include "Containers/Map.h"
#include "Misc/ScopeRWLock.h"

DEFINE_LOG_CATEGORY_STATIC(LogClass, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogClass)

namespace
{
    struct FFieldKey
    {
        const UStruct* Struct;
        FName Name;
        bool bIncludeSuper;

        bool operator==(const FFieldKey& Other) const = default;

        friend uint32_t GetTypeHash(const FFieldKey& Key)
        {
            return HashCombine(PointerHash(Key.Struct, GetTypeHash(Key.Name)), static_cast<uint32_t>(Key.bIncludeSuper));
        }
    };
}

// Filled only for structs in the disregard-for-GC pool, which exist only once the engine (and its GMalloc) does, and
// only after ResolveRuntime's ResolveMemory: the finders before it look up no fields.
static FRWLock FieldCacheLock;
static TMap<FFieldKey, UField*> FieldCache;

static UField* FindField(const UStruct* Struct, FName Name, EClassCastFlags CastFlag, bool bIncludeSuper)
{
    if (Name.IsNone())
    {
        return nullptr;
    }

    const bool bCacheable = Natives::GUObjectArray && Natives::GUObjectArray->IsDisregardForGC(static_cast<int32_t>(Struct->GetUniqueID()));
    const FFieldKey Key{ Struct, Name, bIncludeSuper };

    if (bCacheable)
    {
        FRWScopeLock Lock(FieldCacheLock, SLT_ReadOnly);
        if (UField* const* Cached = FieldCache.Find(Key))
        {
            return *Cached;
        }
    }

    UField* Found = nullptr;
    for (const UStruct* Current = Struct; Current && !Found; Current = bIncludeSuper ? Current->GetSuperStruct() : nullptr)
    {
        if (CastFlag == CASTCLASS_UProperty)
        {
            for (UProperty* Property = Current->GetChildProperties(); Property; Property = Property->Next)
            {
                if (Property->GetFName() == Name && Property->GetClass()->HasAnyCastFlag(CastFlag))
                {
                    Found = Property;
                    break;
                }
            }
            continue;
        }
        for (UField* Field = Current->Children; Field; Field = Field->Next)
        {
            if (Field->GetFName() == Name && Field->GetClass()->HasAnyCastFlag(CastFlag))
            {
                Found = Field;
                break;
            }
        }
    }

    if (bCacheable)
    {
        FRWScopeLock Lock(FieldCacheLock, SLT_Write);
        FieldCache.Add(Key, Found);
    }

    return Found;
}

bool UStruct::IsChildOf(const UStruct* SomeBase) const
{
    for (const UStruct* Struct = this; Struct; Struct = Struct->GetSuperStruct())
    {
        if (Struct == SomeBase)
        {
            return true;
        }
    }

    return false;
}

UProperty* UStruct::FindPropertyByName(FName InName) const
{
    return static_cast<UProperty*>(FindField(this, InName, CASTCLASS_UProperty, true));
}

void UStruct::InitializeStruct(void* Dest, int32_t ArrayDim) const
{
    if (Natives::UStruct_InitializeStructIndex < 0)
    {
        Finder::ResolveScriptStructCopy();
    }

    using FInitializeStruct = void (*)(const UStruct* This, void* Dest, int32_t ArrayDim);
    reinterpret_cast<FInitializeStruct>((*reinterpret_cast<void* const* const*>(this))[Natives::UStruct_InitializeStructIndex])(this, Dest, ArrayDim);
}

void UStruct::DestroyStruct(void* Dest, int32_t ArrayDim) const
{
    if (Natives::UStruct_DestroyStructIndex < 0)
    {
        Finder::ResolveScriptStructCopy();
    }

    using FDestroyStruct = void (*)(const UStruct* This, void* Dest, int32_t ArrayDim);
    reinterpret_cast<FDestroyStruct>((*reinterpret_cast<void* const* const*>(this))[Natives::UStruct_DestroyStructIndex])(this, Dest, ArrayDim);
}

int32_t UStruct::GetStructureSize() const
{
    const int32_t Alignment = GetMinAlignment();
    return (GetPropertiesSize() + Alignment - 1) & ~(Alignment - 1);
}

void UScriptStruct::CopyScriptStruct(void* Dest, void const* Src, int32_t ArrayDim) const
{
    if (!Natives::UScriptStruct_CopyScriptStruct)
    {
        Finder::ResolveScriptStructCopy();
    }

    Natives::UScriptStruct_CopyScriptStruct(this, Dest, Src, ArrayDim);
}

UFunction* UClass::FindFunctionByName(FName InName, EIncludeSuperFlag::Type IncludeSuper) const
{
    return static_cast<UFunction*>(FindField(this, InName, CASTCLASS_UFunction, IncludeSuper == EIncludeSuperFlag::IncludeSuper));
}

void UClass::AddFunctionToFunctionMap(UFunction* Function, FName FuncName)
{
    GetFuncMap().Add(FuncName, Function);
}

// The functions AddNativeFunction gave their signature's own FProperties (12.10+).
static TArray<UFunction*> SharedPropertyFunctions;

// UStruct's destructor deletes its ChildProperties (12.61 0x2D4CD60, 13.00 0x31E5D30), and StaticExit (0x2E7D950, 0x3319060) destroys every function as
// the process exits: a shared list would be deleted twice. By FCoreDelegates::OnExit nothing calls these functions any
// more: the worlds are gone, and StaticExit marks every object unreachable before it destroys the first.
static void ReleaseSharedProperties()
{
    for (UFunction* const Function : SharedPropertyFunctions)
    {
        *reinterpret_cast<UProperty**>(reinterpret_cast<uintptr_t>(Function) + ObjectLayout::Current.UStruct_ChildProperties) = nullptr;
    }
    SharedPropertyFunctions.Empty();
}

UFunction* UClass::FindDelegateSignature(const wchar_t* DelegateName) const
{
    const UProperty* const Property = FindPropertyByName(FName(DelegateName, FNAME_Find));
    return Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UMulticastDelegateProperty)
        ? static_cast<const UMulticastDelegateProperty*>(Property)->SignatureFunction : nullptr;
}

UFunction* UClass::AddNativeFunction(const wchar_t* InName, FNativeFuncPtr InPointer, const UFunction* SignatureFunction)
{
    const FName FunctionName(InName);
    // Its native's parameters are read through the FFrame (P_GET_*, P_STACK.Locals).
    if (!Finder::ResolveClassFunctionMap() || ((Natives::FFrame_Locals < 0 || !Natives::FFrame_StepExplicitProperty) && !Finder::ResolveScriptFrame()))
    {
        UE_LOG(LogClass, Error, TEXT("Delegates: Core's native %s::%s can't be added (UClass::FuncMap or FFrame not found)"), *GetName(), InName);
        return nullptr;
    }
    if (UFunction* const* Existing = GetFuncMap().Find(FunctionName))
    {
        if ((*Existing)->GetNativeFunc() == InPointer)
        {
            return *Existing;
        }
        UE_LOG(LogClass, Error, TEXT("Delegates: %s already has a function named %s, Core's native isn't added"), *GetName(), InName);
        return nullptr;
    }

    // UECodeGen_Private::ConstructUFunction: a native function, public and final as a UFUNCTION() is, outered to its class
    // (UFunction::Invoke reads its outer as the class). Rooted: nothing else references it for the garbage collector.
    UFunction* Function = NewObject<UFunction>(this, UFunction::StaticClass(), FunctionName, RF_Public | RF_Transient);
    if (!Function)
    {
        UE_LOG(LogClass, Error, TEXT("Delegates: Core's native %s::%s couldn't be constructed"), *GetName(), InName);
        return nullptr;
    }
    Function->AddToRoot();

    // Its parameters are the signature's own properties (Children, ChildProperties from 12.10), so ProcessEvent sizes its frame from them, points
    // the out parameters at the caller's (FUNC_HasOutParms) and the thunk steps through them as a compiled-in one does.
    // DestructorLink stays empty: the frame's copies of the caller's parameters aren't destroyed twice.
    EFunctionFlags Flags = static_cast<EFunctionFlags>(FUNC_Final | FUNC_Native | FUNC_Public);
    if (SignatureFunction)
    {
        Flags = static_cast<EFunctionFlags>(Flags | (SignatureFunction->FunctionFlags & FUNC_HasOutParms));
        Function->Children = SignatureFunction->Children;
        if (ObjectLayout::Current.bFieldProperties)
        {
            *reinterpret_cast<UProperty**>(reinterpret_cast<uintptr_t>(Function) + ObjectLayout::Current.UStruct_ChildProperties) = SignatureFunction->GetChildProperties();
            if (SignatureFunction->GetChildProperties())
            {
                SharedPropertyFunctions.Add(Function);
                // Finder::ResolveServer reads the delegates' layout before anything adds a function, so one try is enough.
                static bool bTried = false;
                if (!bTried)
                {
                    bTried = true;
                    FSimpleMulticastDelegate* const OnExit = DelegateInstance::IsLayoutResolved() ? FCoreDelegates::GetOnExit() : nullptr;
                    if (!OnExit || !OnExit->AddStatic(&ReleaseSharedProperties).IsValid())
                    {
                        Log::Warning(L"UClass::AddNativeFunction: FCoreDelegates::OnExit not bound (delegate layout {}, delegate {}), a server that closes by itself may crash in the engine's last garbage collection", DelegateInstance::IsLayoutResolved(), OnExit != nullptr);
                    }
                }
            }
        }
        Function->PropertiesSize = SignatureFunction->PropertiesSize;
        Function->MinAlignment = SignatureFunction->MinAlignment;
        Function->NumParms = SignatureFunction->NumParms;
        Function->ParmsSize = SignatureFunction->ParmsSize;
        Function->ReturnValueOffset = SignatureFunction->ReturnValueOffset;
    }
    else
    {
        Function->MinAlignment = 1;
        Function->ReturnValueOffset = 0xFFFF;
    }
    Function->FunctionFlags = Flags;
    Function->SetNativeFunc(InPointer);

    // UClass::CreateLinkAndAddChildFunctionsToMap.
    Function->Next = Children;
    Children = Function;
    AddFunctionToFunctionMap(Function, FunctionName);

    UE_LOG(LogClass, Log, TEXT("Delegates: Core's native %s::%s added (%s, %d bytes of parameters)"), *GetName(), InName,
        SignatureFunction ? *SignatureFunction->GetName() : TEXT("no signature"), static_cast<int32_t>(Function->ParmsSize));
    return Function;
}

UObject* UClass::CreateDefaultObject()
{
    if (Natives::UClass_CreateDefaultObjectIndex < 0)
    {
        return ClassDefaultObject;
    }

    using FCreateDefaultObject = UObject* (*)(UClass*);
    void** VTable = *reinterpret_cast<void***>(this);
    return reinterpret_cast<FCreateDefaultObject>(VTable[Natives::UClass_CreateDefaultObjectIndex])(this);
}
