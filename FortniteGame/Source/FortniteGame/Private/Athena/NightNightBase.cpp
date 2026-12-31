#include "pch.h"
#include "Athena/NightNightBase.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortRuntimeOptions.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "Log.h"
#include "Player/FortPlayerController.h"
#include "UObject/Class.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

void ANightNightBase::MakePreparationsForNightNight()
{
#if WITH_SERVER_CODE
    // 🟡 Inferred from the class alone (no build has the body): the server's side is the replicated flag its RepNotify
    // reacts to. Nothing on 10.40's client reads it (OnRep_PrepareClient is empty there too).
    if (Role != ROLE_Authority || !Member_bPrepareClient.IsAvailable() || bPrepareClient)
    {
        return;
    }
    bPrepareClient = true;
    UE_LOG(LogFort, Log, TEXT("The End: MakePreparationsForNightNight, the clients are told to prepare (bPrepareClient)"));
#endif
}

void ANightNightBase::ReturnToNight()
{
#if WITH_SERVER_CODE
    // 🟡 Inferred (no build has the body): Epic's server sent its players to the black hole here. 10.40's client goes
    // there on AFortPlayerControllerAthena::ClientReportPhaseFound("NoBernieNo") (0x1233280), a client RPC nothing in the
    // exe sends (its thunk was dropped with its server-side caller). Core-Backend's DefaultRuntimeOptions hotfix sets
    // RockyRidgeFlags to something else while its admin has the black hole off; then the players go back to the lobby,
    // as the Blueprint's own ReturnAllPlayersToMenu does for the joiners past ActualPointOfNoReturn.
    UWorld* World = Role == ROLE_Authority ? GetWorld() : nullptr;
    AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
    if (!GameState)
    {
        return;
    }
    const FString NightNightPhase(L"NoBernieNo");
    const UFortRuntimeOptions* Options = UFortRuntimeOptions::HasRockyRidgeFlags() ? UFortRuntimeOptions::Get() : nullptr;
    const bool bToTheNight = AFortPlayerControllerAthena::FindStaticFunction_ClientReportPhaseFound()
        && (!Options || Options->RockyRidgeFlags == NightNightPhase);
    UFunction* ReturnToMainMenu = AFortPlayerController::FindStaticFunction_ReturnToMainMenu();
    if (!bToTheNight && !ReturnToMainMenu)
    {
        return;
    }
    TArray<AFortPlayerController*> Controllers;
    for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        if (AFortPlayerController* Controller = PlayerState ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(PlayerState->GetOwner())) : nullptr)
        {
            Controllers.Add(Controller);
        }
    }
    UE_LOG(LogFort, Log, TEXT("The End: ReturnToNight, %d players go %s"), Controllers.Num(), bToTheNight ? L"to the black hole (ClientReportPhaseFound NoBernieNo)"
        : L"back to the lobby (the backend has the black hole off)");
    for (AFortPlayerController* Controller : Controllers)
    {
        AFortPlayerControllerAthena* Athena = bToTheNight ? Cast<AFortPlayerControllerAthena>(Controller) : nullptr;
        if (Athena)
        {
            Athena->ClientReportPhaseFound(NightNightPhase);
        }
        else if (ReturnToMainMenu)
        {
            Controller->ProcessEvent(ReturnToMainMenu, nullptr);
        }
    }
#endif
}

DEFINE_FUNCTION(ANightNightBase::execMakePreparationsForNightNight)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ANightNightBase*>(Context)->MakePreparationsForNightNight();
    P_NATIVE_END;
}

DEFINE_FUNCTION(ANightNightBase::execReturnToNight)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ANightNightBase*>(Context)->ReturnToNight();
    P_NATIVE_END;
}

void ANightNightBase::HookNatives()
{
    // 10.40 only: no other build has the class.
    UFunction* Prepare = FindStaticFunction_MakePreparationsForNightNight();
    UFunction* Return = FindStaticFunction_ReturnToNight();
    if (!Prepare || !Return)
    {
        return;
    }
    // Stripped when the exec's first call or tail jump goes to an empty function.
    auto IsStripped = [](UFunction* Function)
    {
        if (Finder::ExecHasNoBody(Function))
        {
            return true;
        }
        const uintptr_t Exec = reinterpret_cast<uintptr_t>(Function->GetNativeFunc());
        for (uintptr_t Site = Exec; Exec && Site < Exec + 0x40; ++Site)
        {
            const uint8_t Opcode = *reinterpret_cast<const uint8_t*>(Site);
            if (Opcode == 0xE8 || Opcode == 0xE9)
            {
                const uintptr_t Target = Finder::RelativeTarget(Site, 1, 5);
                if (Finder::FunctionStart(Target) == Target || Finder::IsStubFunction(Target))
                {
                    return Finder::IsStubFunction(Target);
                }
            }
        }
        return false;
    };
    const uintptr_t Exec = reinterpret_cast<uintptr_t>(Prepare->GetNativeFunc()) - Finder::ImageBase();
    if (IsStripped(Prepare))
    {
        Prepare->SetNativeFunc(&execMakePreparationsForNightNight);
    }
    if (IsStripped(Return))
    {
        Return->SetNativeFunc(&execReturnToNight);
    }
    UE_LOG(LogFort, Log, TEXT("Hook ANightNightBase::MakePreparationsForNightNight: %s, ReturnToNight: %s (the build's exec 0x%llX)"),
        Prepare->GetNativeFunc() == &execMakePreparationsForNightNight ? L"native" : L"the build's",
        Return->GetNativeFunc() == &execReturnToNight ? L"native" : L"the build's", Exec);
}
