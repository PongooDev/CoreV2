#include "pch.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/AthenaMarkerComponent.h"
#include "Athena/Mutators/FortAthenaMutator.h"
#include "Athena/Mutators/FortMutatorListComponent.h"
#include "Abilities/FortHomebaseSet.h"
#include "AthenaPlayerMatchReport.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortPlayerControllerAthenaXPComponent.h"
#include "Quests/FortQuestManager.h"
#include "Athena/Tutorial/FortAthenaTutorialBase.h"
#include "Containers/Map.h"
#include "Engine/World.h"
#include "GameFramework/PlayerState.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "GameplayTagContainer.h"
#include "HAL/IConsoleManager.h"
#include "Heroes/FortHero.h"
#include "Heroes/FortHeroType.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPickup.h"
#include "Items/FortPickupInstigatorRegistryComponent.h"
#include "Items/FortQuickBars.h"
#include "Items/InventoryManagementLibrary.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Math/Rotator.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CString.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Pawns/FortPawn.h"
#include "Player/FortCheatManager.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/StructOnScope.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/WeakObjectPtr.h"
#include "Templates/Tuple.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortPlayerController, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPlayerController)

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);

bool AFortPlayerControllerAthena::PlaysBattleRoyaleHeroes()
{
    return HasDefaultHeroes() || HasCosmeticLoadout();
}

// 1.8: the hero of the loadout's character, once GetOrInitializeHero has made the loadout.
static UFortHeroType* GetLoadoutHero(AFortPlayerControllerAthena* PlayerController)
{
    const FFortAthenaLoadout* Loadout = PlayerController->GetCosmeticLoadout();
    UAthenaCharacterItemDefinition* Character = Loadout ? static_cast<UAthenaCharacterItemDefinition*>(Loadout->Character) : nullptr;
    return Character ? static_cast<UFortHeroType*>(Character->HeroDefinition) : nullptr;
}

bool AFortPlayerControllerAthena::IsDefaultHero(const UFortHero* Hero)
{
    UFortHeroType* HeroType = Hero ? Hero->GetHeroTypeBP() : nullptr;
    if (HasDefaultHeroes())
    {
        for (UFortHeroType* DefaultHero : DefaultHeroes)
        {
            if (DefaultHero && DefaultHero == HeroType)
            {
                return true;
            }
        }
    }
    return HeroType && HeroType == GetLoadoutHero(this);
}

UFortWorldItemDefinition* AFortPlayerControllerAthena::GetLoadoutPickaxe()
{
    // The loadout is the athena profile's favorite_* items, and nothing fills an empty favorite_pickaxe in: the
    // profile's loadout (0x41B610) replaces the whole loadout (0x41B2A0), and only an empty dance gets a fallback. The
    // pickaxe is then the one Athena_PlayerController_C's default loadout has.
    if (!HasCosmeticLoadout())
    {
        return nullptr;
    }
    UAthenaPickaxeItemDefinition* Pickaxe = GetCosmeticLoadout()->Pickaxe;
    if (!Pickaxe)
    {
        const AFortPlayerControllerAthena* Default = static_cast<const AFortPlayerControllerAthena*>(GetClass()->GetDefaultObject(false));
        Pickaxe = Default ? static_cast<UAthenaPickaxeItemDefinition*>(Default->GetCosmeticLoadout()->Pickaxe) : nullptr;
    }
    return Pickaxe ? static_cast<UFortWeaponItemDefinition*>(Pickaxe->WeaponDefinition) : nullptr;
}

// Takes the outfit off the loaded definitions of T that ask for one (this server's copies only), and keeps their names.
static TArray<FName> OutfitLockedCosmetics;

template <class T>
static void ClearRequiredOutfits()
{
    for (TObjectIterator<T> It; It && T::HasExclusiveRequiresOutfitTags(); ++It)
    {
        FGameplayTagContainer& Tags = It->ExclusiveRequiresOutfitTags;
        if (Tags.Num() > 0)
        {
            Tags.GameplayTags.Empty();
            Tags.ParentTags.Empty();
            if (!OutfitLockedCosmetics.Contains(It->GetFName()))
            {
                OutfitLockedCosmetics.Add(It->GetFName());
            }
        }
    }
}

void AFortPlayerControllerAthena::RestoreOutfitLockedCosmetics(AFortPlayerPawnAthena* Pawn)
{
#if WITH_SERVER_CODE
    // The athena profile's loadout (15.30 0x2564A20) ends by dropping a glider or pickaxe whose ExclusiveRequiresOutfitTags
    // the outfit hasn't (0x2589FE0). The host's switch is the build's own console variable for the emotes with such a rule
    // (UFortMontageItemDefinitionBase::CanActivateMontageItem, 0x25A2060), which the backend's DefaultEngine.ini sets here and
    // on the clients; Core reads it for these two as well, but at 1 only: 2 is a host who wants the emotes alone. The build
    // that dropped them loaded their definitions, so the rule is taken off those and the loadout built again. Always, not
    // only when a rule was still there: another player's possess may have taken it off after this loadout was built.
    IConsoleVariable* const Forced = Role == ROLE_Authority && HasCosmeticLoadout() && UAthenaPickaxeItemDefinition::HasExclusiveRequiresOutfitTags() && Natives::IConsoleManager_Singleton
        ? IConsoleManager::Get().FindConsoleVariable(L"ItemAccess.ForcedMontageAccess") : nullptr;
    if (!Forced || Forced->GetInt() != 1)
    {
        return;
    }
    UScriptStruct* const LoadoutStruct = FFortAthenaLoadout::StaticStruct();
    if (!LoadoutStruct || !FFortAthenaLoadout::HasGlider() || !Finder::ResolveAthenaLoadoutWithOverridesLive())
    {
        return;
    }
    bool bValid = false;
    // A dropped item's definition has nothing that keeps it loaded: this build loads it again if it was collected since.
    FStructOnScope Loaded(LoadoutStruct);
    Natives::AFortPlayerController_GetAthenaLoadoutWithOverridesInternal(this, reinterpret_cast<FFortAthenaLoadout*>(Loaded.GetStructMemory()), true, &bValid);
    ClearRequiredOutfits<UAthenaGliderItemDefinition>();
    ClearRequiredOutfits<UAthenaPickaxeItemDefinition>();
    FStructOnScope Built(LoadoutStruct);
    const FFortAthenaLoadout* const New = reinterpret_cast<const FFortAthenaLoadout*>(Built.GetStructMemory());
    Natives::AFortPlayerController_GetAthenaLoadoutWithOverridesInternal(this, reinterpret_cast<FFortAthenaLoadout*>(Built.GetStructMemory()), true, &bValid);
    if (!bValid)
    {
        return;
    }
    const auto Take = [New](FFortAthenaLoadout& Loadout)
    {
        // Only what had the rule: a mode's own glider or pickaxe stays.
        UAthenaGliderItemDefinition* Glider = New->Glider;
        Glider = Glider && OutfitLockedCosmetics.Contains(Glider->GetFName()) ? Glider : nullptr;
        UAthenaPickaxeItemDefinition* Pickaxe = New->Pickaxe;
        Pickaxe = Pickaxe && OutfitLockedCosmetics.Contains(Pickaxe->GetFName()) ? Pickaxe : nullptr;
        const bool bChanged = (Glider && Glider != static_cast<UAthenaGliderItemDefinition*>(Loadout.Glider)) || (Pickaxe && Pickaxe != static_cast<UAthenaPickaxeItemDefinition*>(Loadout.Pickaxe));
        if (Glider)
        {
            Loadout.Glider = Glider;
        }
        if (Pickaxe)
        {
            Loadout.Pickaxe = Pickaxe;
        }
        return bChanged;
    };
    const bool bChanged = Take(*GetCosmeticLoadout());
    if (Pawn && Pawn->HasCustomizationLoadout() && Take(*Pawn->GetCosmeticLoadout()))
    {
        Pawn->CallCosmeticLoadoutOnRep();
        Pawn->ForceNetUpdate();
    }
    if (bChanged)
    {
        SwapLoadoutPickaxe();
        UE_LOG(LogFort, Log, TEXT("RestoreOutfitLockedCosmetics: %s keeps the glider %s and the pickaxe %s with their outfit"), *GetName(),
            *GetNameSafe(static_cast<UAthenaGliderItemDefinition*>(New->Glider)), *GetNameSafe(static_cast<UAthenaPickaxeItemDefinition*>(New->Pickaxe)));
    }
#endif
}

