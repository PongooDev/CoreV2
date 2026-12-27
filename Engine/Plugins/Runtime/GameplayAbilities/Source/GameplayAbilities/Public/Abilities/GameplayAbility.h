#pragma once

#include "Containers/UnrealString.h"
#include "GameplayPrediction.h"
#include "GameplayTagContainer.h"
#include "UObject/Object.h"

class AController;
class UAnimMontage;

// Who may start and end an ability, whatever its net execution policy.
class EGameplayAbilityNetSecurityPolicy
{
    DefineUnrealEnum(EGameplayAbilityNetSecurityPolicy, GameplayAbilities)
    DefineUEnumValue(ServerOnlyExecution)
    DefineUEnumValue(ServerOnly)
};

class UGameplayAbility : public UObject
{
    DefineUnrealClass(UGameplayAbility, GameplayAbilities)
    DefineUFunction(K2_EndAbility)
    DefineUFunction(K2_CancelAbility)

public:
    // The effect CommitAbility applies to its owner as its cooldown (its granted tags are what CheckCooldown tests): a
    // hero ability's, a gadget's (GA_AirStrike: GE_AirStrike_Cooldown), or null for one without a cooldown.
    DefineUProperty(UClass*, CooldownGameplayEffectClass)
    DefineUProperty(FGameplayTagContainer, AbilityTags)
    DefineUProperty(FGameplayTagContainer, ActivationBlockedTags)
    DefineUProperty(FGameplayTagContainer, ActivationRequiredTags)
    // This activation's, of an instanced ability.
    DefineUStructProperty(FGameplayAbilityActivationInfo, CurrentActivationInfo)
    static bool HasCurrentActivationInfo() { return Member_CurrentActivationInfo.IsAvailable(); }
    DefineUProperty(uint8_t, NetExecutionPolicy)
    DefineUProperty(uint8_t, InstancingPolicy)
    DefineUProperty(EGameplayAbilityNetSecurityPolicy, NetSecurityPolicy)
    // The montage the ability plays (Epic's SetCurrentMontage, which UAbilitySystemComponent::PlayMontage calls), what
    // AFortPawn::TriggerAbilityFromAnimation finds the ability by.
    DefineUProperty(UAnimMontage*, CurrentMontage)
    // Set while the (instanced) ability is active, from its ActivateAbility to its EndAbility.
    DefineUProperty(bool, bIsActive)

    // DoesAbilitySatisfyTagRequirements' owner checks, in words: the owned tags among ActivationBlockedTags and the
    // ActivationRequiredTags the owner lacks (empty when both pass or the build doesn't reflect them).
    FString DescribeTagRequirements(const FGameplayTagContainer& OwnedTags) const;
    // The AbilityTags, in words.
    FString DescribeAbilityTags() const;
    // The AbilityTags a block is on for the player (AFortPlayerController::CanPerformAction, which asks the ability
    // system's AreAbilityTagsBlocked), in words; empty when none is, or without that slot or a Fortnite player controller.
    FString DescribeBlockedAbilityTags(AController* Controller) const;
    // Epic's: true while the (instanced) ability is active; false where the build doesn't reflect bIsActive.
    bool IsActive() const;
    // The InstancingPolicy and NetExecutionPolicy values, or -1 when the build doesn't reflect them.
    int32_t GetInstancingPolicyValue() const;
    int32_t GetNetExecutionPolicyValue() const;
    // The NetSecurityPolicy lets no client start the ability; false where the build doesn't reflect the policy.
    bool IsServerOnlyExecution() const;

    void K2_EndAbility();
    // CancelAbility on the current activation, replicated: K2_OnEndAbility runs with bWasCancelled, on the server and on
    // the owner's client.
    void K2_CancelAbility();
};
