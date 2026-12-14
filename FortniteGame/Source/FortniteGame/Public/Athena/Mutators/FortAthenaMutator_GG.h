#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Containers/Map.h"
#include "GameplayEffect.h"
#include "Reflection.h"
#include "UObject/Stack.h"

class AController;
class AFortPlayerStateAthena;
class UFortWeaponItemDefinition;
class UWorld;

// One weapon of Gun Game's progression: Weapon, given at the AwardAtElim elimination tier while Enabled (both
// playlist curves, AthenaCompositeGD_GG's GG.WeaponEntry.*).
struct FGunGameGunEntry
{
    DefineUnrealStruct(FGunGameGunEntry, FortniteGame)
    DefineUProperty(UFortWeaponItemDefinition*, Weapon)
    DefineUStructProperty(FScalableFloat, Enabled)
    DefineUStructProperty(FScalableFloat, AwardAtElim)
};

// What the mutator gave a player (PlayerData's value, 0x10 from 9.20 to 11.00).
struct FGunGamePlayerData
{
    DefineUnrealStruct(FGunGamePlayerData, FortniteGame)

    TArray<UFortWeaponItemDefinition*> CurrentlyAssignedWeapons;
};
static_assert(sizeof(FGunGamePlayerData) == 0x10);

// Gun Game (from 9.20): 10.40's Arsenal (Playlist_Gungame_Reverse, GgAbilityModifier_Reverse's GGMutator_Inverse_C,
// GameIsReverse 1), also in 11.00. Each player holds the weapons of their elimination tier, the game's KillScore turned
// into an AwardAtElim key, and the next tier's replace them with each elimination.
//
// The client build keeps the clients' half (10.40 CL-9380822; 11.00 is the same code): BeginPlay (0x12F45C0, slot 0x60)
// builds AwardEntriesAtElimMap, the sorted keys (21.40's ElimsResultingInWeaponAward), HighestElimToAwardWeaponAt and
// ScoreToWin from WeaponEntries (0x130C010) and binds OnGamePhaseChanged to the game state's on every machine.
// OnGamePhaseChanged (0x1306DC0) does something only off the authority (Role != ROLE_Authority): the intro messages,
// then a timer (0x12F6D00) that binds each player state's native OnKillScoreChanged to the HUD's handler (0x1308890,
// OnLocal/OnOtherPlayerAwardedWeapon). The tier lookup is 0x13034A0. The game state's ShouldDropItem override (0x1301400)
// keeps a player's PlayerData weapons. Nothing on the server gives the weapons (the overrides are the HUD's, the score,
// the ammo and the drops), so a player had only the pickaxe (CoreV2 #888).
class AFortAthenaMutator_GG : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_GG, FortniteGame)
    DefineUFunction(OnGamePhaseChanged)

public:
    DefineUStructProperty(FScalableFloat, GameIsReverse)
    DefineUStructArrayProperty(FGunGameGunEntry, WeaponEntries)

private:
    // TMap<AFortPlayerStateAthena*, FGunGamePlayerData>: a TMap can't be copied, so it has no DefineUProperty accessors.
    using FPlayerDataMap = TMap<AFortPlayerStateAthena*, FGunGamePlayerData>;
    static inline Reflection::FMemberInfo Member_PlayerData{ &StaticReflectionOwner, TEXT("PlayerData"), sizeof(FPlayerDataMap), Reflection::EMemberKind::Value };
    FPlayerDataMap& GetPlayerData() const { return Reflection::AccessMember<FPlayerDataMap>(this, Member_PlayerData); }

public:
    static bool HasGunGameMembers();

    // The match's Gun Game mutator, among the game state's GameplayMutators; null outside Gun Game.
    static AFortAthenaMutator_GG* GetCurrent(UWorld* World);

    // The mutator's answer to the game mode's GetStartingItems (FortGameModeAthena.cpp's GiveMutatorStartingItems): the first
    // tier's weapons as the player leaves the bus (bInitialSpawn). The build's override (11.11 0x143C540) is emptied.
    void FortGameModeAthena_GetInventoryOverride(bool bInitialSpawn, AController* Controller);

    // The game state's phase changed (its OnGamePhaseChanged, which BeginPlay binds on every machine). The build's body
    // does nothing on the authority; Core's: from SafeZones, the tier weapons of whoever has none yet.
    void OnGamePhaseChanged(uint8_t Phase);
    DECLARE_FUNCTION(execOnGamePhaseChanged);

    // A player's KillScore changed (AFortPlayerStateAthena::SetKillScore, server): their new tier's weapons. 21.40 has
    // the handler's delegate type (TBaseUObjectMethodDelegateInstance<AFortAthenaMutator_GG, void(AFortPlayerStateAthena*,
    // int)>), not its name; this and the private helpers below are Core's names (21.40 names none).
    void OnKillScoreChanged(AFortPlayerStateAthena* PlayerState, int32_t NewKillScore);

    // An Epic player bot was configured again on a respawn (AFortAthenaAIBotController::SetStartupInventory clears its
    // inventory): its tier weapons again. Core's name.
    void OnBotInventoryReset(AFortPlayerStateAthena* PlayerState);

    // Restores OnGamePhaseChanged's server half (its native) where the build has the class.
    static void HookNatives();

private:
    // BeginPlay's build of AwardEntriesAtElimMap, read straight from WeaponEntries: the sorted AwardAtElim keys of the
    // enabled entries with a weapon, and the highest (HighestElimToAwardWeaponAt, 0 with none).
    void GetAwardElims(TArray<int32_t>& OutElims, int32_t& OutHighest) const;
    // The client's tier lookup (0x13034A0): the player's KillScore (counted down from the highest key in a reverse
    // game), clamped to the keys, then the key itself or the nearest one past it; -1 for none.
    int32_t GetAwardElimForPlayer(AFortPlayerStateAthena* PlayerState) const;
    // AwardEntriesAtElimMap[Elim]'s weapons.
    void GetWeaponsAtElim(int32_t Elim, TArray<UFortWeaponItemDefinition*>& OutWeapons) const;
    // The player's tier weapons in place of the ones PlayerData says they hold.
    void AwardWeapons(AFortPlayerStateAthena* PlayerState);

    static inline bool bNativesRestored = false;
};