void AFortPlayerControllerAthena::FillEmptyLoadout(AFortPlayerPawnAthena* Pawn)
{
#if WITH_SERVER_CODE
    // One player without a glider crashed every 1.8 client in the match (Core-Backend #74, #80): every client sets up the
    // parachute of every player's pawn when its loadout replicates (OnRep_CustomizationLoadout, 0x43D4A0) and reads the
    // glider's mesh without checking it. The pawn's loadout is the controller's, copied by Possess (0x444480), and the
    // controller's is the athena profile's (GetOrInitializeHero, through GetAthenaLoadoutWithOverrides, 0x827300), which
    // replaces the whole loadout and fills only an empty character: a profile with no favorite_glider, or one the game
    // doesn't know, gave none. The class default's loadout has DefaultGlider and DefaultPickaxe in it.
    if (Role != ROLE_Authority || !HasCosmeticLoadout() || !FFortAthenaLoadout::HasGlider())
    {
        return;
    }
    const AFortPlayerControllerAthena* Default = static_cast<const AFortPlayerControllerAthena*>(GetClass()->GetDefaultObject(false));
    UAthenaGliderItemDefinition* DefaultGlider = Default ? static_cast<UAthenaGliderItemDefinition*>(Default->GetCosmeticLoadout()->Glider) : nullptr;
    UAthenaPickaxeItemDefinition* DefaultPickaxe = Default ? static_cast<UAthenaPickaxeItemDefinition*>(Default->GetCosmeticLoadout()->Pickaxe) : nullptr;
    if (!DefaultGlider)
    {
        DefaultGlider = LoadObject<UAthenaGliderItemDefinition>(nullptr, L"/Game/Athena/Items/Cosmetics/Gliders/DefaultGlider.DefaultGlider");
    }
    if (!DefaultPickaxe)
    {
        DefaultPickaxe = LoadObject<UAthenaPickaxeItemDefinition>(nullptr, L"/Game/Athena/Items/Cosmetics/Pickaxes/DefaultPickaxe.DefaultPickaxe");
    }
    if (!DefaultGlider || !DefaultPickaxe)
    {
        UE_LOG(LogFort, Error, TEXT("FillEmptyLoadout: DefaultGlider (%s) or DefaultPickaxe (%s) wasn't found"), *GetNameSafe(DefaultGlider), *GetNameSafe(DefaultPickaxe));
    }

    bool bFilledGlider = false;
    bool bFilledPickaxe = false;
    const auto Fill = [&](FFortAthenaLoadout& Loadout)
    {
        const bool bGlider = !Loadout.Glider && DefaultGlider;
        const bool bPickaxe = !Loadout.Pickaxe && DefaultPickaxe;
        if (bGlider)
        {
            Loadout.Glider = DefaultGlider;
        }
        if (bPickaxe)
        {
            Loadout.Pickaxe = DefaultPickaxe;
        }
        bFilledGlider |= bGlider;
        bFilledPickaxe |= bPickaxe;
        return bGlider || bPickaxe;
    };

    // The controller's loadout is filled too, so the pawns it possesses later get its copy whole.
    Fill(*GetCosmeticLoadout());
    if (Pawn && Pawn->HasCustomizationLoadout() && Fill(*Pawn->GetCosmeticLoadout()))
    {
        if (AFortPlayerPawnAthena::HasBaseCosmeticLoadout())
        {
            Pawn->CallCosmeticLoadoutOnRep();
        }
        Pawn->ForceNetUpdate();
    }

    if (bFilledGlider)
    {
        UE_LOG(LogFort, Warning, TEXT("FillEmptyLoadout: %s's loadout had no glider, it has %s"), *GetName(), *DefaultGlider->GetName());
    }
    if (bFilledPickaxe)
    {
        UE_LOG(LogFort, Warning, TEXT("FillEmptyLoadout: %s's loadout had no pickaxe, it has %s"), *GetName(), *DefaultPickaxe->GetName());
    }
#endif
}

const UFortHero* AFortPlayerControllerAthena::GetOrInitializeHero()
{
    // The override (1.7.2 0x42E5E0) keeps the controller's hero, or makes a hero of the next of its DefaultHeroes (a
    // counter over every controller, divided by their number) and sets it through TrySetHeroImplementation. 1.8's
    // (0x4347F0) has no DefaultHeroes: it first makes the loadout from the athena profile (GetAthenaLoadoutWithOverrides,
    // 0x827300; a random character of AthenaGameData's when it has none) and then the hero of its character.
    if (!PlaysBattleRoyaleHeroes() || !Finder::ResolveAthenaHeroLive())
    {
        return nullptr;
    }
    return CallVirtual<const UFortHero*>(this, Natives::AFortPlayerController_GetOrInitializeHeroIndex);
}

const UFortHero* AFortPlayerControllerAthena::SetupHero()
{
    // Battle Royale played a level 1 Save the World soldier's stats (#73: Soldier_Balanced_UC_T1 in AttributesHeroScaling,
    // 440 health and 172 shield) instead of its hero's (GE_Map_Athena_Vitality_Health: 100 health and a 100 shield cap,
    // GE_Map_Athena_StartingShields: no shield). GetOrInitializeHero binds the player's UFortRegisteredPlayerInfo to the
    // player state before it makes the hero, and binding initializes the attributes (0x5EA3F0) with the controller's hero
    // or, while there is none, with UFortGameData::DefaultHero (HID_Commando_GrenadeGun_UC_T01). Setting the hero
    // afterwards doesn't initialize them again; ResetGameplayAttributes does, with AFortPlayerController::GetHero (0x808A80),
    // which only returns the hero whose id the player state holds. So with the pawn possessed the hero is set once more,
    // which puts its id back on the player state, before Possess resets the attributes with it.
    const UFortHero* Hero = GetOrInitializeHero();
    if (Hero)
    {
        TrySetHeroImplementation(Hero, false, false);
    }

    // 1.10's in-match banner (the elimination screen's, #166) is the player state's Banner, which only the call that
    // makes the hero fills from the loadout (0x43B7D0: IconId and ColorId from BannerIconId and BannerColorId). A hero
    // made before the player's athena profile had arrived kept the loadout's default banner there, while the loadout
    // itself came from the profile; every later call returns that hero first. The player state takes the loadout's
    // banner here as that call does, whenever they differ.
    AFortPlayerStateAthena* AthenaPlayerState = AFortPlayerStateAthena::HasBanner() && HasCosmeticLoadout()
        ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState))) : nullptr;
    if (AthenaPlayerState && Role == ROLE_Authority)
    {
        const FFortAthenaLoadout& Loadout = *GetCosmeticLoadout();
        FPlayerBannerInfo& Banner = AthenaPlayerState->Banner;
        const FString& IconId = Loadout.BannerIconId;
        const FString& ColorId = Loadout.BannerColorId;
        if (IconId.Len() > 0 && (FCString::Strcmp(*Banner.IconId, *IconId) != 0 || FCString::Strcmp(*Banner.ColorId, *ColorId) != 0))
        {
            Banner.IconId = IconId;
            Banner.ColorId = ColorId;
            AthenaPlayerState->ForceNetUpdate();
            UE_LOG(LogFort, Log, TEXT("SetupHero: %s shows the banner %s, %s"), *GetName(), *IconId, *ColorId);
        }
    }
    return Hero;
}

void AFortPlayerControllerAthena::SetupBackpackSize()
{
    // The HUD's backpack showed "0 | 0" instead of "0 | 5" (#77). AthenaPickupManager's RefreshCounts shows
    // UFortInventoryContext::GetBackpackItemCounts (0x2DB19B0): the world inventory's limited items against its size
    // (0x63CA40), which is OverriddenBackpackSize when set, else the player info's ability system actor's (the player
    // state's) FortHomebaseSet.WorldInventorySizeBonus. Battle Royale's +5 to that is GE_Map_Athena_Inventory_StartingSize
    // in its heroes' CombinedStatGEs, which reach the player state only when Possess resets the attributes (#73, before
    // that never), after the starting items, and the HUD reads the size only when it's built and when the inventory
    // changes. The size goes on the controller instead, read from the same effects, before the starting items. It
    // replicates while the controller has a cheat manager (0x81FBA0), which every player gets when they join.
    // 1.8 showed "0 | 0" again (#106): its Athena_PlayerController_C has no DefaultHeroes. Its heroes are the loadout
    // characters' (HID_*_Athena_Commando_*, with the same effect), and the loadout is made when the pawn first spawns
    // (GetOrInitializeHero), so the size is set by Possess then, before it gives the loadout's pickaxe.
    TArray<UFortHeroType*> Heroes;
    if (HasDefaultHeroes())
    {
        Heroes.Append(DefaultHeroes);
    }
    if (UFortHeroType* LoadoutHero = GetLoadoutHero(this))
    {
        Heroes.Add(LoadoutHero);
    }
    if (Heroes.Num() == 0 && HasCosmeticLoadout())
    {
        return;
    }

    UClass* HomebaseSetClass = UFortHomebaseSet::StaticClass();
    const UProperty* WorldInventorySizeBonus = HomebaseSetClass ? HomebaseSetClass->FindPropertyByName(FName(L"WorldInventorySizeBonus", FNAME_Find)) : nullptr;
    for (UFortHeroType* HeroType : Heroes)
    {
        const int32_t BackpackSize = HeroType ? static_cast<int32_t>(HeroType->GetCombinedStatBonus(WorldInventorySizeBonus)) : 0;
        if (BackpackSize > 0)
        {
            OverriddenBackpackSize = BackpackSize;
            UE_LOG(LogFort, Log, TEXT("SetupBackpackSize: %s has a backpack of %d (%s)"), *GetName(), BackpackSize, *HeroType->GetName());
            return;
        }
    }
    // Chapter 2 (11.00+) heroes carry no WorldInventorySizeBonus effect (no GE_Map_Athena_Inventory_StartingSize in
    // 12.00's paks), so the override stays unset as Epic's: 12.00's GetInventoryCapacity (0x1DDB720) uses
    // OverriddenBackpackSize only when >= 0, else the attribute plus its other sources, and AthenaPickupManager's
    // RefreshCounts no longer shows GetBackpackItemCounts there.
    UE_LOG(LogFort, Log, TEXT("SetupBackpackSize: %s's heroes give no backpack size, it stays the attribute's"), *GetName());
}

