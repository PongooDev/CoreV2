#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_Crucible.h"
#include "Athena/AI/AthenaNavSystem.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/FortGameModeAthena.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "Hooks.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "Natives.h"
#include "Player/FortPlayerState.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

#include <cwchar>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

static bool bLoggedFirstControlType = false;

void AFortAthenaMutator_Crucible::DetermineControlType()
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || PlayerControllerOffset <= 0)
    {
        return;
    }
    const FWeakObjectPtr& PlayerController = *reinterpret_cast<const FWeakObjectPtr*>(reinterpret_cast<const uint8_t*>(this) + PlayerControllerOffset);
    AController* Controller = Cast<AController>(PlayerController.Get());
    AFortPlayerState* PlayerState = Controller ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
    if (!PlayerState)
    {
        return;
    }
    // 🟡 Inferred: RegisterParticipant (10.40 0x12DF7A0, 11.00 CL-9562734 0x1426E70) has no caller left but its exec,
    // so the run had no participant: UploadStats (from TriggerCourseFinish) sent nothing and the best times were never
    // retrieved (Core-Backend #481). It stores the controller and its player state's unique id, then retrieves the
    // participant's 18 crucible_* stats; it returns at once without a unique id or once a participant is set. This timer
    // is the one that waits on the joined player, so it registers them here.
    if (UFunction* const Register = FindStaticFunction_RegisterParticipant())
    {
        Reflection::FParams Params(Register);
        Params.Set(L"AthenaPC", reinterpret_cast<UObject*>(Controller));
        Params.Call(this);
    }
    // 🟡 Inferred (21.40 keeps only DetermineControlTypeTimerHandle): the mapping is the build's own, from
    // GetCurrentControlState's client branch (11.00 0x141C620): AND or IOS is Touch, XBL, PSN or SWT Gamepad, any other
    // platform (WIN, MAC, none) KBM, each compared case-insensitively.
    const FString Platform = PlayerState->Platform;
    const auto IsPlatform = [&Platform](const wchar_t* Code) { return _wcsicmp(*Platform, Code) == 0; };
    EFortCrucibleControlType ControlType = EFortCrucibleControlType::GetKBM();
    if (IsPlatform(L"AND") || IsPlatform(L"IOS"))
    {
        ControlType = EFortCrucibleControlType::GetTouch();
    }
    else if (IsPlatform(L"XBL") || IsPlatform(L"PSN") || IsPlatform(L"SWT"))
    {
        ControlType = EFortCrucibleControlType::GetGamepad();
    }
    if (static_cast<uint8_t>(CurrentControlType) == static_cast<uint8_t>(ControlType))
    {
        return;
    }
    CurrentControlType = ControlType;
    ForceNetUpdate();
    if (!bLoggedFirstControlType)
    {
        bLoggedFirstControlType = true;
        UE_LOG(LogFort, Log, TEXT("The Combine: %s's control type is %s (%s's platform \"%s\")"), *GetName(), *ControlType.ToString(), *Controller->GetName(), *Platform);
    }
#endif
}

void AFortAthenaMutator_Crucible::DetermineControlTypeHK(AFortAthenaMutator_Crucible* This)
{
    if (This)
    {
        This->DetermineControlType();
    }
}

