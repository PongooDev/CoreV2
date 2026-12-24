#include "pch.h"
#include "UObject/UObjectGlobals.h"
#include "Delegates/Delegate.h"
#include "Finder.h"
#include "Natives.h"
#include "Reflection.h"
#include "UObject/UObjectArray.h"

FSimpleMulticastDelegate* FCoreUObjectDelegates::GetPreGarbageCollectDelegate()
{
    return Finder::ResolvePreGarbageCollectLive() ? static_cast<FSimpleMulticastDelegate*>(Natives::FCoreUObjectDelegates_PreGarbageCollect) : nullptr;
}

TMulticastDelegate<const FString&>* FCoreUObjectDelegates::GetPreLoadMap()
{
    return Finder::ResolveLoadMapDelegatesLive() ? static_cast<TMulticastDelegate<const FString&>*>(Natives::FCoreUObjectDelegates_PreLoadMap) : nullptr;
}

TMulticastDelegate<UWorld*>* FCoreUObjectDelegates::GetPostLoadMapWithWorld()
{
    return Finder::ResolveLoadMapDelegatesLive() ? static_cast<TMulticastDelegate<UWorld*>*>(Natives::FCoreUObjectDelegates_PostLoadMapWithWorld) : nullptr;
}

bool UObjectInitialized()
{
    static constinit bool bInitialized = false;
    if (!bInitialized) [[unlikely]]
    {
        bInitialized = Natives::GUObjectArray && Natives::GUObjectArray->GetObjectArrayNum() > 0;
    }
    return bInitialized;
}

UObject* StaticFindObject(UClass* Class, UObject* InOuter, const wchar_t* Name, bool ExactClass)
{
    if (!UObjectInitialized()) [[unlikely]]
    {
        Reflection::ReportEarlyLookup(L"object", Name);
        return nullptr;
    }
    return Natives::StaticFindObject(Class, InOuter, Name, ExactClass);
}

UObject* StaticLoadObject(UClass* Class, UObject* InOuter, const wchar_t* Name, const wchar_t* Filename, uint32_t LoadFlags, void* Sandbox, bool bAllowObjectReconciliation, const FLinkerInstancingContext* InstancingContext)
{
    if (!UObjectInitialized()) [[unlikely]]
    {
        Reflection::ReportEarlyLookup(L"object", Name);
        return nullptr;
    }
    // 8.30 (CL-5793395) added InstancingContext and passes it on to StaticLoadObjectInternal; older builds ignore the
    // extra argument.
    return Natives::StaticLoadObject(Class, InOuter, Name, Filename, LoadFlags, Sandbox, bAllowObjectReconciliation, InstancingContext);
}

UObject* StaticConstructObject_Internal(UClass* Class, UObject* InOuter, FName Name, EObjectFlags SetFlags, EInternalObjectFlags InternalSetFlags, UObject* Template, bool bCopyTransientsFromClassDefaults, void* InstanceGraph, bool bAssumeTemplateIsArchetype)
{
    // 14.00 (CL-14211474 0x35AFC00) added ExternalPackage, the package the object is saved in when that isn't its outer's, and
    // hands it to StaticAllocateObject; older builds ignore the extra argument. Left out, the object got whatever was on the
    // stack for its package, and GetOutermost returned that.
    return Natives::StaticConstructObject_Internal(Class, InOuter, Name, SetFlags, static_cast<int32_t>(InternalSetFlags), Template, bCopyTransientsFromClassDefaults, InstanceGraph, bAssumeTemplateIsArchetype, nullptr);
}