void AFortPlayerControllerAthena::GiveLoadoutPickaxe()
{
#if WITH_SERVER_CODE
    // 1.8 players had no pickaxe (#106): 1.8's Athena_GameMode StartingItems are only the building pieces, the edit tool
    // and wood, the pickaxe being the loadout's (DefaultPickaxe: WID_Harvest_Pickaxe_Athena_C_T01), and nothing in the
    // shipping exe gives it (the controller's loadout pickaxe, +0x2900, is touched only by constructors). It goes in the
    // harvesting tool's slot, primary 0, before Possess activates the focused slot.
    UFortWorldItemDefinition* Pickaxe = Role == ROLE_Authority && WorldInventory ? GetLoadoutPickaxe() : nullptr;
    if (!Pickaxe || GetItemQuantity(Pickaxe) > 0)
    {
        return;
    }
    // The client's primary bar has one harvesting slot, and the tutorial's pickaxe (GiveTutorialPickaxe) is in it.
    if (AFortAthenaTutorialManager::IsInWorld(this) && FindPickaxeEntry(nullptr))
    {
        return;
    }
    // The playlist is in by now: no match starts, and no pawn spawns, before its data is loaded (ReadyToStartMatch).
    if (!PlaylistRequiresPickaxe())
    {
        UE_LOG(LogFort, Log, TEXT("GiveLoadoutPickaxe: %s gets none, the playlist asks for no pickaxe"), *GetName());
        return;
    }
    // A Creative game without pickaxes (15.30's "Start With Pickaxe"): a respawn in it gives none either.
    if (AFortAthenaMutator_CreativeWeaponSettings::FindPreventingPickaxe(this))
    {
        AFortAthenaMutator_CreativeWeaponSettings::UpdatePlayerPickaxe(this);
        return;
    }
    UFortKismetLibrary::K2_GiveItemToPlayer(this, Pickaxe, 1, false);
    UE_LOG(LogFort, Log, TEXT("GiveLoadoutPickaxe: %s gets %s"), *GetName(), *Pickaxe->GetName());

    // 7.40 on (no server quickbars, so Possess activates no slot here): the client slots its world inventory in item
    // order (8.20 CL-5625478 0x159CFF0 -> TryAddToQuickBar 0x1582590 -> AFortQuickBars::AddItemInternal 0x12EF570),
    // and an item added to its bar's focused slot is equipped. The StartingItems' wall came first and took the building
    // bar's focus, so the pickaxe landed unfocused and the player spawned holding the wall (#560). The server has the
    // client equip it, as it does an item that bForceFocusWhenAdded; the client keeps the guid until its quickbar has it.
    if (HasQuickBars() || !FindStaticFunction_ClientEquipItem())
    {
        return;
    }
    if (const FFortItemEntry* const Entry = FindPickaxeEntry(Pickaxe))
    {
        ClientEquipItem(Entry->ItemGuid, true);
    }
#endif
}

void AFortPlayerControllerAthena::SwapLoadoutPickaxe()
{
    // In a playlist without a pickaxe the harvesting slot holds something else, which stays: Party Royale's
    // WID_EventMode_Activator (UFortGameFrameworkComponent_EventMode) was gone after a phone booth (#1216).
    const FFortItemEntry* const OldPickaxe = PlaylistRequiresPickaxe() && !AFortAthenaMutator_CreativeWeaponSettings::FindPreventingPickaxe(this) ? FindPickaxeEntry(nullptr) : nullptr;
    const UFortWorldItemDefinition* const NewPickaxe = OldPickaxe ? GetLoadoutPickaxe() : nullptr;
    if (NewPickaxe && static_cast<UFortItemDefinition*>(OldPickaxe->ItemDefinition) != NewPickaxe)
    {
        const FGuid OldGuid = OldPickaxe->ItemGuid;
        RemoveInventoryItem(OldGuid, 1, true, true);
        GiveLoadoutPickaxe();
    }
}

bool AFortPlayerControllerAthena::PlaylistRequiresPickaxe(const UWorld* World)
{
    const AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const UFortPlaylistAthena* const Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() && UFortPlaylistAthena::HasRequirePickaxeInStartingInventory()
        ? GameState->GetCurrentPlaylist() : nullptr;
    // The class default is true (12.40, 12.50 to 13.30's constructors). A build where it isn't says nothing with it.
    const UFortPlaylistAthena* const Default = Playlist ? static_cast<UFortPlaylistAthena*>(UFortPlaylistAthena::StaticClass()->GetDefaultObject(false)) : nullptr;
    return !Default || !Default->bRequirePickaxeInStartingInventory || Playlist->bRequirePickaxeInStartingInventory;
}

const FFortItemEntry* AFortPlayerControllerAthena::FindPickaxeEntry(const UFortWorldItemDefinition* Pickaxe)
{
    AFortInventory* const Inventory = WorldInventory;
    if (!Inventory)
    {
        return nullptr;
    }
    TArray<UFortWorldItem*>& Instances = Inventory->Inventory.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        const FFortItemEntry* const Entry = Instances[Index] ? &static_cast<FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
        const UFortItemDefinition* const Definition = Entry ? static_cast<UFortItemDefinition*>(Entry->ItemDefinition) : nullptr;
        if (Definition && (Pickaxe ? Definition == Pickaxe : Definition->ItemType == EFortItemType::GetWeaponHarvest()))
        {
            return Entry;
        }
    }
    return nullptr;
}

void AFortPlayerControllerAthena::GiveTutorialPickaxe()
{
#if WITH_SERVER_CODE
    // #912: the tutorial's player spawned in build mode and couldn't leave it. The client's AFortAthenaTutorialManager puts
    // Gameplay.Status.DisableSwitchQuickbar on the player as soon as the pawn is there, and AFortQuickBarsAthena then refuses
    // every slot of the bar that isn't focused (11.10 CL-9901083 0x13D62A0). Possess's pickaxe came after that, with the
    // StartingItems' wall holding the building bar's focus. Epic's own place for it isn't in the build; here it is the
    // inventory's first item, and equipped before there is a pawn. The athena profile isn't in at login, so it is the class
    // default's pickaxe and not the player's own.
    UWorld* const World = GetWorld();
    UFortWorldItemDefinition* const Pickaxe = Role == ROLE_Authority && World && WorldInventory && !HasQuickBars()
        && FindStaticFunction_ClientEquipItem() && AFortAthenaTutorialManager::IsInWorld(this) ? GetLoadoutPickaxe() : nullptr;
    if (!Pickaxe || FindPickaxeEntry(nullptr))
    {
        return;
    }
    UFortKismetLibrary::K2_GiveItemToPlayer(this, Pickaxe, 1, false);
    UE_LOG(LogFort, Log, TEXT("Tutorial: %s gets %s before its pawn"), *GetName(), *Pickaxe->GetName());

    // An RPC sent during Login is lost (#533): the player has no connection yet. The client keeps the guid until its
    // quickbars have the item (ClientEquipItem_Implementation, 0x136B900).
    const TWeakObjectPtr<AFortPlayerControllerAthena> WeakThis(this);
    FTimerHandle Handle;
    World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakThis]()
    {
        AFortPlayerControllerAthena* const Controller = WeakThis.Get();
        if (const FFortItemEntry* const Entry = Controller ? Controller->FindPickaxeEntry(nullptr) : nullptr)
        {
            Controller->ClientEquipItem(Entry->ItemGuid, true);
            UE_LOG(LogFort, Log, TEXT("Tutorial: %s's client equips the pickaxe (pawn: %s)"), *Controller->GetName(), *GetNameSafe(reinterpret_cast<UObject*>(Controller->GetPawn())));
        }
    }), 0.1f, false);
#endif
}

