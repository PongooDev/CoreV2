#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "GameplayTagContainer.h"
#include "StructArray.h"

class AController;
class AFortPlayerPawnAthena;
class UAthenaCharacterItemDefinition;
class UCustomCharacterPart;
class UWorld;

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

// 9.01's Wick's Bounty (Playlist_Wax_Solo, _Duos, _Squads; Mutator_Wax_C). Each player's tokens and lives are an entry
// of the mutator's PlayerData (FWaxPlayerDataEntry: CurrentTokens, CurrentLives, TokenBasedPlacement). 9.01 (CL-6428087)
// keeps all of it native:
// - the entry: its answer to AFortGameModeZone::GetStartingItems (FortGameModeAthena_GetInventoryOverride, slot 0xFB,
//   0x11095A0) adds a player who has none, with LivesToStartPlayerWith lives, and sets their tokens to at least
//   TokensToStartWith (SetTokens, 0x111D460). Nothing left in the build calls GetStartingItems (AFortGameModeAthena::
//   GiveMutatorStartingItems is Core's call of it); a player with no entry has no lives and no tokens.
// - the payout: FortGameStateAthena_OnClientPawnLoaded (slot 0x116, 0x110ABF0), which the game state asks of its mutators
//   (slot 0x123, 0x105E520) from AFortPlayerController::ServerClientPawnLoaded_Implementation (0x17BC580), binds
//   CommonDeadPawn (0x10FED40) to the new pawn's OnFortPlayerDied. It takes a life, and gives the dead player's tokens to
//   the player state in their DeathInfo.Downer (another team's, the death stored: bInitialized), else drops them as an
//   AFortGameModePickup_Wax where they died.
// - SetTokens: the player state's Score, the visibility tier's gameplay effects (VisibilityModifiers, 0x111A300) and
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

    // From 9.01: the slot of FortGameStateAthena_OnClientPawnLoaded. Nothing on builds without the mutator.
    static void HookNatives();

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
    DefineUStructProperty(FScalableFloat, ShouldSwapSkins)
    DefineUProperty(FGameplayTagContainer, SkinMetaTagsToSkip)
    DefineUStructArrayProperty(FWaxPartOverrideData, OverrideParts)
};
