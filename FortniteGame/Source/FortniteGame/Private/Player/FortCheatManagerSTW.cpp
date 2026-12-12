#include "pch.h"
#include "Player/FortCheatManagerSTW.h"
#include "Logging/LogMacros.h"
#include "Player/FortCheatManager.h"
#include "Templates/Casts.h"
#include "Templates/Tuple.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCheatSTW, Log, All);

// Each cheat's body is empty in shipping builds (12.21's execs are shared: 0x2608F60 with the class's other int cheats,
// 0x61C300 with every parameterless exec, and step into the empty function). The bodies are the ones
// UFortCheatManager had before the split.

UFortCheatManager* UFortCheatManagerSTW::GetOuterUFortCheatManager() const
{
    return Cast<UFortCheatManager>(GetOuter());
}

void UFortCheatManagerSTW::GiveBluGlo(int32_t Amount)
{
    if (UFortCheatManager* CheatManager = GetOuterUFortCheatManager())
    {
        CheatManager->GiveBluGlo(Amount);
    }
}

void UFortCheatManagerSTW::GiveUsefulThings(int32_t NumOfUsefulThings)
{
    if (UFortCheatManager* CheatManager = GetOuterUFortCheatManager())
    {
        CheatManager->GiveUsefulThings(NumOfUsefulThings);
    }
}

void UFortCheatManagerSTW::GiveCheatInventory()
{
    if (UFortCheatManager* CheatManager = GetOuterUFortCheatManager())
    {
        CheatManager->GiveCheatInventory();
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

DEFINE_FUNCTION(UFortCheatManagerSTW::execGiveUsefulThings)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_NumOfUsefulThings);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManagerSTW*>(Context)->GiveUsefulThings(Z_Param_NumOfUsefulThings);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManagerSTW::execGiveCheatInventory)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManagerSTW*>(Context)->GiveCheatInventory();
    P_NATIVE_END;
}

void UFortCheatManagerSTW::HookNatives()
{
    // Each UFunction gets its own native: the execs are shared.
    for (const auto& [Function, Native, Name] : {
             MakeTuple(FindStaticFunction_GiveBluGlo(), &execGiveBluGlo, L"UFortCheatManagerSTW::GiveBluGlo"),
             MakeTuple(FindStaticFunction_GiveUsefulThings(), &execGiveUsefulThings, L"UFortCheatManagerSTW::GiveUsefulThings"),
             MakeTuple(FindStaticFunction_GiveCheatInventory(), &execGiveCheatInventory, L"UFortCheatManagerSTW::GiveCheatInventory"),
         })
    {
        if (Function)
        {
            Function->SetNativeFunc(Native);
            UE_LOG(LogFortCheatSTW, Log, TEXT("Hook %s: native"), Name);
        }
    }
}
