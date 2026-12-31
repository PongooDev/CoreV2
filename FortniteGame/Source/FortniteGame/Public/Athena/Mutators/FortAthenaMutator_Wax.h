#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Engine/NetSerialization.h"
#include "GameplayTagContainer.h"
#include "StructArray.h"

class AController;
class AFortPickup;
class AFortPlayerPawnAthena;
class AFortPlayerStateAthena;
class UAthenaCharacterItemDefinition;
class UCustomCharacterPart;
class UFortWorldItemDefinition;
class UWorld;
struct FRotator;
struct FVector;

// One gender's suit (OverrideParts; Mutator_Wax_C: CP_Athena_Body_M_AssassinSuit / CP_Body_Commando_F_AssassinSuit, and for
// a headless outfit a head and Hat_None as DefaultParts).
struct FWaxPartOverrideData
{
    DefineUnrealStruct(FWaxPartOverrideData, FortniteGame)
    // EFortCustomGender, compared with the outfit hero's UFortWorkerType::Gender.
    DefineUProperty(uint8_t, Gender)
    DefineUProperty(TArray<UCustomCharacterPart*>, PartsToSwapIn)
    DefineUProperty(TArray<UCustomCharacterPart*>, DefaultParts)
};

// A player's tokens and lives.
struct FWaxPlayerDataEntry : public FFastArraySerializerItem
{
    DefineUnrealStruct(FWaxPlayerDataEntry, FortniteGame)
    DefineUProperty(AFortPlayerStateAthena*, PlayerState)
    DefineUProperty(int32_t, TokenBasedPlacement)
    DefineUProperty(int32_t, CurrentTokens)
    DefineUProperty(int32_t, CurrentLives)
    static bool IsAvailable() { return Member_PlayerState.IsAvailable() && Member_TokenBasedPlacement.IsAvailable() && Member_CurrentTokens.IsAvailable() && Member_CurrentLives.IsAvailable(); }
};

struct FWaxPlayerDataArray : public FFastArraySerializer
{
    DefineUnrealStruct(FWaxPlayerDataArray, FortniteGame)
    DefineUStructArrayProperty(FWaxPlayerDataEntry, Entries)
    static bool IsAvailable() { return Member_Entries.IsAvailable(); }
};

// 9.01's Wick's Bounty (Playlist_Wax_Solo, _Duos, _Squads; Mutator_Wax_C). Each player's tokens and lives are an entry
// of the mutator's PlayerData (FWaxPlayerDataEntry: CurrentTokens, CurrentLives, TokenBasedPlacement). 9.01 (CL-6428087)
// keeps all of it native:
// - the entry: its answer to AFortGameModeZone::GetStartingItems (FortGameModeAthena_GetInventoryOverride, slot 0xFB,
//   0x11095A0) adds a player who has none, with LivesToStartPlayerWith lives, and sets their tokens to at least
//   TokensToStartWith (SetTokensForPlayer, 0x111D460). Nothing left in the build calls GetStartingItems (AFortGameModeAthena::
//   GiveMutatorStartingItems is Core's call of it); a player with no entry has no lives and no tokens.
// - the payout: FortGameStateAthena_OnClientPawnLoaded (slot 0x116, 0x110ABF0), which the game state asks of its mutators
//   (slot 0x123, 0x105E520) from AFortPlayerController::ServerClientPawnLoaded_Implementation (0x17BC580), binds
//   CommonDeadPawn (0x10FED40) to the new pawn's OnFortPlayerDied. It takes a life, and gives the dead player's tokens to
//   the player state in their DeathInfo.Downer (another team's, the death stored: bInitialized), else drops them as an
//   AFortGameModePickup_Wax where they died.
// - SetTokensForPlayer: the player state's Score, the visibility tier's gameplay effects (VisibilityModifiers, 0x111A300) and
//   the three leaders above the threshold (First/Second/ThirdPlaceIfAboveThreshold). The game mode's Tick (0x10361C0)
//   checks the team scores against GetScoringModeWinningGoal (slot 0xFD: TokensToWin; MutatorControlledGoalScore,
//   0x100D1C0) and then asks the mutators' PostTick (slot 0xCD, 0x11062E0), whose team sum (0x1124A50) and leaders
//   (TeamLeadersInOrder, 0x111A5E0) replicate.
// - the lives: the game state's IsRespawningAllowed (slot 0x125) asks slot 0xE5 (0x110A960, CurrentLives > 0), and the
//   respawn invalidation timer (0x1095C90) takes out a player whose last life CommonDeadPawn took.
class AFortAthenaMutator_Wax : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_Wax, FortniteGame)

