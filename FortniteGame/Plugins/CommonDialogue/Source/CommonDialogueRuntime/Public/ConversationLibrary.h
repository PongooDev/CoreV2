#pragma once

#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "UObject/AssetPtr.h"
#include "UObject/Object.h"

class AActor;
class UConversationInstance;

class UConversationSettings : public UObject
{
    DefineUnrealClass(UConversationSettings, CommonDialogueRuntime)

public:
    DefineUProperty(TAssetSubclassOf<UClass>, ConversationInstanceClass)
};

class UConversationLibrary : public UObject
{
    DefineUnrealClass(UConversationLibrary, CommonDialogueRuntime)
    DefineUFunction(StartConversation)

public:
    static UConversationInstance* StartConversation(FGameplayTag ConversationEntryTag, AActor* Instigator, FGameplayTag InstigatorTag, AActor* Target, FGameplayTag TargetTag);

    // The function's own native, and the game's calls of it when a player talks to a character.
    static void HookNatives();
};
