#include "pch.h"
#include "Conversation/FortConversationTaskNode_GrantPlayerBounty.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Building/BuildingGameplayActorTransientQuest.h"
#include "Logging/LogMacros.h"
#include "Player/FortControllerComponent_TransientQuests.h"
#include "Templates/Casts.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortQuest, Log, All);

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
    UE_LOG(LogFortQuest, Log, TEXT("NPLAY TALK bounty asked: quest %d, hunters %d, state %d team %d squad %d"), HunterQuest ? 1 : 0, Hunters.Num(), HunterState ? 1 : 0, HunterState ? static_cast<int32_t>(static_cast<uint8_t>(HunterState->TeamIndex)) : -1, HunterState ? static_cast<int32_t>(HunterState->SquadId) : -1);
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
    AFortPlayerStateAthena* const Target = UFortControllerComponent_TransientQuests::FindBountyTarget(HunterState, TargetFilter, ChanceToBeHuman.GetValueAtLevel(0.0f));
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
    for (UFortControllerComponent_TransientQuests* const Component : Hunters)
    {
        Component->TrackedHunterBountyTarget = Target;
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
