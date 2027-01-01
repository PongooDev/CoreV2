#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_ReroutePlayerEvent.h"
#include "AbilitySystemComponent.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Containers/Array.h"
#include "Delegates/Delegate.h"
#include "Engine/World.h"
#include "Logging/LogMacros.h"
#include "ReflectionParams.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogReroutePlayerEvent, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogReroutePlayerEvent)

// The members of FGameplayEventData the rerouting reads, in place (the struct holds refcounted handles, so Core leaves its
// copies to the engine).
struct FReroutedEventData
{
    DefineUnrealStruct(FGameplayEventData, GameplayAbilities)
    DefineUProperty(FGameplayTag, EventTag)
    DefineUProperty(FGameplayTagContainer, InstigatorTags)
    DefineUProperty(float, EventMagnitude)
    static bool IsAvailable() { return StaticStruct() && Member_EventTag.IsAvailable() && Member_InstigatorTags.IsAvailable() && Member_EventMagnitude.IsAvailable(); }
};

// What the mutator reflects no member for.
struct FQueuedPlayerEvent
{
    FWeakObjectPtr AbilitySystem;
    FGameplayTag EventTag;
    // SendGameplayEventToActor's, with the first event's payload.
    Reflection::FParams* Event = nullptr;
};
struct FRerouteMatchState
{
    FWeakObjectPtr Mutator;
    TArray<FWeakObjectPtr> AbilitySystems;
    TArray<FQueuedPlayerEvent> EventQueue;
};
static FRerouteMatchState RerouteMatchState;

static FRerouteMatchState& MatchStateOf(const AFortAthenaMutator_ReroutePlayerEvent* Mutator)
{
    if (RerouteMatchState.Mutator.Get() != reinterpret_cast<const UObject*>(Mutator))
    {
        for (const FQueuedPlayerEvent& Queued : RerouteMatchState.EventQueue)
        {
            delete Queued.Event;
        }
        RerouteMatchState.AbilitySystems.Empty();
        RerouteMatchState.EventQueue.Empty();
        RerouteMatchState.Mutator = reinterpret_cast<const UObject*>(Mutator);
    }
    return RerouteMatchState;
}

static UFunction* SendGameplayEventFunction()
{
    static UFunction* const Function = FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary:SendGameplayEventToActor");
    return Function;
}

static bool SetUpEvent(Reflection::FParams& Event, UAbilitySystemComponent* AbilitySystem, const FGameplayTag& EventTag, const FGameplayEventData* Payload)
{
    if (!Event.Set(L"Actor", static_cast<AActor*>(AbilitySystem->AvatarActor)) || !Event.Set(L"EventTag", EventTag) || !Event.CopyStruct(L"Payload", Payload))
    {
        return false;
    }
    static_cast<FReroutedEventData*>(Event.GetAddress(L"Payload"))->EventTag = EventTag;
    return true;
}

static void SendEvent(Reflection::FParams& Event)
{
    static UObject* const Library = SendGameplayEventFunction()->GetOuter() ? static_cast<UClass*>(SendGameplayEventFunction()->GetOuter())->GetDefaultObject(false) : nullptr;
    Event.Call(Library);
}

bool AFortAthenaMutator_ReroutePlayerEvent::IsAvailable()
{
    return StaticClass() && Member_RerouteDefinitions.IsAvailable() && FReroutePlayerEventDefinition::IsAvailable() && FReroutedEventData::IsAvailable()
        && UAbilitySystemComponent::HasAvatarActor() && SendGameplayEventFunction();
}

void AFortAthenaMutator_ReroutePlayerEvent::ListenToPlayer(AFortPlayerPawnAthena* Pawn)
{
#if WITH_SERVER_CODE
    UAbilitySystemComponent* const AbilitySystem = Pawn && IsAvailable() ? static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent) : nullptr;
    if (!AbilitySystem || Role != ROLE_Authority)
    {
        return;
    }
    FRerouteMatchState& State = MatchStateOf(this);
    for (const FWeakObjectPtr& Known : State.AbilitySystems)
    {
        if (Known.Get() == reinterpret_cast<const UObject*>(AbilitySystem))
        {
            return;
        }
    }
    FGameplayTagContainer EventTags;
    TStructArray<FReroutePlayerEventDefinition>& Definitions = RerouteDefinitions;
    for (int32_t Index = 0; Index < Definitions.Num(); ++Index)
    {
        EventTags.AppendTags(Definitions[Index].IncomingEventTags);
    }
    const FDelegateHandle Handle = EventTags.Num() > 0 ? AbilitySystem->AddGameplayEventTagContainerDelegate(EventTags,
        UAbilitySystemComponent::FGameplayEventTagMulticastDelegate::FDelegate::CreateWeakLambda(this, [this, AbilitySystem](FGameplayTag EventTag, const FGameplayEventData* Payload)
        {
            HandlePlayerEvent(AbilitySystem, EventTag, Payload);
        })) : FDelegateHandle();
    if (Handle.IsValid())
    {
        State.AbilitySystems.Add(FWeakObjectPtr(reinterpret_cast<const UObject*>(AbilitySystem)));
    }
    UE_LOG(LogReroutePlayerEvent, Log, TEXT("%s: %s's events (%d tags) are%s sent on"), *GetName(), *Pawn->GetName(), EventTags.Num(), Handle.IsValid() ? TEXT("") : TEXT(" not"));