void AFortPlayerControllerAthena::DropInventoryOnDeath(AFortPawn* DeadPawn)
{
#if WITH_SERVER_CODE
    // An eliminated player's loot went with them (#89): the pawn-death handler's inventory drop (1.7.2 0x864F55, before
    // the death report and the elimination) is stripped (21.40's AFortPlayerController::DropItemsOnPawnDestruction). Save
    // the World's is AFortPlayerController::DropItemsOnPawnDestruction. The STW backpack (HandleBackpackDrop, 1.7.2 slot
    // 0x2C0 0x80DB20, sized by the game mode's DeathPenaltyData) isn't called; Battle Royale's Anthem_DeathPenalty
    // (respawn delays only) would leave it empty anyway. Battle Royale drops each item as its own pickup: whole stacks of what
    // bCanBeDropped allows, so not the pickaxe or the edit tool, nor the building pieces (UFortBuildingItemDefinition's
    // constructor 0x6249D0 clears it), with the weapons' loaded ammo (21.40 0x14912C540). bDropOnDeath is
    // not the rule (21.40's CanDropItemOnDeath, 0x14AB22D10, takes such an item as well, but nothing calls it): in 1.7.2's content
    // only Athena_Shields sets it, and in 11.20's the consumables, traps and some gadgets do but no gun. The warmup island respawns the player with what they hold, so nothing drops until the
    // aircraft, when a death is an elimination (0x437C30 takes the player out of the alive players after Warmup).
    UWorld* World = DeadPawn && Role == ROLE_Authority ? GetWorld() : nullptr;
    AFortGameStateAthena* GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    AFortInventory* Inventory = WorldInventory;
    if (!GameState || GameState->GamePhase <= EAthenaGamePhase::GetWarmup() || !Inventory)
    {
        return;
    }
    // The game mode's bNeverSpawnPickupsOnPawnDeath (Athena_GameMode_FaceOff's Blueprint sets it, 11.50 paks). Best guess
    // of where Epic read it: the stripped drop itself (21.40's AFortPlayerController::DropItemsOnPawnDestruction; 1.7.2's
    // call at 0x864F55 goes to the shared empty function with no test before it), the only place a pawn's death spawns pickups.
    const AFortGameModeAthena* const GameMode = AFortGameModeAthena::HasNeverSpawnPickupsOnPawnDeath() ? Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
    if (GameMode && GameMode->bNeverSpawnPickupsOnPawnDeath)
    {
        UE_LOG(LogFort, Log, TEXT("DropInventoryOnDeath: %s drops nothing, the game mode never spawns pickups on a pawn's death"), *GetName());
        return;
    }
    // 11.10+: the pawn's bShouldDropItemsOnDeath, which the bots' own death handler asks too (CL-9901083 0x10BB10E).
    const AFortPlayerPawnAthena* const DeadAthenaPawn = AFortPlayerPawnAthena::HasShouldDropItemsOnDeath() ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(DeadPawn)) : nullptr;
    if (DeadAthenaPawn && !DeadAthenaPawn->bShouldDropItemsOnDeath)
    {
        return;
    }

    // What is still flying to the pawn is theirs and drops with the rest; it arrived after the drop, in the inventory of
    // a dead player, and was lost. The build finishes the pawn's incoming pickups (a pawn virtual: 7.40 slot 0x1E9, 10.40
    // 0x209, 13.00 0x239) when it is knocked down (13.00 0x2767870) and before the controller's inventory is cleared
    // (13.00 0x297A330), but nowhere on an elimination without a knock-down. Best guess: the stripped drop did it first.
    if (const int32_t Incoming = AFortPickup::GiveIncomingPickups(DeadPawn, this); Incoming > 0)
    {
        UE_LOG(LogFort, Log, TEXT("DropInventoryOnDeath: %s had %d pickups on their way"), *GetName(), Incoming);
    }

    // From 6.01 the game state's mutators have a say in each item (ShouldDropItem; 21.40's death drop asks
    // ShouldDropOrDestroyByItemType the same way): Playground's "Drop Items When Eliminated" set to Off is its
    // CreativeMutator_ItemDropOverride's DropAllItemsOverride at ForceKeep, and the player respawns with what they held.
    // What can't be dropped at all still isn't. The definition's bIgnoreRespawningForDroppingAsPickup (the Creative flag,
    // the Infinity Blade) is the mutator's to read: 11.20's ItemDropOverride answer (0x9F4FE60, IDB) drops such an item
    // even at ForceKeep.
    //
    // From 9.30 a mutator can also have the item destroyed (13.00 CL-13649278: AFortAthenaMutator_InventoryOverride
    // 0x1EF9A10, AFortAthenaMutator_OverrideInventoryOnce 0x1EF9B80, AFortAthenaMutator_PlayerSettingsBase 0x1EF9C30, at
    // ForceDestroy; the first two also at ForceDestroyUnlessRespawning for a player who doesn't come back). 13.00's
    // content has it as the Creative team settings' "Eliminated Player's Items" at Delete, and as MaterialDropOverride in
    // Cobalt_InventoryOverride and Infiltration_InventoryOverride. It answers "no drop" then, so without the second answer
    // the player respawned with it. Its answer doesn't look at bCanBeDropped; Core asks only about what can be dropped, so
    // the pickaxe and the building pieces stay with a respawning player.
    //
    // The answer the mutators start from is the item's own (UFortWorldItem::CanBeDropped), as in the one death drop the
    // builds still have whole, the bot controller's (13.30 0x1B34320, 0x1EAD0F0): on an island whose "Allow Item Drop" is
    // off (AFortAthenaMutator_AllowItemDrop, the team settings' bAllowItemDrop) an eliminated player keeps what no
    // "Eliminated Player's Items" setting says otherwise about.
    TArray<UFortWorldItem*> Drops;
    TArray<FGuid> DestroyedItems;
    int32_t Kept = 0;
    // "Allow Item Drop" is an island's setting: elsewhere what can be dropped drops, without asking the item.
    const bool bCreativeMatch = IsCreativeMatch(this);
    FFortItemList& ItemList = Inventory->Inventory;
    TArray<UFortWorldItem*>& Instances = ItemList.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        UFortWorldItem* WorldItem = Instances[Index];
        FFortItemEntry* ItemEntry = WorldItem ? &static_cast<FFortItemEntry&>(WorldItem->ItemEntry) : nullptr;
        UFortWorldItemDefinition* ItemDefinition = ItemEntry ? Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(ItemEntry->ItemDefinition)) : nullptr;
        if (ItemDefinition && ItemDefinition->bCanBeDropped && ItemDefinition->CanBePickupWithCount(ItemEntry->Count))
        {
            bool bShouldDestroy = false;
            const bool bShouldDrop = ShouldDropItem(ItemDefinition, !bCreativeMatch || WorldItem->CanBeDropped(), bShouldDestroy);
            if (bShouldDestroy)
            {
                DestroyedItems.Add(ItemEntry->ItemGuid);
            }
            else if (bShouldDrop)
            {
                Drops.Add(WorldItem);
            }
            else
            {
                ++Kept;
            }
        }
    }
    if (Kept > 0)
    {
        UE_LOG(LogFort, Log, TEXT("DropInventoryOnDeath: %s keeps %d items, the game state's mutators say so"), *GetName(), Kept);
    }
    for (const FGuid& ItemGuid : DestroyedItems)
    {
        RemoveInventoryItem(ItemGuid, -1, false, true);
    }
    if (DestroyedItems.Num() > 0)
    {
        UE_LOG(LogFort, Log, TEXT("DropInventoryOnDeath: %s loses %d items without a pickup, the game state's mutators say so"), *GetName(), DestroyedItems.Num());
    }

    const FVector DeathLocation = DeadPawn->GetTransform().GetLocation();
    const int32_t DropCount = Drops.Num();
    const TArray<FVector> Spots = GetInventoryDropSpots(DeadPawn, DeathLocation, DropCount);

    UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
    TArray<uint8_t> EntryStorage;
    EntryStorage.AddZeroed(static_cast<int32_t>(EntryStruct->GetStructureSize()));
    FFortItemEntry* DropEntry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
    int32_t Dropped = 0;
    int32_t Destroyed = 0;
    for (int32_t Index = 0; Index < DropCount; ++Index)
    {
        FFortItemEntry& ItemEntry = Drops[Index]->ItemEntry;
        const FGuid ItemGuid = ItemEntry.ItemGuid;
        const int32_t Count = ItemEntry.Count;
        AFortPlayerControllerZone::KeepGadgetTrackedAttributes(Drops[Index], DeadPawn);
        EntryStruct->InitializeStruct(DropEntry);
        EntryStruct->CopyScriptStruct(DropEntry, &ItemEntry);
        UFortPickupInstigatorRegistryComponent::ReleaseTrackedIndex(ItemEntry);
        if (RemoveInventoryItem(ItemGuid, Count, false, true))
        {
            // What the definition's DropBehavior destroys leaves the inventory without a pickup.
            const UFortWorldItemDefinition* const DropDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(DropEntry->ItemDefinition));
            if (DropDefinition && DropDefinition->ShouldDestroyOnDrop(Count))
            {
                ++Destroyed;
            }
            else if (UFortItemEntryComponent::SpawnDroppedActor(DeadPawn, *DropEntry, Spots[Index], true))
            {
                ++Dropped;
            }
            else if (AFortPickup* Pickup = SpawnDropPickup(*DropEntry, &DeathLocation, nullptr))
            {
                Pickup->PawnWhoDroppedPickup = DeadPawn;
                Pickup->TossOntoFloor(Spots[Index], DeadPawn);
                ++Dropped;
            }
        }
        EntryStruct->DestroyStruct(DropEntry);
    }
    UE_LOG(LogFort, Log, TEXT("DropInventoryOnDeath: %s dropped %d of %d items%s"), *GetName(), Dropped, DropCount,
        Destroyed > 0 ? *FString::Printf(TEXT(", %d destroyed by their DropBehavior"), Destroyed) : TEXT(""));
#endif
}

