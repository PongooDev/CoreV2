#pragma once

#include "Abilities/GameplayAbilityTargetTypes.h"
#include "AttributeSet.h"
#include "Delegates/Delegate.h"
#include "GameplayAbilitySpec.h"
#include "GameplayCueInterface.h"
#include "GameplayEffect.h"
#include "GameplayEffectTypes.h"
#include "GameplayPrediction.h"
#include "GameplayTasksComponent.h"
#include "Misc/Optional.h"
#include "Natives.h"

class AActor;
class UGameplayAbility;
struct FGameplayEventData;
struct FGameplayTagContainer;

class UAbilitySystemComponent : public UGameplayTasksComponent
{
    DefineUnrealClass(UAbilitySystemComponent, GameplayAbilities)

public:
    // DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnGameplayEffectAppliedDelegate, UAbilitySystemComponent*,
    // const FGameplayEffectSpec&, FActiveGameplayEffectHandle).
    using FOnGameplayEffectAppliedDelegate = TMulticastDelegate<UAbilitySystemComponent*, const FGameplayEffectSpec&, FActiveGameplayEffectHandle>;

    // Called on both client and server whenever a duration based effect is added (Epic's comment): an effect's
    // modifiers and granted tags go on (FActiveGameplayEffectsContainer::AddActiveGameplayEffectGrantedTagsAndModifiers),
    // an ability's cooldown among them. Unreflected: only where ResolveNatives found it (HasOnActiveGameplayEffectAdded).
    DefineNativeObject(FOnGameplayEffectAppliedDelegate, OnActiveGameplayEffectAddedDelegateToSelf, UAbilitySystemComponent_OnActiveGameplayEffectAddedDelegateToSelf)
    // Called on server whenever a GE is applied to self. This includes instant and duration based GEs (Epic's comment).
    // Unreflected: only where ResolveNatives found it (HasOnGameplayEffectApplied).
    DefineNativeObject(FOnGameplayEffectAppliedDelegate, OnGameplayEffectAppliedDelegateToSelf, UAbilitySystemComponent_OnGameplayEffectAppliedDelegateToSelf)
    // Called on server whenever a GE is applied to someone else. This includes instant and duration based GEs (Epic's
    // comment). Found with it.
    DefineNativeObject(FOnGameplayEffectAppliedDelegate, OnGameplayEffectAppliedDelegateToTarget, UAbilitySystemComponent_OnGameplayEffectAppliedDelegateToTarget)
    // DECLARE_MULTICAST_DELEGATE_TwoParams(FGameplayEventTagMulticastDelegate, FGameplayTag, const FGameplayEventData*).
    using FGameplayEventTagMulticastDelegate = TMulticastDelegate<FGameplayTag, const FGameplayEventData*>;
    // The engine's: calls the delegate for each gameplay event of this component whose tag matches any of TagFilter's. An
    // invalid handle where the build's function wasn't found.
    FDelegateHandle AddGameplayEventTagContainerDelegate(const FGameplayTagContainer& TagFilter, const FGameplayEventTagMulticastDelegate::FDelegate& Delegate);
    // DECLARE_MULTICAST_DELEGATE_OneParam(FGenericAbilityDelegate, UGameplayAbility*).
    using FGenericAbilityDelegate = TMulticastDelegate<UGameplayAbility*>;
    // Called with any ability that commits (NotifyAbilityCommit, CommitAbility's last call). Unreflected: only where
    // Finder::ResolveReplicatedTargetDataLive found it.
    DefineNativeObject(FGenericAbilityDelegate, AbilityCommittedCallbacks, UAbilitySystemComponent_AbilityCommittedCallbacks)
    DefineUStructProperty(FActiveGameplayEffectsContainer, ActiveGameplayEffects)
    DefineUStructProperty(FGameplayAbilitySpecContainer, ActivatableAbilities)
    // The tags of its effects, for the clients that don't get the effects (the mode Mixed or Minimal).
    DefineUStructProperty(FMinimalReplicationTagCountMap, MinimalReplicationTags)
    static bool HasMinimalReplicationTags() { return Member_MinimalReplicationTags.IsAvailable() && FMinimalReplicationTagCountMap::HasOwner(); }
    // The cues its abilities added, and those of its effects for the clients that don't get the effects.
    DefineUStructProperty(FActiveGameplayCueContainer, ActiveGameplayCues)
    static bool HasActiveGameplayCues() { return Member_ActiveGameplayCues.IsAvailable(); }
    DefineUStructProperty(FActiveGameplayCueContainer, MinimalReplicationGameplayCues)
    static bool HasMinimalReplicationGameplayCues() { return Member_MinimalReplicationGameplayCues.IsAvailable(); }
    static ptrdiff_t MinimalReplicationGameplayCuesOffset() { return HasMinimalReplicationGameplayCues() ? Member_MinimalReplicationGameplayCues.GetOffsetChecked() : 0; }
    DefineUProperty(AActor*, OwnerActor)
    // Reflected from UE 4.21 (5.0) on; older builds keep them unreflected (IsAvailable).
    DefineUProperty(AActor*, AvatarActor)
    static bool HasAvatarActor() { return Member_AvatarActor.IsAvailable(); }
    DefineUProperty(bool, UserAbilityActivationInhibited)
    DefineUProperty(TArray<uint8_t>, BlockedAbilityBindings)
    DefineUProperty(TArray<UAttributeSet*>, SpawnedAttributes)
    DefineUFunction(ClientActivateAbilityFailed)
    DefineUFunction(ServerTryActivateAbility)
    DefineUFunction(ServerSetInputReleased)
    DefineUFunction(ServerSetReplicatedEvent)
    DefineUFunction(MakeEffectContext)
    DefineUFunction(MakeOutgoingSpec)
    DefineUFunction(BP_ApplyGameplayEffectToSelf)
    DefineUFunction(BP_ApplyGameplayEffectToTarget)
    DefineUFunction(BP_ApplyGameplayEffectSpecToSelf)
    DefineUFunction(RemoveActiveGameplayEffect)
    DefineUFunction(RemoveActiveEffectsWithTags)
    DefineUFunction(RemoveActiveEffectsWithGrantedTags)
    DefineUFunction(RemoveActiveGameplayEffectBySourceEffect)
    DefineUFunction(GetGameplayEffectCount)
    DefineUFunction(SetActiveGameplayEffectLevelUsingQuery)
    DefineUFunction(TryActivateAbilitiesByTag)

