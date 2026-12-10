#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_Mash.h"
#include "AI/FortAIEncounterInfo.h"
#include "Finder.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Pawns/FortAIPawn.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

DEFINE_LOG_CATEGORY_STATIC(LogMashMutator, Log, All);

void AFortAthenaMutator_Mash::HandleAISpawned(UFortAIEncounterInfo* Encounter, AFortAIPawn* SpawnedEnemy)
{
    HandleAISpawnedOG(this, Encounter, SpawnedEnemy);
#if WITH_SERVER_CODE
    // 🟡 Best guess, after AFortAthenaMutator_Encounter's handler of the same name and parameters, which the build strips whole
    // and whose only data is such a group. The last phase's boss has a handler of its own and drops its own loot.
    if (Role != ROLE_Authority || !SpawnedEnemy)
    {
        return;
    }
    const FName TierGroup = CurrentLootTierGroupOverride;
    SpawnedEnemy->SetLootTierGroupOverride(TierGroup);
    static FName LoggedTierGroup;
    if (LoggedTierGroup != TierGroup)
    {
        LoggedTierGroup = TierGroup;
        UE_LOG(LogMashMutator, Log, TEXT("HandleAISpawned: from %s on the enemies drop from %s"), *SpawnedEnemy->GetName(), TierGroup.IsNone() ? TEXT("their own loot tier groups") : *TierGroup.ToString());
    }
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_Mash::execHandleAISpawned)
{
    P_GET_OBJECT(UFortAIEncounterInfo, Z_Param_Encounter);
    P_GET_OBJECT(AFortAIPawn, Z_Param_SpawnedEnemy);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Mash*>(Context)->HandleAISpawned(Z_Param_Encounter, Z_Param_SpawnedEnemy);
    P_NATIVE_END;
}

void AFortAthenaMutator_Mash::HookNatives()
{
#if WITH_SERVER_CODE
    UFunction* const Function = StaticClass() && Member_CurrentLootTierGroupOverride.IsAvailable() ? FindStaticFunction_HandleAISpawned() : nullptr;
    uint8_t* const NativeCall = Function ? Finder::ImplementationCall(Function) : nullptr;
    const uintptr_t Native = NativeCall ? Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5) : 0;
    if (!Native || Finder::IsStubFunction(Native))
    {
        if (Function)
        {
            UE_LOG(LogFort, Error, TEXT("Horde Rush: AFortAthenaMutator_Mash::HandleAISpawned's body not found, the enemies drop from their own loot tier groups"));
        }
        return;
    }
    HandleAISpawnedOG = reinterpret_cast<decltype(HandleAISpawnedOG)>(Native);
    Function->SetNativeFunc(&execHandleAISpawned);
    UE_LOG(LogFort, Log, TEXT("Hook AFortAthenaMutator_Mash::HandleAISpawned: native (the build's 0x%llX, then the area's loot tier group)"), Native - Finder::ImageBase());
#endif
}
