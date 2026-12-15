#include "pch.h"
#include "Creative/FortControllerComponent_Portal.h"
#include "Creative/FortPortalComponent.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortControllerComponent_Portal, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortControllerComponent_Portal)

// Best guess (12.10 and 12.21 compile it out; 21.40 keeps only the name): a player's code from the device's code entry
// (Creative_SetPortal_UI) goes to the device's portal component when the portal's own CanSetLinkCode allows it (the
// same check the code entry shows), which looks it up and sets the replicated link.
void UFortControllerComponent_Portal::ServerSetPortalLinkCode_Implementation(UFortPortalComponent* PortalComponent, const FString& LinkCode)
{
#if WITH_SERVER_CODE
    if (!PortalComponent || !PortalComponent->IsA(UFortPortalComponent::StaticClass()) || !PortalComponent->GetOwner())
    {
        return;
    }
    if (!PortalComponent->CanSetLinkCode())
    {
        UE_LOG(LogFortControllerComponent_Portal, Log, TEXT("Creative: %s's island code is locked; %s isn't set"), *PortalComponent->GetOwner()->GetName(), *LinkCode);
        return;
    }
    PortalComponent->ServerSetLinkCode(LinkCode);
#endif
}

void UFortControllerComponent_Portal::ServerSetPortalLinkCode_ImplementationHK(UFortControllerComponent_Portal* This, UFortPortalComponent* PortalComponent, const FString& LinkCode)
{
    This->ServerSetPortalLinkCode_Implementation(PortalComponent, LinkCode);
}

void UFortControllerComponent_Portal::HookVTables()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked)
    {
        return;
    }
    bHooked = true;
    // 12.21 (CL-12353830): execServerSetPortalLinkCode 0x27391C0 calls _Validate (slot 0x87, returns true) and
    // _Implementation (slot 0x88, the shared empty function) of UFortControllerComponent_Portal's vtable 0x5D10708;
    // 12.10 the same at 0x84/0x85. Only where UFortPortalComponent::HookNatives restored the link lookup it calls.
    UClass* const ComponentClass = StaticClass();
    UFunction* const Function = ComponentClass && UFortPortalComponent::StaticClass() ? FindStaticFunction_ServerSetPortalLinkCode() : nullptr;
    UFunction* const SetLinkCode = Function ? UFortPortalComponent::FindStaticFunction_ServerSetLinkCode() : nullptr;
    if (!SetLinkCode || SetLinkCode->GetNativeFunc() != &UFortPortalComponent::execServerSetLinkCode)
    {
        return;
    }
    UObject* const ComponentDefault = ComponentClass->GetDefaultObject(false);
    const int32_t Index = ComponentDefault ? Finder::ImplementationIndex(Function) : -1;
    void* const Stripped = Index >= 0 ? (*reinterpret_cast<void***>(ComponentDefault))[Index] : nullptr;
    if (!Stripped || !Finder::IsStubFunction(reinterpret_cast<uintptr_t>(Stripped)))
    {
        UE_LOG(LogFortControllerComponent_Portal, Log, TEXT("Finder: UFortControllerComponent_Portal::ServerSetPortalLinkCode_Implementation (slot 0x%X) has the build's own body, or isn't found"), Index);
        return;
    }
    int32_t Restored = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* const Class = *It;
        UObject* const ClassDefault = Class->IsChildOf(ComponentClass) ? Class->GetDefaultObject(false) : nullptr;
        void** const VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Stripped)
        {
            Restored += Hooks::SwapVTable(L"UFortControllerComponent_Portal::ServerSetPortalLinkCode_Implementation", VTable, Index,
                reinterpret_cast<void*>(&ServerSetPortalLinkCode_ImplementationHK)) ? 1 : 0;
        }
    }
    UE_LOG(LogFortControllerComponent_Portal, Log, TEXT("Finder: UFortControllerComponent_Portal::ServerSetPortalLinkCode_Implementation (slot 0x%X) is stripped, restored in %d classes"), Index, Restored);
#endif
}
