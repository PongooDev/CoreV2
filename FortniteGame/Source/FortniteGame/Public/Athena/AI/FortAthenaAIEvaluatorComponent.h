#pragma once

#include "Components/ActorComponent.h"
#include "Reflection.h"

// 14.00+ (CL-14211474): keeps a bot's evaluators, which were AFortAthenaAIBotController::AIEvaluators before. A component of
// the bot's controller; its EndPlay (0x1E3AE80) calls each evaluator's OnDeInit.
class UFortAthenaAIEvaluatorComponent : public UActorComponent
{
    DefineUnrealClass(UFortAthenaAIEvaluatorComponent, FortniteGame)

public:
    DefineOptionalUProperty(TArray<UObject*>, AIEvaluators)

    static bool HasAIEvaluators() { return StaticClass() && Member_AIEvaluators.IsAvailable(); }
    static int32_t AIEvaluatorsOffset() { return Member_AIEvaluators.GetOffsetChecked(); }
};
