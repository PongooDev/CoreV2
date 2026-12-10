#pragma once

#include "Reflection.h"
#include "UObject/Object.h"

class AFortAthenaAIBotController;
class UBehaviorTreeComponent;

// From 11.00: a Phoebe bot's evaluators (kept in AFortAthenaAIBotController::AIEvaluators).
class UFortAthenaAIBotEvaluator : public UObject
{
    DefineUnrealClass(UFortAthenaAIBotEvaluator, FortniteGame)

public:
    DefineOptionalUProperty(AFortAthenaAIBotController*, CachedBotController)
};

class UFortAthenaAIBotEvaluator_Loot : public UFortAthenaAIBotEvaluator
{
    DefineUnrealClass(UFortAthenaAIBotEvaluator_Loot, FortniteGame)

public:
    // 21.40's virtual (the slot after OnInit). 12.10 (CL-11883027) has the shared empty function there (Loot vtable
    // 0x5B1B148 slot 77): the evaluator lets go of its controller's two inventory delegates only in BeginDestroy
    // (0x17441D0: OnInventoryRemoveItemDelegateHandle +0x2C8 from CachedBotController+0x530,
    // OnInventoryChangeItemCountDelegateHandle +0x2D0 from +0x518, through TMulticastDelegate::Remove 0x605F00), which
    // reads CachedBotController unchecked. #1045: a 12.10 match crashed in the purge reading null+0x538 with that pointer
    // null: the collector clears a reachable object's reference to a destroyed actor, and the bot manager's
    // PerformDeadBotsCleanup destroys dead bots' controllers. What kept the evaluator past its controller isn't known.
    // Restored from BeginDestroy's own removals (Natives::UFortAthenaAIBotEvaluator_Loot_ControllerDelegates): each handle
    // is removed from the controller's delegate and reset, and BeginDestroy then skips it. Run as the controller is
    // destroyed (AFortAthenaAIBotController::HandleDestroyed).
    void OnDeInit(UBehaviorTreeComponent* OwnerComp);
};
