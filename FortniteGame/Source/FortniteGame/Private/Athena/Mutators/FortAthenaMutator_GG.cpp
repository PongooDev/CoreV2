#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_GG.h"
#include "Athena/AI/CoreAthenaBotController.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "GameplayTagContainer.h"
#include "Items/FortInventoryOwnerInterface.h"
#include "Items/FortItemDefinition.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Algo/AllOf.h"
#include "Algo/Sort.h"
#include "Log.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

#include <format>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

// WeaponEntries' curves are playlist game data (AthenaCompositeGD_GG), read at level 0 as BeginPlay reads them
// (FScalableFloat's AsBool and AsInteger).
static constexpr float GunGameCurveLevel = 0.0f;

UFortWeaponItemDefinition* FGunGameGunEntry::GetWeapon() const
{
    if (UFortWeaponItemDefinition* Definition = Weapon)
    {
        return Definition;
    }
    // The build asks UAssetManager::GetPrimaryAssetObject, which only finds a loaded asset; the path loads it as well.
    const FPrimaryAssetId AssetId = Member_WeaponAssetId.IsAvailable() ? static_cast<FPrimaryAssetId>(WeaponAssetId) : FPrimaryAssetId();
    const FString Path = AssetId.IsValid() ? UKismetSystemLibrary::GetSoftObjectReferenceFromPrimaryAssetId(AssetId) : FString();
    return Path.Len() > 0 ? Cast<UFortWeaponItemDefinition>(LoadObject<UObject>(nullptr, *Path)) : nullptr;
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

// BeginPlay's build of AwardEntriesAtElimMap, read straight from WeaponEntries: the sorted AwardAtElim keys of the
// enabled entries with a weapon, and the highest (HighestElimToAwardWeaponAt, 0 with none).
static void GetAwardElims(const AFortAthenaMutator_GG* Mutator, TArray<int32_t>& OutElims, int32_t& OutHighest)
{
    OutElims.Reset();
    OutHighest = 0;
    const TStructArray<FGunGameGunEntry>& Entries = Mutator->WeaponEntries;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        const FGunGameGunEntry& Entry = Entries[Index];
        if (!Entry.GetWeapon() || Entry.Enabled.GetValueAtLevel(GunGameCurveLevel) <= 0.0f)
        {
            continue;
        }
        const int32_t Elim = static_cast<int32_t>(Entry.AwardAtElim.GetValueAtLevel(GunGameCurveLevel));
        OutHighest = FMath::Max(OutHighest, Elim);
        OutElims.AddUnique(Elim);
    }
    Algo::Sort(OutElims);
}

// The client's tier lookup (0x13034A0): the player's KillScore (counted down from the highest key in a reverse
// game), clamped to the keys, then the key itself or the nearest one past it; -1 for none.
static int32_t GetAwardElimForPlayer(const AFortAthenaMutator_GG* Mutator, AFortPlayerStateAthena* PlayerState)
{
    if (!PlayerState)
    {
        return -1;
    }
    TArray<int32_t> Elims;
    int32_t Highest = 0;
    GetAwardElims(Mutator, Elims, Highest);
    const bool bReverse = Mutator->GameIsReverse.GetValueAtLevel(GunGameCurveLevel) > 0.0f;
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

// 21.40's (0x1492F2200) looks Count up in AwardEntriesAtElimMap, which BeginPlay makes of the same entries.
bool AFortAthenaMutator_GG::FindWeaponsToAssignForKillCount(int32_t Count, TArray<UFortWeaponItemDefinition*>& OutWeapons) const
{
    OutWeapons.Reset();
    const TStructArray<FGunGameGunEntry>& Entries = WeaponEntries;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        const FGunGameGunEntry& Entry = Entries[Index];
        if (Entry.Enabled.GetValueAtLevel(GunGameCurveLevel) <= 0.0f || static_cast<int32_t>(Entry.AwardAtElim.GetValueAtLevel(GunGameCurveLevel)) != Count)
        {
            continue;
        }
        if (UFortWeaponItemDefinition* Weapon = Entry.GetWeapon())
        {
            OutWeapons.Add(Weapon);
        }
    }
    return OutWeapons.Num() > 0;
}

// Epic's bot asks its skills, not the mode, for endless ammo (AFortAthenaAIBotController::HasInfiniteAmmo, 13.40
// 0x1BC3AD0, intact): a gun with one of InfiniteAmmoCheats' tags has it, and Phoebe_SkillSets leaves the bows and
// launchers out (Phoebe.Skill.Inventory.Cheat.UseInfiniteAmmo.*). The tier's weapon joins the bot's own copy of the list,
// or the bot has one magazine and nothing to reload from. 21.40 has bHasInfiniteAmmoForAllWeapons on the skill set.
static void AddInfiniteAmmoCheat(AFortAthenaAIBotController* Bot, const UFortWeaponItemDefinition* Weapon)
{
    static UClass* const SkillSetClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotInventoryDigestedSkillSet");
    static UProperty* const Property = SkillSetClass ? SkillSetClass->FindPropertyByName(FName(L"InfiniteAmmoCheats", FNAME_Find)) : nullptr;
    static const bool bTagContainer = Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty)
        && static_cast<UStructProperty*>(Property)->Struct->GetName().Equals(L"GameplayTagContainer");
    UObject* const SkillSet = bTagContainer ? static_cast<UObject*>(Bot->CacheInventoryDigestedSkillSet) : nullptr;
    // Without skill sets of its own the bot reads the class default object, which every bot shares.
    if (!SkillSet || !Weapon || SkillSet->HasAnyFlags(RF_ClassDefaultObject))
    {
        return;
    }
    FGameplayTagContainer& InfiniteAmmoCheats = *Property->ContainerPtrToValuePtr<FGameplayTagContainer>(SkillSet);
    for (const FGameplayTag& Tag : static_cast<const FGameplayTagContainer&>(Weapon->GameplayTags).GameplayTags)
    {
        InfiniteAmmoCheats.AddTag(Tag);
    }
}