TArray<FVector> AFortPlayerControllerAthena::GetInventoryDropSpots(AActor* DeadPawn, const FVector& DeathLocation, int32_t Count)
{
    // The pickups are tossed from the body to their own spots around it. A ring 80 out with 50 between them left a pile
    // (#89: pickups are 60 across, AFortPickup's constructor 0x65BA90), and rings from 1.5m a meter apart spread too wide.
    // They gather close around the body instead: rings from 75 out, 65 apart, with a hand's width between neighbours, each
    // ring turned against the last and each spot moved a little at random. The stripped death drop leaves nothing to say how far 1.7.2 threw them; the toss itself
    // (AFortPickup::TossPickup, 0x6622F0) only has a fallback, a pickup aimed at the spot it starts from goes 512 out in a
    // random direction (VRand, 0x4F4E10), so these distances are chosen. A wall between the body and a spot pulls the spot
    // in to the wall, and each spot is traced down to the floor below it, from a little over the body's height (the toss
    // lands a pickup where it is aimed and finds no ground, #72).
    constexpr float Pi = 3.1415926535897932f;
    constexpr float FirstRingRadius = 75.0f;
    constexpr float RingSpacing = 65.0f;
    constexpr float PickupSpacing = 70.0f;
    const float PickupRadius = AFortPickup::GetCollisionRadius();
    constexpr float TraceHeight = 50.0f;
    constexpr float TraceDepth = 100000.0f;
    // A rider is still in its seat when its items drop (the pawn's death, 13.00 0x1E0E9C0, runs the controller's OnPawnDied
    // before the rider leaves its vehicle, 0x1E09080), and the seat is inside the vehicle's body: 13.00's physics assets have
    // a capsule for each seat (the boat's DriverCollision), the cart's hull holds its front seats and the Baller is a sphere
    // around its driver. A trace from in there hits at once, which gave every item the same spot. A pickup passes through
    // vehicles (its FortPickup profile ignores them), so the traces do too. The other riders aren't ignored: one sitting
    // close by can still block the spots on its side.
    TArray<AActor*> ActorsToIgnore;
    const AFortPlayerPawn* const Rider = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(DeadPawn));
    if (AActor* const Vehicle = Rider ? Rider->GetVehicleActor() : nullptr)
    {
        ActorsToIgnore.Add(Vehicle);
    }
    TArray<FVector> Spots;
    const float StartAngle = FMath::FRand() * 2.0f * Pi;
    for (float Radius = FirstRingRadius; Spots.Num() < Count; Radius += RingSpacing)
    {
        const int32_t RingCount = FMath::Min(FMath::Max(static_cast<int32_t>(2.0f * Pi * Radius / PickupSpacing), 1), Count - Spots.Num());
        const float Step = 2.0f * Pi / static_cast<float>(RingCount);
        const float RingStart = StartAngle + Radius / FirstRingRadius;
        for (int32_t Index = 0; Index < RingCount; ++Index)
        {
            const float Angle = RingStart + Step * (static_cast<float>(Index) + (FMath::FRand() - 0.5f) * 0.4f);
            const float Distance = Radius + (FMath::FRand() - 0.5f) * RingSpacing * 0.4f;
            const FVector Start(DeathLocation.X, DeathLocation.Y, DeathLocation.Z + TraceHeight);
            FVector Spot(Start.X + FMath::Cos(Angle) * Distance, Start.Y + FMath::Sin(Angle) * Distance, Start.Z);
            FVector WallHit;
            if (UKismetSystemLibrary::LineTraceSingle(DeadPawn, Start, Spot, 0, false, true, WallHit, ActorsToIgnore))
            {
                const float Reach = FMath::Max(FMath::Sqrt(FMath::Square(WallHit.X - Start.X) + FMath::Square(WallHit.Y - Start.Y)) - PickupRadius, 1.0f);
                Spot = FVector(Start.X + FMath::Cos(Angle) * Reach, Start.Y + FMath::Sin(Angle) * Reach, Start.Z);
            }
            FVector Floor = Spot;
            UKismetSystemLibrary::LineTraceSingle(DeadPawn, Spot, FVector(Spot.X, Spot.Y, Spot.Z - TraceDepth), 0, false, true, Floor, ActorsToIgnore);
            Spots.Add(Floor);
        }
    }
    return Spots;
}

#if WITH_SERVER_CODE
// How long after the death its client is told where its controller stands: two frames at the server's 30 Hz (#109),
// so the frame of the death has sent the game's own death RPCs (ClientOnPawnDied) and the controller's replication
// without its pawn (UNetDriver::TickFlush) ahead of it.
static constexpr float DeathViewDelay = 0.05f;

void AFortPlayerControllerAthena::SendDeathView(TWeakObjectPtr<AFortPawn> DeadPawn, FVector ViewLocation)
{
    // The game's death handling is done once the dead pawn is let go (the unpossess, at the end of the same death call,
    // AFortPawn's 1.8.2 0x7BE18F) and the controller views itself. A new pawn (a respawn) has its own place.
    APawn* Pawn = GetPawn();
    if (Pawn || GetViewTarget() != this)
    {
        const bool bNewPawn = Pawn && Pawn != static_cast<APawn*>(DeadPawn.Get());
        UE_LOG(LogFort, Log, TEXT("PlaceAtDeathLocation: %s's client wasn't told where it stands (%s)"), *GetName(),
            bNewPawn ? TEXT("it has a new pawn") : Pawn ? TEXT("it never let its dead pawn go") : TEXT("it never viewed itself"));
        return;
    }

    // Moves the client's controller to ViewLocation: ClientSetSpectatorCamera (1.8.2 0x820630, 1.8.1 0x820E80, 1.8
    // 0x819040) is SetInitialLocationAndRotation (Athena's, 1.8.2 0x4366D0: APlayerController's 0x23B6B40, which moves
    // the controller and its spawn location and sets its control rotation, then SetViewTarget(this)) and SetViewTarget
    // (this). A controller that already views itself keeps its camera: APlayerCameraManager::SetViewTarget (0x23B75D0)
    // only drops a pending blend for the target it has.
    UClass* Class = GetClass();
    UFunction* SetSpectatorCamera = Class->FindFunctionByName(FName(L"ClientSetSpectatorCamera", FNAME_Find));
    UFunction* GetControlRotation = Class->FindFunctionByName(FName(L"GetControlRotation", FNAME_Find));
    if (!SetSpectatorCamera || !GetControlRotation)
    {
        UE_LOG(LogFort, Log, TEXT("PlaceAtDeathLocation: %s's client can't be told (no ClientSetSpectatorCamera) it stands over its body"), *GetName());
        return;
    }

    // The rotation it has: with itself as its view target, Athena's GetControlRotation (1.8.2 0x41F5E0) is its root's,
    // which SetControlRotation keeps at the control rotation.
    Reflection::FParams RotationParams(GetControlRotation);
    RotationParams.Call(this);
    const FRotator* ControlRotation = RotationParams.Get<FRotator>(L"ReturnValue");
    Reflection::FParams Params(SetSpectatorCamera);
    Params.Set(L"CameraLocation", ViewLocation);
    Params.Set(L"CameraRotation", ControlRotation ? *ControlRotation : FRotator());
    Params.Call(this);
    UE_LOG(LogFort, Log, TEXT("PlaceAtDeathLocation: %s's client is told it stands over its body"), *GetName());
}
#endif

// Server: the controller of a player who just died stands over their body, and a couple of frames later, once the
// game's own death handling is done, their client's does too (the minimap follows it, #139). The camera stays the
// game's death camera (#125).
static void PlaceAtDeathLocation(AFortPlayerControllerAthena* PlayerController, AFortPawn* DeadPawn)
{
#if WITH_SERVER_CODE
    // A dead player's controller goes where Fortnite puts a dead player's view, 160 over the body (ClientOnPawnDied's
    // PendingSpectatorLocation, 1.8.2 0x8724B0): it stood where it was put when the player joined (#117). The minimap
    // follows it. SFortMiniMapAthena's paint (1.8.2 0x30CAFB0, 1.8.1 0x30C8240, 1.8 0x30B6A40) puts the player's marker
    // at their pawn and, with no pawn, at their view target (GetViewTarget, slot 0x650), which after death is the
    // controller itself, turned by its GetControlRotation (slot 0x5F0). Controllers aren't moved by replication, so the
    // client's stays where it was spawned unless it is told (#139: the marker at Pleasant Park after a death at Dusty
    // Depot, 1.8.2).
    //
    // #117 told the client from here with ClientSetSpectatorCamera, which makes the controller its own view target too.
    // This is ahead of the game's own death handling (this handler then sends ClientOnPawnDied, 0x9F8560, and the pawn
    // lets the controller go at the end of the same death call), while the client still played its pawn, and it once
    // left the camera under the middle of the map (#125). So the client is now told a couple of frames later, once the
    // server's controller has let the pawn go and views itself (SendDeathView), when the client's view target is the
    // controller already or becomes it with the death camera the game gives it then anyway. That moment is the server's
    // AFortPlayerController::SetPawn(nullptr) at the unpossess, which is intact game code with nothing to bind (its
    // PendingSpectatorLocation branch, 5.40 0x11D68E0, only runs on the client, where ClientOnPawnDied sets it), and the
    // replication that has to go first is the frame's: a world timer runs it after that frame. The death camera itself is
    // the game's: the camera picks DeathCameraClass for a controller viewing itself (AFortPlayerCameraBase, 1.8.2
    // 0x4FDFB0), which stays where the camera last was (UFortDeathCameraMode, 0x519650) and turns to the death report's
    // KillerPawn. In a self-elimination (a fall, their own grenade: "YOU ELIMINATED YOURSELF!") that is the dead pawn,
    // so it looks down at the body, at the floor once the body is gone (#139's camera that showed only the floor). Five
    // seconds after the death, SpectateOnDeath (1.8.2 0x4387F0, the Athena handler's timer) spectates a teammate, the
    // killer or anyone still alive, and the minimap then follows them.
    constexpr float DeathViewHeight = 160.0f;
    UWorld* World = PlayerController->GetWorld();
    if (!DeadPawn || PlayerController->Role != ROLE_Authority || !World)
    {
        return;
    }

    const FVector Body = DeadPawn->GetTransform().GetLocation();
    const FVector ViewLocation(Body.X, Body.Y, Body.Z + DeathViewHeight);
    PlayerController->SetActorLocation(ViewLocation, false, true);
    // Bound to the controller, so the timer manager drops it with the controller (a player who leaves meanwhile).
    FTimerHandle DeathViewTimerHandle;
    World->GetTimerManager().SetTimer(DeathViewTimerHandle, FTimerDelegate::CreateUObject(PlayerController, &AFortPlayerControllerAthena::SendDeathView, TWeakObjectPtr<AFortPawn>(DeadPawn), ViewLocation),
        DeathViewDelay, false);
    // The body's facing on the server is what the dying player's own client turns its pawn to once the pawn is let go
    // (#332: the death montage, PlayerDeath_Athena, plays at the pawn's own rotation; nothing in the death turns it).
    UE_LOG(LogFort, Log, TEXT("PlaceAtDeathLocation: %s stands over its body at (%.0f, %.0f, %.0f), the body facing yaw %.0f"), *PlayerController->GetName(), ViewLocation.X, ViewLocation.Y, ViewLocation.Z,
        DeadPawn->GetActorRotation().Yaw);
#endif
}

