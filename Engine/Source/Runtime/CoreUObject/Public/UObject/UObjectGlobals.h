#pragma once

#include "UObject/Class.h"

#define ANY_PACKAGE (reinterpret_cast<UObject*>(-1))

enum ELoadFlags : uint32_t
{
    LOAD_None = 0x00000000,
    LOAD_NoWarn = 0x00000010,
    LOAD_Quiet = 0x00002000,
};

// Epic's FLinkerInstancingContext (LinkerInstancingContext.h): only passed as null.
class FLinkerInstancingContext;
class FString;
class UWorld;

template <typename... ParamTypes>
class TMulticastDelegate;
using FSimpleMulticastDelegate = TMulticastDelegate<>;

// Epic's FCoreUObjectDelegates (UObjectGlobals.h): the engine's own broadcasts about UObjects, reached through the
// build's statics (found once, on the game thread).
struct FCoreUObjectDelegates
{
    // Epic's: what CollectGarbageInternal broadcasts before it marks what is reachable, so a system can let go of objects
    // that are on their way out while its references to them are still whole. Null where the build's isn't found
    // (Finder::ResolvePreGarbageCollectLive, logged once): only looked for on UE 4.21 and later builds that need it.
    static FSimpleMulticastDelegate* GetPreGarbageCollectDelegate();

    // Epic's PreLoadMap (the map's name) and PostLoadMapWithWorld (the new world, or null after a failed load), which
    // UEngine::LoadMap broadcasts as it begins and wherever it returns. Null, both of them, where the build's aren't found
    // (Finder::ResolveLoadMapDelegatesLive).
    static TMulticastDelegate<const FString&>* GetPreLoadMap();
    static TMulticastDelegate<UWorld*>* GetPostLoadMapWithWorld();
};

// Whether the engine has made its first UObject. Before that (1.1 to 1.9: Core's hooks install in DllMain, before the
// exe's static initialisers) StaticFindObject and StaticLoadObject answer null without calling the engine, whose critical
// sections may not be constructed, and log the name (Reflection::ReportEarlyLookup).
bool UObjectInitialized();

// 15.30 (CL-15341163) moved Save the World's content from /Game/ to its game feature plugin, /SaveTheWorld/, the rest of
// each path unchanged. The game looks there itself for the old paths its data still names (0x27DC8E0: the /Game/ path,
// then "/SaveTheWorld/" and the rest); StaticFindObject and StaticLoadObject do the same for Core's. False on builds
// without the plugin and for paths outside /Game/.
bool GetSaveTheWorldPluginPath(const wchar_t* Path, FString& OutPath);

UObject* StaticFindObject(UClass* Class, UObject* InOuter, const wchar_t* Name, bool ExactClass = false);
UObject* StaticLoadObject(UClass* Class, UObject* InOuter, const wchar_t* Name, const wchar_t* Filename = nullptr, uint32_t LoadFlags = LOAD_None, void* Sandbox = nullptr, bool bAllowObjectReconciliation = true, const FLinkerInstancingContext* InstancingContext = nullptr);
// 16.00 (CL-15685441) on: what StaticConstructObject_Internal takes in place of its arguments, as NewObject (0xD26ED8) fills it.
struct FStaticConstructObjectParameters
{
    const UClass* Class;
    UObject* Outer = nullptr;
    FName Name;
    EObjectFlags SetFlags = RF_NoFlags;
    EInternalObjectFlags InternalSetFlags = EInternalObjectFlags::None;
    bool bCopyTransientsFromClassDefaults = false;
    bool bAssumeTemplateIsArchetype = false;
    UObject* Template = nullptr;
    void* InstanceGraph = nullptr;
    UObject* ExternalPackage = nullptr;

    explicit FStaticConstructObjectParameters(const UClass* InClass) : Class(InClass) {}
};
static_assert(offsetof(FStaticConstructObjectParameters, SetFlags) == 0x18 && offsetof(FStaticConstructObjectParameters, Template) == 0x28 && offsetof(FStaticConstructObjectParameters, ExternalPackage) == 0x38);

UObject* StaticConstructObject_Internal(UClass* Class, UObject* InOuter = nullptr, FName Name = FName(), EObjectFlags SetFlags = RF_NoFlags, EInternalObjectFlags InternalSetFlags = EInternalObjectFlags::None, UObject* Template = nullptr, bool bCopyTransientsFromClassDefaults = false, void* InstanceGraph = nullptr, bool bAssumeTemplateIsArchetype = false);

template <class T>
T* FindObject(UObject* Outer, const wchar_t* Name, bool ExactClass = false)
{
    return static_cast<T*>(StaticFindObject(T::StaticClass(), Outer, Name, ExactClass));
}

template <class T>
T* LoadObject(UObject* Outer, const wchar_t* Name, const wchar_t* Filename = nullptr, uint32_t LoadFlags = LOAD_None, void* Sandbox = nullptr)
{
    return static_cast<T*>(StaticLoadObject(T::StaticClass(), Outer, Name, Filename, LoadFlags, Sandbox));
}

template <class T>
T* NewObject(UObject* Outer, UClass* Class, FName Name = FName(), EObjectFlags Flags = RF_NoFlags, UObject* Template = nullptr, bool bCopyTransientsFromClassDefaults = false, void* InInstanceGraph = nullptr)
{
    return static_cast<T*>(StaticConstructObject_Internal(Class, Outer, Name, Flags, EInternalObjectFlags::None, Template, bCopyTransientsFromClassDefaults, InInstanceGraph));
}

template <class T>
const T* GetDefault()
{
    UClass* Class = T::StaticClass();
    return Class ? static_cast<const T*>(Class->GetDefaultObject()) : nullptr;
}

template <class T>
T* GetMutableDefault()
{
    UClass* Class = T::StaticClass();
    return Class ? static_cast<T*>(Class->GetDefaultObject()) : nullptr;
}