public:
    static AFortAthenaMutator_Wax* GetCurrent(UWorld* World);

    // The game state's ask of each mutator once a client says its pawn has loaded (ServerClientPawnLoaded). Core's: a
    // player bot has no client, so its new pawn is told here (FCoreAthenaBotController::SpawnPawnAt); the mutator reads
    // only the controller's Pawn and its team's controllers.
    void FortGameStateAthena_OnClientPawnLoaded(AController* Controller);

    // From 9.01: the slot of FortGameStateAthena_OnClientPawnLoaded. Nothing on builds without the mutator. From the build that
    // lost them (15.30's Mando's Bounty, whose mutator is a child), the two bodies below and the coin's too.
    static void HookNatives();

    // Whether the build lost SetupInitialPlayerDataForPlayer and SpawnWaxPickup, and Core has what their bodies need. The builds
    // up to 13.00 have both, within the functions that call them.
    static bool IsPlayerSetupStripped();

    // 13.00's (0x1F3D560): a player who has no entry gets one, with the lives and tokens to start with. One who has one keeps it,
    // with at least the tokens to start with. No item. Called where the match's own call of GetStartingItems is.
    int32_t FortGameModeAthena_GetInventoryOverride(bool bInitialSpawn, AController* NewPlayer);
    // 15.30 calls it nowhere. The answer above is what held its body.
    void SetupInitialPlayerDataForPlayer(AFortPlayerStateAthena* PlayerState);

    // The coins a player leaves who had no eliminator, which CommonDeadPawn (15.30 0x232A4C0) asks for. 13.00's body is in it
    // (0x1F36C10).
    void SpawnWaxPickup(const FVector& Location, const FRotator& Rotation, int32_t NumTokens, AFortPlayerPawnAthena* DeadPawn);
    // Core's: one coin of it.
    AFortPickup* SpawnOneWaxPickup(const FVector& Location, const FRotator& Rotation, int32_t NumTokens, AFortPlayerPawnAthena* DeadPawn);

    // The build's own (15.30 0x233E600, 21.40 0x1493D72A0): the tier, the places, the leaders and the player's score go with it.
    void SetTokensForPlayer(AFortPlayerStateAthena* PlayerState, int32_t NewTokens);
    // The build's own: the dead player's eliminator, null for one of their team, the storm or a fall.
    AFortPlayerStateAthena* GetKillerOfDeadPlayerIfEnemy(AFortPlayerStateAthena* DeadPlayer);
    FWaxPlayerDataEntry* FindPlayerData(const AFortPlayerStateAthena* PlayerState);
    int32_t GetTokensForPlayer(const AFortPlayerStateAthena* PlayerState);
    // Core's: whether the player's next death takes their last life, by the build's own rules: lives count while
    // LivesToStartPlayerWith is above 0 (15.30 IsRespawningAllowed 0x2330FB0, CommonDeadPawn 0x232A4C0), and one that dies with 1
    // left is out (ShouldDropItem 0x23338E0).
    bool IsOnLastLife(const AFortPlayerStateAthena* PlayerState);

    DefineUStructProperty(FWaxPlayerDataArray, PlayerData)

protected:
    DefineUFunction(CommonDeadPawn)
    DefineUFunction(ShouldBeUI_Visible)

    // Core's: the level the settings by team size are read at, as the build's TokensToWin is (15.30 0x2336D80): 0 alone, 1 in
    // duos, 3 in trios, 2 in any other squad.
    float GetTeamSizeLevel() const;
    int32_t GetTeamSize() const;

    // Set where IsPlayerSetupStripped.
    static inline int32_t CommonDeadPawnIndex = -1;
    static int32_t SpawnWaxPickupIndex() { return CommonDeadPawnIndex - 6; }

    // 21.40's FortGameStateAthena_GatherCustomCharacterPartOverrides: the suit a wearer of Character puts on over its
    // outfit's parts (each part takes the place of the part of its type). The build's own (9.41 CL-7609292 slot 0x120,
    // 0x1270040) takes the player controller and reads the outfit from its CosmeticLoadoutPC: AFortPlayerState's
    // ApplyCharacterCustomization asks the game state's mutators only for a player state a player controller owns, so a
    // player bot never wore the suit. Core asks this one with the bot's outfit. As the build's: nothing unless
    // ShouldSwapSkins (Wax.SuitBoolean), nothing for an outfit with one of SkinMetaTagsToSkip among its MetaTags (John Wick
    // himself), else the OverrideParts entry of the hero's gender: its DefaultParts for a Cosmetics.MetaTags.Trait.Headless
    // outfit, then its PartsToSwapIn.
    void FortGameStateAthena_GatherCustomCharacterPartOverrides(UAthenaCharacterItemDefinition* Character, TArray<UCustomCharacterPart*>& OutParts) const;

private:
    static void HookPlayerSetup();
    static void SpawnWaxPickupHK(AFortAthenaMutator_Wax* This, const FVector& Location, const FRotator& Rotation, int32_t NumTokens, AFortPlayerPawnAthena* DeadPawn);

    DefineUStructProperty(FScalableFloat, LivesToStartPlayerWith)
    DefineUStructProperty(FScalableFloat, TokensToStartWith)
    DefineUProperty(UFortWorldItemDefinition*, PickupItemDef)
    DefineUProperty(UClass*, TokenPickupClass)
    DefineUStructProperty(FScalableFloat, ShouldSwapSkins)
    DefineUProperty(FGameplayTagContainer, SkinMetaTagsToSkip)
    DefineUStructArrayProperty(FWaxPartOverrideData, OverrideParts)
};
