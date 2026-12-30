#include "pch.h"
#include "Player/FortPlayerStateComponent_Quests.h"
#include "AbilitySystemComponent.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Finder.h"
#include "Logging/LogMacros.h"
#include "Player/FortControllerComponent_TransientQuests.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortQuest, Log, All);

UFortPlayerStateComponent_Quests* UFortPlayerStateComponent_Quests::Get(const AFortPlayerStateAthena* PlayerState)
{
    if (!PlayerState || !StaticClass())
    {
        return nullptr;
    }
    const TArray<UActorComponent*> Components = PlayerState->GetComponentsByClass(StaticClass());
    return Components.Num() > 0 ? static_cast<UFortPlayerStateComponent_Quests*>(Components[0]) : nullptr;
}

FMulticastScriptDelegate* UFortPlayerStateComponent_Quests::GetOnNoLongerTargetingBotUrgentQuest() const
{
#if WITH_SERVER_CODE
    static const int32_t Offset = Finder::OnNoLongerTargetingBotUrgentQuestOffset();
    return Offset > 0 ? reinterpret_cast<FMulticastScriptDelegate*>(reinterpret_cast<uintptr_t>(this) + Offset) : nullptr;
#else
    return nullptr;
#endif
}

#if WITH_SERVER_CODE
// The client functions go to the owner of the player state, so to each spectator through their own.
static void SendToSpectators(const AFortPlayerStateAthena* ViewTargetPlayerState, UFunction* Function, const void* UrgentQuestData, const wchar_t* TagName, const FGameplayTag* EventTag)
{
    if (!Function || !UrgentQuestData || !ViewTargetPlayerState || !AFortPlayerStateAthena::HasSpectators())
    {
        return;
    }
    TStructArray<FFortSpectatorZoneItem>& Watchers = ViewTargetPlayerState->Spectators.SpectatorArray;
    for (int32_t Index = 0; Index < Watchers.Num(); ++Index)
    {
        const AFortPlayerStateAthena* const Spectator = Watchers[Index].PlayerState;
        UFortPlayerStateComponent_Quests* const Component = Spectator && Spectator != ViewTargetPlayerState && !Spectator->bIsABot ? UFortPlayerStateComponent_Quests::Get(Spectator) : nullptr;
        if (!Component)
        {
            continue;
        }
        Reflection::FParams Params(Function, true);
        if (Params.CopyStruct(L"UrgentQuestData", UrgentQuestData) && (!EventTag || Params.Set(TagName, *EventTag)))
        {
            Params.Call(Component);
        }
    }
}
#endif

// Best guess, with the two below: the calls are left (15.20 CL-15070882 0x1D44B00, 0x1D44BB0), the bodies are gone there and in
// 21.40, which has the names.
void UFortPlayerStateComponent_Quests::SpectatorShowUrgentQuestMessage(AFortPlayerStateAthena* ViewTargetPlayerState, const void* UrgentQuestData)
{
#if WITH_SERVER_CODE
    SendToSpectators(ViewTargetPlayerState, FindStaticFunction_ClientSpectatorShowUrgentQuestMessage(), UrgentQuestData, nullptr, nullptr);
#endif
}

void UFortPlayerStateComponent_Quests::SpectatorCompleteUrgentQuestMessage(const AFortPlayerStateAthena* ViewTargetPlayerState, const void* UrgentQuestData, const FGameplayTag& CompletedEventTag)
{
#if WITH_SERVER_CODE
    SendToSpectators(ViewTargetPlayerState, FindStaticFunction_ClientSpectatorCompleteUrgentQuestMessage(), UrgentQuestData, L"CompletedEventTag", &CompletedEventTag);
#endif
}

void UFortPlayerStateComponent_Quests::SpectatorFailUrgentQuestMessage(const AFortPlayerStateAthena* ViewTargetPlayerState, const void* UrgentQuestData, const FGameplayTag& FailedEventTag)
{
#if WITH_SERVER_CODE
    SendToSpectators(ViewTargetPlayerState, FindStaticFunction_ClientSpectatorFailUrgentQuestMessage(), UrgentQuestData, L"FailedEventTag", &FailedEventTag);
#endif
}

// Best guess: the build only has the ends. CleanupBountyTarget (15.20 CL-15070882 0x2036D70) takes the loose tag off the hunted
// player, HandleNoLongerTargetingBotUrgentQuest (0x2503900) off the hunted bot; the bounties' TargetFilter leaves out who has it.
void UFortPlayerStateComponent_Quests::OnTargetedByBounty(AFortPlayerStateAthena* Target)
{
#if WITH_SERVER_CODE
    UFortPlayerStateComponent_Quests* const Component = Get(Target);
    UAbilitySystemComponent* const AbilitySystem = Component ? static_cast<UAbilitySystemComponent*>(Target->AbilitySystemComponent) : nullptr;
    if (!AbilitySystem || !UAbilitySystemComponent::CanAddLooseGameplayTags())
    {
        return;
    }
    if (Target->bIsABot)
    {
        UFunction* const Handler = FindStaticFunction_HandleNoLongerTargetingBotUrgentQuest();
        FMulticastScriptDelegate* const OnNoLongerTargeting = Component->GetOnNoLongerTargetingBotUrgentQuest();
        if (!Handler || !OnNoLongerTargeting)
        {
            return;
        }
        OnNoLongerTargeting->AddUniqueDynamic(Component, Handler->GetFName());
    }
    AbilitySystem->AddLooseGameplayTag(FGameplayTag{ FName(L"Athena.Bounty.IsTargeted", FNAME_Find) });
#endif
}

// Best guess: nothing in the build calls ClientSpectatorShowUrgentQuestEntry, the one of the four without a message.
void UFortPlayerStateComponent_Quests::OnBeginSpectating(const AFortPlayerStateAthena* Spectator, const AFortPlayerStateAthena* ViewTarget)
{
#if WITH_SERVER_CODE
    UFunction* const ShowEntry = StaticClass() && UFortControllerComponent_TransientQuests::HasActiveUrgentQuests() ? FindStaticFunction_ClientSpectatorShowUrgentQuestEntry() : nullptr;
    UFortPlayerStateComponent_Quests* const Component = ShowEntry && !Spectator->bIsABot ? Get(Spectator) : nullptr;
    const UFortControllerComponent_TransientQuests* const Quests = Component ? UFortControllerComponent_TransientQuests::Get(Cast<AFortPlayerControllerAthena>(ViewTarget->GetOwner())) : nullptr;
    if (!Quests)
    {
        return;
    }
    TStructArray<FUrgentQuestData>& Active = Quests->ActiveUrgentQuests;
    for (int32_t Index = 0; Index < Active.Num(); ++Index)
    {
        Reflection::FParams Params(ShowEntry, true);
        if (Params.CopyStruct(L"UrgentQuestData", &Active[Index]))
        {
            Params.Call(Component);
        }
    }
#endif
}