UAthenaPlayerMatchReport* AFortPlayerControllerAthena::GetMatchReport()
{
    // BeginPlay makes it (1.10 0x42B1B0: NewObject<UAthenaPlayerMatchReport>(this)) on the server as on the client; a
    // controller whose BeginPlay hasn't run yet gets it the same way.
    if (!HasMatchReport())
    {
        return nullptr;
    }
    UAthenaPlayerMatchReport* Report = MatchReport;
    if (!Report && UAthenaPlayerMatchReport::StaticClass())
    {
        Report = NewObject<UAthenaPlayerMatchReport>(this, UAthenaPlayerMatchReport::StaticClass());
        MatchReport = Report;
    }
    return Report;
}

void AFortPlayerControllerAthena::ClientSendMatchStatsForPlayer(const FAthenaMatchStats& Stats)
{
    Reflection::FParams Params(FindStaticFunction_ClientSendMatchStatsForPlayer(), true);
    if (Params.CopyStruct(L"Stats", &Stats))
    {
        Params.Call(this);
    }
}

void AFortPlayerControllerAthena::ClientSendTeamStatsForPlayer(const FAthenaMatchTeamStats& TeamStats)
{
    Reflection::FParams Params(FindStaticFunction_ClientSendTeamStatsForPlayer(), true);
    if (Params.CopyStruct(L"TeamStats", &TeamStats))
    {
        Params.Call(this);
    }
}

void AFortPlayerControllerAthena::ClientSendEndBattleRoyaleMatchForPlayer(bool bSuccess, const FAthenaRewardResult* Result)
{
    Reflection::FParams Params(FindStaticFunction_ClientSendEndBattleRoyaleMatchForPlayer(), true);
    if (Params.Set(L"bSuccess", bSuccess) && (!Result || Params.CopyStruct(L"Result", Result)))
    {
        Params.Call(this);
    }
}

bool AFortPlayerControllerAthena::HasClientNotifyTeamWonFinisher()
{
    UFunction* Function = FindStaticFunction_ClientNotifyTeamWon();
    return Function && Reflection::FParams(Function).Has(L"FinisherPawn");
}

void AFortPlayerControllerAthena::ClientNotifyTeamWon(APawn* FinisherPawn, const UFortWeaponItemDefinition* FinishingWeapon, EDeathCause DeathCause)
{
    Reflection::FParams Params(FindStaticFunction_ClientNotifyTeamWon(), true);
    if (Params.Set(L"FinisherPawn", FinisherPawn) && Params.Set(L"FinishingWeapon", FinishingWeapon) && Params.Set(L"DeathCause", static_cast<uint8_t>(DeathCause)))
    {
        Params.Call(this);
    }
}

void AFortPlayerControllerAthena::ClientReportPhaseFound(const FString& Phase)
{
    Reflection::FParams Params(FindStaticFunction_ClientReportPhaseFound(), true);
    if (Params.Set(L"Phase", Phase))
    {
        Params.Call(this);
    }
}

void AFortPlayerControllerAthena::ServerThankBusDriverCheck()
{
    // A server RPC called on the server runs its _Implementation locally.
    Reflection::FParams(FindStaticFunction_ServerThankBusDriverCheck(), true).Call(this);
}

void AFortPlayerControllerAthena::ClientReportTournamentPlacementPointsScored(int32_t Placement, int32_t PointsEarned)
{
    Reflection::FParams Params(FindStaticFunction_ClientReportTournamentPlacementPointsScored());
    if (Params.Set(L"Placement", Placement) && Params.Set(L"PointsEarned", PointsEarned))
    {
        Params.Call(this);
    }
}

static void CleanupLateRespawnOf(AFortPlayerControllerAthena* PC)
{
    AFortGameModeAthena::CleanupLatePlayerRespawnAttemptCall(AFortGameModeAthena::GetCurrent(PC), PC);
}

void AFortPlayerControllerAthena::HookCallSites()
{
#if WITH_SERVER_CODE
    if (uint8_t* const Call = Finder::PawnPendingDestroyRemovalCall())
    {
        Hooks::RedirectCall(L"AFortPlayerControllerAthena::PawnPendingDestroy -> AFortGameModeAthena::CleanupLatePlayerRespawnAttempt", Call, reinterpret_cast<void*>(&AFortGameModeAthena::CleanupLatePlayerRespawnAttemptCall));
    }
    else
    {
        // 16.00 has no call left after the log: it goes over the log's verbosity test ("mov rcx, <controller>", call, jump to the
        // code after the branch); CleanupLatePlayerRespawnAttempt logs the same.
        uint8_t* Return = nullptr;
        uint8_t Register = 0;
        if (uint8_t* const LogTest = Finder::PawnPendingDestroyRemovalLog(Return, Register))
        {
            const uint8_t Arguments[] = { static_cast<uint8_t>(0x48 | (Register >> 3)), 0x8B, static_cast<uint8_t>(0xC8 | (Register & 7)) };
            Hooks::InsertCall(L"AFortPlayerControllerAthena::PawnPendingDestroy -> AFortGameModeAthena::CleanupLatePlayerRespawnAttempt", LogTest, Arguments, sizeof(Arguments),
                reinterpret_cast<void*>(&CleanupLateRespawnOf), Return);
        }
    }
    // The end-of-match screen's stats (AFortPlayerController::SendMatchStatsForPlayer) are read with the StatManager's
    // getter: found now, on a build whose screen takes them, so the log tells at the start.
    if (FindStaticFunction_ClientSendMatchStatsForPlayer())
    {
        Finder::ResolveMatchStatsLive();
        UE_LOG(LogFortPlayerController, Log, TEXT("Battle Royale: the end-of-match screen takes FAthenaMatchStats (%s%s), the match report %s, the player state %s"), FAthenaMatchStats::IsReflected() ? L"reflected" : L"not reflected",
            FAthenaMatchStats::HasStatSlots() ? L", 21.40's Stats slots and WeaponStats" : L"", UAthenaPlayerMatchReport::HasStats() && HasMatchReport() ? L"holds them" : L"is missing",
            AFortPlayerStateAthena::HasDownScore() ? L"has DownScore" : L"has no DownScore");
    }
    // ShouldDropItem (from 6.01), which the death's item drop asks: only a build with a mutator that answers it has the
    // virtual. Up to 6.2x that is AFortAthenaMutator_ItemDropOverride (Playground's "Drop Items When Eliminated"). 6.30
    // drops that class; AFortAthenaMutator_InventoryOverride answers instead. Its FortGameStateAthena_ShouldDropItem
    // (6.31 0xD3C4C0, slot 0xE2) keeps every weapon, ammo, material, trap, gadget and consumable when its
    // DropAllItemsOverride is ForceKeep, as 6.31's Team Rumble has it (RespawnInventoryDropMutator). The game state asks
    // its mutators at 0xCBAD80, and AFortPlayerControllerAthena's override (0xCEF46A) calls that. Without this the
    // finder never ran on 6.30+, and a Team Rumble player dropped their whole inventory on each death.
    if (FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaMutator_ItemDropOverride")
        || FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaMutator_InventoryOverride"))
    {
        // 7.20 (CL-4727874, slot 0x32D, 0xD67710) walks a mutator iterator in the override, which reads each mutator list
        // component's Mutators (mov rcx, [rdx+110h], 0xD6780F).
        Finder::ResolveShouldDropItemLive(AFortGameStateAthena::GameplayMutatorsOffset() >= 0 ? AFortGameStateAthena::GameplayMutatorsOffset()
            : (AFortGameStateAthena::HasMutatorListComponent() ? UFortMutatorListComponent::MutatorsOffset() : -1));
    }
    // Only a build whose mutators have a say in what a player can drop: before that the item's answer is its flag.
    if (FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaMutator_AllowItemDrop"))
    {
        Finder::ResolveWorldItemCanBeDroppedLive(UFortWorldItemDefinition::CanBeDroppedOffset());
    }
#endif
    // The pawn-death handler's stripped drop is redirected in both modes: AFortPlayerController::HookDropItemsOnPawnDestruction.
}

void AFortPlayerControllerAthena::PawnDiedInventoryDropCall(AFortPlayerController* Controller, void* Unused, const FGameplayTagContainer* DamageTags, AFortPawn* DeadPawn, bool* bOutDroppedBackpack)
{
    // The handler passes the controller's MyFortPawn. Battle Royale drops no backpack, so bDroppedBackpack stays false
    // and the other controllers keep the stub's nothing. It is also where the dead player's controller is moved to their
    // body, before the handler sends ClientOnPawnDied.
    if (AFortPlayerControllerAthena* AthenaController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller)))
    {
        AthenaController->DropInventoryOnDeath(DeadPawn);
        PlaceAtDeathLocation(AthenaController, DeadPawn);
        if (AFortGameModeAthena* const AthenaGameMode = AFortGameModeAthena::GetCurrent(AthenaController))
        {
            AthenaGameMode->PrepareAlivePlayerRemoval(AthenaController);
        }
        // The pawn dies because its player leaves (PawnLeavingGame): a Creative match is over for them (#696).
        AFortGameModeAthena* GameMode = AthenaController->IsDisconnecting() ? AFortGameModeAthena::GetCurrent(AthenaController) : nullptr;
        if (GameMode)
        {
            GameMode->SendCreativeRankStatEvent(AthenaController);
        }
    }
}

