#include "pch.h"
#include "Building/BuildingGameplayActorTransientQuest.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortControllerComponent_TransientQuests.h"
#include "ReflectionParams.h"
#include "Player/FortPlayerController.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortQuest, Log, All);

#if WITH_SERVER_CODE
// The boards whose text timer runs (Epic's handle is an unreflected member).
static TArray<FWeakObjectPtr> BoardsUpdatingInteractionText;
#endif

// Best guess, with the three below: 15.00 (CL-14835335) and 21.40 (0x149593380) strip the bodies and keep the members.
void ABuildingGameplayActorTransientQuest::StartUpdatingInteractionText(const AActor* TriggeredActor)
{
#if WITH_SERVER_CODE
    AFortPlayerPawn* const Pawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(const_cast<AActor*>(TriggeredActor)));
    if (!Pawn)
    {
        return;
    }
    GetMember_PawnsInTriggerVolume().AddUnique(reinterpret_cast<AActor*>(Pawn));
    ServerUpdateInteractionText();
    if (!BoardsUpdatingInteractionText.Contains(FWeakObjectPtr(this)))
    {
        BoardsUpdatingInteractionText.Add(FWeakObjectPtr(this));
        QueueInteractionTextUpdate();
    }
#endif
}

void ABuildingGameplayActorTransientQuest::StopUpdatingInteractionText(const AActor* TriggeredActor)
{
#if WITH_SERVER_CODE
    GetMember_PawnsInTriggerVolume().RemoveSingle(const_cast<AActor*>(TriggeredActor));
#endif
}

void ABuildingGameplayActorTransientQuest::QueueInteractionTextUpdate()
{
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    if (!World)
    {
        return;
    }
    FTimerHandle TimerHandle;
    World->GetTimerManager().SetTimer(TimerHandle, FTimerDelegate::CreateWeakLambda(this, [this]()
    {
        if (GetMember_PawnsInTriggerVolume().Num() == 0)
        {
            BoardsUpdatingInteractionText.RemoveSingle(FWeakObjectPtr(this));
            return;
        }
        ServerUpdateInteractionText();
        QueueInteractionTextUpdate();
    }), FMath::Max<float>(InteractionTextRefreshRate, 0.5f), false);
#endif
}

AFortPlayerStateAthena* ABuildingGameplayActorTransientQuest::FindBountyTarget(const AFortPlayerStateAthena* Hunter) const
{
    return UFortControllerComponent_TransientQuests::FindBountyTarget(Hunter, TargetFilter, Member_ChanceToBeHuman.IsAvailable() ? ChanceToBeHuman.GetValueAtLevel(0.0f) : 0.0f,
        Member_NumberOfPlayersToSelectFrom.IsAvailable() ? static_cast<int32_t>(NumberOfPlayersToSelectFrom.GetValueAtLevel(0.0f)) : 0);
}

void ABuildingGameplayActorTransientQuest::ServerUpdateInteractionText()
{
#if WITH_SERVER_CODE
    const TArray<AActor*> Pawns = PawnsInTriggerVolume;
    for (AActor* const Actor : Pawns)
    {
        const AFortPlayerPawn* const Pawn = Actor ? Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Actor)) : nullptr;
        AController* const Controller = Pawn ? static_cast<AController*>(Pawn->Controller) : nullptr;
        const AFortPlayerController* const Player = Controller ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Controller)) : nullptr;
        const UFortControllerComponent_TransientQuests* const Component = UFortControllerComponent_TransientQuests::Get(Player);
        if (!Component)
        {
            continue;
        }
        const bool bBountyInProgress = static_cast<AFortPlayerStateAthena*>(Component->TrackedHunterBountyTarget) != nullptr;
        const AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Player->PlayerState)));
        const bool bBountyAvailable = !bBountyInProgress && FindBountyTarget(State);
        MulticastSetInteractionText(Actor, bBountyAvailable, bBountyInProgress);
    }
#endif
}

void ABuildingGameplayActorTransientQuest::MulticastSetInteractionText(AActor* PawnInTriggerVolume, bool bBountyAvailable, bool bBountyInProgress)
{
    Reflection::FParams Params(FindStaticFunction_MulticastSetInteractionText());
    if (Params.Set(L"PawnInTriggerVolume", PawnInTriggerVolume) && Params.Set(L"bBountyAvailable", bBountyAvailable) && Params.Set(L"bBountyInProgress", bBountyInProgress))
    {
        Params.Call(this);
    }
}

void ABuildingGameplayActorTransientQuest::OnBountyStarted(const TArray<AFortPlayerStateAthena*>& HunterPlayerStates)
{
    Reflection::FParams Params(FindStaticFunction_OnBountyStarted(), true);
    if (Params.Set(L"HunterPlayerStates", HunterPlayerStates))
    {
        Params.Call(this);
    }
}

DEFINE_FUNCTION(ABuildingGameplayActorTransientQuest::execStartUpdatingInteractionText)
{
    P_GET_OBJECT(AActor, Z_Param_TriggeredActor);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ABuildingGameplayActorTransientQuest*>(Context)->StartUpdatingInteractionText(Z_Param_TriggeredActor);
    P_NATIVE_END;
}

DEFINE_FUNCTION(ABuildingGameplayActorTransientQuest::execStopUpdatingInteractionText)
{
    P_GET_OBJECT(AActor, Z_Param_TriggeredActor);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ABuildingGameplayActorTransientQuest*>(Context)->StopUpdatingInteractionText(Z_Param_TriggeredActor);
    P_NATIVE_END;
}

void ABuildingGameplayActorTransientQuest::HookNatives()
{
#if WITH_SERVER_CODE
    // 15.00 (CL-14835335): both share the exec of a function that only takes an object (0xE73230), so each gets its own native.
    UFunction* const Start = StaticClass() ? FindStaticFunction_StartUpdatingInteractionText() : nullptr;
    UFunction* const Stop = StaticClass() ? FindStaticFunction_StopUpdatingInteractionText() : nullptr;
    if (!Start || !Stop || Start->GetNativeFunc() != Stop->GetNativeFunc())
    {
        return;
    }
    Start->SetNativeFunc(&execStartUpdatingInteractionText);
    Stop->SetNativeFunc(&execStopUpdatingInteractionText);
    UE_LOG(LogFortQuest, Log, TEXT("Hook ABuildingGameplayActorTransientQuest::StartUpdatingInteractionText and StopUpdatingInteractionText: native"));
#endif
}