void AFortAthenaMutator_GG::AwardWeapons(AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    // The weapons are the ones the player's HUD names for their KillScore (the client's lookup), and PlayerData records
    // them, as the build's own ShouldDropItem override reads it. They are given at once: 11.11's class has no list of
    // awards that wait. 21.40's PendingAwards came later (11.11's class ends at 0x3D0 with bInOvertime and bGameIsOver,
    // and its destructor, 0x1430070, frees no array after the two weapon delegates).
    // 🟡 Inferred: the old tier's weapons go first; the new ones come loaded, and the game's ShouldHaveInfiniteAmmo
    // override (UseInfiniteAmmo) keeps them loaded. Only a server build, or a capture of the inventory's changes at an
    // elimination, would say more.
    const int32_t Elim = GetAwardElimForPlayer(this, PlayerState);
    TArray<UFortWeaponItemDefinition*> Weapons;
    if (!FindWeaponsToAssignForKillCount(Elim, Weapons))
    {
        return;
    }
    // A player, Core's player bot (8.30 to 10.40), or Epic's player bot (11.00 on). Arsenal has no bots of its own; the
    // ones Core's force option puts in it (BP_Phoebe_Mutator_DM) are players of the match to the mutator, whose 21.40
    // PlayerData is keyed by any AFortPlayerStateAthena: without their tier weapons they held only the pickaxe (#1020).
    AFortPlayerControllerAthena* PlayerController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(PlayerState->GetOwner()));
    // Core's backport bots use AFortAthenaAIBotController too (8.20 on), so they're looked for first.
    FCoreAthenaBotManager* Bots = PlayerController ? nullptr : FCoreAthenaBotManager::Get();
    FCoreAthenaBotController* Bot = Bots ? Bots->FindBot(PlayerState) : nullptr;
    AFortAthenaAIBotController* PhoebeBot = PlayerController || Bot || !AFortAthenaAIBotController::HasInventory() ? nullptr
        : Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(PlayerState->GetOwner()));
    if (!PlayerController && !PhoebeBot && !Bot)
    {
        return;
    }
    // A copy: the grants below run the game's inventory code, and PlayerData is only written once they are done.
    const FGunGamePlayerData* Data = GetPlayerData().Find(PlayerState);
    const TArray<UFortWeaponItemDefinition*> Assigned = Data ? Data->CurrentlyAssignedWeapons : TArray<UFortWeaponItemDefinition*>();
    const bool bSame = Assigned.Num() == Weapons.Num() && Algo::AllOf(Weapons, [&Assigned](UFortWeaponItemDefinition* Weapon) { return Assigned.Contains(Weapon); });
    if (bSame)
    {
        return;
    }

    // The class's own answer to ShouldHaveInfiniteAmmo (10.40 0x1301920, slot 0x111, intact) is UseInfiniteAmmo at the
    // player's elimination tier (1 without a curve in 10.40). No bot asks it.
    const bool bInfiniteAmmo = Member_UseInfiniteAmmo.IsAvailable() && UseInfiniteAmmo.GetValueAtLevel(static_cast<float>(Elim)) > 0.0f;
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
    else if (PhoebeBot)
    {
        TArray<UFortWeaponItemDefinition*> Removed;
        for (int32_t Index = 0; Index < Assigned.Num(); ++Index)
        {
            if (Assigned[Index] && !Weapons.Contains(Assigned[Index]))
            {
                Removed.Add(Assigned[Index]);
            }
        }
        TArray<UFortWeaponItemDefinition*> Given;
        for (int32_t Index = 0; Index < Weapons.Num(); ++Index)
        {
            if (!Assigned.Contains(Weapons[Index]))
            {
                Given.Add(Weapons[Index]);
                if (bInfiniteAmmo)
                {
                    AddInfiniteAmmoCheat(PhoebeBot, Weapons[Index]);
                }
            }
        }
        PhoebeBot->SwapGrantedItems(Removed, Given);
    }
    else
    {
        // The old tier's weapons go first: Core's bot holds one gun of each kind, three at most (WeaponSlotFor), so the next
        // tier's gun of a kind it still held stayed out (#1222).
        for (int32_t Index = 0; Index < Assigned.Num(); ++Index)
        {
            if (Assigned[Index] && !Weapons.Contains(Assigned[Index]))
            {
                Bot->RemoveGrantedItem(Assigned[Index]);
            }
        }
        // Core's bot reloads from its own ammo: with one magazine a tier and nothing to reload from, it ended on the
        // pickaxe (#1222).
        for (int32_t Index = 0; Index < Weapons.Num(); ++Index)
        {
            if (!Assigned.Contains(Weapons[Index]))
            {
                Bot->GiveGrantedItem(Weapons[Index], 1, bInfiniteAmmo);
            }
        }
    }
    GetPlayerData().FindOrAdd(PlayerState).CurrentlyAssignedWeapons = Weapons;
    UE_LOG(LogFort, Log, TEXT("Gun Game: %s has %d eliminations, tier %d: %s%s"), *PlayerState->GetPlayerName(), PlayerState->GetKills(), Elim, *Weapons[0]->GetName(),
        Weapons.Num() > 1 ? *FString::Printf(TEXT(" and %d more"), Weapons.Num() - 1) : TEXT(""));