void AFortPlayerControllerAthena::RemoveAllInventoryItems()
{
#if WITH_SERVER_CODE
    // What the warmup island gave stayed for the whole match (#86). The aircraft phase (StartAircraftPhase, 1.7.2 0x3FFB60)
    // calls a stripped function with each controller after it destroys the warmup pawn (Finder::AircraftPhasePlayerCleanupCall;
    // on 1.8.1/1.8.2 the one just before, once the pawn's weapon is unequipped; on 2.2, where that one is compiled in, its
    // call to ActivateSlot, #190), which runs this: every item that isn't one of Athena_GameMode's StartingItems goes (weapons, ammo, consumables, traps,
    // and the materials, which start at 0), the starting items stay at their starting count.
    AFortGameModeAthena* GameMode = AFortGameModeAthena::GetCurrent(this);
    AFortInventory* Inventory = WorldInventory;
    if (Role != ROLE_Authority || !GameMode || !Inventory)
    {
        return;
    }

    // 1.8's pickaxe is the loadout's, not a starting item: it stays too.
    const TStructArray<FItemAndCount>& StartingItems = GameMode->StartingItems;
    const UFortWorldItemDefinition* Pickaxe = GetLoadoutPickaxe();
    const auto StartingCount = [&StartingItems, Pickaxe](const UFortItemDefinition* ItemDefinition)
    {
        if (Pickaxe && ItemDefinition == Pickaxe)
        {
            return 1;
        }
        for (int32_t Index = 0; Index < StartingItems.Num(); ++Index)
        {
            const FItemAndCount& Entry = StartingItems[Index];
            if (static_cast<UFortItemDefinition*>(Entry.Item) == ItemDefinition)
            {
                return FMath::Max(static_cast<int32_t>(Entry.Count), 0);
            }
        }
        // Not a starting item: it goes at any count, an empty one too (3.3's Remote Explosives detonator stays at 0
        // while thrown charges are out).
        return -1;
    };

    // Count -1 takes the whole item.
    TArray<TPair<FGuid, int32_t>> Removals;
    FFortItemList& ItemList = Inventory->Inventory;
    TArray<UFortWorldItem*>& Instances = ItemList.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        FFortItemEntry* Entry = Instances[Index] ? &static_cast<FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
        const int32_t Keep = Entry ? StartingCount(Entry->ItemDefinition) : 0;
        if (Entry && Entry->Count > Keep)
        {
            Removals.Add({ Entry->ItemGuid, Keep > 0 ? Entry->Count - Keep : -1 });
        }
    }

    // A focused slot that empties would be activated again (ServerRemoveItemInternal), for a pawn that is gone. The
    // player leaves the aircraft with the harvesting tool (slot 0) instead, which Possess equips.
    AFortQuickBars* Bars = QuickBars;
    FQuickBar* PrimaryQuickBar = Bars ? &static_cast<FQuickBar&>(Bars->PrimaryQuickBar) : nullptr;
    const int32_t FocusedSlot = PrimaryQuickBar ? static_cast<int32_t>(PrimaryQuickBar->CurrentFocusedSlot) : -1;
    if (FocusedSlot > 0 && FocusedSlot < PrimaryQuickBar->Slots.Num())
    {
        const TArray<FGuid>& SlotItems = Bars->GetSlot(EFortQuickBars::GetPrimary(), FocusedSlot).Items;
        const bool bEmptied = !SlotItems.ContainsByPredicate([&Removals](const FGuid& Guid)
        {
            return !Removals.ContainsByPredicate([&Guid](const TPair<FGuid, int32_t>& Removal) { return Removal.Key == Guid && Removal.Value < 0; });
        });
        if (bEmptied)
        {
            PrimaryQuickBar->CurrentFocusedSlot = 0;
            PrimaryQuickBar->PreviousFocusedSlot = 0;
        }
    }

    for (const auto& [ItemGuid, Count] : Removals)
    {
        RemoveInventoryItem(ItemGuid, Count, true);
    }
    GiveStartingItems(StartingItems);
    UE_LOG(LogFort, Log, TEXT("RemoveAllInventoryItems: %s boards the aircraft with its starting items, %d warmup items taken"), *GetName(), Removals.Num());
#endif
}

// "Play a match with a friend" (from 3.0): the client's AddSquadMember (7.30 0xD4C2C0) sends ServerSendSquadFriend for a
// squadmate (a player state with a PlayerId and the local player's SquadId) whom its social list has as a friend. Its
// _Implementation is the shared empty function (7.30 slot 0x41B, from 6.31 to 7.40 and in 8.30's image too), and nothing
// else fills the player state's FriendsInSquad, so the match's SquadFriend.Count (FriendsInSquad.Num() in the quest
// condition context, 7.30 0x1461F50) stayed 0 for complete_athena_friend ("SquadFriend.Count > 0": daily_athena_friend,
// battlepass_athena_friend), which Core-Backend counts from the match's results with its own friends list. No build on
// hand keeps the body; the RPC's name, its parameter and the member are the evidence.
void AFortPlayerControllerAthena::ServerSendSquadFriend_Implementation(AFortPlayerStateAthena* FriendInSquad)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* SenderState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    if (!SenderState || !FriendInSquad || FriendInSquad == SenderState)
    {
        return;
    }

    // Core's: the client only names a member of its own squad (its SquadId, else its team where the build has no
    // squads); the server holds it to that, as only it can.
    const bool bSquads = AFortPlayerStateAthena::HasSquadId() && static_cast<uint8_t>(SenderState->SquadId) != 0;
    if (FriendInSquad->TeamIndex != SenderState->TeamIndex || (bSquads && FriendInSquad->SquadId != SenderState->SquadId))
    {
        UE_LOG(LogFort, Log, TEXT("ServerSendSquadFriend: %s named %s, who isn't in their squad"), *GetName(), *FriendInSquad->GetName());
        return;
    }

    TArray<AFortPlayerStateAthena*>& Friends = SenderState->FriendsInSquad;
    if (!Friends.Contains(FriendInSquad))
    {
        Friends.Add(FriendInSquad);
        UE_LOG(LogFort, Log, TEXT("ServerSendSquadFriend: %s plays with their friend %s (%d in the squad)"), *GetName(), *FriendInSquad->GetName(), Friends.Num());
    }
#endif
}

void AFortPlayerControllerAthena::ServerSendSquadFriend_ImplementationHK(AFortPlayerControllerAthena* This, AFortPlayerStateAthena* FriendInSquad)
{
    This->ServerSendSquadFriend_Implementation(FriendInSquad);
}

// Anonymous Mode (7.30, the settings' "Anonymous Mode"; UFortClientSettingsRecord::bAnonymousMode): the client's
// OnReadyToStartMatch (7.30 0xD73A60, AFortPlayerControllerAthena's slot 0x28D) sends ServerEnableAnonymousMode when the
// local setting is on (IsUsingAnonymousMode, 0x14411C0). Its _Implementation is the shared empty function (7.30 slot
// 0x419, 7.40 and 8.30 too), and nothing else sets the player state's replicated bUsingAnonymousMode, which every other
// team's client reads to show the player as "Anonymous" (0xD671A0): their name showed instead. No build on hand keeps
// the body; the RPC (no parameters), the replicated member and its reader are the evidence.
void AFortPlayerControllerAthena::ServerEnableAnonymousMode_Implementation()
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    if (!AthenaState || AthenaState->bUsingAnonymousMode)
    {
        return;
    }
    AthenaState->bUsingAnonymousMode = true;
    UE_LOG(LogFort, Log, TEXT("ServerEnableAnonymousMode: %s plays in Anonymous Mode"), *GetName());
#endif
}

void AFortPlayerControllerAthena::ServerEnableAnonymousMode_ImplementationHK(AFortPlayerControllerAthena* This)
{
    This->ServerEnableAnonymousMode_Implementation();
}

// Anonymous Character Mode (10.40 on hand; UFortClientSettingsRecord's own setting beside Anonymous Mode): the same
// OnReadyToStartMatch (10.40 0x1249A60) sends ServerEnableAnonymousCharacterMode when the local setting is on
// (IsUsingAnonymousCharacterMode, 0x19F0A90). Its _Implementation is the shared empty function (10.40 slot 0x45F, two
// before ServerEnableAnonymousMode's 0x461), and nothing else sets the player state's replicated
// bUsingAnonymousCharacterMode. No build on hand keeps the body; the RPC (no parameters) and the replicated member are
// the evidence. Only the flag is restored: what read it on the server (the "safety character" other teams got, per
// bAnonymousCharacterModeSafetyCharacterReplication and UGameDataCosmetics' Valid*SkinsForAnonymousMode) is stripped
// too and no 10.40 client code reads the bit.
void AFortPlayerControllerAthena::ServerEnableAnonymousCharacterMode_Implementation()
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    if (!AthenaState || AthenaState->bUsingAnonymousCharacterMode)
    {
        return;
    }
    AthenaState->bUsingAnonymousCharacterMode = true;
    UE_LOG(LogFort, Log, TEXT("ServerEnableAnonymousCharacterMode: %s plays in Anonymous Character Mode"), *GetName());
