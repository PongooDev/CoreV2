#include "pch.h"
#include "Creative/CreativeQuickbarComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "Hooks.h"
#include "Log.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"

#include <format>
#include <vector>

void UCreativeQuickbarComponent::ServerAddToQuickBar_Implementation(const TArray<AActor*>& Actors, int32_t DesiredSlotIndex)
{
    // Core's (no build has the body), as AFortCreativeMoveTool::ServerAddToQuickBar_Implementation before 9.40: the client
    // keeps its own ULevelSaveRecord of the selection (CurrentQuickbarRequestSaveRecord) until ClientAddToQuickBarComplete
    // says which slot took it. The prefab item is the profile's (MCP), so the server answers with the slot it was asked
    // for when the selection is still there.
    bool bSelectionValid = Actors.Num() > 0;
    for (AActor* Actor : Actors)
    {
        bSelectionValid = bSelectionValid && Actor && !Actor->IsPendingKill();
    }
    Reflection::FParams Params(FindStaticFunction_ClientAddToQuickBarComplete(), true);
    if (Params.Set(L"SlotPutIn", bSelectionValid ? DesiredSlotIndex : -1))
    {
        Params.Call(this);
    }
}

void UCreativeQuickbarComponent::ServerAddToQuickBar_ImplementationHK(UCreativeQuickbarComponent* This, const TArray<AActor*>& Actors, int32_t DesiredSlotIndex)
{
    This->ServerAddToQuickBar_Implementation(Actors, DesiredSlotIndex);
}

UCreativeQuickbarComponent* UCreativeQuickbarComponent::CreateFor(AActor* Controller, UClass* Class)
{
#if WITH_SERVER_CODE
    UWorld* const World = Controller ? Controller->GetWorld() : nullptr;
    if (!World || !Class || !Class->IsChildOf(StaticClass()) || !RegisterComponentWithWorld)
    {
        return nullptr;
    }
    UCreativeQuickbarComponent* const Component = NewObject<UCreativeQuickbarComponent>(reinterpret_cast<UObject*>(Controller), Class);
    if (Component)
    {
        Reflection::FParams Params(Component->FindFunction(FName(L"SetIsReplicated", FNAME_Find)), true);
        if (Params.Set(L"ShouldReplicate", true))
        {
            Params.Call(Component);
        }
        RegisterComponentWithWorld(Component, World, nullptr);
    }
    return Component;
#else
    return nullptr;
#endif
}

void UCreativeQuickbarComponent::RestoreStrippedServerFunctions()
{
#if WITH_SERVER_CODE
    UClass* ComponentClass = StaticClass();
    UFunction* Function = ComponentClass ? FindStaticFunction_ServerAddToQuickBar() : nullptr;
    if (!Function || !FindStaticFunction_ClientAddToQuickBarComplete())
    {
        return;
    }
    const std::vector<uintptr_t> Registers = Finder::StringRefs(L"RegisterComponentWithWorld: (%s) Already registered. Aborting.");
    RegisterComponentWithWorld = reinterpret_cast<decltype(RegisterComponentWithWorld)>(Registers.empty() ? 0 : Finder::FunctionStart(Registers.front()));
    Log::Info(L"Finder: UActorComponent::RegisterComponentWithWorld 0x{:X}", RegisterComponentWithWorld ? reinterpret_cast<uintptr_t>(RegisterComponentWithWorld) - Finder::ImageBase() : 0);
    // 9.40: execServerAddToQuickBar 0x1BDFCC0 calls slot 0x7B (+0x3D8), the shared empty function 0x36A620 in
    // UCreativeQuickbarComponent's vtable (0x46B6320); its _Validate (slot 0x7A) returns true.
    const int32_t Index = Finder::ImplementationIndex(Function);
    UObject* Default = Index >= 0 ? ComponentClass->GetDefaultObject(false) : nullptr;
    void** DefaultVTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    if (!DefaultVTable)
    {
        Log::Error(L"Finder: UCreativeQuickbarComponent::ServerAddToQuickBar_Implementation slot not found");
        return;
    }
    void* const Stub = DefaultVTable[Index];
    if (!Finder::IsStubFunction(reinterpret_cast<uintptr_t>(Stub)))
    {
        Log::Info(L"Finder: UCreativeQuickbarComponent::ServerAddToQuickBar_Implementation (slot 0x{:X}) is native in this build", Index);
        return;
    }
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(ComponentClass) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Stub)
        {
            Hooks::SwapVTable(L"UCreativeQuickbarComponent::ServerAddToQuickBar_Implementation", VTable, Index,
                reinterpret_cast<void*>(&ServerAddToQuickBar_ImplementationHK));
        }
    }
#endif
}
