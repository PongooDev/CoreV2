#include "pch.h"
#include "Abilities/FortPlayerBountyGameplayAbility.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "GameFramework/Pawn.h"
#include "Logging/LogMacros.h"
#include "Pawns/FortPawn.h"
#include "Player/FortControllerComponent_TransientQuests.h"
#include "Player/FortPlayerStateComponent_Quests.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/StructOnScope.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortQuest, Log, All);

bool UFortPlayerBountyGameplayAbility::GetSpectated(AFortPlayerStateAthena*& OutPlayerState, UFortPlayerStateComponent_Quests*& OutQuestsComponent) const
{
    const AFortPawn* const Pawn = GetActivatingPawn();
    const AController* const Controller = Pawn ? static_cast<AController*>(Pawn->Controller) : nullptr;
    OutPlayerState = Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
    OutQuestsComponent = UFortPlayerStateComponent_Quests::Get(OutPlayerState);
    return OutQuestsComponent != nullptr;
}

// 21.40's (0x148A59230): the quests that run, not the one it is given.
DEFINE_FUNCTION(UFortPlayerBountyGameplayAbility::execSpectatorShowUrgentQuestMessage)
{
    FStructOnScope UrgentQuestData(FUrgentQuestData::StaticStruct());
    P_STACK.StepCompiledIn<UStructProperty>(UrgentQuestData.GetStructMemory());
    P_FINISH;
    P_NATIVE_BEGIN;
    AFortPlayerStateAthena* PlayerState = nullptr;
    UFortPlayerStateComponent_Quests* QuestsComponent = nullptr;
    const UFortControllerComponent_TransientQuests* const TransientQuests = static_cast<UFortPlayerBountyGameplayAbility*>(Context)->GetSpectated(PlayerState, QuestsComponent)
        ? UFortControllerComponent_TransientQuests::Get(Cast<AFortPlayerControllerAthena>(PlayerState->GetOwner())) : nullptr;
    if (TransientQuests && UFortControllerComponent_TransientQuests::HasActiveUrgentQuests())
    {
        TStructArray<FUrgentQuestData>& Active = TransientQuests->ActiveUrgentQuests;
        for (int32_t Index = 0; Index < Active.Num(); ++Index)
        {
            QuestsComponent->SpectatorShowUrgentQuestMessage(PlayerState, &Active[Index]);
        }
    }
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortPlayerBountyGameplayAbility::execSpectatorCompleteUrgentQuest)
{
    FStructOnScope UrgentQuestData(FUrgentQuestData::StaticStruct());
    P_STACK.StepCompiledIn<UStructProperty>(UrgentQuestData.GetStructMemory());
    P_GET_STRUCT(FGameplayTag, Z_Param_CompletedEventTag);
    P_FINISH;
    P_NATIVE_BEGIN;
    AFortPlayerStateAthena* PlayerState = nullptr;
    UFortPlayerStateComponent_Quests* QuestsComponent = nullptr;
    if (static_cast<UFortPlayerBountyGameplayAbility*>(Context)->GetSpectated(PlayerState, QuestsComponent))
    {
        QuestsComponent->SpectatorCompleteUrgentQuestMessage(PlayerState, UrgentQuestData.GetStructMemory(), Z_Param_CompletedEventTag);
    }
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortPlayerBountyGameplayAbility::execSpectatorFailUrgentQuest)
{
    FStructOnScope UrgentQuestData(FUrgentQuestData::StaticStruct());
    P_STACK.StepCompiledIn<UStructProperty>(UrgentQuestData.GetStructMemory());
    P_GET_STRUCT(FGameplayTag, Z_Param_FailedEventTag);
    P_FINISH;
    P_NATIVE_BEGIN;
    AFortPlayerStateAthena* PlayerState = nullptr;
    UFortPlayerStateComponent_Quests* QuestsComponent = nullptr;
    if (static_cast<UFortPlayerBountyGameplayAbility*>(Context)->GetSpectated(PlayerState, QuestsComponent))
    {
        QuestsComponent->SpectatorFailUrgentQuestMessage(PlayerState, UrgentQuestData.GetStructMemory(), Z_Param_FailedEventTag);
    }
    P_NATIVE_END;
}

void UFortPlayerBountyGameplayAbility::HookNatives()
{
#if WITH_SERVER_CODE
    // 15.20 (CL-15070882): Complete and Fail share one native (0x3380230), as what each calls on the player state's component is
    // empty, so a redirected call couldn't tell them apart. Each gets its own.
    UFunction* const Show = StaticClass() ? FindStaticFunction_SpectatorShowUrgentQuestMessage() : nullptr;
    UFunction* const Complete = StaticClass() ? FindStaticFunction_SpectatorCompleteUrgentQuest() : nullptr;
    UFunction* const Fail = StaticClass() ? FindStaticFunction_SpectatorFailUrgentQuest() : nullptr;
    if (!Show || !Complete || !Fail || !FUrgentQuestData::StaticStruct() || Complete->GetNativeFunc() != Fail->GetNativeFunc())
    {
        return;
    }
    Show->SetNativeFunc(&execSpectatorShowUrgentQuestMessage);
    Complete->SetNativeFunc(&execSpectatorCompleteUrgentQuest);
    Fail->SetNativeFunc(&execSpectatorFailUrgentQuest);
    UE_LOG(LogFortQuest, Log, TEXT("Hook UFortPlayerBountyGameplayAbility::SpectatorShowUrgentQuestMessage, SpectatorCompleteUrgentQuest and SpectatorFailUrgentQuest: native"));
#endif
}
