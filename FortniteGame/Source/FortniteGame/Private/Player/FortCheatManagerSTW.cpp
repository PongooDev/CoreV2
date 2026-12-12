#include "pch.h"
#include "Player/FortCheatManagerSTW.h"
#include "Logging/LogMacros.h"
#include "Player/FortCheatManager.h"
#include "Templates/Casts.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCheatSTW, Log, All);

UFortCheatManager* UFortCheatManagerSTW::GetOuterUFortCheatManager() const
{
    return Cast<UFortCheatManager>(GetOuter());
}

void UFortCheatManagerSTW::GiveBluGlo(int32_t Amount)
{
    // Empty in shipping builds (12.21's exec 0x2608F60 is shared with GiveUsefulThings, ChangeHeroClass and other int
    // cheats, and calls the empty function). The body is the one UFortCheatManager::GiveBluGlo had before the split.
    if (UFortCheatManager* CheatManager = GetOuterUFortCheatManager())
    {
        CheatManager->GiveBluGlo(Amount);
    }
}

DEFINE_FUNCTION(UFortCheatManagerSTW::execGiveBluGlo)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_Amount);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManagerSTW*>(Context)->GiveBluGlo(Z_Param_Amount);
    P_NATIVE_END;
}

void UFortCheatManagerSTW::HookNatives()
{
    // Only this UFunction gets Core's native: its exec is shared with the class's other int cheats.
    if (UFunction* Function = FindStaticFunction_GiveBluGlo())
    {
        Function->SetNativeFunc(&execGiveBluGlo);
        UE_LOG(LogFortCheatSTW, Log, TEXT("Hook UFortCheatManagerSTW::GiveBluGlo: native"));
    }
}
