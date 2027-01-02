#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/ScriptMap.h"
#include "Containers/UnrealString.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "UObject/AssetPtr.h"
#include "UObject/Object.h"

class AActor;
class AController;
class UFortItemDefinition;

// What an effect gave, for the client's notification: ItemDefinitionPath and Count, as the intact ones write them
// (UFortControllerEffect_GiveResource, 16.00 CL-15685441 0x455A2B4).
struct FEffectUIParameters
{
    TMap<FString, FString> ParameterKeyValuePairs;
};

struct FEffectRequestContext
{
    DefineUnrealStruct(FEffectRequestContext, FortniteGame)

public:
    // The character's, for a gift.
    DefineUProperty(AController*, InstigatingController)
    DefineUProperty(FGameplayTagContainer, SourceTags)
    DefineUProperty(FGameplayTagContainer, TargetTags)
    DefineUProperty(FGameplayTagContainer, ContextTags)

    // Unreflected, right after ContextTags (16.00 +0x68): where the effects put what they gave; null for nobody asks.
    TArray<FEffectUIParameters>*& OutUIParameters() const
    {
        return *reinterpret_cast<TArray<FEffectUIParameters>**>(reinterpret_cast<uintptr_t>(&GetMember_ContextTags()) + sizeof(FGameplayTagContainer));
    }
};

// Who else a condition is about (from 16.40): a condition set to bResolveQuestDetailsFromServiceProvider reads its quest from
// OtherActor, the character (CL-16218553 0x4851AA0).
struct FControllerRequirementTestContext
{
    DefineUnrealStruct(FControllerRequirementTestContext, FortniteGame)

public:
    DefineUProperty(AController*, OtherController)
    DefineUProperty(AActor*, OtherActor)
};

class UFortControllerRequirement : public UObject
{
    DefineUnrealClass(UFortControllerRequirement, FortniteGame)
    DefineUFunction(IsRequirementMet)
    DefineUFunction(IsRequirementMetInternal)

public:
    bool IsRequirementMet(AController* Controller, AActor* OtherActor = nullptr, AController* OtherController = nullptr) const;
};

// Something done to a player's controller (from 16.00): what a character's gift is made of.
class UFortControllerEffect : public UObject
{
    DefineUnrealClass(UFortControllerEffect, FortniteGame)
    DefineUFunction(ApplyEffect)
    DefineUFunction(ApplyEffectInternal)

public:
    // The build's, which calls the class's ApplyEffectInternal.
    void ApplyEffect(AController* TargetController, AController* InstigatingController, const FGameplayTag& ContextTag, TArray<FEffectUIParameters>& OutUIParameters) const;
};

// The item a character gives; the class has no body of its own on the client.
class UFortControllerEffect_NPCGiveItem : public UFortControllerEffect
{
    DefineUnrealClass(UFortControllerEffect_NPCGiveItem, FortniteGame)

public:
    static void HookVTable();

private:
    static void ApplyEffectInternal_ImplementationHK(const UFortControllerEffect_NPCGiveItem* Effect, AController* TargetController, const FEffectRequestContext& RequestContext);
};

// How a gift is shown to its player.
class UGiftUINotificationHandler : public UObject
{
    DefineUnrealClass(UGiftUINotificationHandler, FortniteGame)
};

class UFortUINotificationHandler_ReceivedGiftItem : public UGiftUINotificationHandler
{
    DefineUnrealClass(UFortUINotificationHandler_ReceivedGiftItem, FortniteGame)

public:
    DefineUProperty(bool, bCanGenerateMultipleNotifications)
};

struct FConversationGiftTypeDefinition
{
    DefineUnrealStruct(FConversationGiftTypeDefinition, FortniteGame)

public:
    // EContextRequirementMatchPolicy
    DefineUProperty(uint8_t, RequirementMatchPolicy)
    DefineUProperty(TArray<UFortControllerRequirement*>, Requirements)
    DefineUProperty(TArray<UFortControllerEffect*>, Effects)
    DefineUProperty(UGiftUINotificationHandler*, UINotificationType)

    // Core's name.
    bool AreRequirementsMet(AController* Controller, AActor* OtherActor) const;
};

class UFortConversationGiftTypeDefinitions : public UObject
{
    DefineUnrealClass(UFortConversationGiftTypeDefinitions, FortniteGame)

public:
    // TMap<FGameplayTag, FConversationGiftTypeDefinition>
    DefineUProperty(FScriptMap, GiftDefinitionsByGiftTag)

    // Core's name: null for a tag without one.
    const FConversationGiftTypeDefinition* Find(const FGameplayTag& GiftTag) const;
};
