#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_GG.h"
#include "Athena/AI/CoreAthenaBotController.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "GameFramework/GameStateBase.h"
#include "Items/FortInventoryOwnerInterface.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"

#include <algorithm>
#include <format>

namespace
{
    // WeaponEntries' curves are playlist game data (AthenaCompositeGD_GG), read at level 0 as BeginPlay reads them
    // (FScalableFloat's AsBool and AsInteger).
    constexpr float GunGameCurveLevel = 0.0f;
}

bool AFortAthenaMutator_GG::HasGunGameMembers()
{
    return StaticClass() && FGunGameGunEntry::StaticStruct() && Member_GameIsReverse.IsAvailable() && Member_WeaponEntries.IsAvailable() && Member_PlayerData.IsAvailable()
        && FGunGamePlayerData::StaticStruct() && FGunGamePlayerData::StaticStruct()->GetPropertiesSize() == static_cast<int32_t>(sizeof(FGunGamePlayerData));
}

AFortAthenaMutator_GG* AFortAthenaMutator_GG::GetCurrent(UWorld* World)
{
    AFortGameStateAthena* GameState = World && StaticClass() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const TArray<UObject*>* MutatorList = GameState ? GameState->GetGameplayMutatorList() : nullptr;
    if (!MutatorList)
    {
        return nullptr;
    }
    const TArray<UObject*>& Mutators = *MutatorList;
    for (int32_t Index = 0; Index < Mutators.Num(); ++Index)
    {
        if (AFortAthenaMutator_GG* GunGame = Cast<AFortAthenaMutator_GG>(Mutators[Index]))
        {
            return GunGame;
        }
    }
    return nullptr;
}

void AFortAthenaMutator_GG::GetAwardElims(TArray<int32_t>& OutElims, int32_t& OutHighest) const
{
    OutElims.Reset();
    OutHighest = 0;
    const TStructArray<FGunGameGunEntry>& Entries = WeaponEntries;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        const FGunGameGunEntry& Entry = Entries[Index];
        if (!Entry.Weapon || Entry.Enabled.GetValueAtLevel(GunGameCurveLevel) <= 0.0f)
        {
            continue;
        }
        const int32_t Elim = static_cast<int32_t>(Entry.AwardAtElim.GetValueAtLevel(GunGameCurveLevel));
        OutHighest = FMath::Max(OutHighest, Elim);
        OutElims.AddUnique(Elim);
    }
    std::sort(OutElims.begin(), OutElims.end());
}

int32_t AFortAthenaMutator_GG::GetAwardElimForPlayer(AFortPlayerStateAthena* PlayerState) const
{
    if (!PlayerState)
    {
        return -1;
    }
    TArray<int32_t> Elims;
    int32_t Highest = 0;
    GetAwardElims(Elims, Highest);
    const bool bReverse = GameIsReverse.GetValueAtLevel(GunGameCurveLevel) > 0.0f;
    int32_t Elim = PlayerState->GetKills();
    if (bReverse)
    {
        Elim = Highest - Elim;
    }
    Elim = Elim < 0 ? 0 : FMath::Min(Elim, Highest);
    if (Elims.Contains(Elim))
    {
        return Elim;
    }
    if (bReverse)
    {
        for (int32_t Index = Elims.Num() - 1; Index >= 0; --Index)
        {
            if (Elim >= Elims[Index])
            {
                return Elims[Index];
            }
        }
        return -1;
    }
    for (int32_t Index = 0; Index < Elims.Num(); ++Index)
    {
        if (Elim <= Elims[Index])
        {
            return Elims[Index];
        }
    }
    return -1;
}

void AFortAthenaMutator_GG::GetWeaponsAtElim(int32_t Elim, TArray<UFortWeaponItemDefinition*>& OutWeapons) const
{
    OutWeapons.Reset();
    const TStructArray<FGunGameGunEntry>& Entries = WeaponEntries;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        const FGunGameGunEntry& Entry = Entries[Index];
        if (Entry.Weapon && Entry.Enabled.GetValueAtLevel(GunGameCurveLevel) > 0.0f && static_cast<int32_t>(Entry.AwardAtElim.GetValueAtLevel(GunGameCurveLevel)) == Elim)
        {
            OutWeapons.Add(Entry.Weapon);
        }
    }
}

