#pragma once

#include "Reflection.h"
#include "UObject/Object.h"

class AActor;
class AFortPickup;
class AFortPlayerController;
class UCraftingObjectComponent;
class UFortControllerComponent_CraftingNetworkEvents;

// 16.00: the crafting tab's requests. The build's own (0x34E3D70 and beside) only send a client's to the server, so these are
// the server's side of them. No build has it: 21.40's component has CancelCrafting and ClaimCraftingResults, which name the
// calls; the checks of what the client asks for are Core's.
class UCraftingLibrary : public UObject
{
    DefineUnrealClass(UCraftingLibrary, CraftingRuntime)
    DefineUFunction(GetKnownCraftingFormulas)
    DefineUFunction(CanCraftFormula)
    DefineUFunction(CanCraftFormulaWithAdditionalItems)

public:
    static bool IsAvailable();

    static void StartCrafting(AFortPlayerController* Instigator, AActor* CraftingObject, const FName& CraftingFormulaRow);
    static void PickupItemAndStartCrafting(AFortPlayerController* Instigator, AActor* CraftingObject, AFortPickup* Pickup, const FName& CraftingFormulaRow);
    static void CancelCrafting(AFortPlayerController* Instigator, AActor* CraftingObject);
    static void ClaimCraftingResults(AFortPlayerController* Instigator, AActor* CraftingObject);
    static void ReportCraftingSuccess(AFortPlayerController* Instigator, AActor* CraftingObject);

    static UCraftingObjectComponent* GetCraftingObjectComponent(const AActor* CraftingObject);
    static UFortControllerComponent_CraftingNetworkEvents* GetCraftingNetworkEventsComponent(const AFortPlayerController* PlayerController);
};
