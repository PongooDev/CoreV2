#pragma once

#include "Containers/Map.h"
#include "Containers/ScriptMap.h"
#include "ConversationTypes.h"
#include "Reflection.h"
#include "UObject/AssetPtr.h"
#include "UObject/Object.h"

class UConversationNode;
class UWorld;

// The registry's own to 15.10, where it holds DestinationList alone (0x10 bytes). In 15.20 (0x18) EntryTag comes first and only the
// databases have it.
struct FConversationEntryList
{
    DefineMovedUnrealStruct(FConversationEntryList, CommonConversationRuntime, CommonDialogueRuntime)
};

struct FNetSerializeScriptStructCache_ConvVersion
{
    DefineMovedUnrealStruct(FNetSerializeScriptStructCache_ConvVersion, CommonConversationRuntime, CommonDialogueRuntime)
};

class UConversationDatabase : public UObject
{
    DefineMovedUnrealClass(UConversationDatabase, CommonConversationRuntime, CommonDialogueRuntime)

public:
    // TMap<FGuid, UConversationNode*>, from 15.20. In the registry before.
    DefineUProperty(FScriptMap, ReachableNodeMap)

    static bool HasReachableNodeMap() { return StaticClass() && Member_ReachableNodeMap.IsAvailable(); }
};

// The world's conversations: the engine fills the maps, on a server as on a client. From 15.20 a character's component does, where
// it begins play (CL-15070882 0x24F1DB0: LoadConversationsFor, and the preload of its databases).
class UConversationRegistry : public UObject
{
    DefineMovedUnrealClass(UConversationRegistry, CommonConversationRuntime, CommonDialogueRuntime)

public:
    // TMap<FGameplayTag, FConversationEntryList> and TMap<FGuid, UConversationNode*>, read through the two below. To 15.10.
    DefineUProperty(FScriptMap, EntryMap)
    DefineUProperty(FScriptMap, ReachableNodeMap)

    static UConversationRegistry* GetFromWorld(const UWorld* World);

    // False where neither of the two layouts is the build's.
    static bool IsAvailable();

    TArray<FGuid> GetEntryPointGUIDs(const FGameplayTag& EntryPoint) const;
    UConversationNode* GetRuntimeNodeFromGUID(const FGuid& NodeGUID) const;
    TArray<FGuid> GetOutputLinkGUIDs(const FGameplayTag& EntryPoint) const;
    TArray<FGuid> GetOutputLinkGUIDs(const FGuid& SourceGUID) const;

private:
    // Epic's unreflected members from 15.20, in Epic's order after ConversationChoiceDataStructCache (0x30 to 0x90). They end where
    // the class does (CL-15070882: 0x1D8), which IsAvailable checks.
    struct FDependencyGraph
    {
        TMap<FSoftObjectPtr::FSoftObjectPath, TArray<FSoftObjectPtr::FSoftObjectPath>> RuntimeDependencyGraph;
        TMap<FGameplayTag, TArray<FSoftObjectPtr::FSoftObjectPath>> EntryTagToConversations;
        TMap<FGameplayTag, TArray<FGuid>> EntryTagToEntryList;
        TMap<FGuid, FSoftObjectPtr::FSoftObjectPath> NodeGuidToConversation;
        bool bDependenciesBuilt;
    };
    static_assert(sizeof(FDependencyGraph) == 0x148);

    const FDependencyGraph& GetDependencyGraph() const;
    UConversationDatabase* GetConversationFromNodeGUID(const FGuid& NodeGUID) const;

    // Walked rather than looked up: the engine's hashes of an FGuid and an FName are the build's own.
    const TMap<FGameplayTag, TArray<FGuid>>& GetEntries() const;
};
