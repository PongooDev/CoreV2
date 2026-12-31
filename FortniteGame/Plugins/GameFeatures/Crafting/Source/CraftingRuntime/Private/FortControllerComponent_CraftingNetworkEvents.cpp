#include "pch.h"
#include "FortControllerComponent_CraftingNetworkEvents.h"
#include "CraftingLibrary.h"
#include "CraftingObjectComponent.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "Hooks.h"
#include "Items/FortPickup.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/UObjectIterator.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCrafting, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortCrafting)

static AFortPlayerController* PlayerControllerOf(const UFortControllerComponent_CraftingNetworkEvents* Component)
{
    return Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Component->GetOwner()));
}

void UFortControllerComponent_CraftingNetworkEvents::ServerStartCrafting_Implementation(AActor* CraftingObject, const FName& CraftingFormulaName)
{
    UCraftingLibrary::StartCrafting(PlayerControllerOf(this), CraftingObject, CraftingFormulaName);
}

void UFortControllerComponent_CraftingNetworkEvents::ServerPickupItemAndStartCrafting_Implementation(AActor* CraftingObject, AFortPickup* Pickup, const FName& CraftingFormulaName)
{
    UCraftingLibrary::PickupItemAndStartCrafting(PlayerControllerOf(this), CraftingObject, Pickup, CraftingFormulaName);
}

void UFortControllerComponent_CraftingNetworkEvents::ServerCancelCrafting_Implementation(AActor* CraftingObject)
{
    UCraftingLibrary::CancelCrafting(PlayerControllerOf(this), CraftingObject);
}

void UFortControllerComponent_CraftingNetworkEvents::ServerClaimCraftingResults_Implementation(AActor* CraftingObject)
{
    UCraftingLibrary::ClaimCraftingResults(PlayerControllerOf(this), CraftingObject);
}

void UFortControllerComponent_CraftingNetworkEvents::ClientNotifyCraftingFailed(AActor* CraftingObject, const FGameplayTagContainer& FailedReason)
{
    Reflection::FParams Params(StaticFunction_ClientNotifyCraftingFailed(), true);
    if (Params.Set(L"CraftingObject", CraftingObject) && Params.CopyStruct(L"FailedReason", &FailedReason))
    {
        Params.Call(this);
    }
}

void UFortControllerComponent_CraftingNetworkEvents::ClientNotifyCraftingSuccess(AActor* CraftingObject, const FName& FormulaRowName)
{
    Reflection::FParams Params(StaticFunction_ClientNotifyCraftingSuccess());
    if (Params.Set(L"CraftingObject", CraftingObject) && Params.Set(L"FormulaRowName", FormulaRowName))
    {
        Params.Call(this);
    }
}

void UFortControllerComponent_CraftingNetworkEvents::ServerStartCrafting_ImplementationHK(UFortControllerComponent_CraftingNetworkEvents* This, AActor* CraftingObject, const FName& CraftingFormulaName)
{
    This->ServerStartCrafting_Implementation(CraftingObject, CraftingFormulaName);
}

void UFortControllerComponent_CraftingNetworkEvents::ServerPickupItemAndStartCrafting_ImplementationHK(UFortControllerComponent_CraftingNetworkEvents* This, AActor* CraftingObject, AFortPickup* Pickup, const FName& CraftingFormulaName)
{
    This->ServerPickupItemAndStartCrafting_Implementation(CraftingObject, Pickup, CraftingFormulaName);
}

void UFortControllerComponent_CraftingNetworkEvents::ServerCancelCrafting_ImplementationHK(UFortControllerComponent_CraftingNetworkEvents* This, AActor* CraftingObject)
{
    This->ServerCancelCrafting_Implementation(CraftingObject);
}

void UFortControllerComponent_CraftingNetworkEvents::ServerClaimCraftingResults_ImplementationHK(UFortControllerComponent_CraftingNetworkEvents* This, AActor* CraftingObject)
{
    This->ServerClaimCraftingResults_Implementation(CraftingObject);
}

void UFortControllerComponent_CraftingNetworkEvents::HookVTables()
{
#if WITH_SERVER_CODE
    // Two requests keep the build's own body: ServerEjectItems, whose 21.40 body drops the crafting object's whole inventory
    // (16.00's crafting objects are the players themselves), and ServerReportCraftingSuccess, a client's word for a success
    // the server reports itself.
    UClass* const Class = StaticClass();
    UObject* const Default = Class && UCraftingObjectComponent::IsAvailable() && UCraftingLibrary::IsAvailable() ? Class->GetDefaultObject(false) : nullptr;
    if (!Default)
    {
        return;
    }
    struct FRequest
    {
        const wchar_t* Name;
        UFunction* Function;
        void* Replacement;
        int32_t Index = -1;
        void* Own = nullptr;
    };
    FRequest Requests[] =
    {
        { L"UFortControllerComponent_CraftingNetworkEvents::ServerStartCrafting_Implementation", FindStaticFunction_ServerStartCrafting(), reinterpret_cast<void*>(&ServerStartCrafting_ImplementationHK) },
        { L"UFortControllerComponent_CraftingNetworkEvents::ServerPickupItemAndStartCrafting_Implementation", FindStaticFunction_ServerPickupItemAndStartCrafting(), reinterpret_cast<void*>(&ServerPickupItemAndStartCrafting_ImplementationHK) },
        { L"UFortControllerComponent_CraftingNetworkEvents::ServerCancelCrafting_Implementation", FindStaticFunction_ServerCancelCrafting(), reinterpret_cast<void*>(&ServerCancelCrafting_ImplementationHK) },
        { L"UFortControllerComponent_CraftingNetworkEvents::ServerClaimCraftingResults_Implementation", FindStaticFunction_ServerClaimCraftingResults(), reinterpret_cast<void*>(&ServerClaimCraftingResults_ImplementationHK) },
    };
    void** const DefaultVTable = *reinterpret_cast<void***>(Default);
    for (FRequest& Request : Requests)
    {
        Request.Index = Request.Function ? Finder::ImplementationIndex(Request.Function) : -1;
        if (Request.Index < 0)
        {
            UE_LOG(LogFortCrafting, Error, TEXT("Finder: %s has no slot, crafting stays off"), Request.Name);
            return;
        }
        Request.Own = DefaultVTable[Request.Index];
    }
    int32_t Restored = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UObject* const ClassDefault = It->IsChildOf(Class) ? It->GetDefaultObject(false) : nullptr;
        void** const VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        for (const FRequest& Request : Requests)
        {
            if (VTable && VTable[Request.Index] == Request.Own)
            {
                Restored += Hooks::SwapVTable(Request.Name, VTable, Request.Index, Request.Replacement) ? 1 : 0;
            }
        }
    }
    UE_LOG(LogFortCrafting, Log, TEXT("Finder: the crafting requests' server side: slots 0x%X, 0x%X, 0x%X, 0x%X, %d restored"),
        Requests[0].Index, Requests[1].Index, Requests[2].Index, Requests[3].Index, Restored);
#endif
}
