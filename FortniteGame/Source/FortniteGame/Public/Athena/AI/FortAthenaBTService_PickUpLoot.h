#pragma once

#include "Reflection.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"

class UActorComponent;

// BT_Phoebe's "Executing...Pick Up Loot" service (11.00+). Its tick (CheckForLootInteraction, CL-9562734 0x125CF60)
// fills the bot controller's InteractContextInfo for the loot within 256 of the bot (a pickup, or a container) and sets
// AIEvaluator_Loot_InteractionExecutionStatus to ExecutionAllowed; BT_Phoebe_Loot's UFortAthenaBTTask_Interact then holds
// the interaction for the context's RequiredDuration (the pawn's search ability, a timer) and sets the status to
// ExecutionSuccess or ExecutionError as it finishes (0x1270080).
class UFortAthenaBTService_PickUpLoot : public UObject
{
    DefineUnrealClass(UFortAthenaBTService_PickUpLoot, FortniteGame)

public:
    DefineUProperty(FName, InteractionExecutionStatusName)

    // The observer OnBecomeRelevant (0x126C2B0) binds to the interaction status, with the bot's UBehaviorTreeComponent
    // as its payload. The build binds the shared `mov al, 1; ret` there, and nothing else in 11.00 or 12.41 opens a
    // container or takes a pickup for a bot, so the interaction never did anything: the server half of the observer is
    // compiled out (named as 21.40's UFortAthenaBTService_Interact observer of its status key; 21.40's PickUpLoot moved
    // looting into UAthenaAIServiceLoot). Restored: on ExecutionSuccess, the context's ReceivingActor is searched (a
    // container's IFortInteractInterface::ServerOnAttemptInteract, Core's ABuildingContainer::ServerOnAttemptInteract),
    // opened (a supply drop: its IFortInteractInterface::ServerOnAttemptInteract with the FInteractionType a player's
    // ServerAttemptInteract builds from the context) or given to the bot (AFortPickup::GivePickupTo with the bot
    // controller as the inventory owner). Returns EBlackboardNotificationResult::ContinueObserving, as the build's
    // does.
    uint8_t OnInteractionExecutionStatusChanged(UActorComponent* Blackboard, UObject* OwnerComp);
    // Points OnBecomeRelevant's lea of the stub at OnInteractionExecutionStatusChanged
    // (Natives::UFortAthenaBTService_PickUpLoot_InteractionStatusObserverLea).
    static void HookObserver();

private:
    // The delegate calls (Service->*Method)(const UBlackboardComponent&, FBlackboard::FKey, UBehaviorTreeComponent*).
    static uint8_t OnInteractionExecutionStatusChangedThunk(UFortAthenaBTService_PickUpLoot* This, UActorComponent* Blackboard, uint8_t ChangedKeyID, UObject* OwnerComp);
};
