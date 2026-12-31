#pragma once

#include "Player/FortControllerComponent_Aircraft.h"

class AActor;
class AFortPickup;
struct FGameplayTagContainer;

// 16.00: the crafting tab's requests to the server. Each _Implementation calls UCraftingLibrary's function of its name, which
// has no server side in the build.
class UFortControllerComponent_CraftingNetworkEvents : public UFortControllerComponent
{
    DefineUnrealClass(UFortControllerComponent_CraftingNetworkEvents, CraftingRuntime)
    DefineUFunction(ServerStartCrafting)
    DefineUFunction(ServerPickupItemAndStartCrafting)
    DefineUFunction(ServerCancelCrafting)
    DefineUFunction(ServerClaimCraftingResults)
    DefineUFunction(ClientNotifyCraftingFailed)
    DefineUFunction(ClientNotifyCraftingSuccess)

public:
    void ServerStartCrafting_Implementation(AActor* CraftingObject, const FName& CraftingFormulaName);
    void ServerPickupItemAndStartCrafting_Implementation(AActor* CraftingObject, AFortPickup* Pickup, const FName& CraftingFormulaName);
    void ServerCancelCrafting_Implementation(AActor* CraftingObject);
    void ServerClaimCraftingResults_Implementation(AActor* CraftingObject);
    void ClientNotifyCraftingFailed(AActor* CraftingObject, const FGameplayTagContainer& FailedReason);
    void ClientNotifyCraftingSuccess(AActor* CraftingObject, const FName& FormulaRowName);

    // After UCraftingObjectComponent::HookCallSites, which finds what the requests call.
    static void HookVTables();

private:
    static void ServerStartCrafting_ImplementationHK(UFortControllerComponent_CraftingNetworkEvents* This, AActor* CraftingObject, const FName& CraftingFormulaName);
    static void ServerPickupItemAndStartCrafting_ImplementationHK(UFortControllerComponent_CraftingNetworkEvents* This, AActor* CraftingObject, AFortPickup* Pickup, const FName& CraftingFormulaName);
    static void ServerCancelCrafting_ImplementationHK(UFortControllerComponent_CraftingNetworkEvents* This, AActor* CraftingObject);
    static void ServerClaimCraftingResults_ImplementationHK(UFortControllerComponent_CraftingNetworkEvents* This, AActor* CraftingObject);
};
