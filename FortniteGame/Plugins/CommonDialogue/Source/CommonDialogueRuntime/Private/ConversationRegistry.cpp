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

UConversationNode* UConversationRegistry::GetRuntimeNodeFromGUID(const FGuid& NodeGUID) const
{
    for (const TPair<FGuid, UConversationNode*>& Pair : GetReachableNodes())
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
    for (const TPair<FGameplayTag, FConversationEntryList>& Pair : GetEntries())
    {
        if (Pair.Key == EntryPoint)
        {
            for (const FGuid& EntryPointGUID : Pair.Value.DestinationList)
            {
                Result.Append(GetOutputLinkGUIDs(EntryPointGUID));
            }
        }
    }
    return Result;
}

TArray<FGuid> UConversationRegistry::GetOutputLinkGUIDs(const FGuid& SourceGUID) const
{
    UConversationNode* const SourceNode = GetRuntimeNodeFromGUID(SourceGUID);
    return SourceNode && SourceNode->IsA<UConversationNodeWithLinks>() ? static_cast<UConversationNodeWithLinks*>(SourceNode)->OutputConnections : TArray<FGuid>();
}