#endif
}

void AFortAthenaMutator_GG::FortGameModeAthena_GetInventoryOverride(bool bInitialSpawn, AController* Controller)
{
#if WITH_SERVER_CODE
    // 11.11's override is emptied but still shows what it did (0x143C540, slot 0x114): nothing unless bInitialSpawn, then
    // the controller's pawn cast to AFortPlayerPawnAthena, and Handled. It adds nothing to the starting items, so it gave
    // the pawn the first tier's weapons itself.
    if (bNativesRestored && bInitialSpawn && Controller && Role == ROLE_Authority)
    {
        AwardWeapons(Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))));
    }
#endif
}

void AFortAthenaMutator_GG::OnGamePhaseChanged(uint8_t Phase)
{
#if WITH_SERVER_CODE
    // Core's own: whoever has no weapons yet once the bus is gone (Core's player bots, which have no GetStartingItems of
    // the game mode's). A player got theirs as they left it (FortGameModeAthena_GetInventoryOverride) and keeps them here.
    // The build's body only runs off the authority (the intro messages).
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
    UE_LOG(LogFort, Log, TEXT("Gun Game: %s gives the players their tier weapons (%d players, %d with them)"), *GetName(), PlayerArray.Num(), GetPlayerData().Num());
#endif
}

void AFortAthenaMutator_GG::OnBotInventoryReset(AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    // A respawned Phoebe bot is configured again (AFortAthenaAIBotController::SetStartupInventory), which clears its
    // inventory down to the startup items; a player keeps theirs across a respawn. Its tier weapons come back, as
    // PlayerData no longer matches what it holds.
    UWorld* World = bNativesRestored && PlayerState && Role == ROLE_Authority ? GetWorld() : nullptr;
    AFortGameStateAthena* GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const uint8_t SafeZones = EAthenaGamePhase::GetSafeZones();
    if (!GameState || SafeZones == Reflection::InvalidEnumValue || GameState->GamePhase < SafeZones || !GetPlayerData().Find(PlayerState))
    {
        return;
    }
    // The entry stays (the key is the build's own map's); it only says the bot holds nothing of Gun Game's now.
    GetPlayerData().Find(PlayerState)->CurrentlyAssignedWeapons.Reset();
    AwardWeapons(PlayerState);
#endif
}

void AFortAthenaMutator_GG::OnKillScoreChanged(AFortPlayerStateAthena* PlayerState, int32_t NewKillScore)
{
#if WITH_SERVER_CODE
    // The clients' handler of the player state's OnKillScoreChanged names the next weapon (0x1308890), and 21.40's mutator
    // binds a (AFortPlayerStateAthena*, int32) delegate; the server's handler gives it. Nothing else can: of the mutator's
    // answers to an elimination (FortGameStateAthena_OnPostEarnedKill and the game mode's pawn deaths) 11.11's class
    // overrides none. A player who hasn't left the bus yet gets their tier then.
    UWorld* World = bNativesRestored && PlayerState && Role == ROLE_Authority ? GetWorld() : nullptr;
    AFortGameStateAthena* GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const uint8_t SafeZones = EAthenaGamePhase::GetSafeZones();
    if (!GameState || SafeZones == Reflection::InvalidEnumValue || (GameState->GamePhase < SafeZones && !GetPlayerData().Find(PlayerState)))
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
        UE_LOG(LogFort, Error, TEXT("Finder: AFortAthenaMutator_GG's server half isn't restored: its WeaponEntries, GameIsReverse or PlayerData aren't reflected as expected"));
        return;
    }
    const FNativeFuncPtr Exec = PhaseChanged->GetNativeFunc();
    PhaseChanged->SetNativeFunc(&execOnGamePhaseChanged);
    bNativesRestored = true;
    UE_LOG(LogFort, Log, TEXT("Finder: AFortAthenaMutator_GG::OnGamePhaseChanged's server half is stripped (exec 0x%llX), restored (native); KillScore changes award the next tier"),
        Exec ? reinterpret_cast<uintptr_t>(Exec) - Finder::ImageBase() : 0);
#endif
}