    template <class T>
    const T* GetSet() const
    {
        for (UAttributeSet* Set : SpawnedAttributes)
        {
            if (Set && Set->IsA(T::StaticClass()))
            {
                return static_cast<const T*>(Set);
            }
        }
        return nullptr;
    }

    bool HasAllMatchingGameplayTags(const FGameplayTagContainer& TagContainer) const;
    // The engine's inline AddLooseGameplayTag (UpdateTagMap): the tag's count on GameplayTagCountContainer goes up, and
    // OnTagUpdated runs when the tag is new. Server side; nothing where Finder::ResolveAshtonTeamTagLive found no parts.
    void AddLooseGameplayTag(const FGameplayTag& GameplayTag, int32_t Count = 1);
    // Epic's names. The cue stays in ActiveGameplayCues until it is removed, with default parameters: the clients run its
    // WhileActive on the avatar as it arrives and its Removed as it goes. Without Epic's extra multicast, which runs the cue's
    // OnActive for who is there as it starts. Server side; nothing where the build doesn't reflect the container.
    void AddGameplayCue(const FGameplayTag& GameplayCueTag);
    void RemoveGameplayCue(const FGameplayTag& GameplayCueTag);
    static bool CanAddLooseGameplayTags()
    {
        return Natives::FGameplayTagCountContainer_UpdateTagCount && Natives::UAbilitySystemComponent_GameplayTagCountContainer > 0 && Natives::UAbilitySystemComponent_OnTagUpdatedIndex > 0;
    }
    void GetOwnedGameplayTags(FGameplayTagContainer& TagContainer) const;
    FGameplayAbilitySpec* FindAbilitySpecFromHandle(FGameplayAbilitySpecHandle Handle);
    // The spec whose ability is AbilityClass's default object, or null.
    FGameplayAbilitySpec* FindAbilitySpecFromClass(UClass* AbilityClass);
    void MarkAbilitySpecDirty(FGameplayAbilitySpec& Spec, bool WasAddOrChange = false);
    // Gives the ability and activates it once; the spec is removed when that activation ends. Server only.
    FGameplayAbilitySpecHandle GiveAbilityAndActivateOnce(const FGameplayAbilitySpec& Spec);
    // The engine's GiveAbility: adds the spec to ActivatableAbilities (replicated to the owner) and returns its handle; an
    // invalid handle when it isn't the authority or the build's GiveAbility wasn't found. Server only.
    FGameplayAbilitySpecHandle GiveAbility(const FGameplayAbilitySpec& Spec);
    // TryActivateAbility as the authority runs it: InternalTryActivateAbility with no prediction key. An instanced-per-actor
    // ability that is active and bRetriggerInstancedAbility is ended first, then activated again.
    bool TryActivateAbility(FGameplayAbilitySpecHandle AbilityToActivate);
    bool InternalTryActivateAbility(FGameplayAbilitySpecHandle AbilityToActivate, const FPredictionKey& InPredictionKey, UGameplayAbility** OutInstancedAbility = nullptr, void* OnGameplayAbilityEndedDelegate = nullptr, const FGameplayEventData* TriggerEventData = nullptr);
    // Tries to activate every ability whose AbilityTags have all of the container's tags (the engine's, BlueprintCallable):
    // true when any did. A locally controlled owner (a server-side bot) activates them here, a client predicts them.
    bool TryActivateAbilitiesByTag(const FGameplayTagContainer& GameplayTagContainer, bool bAllowRemoteActivation = true);
    // Cancels every active ability whose AbilityTags have all of WithTags and none of WithoutTags, Ignore aside. The build's
    // own where Core found it (Finder::ResolveDBNOReviveLive); otherwise the engine's CancelAbilitySpec per spec: each
    // instance's CancelAbility on its current activation (K2_CancelAbility; K2_EndAbility where the build doesn't reflect it),
    // replicated to the owner's client.
    void CancelAbilities(const FGameplayTagContainer* WithTags = nullptr, const FGameplayTagContainer* WithoutTags = nullptr, UGameplayAbility* Ignore = nullptr);
    // The engine's, each with a context of its own (MakeEffectContext). The effect's handle, whether it went on or not; unset
    // where the call couldn't be made. Server only.
    TOptional<FActiveGameplayEffectHandle> BP_ApplyGameplayEffectToSelf(UClass* GameplayEffectClass, float Level);
    TOptional<FActiveGameplayEffectHandle> BP_ApplyGameplayEffectToTarget(UClass* GameplayEffectClass, UAbilitySystemComponent* Target, float Level);
    // Removes StacksToRemove stacks (-1: all) of the effect. Server only.
    bool RemoveActiveGameplayEffect(FActiveGameplayEffectHandle Handle, int32_t StacksToRemove = -1);
    // Removes the effects that have any of the tags, and gives their number. Server only.
    int32_t RemoveActiveEffectsWithTags(const FGameplayTagContainer& Tags);
    // Also the effects whose tag is only one they give the player.
    int32_t RemoveActiveEffectsWithGrantedTags(const FGameplayTagContainer& Tags);
    // Removes StacksToRemove stacks (-1: all) of every active effect of the class, from any instigator. Server only; false
    // when the build reflects no such function.
    bool RemoveActiveGameplayEffectBySourceEffect(UClass* GameplayEffect, UAbilitySystemComponent* InstigatorAbilitySystemComponent = nullptr, int32_t StacksToRemove = -1);
    // How many active effects of the class the ability system has (the engine's, BlueprintCallable): with
    // bEnforceOnGoingCheck, only those whose ongoing tag requirements hold. -1 where the build reflects no such function.
    int32_t GetGameplayEffectCount(UClass* SourceGameplayEffect, UAbilitySystemComponent* OptionalInstigatorFilterComponent = nullptr, bool bEnforceOnGoingCheck = true);
    // Sets the level of every active effect of the class (the engine's SetActiveGameplayEffectLevelUsingQuery with a query
    // on the effect's definition). Server only; false where the build reflects no such function.
    bool SetActiveGameplayEffectLevelUsingQuery(UClass* EffectDefinition, int32_t NewLevel);
    // The ability's input was let go (a server RPC: on the server it runs here, AbilitySpecInputReleased): an active
    // ability waiting for its release (an automatic weapon's fire) ends.
    void ServerSetInputReleased(FGameplayAbilitySpecHandle AbilityHandle);
    // The ability tasks' generic events (WaitInputRelease): the delegate bound for the event, the spec and the activation's
    // prediction key runs. A server RPC: on the server it runs here.
    void ServerSetReplicatedEvent(EAbilityGenericReplicatedEvent::Type EventType, FGameplayAbilitySpecHandle AbilityHandle, const FPredictionKey& AbilityOriginalPredictionKey, const FPredictionKey& CurrentPredictionKey);
    void ClientActivateAbilityFailed(FGameplayAbilitySpecHandle AbilityToActivate, int16_t PredictionKey);
    void InternalServerTryActiveAbility(FGameplayAbilitySpecHandle AbilityToActivate, bool InputPressed, const FPredictionKey& PredictionKey, const FGameplayEventData* TriggerEventData);