void AFortAthenaMutator_GG::AwardWeapons(AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    // 🟡 Inferred: 21.40 keeps the class's layout (PlayerData, PendingAwards) and not the server's code. The weapons are
    // the ones the player's HUD names for their KillScore (the client's lookup), and PlayerData records them, as the
    // build's own ShouldDropItem override reads it. The old tier's weapons go first; the new ones come loaded, and the
    // game's ShouldHaveInfiniteAmmo override (UseInfiniteAmmo) keeps them loaded.
    const int32_t Elim = GetAwardElimForPlayer(PlayerState);
    TArray<UFortWeaponItemDefinition*> Weapons;
    GetWeaponsAtElim(Elim, Weapons);
    if (Weapons.Num() == 0)
    {
        return;
    }
    // A player, or Core's player bot (8.30 to 10.40); Epic's 11.00 bots aren't given the playlist's grants (as the
    // give-items mutators' aren't).
    AFortPlayerControllerAthena* PlayerController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(PlayerState->GetOwner()));
    FCoreAthenaBotManager* Bots = PlayerController ? nullptr : FCoreAthenaBotManager::Get();
    FCoreAthenaBotController* Bot = Bots ? Bots->FindBot(PlayerState) : nullptr;
    if (!PlayerController && !Bot)
    {
        return;
    }
    // A copy: the grants below run the game's inventory code, and PlayerData is only written once they are done.
    const FGunGamePlayerData* Data = GetPlayerData().Find(PlayerState);
    const TArray<UFortWeaponItemDefinition*> Assigned = Data ? Data->CurrentlyAssignedWeapons : TArray<UFortWeaponItemDefinition*>();
    const bool bSame = Assigned.Num() == Weapons.Num() && std::all_of(Weapons.begin(), Weapons.end(), [&Assigned](UFortWeaponItemDefinition* Weapon) { return Assigned.Contains(Weapon); });
    if (bSame)
    {
        return;
    }

    if (PlayerController)
    {
        for (int32_t Index = 0; Index < Assigned.Num(); ++Index)
        {
            if (Assigned[Index] && !Weapons.Contains(Assigned[Index]))
            {
                UFortKismetLibrary::K2_RemoveItemFromPlayer(PlayerController, Assigned[Index], -1, true);
            }
        }
        for (int32_t Index = 0; Index < Weapons.Num(); ++Index)
        {
            if (!Assigned.Contains(Weapons[Index]))
            {
                UFortKismetLibrary::GiveItemToInventoryOwner(TScriptInterface<IFortInventoryOwnerInterface>(PlayerController, nullptr), Weapons[Index], 1, true, 1, true);
            }
        }
    }
    else
    {
        // The bot takes them as a playlist grant, which adds and doesn't swap: a weapon of a kind it already holds
        // stays out.
        for (int32_t Index = 0; Index < Weapons.Num(); ++Index)
        {
            if (!Assigned.Contains(Weapons[Index]))
            {
                Bot->GiveGrantedItem(Weapons[Index], 1);
            }
        }
    }
    GetPlayerData().FindOrAdd(PlayerState).CurrentlyAssignedWeapons = Weapons;
    Log::Info(L"Gun Game: {} has {} eliminations, tier {}: {}{}", PlayerState->GetPlayerName().ToStdString(), PlayerState->GetKills(), Elim, Weapons[0]->GetName().ToStdString(),
        Weapons.Num() > 1 ? std::format(L" and {} more", Weapons.Num() - 1) : std::wstring());
#endif
}

void AFortAthenaMutator_GG::OnGamePhaseChanged(uint8_t Phase)
{
#if WITH_SERVER_CODE
    // 🟡 Inferred: the stripped server half gives each player their tier's weapons once the bus has dropped them
    // (SafeZones), after the aircraft phase has taken the warmup's items (ResetToStartingItems). The build's body only
    // runs off the authority (the intro messages), so on the server nothing of it is lost here.
    const uint8_t SafeZones = EAthenaGamePhase::GetSafeZones();
    UWorld* World = Role == ROLE_Authority && SafeZones != Reflection::InvalidEnumValue && Phase == SafeZones ? GetWorld() : nullptr;
    AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
    if (!GameState)
    {
        return;
    }
    const TArray<APlayerState*>& PlayerArray = GameState->PlayerArray;
    for (int32_t Index = 0; Index < PlayerArray.Num(); ++Index)
    {
        if (AFortPlayerStateAthena* PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerArray[Index])))
        {
            AwardWeapons(PlayerState);
        }
    }
    Log::Info(L"Gun Game: {} gives the players their tier weapons ({} players, {} with them)", GetName().ToStdString(), PlayerArray.Num(), GetPlayerData().Num());
#endif
}

void AFortAthenaMutator_GG::OnKillScoreChanged(AFortPlayerStateAthena* PlayerState, int32_t NewKillScore)
{
#if WITH_SERVER_CODE
    // 🟡 Inferred: the clients' handler of the player state's OnKillScoreChanged names the next weapon (0x1308890),
    // and 21.40's mutator binds a (AFortPlayerStateAthena*, int32) delegate; the server's handler gives it. Before
    // SafeZones the phase change gives every player their tier anyway.
    UWorld* World = bNativesRestored && PlayerState && Role == ROLE_Authority ? GetWorld() : nullptr;
    AFortGameStateAthena* GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const uint8_t SafeZones = EAthenaGamePhase::GetSafeZones();
    if (!GameState || SafeZones == Reflection::InvalidEnumValue || GameState->GamePhase < SafeZones)
    {
        return;
    }
    AwardWeapons(PlayerState);
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_GG::execOnGamePhaseChanged)
{
    P_GET_PROPERTY(UByteProperty, Z_Param_Phase);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_GG*>(Context)->OnGamePhaseChanged(Z_Param_Phase);
    P_NATIVE_END;
}

void AFortAthenaMutator_GG::HookNatives()
{
#if WITH_SERVER_CODE
    UFunction* PhaseChanged = StaticClass() ? FindStaticFunction_OnGamePhaseChanged() : nullptr;
    if (!PhaseChanged)
    {
        return;
    }
    if (!HasGunGameMembers())
    {
        Log::Error(L"Finder: AFortAthenaMutator_GG's server half isn't restored: its WeaponEntries, GameIsReverse or PlayerData aren't reflected as expected");
        return;
    }
    const FNativeFuncPtr Exec = PhaseChanged->GetNativeFunc();
    PhaseChanged->SetNativeFunc(&execOnGamePhaseChanged);
    bNativesRestored = true;
    Log::Info(L"Finder: AFortAthenaMutator_GG::OnGamePhaseChanged's server half is stripped (exec 0x{:X}), restored (native); KillScore changes award the next tier",
        Exec ? reinterpret_cast<uintptr_t>(Exec) - Finder::ImageBase() : 0);
#endif
}
