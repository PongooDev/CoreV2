#pragma once

#include "Athena/AI/FortAthenaAIBotController.h"
#include "GameplayEffect.h"
#include "Reflection.h"

class AFortPlayerStateAthena;

// Mando's Bounty's hunters and the Mandalorian (15.30, BP_VendettaHunterAIBotController), who are no participants of the match.
class AVendettaHunterAIBotController : public AFortAthenaAIBotController
{
    DefineUnrealClass(AVendettaHunterAIBotController, VendettaRuntime)

public:
    DefineUStructProperty(FScalableFloat, bHostileTowardTargetSquad)
    DefineUProperty(float, UpdateBountyTargetInterval)

    // Core's: who the hunter is after. The class's IsAggressivePlayStyle (15.30 slot 0x106, 0xFC6270: it goes after a target it
    // doesn't see only when that is its bounty) reads it, nothing writes it.
    void SetBountyTarget(AFortPlayerStateAthena* NewTarget);

    // The hunter learns where its target is. Best guess at what UpdateBountyTargetInterval (5 s) was for: the target (and its squad,
    // bHostileTowardTargetSquad) is hostile, and a stimulus, which the hunter's intact targeting takes up.
    void UpdateBountyTarget();

private:
    TWeakObjectPtr<AFortPlayerStateAthena>* GetBountyTarget();
};
