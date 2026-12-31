#pragma once

#include "Online/FortMcpProfileCollections.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"
#include "UObject/Stack.h"

class AFortPlayerController;
class UFortTandemCharacterData;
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
    // 15.00's characters. A player talks to one or hurts one, who is Actor.
    // Core's name: whether the player has met the character, in this match or before.
    bool HasMetCharacter(const FGameplayTag& Character) const;
    void OnCharacterEncountered(const FGameplayTag& Character, const AActor* Actor, ECharacterEncounterType EncounterType);
    // The same for whatever a player hurts: only a character of the collection counts.
    void OnActorAttacked(AActor* Actor);
    // Whether the build's bot controller tells of an attacked character itself (HookAttackedCall).
    static bool IsToldOfAttacks();
    // The character of the season's collection with that tag; null without one.
    const UFortTandemCharacterData* FindCharacterData(const FGameplayTag& Character) const;
    // Every character of the season's collection whose tag has TagMatch in it, met at all its places. How many there are.
    int32_t AddMatchingCharacters(const FString& TagMatch);
    // The characters of the season's collection, and how many of them the player has met.
    int32_t CountCharacters(int32_t& OutMet) const;
    // Adds a character met at Places, some of the NumListed places it is listed at. An attack counts only with a new place.
    EFortCollectedState AddMetCharacter(const FString& Variant, const TArray<FString>& Places, int32_t NumListed, bool bAttack);
    // The character gave the player a quest, or the player completed one of its.
    void AddCharacterQuest(const FString& Variant, bool bCompleted);
    // Tells the quests of a collection the catch leaves complete.
    void SendCollectionStatEvent(const FGameplayTag& Variant);
    // The player has looked at a new kind. Variant is the client's: it only finds one the player has.
    void MarkSeen(const FString& Variant);
    // The player's match is over: what it added goes to the collections profile.
    void FlushPending();

    static void HookNatives();

private:
    static void HookAttackedCall();
    DECLARE_FUNCTION(execOnFishCollected);
};
