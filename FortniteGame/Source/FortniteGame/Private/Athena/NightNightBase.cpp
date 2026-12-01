#include "pch.h"
#include "Athena/NightNightBase.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "Log.h"
#include "Player/FortPlayerController.h"
#include "UObject/Class.h"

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
    Log::Info(L"The End: MakePreparationsForNightNight, the clients are told to prepare (bPrepareClient)");
#endif
}

void ANightNightBase::ReturnToNight()
{
#if WITH_SERVER_CODE
    // 🟡 Inferred: Epic's server sent its players on to the black hole here. The Blueprint's own way out of the event,
    // ReturnAllPlayersToMenu (the joiners past ActualPointOfNoReturn), calls ReturnToMainMenu on every controller
    // (UFortKismetLibrary::GetAllFortPlayerControllers); this does the same once, as the sequence ends, so every player
    // goes back to the lobby, where the backend's calendar has The End over.
    UWorld* World = Role == ROLE_Authority ? GetWorld() : nullptr;
    AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
    UFunction* ReturnToMainMenu = AFortPlayerController::FindStaticFunction_ReturnToMainMenu();
    if (!GameState || !ReturnToMainMenu)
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
    Log::Info(L"The End: ReturnToNight, {} players go back to the lobby", Controllers.Num());
    for (AFortPlayerController* Controller : Controllers)
    {
        Controller->ProcessEvent(ReturnToMainMenu, nullptr);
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
    Log::Info(L"Hook ANightNightBase::MakePreparationsForNightNight: {}, ReturnToNight: {} (the build's exec 0x{:X})",
        Prepare->GetNativeFunc() == &execMakePreparationsForNightNight ? L"native" : L"the build's",
        Return->GetNativeFunc() == &execReturnToNight ? L"native" : L"the build's", Exec);
}
