#include "pch.h"
#include "ConversationRegistry.h"
#include "ConversationNode.h"
#include "Engine/World.h"
#include "ReflectionParams.h"
#include "UObject/UObjectGlobals.h"

UConversationRegistry* UConversationRegistry::GetFromWorld(const UWorld* World)
{
    UClass* const Class = StaticClass();
    UClass* const LibraryClass = Class ? FindObject<UClass>(nullptr, L"/Script/Engine.SubsystemBlueprintLibrary") : nullptr;
    UObject* const Library = LibraryClass ? LibraryClass->GetDefaultObject() : nullptr;
    Reflection::FParams Params(Library ? Library->FindFunction(FName(L"GetWorldSubsystem", FNAME_Find)) : nullptr);
    if (!World || !Params.Set(L"ContextObject", static_cast<UObject*>(const_cast<UWorld*>(World))) || !Params.Set(L"Class", reinterpret_cast<UObject*>(Class))
        || !Params.Call(Library))
    {
        return nullptr;
    }
    return static_cast<UConversationRegistry*>(Params.Take<UObject*>(L"ReturnValue"));
}

bool UConversationRegistry::IsAvailable()
{
    const UScriptStruct* const EntryList = StaticClass() ? FConversationEntryList::StaticStruct() : nullptr;
    if (!EntryList)
    {
        return false;
    }
    if (Member_EntryMap.IsAvailable())
    {
        return Member_ReachableNodeMap.IsAvailable() && EntryList->GetStructureSize() == sizeof(TArray<FGuid>);
    }
    const UScriptStruct* const ChoiceDataStructCache = FNetSerializeScriptStructCache_ConvVersion::StaticStruct();
    return UConversationDatabase::HasReachableNodeMap() && ChoiceDataStructCache
        && static_cast<size_t>(StaticClass()->GetStructureSize())
            == StaticClass()->GetSuperClass()->GetStructureSize() + ChoiceDataStructCache->GetStructureSize() + sizeof(FDependencyGraph);
}

const UConversationRegistry::FDependencyGraph& UConversationRegistry::GetDependencyGraph() const
{
    return *reinterpret_cast<const FDependencyGraph*>(reinterpret_cast<uintptr_t>(this) + StaticClass()->GetStructureSize() - sizeof(FDependencyGraph));
}

const TMap<FGameplayTag, TArray<FGuid>>& UConversationRegistry::GetEntries() const
{
    return Member_EntryMap.IsAvailable() ? reinterpret_cast<const TMap<FGameplayTag, TArray<FGuid>>&>(GetMember_EntryMap()) : GetDependencyGraph().EntryTagToEntryList;
}

TArray<FGuid> UConversationRegistry::GetEntryPointGUIDs(const FGameplayTag& EntryPoint) const
{
    for (const TPair<FGameplayTag, TArray<FGuid>>& Pair : GetEntries())
    {
        if (Pair.Key == EntryPoint)
        {
            return Pair.Value;
        }
    }
    return TArray<FGuid>();
}

UConversationDatabase* UConversationRegistry::GetConversationFromNodeGUID(const FGuid& NodeGUID) const
{
    for (const TPair<FGuid, FSoftObjectPtr::FSoftObjectPath>& Pair : GetDependencyGraph().NodeGuidToConversation)
    {
        if (Pair.Key == NodeGUID)
        {
            // The path's object, loaded where it isn't yet, as Epic's (15.20 CL-15070882 0xB871E0).
            const FString Path = Pair.Value.AssetPathName.ToString();
            UConversationDatabase* const Loaded = FindObject<UConversationDatabase>(nullptr, *Path);
            return Loaded ? Loaded : LoadObject<UConversationDatabase>(nullptr, *Path);
        }
    }
    return nullptr;
}

UConversationNode* UConversationRegistry::GetRuntimeNodeFromGUID(const FGuid& NodeGUID) const
{
    const FScriptMap* ReachableNodes = nullptr;
    if (Member_ReachableNodeMap.IsAvailable())
    {
        ReachableNodes = &GetMember_ReachableNodeMap();
    }
    else if (const UConversationDatabase* const Conversation = GetConversationFromNodeGUID(NodeGUID))
    {
        ReachableNodes = &Conversation->GetMember_ReachableNodeMap();
    }
    if (!ReachableNodes)
    {
        return nullptr;
    }
    for (const TPair<FGuid, UConversationNode*>& Pair : reinterpret_cast<const TMap<FGuid, UConversationNode*>&>(*ReachableNodes))
    {
        if (Pair.Key == NodeGUID)
        {
            return Pair.Value;
        }
    }
    return nullptr;
}

TArray<FGuid> UConversationRegistry::GetOutputLinkGUIDs(const FGameplayTag& EntryPoint) const
{
    // The map holds the entry point nodes; the conversation starts at what they lead to.
    TArray<FGuid> Result;
    for (const FGuid& EntryPointGUID : GetEntryPointGUIDs(EntryPoint))
    {
        Result.Append(GetOutputLinkGUIDs(EntryPointGUID));
    }
    return Result;
}

TArray<FGuid> UConversationRegistry::GetOutputLinkGUIDs(const FGuid& SourceGUID) const
{
    UConversationNode* const SourceNode = GetRuntimeNodeFromGUID(SourceGUID);
    return SourceNode && SourceNode->IsA<UConversationNodeWithLinks>() ? static_cast<UConversationNodeWithLinks*>(SourceNode)->OutputConnections : TArray<FGuid>();
}
