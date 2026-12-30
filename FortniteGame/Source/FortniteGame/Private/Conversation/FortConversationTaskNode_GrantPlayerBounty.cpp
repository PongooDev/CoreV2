#include "pch.h"
#include "Conversation/FortConversationTaskNode_GrantPlayerBounty.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Building/BuildingGameplayActorTransientQuest.h"
#include "Conversation/FortNPCConversationParticipantComponent.h"
#include "Items/FortTandemCharacterData.h"
#include "Logging/LogMacros.h"
#include "Player/FortControllerComponent_TransientQuests.h"
#include "Player/FortPlayerStateComponent_Quests.h"
#include "Templates/Casts.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortQuest, Log, All);

AFortPlayerStateAthena* UFortConversationTaskNode_GrantPlayerBounty::FindBountyTarget(const AFortPlayerStateAthena* Hunter) const
{
    return UFortControllerComponent_TransientQuests::FindBountyTarget(Hunter, TargetFilter, Member_ChanceToBeHuman.IsAvailable() ? ChanceToBeHuman.GetValueAtLevel(0.0f) : 0.0f,
        Member_NumberOfPlayersToSelectFrom.IsAvailable() ? static_cast<int32_t>(NumberOfPlayersToSelectFrom.GetValueAtLevel(0.0f)) : 0);
}

// Best guess: the action is stripped (ExecuteTaskNode_Implementation, 15.00 CL-14835335 0x2465C90, only ends the talk). Who is
// tracked is set before the quests are given, as the quests' abilities read it when they start. Those do the rest: the time, the
// circle on the map, who eliminated the target, the poached bounty's part and the end.
bool UFortConversationTaskNode_GrantPlayerBounty::GrantPlayerBounty(AFortPlayerControllerAthena* Hunter, AActor* BountyGiver) const
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* const HunterState = Hunter ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Hunter->PlayerState))) : nullptr;
    const UFortItemDefinition* const HunterQuest = QuestToGrantPtr.LoadSynchronous();
    // The hunters' quest is the squad's (bGrantTransientQuestToSquad).
    const TArray<UFortControllerComponent_TransientQuests*> Hunters = UFortControllerComponent_TransientQuests::GetLivingSquadComponents(HunterState);
    if (!HunterQuest || Hunters.Num() == 0)
    {
        return false;
    }
    TArray<AFortPlayerStateAthena*> HunterStates;
    for (const UFortControllerComponent_TransientQuests* const Component : Hunters)
    {
        if (static_cast<AFortPlayerStateAthena*>(Component->TrackedHunterBountyTarget))
        {
            return false;
        }
        const AFortPlayerControllerAthena* const Controller = Cast<AFortPlayerControllerAthena>(Component->GetOwner());
        HunterStates.Add(static_cast<AFortPlayerStateAthena*>(static_cast<APlayerState*>(Controller->PlayerState)));
    }
    AFortPlayerStateAthena* const Target = FindBountyTarget(HunterState);
    if (!Target)
    {
        return false;
    }
    const float MediumRange = MediumThreatRange.GetValueAtLevel(0.0f);
    const float HighRange = HighThreatRange.GetValueAtLevel(0.0f);
    const float RefreshRate = ThreatRefreshRate.GetValueAtLevel(0.0f);
    const UFortItemDefinition* const TargetQuest = TargetQuestToGrantPtr.LoadSynchronous();
    const UFortItemDefinition* const ProtectorQuest = ProtectorQuestToGrantPtr.LoadSynchronous();
    const TArray<UFortControllerComponent_TransientQuests*> TargetSquad = UFortControllerComponent_TransientQuests::GetLivingSquadComponents(Target);
    UE_LOG(LogFortQuest, Log, TEXT("Bounty: %s and %d of the squad hunt %s, %d of the target's squad with the quest"), *Hunter->GetName(), Hunters.Num() - 1, *Target->GetName(), TargetSquad.Num());
    UFortPlayerStateComponent_Quests::OnTargetedByBounty(Target);
    const TArray<UActorComponent*> Participants = BountyGiver && UFortNPCConversationParticipantComponent::StaticClass() && UFortTandemCharacterData::HasToastIcon()
        ? BountyGiver->GetComponentsByClass(UFortNPCConversationParticipantComponent::StaticClass()) : TArray<UActorComponent*>();
    UFortTandemCharacterData* const Giver = Participants.Num() > 0 ? static_cast<UFortTandemCharacterData*>(static_cast<UFortNPCConversationParticipantComponent*>(Participants[0])->CharacterData) : nullptr;
    for (UFortControllerComponent_TransientQuests* const Component : Hunters)
    {
        Component->SetTrackedHunterBountyTarget(Target, HunterState, static_cast<int32_t>(Price.GetValueAtLevel(Rarity.GetValueAtLevel(0.0f))), RefreshRate);
        if (Giver && UFortControllerComponent_TransientQuests::FindStaticFunction_ClientSetBountyHunterNPCIcon())
        {
            Component->SetBountyHunterNPCIcon(Giver->ToastIcon);
        }
        Component->GrantTransientQuest(HunterQuest);
    }
    for (UFortControllerComponent_TransientQuests* const Component : TargetSquad)
    {
        const AFortPlayerControllerAthena* const Controller = Cast<AFortPlayerControllerAthena>(Component->GetOwner());
        const bool bIsTarget = static_cast<APlayerState*>(Controller->PlayerState) == Target;
        // One who already is hunted, or protects somebody from others, keeps that.
        if (static_cast<TArray<AFortPlayerStateAthena*>&>(Component->TrackedBountyHunters).Num() > 0)
        {
            continue;
        }
        Component->TrackedBountyHunters = HunterStates;
        if (!bIsTarget)
        {
            Component->TrackedProtectorBountyTarget = Target;
        }
        Component->GrantTransientQuest(bIsTarget ? TargetQuest : ProtectorQuest);
        Component->StartPlayerBountyThreatLevelUpdates(MediumRange, HighRange, RefreshRate);
    }
    if (ABuildingGameplayActorTransientQuest* const Board = BountyGiver ? Cast<ABuildingGameplayActorTransientQuest>(BountyGiver) : nullptr)
    {
        Board->OnBountyStarted(HunterStates);
    }
    return true;
#else
    return false;
#endif
}
