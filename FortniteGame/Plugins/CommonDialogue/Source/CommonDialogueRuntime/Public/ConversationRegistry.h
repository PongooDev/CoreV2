#pragma once

#include "Containers/Map.h"
#include "Containers/ScriptMap.h"
#include "ConversationTypes.h"
#include "Reflection.h"
#include "UObject/Object.h"

class UConversationNode;
class UWorld;

struct FConversationEntryList
{
    DefineUnrealStruct(FConversationEntryList, CommonDialogueRuntime)

    TArray<FGuid> DestinationList;
};

static_assert(sizeof(FConversationEntryList) == 0x10);

// The world's conversations: the engine fills both maps, on a server as on a client.
class UConversationRegistry : public UObject
{
    DefineUnrealClass(UConversationRegistry, CommonDialogueRuntime)

public:
    // TMap<FGameplayTag, FConversationEntryList> and TMap<FGuid, UConversationNode*>, read through the two below.
    DefineUProperty(FScriptMap, EntryMap)
    DefineUProperty(FScriptMap, ReachableNodeMap)

    static UConversationRegistry* GetFromWorld(const UWorld* World);

    UConversationNode* GetRuntimeNodeFromGUID(const FGuid& NodeGUID) const;
    TArray<FGuid> GetOutputLinkGUIDs(const FGameplayTag& EntryPoint) const;
    TArray<FGuid> GetOutputLinkGUIDs(const FGuid& SourceGUID) const;

private:
    // Walked rather than looked up: the engine's hashes of an FGuid and an FName are the build's own.
    const TMap<FGameplayTag, FConversationEntryList>& GetEntries() const { return reinterpret_cast<const TMap<FGameplayTag, FConversationEntryList>&>(GetMember_EntryMap()); }
    const TMap<FGuid, UConversationNode*>& GetReachableNodes() const { return reinterpret_cast<const TMap<FGuid, UConversationNode*>&>(GetMember_ReachableNodeMap()); }
};