    // The target data the client sent for the ability's current activation (ServerSetReplicatedTargetData) and the ability
    // hasn't consumed yet (ConsumeClientReplicatedTargetData), or null. Core's: the ability's own spec handle is
    // unreflected, so the cache is found by its activation's prediction key and its spec's ability.
    const FGameplayAbilityTargetDataHandle* FindReplicatedTargetData(const UGameplayAbility* Ability);
    // DECLARE_MULTICAST_DELEGATE_TwoParams(FAbilityTargetDataSetDelegate, const FGameplayAbilityTargetDataHandle&,
    // FGameplayTag).
    using FAbilityTargetDataSetDelegate = TMulticastDelegate<const FGameplayAbilityTargetDataHandle&, FGameplayTag>;
    // Epic's name (it takes the spec handle and the prediction key): what ServerSetReplicatedTargetData broadcasts with the
    // client's target data for the ability's current activation, last bound first. Null where the ability hasn't bound it.
    FAbilityTargetDataSetDelegate* AbilityTargetDataSetDelegate(const UGameplayAbility* Ability);
    // Core's: called by InternalServerTryActiveAbility once a client's activation has gone through, before any target data
    // of it arrives.
    static inline void (*OnServerActivatedAbility)(UAbilitySystemComponent* AbilitySystem, UGameplayAbility* Ability) = nullptr;

