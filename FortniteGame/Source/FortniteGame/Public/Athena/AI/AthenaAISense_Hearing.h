#pragma once

#include "Perception/AISense_Hearing.h"

// From 5.40, the hearing of Battle Royale's AI: the sense UAthenaAIPerceptionManager's footstep noises go to. Its Update
// (UAISense::Update's slot; 9.30 CL-7095426 0x1030940, "STAT_AI_Deimos_Hearing") takes each queued noise to the AI the
// world's AAthenaAIDirector has near it.
class UAthenaAISense_Hearing : public UAISense_Hearing
{
    DefineUnrealClass(UAthenaAISense_Hearing, FortniteGame)

public:
    // Points Update's stripped AFortAIDirector::GetCurrent call at Core's; on 16.00, whose Update only empties the queue,
    // puts Core's in its place.
    static void HookCallSites();

    float Update();
};