void AFortAthenaMutator_Crucible::HookNatives()
{
#if WITH_SERVER_CODE
    // 21.40's layout puts DetermineControlTypeTimerHandle 0x10 past LatestServerTime (after its client time and
    // UpdateServerTimeTimerHandle): 10.40 and 11.00 +0x528.
    // 9.30 has the class but neither CurrentControlType nor its enum (10.x): the silent member check goes first, since a
    // missing enum's lookup logs an error.
    if (!StaticClass() || !Member_CurrentControlType.IsAvailable() || !EFortCrucibleControlType::StaticEnum() || !Member_LatestServerTime.IsAvailable())
    {
        return;
    }
    const ptrdiff_t TimerHandleOffset = Member_LatestServerTime.GetOffsetChecked() + 0x10;
    Finder::FCrucibleMutatorSites Sites;
    if (!Finder::ResolveCrucibleMutatorLive(TimerHandleOffset, Sites))
    {
        UE_LOG(LogFort, Log, TEXT("The Combine: the control type isn't restored"));
        return;
    }
    PlayerControllerOffset = Sites.PlayerControllerOffset;
    if (Hooks::RedirectAddress(L"AFortAthenaMutator_Crucible::DetermineControlType (DetermineControlTypeTimerHandle)", Sites.DetermineControlTypeLea, reinterpret_cast<void*>(&DetermineControlTypeHK)))
    {
        UE_LOG(LogFort, Log, TEXT("Finder: AFortAthenaMutator_Crucible::DetermineControlType is stripped, restored in OnPostLogin's timer"));
    }
    // ActivateCourseBotBrains' tree start and flag: AFortAthenaMutator_Bots::HookWarmupUnpause finds them only where
    // Phoebe's warmup unpause resolves (11.00), so not on 10.40.
    static UClass* const BotControllerClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotController");
    const UProperty* const BehaviorTree = BotControllerClass ? BotControllerClass->FindPropertyByName(FName(L"BehaviorTree", FNAME_Find)) : nullptr;
    if (BehaviorTree)
    {
        Finder::ResolveBotBrainActivationLive(BehaviorTree->GetOffset_ForInternal());
    }
    // The course bots' eliminations on 10.40 (11.00's aren't reported: AFortAthenaAIBotController::BindPossessedPawnDied).
    AFortAthenaAIBotController::HookConfigureCalls();
#endif
}

bool AFortAthenaMutator_Crucible::IsInWorld(const UObject* WorldContextObject)
{
    return StaticClass() && WorldContextObject && UGameplayStatics::GetAllActorsOfClass(WorldContextObject, StaticClass()).Num() > 0;
}

void AFortAthenaMutator_Crucible::ActivateCourseBotBrains(AFortGameModeAthena* GameMode)
{
#if WITH_SERVER_CODE
    UWorld* const World = GameMode ? GameMode->GetWorld() : nullptr;
    UObject* const Manager = World && StaticClass() && UFortServerBotManagerAthena::StaticClass() ? GameMode->GetServerBotManager() : nullptr;
    if (!Manager || !Manager->IsA(UFortServerBotManagerAthena::StaticClass()) || !IsInWorld(GameMode))
    {
        return;
    }
    UFortServerBotManagerAthena* const BotManager = reinterpret_cast<UFortServerBotManagerAthena*>(Manager);
    // Core's restore of Epic's check runs only where native Phoebe does (11.00); 10.40's course bots are Epic's too and get
    // the same steps below.
    BotManager->CheckForBotBrainActivation();
    const ptrdiff_t FlagOffset = Natives::UFortServerBotManagerAthena_CanActivateBotsBrainOffset;
    static UClass* const BotControllerClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotController");
    if (!BotManager->CanActivateBotsBrain())
    {
        if (!BotControllerClass || !Natives::AFortAthenaAIBotController_StartBehaviorTree || FlagOffset <= 0)
        {
            UE_LOG(LogFort, Log, TEXT("The Combine: %s's course bots keep their brains off (the bot controller's tree start wasn't found)"), *Manager->GetName());
            return;
        }
        *(reinterpret_cast<uint8_t*>(Manager) + FlagOffset) = 1;
        for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(GameMode, BotControllerClass))
        {
            AController* const Controller = Cast<AController>(reinterpret_cast<UObject*>(Actor));
            if (Controller && Controller->Pawn)
            {
                reinterpret_cast<AFortAthenaAIBotController*>(Actor)->RunBehaviorTree(nullptr);
            }
        }
    }
    // BT_Crucible's moves need navigation: BTTask_Crucible_Move picks a point of K2_GetRandomLocationInNavigableRadius
    // around the next path point and MoveTo paths to it.
    UE_LOG(LogFort, Log, TEXT("The Combine: %s's course bots run their behavior trees as the safe zones start; navigation: %s"), *Manager->GetName(),
        *UAthenaNavSystem::DescribeNavigationData(World));
#endif
}