#endif
}

void AFortAthenaMutator_ReroutePlayerEvent::HandlePlayerEvent(UAbilitySystemComponent* AbilitySystem, const FGameplayTag& EventTag, const FGameplayEventData* Payload)
{
#if WITH_SERVER_CODE
    const FReroutedEventData* const Data = reinterpret_cast<const FReroutedEventData*>(Payload);
    if (!Data || !AbilitySystem->AvatarActor || !GetWorld())
    {
        return;
    }
    FGameplayTagContainer EventTagWithParents;
    EventTagWithParents.AddTag(EventTag);
    const FGameplayTagContainer& SourceTags = Data->InstigatorTags;
    TStructArray<FReroutePlayerEventDefinition>& Definitions = RerouteDefinitions;
    for (int32_t Index = 0; Index < Definitions.Num(); ++Index)
    {
        const FReroutePlayerEventDefinition& Definition = Definitions[Index];
        const FGameplayTagContainer& IncludeTags = Definition.IncludeTags;
        if (!EventTagWithParents.HasAny(Definition.IncomingEventTags) || (IncludeTags.Num() > 0 && !SourceTags.HasAny(IncludeTags)) || SourceTags.HasAny(Definition.ExcludeTags))
        {
            continue;
        }
        const FGameplayTag ImmediateTag = Definition.ImmediateOutgoingEventTag;
        const FGameplayTag MergedTag = Definition.MergedOutgoingEventTag;
        FRerouteMatchState& State = MatchStateOf(this);
        if (MergedTag.IsValid())
        {
            FQueuedPlayerEvent* Queued = nullptr;
            for (FQueuedPlayerEvent& Entry : State.EventQueue)
            {
                if (Entry.EventTag == MergedTag && Entry.AbilitySystem.Get() == reinterpret_cast<const UObject*>(AbilitySystem))
                {
                    Queued = &Entry;
                }
            }
            if (Queued)
            {
                FReroutedEventData* const Merged = static_cast<FReroutedEventData*>(Queued->Event->GetAddress(L"Payload"));
                Merged->EventMagnitude = Merged->EventMagnitude + Data->EventMagnitude;
            }
            else
            {
                Reflection::FParams* const Event = new Reflection::FParams(SendGameplayEventFunction(), true);
                if (SetUpEvent(*Event, AbilitySystem, MergedTag, Payload))
                {
                    if (State.EventQueue.Num() == 0)
                    {
                        GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_ReroutePlayerEvent::FlushEventQueue));
                    }
                    FQueuedPlayerEvent NewEvent;
                    NewEvent.AbilitySystem = reinterpret_cast<const UObject*>(AbilitySystem);
                    NewEvent.EventTag = MergedTag;
                    NewEvent.Event = Event;
                    State.EventQueue.Add(NewEvent);
                }
                else
                {
                    delete Event;
                }
            }
        }
        // Last: what it starts may change the queue.
        if (ImmediateTag.IsValid())
        {
            Reflection::FParams Event(SendGameplayEventFunction(), true);
            if (SetUpEvent(Event, AbilitySystem, ImmediateTag, Payload))
            {
                SendEvent(Event);
            }
        }
        // One definition an event: both of the mode's send on under the same tags.
        return;
    }
#endif
}

void AFortAthenaMutator_ReroutePlayerEvent::FlushEventQueue()
{
#if WITH_SERVER_CODE
    FRerouteMatchState& State = MatchStateOf(this);
    // An event may deal damage, which queues the next frame's.
    const TArray<FQueuedPlayerEvent> Events = State.EventQueue;
    State.EventQueue.Empty();
    for (const FQueuedPlayerEvent& Queued : Events)
    {
        UAbilitySystemComponent* const AbilitySystem = reinterpret_cast<UAbilitySystemComponent*>(Queued.AbilitySystem.Get());
        if (AbilitySystem && AbilitySystem->AvatarActor && Queued.Event->Set(L"Actor", static_cast<AActor*>(AbilitySystem->AvatarActor)))
        {
            UE_LOG(LogReroutePlayerEvent, Verbose, TEXT("%s: %s for %s, %.1f"), *GetName(), *Queued.EventTag.TagName.ToString(), *GetNameSafe(reinterpret_cast<UObject*>(static_cast<AActor*>(AbilitySystem->AvatarActor))),
                static_cast<float>(static_cast<FReroutedEventData*>(Queued.Event->GetAddress(L"Payload"))->EventMagnitude));
            SendEvent(*Queued.Event);
        }
        delete Queued.Event;
    }
#endif
}