#endif
}

void AFortPlayerControllerAthena::ServerEnableAnonymousCharacterMode_ImplementationHK(AFortPlayerControllerAthena* This)
{
    This->ServerEnableAnonymousCharacterMode_Implementation();
}

// Streamer Mode (6.x to 7.20, the setting Anonymous Mode replaced): the client's OnReadyToStartMatch (7.10 0xC7DEC0) sends
// ServerEnableStreamerMode when the local setting is on (0x1318110). Its _Implementation is the shared empty function
// (7.10 slot 0x413, after _Validate's return true; 6.21 0x3F6 too), and nothing else sets the player state's replicated
// bUsingStreamerMode, which every other team's client reads to show the player as "Streamer" (0xC8FB70): their name
// showed instead. No build on hand keeps the body; the RPC (no parameters), the replicated member and its reader are the
// evidence, as for ServerEnableAnonymousMode.
void AFortPlayerControllerAthena::ServerEnableStreamerMode_Implementation()
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    if (!AthenaState || AthenaState->bUsingStreamerMode)
    {
        return;
    }
    AthenaState->bUsingStreamerMode = true;
    UE_LOG(LogFort, Log, TEXT("ServerEnableStreamerMode: %s plays in Streamer Mode"), *GetName());
#endif
}

void AFortPlayerControllerAthena::ServerEnableStreamerMode_ImplementationHK(AFortPlayerControllerAthena* This)
{
    This->ServerEnableStreamerMode_Implementation();
}

// The match abandon dialog (9.30 on; FortTournamentAbandonMatchDialog's Leave Match and Continue Match) sends
// ServerRespondToAbandonMatch. Its _Implementation is the shared empty function (9.21 slot 0x41A, 9.41 0x41C, after
// _Validate's return true), so an answer changed nothing and OnMatchAbandonTimeout kicked every team still CanAbandon
// (CoreV2 #758). 21.40 names the game mode's AFortGameModeAthena::RespondToAbandonMatch, which no build on hand keeps.
void AFortPlayerControllerAthena::ServerRespondToAbandonMatch_Implementation(bool bAbandon)
{
#if WITH_SERVER_CODE
    if (AFortGameModeAthena* GameMode = AFortGameModeAthena::GetCurrent(this))
    {
        GameMode->RespondToAbandonMatch(this, bAbandon);
    }
#endif
}

void AFortPlayerControllerAthena::ServerRespondToAbandonMatch_ImplementationHK(AFortPlayerControllerAthena* This, bool bAbandon)
{
    This->ServerRespondToAbandonMatch_Implementation(bAbandon);
}

// 21.40's flow is the mutator's own handler; the panel only offers what the mutator replicated, so it checks nothing else.
void AFortPlayerControllerAthena::ServerSelectMutatorItem_Implementation(AFortAthenaMutator* Mutator, int32_t ItemIndex, int32_t PayloadData)
{
#if WITH_SERVER_CODE
    if (Mutator)
    {
        Mutator->OnMutatorItemSelected(this, ItemIndex, PayloadData);
    }
#endif
}

void AFortPlayerControllerAthena::ServerSelectMutatorItem_ImplementationHK(AFortPlayerControllerAthena* This, AFortAthenaMutator* Mutator, int32_t ItemIndex, int32_t PayloadData)
{
    // 13.20 (CL-13777676) adds PayloadData; older thunks leave the register as it was.
    static const bool bTakesPayloadData = FindStaticFunction_ServerSelectMutatorItem()->FindPropertyByName(FName(L"PayloadData", FNAME_Find)) != nullptr;
    This->ServerSelectMutatorItem_Implementation(Mutator, ItemIndex, bTakesPayloadData ? PayloadData : 0);
}

void AFortPlayerControllerAthena::HookPlayerStateRpcVTables()
{
#if WITH_SERVER_CODE
    const TTuple<UFunction*, bool, void*, const wchar_t*> Restorations[] = {
        MakeTuple(FindStaticFunction_ServerSendSquadFriend(), AFortPlayerStateAthena::HasFriendsInSquad(), reinterpret_cast<void*>(&ServerSendSquadFriend_ImplementationHK), L"AFortPlayerControllerAthena::ServerSendSquadFriend_Implementation"),
        MakeTuple(FindStaticFunction_ServerEnableAnonymousMode(), AFortPlayerStateAthena::HasUsingAnonymousMode(), reinterpret_cast<void*>(&ServerEnableAnonymousMode_ImplementationHK), L"AFortPlayerControllerAthena::ServerEnableAnonymousMode_Implementation"),
        MakeTuple(FindStaticFunction_ServerEnableAnonymousCharacterMode(), AFortPlayerStateAthena::HasUsingAnonymousCharacterMode(), reinterpret_cast<void*>(&ServerEnableAnonymousCharacterMode_ImplementationHK), L"AFortPlayerControllerAthena::ServerEnableAnonymousCharacterMode_Implementation"),
        MakeTuple(FindStaticFunction_ServerEnableStreamerMode(), AFortPlayerStateAthena::HasUsingStreamerMode(), reinterpret_cast<void*>(&ServerEnableStreamerMode_ImplementationHK), L"AFortPlayerControllerAthena::ServerEnableStreamerMode_Implementation"),
        MakeTuple(FindStaticFunction_ServerRespondToAbandonMatch(), AFortPlayerStateAthena::HasMatchAbandonState(), reinterpret_cast<void*>(&ServerRespondToAbandonMatch_ImplementationHK), L"AFortPlayerControllerAthena::ServerRespondToAbandonMatch_Implementation"),
        MakeTuple(FindStaticFunction_ServerSelectMutatorItem(), AFortAthenaMutator::OnMutatorItemSelectedIndex() >= 0, reinterpret_cast<void*>(&ServerSelectMutatorItem_ImplementationHK), L"AFortPlayerControllerAthena::ServerSelectMutatorItem_Implementation"),
    };

    for (const auto& [Function, bMembers, Implementation, Name] : Restorations)
    {
        if (!Function || !bMembers)
        {
            continue;
        }
        const int32_t Index = Finder::ImplementationIndex(Function);
        if (Index < 0)
        {
            UE_LOG(LogFortPlayerController, Error, TEXT("Finder: %s slot not found"), Name);
            continue;
        }

        // Only the classes whose slot is the shared empty function (every Athena controller class in 6.31 to 7.40).
        int32_t Swapped = 0;
        for (TObjectIterator<UClass> It; It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && VTable[Index] == Natives::SharedEmptyFunction)
            {
                Swapped += Hooks::SwapVTable(Name, VTable, Index, Implementation) ? 1 : 0;
            }
        }
        if (Swapped > 0)
        {
            UE_LOG(LogFortPlayerController, Log, TEXT("Finder: %s (slot 0x%X) is stripped, restored in %d controller classes"), Name, Index, Swapped);
        }
        else
        {
            UE_LOG(LogFortPlayerController, Log, TEXT("Finder: %s (slot 0x%X) is native in this build"), Name, Index);
        }
    }
#endif
}

TOptional<FVector> AFortPlayerControllerAthena::GetMapMarkerPosition() const
{
#if WITH_SERVER_CODE
    // 8.20 on. 8.00 and 8.10 keep their stripped ServerAddMapMarker, so the server knows no marker there.
    if (Member_MarkerComponent.IsAvailable())
    {
        UAthenaMarkerComponent* const Markers = MarkerComponent;
        return Markers ? Markers->GetCurrentLocationMarkerPosition() : TOptional<FVector>();
    }
    // Up to 7.40: ServerPlaceMapCursor's, zero without a marker.
    const AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    const FVector2D Marker = State && AFortPlayerStateAthena::HasMapIndicatorPos() ? static_cast<FVector2D>(State->MapIndicatorPos) : FVector2D(0.0f, 0.0f);
    return Marker.IsZero() ? TOptional<FVector>() : TOptional<FVector>(FVector(Marker.X, Marker.Y, 0.0f));
#else
    return {};
#endif
}

void AFortPlayerControllerAthena::TeleportToMapMarker()
{
    // Compiled out where this class has it (7.40 0x866D10, the exec all empty functions share); from 8.xx the cheat manager's.
    if (UFortCheatManager* const FortCheatManager = Cast<UFortCheatManager>(static_cast<UObject*>(CheatManager)))
    {
        FortCheatManager->TeleportToMapMarker();
    }
}

DEFINE_FUNCTION(AFortPlayerControllerAthena::execTeleportToMapMarker)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerControllerAthena*>(Context)->TeleportToMapMarker();
    P_NATIVE_END;
}

void AFortPlayerControllerAthena::SetWarmupPlayerStart(AFortPlayerStartWarmup* InWarmupPlayerStart)
{
#if WITH_SERVER_CODE
    static const uintptr_t Function = []
    {
        const std::vector<uintptr_t> Refs = Finder::StringRefs(L"Assigning FortPlayerStartWarmup [%s] with PlayerClaimedCount [%d] to FortPlayerControllerAthena [%s]");
        const uintptr_t Found = Refs.size() == 1 ? Finder::FunctionStart(Refs[0]) : 0;
        if (!Found)
        {
            Log::Error(L"Finder: AFortPlayerControllerAthena::SetWarmupPlayerStart not found, players may share a warmup start");
        }
        return Found;
    }();
    if (Function)
    {
        reinterpret_cast<void (*)(AFortPlayerControllerAthena*, AFortPlayerStartWarmup*)>(Function)(this, InWarmupPlayerStart);
    }
#endif
}