    void IncrementAbilityListLock();
    void DecrementAbilityListLock();

    // Epic's inline accessor: ActiveGameplayEffects.RegisterGameplayAttributeEvent(Attribute), the delegate the
    // attribute's every change of current value broadcasts (an effect added, removed or changed, its base value set).
    // Null where the build's FindOrAdd wasn't found.
    FOnGameplayAttributeChange* RegisterGameplayAttributeEvent(FGameplayAttribute Attribute);

    // Finds what the delegates above need in the build, once (game thread; logged): OnActiveGameplayEffectAddedDelegate
    // ToSelf's offset from AddActiveGameplayEffectGrantedTagsAndModifiers' broadcast (its log line "...called with null
    // Def!"), and FActiveGameplayEffectsContainer::RegisterGameplayAttributeEvent from InternalUpdateNumericalAttribute's
    // ("Property %s new value is: %.2f") lookup of AttributeChangeDelegates. False where either isn't found.
    static bool ResolveNatives();
    // Each of the two, and the build's delegate instance layout Core binds with (TMulticastDelegate::Add refuses without).
    static bool HasOnActiveGameplayEffectAdded() { ResolveNatives(); return Natives::UAbilitySystemComponent_OnActiveGameplayEffectAddedDelegateToSelf > 0 && Natives::IDelegateInstance_GetHandleIndexResolved; }
    static bool HasOnGameplayEffectApplied() { ResolveNatives(); return Natives::UAbilitySystemComponent_OnGameplayEffectAppliedDelegateToSelf > 0 && Natives::IDelegateInstance_GetHandleIndexResolved; }
    static bool HasGameplayAttributeEvents() { ResolveNatives(); return Natives::FActiveGameplayEffectsContainer_RegisterGameplayAttributeEvent && Natives::IDelegateInstance_GetHandleIndexResolved; }

    static void HookVTables();

private:
    // Why the native InternalTryActivateAbility refused a client's activation, from the state its checks read (actor
    // info, the avatar's role, UserAbilityActivationInhibited, input blocking, the ability's tag requirements, its blocked
    // tags and what can block them: the active abilities, the owned tags, the movement mode).
    FString DescribeActivationFailure(const FGameplayAbilitySpec& Spec) const;

    // AbilityTargetDataMap's cache of the ability's current activation that Predicate takes, or null.
    const uint8_t* FindReplicatedDataCache(const UGameplayAbility* Ability, TFunctionRef<bool(const uint8_t* Cache)> Predicate);

    static void InternalServerTryActiveAbilityHK(UAbilitySystemComponent* This, FGameplayAbilitySpecHandle AbilityToActivate, bool InputPressed, const FPredictionKey& PredictionKey, const FGameplayEventData* TriggerEventData);
};

class FScopedAbilityListLock
{
public:
    FScopedAbilityListLock(UAbilitySystemComponent& InAbilitySystemComponent)
        : AbilitySystemComponent(InAbilitySystemComponent)
    {
        AbilitySystemComponent.IncrementAbilityListLock();
    }

    ~FScopedAbilityListLock()
    {
        AbilitySystemComponent.DecrementAbilityListLock();
    }

private:
    UAbilitySystemComponent& AbilitySystemComponent;
};

#define ABILITYLIST_SCOPE_LOCK() FScopedAbilityListLock ActiveScopeLock(*this);
