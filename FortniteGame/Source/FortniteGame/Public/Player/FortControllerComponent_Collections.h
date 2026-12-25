#pragma once

#include "Online/FortMcpProfileCollections.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"
#include "UObject/Stack.h"

class AFortPlayerController;
struct FFortItemEntry;
struct FGameplayTag;

// The player's collections, 14.00's Fishing Collection the first. The flopping fish's Blueprint reports each catch
// (OnFishCollected, whose native is empty) and shows the player what it answers.
class UFortControllerComponent_Collections : public UFortControllerComponent
{
    DefineUnrealClass(UFortControllerComponent_Collections, FortniteGame)
    DefineUFunction(OnFishCollected)

public:
    // Null where the build's fish have no collection.
    static UFortControllerComponent_Collections* Get(const AFortPlayerController* Controller);
    // Whether the build's OnFishCollected answers with what the catch is to the collection. 13.30's and 13.40's doesn't.
    static bool ReportsCatches();

    void OnFishCollected(const FFortItemEntry& ItemEntry, const FFortMcpCollectedFishProperties& FishProperties, FGameplayTag& OutFishCollectionTag, FGameplayTag& OutAnalyticsTag, EFortCollectedState& OutNewSeenState);

    // Core's names from here on. Adds a catch to the player's collection for the match, and tells their client.
    EFortCollectedState AddCollected(const FString& Variant, const TArray<FString>& ContextTags, const FFortMcpCollectedFishProperties& Props);
    // Tells the quests of a collection the catch leaves complete.
    void SendCollectionStatEvent(const FGameplayTag& Variant);
    // The player has looked at a new kind. Variant is the client's: it only finds one the player has.
    void MarkSeen(const FString& Variant);
    // The player's match is over: what it added goes to the collections profile.
    void FlushPending();

    static void HookNatives();

private:
    DECLARE_FUNCTION(execOnFishCollected);
};
