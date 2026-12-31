#include "pch.h"
#include "Player/FortCheatManager_Quests.h"
#include "Logging/LogMacros.h"
#include "Player/FortCheatManager.h"
#include "Templates/Casts.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCheatQuests, Log, All);

UFortCheatManager* UFortCheatManager_Quests::GetOuterUFortCheatManager() const
{
    return Cast<UFortCheatManager>(GetOuter());
}

void UFortCheatManager_Quests::TeleportToBountyTarget()
{
    if (UFortCheatManager* const CheatManager = GetOuterUFortCheatManager())
    {
        CheatManager->TeleportToBountyTarget();
    }
}

DEFINE_FUNCTION(UFortCheatManager_Quests::execTeleportToBountyTarget)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager_Quests*>(Context)->TeleportToBountyTarget();
    P_NATIVE_END;
}

void UFortCheatManager_Quests::HookNatives()
{
    // Its exec is every empty parameterless one's (15.21 0xABCFE0).
    if (UFunction* const Function = FindStaticFunction_TeleportToBountyTarget())
    {
        Function->SetNativeFunc(&execTeleportToBountyTarget);
        UE_LOG(LogFortCheatQuests, Log, TEXT("Hook UFortCheatManager_Quests::TeleportToBountyTarget: native"));
    }
}
