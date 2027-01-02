#include "pch.h"
#include "Athena/AI/FortAthenaAISpawnerDataComponent_AIBotAffiliation.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Finder.h"
#include "GameFramework/Pawn.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#if WITH_SERVER_CODE
#include "FortAthenaMutator_Daybreak.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogAthenaBots, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogAthenaBots)

// The manager's team step (21.40's UAthenaAIServicePlayerBots::AssignTeamAndSquad): SquadId null lets the playlist pick.
static void (*AssignTeamAndSquadNative)(UFortServerBotManagerAthena* Manager, AFortAthenaAIBotController* BotController, const uint8_t* SquadId) = nullptr;

void UFortAthenaAISpawnerDataComponent_AIBotAffiliation::AssignTeamAndSquad(UFortAthenaAISpawnerDataComponent_AIBotAffiliation* This, APawn* Pawn, AFortAthenaAIBotController* BotController)
{
#if WITH_SERVER_CODE
    // 15.50 (CL-15526472 0x223FFC7): the manager, GetSquadID (a Blueprint event), then the step.
    UFortServerBotManagerAthena* const Manager = UFortServerBotManagerAthena::GetServerBotManagerForAffiliation(reinterpret_cast<UObject*>(Pawn));
    if (!Manager)
    {
        UE_LOG(LogAthenaBots, Warning, TEXT("UFortAthenaAISpawnerDataComponent_AIBotAffiliation::OnSpawned Fail to set Affiliation for Pawn=%s Controller=%s as no UFortServerBotManagerAthena found!"),
            *reinterpret_cast<UObject*>(Pawn)->GetName(), *reinterpret_cast<UObject*>(BotController)->GetName());
        return;
    }
    Reflection::FParams Params(This->FindFunction(FName(L"GetSquadID", FNAME_Find)), true);
    const bool bHasSquad = Params.Call(This) && Params.Take<bool>(L"ReturnValue");
    // An int32 out parameter (21.40 0x15323DF40 GetSquadID(int&)), the step takes a byte. 16.00: only the Battle Lab Bot Grenades answer (50).
    const uint8_t SquadId = bHasSquad ? static_cast<uint8_t>(Params.Take<int32_t>(L"OutSquadId")) : 0;
    AssignTeamAndSquadNative(Manager, BotController, bHasSquad ? &SquadId : nullptr);
    if (AFortAthenaMutator_Daybreak* const Daybreak = AFortAthenaMutator_Daybreak::GetCurrent())
    {
        Daybreak->HandlePlayerBotSpawned(BotController);
    }
#endif
}

void UFortAthenaAISpawnerDataComponent_AIBotAffiliation::HookOnSpawned()
{
#if WITH_SERVER_CODE
    if (!StaticClass() || !Member_bIsAnAthenaGameParticipant.IsAvailable())
    {
        return;
    }
    uint8_t* Return = nullptr;
    uintptr_t Step = 0;
    bool bComponentInR14 = false;
    uint8_t* const Site = Finder::AIBotAffiliationTeamStep(static_cast<int32_t>(Member_bIsAnAthenaGameParticipant.GetOffsetChecked()), Return, Step, bComponentInR14);
    if (!Site)
    {
        return;
    }
    AssignTeamAndSquadNative = reinterpret_cast<decltype(AssignTeamAndSquadNative)>(Step);
    // mov rcx, rsi (16.10: r14); mov rdx, rdi; mov r8, rbx.
    const uint8_t Arguments[9] = { static_cast<uint8_t>(bComponentInR14 ? 0x49 : 0x48), 0x8B, 0xCE, 0x48, 0x8B, 0xD7, 0x4C, 0x8B, 0xC3 };
    Hooks::InsertCall(L"UFortAthenaAISpawnerDataComponent_AIBotAffiliation::OnSpawned's team step", Site, Arguments, sizeof(Arguments), reinterpret_cast<void*>(&AssignTeamAndSquad), Return);
#endif
}
