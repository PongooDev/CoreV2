#include "pch.h"
#include "Athena/AI/FortAthenaAIBotEvaluator_Loot.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Natives.h"

void UFortAthenaAIBotEvaluator_Loot::OnDeInit(UBehaviorTreeComponent* OwnerComp)
{
#if WITH_SERVER_CODE
    uint8_t* const Controller = reinterpret_cast<uint8_t*>(static_cast<AFortAthenaAIBotController*>(CachedBotController));
    if (!Controller || !Natives::TMulticastDelegate_RemoveDelegateInstance)
    {
        return;
    }
    for (int32_t Index = 0; Index < Natives::UFortAthenaAIBotEvaluator_Loot_NumControllerDelegates; ++Index)
    {
        const Natives::FEvaluatorControllerDelegate& Bound = Natives::UFortAthenaAIBotEvaluator_Loot_ControllerDelegates[Index];
        uint64_t& Handle = *reinterpret_cast<uint64_t*>(reinterpret_cast<uint8_t*>(this) + Bound.HandleOffset);
        if (Handle != 0)
        {
            Natives::TMulticastDelegate_RemoveDelegateInstance(Controller + Bound.DelegateOffset, Handle);
            Handle = 0;
        }
    }
#endif
}
