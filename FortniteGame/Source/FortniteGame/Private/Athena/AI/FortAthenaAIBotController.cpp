#include "pch.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Abilities/FortAbilitySet.h"
#include "Abilities/GameplayAbility.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemInterface.h"
#include "AI/Navigation/NavigationSystem.h"
#include "Athena/AI/AthenaAISystem.h"
#include "Athena/AI/AthenaNavSystem.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/AI/FortAthenaAIBotAttackingDigestedSkillSet.h"
#include "Athena/AI/FortAthenaAIBotCustomizationData.h"
#include "Athena/AI/FortAthenaAIBotEvaluator_Loot.h"
#include "Athena/AI/FortAthenaAIEvaluatorComponent.h"
#include "Athena/AI/FortAthenaAISpawnerDataComponent_AIBotSkillset.h"
#include "Athena/AI/FortAthenaAISpawnerDataComponent_CosmeticLibrary.h"
#include "Athena/AI/FortAthenaBTService_PickUpLoot.h"
#include "Athena/AI/FortAthenaNPCLoopStateComponent.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/AI/FortAthenaAISpawnerDataComponent_AIBotAffiliation.h"
#include "Athena/AI/Systems/AthenaAIServiceLoot.h"
#include "Athena/FortAthenaMapInfo.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/Mutators/FortAthenaMutator_AdHocSquads.h"
#include "Athena/Mutators/FortAthenaMutator_BasicLimitedLives.h"
#include "Athena/Mutators/FortAthenaMutator_Bots.h"
#include "Athena/Mutators/FortAthenaMutator_Crucible.h"
#include "Athena/Mutators/FortAthenaMutator_GG.h"
#include "Athena/Mutators/FortAthenaMutator_Gibson.h"
#include "Athena/Mutators/FortAthenaMutator_Payback.h"
#include "Athena/Mutators/FortAthenaMutator_PlayerMarker.h"
#include "Athena/Mutators/FortAthenaMutator_RespawnAndSpectateSelect.h"
#include "Athena/Mutators/FortAthenaMutator_Infiltration.h"
#include "Athena/Mutators/FortAthenaMutator_SynchronizedTeleport.h"
#include "Athena/Mutators/FortAthenaMutator_Wax.h"
#include "BlueprintGameplayTagLibrary.h"
#include "Components/PrimitiveComponent.h"
#include "Containers/Set.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "HAL/UnrealMemory.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Kismet/GameplayStatics.h"
#include "Items/FortInventoryOwnerInterface.h"
#include "Items/FortPickup.h"
#include "FortActorComponent_Affiliation.h"
#include "FortGlobals.h"
#include "FortKismetLibrary.h"
#include "FortTeamInfo.h"
#include "Weapons/FortWeapon.h"
#include "Log.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Player/FortControllerComponent_InventoryService.h"
#include "Player/FortPlayerState.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/PrimaryAssetId.h"
#include "UObject/ScriptInterface.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "Logging/LogMacros.h"
#include "Player/FortControllerComponent_PerkSystem.h"
#if WITH_SERVER_CODE
#include "ArsenicCorePlayerComponent.h"
#include "Conversation/FortNPCConversationParticipantComponent.h"
#include "FortAthenaMutator_ArsenicCore.h"
#include "FortAthenaMutator_Bodyguard.h"
#include "FortAthenaMutator_Daybreak.h"
#include "FortAthenaMutator_Vendetta.h"
#include "VendettaHunterAIBotController.h"
#include "FortAthenaMutator_CobaltHighTower.h"
#include "FortAthenaMutator_Hydrogen.h"
#include "FortAthenaMutator_InventoryOverride_CobaltHighTower.h"
#include "HydrogenObjectiveActor.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogAthenaBots, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogAthenaBots)

#if WITH_SERVER_CODE
namespace
{
    // The match's bots' warmup, for AFortAthenaAIBotController::LogWarmupSummary.
    struct FBotWarmupStats
    {
        // Every bot controller configured so far: a second configure is its respawn (CL-9562734 0x10A6170, armed on the
        // controller's timer by 0x10A8020 for a bot with bCanBeRespawnedOnDeath, spawns a new pawn and runs the bot
        // manager's configure step again).
        TSet<FName> Configured;
        int32_t Respawns = 0;
        int32_t WarmupRespawns = 0;
        int32_t WarmupDeaths = 0;
        int32_t WarmupDeathsByBots = 0;
        int32_t WarmupDeathsByPlayers = 0;
        bool bLogged = false;
    };
}

static FBotWarmupStats& BotWarmupStats()
{
    static FBotWarmupStats Stats;
    return Stats;
}

static bool IsWarmup(AActor* Actor)
{
    UWorld* const World = Actor ? Actor->GetWorld() : nullptr;
    const AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    return GameState && GameState->GamePhase <= EAthenaGamePhase::GetWarmup();
}

// A building piece (BuildingItemData_Wall and the rest): the bot holds it only for the build task's UseBuildingTool, so
// it takes no weapon slot and stays through the warmup's reset, as a player's.
static bool IsBuildingPiece(const UFortItemDefinition* Definition)
{
    return Definition && static_cast<uint8_t>(Definition->ItemType) == static_cast<uint8_t>(EFortItemType::GetBuildingPiece());
}
// What the bot was given: how many items, its pickaxe's weapon and what is in its hand.
struct FBotItemGrant
{
    int32_t Given = 0;
    UFortWeaponItemDefinition* Pickaxe = nullptr;
    UFortWeaponItemDefinition* InHand = nullptr;
};

struct FBotStartupItem
{
    UFortItemDefinition* Item = nullptr;
    int32_t Count = 1;
};

// A bot's item list, as ListProperty says the build has it: item definitions up to 13.00 (one of each), FItemAndCounts
// from 13.20 (CL-13777676: UFortAthenaAISpawnerDataComponent_InventoryBase::GetInventoryItems, IFortInventoryOwnerInterface::
// InitializeInventory).
static TArray<FBotStartupItem> StartupItemsOf(const FScriptArray& List, UProperty* ListProperty)
{
    TArray<FBotStartupItem> StartupItems;
    const UProperty* const Element = ListProperty && ListProperty->GetClass()->HasAnyCastFlag(CASTCLASS_UArrayProperty) ? static_cast<UArrayProperty*>(ListProperty)->Inner : nullptr;
    const UStructProperty* const StructProperty = Element && Element->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty) ? static_cast<const UStructProperty*>(Element) : nullptr;
    if (!StructProperty)
    {
        for (UFortItemDefinition* const Item : reinterpret_cast<const TArray<UFortItemDefinition*>&>(List))
        {
            StartupItems.Add({ Item, 1 });
        }
        return StartupItems;
    }
    if (!FItemAndCount::StaticStruct() || StructProperty->Struct != FItemAndCount::StaticStruct())
    {
        static bool bLogged = false;
        if (!bLogged)
        {
            bLogged = true;
            UE_LOG(LogAthenaBots, Error, TEXT("Phoebe: the bots' item list holds neither item definitions nor FItemAndCounts in this build, so they get no items"));
        }
        return StartupItems;
    }
    const TStructArray<FItemAndCount>& ItemsAndCounts = static_cast<const TStructArray<FItemAndCount>&>(List);
    for (int32_t Index = 0; Index < ItemsAndCounts.Num(); ++Index)
    {
        StartupItems.Add({ ItemsAndCounts[Index].Item, FMath::Max(static_cast<int32_t>(ItemsAndCounts[Index].Count), 1) });
    }
    return StartupItems;
}

static TArray<FBotStartupItem> StartupItemsOf(UObject* StartupInventory)
{
    UFortAthenaAIBotInventoryItems* const Items = Cast<UFortAthenaAIBotInventoryItems>(StartupInventory);
    if (!Items)
    {
        return TArray<FBotStartupItem>();
    }
    static UProperty* const ItemsProperty = UFortAthenaAIBotInventoryItems::StaticClass()->FindPropertyByName(FName(L"Items", FNAME_Find));
    return StartupItemsOf(Items->Items, ItemsProperty);
}

// What each bot holds by right: GiveBotItems' items and a playlist's grant (SwapGrantedItems), which ResetInventory leaves
// it. Not StartupInventory's list: from 13.00 the spawner's list comes instead (BP_AISpawnerComp_Inventory_Phoebe: the
// pickaxe only), while the controller's Blueprint still names three guns. No member of the build holds it.
static TMap<TWeakObjectPtr<AFortAthenaAIBotController>, TArray<UFortItemDefinition*>> GivenItemsOfBots;

// The grant both stripped bodies lost (SetStartupInventory's and IFortInventoryOwnerInterface::InitializeInventory's): ItemList
// into the bot's Inventory, its loadout pickaxe in hand.
static FBotItemGrant GiveBotItems(AFortAthenaAIBotController* Bot, const TArray<FBotStartupItem>& ItemList)
{
    AFortInventory* BotInventory = Bot->Inventory;
    UAthenaPickaxeItemDefinition* Pickaxe = Bot->CosmeticLoadoutBC.Pickaxe;
    UFortWeaponItemDefinition* PickaxeWeapon = Pickaxe ? Pickaxe->WeaponDefinition : nullptr;

    // The body's list: the loadout pickaxe's weapon; then the startup inventory, whose harvesting tool (the default
    // pickaxe) a loadout pickaxe replaces.
    TArray<FBotStartupItem> ItemsToGive;
    if (PickaxeWeapon)
    {
        ItemsToGive.Add({ PickaxeWeapon, 1 });
    }
    static UClass* const MeleeClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortWeaponMeleeItemDefinition");
    for (int32_t Index = 0; Index < ItemList.Num(); ++Index)
    {
        UFortWorldItemDefinition* Item = Cast<UFortWorldItemDefinition>(ItemList[Index].Item);
        if (!Item || (PickaxeWeapon && MeleeClass && reinterpret_cast<UObject*>(Item)->IsA(MeleeClass)))
        {
            continue;
        }
        if (!PickaxeWeapon && MeleeClass && reinterpret_cast<UObject*>(Item)->IsA(MeleeClass))
        {
            PickaxeWeapon = Cast<UFortWeaponItemDefinition>(static_cast<UFortItemDefinition*>(Item));
        }
        ItemsToGive.Add({ Item, ItemList[Index].Count });
    }
    // The building pieces (#1135): the build task's UseBuildingTool (12.30 CL-12624643 0x15FBEB0, after
    // TryBuildConstruction) equips the first BuildingPiece item the bot holds (FindItemInstancesWithType) for the
    // building skill set's ForceEquipBuildToolDuration, then ReleaseBuildTool gives the weapon back; with none it does
    // nothing, so the bot built with its gun in hand. No bot data lists them (BP_PhoebePlayerController's
    // StartupInventory is the pickaxe and three guns) and this body is stripped. Best guess at Epic's source: the game
    // mode's StartingItems, a player's building pieces, given here with the rest.
    UWorld* const InventoryWorld = Bot->GetWorld();
    const AFortGameModeZone* const GameMode = InventoryWorld ? Cast<AFortGameModeZone>(reinterpret_cast<UObject*>(InventoryWorld->GetAuthGameMode())) : nullptr;
    if (GameMode && AFortGameModeZone::StartingItemsOffset() >= 0)
    {
        const TStructArray<FItemAndCount>& StartingItems = GameMode->StartingItems;
        for (int32_t Index = 0; Index < StartingItems.Num(); ++Index)
        {
            UFortWorldItemDefinition* const Item = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(StartingItems[Index].Item));
            if (IsBuildingPiece(Item) && !ItemsToGive.ContainsByPredicate([Item](const FBotStartupItem& Given) { return Given.Item == Item; }))
            {
                ItemsToGive.Add({ Item, 1 });
            }
        }
    }

    if (BotInventory)
    {
        for (auto It = GivenItemsOfBots.CreateIterator(); It; ++It)
        {
            if (!It.Key().IsValid())
            {
                It.RemoveCurrent();
            }
        }
        TArray<UFortItemDefinition*>& GivenItems = GivenItemsOfBots.FindOrAdd(TWeakObjectPtr<AFortAthenaAIBotController>(Bot));
        for (const FBotStartupItem& Given : ItemsToGive)
        {
            GivenItems.AddUnique(Given.Item);
        }
    }

    FGuid PickaxeGuid;
    UFortWeaponItemDefinition* FirstRangedWeapon = nullptr;
    FGuid FirstRangedWeaponGuid;
    for (int32_t Index = 0; BotInventory && Index < ItemsToGive.Num(); ++Index)
    {
        UFortWorldItemDefinition* ItemDefinition = static_cast<UFortWorldItemDefinition*>(ItemsToGive[Index].Item);
        UFortWorldItem* WorldItem = Cast<UFortWorldItem>(ItemDefinition->CreateTemporaryItemInstanceBP(ItemsToGive[Index].Count, -1)); // -1: the definition's own minimum level (11.00 has no reflected MinLevel)
        if (!WorldItem)
        {
            continue;
        }
        FFortItemEntry& Entry = WorldItem->ItemEntry;
        Entry.LoadFullClip();
        BotInventory->AddWorldItem(WorldItem);
        if (static_cast<UFortWorldItemDefinition*>(PickaxeWeapon) == ItemDefinition)
        {
            PickaxeGuid = Entry.ItemGuid;
        }
        else if (!FirstRangedWeapon && static_cast<uint8_t>(ItemDefinition->ItemType) == static_cast<uint8_t>(EFortItemType::GetWeaponRanged()))
        {
            FirstRangedWeapon = Cast<UFortWeaponItemDefinition>(static_cast<UFortItemDefinition*>(ItemDefinition));
            FirstRangedWeaponGuid = Entry.ItemGuid;
        }
    }

    // A player's pawn starts with the pickaxe in hand; the bot's too, so it isn't empty-handed until its tree first
    // picks a weapon.
    AFortPawn* BotPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Bot->Pawn)));
    AFortWeapon* const Equipped = BotPawn && PickaxeWeapon ? BotPawn->EquipWeaponDefinition(PickaxeWeapon, PickaxeGuid.IsValid() ? PickaxeGuid : FGuid::NewGuid()) : nullptr;
    // A bot with no pickaxe takes its first gun (#1186: 12.50's tutorial enemy, BD_CrucibleAmbushTutorial, has a rifle and
    // its ammo). Epic's inventory initialisation ends by equipping the bot's best weapon (21.40 InitializeInventory
    // 0x1533C7550: EquipWeapon(GetBestWeaponForTargetInfo(TargetInfo, false, false))); the grant before it is stripped from
    // every client build, so this is the best guess. A tree without a weapon service never equips one:
    // UFortAthenaBTTask_BotAmbushPlayer::TickTask (12.50 0x18574F0) fails while the pawn has no CurrentWeapon.
    UFortWeaponItemDefinition* InHand = Equipped ? PickaxeWeapon : nullptr;
    if (BotPawn && !PickaxeWeapon && FirstRangedWeapon && BotPawn->EquipWeaponDefinition(FirstRangedWeapon, FirstRangedWeaponGuid))
    {
        InHand = FirstRangedWeapon;
    }
    // The body cleared SlotItems; what it gave goes back in them (the pickaxe in the first).
    Bot->UpdateSlotItems();
    return { BotInventory ? ItemsToGive.Num() : 0, PickaxeWeapon, InHand };
}

// Set while the build's SetStartupInventory body runs. 13.00's body (0x1A8CDE0) keeps the items and tail-jumps to the
// bot's own IFortInventoryOwnerInterface::InitializeInventory (+0x338, slot +0x20) with their list, which Core also
// restores: without this the bot manager's bots (henchmen) were given their items twice and dropped two of each gun.
static bool bInSetStartupInventory = false;
#endif

#if WITH_SERVER_CODE
// The playlist's ModifierList on a bot's pawn. The build's own call for a bot, AFortAthenaAIBotController::InitGameplayAttributes
// (15.21 0x1DCD5C0, 16.00 0x405910C), hands the game state the player state, whose _getUObject is the player state itself
// (16.00 0x25A11B0): a delivery with bApplyToPlayerPawns asks for an AFortPlayerPawn (0x3FCDCE0), so it gives a bot nothing.
// What gives a player pawn its modifiers is the pawn's own call, compiled out of every client build
// (AFortPlayerController::Possess has it for the players); it sat in the pawn's code, which a bot's pawn runs too.
static void ApplyPersistentGameplayEffects(AFortAthenaAIBotController* Bot, AFortPlayerPawn* Pawn)
{
    UWorld* const World = Pawn && Pawn->AbilitySystemComponent ? Bot->GetWorld() : nullptr;
    AFortGameStateZone* const GameState = World ? Cast<AFortGameStateZone>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    static UClass* const AbilitySystemInterfaceClass = FindObject<UClass>(nullptr, L"/Script/GameplayAbilities.AbilitySystemInterface");
    if (!GameState || !AbilitySystemInterfaceClass || !Finder::ResolvePersistentGameplayEffectsLive())
    {
        return;
    }
    // A pawn at full health keeps full health (One Shot's MaxHealth of 50, Endgame's 300), a hurt one what it has.
    const bool bFullHealth = Pawn->GetHealth() >= Pawn->GetMaxHealth();
    const float OldMaxHealth = Pawn->GetMaxHealth();
    void* const PawnInterface = Natives::UObject_GetInterfaceAddress(reinterpret_cast<UObject*>(Pawn), AbilitySystemInterfaceClass);
    if (!PawnInterface || !GameState->OnAbilitySystemInterfaceReadyForPersistentGameplayEffects(static_cast<IAbilitySystemInterface*>(PawnInterface)))
    {
        return;
    }
    const float MaxHealth = Pawn->GetMaxHealth();
    if (MaxHealth > 0.0f && MaxHealth != OldMaxHealth && (bFullHealth || Pawn->GetHealth() > MaxHealth))
    {
        Pawn->SetHealth(MaxHealth);
    }
    static int32_t Logged = 0;
    if (Logged < 3)
    {
        ++Logged;
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s's pawn has the game state's gameplay modifiers (health %.0f of %.0f)"), *Bot->GetName(), Pawn->GetHealth(), MaxHealth);
    }
}

#endif

void AFortAthenaAIBotController::SetStartupInventory(UFortAthenaAIBotInventoryItems* InStartupInventory)
{
#if WITH_SERVER_CODE
    // The build's body ensures Inventory before it clears it; the bot's first configure is where it is first needed.
    if (!Inventory)
    {
        CreateInventory();
    }
    bInSetStartupInventory = true;
    SetStartupInventoryOG(this, InStartupInventory);
    bInSetStartupInventory = false;
    AFortInventory* BotInventory = Inventory;
    const FBotItemGrant Grant = GiveBotItems(this, StartupItemsOf(StartupInventory));
    UFortWeaponItemDefinition* const PickaxeWeapon = Grant.Pickaxe;
    UFortWeaponItemDefinition* const InHand = Grant.InHand;
    AFortPawn* BotPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Pawn)));

    // A player's gets GAS_AthenaPlayer as its pawn is possessed (AFortPlayerController::Possess, Core's
    // InitializePlayerGameplayAbilities, where 8.00+ compiled the Battle Royale grant out); nothing gives a bot's player
    // state any, so the tree's interact search (the pawn's Gameplay.Action.Player.InteractSearch ability, CL-9562734
    // 0x1AE14D0 from UFortAthenaBTTask_Interact), sprint and jump found no ability. Best guess at Epic's site: the bot's
    // configure, where its pawn is set up.
    static UClass* const AbilitySystemInterfaceClass = FindObject<UClass>(nullptr, L"/Script/GameplayAbilities.AbilitySystemInterface");
    UObject* const StateObject = reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState));
    if (BotPawn && StateObject && AbilitySystemInterfaceClass && Natives::UObject_GetInterfaceAddress && Natives::UFortGlobals_ApplyHeroEffectsAndAbilitiesCampaignOnly)
    {
        UFortGlobals::InitializePlayerGameplayAbilities(static_cast<IAbilitySystemInterface*>(Natives::UObject_GetInterfaceAddress(StateObject, AbilitySystemInterfaceClass)), Cast<AActor>(StateObject));
    }

    // The look: the configure step's loadout step (11.00 CL-9562734 0x108F030) made the hero from CosmeticLoadoutBC's
    // character (GetOrInitializeHero 0x10991A0) and gave the pawn the loadout, but nothing puts the hero's parts on the
    // player state: AFortPlayerState::ApplyCharacterCustomization (0x1B86590) has a branch for an
    // AFortAthenaAIBotController's player state (GetOrInitializeHero, then the parts), yet its callers there
    // (ApplyCustomizationToCharacter 0x1B86E20/0x1B86FD0) only pass a player controller's, and AFortPlayerStateAthena's
    // override of that virtual (slot 0xDF) is an empty function. 21.40 does it as the bot's pawn spawns:
    // UFortAthenaAISpawnerDataComponent_AIBotCosmeticBase::OnSpawned (0x153640AA0) runs
    // AFortAthenaAIBotController::ApplyCharacterCustomization with the spawner's loadout, then the player state's
    // AFortPlayerState::ApplyCharacterCustomization (call 0x153640E02). 11.00 has no spawner data components; the
    // configure step is its moment right after the spawn, so Core runs it at the configure's end.
    AFortPlayerState* BotState = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    AFortPlayerPawn* BotPlayerPawn = BotPawn ? Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(BotPawn)) : nullptr;
    if (BotState && BotPlayerPawn && AFortPlayerState::CanApplyCharacterCustomization())
    {
        BotState->ApplyCharacterCustomization(BotPlayerPawn);
    }

    // The playlist's health and shield mutator (11.31 CL-10800459 Battle Lab: PlaygroundMutator_HeathAndShield, ForceOverride
    // MaxHealth/StartingHealth/MaxShield 100), which the last step of AFortGameModeAthena::RestartPlayer (0x1542B40) gives
    // a restarted player's pawn (the game state's 0x15717F0). A bot from the server bot manager's SpawnBot (a Bot
    // Grenade's) is never restarted, and its configure's own attribute step (0x12A6FD0: the pawn's ResetGameplayAttributes,
    // which skips a bIsABot player state, then the hero's homebase effects) left the pawn at health 0, so it stood dead
    // (#982). Best guess at Epic's site: the bot's configure, once its pawn is set up, as a player's restart ends.
    // Only with such a mutator active, as Core's backport bots do it.
    UWorld* const BotWorld = BotPawn ? GetWorld() : nullptr;
    AFortGameStateAthena* const BotGameState = BotWorld ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(BotWorld->GetGameState())) : nullptr;
    if (BotGameState && BotGameState->HasActiveHealthAndShieldMutator())
    {
        const float HealthBefore = BotPawn->GetHealth();
        const bool bApplied = BotGameState->EvaluateHealthAndShieldMutators(this);
        static int32_t LoggedHealthAndShield = 0;
        if (LoggedHealthAndShield < 3)
        {
            ++LoggedHealthAndShield;
            UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s's pawn %s the playlist's health and shield mutator's values (health %.0f -> %.0f of %.0f, shield %.0f of %.0f)"), *GetName(),
                bApplied ? L"has" : L"didn't get", HealthBefore, BotPawn->GetHealth(), BotPawn->GetMaxHealth(), BotPawn->GetShield(), BotPawn->GetMaxShield());
        }
    }

    static int32_t Logged = 0;
    if (Logged < 3)
    {
        ++Logged;
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s starts with %d item(s)%s, pickaxe %s, %s in hand"), *GetName(), BotInventory ? Grant.Given : 0, BotInventory ? L"" : L" (it has no inventory)",
            PickaxeWeapon ? *reinterpret_cast<UObject*>(PickaxeWeapon)->GetName() : L"none", InHand ? *reinterpret_cast<UObject*>(InHand)->GetName() : L"nothing");
    }

    UObject* const Manager = Member_CachedBotManager.IsAvailable() ? static_cast<UObject*>(CachedBotManager) : nullptr;
    if (Manager && UFortServerBotManagerAthena::StaticClass() && Manager->IsA(UFortServerBotManagerAthena::StaticClass()))
    {
        reinterpret_cast<UFortServerBotManagerAthena*>(Manager)->OnBotConfigured(this);
    }

    // Arsenal: a respawn's configure cleared the bot's Gun Game weapons with the rest.
    if (AFortAthenaMutator_GG* const GunGame = BotWorld ? AFortAthenaMutator_GG::GetCurrent(BotWorld) : nullptr)
    {
        GunGame->OnBotInventoryReset(Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState))));
    }

    FBotWarmupStats& Stats = BotWarmupStats();
    bool bAlreadyConfigured = false;
    Stats.Configured.Add(GetFName(), &bAlreadyConfigured);
    if (bAlreadyConfigured)
    {
        const bool bWarmup = IsWarmup(this);
        ++Stats.Respawns;
        Stats.WarmupRespawns += bWarmup ? 1 : 0;
        if (Stats.Respawns <= 3)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s respawned%s as %s, configured again (%d item(s), %s in hand, %d emote(s))"), *GetName(), bWarmup ? L" in the warmup" : L"",
                BotPawn ? *BotPawn->GetName() : L"no pawn", BotInventory ? Grant.Given : 0,
                InHand ? *reinterpret_cast<UObject*>(InHand)->GetName() : L"nothing",
                FFortAthenaLoadout::HasDances() ? CosmeticLoadoutBC.Dances.Num() : -1);
        }
    }
#endif
}

bool AFortAthenaAIBotController::CreateInventory()
{
#if WITH_SERVER_CODE
    UWorld* World = GetWorld();
    if (Inventory)
    {
        return true;
    }
    if (!World || Role != ROLE_Authority || !AFortInventory::StaticClass())
    {
        return false;
    }
    FActorSpawnParameters SpawnInfo;
    SpawnInfo.Owner = this;
    SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AFortInventory* NewInventory = World->SpawnActor<AFortInventory>(AFortInventory::StaticClass(), SpawnInfo);
    if (!NewInventory)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s couldn't spawn its inventory"), *GetName());
        return false;
    }
    NewInventory->InventoryType = 0;
    Inventory = NewInventory;
    return true;
#else
    return false;
#endif
}

#if WITH_SERVER_CODE
// A Marauder in its squad's map. Its tree sends all but the squad's leader after the leader (13.00
// UFortAthenaNpcEvaluator_FollowSquadLeader 0x1CAF3C0: GetSquadLeader 0x1A897D0, the first living bot of the game state's
// squad map), and the Marauders' mutator walks the same map (GetSquadMembers 0x1A89A10) when the whole squad is knocked
// down (0xACD5E0, then 0xACD040). The map's writer is cut from the build; without it each Marauder was its own leader, all
// walked the same patrol path and blocked each other round one of its points. Next tick: the spawner's affiliation
// component (0x1C95AB0) sets the squad and whether the bot is a participant. The map goes by id, and an NPC's spawn has no
// name step to give it one. Henchmen stay out, as before.
static void AddGibsonBotToSquad(AFortAthenaAIBotController* Bot, UObject* InBotManager)
{
    UWorld* const World = AFortAthenaMutator_Gibson::StaticClass() && AFortPlayerStateAthena::HasSquadId() && InBotManager && UFortServerBotManagerAthena::StaticClass()
        && InBotManager->IsA(UFortServerBotManagerAthena::StaticClass()) ? Bot->GetWorld() : nullptr;
    if (!World)
    {
        return;
    }
    const TWeakObjectPtr<AFortAthenaAIBotController> WeakBot(Bot);
    const TWeakObjectPtr<UObject> WeakBotManager(InBotManager);
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakBot, WeakBotManager]
    {
        AFortAthenaAIBotController* const Marauder = WeakBot.Get();
        UFortServerBotManagerAthena* const BotManager = reinterpret_cast<UFortServerBotManagerAthena*>(WeakBotManager.Get());
        AFortPlayerStateAthena* const State = Marauder ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Marauder->PlayerState))) : nullptr;
        AFortGameStateAthena* const GameState = State ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(Marauder->GetWorld()->GetGameState())) : nullptr;
        if (BotManager && GameState && !Marauder->IsAnAthenaGameParticipant() && AFortAthenaMutator_Gibson::IsGibsonSquadId(State->SquadId))
        {
            BotManager->AssignBotUniqueId(Marauder, FString(), FString());
            GameState->AddPlayerStateToGameMemberInfo(State);
        }
    }));
}
#endif

void AFortAthenaAIBotController::InitializeInventory(const FScriptArray& ItemList)
{
#if WITH_SERVER_CODE
    if (!Inventory)
    {
        static int32_t LoggedNoInventory = 0;
        if (LoggedNoInventory++ < 3)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s gets no items from its spawner (%d listed): it has no inventory"), *GetName(), ItemList.Num());
        }
        return;
    }
    static UClass* const InventoryComponentClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAISpawnerDataComponent_InventoryBase");
    static UFunction* const GetInventoryItems = InventoryComponentClass ? InventoryComponentClass->FindFunctionByName(FName(L"GetInventoryItems", FNAME_Find)) : nullptr;
    static UProperty* const ListProperty = GetInventoryItems ? GetInventoryItems->FindPropertyByName(FName(L"OutList", FNAME_Find)) : nullptr;
    const FBotItemGrant Grant = GiveBotItems(this, StartupItemsOf(ItemList, ListProperty));
    AFortAthenaMutator_ArsenicCore::OnBotInventoryInitialized(this);

    // The look: 21.40 puts the loadout's parts on the player state as the spawner's cosmetic component's OnSpawned ends
    // (UFortAthenaAISpawnerDataComponent_AIBotCosmeticBase::OnSpawned 0x153640AA0, AFortPlayerState::
    // ApplyCharacterCustomization at 0x153640E02); 13.00's (UFortAthenaAISpawnerDataComponent_CosmeticBase::OnSpawned
    // 0x1C96BA0) only hands the controller the loadout (0x1A79510: CosmeticLoadoutBC, hero, pawn loadout), so the bot
    // kept the default body. The inventory component runs right after the cosmetic one (the spawner data's
    // PrioritizedComponentsList, 0x1C7F320: CosmeticComponent +0x78 before InventoryComponent +0x90), the nearest step the
    // build still calls, so the dressing goes here, as SetStartupInventory's does for the bot manager's bots.
    AFortPlayerState* const BotState = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    AFortPlayerPawn* const BotPawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Pawn)));
    const bool bDressed = BotState && BotPawn && CosmeticLoadoutBC.Character && AFortPlayerState::CanApplyCharacterCustomization();
    if (bDressed)
    {
        BotState->ApplyCharacterCustomization(BotPawn);
    }
    // 13.00+: the spawner's bots (Phoebe) are configured here, not through SetStartupInventory, so they became navigation
    // invokers nowhere and the navmesh Core generates around the bots never covered them (only the henchmen): no path from
    // where they stood. Epic's server had the island's navmesh prebuilt; registered as SetStartupInventoryCall does.
    UAthenaNavSystem::RegisterPlayerBotNavigationInvoker(reinterpret_cast<AActor*>(static_cast<APawn*>(Pawn)));
    // Their death too, as SetStartupInventoryCall binds it. The game mode binds the pawns it finds at a phase change and after
    // a death (BindMatchPawns): with no player bots in the match hardly anyone dies, so the guards and Marauders that came
    // after the last phase change died unbound (no DeathInfo, no ClientReportKill, a Marauder left in its squad's map).
    BindPossessedPawnDied(this, Cast<AFortPawn>(reinterpret_cast<UObject*>(GetPawn())));
    ApplyPersistentGameplayEffects(this, Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(GetPawn())));
    AddGibsonBotToSquad(this, Member_CachedBotManager.IsAvailable() ? static_cast<UObject*>(CachedBotManager) : nullptr);
    // 15.00+: the island's characters.
    UFortNPCConversationParticipantComponent::OnBotConfigured(this);
    // 15.30's Mando's Bounty: its hunters come from UAthenaAISpawner and this is their only configure step (NotifyPawnLoaded's
    // other callers are the bot manager's SetStartupInventory, the bus and a respawn).
    if (AVendettaHunterAIBotController::StaticClass() && Cast<AVendettaHunterAIBotController>(reinterpret_cast<UObject*>(this)))
    {
        NotifyPawnLoaded();
    }

    static int32_t Logged = 0;
    if (Logged < 3)
    {
        ++Logged;
        UObject* const Character = reinterpret_cast<UObject*>(static_cast<UAthenaCharacterItemDefinition*>(CosmeticLoadoutBC.Character));
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s starts with %d item(s) from its spawner, pickaxe %s, %s in hand; %s"), *GetName(), Grant.Given,
            Grant.Pickaxe ? *reinterpret_cast<UObject*>(Grant.Pickaxe)->GetName() : L"none", Grant.InHand ? *reinterpret_cast<UObject*>(Grant.InHand)->GetName() : L"nothing",
            bDressed ? *FString::Printf(TEXT("dressed as %s"), *Character->GetName()) : Character ? L"not dressed (no player state or pawn)" : L"not dressed (its loadout has no character)");
    }
#endif
}

bool AFortAthenaAIBotController::CreateInventoryHK(void* InventoryOwner)
{
    return reinterpret_cast<AFortAthenaAIBotController*>(static_cast<uint8_t*>(InventoryOwner) - InventoryOwnerInterfaceOffset)->CreateInventory();
}

void AFortAthenaAIBotController::InitializeInventoryHK(void* InventoryOwner, const FScriptArray& ItemList)
{
    // The build's body first: it keeps ItemList in StartupInventory, ensures Inventory (CreateInventory, slot 3) and clears
    // SlotItems.
    InitializeInventoryOG(InventoryOwner, ItemList);
#if WITH_SERVER_CODE
    // Inside SetStartupInventory the grant and the dressing are SetStartupInventory's, after the body returns.
    if (bInSetStartupInventory)
    {
        return;
    }
#endif
    reinterpret_cast<AFortAthenaAIBotController*>(static_cast<uint8_t*>(InventoryOwner) - InventoryOwnerInterfaceOffset)->InitializeInventory(ItemList);
}

#if WITH_SERVER_CODE
// AAIController::BrainComponent.
static UObject* BrainOf(AActor* Controller)
{
    static UProperty* const BrainProperty = AAIController::StaticClass() ? AAIController::StaticClass()->FindPropertyByName(FName(L"BrainComponent", FNAME_Find)) : nullptr;
    return BrainProperty && Controller ? *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(Controller) + BrainProperty->GetOffset_ForInternal()) : nullptr;
}

void AFortAthenaAIBotController::PlayEmote(const FPrimaryAssetId& EmotePrimaryAssetId)
{
    UFunction* const Function = FindStaticFunction_PlayEmote();
    Reflection::FParams Params(Function, true);
    if (Function && Params.Set(L"EmotePrimaryAssetId", EmotePrimaryAssetId))
    {
        Params.Call(this);
    }
}

void AFortAthenaAIBotController::QueueStim(AActor* SourceActor, const FVector& SourceLocation, const FVector& SourceDirection, EStimType NewStimType, float StimStrength, FName StimTag)
{
    UFunction* const Function = FindStaticFunction_QueueStim();
    Reflection::FParams Params(Function, true);
    if (Function && Params.Set(L"SourceActor", SourceActor) && Params.Set(L"SourceLocation", SourceLocation) && Params.Set(L"SourceDirection", SourceDirection)
        && Params.Set(L"NewStimType", static_cast<uint8_t>(NewStimType)) && Params.Set(L"StimStrength", StimStrength) && Params.Set(L"StimTag", StimTag))
    {
        Params.Call(this);
    }
}

// UBrainComponent::IsRunning.
static bool IsBrainRunning(AActor* Controller)
{
    UObject* const Brain = BrainOf(Controller);
    UFunction* const IsRunning = Brain ? Brain->FindFunction(FName(L"IsRunning")) : nullptr;
    Reflection::FParams Params(IsRunning, true);
    return IsRunning && Params.Call(Brain) && Params.Take<bool>(L"ReturnValue");
}

// The controller's blackboard (UAIBlueprintHelperLibrary::GetBlackboard).
static UObject* BlackboardOf(AActor* Controller)
{
    static UClass* const AIHelperClass = FindObject<UClass>(nullptr, L"/Script/AIModule.AIBlueprintHelperLibrary");
    UObject* const AIHelper = AIHelperClass ? AIHelperClass->GetDefaultObject(false) : nullptr;
    UFunction* const GetBlackboard = AIHelper ? AIHelper->FindFunction(FName(L"GetBlackboard")) : nullptr;
    Reflection::FParams BlackboardParams(GetBlackboard, true);
    return GetBlackboard && BlackboardParams.Set(L"Target", Controller) && BlackboardParams.Call(AIHelper) ? BlackboardParams.Take<UObject*>(L"ReturnValue") : nullptr;
}

// UBlackboardComponent::GetValueAsVector of the controller's blackboard.
static FVector BlackboardVector(AActor* Controller, const FName& KeyName)
{
    UObject* const Blackboard = BlackboardOf(Controller);
    UFunction* const GetValueAsVector = Blackboard ? Blackboard->FindFunction(FName(L"GetValueAsVector")) : nullptr;
    Reflection::FParams Params(GetValueAsVector, true);
    return GetValueAsVector && Params.Set(L"KeyName", KeyName) && Params.Call(Blackboard) ? Params.Take<FVector>(L"ReturnValue") : FVector(0.0f, 0.0f, 0.0f);
}

static bool SetBlackboardVector(AActor* Controller, const FName& KeyName, const FVector& Value)
{
    UObject* const Blackboard = BlackboardOf(Controller);
    UFunction* const SetValueAsVector = Blackboard ? Blackboard->FindFunction(FName(L"SetValueAsVector")) : nullptr;
    Reflection::FParams Params(SetValueAsVector, true);
    return SetValueAsVector && Params.Set(L"KeyName", KeyName) && Params.Set(L"VectorValue", Value) && Params.Call(Blackboard);
}

// UBlackboardComponent::GetValueAsBool (1, 0; -1 without the blackboard or the function).
static int32_t BlackboardBool(UObject* Blackboard, const FName& KeyName)
{
    UFunction* const GetValueAsBool = Blackboard ? Blackboard->FindFunction(FName(L"GetValueAsBool")) : nullptr;
    Reflection::FParams Params(GetValueAsBool, true);
    return GetValueAsBool && Params.Set(L"KeyName", KeyName) && Params.Call(Blackboard) ? (Params.Take<bool>(L"ReturnValue") ? 1 : 0) : -1;
}

// UBlackboardComponent::GetValueAsEnum (-1 without the blackboard or the function).
static int32_t BlackboardEnum(UObject* Blackboard, const FName& KeyName)
{
    UFunction* const GetValueAsEnum = Blackboard ? Blackboard->FindFunction(FName(L"GetValueAsEnum")) : nullptr;
    Reflection::FParams Params(GetValueAsEnum, true);
    return GetValueAsEnum && Params.Set(L"KeyName", KeyName) && Params.Call(Blackboard) ? static_cast<int32_t>(Params.Take<uint8_t>(L"ReturnValue")) : -1;
}

static bool SetBlackboardBool(UObject* Blackboard, const FName& KeyName, bool bValue)
{
    UFunction* const SetValueAsBool = Blackboard ? Blackboard->FindFunction(FName(L"SetValueAsBool")) : nullptr;
    Reflection::FParams Params(SetValueAsBool, true);
    return SetValueAsBool && Params.Set(L"KeyName", KeyName) && Params.Set(L"BoolValue", bValue) && Params.Call(Blackboard);
}

// UBlackboardComponent::GetValueAsObject (null without the blackboard, the function or the key).
static UObject* BlackboardObject(UObject* Blackboard, const FName& KeyName)
{
    UFunction* const GetValueAsObject = Blackboard ? Blackboard->FindFunction(FName(L"GetValueAsObject")) : nullptr;
    Reflection::FParams Params(GetValueAsObject, true);
    return GetValueAsObject && Params.Set(L"KeyName", KeyName) && Params.Call(Blackboard) ? Params.Take<UObject*>(L"ReturnValue") : nullptr;
}

static bool SetBlackboardObject(UObject* Blackboard, const FName& KeyName, UObject* Value)
{
    UFunction* const SetValueAsObject = Blackboard ? Blackboard->FindFunction(FName(L"SetValueAsObject")) : nullptr;
    Reflection::FParams Params(SetValueAsObject, true);
    return SetValueAsObject && Params.Set(L"KeyName", KeyName) && Params.Set(L"ObjectValue", Value) && Params.Call(Blackboard);
}

static bool SetBlackboardFloat(UObject* Blackboard, const FName& KeyName, float Value)
{
    UFunction* const SetValueAsFloat = Blackboard ? Blackboard->FindFunction(FName(L"SetValueAsFloat")) : nullptr;
    Reflection::FParams Params(SetValueAsFloat, true);
    return SetValueAsFloat && Params.Set(L"KeyName", KeyName) && Params.Set(L"FloatValue", Value) && Params.Call(Blackboard);
}

// A vector key that was never set reads FAISystem::InvalidLocation (FLT_MAX in each component).
static bool IsUnsetLocation(const FVector& Location)
{
    return FMath::Abs(Location.X) > 1.0e30f || FMath::Abs(Location.Y) > 1.0e30f || FMath::Abs(Location.Z) > 1.0e30f
        || (Location.X == 0.0f && Location.Y == 0.0f && Location.Z == 0.0f);
}

static const FName& JumpOffBusDestinationKey()
{
    static const FName Key(L"AIEvaluator_JumpOffBus_Destination");
    return Key;
}

static float HorizontalDistance(const FVector& A, const FVector& B)
{
    return FVector(A.X - B.X, A.Y - B.Y, 0.0f).Size();
}

namespace
{
    class EFortCustomMovement
    {
        DefineUnrealEnum(EFortCustomMovement, FortniteGame)
        DefineUEnumValue(Parachuting)
        DefineUEnumValue(Skydiving)
    };
}

// MOVE_Custom with the skydive or the glide (11.00: Parachuting 3, Skydiving 4; SurfaceSwimming 10 is custom too).
static bool IsSkydivingOrGliding(int32_t Mode, int32_t CustomMode)
{
    static const uint8_t Parachuting = EFortCustomMovement::GetParachuting();
    static const uint8_t Skydiving = EFortCustomMovement::GetSkydiving();
    return Mode == 6 && CustomMode != Reflection::InvalidEnumValue && (CustomMode == Parachuting || CustomMode == Skydiving);
}

// UNavigationSystemV1::FindPathToLocationSynchronously for the controller's agent (diagnostic): "complete 1234 cm (9
// points)", "partial ...", "no path" or "not asked".
static FString DescribePath(AActor* Controller, const FVector& Start, const FVector& End, UClass* FilterClass)
{
    UClass* const NavSystemClass = UNavigationSystem::StaticClass();
    UObject* const NavSystemDefault = NavSystemClass ? NavSystemClass->GetDefaultObject(false) : nullptr;
    UFunction* const FindPath = NavSystemDefault ? NavSystemDefault->FindFunction(FName(L"FindPathToLocationSynchronously")) : nullptr;
    Reflection::FParams Params(FindPath, true);
    if (!FindPath || !Params.Set(Params.Has(L"WorldContextObject") ? L"WorldContextObject" : L"WorldContext", reinterpret_cast<UObject*>(Controller)) || !Params.Set(L"PathStart", Start)
        || !Params.Set(L"PathEnd", End) || !Params.Set(L"PathfindingContext", Controller) || !Params.Set(L"FilterClass", FilterClass) || !Params.Call(NavSystemDefault))
    {
        return L"not asked";
    }
    UObject* const Path = Params.Take<UObject*>(L"ReturnValue");
    // UNavigationPath's IsValid, IsPartial and GetPathLength.
    const auto Ask = [Path]<typename T>(const wchar_t* Name, T Default) -> T
    {
        UFunction* const Function = Path ? Path->FindFunction(FName(Name)) : nullptr;
        Reflection::FParams Result(Function, true);
        return Function && Result.Call(Path) ? Result.Take<T>(L"ReturnValue") : Default;
    };
    if (!Path || !Ask(L"IsValid", false))
    {
        return Path ? L"no path" : L"no path object";
    }
    static UProperty* const PointsProperty = Path->GetClass()->FindPropertyByName(FName(L"PathPoints", FNAME_Find));
    const int32_t Points = PointsProperty ? PointsProperty->ContainerPtrToValuePtr<TArray<FVector>>(Path)->Num() : -1;
    return FString::Printf(L"%s %.0f cm (%d points)", Ask(L"IsPartial", false) ? L"partial" : L"complete", Ask(L"GetPathLength", -1.0f), Points);
}
#endif

void AFortAthenaAIBotController::InitializeSkills(const float* InSkill, const TArray<UClass*>* InSkillSets)
{
#if WITH_SERVER_CODE
    if (Member_Skill.IsAvailable() && Finder::ResolveBotInitializeSkillsLive(Member_Skill.GetOffsetChecked()))
    {
        Natives::AFortAthenaAIBotController_InitializeSkills(this, InSkill, InSkillSets);
    }
#endif
}

void AFortAthenaAIBotController::OverrideSkill(float NewSkill)
{
#if WITH_SERVER_CODE
    if (!Member_Skill.IsAvailable() || !Finder::ResolveBotOverrideSkillLive(Member_Skill.GetOffsetChecked()))
    {
        return;
    }
    const float FormerSkill = Skill;
    Natives::AFortAthenaAIBotController_OverrideSkill(this, NewSkill);
    static int32_t Logged = 0;
    if (Logged < 10)
    {
        ++Logged;
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s plays at skill %.0f, its MMR bracket's (its spawner data's was %.0f)"), *reinterpret_cast<UObject*>(this)->GetName(), Skill, FormerSkill);
    }
#endif
}

bool AFortAthenaAIBotController::RunBehaviorTree(UObject* BTAsset)
{
    if (!Natives::AFortAthenaAIBotController_StartBehaviorTree)
    {
        return false;
    }
    if (!BTAsset)
    {
        BTAsset = BehaviorTree;
    }
    return Natives::AFortAthenaAIBotController_StartBehaviorTree(reinterpret_cast<AActor*>(this), BTAsset);
}

void AFortAthenaAIBotController::EnterAircraft(AFortAthenaAircraft* InAircraft)
{
#if WITH_SERVER_CODE
    static const FName IsInBusKey(L"AIEvaluator_Global_IsInBus");
    static const FName HasEverJumpedKey(L"AIEvaluator_Global_HasEverJumpedFromBusKey");
    static const FName HasEverJumpedAndLandedKey(L"AIEvaluator_Global_HasEverJumpedFromBusAndLandedKey");
    AActor* const Self = reinterpret_cast<AActor*>(this);
    UClass* const AircraftClass = UFortControllerComponent_Aircraft::StaticClass();
    const TArray<UActorComponent*> AircraftComponents = AircraftClass ? Self->GetComponentsByClass(AircraftClass) : TArray<UActorComponent*>();
    UFortControllerComponent_Aircraft* const Component = AircraftComponents.Num() > 0 ? reinterpret_cast<UFortControllerComponent_Aircraft*>(AircraftComponents[0]) : nullptr;
    if (Component && !Component->IsInAircraft())
    {
        Component->EnterAircraft(InAircraft);
        // The warmup's loot stays behind, as a player's does (StartAircraftPhase's per-player call). Best guess at the place:
        // 21.40 has AFortAthenaAIBotController::ResetInventory (0x1533D6C00, its body stripped), but its EnterAircraft,
        // PlacePlayerBotsInAircraft, ExitAircraft (0x1533B72F0) and RestartBot (0x1533D8240) show no call to it, and 13.00's
        // StartAircraftPhase (0x1D61D30) resets only an AFortPlayerControllerAthena. Without it 20 to 32 of 13.00's 99 bots
        // left the bus with a gun.
        if (Component->IsInAircraft())
        {
            ResetInventory();
        }
    }

    // The bot's CachedBotManager (its BeginPlay caches it), else the game mode's.
    UWorld* const World = GetWorld();
    UObject* Manager = Member_CachedBotManager.IsAvailable() ? static_cast<UObject*>(CachedBotManager) : nullptr;
    if (!Manager)
    {
        AFortGameModeAthena* const GameMode = World ? Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
        Manager = GameMode ? GameMode->GetServerBotManager() : nullptr;
    }
    UFortServerBotManagerAthena* const BotManager = Manager && UFortServerBotManagerAthena::StaticClass() && Manager->IsA(UFortServerBotManagerAthena::StaticClass())
        ? reinterpret_cast<UFortServerBotManagerAthena*>(Manager) : nullptr;
    UFunction* const ThankBusDriver = FindStaticFunction_ThankBusDriver();
    if (BotManager && ThankBusDriver && World && Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) && BotManager->HasThankBusDriverRows()
        && FMath::FRand() < BotManager->GetMember_ThankBusDriverProbability().GetValueAtLevel(0.0f))
    {
        const float MinTime = BotManager->GetMember_ThankBusDriverMinTime().GetValueAtLevel(0.0f);
        const float MaxTime = BotManager->GetMember_ThankBusDriverMaxTime().GetValueAtLevel(0.0f);
        const float Delay = MinTime + FMath::FRand() * (MaxTime - MinTime);
        if (Delay > 0.0f)
        {
            const TWeakObjectPtr<AActor> WeakSelf(Self);
            FTimerHandle ThankBusDriverTimerHandle;
            World->GetTimerManager().SetTimer(ThankBusDriverTimerHandle, FTimerDelegate::CreateLambda([WeakSelf, ThankBusDriver]()
            {
                if (AActor* const Thankful = WeakSelf.Get())
                {
                    Reflection::FParams(ThankBusDriver, true).Call(reinterpret_cast<UObject*>(Thankful));
                }
            }), Delay, false);
        }
    }

    if (UObject* const Blackboard = BlackboardOf(Self))
    {
        SetBlackboardBool(Blackboard, IsInBusKey, true);
        SetBlackboardBool(Blackboard, HasEverJumpedKey, false);
        SetBlackboardBool(Blackboard, HasEverJumpedAndLandedKey, false);
        AFortPlayerStateZone* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
        if (State && AFortPlayerStateZone::HasEverSkydivedFromBusAndLanded())
        {
            State->bHasEverSkydivedFromBusAndLanded = false;
        }
    }
#endif
}

bool AFortAthenaAIBotController::ExitAircraft()
{
#if WITH_SERVER_CODE
    if (!Natives::AFortAthenaAIBotController_ExitAircraft)
    {
        return false;
    }
    AActor* const Self = reinterpret_cast<AActor*>(this);
    const FVector Spot = EnsureBusDropDestination();
    if (!Natives::AFortAthenaAIBotController_ExitAircraft(Self))
    {
        return false;
    }
    // UFortAthenaAIBotEvaluator_FreeFalling (CL-9562734 0x12470D0) steers the dive to this key's spot and only picks one
    // of its own when it reads unset; that pick follows the bot's drop marker, like the bus pick. So the spot the bot
    // left with stays on the key the free fall reads.
    const bool bSpotKept = !IsUnsetLocation(BlackboardVector(Self, JumpOffBusDestinationKey()));
    if (!bSpotKept && !IsUnsetLocation(Spot))
    {
        SetBlackboardVector(Self, JumpOffBusDestinationKey(), Spot);
    }
    AFortPlayerPawnAthena* const BotPawn = Member_PlayerBotPawn.IsAvailable() ? static_cast<AFortPlayerPawnAthena*>(PlayerBotPawn) : nullptr;
    // AFortGameStateAthena::PlaceBotsInAircraft turned its warmup pawn's damage off as it boarded.
    if (BotPawn)
    {
        reinterpret_cast<AActor*>(BotPawn)->bCanBeDamaged = true;
    }
    static UFunction* const BeginSkydivingFunction = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerPawn:BeginSkydiving");
    Reflection::FParams SkydiveParams(BeginSkydivingFunction, true);
    const bool bSkydive = BotPawn && BeginSkydivingFunction && SkydiveParams.Set(L"bFromBus", true) && SkydiveParams.Call(reinterpret_cast<UObject*>(BotPawn));
    const bool bWasRunning = IsBrainRunning(Self);
    if (!bWasRunning)
    {
        RunBehaviorTree(nullptr);
    }
    // A player's jump spawns a fresh pawn at the bus, which replicates at once. The bot's pawn comes from the warmup island
    // (teleported by the exit), where the clients on the bus had closed its channel: send it now so they see it leave.
    if (BotPawn)
    {
        reinterpret_cast<AActor*>(BotPawn)->ForceNetUpdate();
    }
    NotifyPawnLoaded();
    BindBotPawnLanded();
    static int32_t Logged = 0;
    if (Logged < 5)
    {
        ++Logged;
        const FVector Location = BotPawn ? reinterpret_cast<AActor*>(BotPawn)->GetTransform().GetLocation() : FVector(0.0f, 0.0f, 0.0f);
        const FVector Destination = BlackboardVector(Self, JumpOffBusDestinationKey());
        UCharacterMovementComponent* const Movement = BotPawn ? static_cast<UCharacterMovementComponent*>(reinterpret_cast<ACharacter*>(BotPawn)->CharacterMovement) : nullptr;
        AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld() ? GetWorld()->GetGameState() : nullptr));
        AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
        AActor* const Aircraft = GameState && State ? reinterpret_cast<AActor*>(GameState->GetAircraft(GameState->GetAircraftIndex(State))) : nullptr;
        // Whether the spot lies on the main navigation data (null NavData: the main one), where the tree walks it after landing,
        // within its DefaultQueryExtent (ANavigationData::GetDefaultQueryExtent); 500 x 500 x 5000 where the build has none.
        UNavigationSystem* const NavSys = GetWorld() ? GetWorld()->GetNavigationSystem() : nullptr;
        ANavigationData* const MainNavData = NavSys ? NavSys->GetDefaultNavDataInstance() : nullptr;
        FVector SpotExtent = MainNavData ? MainNavData->GetDefaultQueryExtent() : FVector(0.0f, 0.0f, 0.0f);
        if (SpotExtent.X <= 0.0f || SpotExtent.Y <= 0.0f || SpotExtent.Z <= 0.0f)
        {
            SpotExtent = FVector(500.0f, 500.0f, 5000.0f);
        }
        FVector OnNavMesh;
        const bool bSpotOnNavMesh = !IsUnsetLocation(Destination)
            && UNavigationSystem::K2_ProjectPointToNavigation(reinterpret_cast<UObject*>(GetWorld()), Destination, OnNavMesh, nullptr, SpotExtent);
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s jumps from the bus at (%.0f, %.0f, %.0f), %.0f m from its aircraft, pawn %s, for its spot (%.0f, %.0f, %.0f, %.0f m away, %s the navmesh%s); skydive %s (skydiving %s, movement %d/%d), behavior tree %s"),
            *GetName(), Location.X, Location.Y, Location.Z, Aircraft ? FVector::Dist(Location, Aircraft->GetTransform().GetLocation()) / 100.0f : -1.0f,
            BotPawn && reinterpret_cast<AActor*>(BotPawn)->bHidden ? L"hidden" : L"shown", Destination.X, Destination.Y, Destination.Z,
            IsUnsetLocation(Destination) ? -1.0f : HorizontalDistance(Location, Destination) / 100.0f, bSpotOnNavMesh ? L"on" : L"off",
            bSpotKept ? L"" : IsUnsetLocation(Spot) ? L"; the key is unset and Core had no spot" : L"; put back on the key after the exit", bSkydive ? L"begun" : L"not begun",
            BotPawn && AFortPlayerPawnAthena::HasIsSkydiving() && BotPawn->bIsSkydiving ? L"yes" : L"no", Movement ? static_cast<int32_t>(Movement->MovementMode) : -1,
            Movement ? static_cast<int32_t>(Movement->CustomMovementMode) : -1,
            bWasRunning ? L"still running" : IsBrainRunning(Self) ? L"stopped by the exit's restart, started again" : L"stopped and not started");
    }
#endif
    return true;
}

bool AFortAthenaAIBotController::PrepareRestartInAir()
{
#if WITH_SERVER_CODE
    static const FName HasEverJumpedKey(L"AIEvaluator_Global_HasEverJumpedFromBusKey");
    static const FName HasEverJumpedAndLandedKey(L"AIEvaluator_Global_HasEverJumpedFromBusAndLandedKey");
    AActor* const Self = reinterpret_cast<AActor*>(this);
    AFortPawn* const BotPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Pawn)));
    if (!BotPawn || BotPawn->bIsDying)
    {
        return false;
    }
    UObject* const Brain = BrainOf(Self);
    UFunction* const StopLogic = Brain ? Brain->FindFunction(FName(L"StopLogic")) : nullptr;
    Reflection::FParams StopParams(StopLogic, true);
    if (StopLogic)
    {
        StopParams.Call(Brain);
    }
    BotPawn->bCanBeDamaged = false;
    // UFortAthenaAIBotEvaluator_FreeFalling (11.01 0x1247F80) does nothing while the player state has
    // bHasEverSkydivedFromBus, which a glide in the warmup sets; UFortControllerComponent_Aircraft::EnterAircraft clears
    // both for a bot that takes the bus.
    AFortPlayerStateZone* const State = Cast<AFortPlayerStateZone>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    if (State && AFortPlayerStateZone::HasEverSkydivedFromBus())
    {
        State->bHasEverSkydivedFromBus = false;
    }
    if (State && AFortPlayerStateZone::HasEverSkydivedFromBusAndLanded())
    {
        State->bHasEverSkydivedFromBusAndLanded = false;
    }
    UObject* const Blackboard = BlackboardOf(Self);
    SetBlackboardBool(Blackboard, HasEverJumpedKey, false);
    SetBlackboardBool(Blackboard, HasEverJumpedAndLandedKey, false);
    return true;
#else
    return false;
#endif
}

void AFortAthenaAIBotController::RestartInAir()
{
#if WITH_SERVER_CODE
    AActor* const Self = reinterpret_cast<AActor*>(this);
    AActor* const BotPawn = reinterpret_cast<AActor*>(static_cast<AFortPlayerPawnAthena*>(PlayerBotPawn));
    UWorld* const World = GetWorld();
    if (!BotPawn || !World)
    {
        return;
    }
    BotPawn->bCanBeDamaged = true;
    ResetInventory();
    if (!IsBrainRunning(Self))
    {
        RunBehaviorTree(nullptr);
    }
    BotPawn->ForceNetUpdate();
    NotifyPawnLoaded();
    BindBotPawnLanded();
    // Log only: a line per bot, once its pawn is at its place and its tree has picked its spot.
    const TWeakObjectPtr<AActor> WeakSelf(Self);
    FTimerHandle Handle;
    World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakSelf]()
    {
        static const FName DiveDestinationKey(L"AIEvaluator_Dive_Destination");
        AActor* const BotActor = WeakSelf.Get();
        AFortAthenaAIBotController* const Bot = static_cast<AFortAthenaAIBotController*>(BotActor);
        AFortPlayerPawnAthena* const FallingPawn = Bot ? static_cast<AFortPlayerPawnAthena*>(Bot->PlayerBotPawn) : nullptr;
        if (!FallingPawn)
        {
            return;
        }
        const FVector Location = reinterpret_cast<AActor*>(FallingPawn)->GetTransform().GetLocation();
        const FVector Dive = BlackboardVector(BotActor, DiveDestinationKey);
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s left the warmup island in the air: at (%.0f, %.0f, %.0f), skydiving %s, %s, behavior tree %s"), *Bot->GetName(),
            Location.X, Location.Y, Location.Z, AFortPlayerPawnAthena::HasIsSkydiving() && FallingPawn->bIsSkydiving ? L"yes" : L"no",
            *(IsUnsetLocation(Dive) ? FString(L"no spot yet") : FString::Printf(L"its spot %.0f m away at (%.0f, %.0f, %.0f)", HorizontalDistance(Location, Dive) / 100.0f, Dive.X, Dive.Y, Dive.Z)),
            IsBrainRunning(BotActor) ? L"running" : L"stopped");
    }), 1.0f, false);
#endif
}

void AFortAthenaAIBotController::NotifyPawnLoaded()
{
#if WITH_SERVER_CODE
    // Every pawn of a bot comes here, by its configure or by the game mode's restart, which the build's respawn of a bot
    // calls just before it adds the bot to the population tracker again. A respawn needn't configure its inventory
    // (InitializeInventory): Marvel Knockout's don't.
    UAthenaAIPopulationTracker::RemoveRepeatedBotsNextTick(GetWorld());
    // The bus exit and a respawn have the game mode restart the bot, which possesses its pawn (again): the build's OnUnPossess
    // (14.00 0x1C23710) takes every handler of the bot's off the pawn's OnDied and its OnPossess (0x1C21960) binds only its own.
    // Until the next match event bound the pawns again, the first bot eliminated while the bus still flew was nobody's
    // elimination and had no kill feed line.
    BindPossessedPawnDied(this, Cast<AFortPawn>(reinterpret_cast<UObject*>(GetPawn())));
    ApplyPersistentGameplayEffects(this, Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(GetPawn())));
    // The possession has the bot's perception look for its enemies (16.00 UFortActorComponent_Affiliation::UpdatePerception
    // 0x425F2F4, from AddToFactions) before SetPawn (0x4064318) sets PlayerBotPawn and the component counts as registered
    // (RegisterToAffiliationSystem 0xEADFF8 does both after it). The bot is nobody's enemy then, so UAISense_Sight kept no
    // query for anyone who was already there: past the bus, no bot saw a player or a bot that had jumped before it.
    // 21.40 waits a tick for it (RequestPerceptionUpdate). On 15.50 the controller's attitude falls back to its own
    // team there (0x1FDC4E0), which is hostile already.
    if (UFortActorComponent_Affiliation* const Affiliation = Finder::HasColdPieces() ? UFortActorComponent_Affiliation::FindFortAffiliationComponent(GetPawn()) : nullptr)
    {
        Affiliation->RequestPerceptionUpdate();
    }
    // Marvel Standoff's markers, warmup pawns too: it is the one that takes the bus.
    if (AFortAthenaMutator_PlayerMarker* const PlayerMarker = IsAnAthenaGameParticipant() ? AFortAthenaMutator_PlayerMarker::GetCurrent(GetWorld()) : nullptr)
    {
        PlayerMarker->HandleInitNewPlayer(this);
    }
    // Marvel Takeover: a bot in a player's squad is a place for the player to come back at.
    if (AFortAthenaMutator_RespawnAndSpectateSelect* const RespawnSelect = IsAnAthenaGameParticipant() ? AFortAthenaMutator_RespawnAndSpectateSelect::GetCurrent(this) : nullptr)
    {
        RespawnSelect->AddRespawnTargetData(Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState))));
    }
    // Not the henchmen and bosses, which are no players of the match, nor Core's own bots (FCoreAthenaBotController).
    UWorld* const World = GetWorld();
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    UObject* const LoadedPawn = reinterpret_cast<UObject*>(GetPawn());
    // Mando's Bounty's hunters: no participants, and they have credits as the players do, which their death pays out.
    if (AVendettaHunterAIBotController* const Hunter = LoadedPawn && AVendettaHunterAIBotController::StaticClass() ? Cast<AVendettaHunterAIBotController>(reinterpret_cast<UObject*>(this)) : nullptr)
    {
        if (AFortAthenaMutator_Vendetta* const Vendetta = AFortAthenaMutator_Vendetta::GetCurrent(World))
        {
            BindCoreBotFortPlayerDied(this, Cast<AFortPlayerPawnAthena>(LoadedPawn));
            if (AFortPawn* const HunterPawn = Cast<AFortPawn>(LoadedPawn))
            {
                HunterPawn->BindLastHitBy();
            }
            Vendetta->AFortAthenaMutator_Wax::FortGameStateAthena_OnClientPawnLoaded(this);
            Vendetta->OnHunterAIPawnLoaded(Hunter);
        }
        return;
    }
    if (!GameState || !LoadedPawn || !IsAnAthenaGameParticipant() || !FCoreAthenaBotManager::HasNativePlayerBots())
    {
        return;
    }
    // The mutators count from the bus on, and the warmup's pawn is the one that leaves it: it isn't told of before.
    if (static_cast<uint8_t>(GameState->GamePhase) < EAthenaGamePhase::GetAircraft())
    {
        return;
    }
    // Once a pawn, whichever of its ways into the match come together.
    static TArray<FWeakObjectPtr> LoadedPawns;
    for (int32_t Index = LoadedPawns.Num() - 1; Index >= 0; --Index)
    {
        UObject* const Told = LoadedPawns[Index].Get();
        if (Told == LoadedPawn)
        {
            return;
        }
        if (!Told)
        {
            LoadedPawns.RemoveAt(Index);
        }
    }
    LoadedPawns.Emplace(LoadedPawn);
    // Epic's data lets only Team Rumble's bots respawn (BP_AISpawnerComp_Gameplay_Phoebe_TR's bOverrideCanRespawnOnDeath), as
    // the other respawn modes list no bots: Core's forced ones were out at their first death in Arsenal (14.10). The mode still
    // decides, its IsRespawningAllowed is asked first (14.00 0x1FD5C30). With each pawn: a respawn configures the bot from its
    // spawner data again.
    if (AFortAthenaMutator_Bots::HasForced(World))
    {
        SetCanBeRespawnedOnDeath(true);
    }
    // Wick's Bounty: the mutator's answer to GetStartingItems gives the bot its lives and first tokens (13.00 0x1F3D560; it
    // adds no item), as AFortGameModeAthena's GiveMutatorStartingItems does for a player, and the loaded pawn's death pays
    // its tokens and takes a life (CommonDeadPawn, 13.00 0x1F36C10). The bot's own listener is bound first, so
    // CommonDeadPawn finds the eliminator. The build asks whether a bot respawns before that life is taken (13.00
    // 0x1E0DFB0). A player's respawn invalidation timer asks again afterwards; a bot has none, so with 3 lives it came back a
    // third time and stayed in the players left for a fourth life (CoreV2 #1273). On its last life it can't respawn.
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    if (AFortAthenaMutator_Wax* const Wax = GameMode ? AFortAthenaMutator_Wax::GetCurrent(World) : nullptr)
    {
        if (AFortAthenaMutator_Wax::IsPlayerSetupStripped())
        {
            Wax->FortGameModeAthena_GetInventoryOverride(true, this);
        }
        if (AFortGameModeZone::HasGetStartingItems() && !AFortAthenaMutator_InventoryOverride::HasActiveLoadouts(GameState))
        {
            TStructArray<FItemAndCount> StartingItems;
            GameMode->GetStartingItems(StartingItems, true, this);
            StartingItems.Empty();
        }
        BindCoreBotFortPlayerDied(this, Cast<AFortPlayerPawnAthena>(LoadedPawn));
        if (AFortPawn* const HitPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(LoadedPawn)))
        {
            HitPawn->BindLastHitBy();
        }
        Wax->FortGameStateAthena_OnClientPawnLoaded(this);
        if (Wax->IsOnLastLife(Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)))))
        {
            SetCanBeRespawnedOnDeath(false);
        }
    }
    if (AFortAthenaMutator_BasicLimitedLives* const LimitedLives = AFortAthenaMutator_BasicLimitedLives::GetCurrent(World))
    {
        LimitedLives->HandleInitNewPlayer(this);
        LimitedLives->FortGameStateAthena_OnClientPawnLoaded(this);
    }
    // Only without looting: elsewhere the bots find their weapons, as before.
    const AFortAthenaMutator_InventoryOverride* const Loadouts = AFortAthenaMutator_InventoryOverride::GetActiveLoadoutMutator(GameState);
    if (const AFortAthenaMapInfo* const MapInfo = GameState->MapInfo; (MapInfo && MapInfo->IsLootingOff()) || (Loadouts && Loadouts->GivesPowers()))
    {
        GivePlaylistLoadout(GameState->GamePhase == EAthenaGamePhase::GetAircraft());
    }
    UFortControllerComponent_PerkSystem::GrantSpyTechToBot(this);
    if (AFortAthenaMutator_Bodyguard* const Bodyguard = AFortAthenaMutator_Bodyguard::GetCurrent(World))
    {
        Bodyguard->FortGameModeAthena_GetInventoryOverride(this);
    }
    SkydiveToCapturePoint();
    if (const AFortAthenaMutator_Cobalt* const Knockout = AFortAthenaMutator_Cobalt::GetCurrent(this); Knockout && Knockout->RespawnsPlayers())
    {
        const AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
        const bool bLost = State && static_cast<const TArray<uint8_t>&>(Knockout->TeamLosers).Contains(static_cast<uint8_t>(State->TeamIndex));
        if (!bLost)
        {
            SkydiveIntoStormShield(Knockout);
            return;
        }
        // Its team lost while it waited to come back. The build asks whether a bot respawns only as it dies, and a bot goes
        // out of the match only with a pawn's death (CleanupLatePlayerRespawnAttempt is a player's).
        SetCanBeRespawnedOnDeath(false);
        World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakPawn = FWeakObjectPtr(LoadedPawn)]()
        {
            if (AFortPawn* const LostPawn = Cast<AFortPawn>(WeakPawn.Get()))
            {
                LostPawn->ForceKillWithReason(FGameplayTag(), nullptr, nullptr);
            }
        }));
    }
#endif
}

void AFortAthenaAIBotController::RestartInAirPenaltyCall(UObject* DeathPenalty, AFortPlayerPawnAthena* BotPawn)
{
    if (Natives::UFortGameDeathPenalty_RestoreShield)
    {
        Natives::UFortGameDeathPenalty_RestoreShield(DeathPenalty, BotPawn);
    }
    AController* const Controller = BotPawn ? static_cast<AController*>(reinterpret_cast<APawn*>(BotPawn)->Controller) : nullptr;
    if (AFortAthenaAIBotController* const Bot = Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(Controller)))
    {
        Bot->RestartInAir();
    }
}

FVector AFortAthenaAIBotController::EnsureBusDropDestination()
{
#if WITH_SERVER_CODE
    // The evaluator's own spot, when it has one. Without one the bots jumped for (FLT_MAX, ...) and fell straight down
    // (owner's 11.00 Server_log_9240).
    AActor* const Self = reinterpret_cast<AActor*>(this);
    const FVector Current = BlackboardVector(Self, JumpOffBusDestinationKey());
    if (!IsUnsetLocation(Current))
    {
        static int32_t LoggedOwn = 0;
        if (LoggedOwn < 3)
        {
            ++LoggedOwn;
            UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s leaves the bus for the spot its JumpOffBus evaluator picked, (%.0f, %.0f, %.0f)"), *GetName(), Current.X, Current.Y, Current.Z);
        }
        return Current;
    }
    UObject* const Manager = Member_CachedBotManager.IsAvailable() ? static_cast<UObject*>(CachedBotManager) : nullptr;
    UFortServerBotManagerAthena* const BotManager = Manager && UFortServerBotManagerAthena::StaticClass() && Manager->IsA(UFortServerBotManagerAthena::StaticClass())
        ? reinterpret_cast<UFortServerBotManagerAthena*>(Manager) : nullptr;
    FVector Spot(0.0f, 0.0f, 0.0f);
    FString Source = Manager ? L"its bot manager isn't a UFortServerBotManagerAthena" : L"no bot manager";
    const bool bPicked = BotManager && BotManager->PickBusDropSpot(Spot, Source);
    const bool bSet = bPicked && SetBlackboardVector(Self, JumpOffBusDestinationKey(), Spot) && !IsUnsetLocation(BlackboardVector(Self, JumpOffBusDestinationKey()));
    static int32_t Logged = 0;
    if (Logged < 3 || !bSet)
    {
        ++Logged;
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s's JumpOffBus evaluator left it no spot; Core's backstop %s (%.0f, %.0f, %.0f) on AIEvaluator_JumpOffBus_Destination%s [%s]"), *GetName(),
            *(bPicked ? L"gives it " + Source + L" at" : L"has none (" + Source + L"),"), Spot.X, Spot.Y, Spot.Z, bPicked && !bSet ? L", but the blackboard didn't keep it" : L"",
            *(BotManager ? BotManager->DescribeBusDropCaches() : FString(L"no bus drop caches")));
    }
    return bPicked ? Spot : FVector(0.0f, 0.0f, 0.0f);
#else
    return FVector(0.0f, 0.0f, 0.0f);
#endif
}

void AFortAthenaAIBotController::BindBotPawnLanded()
{
#if WITH_SERVER_CODE
    AFortPawn* const BotPawn = Member_PlayerBotPawn.IsAvailable() ? reinterpret_cast<AFortPawn*>(static_cast<AFortPlayerPawnAthena*>(PlayerBotPawn)) : nullptr;
    if (!BotPawn || !AFortPawn::HasOnPawnLanded())
    {
        return;
    }
    static const bool bAdded = []
    {
        UClass* const Class = StaticClass();
        if (Class->FindFunctionByName(FName(L"OnBotPawnLanded", FNAME_Find)))
        {
            return false;
        }
        const UFunction* const Signature = AFortPawn::StaticClass()->FindDelegateSignature(L"OnPawnLanded");
        BotPawnLandedFunction = Signature ? Class->AddNativeFunction(L"OnBotPawnLanded", &execOnBotPawnLanded, Signature) : nullptr;
        if (!BotPawnLandedFunction)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: OnBotPawnLanded couldn't be added (no OnPawnLanded signature or UClass::FuncMap), so Core doesn't see the bots land"));
        }
        return BotPawnLandedFunction != nullptr;
    }();
    if (bAdded)
    {
        FMulticastScriptDelegate& OnPawnLanded = BotPawn->OnPawnLanded;
        OnPawnLanded.AddUniqueDynamic(this, BotPawnLandedFunction->GetFName());
    }
#endif
}

DEFINE_FUNCTION(AFortAthenaAIBotController::execOnBotPawnLanded)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaAIBotController*>(Context)->OnBotPawnLanded();
    P_NATIVE_END;
}

void AFortAthenaAIBotController::LogLootState()
{
#if WITH_SERVER_CODE
    AActor* const Self = reinterpret_cast<AActor*>(this);
    UObject* const Blackboard = BlackboardOf(Self);
    const auto ObjectKey = [Blackboard](const wchar_t* Key) -> FString
    {
        UFunction* const GetValueAsObject = Blackboard ? Blackboard->FindFunction(FName(L"GetValueAsObject")) : nullptr;
        Reflection::FParams Params(GetValueAsObject, true);
        UObject* const Value = GetValueAsObject && Params.Set(L"KeyName", FName(Key)) && Params.Call(Blackboard) ? Params.Take<UObject*>(L"ReturnValue") : nullptr;
        return Value ? Value->GetName() : FString(L"none");
    };
    const auto Enum = [Blackboard](const wchar_t* Key) { return BlackboardEnum(Blackboard, FName(Key)); };
    const FVector LootDestination = BlackboardVector(Self, FName(L"AIEvaluator_Loot_Destination"));

    // The loot evaluator among the controller's evaluators, and what it holds.
    static UClass* const LootEvaluatorClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotEvaluator_Loot");
    UObject* Evaluator = nullptr;
    int32_t EvaluatorCount = 0;
    if (LootEvaluatorClass)
    {
        const TArray<UObject*> Evaluators = GetAIEvaluators();
        EvaluatorCount = Evaluators.Num();
        for (UObject* Candidate : Evaluators)
        {
            Evaluator = !Evaluator && Candidate && Candidate->IsA(LootEvaluatorClass) ? Candidate : Evaluator;
        }
    }
    const auto EvaluatorObject = [Evaluator](const wchar_t* Name) -> FString
    {
        UProperty* const Property = Evaluator ? Evaluator->GetClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
        UObject* const Value = Property ? *Property->ContainerPtrToValuePtr<UObject*>(Evaluator) : nullptr;
        return !Property ? FString(L"?") : Value ? Value->GetName() : FString(L"none");
    };
    static UProperty* const ControllerLootActor = StaticClass()->FindPropertyByName(FName(L"CurrentLootActor", FNAME_Find));
    UObject* const LootActor = ControllerLootActor ? *ControllerLootActor->ContainerPtrToValuePtr<UObject*>(this) : nullptr;
    AFortPawn* const BotPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Pawn)));
    AFortWeapon* const Held = BotPawn ? static_cast<AFortWeapon*>(BotPawn->CurrentWeapon) : nullptr;
    UFortWeaponItemDefinition* const HeldData = Held ? static_cast<UFortWeaponItemDefinition*>(Held->WeaponData) : nullptr;
    AFortInventory* const BotInventory = Inventory;
    const int32_t Items = BotInventory ? static_cast<FFortItemList&>(BotInventory->Inventory).ItemInstances.Num() : -1;
    UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s's looting 30 s after the first landing: loot evaluator %s (%d evaluators; CachedServerManager %s, LootingSkillSet %s, CurrentLootActor %s); ")
        TEXT("controller CurrentLootActor %s; blackboard Loot_ExecutionStatus %d, Loot_Destination %s, Loot_Object %s, Loot_InteractionExecutionStatus %d, Loot_MovementState %d, ")
        TEXT("AlertLevel %d, POINavigation %d, Patrol %d, Storm %d, landed key %d; %d item(s), holding %s"),
        *GetName(), Evaluator ? *Evaluator->GetName() : L"none", EvaluatorCount, *EvaluatorObject(L"CachedServerManager"),
        *EvaluatorObject(L"LootingSkillSet"), *EvaluatorObject(L"CurrentLootActor"), LootActor ? *LootActor->GetName() : L"none",
        Enum(L"AIEvaluator_Loot_ExecutionStatus"),
        *(IsUnsetLocation(LootDestination) ? FString(L"unset") : FString::Printf(L"(%.0f, %.0f, %.0f)", LootDestination.X, LootDestination.Y, LootDestination.Z)),
        *ObjectKey(L"AIEvaluator_Loot_Object"), Enum(L"AIEvaluator_Loot_InteractionExecutionStatus"), Enum(L"AIEvaluator_Loot_MovementState"), Enum(L"AIEvaluator_Global_AlertLevel"),
        Enum(L"AIEvaluator_POINavigation_ExecutionStatus"), Enum(L"AIEvaluator_Patrol_ExecutionStatus"), Enum(L"AIEvaluator_Storm_ExecutionStatus"),
        BlackboardBool(Blackboard, FName(L"AIEvaluator_Global_HasEverJumpedFromBusAndLandedKey")), Items,
        HeldData ? *reinterpret_cast<UObject*>(HeldData)->GetName() : L"nothing");
    // The way BT_Phoebe_Loot's FortAthenaBTTask_BotMoveTo asks for (NavFilter_Phoebe), and with no filter.
    if (BotPawn && !IsUnsetLocation(LootDestination))
    {
        UClass* const PhoebeFilter = FindObject<UClass>(nullptr, L"/Game/Athena/AI/Phoebe/NavFilter/NavFilter_Phoebe.NavFilter_Phoebe_C");
        const FVector Start = reinterpret_cast<AActor*>(BotPawn)->GetTransform().GetLocation();
        UObject* const WorldContext = reinterpret_cast<UObject*>(GetWorld());
        FVector Projected;
        const bool bStartOn = UNavigationSystem::K2_ProjectPointToNavigation(WorldContext, Start, Projected, nullptr, FVector(0.0f, 0.0f, 0.0f));
        const bool bEndOn = UNavigationSystem::K2_ProjectPointToNavigation(WorldContext, LootDestination, Projected, nullptr, FVector(0.0f, 0.0f, 0.0f));
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s's way to its loot, %.0f m from (%.0f, %.0f, %.0f): start %s the navmesh, destination %s it; NavFilter_Phoebe %s: %s; no filter: %s; %s"), *GetName(),
            FVector(LootDestination.X - Start.X, LootDestination.Y - Start.Y, LootDestination.Z - Start.Z).Size() / 100.0f, Start.X, Start.Y, Start.Z, bStartOn ? L"on" : L"off",
            bEndOn ? L"on" : L"off", PhoebeFilter ? L"loaded" : L"not loaded", *(PhoebeFilter ? DescribePath(Self, Start, LootDestination, PhoebeFilter) : FString(L"not asked")),
            *DescribePath(Self, Start, LootDestination, nullptr), *UAthenaNavSystem::DescribeNavigationData(GetWorld()));
    }
#endif
}

void AFortAthenaAIBotController::OnBotPawnLanded()
{
#if WITH_SERVER_CODE
    static const FName IsInBusKey(L"AIEvaluator_Global_IsInBus");
    static const FName HasEverJumpedKey(L"AIEvaluator_Global_HasEverJumpedFromBusKey");
    static const FName HasEverJumpedAndLandedKey(L"AIEvaluator_Global_HasEverJumpedFromBusAndLandedKey");
    static const FName GamePhaseKey(L"AIEvaluator_Global_GamePhase");
    AActor* const Self = reinterpret_cast<AActor*>(this);
    UObject* const Blackboard = BlackboardOf(Self);
    AFortPlayerPawnAthena* const BotPawn = Member_PlayerBotPawn.IsAvailable() ? static_cast<AFortPlayerPawnAthena*>(PlayerBotPawn) : nullptr;
    if (!Blackboard || !BotPawn || BlackboardBool(Blackboard, IsInBusKey) == 1)
    {
        return;
    }
    // The values as the build left them at touchdown; later landings find everything set.
    AFortPlayerStateZone* const State = Cast<AFortPlayerStateZone>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    const bool bHasStateFlag = State && AFortPlayerStateZone::HasEverSkydivedFromBusAndLanded();
    const bool bStateLanded = bHasStateFlag && State->bHasEverSkydivedFromBusAndLanded;
    const int32_t Jumped = BlackboardBool(Blackboard, HasEverJumpedKey);
    const int32_t Landed = BlackboardBool(Blackboard, HasEverJumpedAndLandedKey);
    UCharacterMovementComponent* const TouchdownMovement = static_cast<UCharacterMovementComponent*>(reinterpret_cast<ACharacter*>(BotPawn)->CharacterMovement);
    const int32_t TouchdownMode = TouchdownMovement ? static_cast<int32_t>(TouchdownMovement->MovementMode) : -1;
    const int32_t TouchdownCustomMode = TouchdownMovement ? static_cast<int32_t>(TouchdownMovement->CustomMovementMode) : -1;
    static int32_t Logged = 0;
    const bool bLog = Logged < 5;
    if (bLog)
    {
        ++Logged;
        const FVector Location = reinterpret_cast<AActor*>(BotPawn)->GetTransform().GetLocation();
        const FVector Destination = BlackboardVector(Self, JumpOffBusDestinationKey());
        // The main navigation data's DefaultQueryExtent (ANavigationData::GetDefaultQueryExtent); 200 x 200 x 500 where the
        // build has none.
        UNavigationSystem* const NavSys = GetWorld() ? GetWorld()->GetNavigationSystem() : nullptr;
        ANavigationData* const MainNavData = NavSys ? NavSys->GetDefaultNavDataInstance() : nullptr;
        FVector LandedExtent = MainNavData ? MainNavData->GetDefaultQueryExtent() : FVector(0.0f, 0.0f, 0.0f);
        if (LandedExtent.X <= 0.0f || LandedExtent.Y <= 0.0f || LandedExtent.Z <= 0.0f)
        {
            LandedExtent = FVector(200.0f, 200.0f, 500.0f);
        }
        FVector OnNavMesh;
        const bool bOnNavMesh = UNavigationSystem::K2_ProjectPointToNavigation(reinterpret_cast<UObject*>(GetWorld()), Location, OnNavMesh, nullptr, LandedExtent);
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s landed at (%.0f, %.0f, %.0f, %s the navmesh), %.0f m from its spot; as the build left them: jumped key %d, landed key %d, player state landed %d; game phase %d, movement %d/%d as it touches down, behavior tree %s"),
            *GetName(), Location.X, Location.Y, Location.Z, bOnNavMesh ? L"on" : L"off", IsUnsetLocation(Destination) ? -1.0f : HorizontalDistance(Location, Destination) / 100.0f,
            Jumped, Landed, bHasStateFlag ? (bStateLanded ? 1 : 0) : -1, BlackboardEnum(Blackboard, GamePhaseKey), TouchdownMode, TouchdownCustomMode,
            IsBrainRunning(Self) ? L"running" : L"stopped");
        // And 10 s later, whether its tiles came and it walks (diagnostic).
        const TWeakObjectPtr<AActor> WeakBot(Self);
        FTimerHandle TilesHandle;
        reinterpret_cast<AActor*>(BotPawn)->GetWorld()->GetTimerManager().SetTimer(TilesHandle, FTimerDelegate::CreateLambda([WeakBot, Location]()
        {
            AFortAthenaAIBotController* const Bot = static_cast<AFortAthenaAIBotController*>(reinterpret_cast<AActor*>(WeakBot.Get()));
            APawn* const Walker = Bot ? static_cast<APawn*>(Bot->Pawn) : nullptr;
            if (!Walker)
            {
                return;
            }
            const FVector At = reinterpret_cast<AActor*>(Walker)->GetTransform().GetLocation();
            FVector Projected;
            const bool bOn = UNavigationSystem::K2_ProjectPointToNavigation(reinterpret_cast<UObject*>(Bot->GetWorld()), At, Projected, nullptr, FVector(0.0f, 0.0f, 0.0f));
            UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s 10 s after landing: at (%.0f, %.0f, %.0f), %s the navmesh, %.0f m from where it landed; the navmesh has %s"), *Bot->GetName(), At.X, At.Y, At.Z,
                bOn ? L"on" : L"off", FVector::Dist(At, Location) / 100.0f, *UAthenaNavSystem::DescribePlayerBotTiles(Bot->GetWorld()));
        }), 10.0f, false);
    }
    if (Jumped == 0)
    {
        SetBlackboardBool(Blackboard, HasEverJumpedKey, true);
    }
    if (Landed == 0)
    {
        SetBlackboardBool(Blackboard, HasEverJumpedAndLandedKey, true);
    }
    if (bHasStateFlag && !bStateLanded)
    {
        State->bHasEverSkydivedFromBusAndLanded = true;
        reinterpret_cast<AActor*>(State)->ForceNetUpdate();
    }
    // AFortPawn::OnPawnLanded is broadcast from ACharacter::Landed, which UCharacterMovementComponent::ProcessLanded calls
    // before SetPostLandedPhysics leaves the glide: the mode it lands in shows half a second later.
    // One bot's looting, 30 s after the match's first landing (diagnostic).
    static bool bLootStateScheduled = false;
    if (!bLootStateScheduled && GetWorld())
    {
        bLootStateScheduled = true;
        const TWeakObjectPtr<AActor> WeakBot(Self);
        FTimerHandle LootStateHandle;
        GetWorld()->GetTimerManager().SetTimer(LootStateHandle, FTimerDelegate::CreateLambda([WeakBot]()
        {
            AFortAthenaAIBotController* const Bot = static_cast<AFortAthenaAIBotController*>(reinterpret_cast<AActor*>(WeakBot.Get()));
            if (!Bot)
            {
                return;
            }
            Bot->LogLootState();
            int32_t Others = 0;
            for (AActor* const Other : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(Bot), StaticClass()))
            {
                if (Others < 3 && Other != reinterpret_cast<AActor*>(Bot) && !IsUnsetLocation(BlackboardVector(Other, FName(L"AIEvaluator_Loot_Destination"))))
                {
                    ++Others;
                    reinterpret_cast<AFortAthenaAIBotController*>(Other)->LogLootState();
                }
            }
        }), 30.0f, false);
    }
    // Only a landing out of the skydive or the glide: a later landing (a jump, a fall, water's SurfaceSwimming, custom 10)
    // is left in the mode the build gives it.
    UWorld* const World = GetWorld();
    if (World && IsSkydivingOrGliding(TouchdownMode, TouchdownCustomMode))
    {
        const TWeakObjectPtr<AActor> WeakSelf(Self);
        FTimerHandle Handle;
        World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakSelf, bLog]()
        {
            static const FName LandedKey(L"AIEvaluator_Global_HasEverJumpedFromBusAndLandedKey");
            AFortAthenaAIBotController* const Bot = static_cast<AFortAthenaAIBotController*>(reinterpret_cast<AActor*>(WeakSelf.Get()));
            AFortPlayerPawnAthena* const LandedPawn = Bot ? static_cast<AFortPlayerPawnAthena*>(Bot->PlayerBotPawn) : nullptr;
            UCharacterMovementComponent* const LandedMovement = LandedPawn ? static_cast<UCharacterMovementComponent*>(reinterpret_cast<ACharacter*>(LandedPawn)->CharacterMovement) : nullptr;
            AFortPlayerStateZone* const LandedState = Bot ? Cast<AFortPlayerStateZone>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Bot->PlayerState))) : nullptr;
            if (!LandedMovement)
            {
                return;
            }
            const int32_t Mode = static_cast<int32_t>(LandedMovement->MovementMode);
            const int32_t CustomMode = static_cast<int32_t>(LandedMovement->CustomMovementMode);
            // Still in the skydive or glide mode on the ground: the walk the landing should have left it in
            // (UCharacterMovementComponent::SetMovementMode, intact), so the tree's MoveTo can drive it.
            bool bWalked = false;
            if (IsSkydivingOrGliding(Mode, CustomMode))
            {
                static UFunction* const SetMovementModeFunction = FindObject<UFunction>(nullptr, L"/Script/Engine.CharacterMovementComponent:SetMovementMode");
                Reflection::FParams ModeParams(SetMovementModeFunction, true);
                bWalked = SetMovementModeFunction && ModeParams.Set(L"NewMovementMode", static_cast<uint8_t>(1)) && ModeParams.Set(L"NewCustomMode", static_cast<uint8_t>(0))
                    && ModeParams.Call(reinterpret_cast<UObject*>(LandedMovement));
            }
            if (bLog || bWalked)
            {
                UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s half a second after touchdown: movement %d/%d (%s%s), landed key %d, player state landed %d"), *Bot->GetName(), Mode, CustomMode,
                    Mode == 1 ? L"walking" : Mode == 3 ? L"falling" : Mode == 6 ? L"still custom" : L"other", bWalked ? L", set to walking" : L"",
                    BlackboardBool(BlackboardOf(reinterpret_cast<AActor*>(Bot)), LandedKey),
                    LandedState && AFortPlayerStateZone::HasEverSkydivedFromBusAndLanded() ? (LandedState->bHasEverSkydivedFromBusAndLanded ? 1 : 0) : -1);
            }
        }), 0.5f, false);
    }
#endif
}

#if WITH_SERVER_CODE
namespace
{
    // FFortBotInventoryInfo (11.00 0x18; 21.40 names the two bytes ItemType and WeaponType).
    struct FFortBotInventoryInfo
    {
        UFortItemDefinition* ItemDefinition;
        UFortWorldItem* FortItem;
        uint8_t ItemType;
        uint8_t WeaponType;
        uint8_t Pad[6];
    };
    static_assert(sizeof(FFortBotInventoryInfo) == 0x18);

    class EFortWeaponType
    {
        DefineUnrealEnum(EFortWeaponType, FortniteGame)
        DefineUEnumValue(None)
        DefineUEnumValue(RangedAny)
        DefineUEnumValue(Pistol)
        DefineUEnumValue(Shotgun)
        DefineUEnumValue(Rifle)
        DefineUEnumValue(SMG)
        DefineUEnumValue(Sniper)
        DefineUEnumValue(GrenadeLauncher)
        DefineUEnumValue(RocketLauncher)
        DefineUEnumValue(Bow)
        DefineUEnumValue(Minigun)
        DefineUEnumValue(LMG)
        DefineUEnumValue(BiplaneGun)
        DefineUEnumValue(MeleeAny)
        DefineUEnumValue(Harvesting)
    };
}

static UProperty* SlotItemsProperty()
{
    static UProperty* const Property = AFortAthenaAIBotController::StaticClass() ? AFortAthenaAIBotController::StaticClass()->FindPropertyByName(FName(L"SlotItems", FNAME_Find)) : nullptr;
    return Property && Property->ElementSize == sizeof(FFortBotInventoryInfo) ? Property : nullptr;
}

static UFortItemDefinition* DefinitionOf(UFortWorldItem* Item)
{
    return Item ? static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(Item->ItemEntry).ItemDefinition) : nullptr;
}

// The weapon a gadget equips (12.00's AGID_Boss_Tina, TNTina's bow: WID_Boss_Tina), null for other items. A gadget
// with one takes a slot as that weapon: Epic's bot equip (12.00 0x1516BD0, from UFortAthenaBTService_ManageWeapon)
// equips a slot's gadget item through its GetWeaponItemDefinition (0x984A10) with the gadget item's guid.
static const UFortItemDefinition* GadgetWeaponOf(const UFortItemDefinition* Definition)
{
    UClass* const GadgetClass = UFortGadgetItemDefinition::StaticClass();
    if (!Definition || !GadgetClass || !reinterpret_cast<const UObject*>(Definition)->IsA(GadgetClass))
    {
        return nullptr;
    }
    static UFunction* const GetWeaponItemDefinition = GadgetClass->FindFunctionByName(FName(L"GetWeaponItemDefinition", FNAME_Find));
    Reflection::FParams Params(GetWeaponItemDefinition, true);
    return GetWeaponItemDefinition && Params.Call(const_cast<UObject*>(reinterpret_cast<const UObject*>(Definition)))
        ? Params.Take<UFortItemDefinition*>(L"ReturnValue") : nullptr;
}

// What a slot judges an item by: a gadget's weapon, or the item itself.
static const UFortItemDefinition* SlotDefinitionOf(const UFortItemDefinition* Definition)
{
    const UFortItemDefinition* const Weapon = GadgetWeaponOf(Definition);
    return Weapon ? Weapon : Definition;
}

static bool IsHarvestingTool(const UFortItemDefinition* Definition)
{
    static UClass* const MeleeClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortWeaponMeleeItemDefinition");
    return Definition && ((MeleeClass && reinterpret_cast<const UObject*>(Definition)->IsA(MeleeClass))
        || static_cast<uint8_t>(Definition->ItemType) == static_cast<uint8_t>(EFortItemType::GetWeaponHarvest()));
}

// The weapon type the bot's weapon pick scores a slot by (CL-9562734 0x1096AD0 reads it at +0x11), from the
// definition's Weapon.* tags, as the build's own lookup does (11.11 0x1DF4490). Tag names compare without case: a name's
// text has the case it was first registered in.
static uint8_t WeaponTypeOf(const UFortItemDefinition* Definition)
{
    Definition = SlotDefinitionOf(Definition);
    if (IsHarvestingTool(Definition))
    {
        return EFortWeaponType::GetHarvesting();
    }
    const struct
    {
        const wchar_t* Prefix;
        EFortWeaponType (*Type)();
    } Rules[] = {
        { L"Weapon.Ranged.Pistol", &EFortWeaponType::GetPistol },
        { L"Weapon.Ranged.Shotgun", &EFortWeaponType::GetShotgun },
        { L"Weapon.Ranged.Assault", &EFortWeaponType::GetRifle },
        { L"Weapon.Ranged.SMG", &EFortWeaponType::GetSMG },
        { L"Weapon.Ranged.Sniper", &EFortWeaponType::GetSniper },
        { L"Weapon.Ranged.Heavy.Grenade_Launcher", &EFortWeaponType::GetGrenadeLauncher },
        { L"Weapon.Ranged.Heavy.Rocket_Launcher", &EFortWeaponType::GetRocketLauncher },
        { L"Weapon.Ranged.Crossbow", &EFortWeaponType::GetBow },
        { L"Weapon.Ranged.Minigun", &EFortWeaponType::GetMinigun },
        { L"Weapon.Ranged.LMG", &EFortWeaponType::GetLMG },
        { L"Weapon.Ranged.Biplane", &EFortWeaponType::GetBiplaneGun },
        { L"Weapon.Ranged", &EFortWeaponType::GetRangedAny },
        { L"Weapon.Melee", &EFortWeaponType::GetMeleeAny },
    };
    const FGameplayTagContainer& Tags = Definition->GameplayTags;
    for (const auto& Rule : Rules)
    {
        for (const FGameplayTag& Tag : Tags.GameplayTags)
        {
            if (Tag.TagName.ToString().StartsWith(Rule.Prefix))
            {
                return Rule.Type();
            }
        }
    }
    return EFortWeaponType::GetNone();
}

namespace
{
    // FBotSlotDescription (11.00 0x20): what UFortAthenaAIBotInventoryDigestedSkillSet::InventorySlotPreference wants in each
    // slot, best first.
    struct FBotSlotDescription
    {
        TArray<uint8_t> ItemTypePreference;
        TArray<uint8_t> WeaponPreference;
    };
    static_assert(sizeof(FBotSlotDescription) == 0x20);
}

// How much a slot wants an item, 0 the most and 0xFFFFFFFF not at all, as the build ranks them (11.11 0x10C5140): a
// weapon's item types stand for the slot's weapon types. From 11.31 the slot's list is an FGameplayTagContainer, of the same
// size: the first of its tags the item's definition has (13.00 0x1A99280 with GetInventorySlotPreference 0x1C8A920).
static uint32_t SlotPreferenceOf(const UObject* SkillSet, int32_t SlotIndex, const UFortItemDefinition* Definition, uint8_t ItemType, uint8_t WeaponType)
{
    static UClass* const SkillSetClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotInventoryDigestedSkillSet");
    static UProperty* const Property = SkillSetClass ? SkillSetClass->FindPropertyByName(FName(L"InventorySlotPreference", FNAME_Find)) : nullptr;
    if (!SkillSet || !Property || Property->ElementSize != sizeof(FBotSlotDescription) || SlotIndex >= Property->ArrayDim)
    {
        return UINT32_MAX;
    }
    static const bool bTagPreference = Property->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty)
        && static_cast<UStructProperty*>(Property)->Struct->GetName().Equals(L"GameplayTagContainer");
    if (bTagPreference)
    {
        const TArray<FGameplayTag>& SlotTags = Property->ContainerPtrToValuePtr<FGameplayTagContainer>(SkillSet)[SlotIndex].GameplayTags;
        const FGameplayTagContainer& ItemTags = Definition->GameplayTags;
        const int32_t Preference = SlotTags.IndexOfByPredicate([&ItemTags](const FGameplayTag& Tag) { return Tag.IsValid() && ItemTags.HasTag(Tag); });
        return Preference == INDEX_NONE ? UINT32_MAX : static_cast<uint32_t>(Preference);
    }
    const FBotSlotDescription& Slot = Property->ContainerPtrToValuePtr<FBotSlotDescription>(SkillSet)[SlotIndex];
    uint32_t Preference = 0;
    for (const uint8_t Type : Slot.ItemTypePreference)
    {
        if (Type == static_cast<uint8_t>(EFortItemType::GetWeapon()) || Type == static_cast<uint8_t>(EFortItemType::GetWeaponMelee())
            || Type == static_cast<uint8_t>(EFortItemType::GetWeaponRanged()) || Type == static_cast<uint8_t>(EFortItemType::GetWeaponHarvest()))
        {
            for (const uint8_t Weapon : Slot.WeaponPreference)
            {
                if (Weapon == WeaponType)
                {
                    return Preference;
                }
                ++Preference;
            }
            continue;
        }
        if (Type == ItemType)
        {
            return Preference;
        }
        ++Preference;
    }
    return UINT32_MAX;
}

// UFortWorldItem's comparison (11.11 slot 0x7F, 0x186E000), then the rarity as the build's loot check breaks a tie:
// above 0 when Item is the better one.
static int32_t CompareItems(UFortWorldItem* Item, UFortWorldItem* Other)
{
    const auto RatingOf = [](UFortWorldItem* WorldItem)
    {
        static UFunction* const GetRating = UFortItem::StaticClass()->FindFunctionByName(FName(L"GetRating", FNAME_Find));
        Reflection::FParams Params(GetRating);
        return GetRating && Params.Call(reinterpret_cast<UObject*>(WorldItem)) ? Params.Take<int32_t>(L"ReturnValue") : 0;
    };
    const bool bConsumable = static_cast<uint8_t>(DefinitionOf(Item)->ItemType) == static_cast<uint8_t>(EFortItemType::GetConsumable());
    const int32_t Rating = bConsumable ? 0 : RatingOf(Item) - RatingOf(Other);
    return Rating != 0 ? Rating : static_cast<int32_t>(static_cast<uint8_t>(DefinitionOf(Item)->GetRarity())) - static_cast<int32_t>(static_cast<uint8_t>(DefinitionOf(Other)->GetRarity()));
}

static FName AmmoPathOf(const UFortItemDefinition* Definition)
{
    const UFortWeaponItemDefinition* const Weapon = Cast<UFortWeaponItemDefinition>(const_cast<UFortItemDefinition*>(SlotDefinitionOf(Definition)));
    return Weapon ? reinterpret_cast<const FSoftObjectPtr::FSoftObjectPath*>(&Weapon->AmmoData.ToStringReference())->AssetPathName : FName();
}

static uint8_t ItemTypeOf(const UFortItemDefinition* Definition)
{
    return static_cast<uint8_t>(SlotDefinitionOf(Definition)->ItemType);
}

// What goes in a slot: weapons, the consumables among them (11.00's are weapon definitions), the pickaxe and the
// gadgets that equip a weapon; not the building pieces, which are weapon definitions too, nor Impossible Escape's helicopter
// parts: a bot would fight with one, which throws it away.
static bool TakesSlot(const UFortItemDefinition* Definition)
{
    UClass* const WeaponClass = UFortWeaponItemDefinition::StaticClass();
    return Definition && WeaponClass && !IsBuildingPiece(Definition) && !AFortAthenaMutator_Daybreak::IsLevelExitVehiclePart(Definition) && (reinterpret_cast<const UObject*>(Definition)->IsA(WeaponClass) || GadgetWeaponOf(Definition));
}

static void TossAtFeet(AFortPawn* Pawn, const FFortItemEntry& Entry)
{
    UWorld* const World = Pawn ? Pawn->GetWorld() : nullptr;
    const FVector Location = Pawn ? Pawn->GetTransform().GetLocation() : FVector(0.0f, 0.0f, 0.0f);
    if (AFortPickup* const Pickup = World ? AFortPickup::CreatePickup(World, Entry, &Location) : nullptr)
    {
        Pickup->PawnWhoDroppedPickup = Pawn;
        Pickup->TossPickup(Location, Pawn, 0);
    }
}
#endif

int32_t AFortAthenaAIBotController::FindSlotFor(UFortWorldItem* Item, bool bAsLootEvaluator) const
{
#if WITH_SERVER_CODE
    UProperty* const Property = SlotItemsProperty();
    const UFortItemDefinition* const Definition = DefinitionOf(Item);
    if (!Property || !Definition)
    {
        return -1;
    }
    // A picked-up item is judged by the build's own check, the one its loot evaluator asked before the bot went for it.
    // Where Core's rules below disagreed with it (another rating or tie-break), the bot dropped what the evaluator still
    // wanted, went back for the new pickup, and took and dropped it about once a second (12.00, 11.30, 11.40).
    if (bAsLootEvaluator && Natives::AFortAthenaAIBotController_ShouldPickupItem && !IsHarvestingTool(Definition))
    {
        int32_t Slot = -1;
        bool bFlag = false;
        if (!Natives::AFortAthenaAIBotController_ShouldPickupItem(const_cast<AFortAthenaAIBotController*>(this), Item, &Slot, &bFlag))
        {
            return -1;
        }
        if (Slot >= 0 && Slot < Property->ArrayDim)
        {
            return Slot;
        }
    }
    const FFortBotInventoryInfo* const Slots = Property->ContainerPtrToValuePtr<FFortBotInventoryInfo>(this);
    const uint8_t ItemType = ItemTypeOf(Definition);
    const uint8_t WeaponType = WeaponTypeOf(Definition);
    const FName AmmoPath = AmmoPathOf(Definition);
    int32_t FreeSlot = -1;
    int32_t WorseSlot = -1;
    for (int32_t Index = 0; Index < Property->ArrayDim; ++Index)
    {
        const FFortBotInventoryInfo& Slot = Slots[Index];
        if (!Slot.FortItem)
        {
            FreeSlot = FreeSlot < 0 ? Index : FreeSlot;
            continue;
        }
        if (Slot.ItemDefinition == Definition)
        {
            return -1;
        }
        const uint32_t SlotPreference = SlotPreferenceOf(CacheInventoryDigestedSkillSet, Index, Slot.ItemDefinition, Slot.ItemType, Slot.WeaponType);
        const uint32_t Preference = SlotPreferenceOf(CacheInventoryDigestedSkillSet, Index, Definition, ItemType, WeaponType);
        if (Preference < SlotPreference)
        {
            return Index;
        }
        if (Slot.ItemType != ItemType)
        {
            continue;
        }
        const bool bBetter = CompareItems(Item, Slot.FortItem) > 0 && Preference == SlotPreference;
        if (AmmoPath == AmmoPathOf(Slot.ItemDefinition))
        {
            return bBetter ? Index : -1;
        }
        if (bBetter && (WorseSlot < 0 || CompareItems(Slot.FortItem, Slots[WorseSlot].FortItem) < 0))
        {
            WorseSlot = Index;
        }
    }
    return FreeSlot >= 0 ? FreeSlot : WorseSlot;
#else
    return -1;
#endif
}

UFortWorldItem* AFortAthenaAIBotController::PlaceInSlots(UFortWorldItem* Item, bool bAsLootEvaluator)
{
#if WITH_SERVER_CODE
    UProperty* const Property = SlotItemsProperty();
    if (!Property)
    {
        return nullptr;
    }
    FFortBotInventoryInfo* const Slots = Property->ContainerPtrToValuePtr<FFortBotInventoryInfo>(this);
    // Every item that is moved left its slot to one the slot prefers, so this ends; the limit is only a guard.
    for (int32_t Moves = 0; Item && Moves < 32; ++Moves)
    {
        const int32_t Index = FindSlotFor(Item, bAsLootEvaluator);
        if (Index < 0)
        {
            return Item;
        }
        FFortBotInventoryInfo& Slot = Slots[Index];
        UFortWorldItem* const Displaced = Slot.FortItem;
        UFortItemDefinition* const Definition = DefinitionOf(Item);
        Slot.ItemDefinition = Definition;
        Slot.FortItem = Item;
        Slot.ItemType = ItemTypeOf(Definition);
        Slot.WeaponType = WeaponTypeOf(Definition);
        Item = Displaced;
        // No slot's preference names a hero's weapon, so the loot check gives its slot to any gun the slot likes, and the bot
        // threw its powers away for a rifle off the floor (#1247). It moves to a free slot, as SetPowers gives it one.
        for (int32_t Free = Property->ArrayDim - 1; Free > 0 && IsPower(Item); --Free)
        {
            if (!Slots[Free].FortItem)
            {
                Slots[Free].ItemDefinition = DefinitionOf(Item);
                Slots[Free].FortItem = Item;
                Slots[Free].ItemType = ItemTypeOf(DefinitionOf(Item));
                Slots[Free].WeaponType = WeaponTypeOf(DefinitionOf(Item));
                return nullptr;
            }
        }
    }
    return Item;
#else
    return nullptr;
#endif
}

void AFortAthenaAIBotController::UpdateSlotItems()
{
#if WITH_SERVER_CODE
    UProperty* const Property = SlotItemsProperty();
    AFortInventory* const BotInventory = Inventory;
    if (!Property || !BotInventory)
    {
        return;
    }
    FFortBotInventoryInfo* const Slots = Property->ContainerPtrToValuePtr<FFortBotInventoryInfo>(this);
    const TArray<UFortWorldItem*>& Instances = static_cast<FFortItemList&>(BotInventory->Inventory).ItemInstances;
    TArray<UFortWorldItem*> Held;
    for (int32_t Index = 0; Index < Property->ArrayDim; ++Index)
    {
        if (Slots[Index].FortItem && Instances.Contains(Slots[Index].FortItem))
        {
            Held.Add(Slots[Index].FortItem);
        }
        else
        {
            FMemory::Memzero(&Slots[Index], sizeof(FFortBotInventoryInfo));
        }
    }
    for (int32_t Pass = 0; Pass < 2; ++Pass)
    {
        for (UFortWorldItem* Item : Instances)
        {
            const UFortItemDefinition* Definition = DefinitionOf(Item);
            if (TakesSlot(Definition) && IsHarvestingTool(Definition) == (Pass == 0) && !Held.Contains(Item))
            {
                PlaceInSlots(Item);
            }
        }
    }
    static int32_t Logged = 0;
    if (Logged < 12)
    {
        FString Described;
        int32_t Taken = 0;
        for (int32_t Index = 0; Index < Property->ArrayDim; ++Index)
        {
            if (Slots[Index].FortItem)
            {
                ++Taken;
                Described += FString::Printf(L"%s%d: %s (type %d)", Described.IsEmpty() ? L"" : L", ", Index, *reinterpret_cast<UObject*>(Slots[Index].ItemDefinition)->GetName(),
                    static_cast<int32_t>(Slots[Index].WeaponType));
            }
        }
        if (Taken > 2)
        {
            ++Logged;
            UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s's slots: %s"), *GetName(), *Described);
        }
    }
#endif
}

#if WITH_SERVER_CODE
// An item that leaves the bot is forgotten where Epic's code would take it from again, without asking the inventory: the bot
// had it in hand with no item in its inventory (13.00: 23 and 27 of 99 bots, a warmup gun from their landing on).
// AIEvaluator_Global_DesiredWeapon keeps the weapon item the attack evaluator picked last (13.00 CL-13649278 0x1C9A7F0, which
// writes it again at its next pick); UFortAthenaBTService_ManageWeapon equips it as soon as its branch of the tree starts
// (OnBecomeRelevant 0x1C8EE40 -> 0x1C8DD60 -> the controller's EquipWeapon 0x1A805B0), which makes a new weapon actor.
// PendingEquipWeapon keeps the one to take back after building (ReleaseBuildTool 0x1A96D90). The pawn's CurrentWeaponList
// keeps the actors, held or not (EquipDefaultWeapon 0x2750190 equips its first).
static void ForgetItem(AFortAthenaAIBotController* Bot, AFortPawn* BotPawn, UFortWorldItem* Item)
{
    static const FName DesiredWeaponKey(L"AIEvaluator_Global_DesiredWeapon");
    static UProperty* const PendingEquipWeapon = AFortAthenaAIBotController::StaticClass()->FindPropertyByName(FName(L"PendingEquipWeapon", FNAME_Find));
    UObject* const ItemObject = reinterpret_cast<UObject*>(Item);
    UObject* const Blackboard = BlackboardOf(reinterpret_cast<AActor*>(Bot));
    if (BlackboardObject(Blackboard, DesiredWeaponKey) == ItemObject)
    {
        SetBlackboardObject(Blackboard, DesiredWeaponKey, nullptr);
    }
    UObject** const Pending = PendingEquipWeapon ? PendingEquipWeapon->ContainerPtrToValuePtr<UObject*>(Bot) : nullptr;
    if (Pending && *Pending == ItemObject)
    {
        *Pending = nullptr;
    }
    const FGuid ItemGuid = static_cast<FFortItemEntry&>(Item->ItemEntry).ItemGuid;
    TArray<AFortWeapon*> WeaponsOfItem;
    for (AFortWeapon* Weapon : static_cast<TArray<AFortWeapon*>&>(BotPawn->CurrentWeaponList))
    {
        if (Weapon && static_cast<FGuid>(Weapon->ItemEntryGuid) == ItemGuid)
        {
            WeaponsOfItem.AddUnique(Weapon);
        }
    }
    AFortWeapon* const Held = BotPawn->CurrentWeapon;
    if (Held && static_cast<FGuid>(Held->ItemEntryGuid) == ItemGuid)
    {
        WeaponsOfItem.AddUnique(Held);
    }
    for (AFortWeapon* Weapon : WeaponsOfItem)
    {
        BotPawn->RemoveAbilityWeapon(Weapon);
    }
}
#endif

void AFortAthenaAIBotController::ResetInventory()
{
#if WITH_SERVER_CODE
    AFortInventory* const BotInventory = Inventory;
    AFortPawn* const BotPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Pawn)));
    if (Role != ROLE_Authority || !BotInventory || !BotPawn)
    {
        return;
    }
    const TArray<UFortItemDefinition*>* const GivenItems = GivenItemsOfBots.Find(TWeakObjectPtr<AFortAthenaAIBotController>(this));
    UFortWorldItem* Pickaxe = nullptr;
    TArray<UFortWorldItem*> WarmupItems;
    for (UFortWorldItem* Item : static_cast<FFortItemList&>(BotInventory->Inventory).ItemInstances)
    {
        UFortItemDefinition* const Definition = DefinitionOf(Item);
        if (IsHarvestingTool(Definition))
        {
            Pickaxe = Pickaxe ? Pickaxe : Item;
        }
        else if (Item && !IsBuildingPiece(Definition) && !(GivenItems && GivenItems->Contains(Definition)))
        {
            WarmupItems.Add(Item);
        }
    }
    // The pickaxe first, so no other warmup weapon is equipped as the held one goes.
    if (UFortWeaponItemDefinition* const PickaxeWeapon = Cast<UFortWeaponItemDefinition>(DefinitionOf(Pickaxe)))
    {
        BotPawn->EquipWeaponDefinition(PickaxeWeapon, static_cast<FFortItemEntry&>(Pickaxe->ItemEntry).ItemGuid);
    }
    for (UFortWorldItem* Item : WarmupItems)
    {
        ForgetItem(this, BotPawn, Item);
        BotInventory->RemoveWorldItem(Item);
    }
    UpdateSlotItems();
    static int32_t Logged = 0;
    if (WarmupItems.Num() > 0 && Logged < 12)
    {
        ++Logged;
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s leaves %d warmup item(s) behind"), *GetName(), WarmupItems.Num());
    }
#endif
}

void AFortAthenaAIBotController::SwapGrantedItems(const TArray<UFortWeaponItemDefinition*>& RemovedItems, const TArray<UFortWeaponItemDefinition*>& GivenItems, bool bEquip)
{
#if WITH_SERVER_CODE
    AFortInventory* const BotInventory = Inventory;
    AFortPawn* const BotPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Pawn)));
    if (Role != ROLE_Authority || !BotInventory)
    {
        return;
    }
    TArray<UFortWorldItem*> Leaving;
    for (UFortWorldItem* Item : static_cast<FFortItemList&>(BotInventory->Inventory).ItemInstances)
    {
        UFortWeaponItemDefinition* const Definition = Cast<UFortWeaponItemDefinition>(DefinitionOf(Item));
        if (Definition && RemovedItems.Contains(Definition))
        {
            Leaving.Add(Item);
        }
    }
    for (UFortWorldItem* Item : Leaving)
    {
        if (BotPawn)
        {
            ForgetItem(this, BotPawn, Item);
        }
        BotInventory->RemoveWorldItem(Item);
    }
    TArray<UFortItemDefinition*>* const ItemsOfBot = GivenItemsOfBots.Find(TWeakObjectPtr<AFortAthenaAIBotController>(this));
    for (int32_t Index = 0; ItemsOfBot && Index < RemovedItems.Num(); ++Index)
    {
        ItemsOfBot->RemoveSingle(RemovedItems[Index]);
    }
    for (int32_t Index = 0; ItemsOfBot && Index < GivenItems.Num(); ++Index)
    {
        ItemsOfBot->AddUnique(GivenItems[Index]);
    }
    UFortWeaponItemDefinition* FirstGiven = nullptr;
    FGuid FirstGivenGuid;
    for (UFortWeaponItemDefinition* Definition : GivenItems)
    {
        UFortWorldItem* const WorldItem = Definition ? Cast<UFortWorldItem>(static_cast<UFortWorldItemDefinition*>(Definition)->CreateTemporaryItemInstanceBP(1, -1)) : nullptr;
        if (!WorldItem)
        {
            continue;
        }
        FFortItemEntry& Entry = WorldItem->ItemEntry;
        Entry.LoadFullClip();
        BotInventory->AddWorldItem(WorldItem);
        if (!FirstGiven)
        {
            FirstGiven = Definition;
            FirstGivenGuid = Entry.ItemGuid;
        }
    }
    UpdateSlotItems();
    // The tree's weapon service (UFortAthenaBTService_ManageWeapon) picks again from the slots; the new tier's weapon is
    // in hand at once, as a player's given weapon is.
    if (bEquip && BotPawn && FirstGiven)
    {
        BotPawn->EquipWeaponDefinition(FirstGiven, FirstGivenGuid);
    }
#endif
}

void AFortAthenaAIBotController::ReplacePickaxe(UFortWeaponItemDefinition* GadgetWeapon)
{
#if WITH_SERVER_CODE
    AFortInventory* const BotInventory = HasInventory() ? static_cast<AFortInventory*>(Inventory) : nullptr;
    AFortPawn* const BotPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Pawn)));
    if (!GadgetWeapon || !BotInventory || !BotPawn)
    {
        return;
    }
    UFortWorldItem* GadgetItem = nullptr;
    TArray<UFortWeaponItemDefinition*> Pickaxes;
    for (UFortWorldItem* Item : static_cast<FFortItemList&>(BotInventory->Inventory).ItemInstances)
    {
        UFortItemDefinition* const Definition = DefinitionOf(Item);
        if (GadgetWeaponOf(Definition) == GadgetWeapon)
        {
            GadgetItem = Item;
        }
        else if (UFortWeaponItemDefinition* const Pickaxe = IsHarvestingTool(Definition) ? Cast<UFortWeaponItemDefinition>(Definition) : nullptr)
        {
            Pickaxes.AddUnique(Pickaxe);
        }
    }
    if (!GadgetItem)
    {
        UE_LOG(LogAthenaBots, Warning, TEXT("Phoebe: %s has no gadget for %s and keeps its pickaxe"), *GetName(), *reinterpret_cast<UObject*>(GadgetWeapon)->GetName());
        return;
    }
    // In hand first, as in ResetInventory.
    AFortWeapon* const Equipped = BotPawn->EquipWeaponDefinition(GadgetWeapon, static_cast<FFortItemEntry&>(GadgetItem->ItemEntry).ItemGuid);
    SwapGrantedItems(Pickaxes, TArray<UFortWeaponItemDefinition*>(), false);
    static int32_t Logged = 0;
    if (Logged < 12)
    {
        ++Logged;
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s gives up %d pickaxe(s) for %s, %s in hand"), *GetName(), Pickaxes.Num(), *reinterpret_cast<UObject*>(GadgetWeapon)->GetName(),
            *GetNameSafe(reinterpret_cast<UObject*>(Equipped)));
    }
#endif
}

void AFortAthenaAIBotController::SetCanBeRespawnedOnDeath(bool bInCanBeRespawnedOnDeath)
{
    if (Member_bCanBeRespawnedOnDeath.IsAvailable())
    {
        bCanBeRespawnedOnDeath = bInCanBeRespawnedOnDeath;
        return;
    }
#if WITH_SERVER_CODE
    // From 15.10 it is no reflected member: the lowest bit of the byte that holds bIsAnAthenaGameParticipant (15.30 +0x478).
    // The build sets it with each configure (15.30 0x1E06A00) and only SetRespawnAfterDeathTimer (0x1E10C50) and the death
    // handler's own question (0x1E00210) read it.
    UClass* const BotClass = StaticClass();
    UClass* const BotSuperClass = BotClass ? BotClass->GetSuperClass() : nullptr;
    if (!BotSuperClass || !Member_bIsAnAthenaGameParticipant.IsAvailable())
    {
        return;
    }
    Finder::ResolveBotRespawnAfterDeathTimerLive(BotSuperClass->GetPropertiesSize(), BotClass->GetPropertiesSize());
    const ptrdiff_t Offset = Natives::AFortAthenaAIBotController_bCanBeRespawnedOnDeath;
    if (Offset > 0 && Offset == Member_bIsAnAthenaGameParticipant.GetOffsetChecked() && Member_bIsAnAthenaGameParticipant.GetByteMask() != 0x01)
    {
        uint8_t& Flags = *(reinterpret_cast<uint8_t*>(this) + Offset);
        Flags = static_cast<uint8_t>((Flags & ~0x01) | (bInCanBeRespawnedOnDeath ? 0x01 : 0x00));
    }
#endif
}

void AFortAthenaAIBotController::RemoveItemsOfTypes(const TArray<EFortItemType>& ItemTypes)
{
#if WITH_SERVER_CODE
    AFortInventory* const BotInventory = HasInventory() ? static_cast<AFortInventory*>(Inventory) : nullptr;
    AFortPawn* const BotPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Pawn)));
    if (Role != ROLE_Authority || !BotInventory)
    {
        return;
    }
    UFortWorldItem* Pickaxe = nullptr;
    TArray<UFortWorldItem*> Leaving;
    for (UFortWorldItem* Item : static_cast<FFortItemList&>(BotInventory->Inventory).ItemInstances)
    {
        UFortItemDefinition* const Definition = DefinitionOf(Item);
        if (IsHarvestingTool(Definition))
        {
            Pickaxe = Pickaxe ? Pickaxe : Item;
        }
        else if (Definition && ItemTypes.Contains(Definition->ItemType))
        {
            Leaving.Add(Item);
        }
    }
    // The pickaxe first, as in ResetInventory.
    if (UFortWeaponItemDefinition* const PickaxeWeapon = BotPawn && Leaving.Num() > 0 ? Cast<UFortWeaponItemDefinition>(DefinitionOf(Pickaxe)) : nullptr)
    {
        BotPawn->EquipWeaponDefinition(PickaxeWeapon, static_cast<FFortItemEntry&>(Pickaxe->ItemEntry).ItemGuid);
    }
    for (UFortWorldItem* Item : Leaving)
    {
        if (BotPawn)
        {
            ForgetItem(this, BotPawn, Item);
        }
        BotInventory->RemoveWorldItem(Item);
    }
    UpdateSlotItems();
#endif
}

#if WITH_SERVER_CODE
// A superpower of a bot: its gadget, the item (none for a hero's jump) and its ability set's handle. Weak pointers: the gadget
// names its ability set softly, and nothing here keeps either from the garbage collector.
struct FBotPower
{
    TWeakObjectPtr<UFortGadgetItemDefinition> Gadget;
    FGuid ItemGuid;
    TWeakObjectPtr<UFortAbilitySet> AbilitySet;
    TArray<uint8_t> Handle;
};
struct FBotPowers
{
    TArray<FBotPower> Powers;
    // The hero's weapon is a melee weapon.
    bool bMelee = false;
    // RunIntoStormShield has stopped the bot's tree.
    bool bRunsIntoShield = false;
    // RunToObjective has.
    bool bRunsToObjective = false;
    // Its last leg: where the bot stood, and how long it was.
    FVector RunFrom;
    float RunLeg = 0.0f;
    // Marvel Takeover's: the capture point it goes for.
    TWeakObjectPtr<AHydrogenObjectiveActor> CapturePoint;
    FTimerHandle UseTimerHandle;
};
static TMap<TWeakObjectPtr<AFortAthenaAIBotController>, FBotPowers> PowersOfBots;

static FBotPowers& PowersOf(AFortAthenaAIBotController* Bot)
{
    for (auto It = PowersOfBots.CreateIterator(); It; ++It)
    {
        if (!It.Key().IsValid())
        {
            It.RemoveCurrent();
        }
    }
    return PowersOfBots.FindOrAdd(TWeakObjectPtr<AFortAthenaAIBotController>(Bot));
}
#endif

bool AFortAthenaAIBotController::IsPower(const UFortWorldItem* Item) const
{
#if WITH_SERVER_CODE
    const FBotPowers* const Held = Item ? PowersOfBots.Find(TWeakObjectPtr<AFortAthenaAIBotController>(const_cast<AFortAthenaAIBotController*>(this))) : nullptr;
    const FGuid ItemGuid = Held ? static_cast<const FFortItemEntry&>(Item->ItemEntry).ItemGuid : FGuid();
    return Held && ItemGuid.IsValid() && Held->Powers.ContainsByPredicate([&ItemGuid](const FBotPower& Power) { return Power.ItemGuid == ItemGuid; });
#else
    return false;
#endif
}

void AFortAthenaAIBotController::GiveMissingWeapon(UFortWeaponItemDefinition* Weapon)
{
#if WITH_SERVER_CODE
    AFortInventory* const BotInventory = HasInventory() ? static_cast<AFortInventory*>(Inventory) : nullptr;
    if (!Weapon || !BotInventory)
    {
        return;
    }
    for (UFortWorldItem* Item : static_cast<FFortItemList&>(BotInventory->Inventory).ItemInstances)
    {
        if (DefinitionOf(Item) == Weapon)
        {
            return;
        }
    }
    TArray<UFortWeaponItemDefinition*> Given;
    Given.Add(Weapon);
    SwapGrantedItems(TArray<UFortWeaponItemDefinition*>(), Given);
#endif
}

void AFortAthenaAIBotController::GivePlaylistLoadout(bool bInitialSpawn)
{
#if WITH_SERVER_CODE
    // Best guess: the mutator's answer to GetStartingItems (13.40 0x2064640) takes an AFortPlayerControllerAthena, and nothing
    // left in the build gives a bot a loadout.
    UWorld* const World = GetWorld();
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    AFortAthenaMutator_InventoryOverride* const Mutator = GameState && HasInventory() ? AFortAthenaMutator_InventoryOverride::GetActiveLoadoutMutator(GameState) : nullptr;
    AFortInventory* const BotInventory = Inventory;
    AFortPlayerStateAthena* const BotPlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    if (!Mutator || !BotInventory || !BotPlayerState || (!IsAnAthenaGameParticipant() && Mutator->RunsForAthenaGameParticipantsOnly()))
    {
        return;
    }
    if (Mutator->GivesPowers())
    {
        // Standoff's one hero is for the whole match; a new pawn needs the abilities again.
        const FBotPowers* const Held = AFortAthenaMutator_InventoryOverride::GetHighTowerLoadouts(Mutator) ? nullptr : PowersOfBots.Find(TWeakObjectPtr<AFortAthenaAIBotController>(this));
        TArray<UFortGadgetItemDefinition*> Gadgets;
        for (int32_t Index = 0; Held && Index < Held->Powers.Num(); ++Index)
        {
            if (Held->Powers[Index].ItemGuid.IsValid())
            {
                if (UFortGadgetItemDefinition* const Gadget = Held->Powers[Index].Gadget.Get())
                {
                    Gadgets.Add(Gadget);
                }
            }
        }
        SetPowers(Gadgets.Num() > 0 ? Gadgets : Mutator->GetPowersForBot(this));
        return;
    }
    const int32_t LoadoutIndex = Mutator->GetLoadoutIndexForBot(bInitialSpawn, static_cast<uint8_t>(BotPlayerState->TeamIndex), GameState);
    if (LoadoutIndex < 0)
    {
        return;
    }
    const TArray<UFortWeaponItemDefinition*> Weapons = Mutator->GetLoadoutWeapons(LoadoutIndex);
    TArray<UFortWeaponItemDefinition*> Removed;
    for (int32_t Index = 0; Index < Mutator->InventoryLoadouts.Num(); ++Index)
    {
        for (UFortWeaponItemDefinition* Weapon : Mutator->GetLoadoutWeapons(Index))
        {
            if (!Weapons.Contains(Weapon))
            {
                Removed.AddUnique(Weapon);
            }
        }
    }
    TArray<UFortWeaponItemDefinition*> Given = Weapons;
    for (UFortWorldItem* Item : static_cast<FFortItemList&>(BotInventory->Inventory).ItemInstances)
    {
        if (UFortWeaponItemDefinition* const Held = Cast<UFortWeaponItemDefinition>(DefinitionOf(Item)))
        {
            Given.RemoveSingle(Held);
        }
    }
    SwapGrantedItems(Removed, Given);
    // The loadout's ammo, topped up to what it lists: a bot fires what its skill has no infinite ammo for out of its items.
    TArray<int32_t> Counts;
    const TArray<UFortAmmoItemDefinition*> Ammo = Mutator->GetLoadoutAmmo(LoadoutIndex, Counts);
    UClass* const OwnerInterface = UFortInventoryOwnerInterface::StaticClass();
    IFortInventoryOwnerInterface* const InventoryOwner = Ammo.Num() > 0 && OwnerInterface && Natives::UObject_GetInterfaceAddress
        ? static_cast<IFortInventoryOwnerInterface*>(Natives::UObject_GetInterfaceAddress(reinterpret_cast<UObject*>(this), OwnerInterface)) : nullptr;
    for (int32_t Index = 0; InventoryOwner && Index < Ammo.Num(); ++Index)
    {
        int32_t Held = 0;
        for (UFortWorldItem* Item : static_cast<FFortItemList&>(BotInventory->Inventory).ItemInstances)
        {
            Held += DefinitionOf(Item) == Ammo[Index] ? static_cast<int32_t>(static_cast<FFortItemEntry&>(Item->ItemEntry).Count) : 0;
        }
        UFortKismetLibrary::GiveItemToInventoryOwner(TScriptInterface<IFortInventoryOwnerInterface>(reinterpret_cast<UObject*>(this), InventoryOwner), Ammo[Index], Counts[Index] - Held, false);
    }
    static int32_t Logged = 0;
    if (Given.Num() > 0 && Logged < 12)
    {
        ++Logged;
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s takes %d weapons of the playlist's loadout %d"), *GetName(), Given.Num(), LoadoutIndex);
    }
#endif
}

#if WITH_SERVER_CODE
static void RemovePowerAbilitySet(FBotPower& Power)
{
    if (Power.Handle.Num() > 0)
    {
        UFortKismetLibrary::UnequipFortAbilitySet(*reinterpret_cast<FFortAbilitySetHandle*>(Power.Handle.GetData()));
        FFortAbilitySetHandle::StaticStruct()->DestroyStruct(Power.Handle.GetData());
        Power.Handle.Reset();
    }
}

// Again with each pawn: the passive abilities of a set need the pawn the bot has now.
static void ApplyPowerAbilitySet(AFortPlayerStateAthena* PlayerState, FBotPower& Power, UObject* Item)
{
    RemovePowerAbilitySet(Power);
    UScriptStruct* const HandleStruct = FFortAbilitySetHandle::StaticStruct();
    static UClass* const InterfaceClass = FindObject<UClass>(nullptr, L"/Script/GameplayAbilities.AbilitySystemInterface");
    void* const Interface = InterfaceClass && Natives::UObject_GetInterfaceAddress ? Natives::UObject_GetInterfaceAddress(reinterpret_cast<UObject*>(PlayerState), InterfaceClass) : nullptr;
    UFortAbilitySet* const AbilitySet = Power.AbilitySet.Get();
    if (!AbilitySet || !HandleStruct || !Interface || !UFortKismetLibrary::FindStaticFunction_EquipFortAbilitySet())
    {
        return;
    }
    Power.Handle.AddZeroed(HandleStruct->GetStructureSize());
    HandleStruct->InitializeStruct(Power.Handle.GetData());
    UFortKismetLibrary::EquipFortAbilitySet(TScriptInterface<IAbilitySystemInterface>(reinterpret_cast<UObject*>(PlayerState), static_cast<IAbilitySystemInterface*>(Interface)), AbilitySet, Item,
        *reinterpret_cast<FFortAbilitySetHandle*>(Power.Handle.GetData()));
}

static UFortAbilitySet* AbilitySetOf(UFortGadgetItemDefinition* Gadget)
{
    return Gadget && UFortGadgetItemDefinition::HasAbilitySet() ? static_cast<const TAssetPtr<UFortAbilitySet>&>(Gadget->AbilitySet).LoadSynchronous() : nullptr;
}
#endif

#if WITH_SERVER_CODE
// The bot's weapon pick scores a slot by the first EquipWeaponInfo whose TagQuery the weapon's tags match, and by 0 without one
// (UFortAthenaAIBotInventoryDigestedSkillSet::GetWeaponEffectiveness, 14.20 0x1F338D0, which logs an error each time). Epic
// added the repulsors and the chain lightning to them, not She-Hulk's fists and Wolverine's claws, whose only weapon tag is
// Weapon.Melee. The pickaxe's rule in the bot's own copy takes any melee weapon then (a query matches a tag's children too).
static void LetPickaxeRuleTakeMeleeWeapons(AFortAthenaAIBotController* Bot, const UFortWeaponItemDefinition* Weapon)
{
    static UClass* const SkillSetClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotInventoryDigestedSkillSet");
    static UProperty* const ListProperty = SkillSetClass ? SkillSetClass->FindPropertyByName(FName(L"EquipWeaponInfo", FNAME_Find)) : nullptr;
    static UProperty* const Element = ListProperty && ListProperty->GetClass()->HasAnyCastFlag(CASTCLASS_UArrayProperty) ? static_cast<UArrayProperty*>(ListProperty)->Inner : nullptr;
    static UScriptStruct* const InfoStruct = Element && Element->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty) ? static_cast<UStructProperty*>(Element)->Struct : nullptr;
    static UProperty* const QueryProperty = InfoStruct ? InfoStruct->FindPropertyByName(FName(L"TagQuery", FNAME_Find)) : nullptr;
    static const bool bTagQuery = QueryProperty && QueryProperty->GetSize() == sizeof(FGameplayTagQuery);
    UObject* const SkillSet = bTagQuery ? static_cast<UObject*>(Bot->CacheInventoryDigestedSkillSet) : nullptr;
    // Without skill sets of its own the bot reads the class default object, which every bot shares.
    if (!SkillSet || !Weapon || !SkillSet->IsA(SkillSetClass) || SkillSet->HasAnyFlags(RF_ClassDefaultObject))
    {
        return;
    }
    const FGameplayTag Pickaxe{ FName(L"Weapon.Melee.Impact.Pickaxe", FNAME_Find) };
    const FGameplayTag Melee{ FName(L"Weapon.Melee", FNAME_Find) };
    if (!static_cast<const FGameplayTagContainer&>(Weapon->GameplayTags).HasTag(Melee))
    {
        return;
    }
    FScriptArray& Infos = *ListProperty->ContainerPtrToValuePtr<FScriptArray>(SkillSet);
    for (int32_t Index = 0; Index < Infos.Num(); ++Index)
    {
        uint8_t* const Info = static_cast<uint8_t*>(Infos.GetData()) + static_cast<size_t>(Index) * InfoStruct->GetStructureSize();
        for (FGameplayTag& Tag : QueryProperty->ContainerPtrToValuePtr<FGameplayTagQuery>(Info)->TagDictionary)
        {
            if (Tag == Pickaxe)
            {
                Tag = Melee;
            }
        }
    }
}
#endif

void AFortAthenaAIBotController::SetPowers(const TArray<UFortGadgetItemDefinition*>& Gadgets)
{
#if WITH_SERVER_CODE
    AFortInventory* const BotInventory = HasInventory() ? static_cast<AFortInventory*>(Inventory) : nullptr;
    AFortPawn* const BotPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Pawn)));
    AFortPlayerStateAthena* const BotPlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    UProperty* const SlotProperty = SlotItemsProperty();
    if (Role != ROLE_Authority || !BotInventory || !BotPawn || !BotPlayerState || !SlotProperty)
    {
        return;
    }
    const TWeakObjectPtr<AFortAthenaAIBotController> WeakThis(this);
    FBotPowers& Held = PowersOf(this);
    TArray<UFortItemDefinition*>* const ItemsOfBot = GivenItemsOfBots.Find(WeakThis);

    // The last hero's.
    for (int32_t Index = Held.Powers.Num() - 1; Index >= 0; --Index)
    {
        FBotPower& Power = Held.Powers[Index];
        UFortGadgetItemDefinition* const OldGadget = Power.Gadget.Get();
        if (Power.ItemGuid.IsValid() && OldGadget && Gadgets.Contains(OldGadget))
        {
            continue;
        }
        RemovePowerAbilitySet(Power);
        if (UFortWorldItem* const Item = Power.ItemGuid.IsValid() ? BotInventory->FindWorldItem(Power.ItemGuid) : nullptr)
        {
            ForgetItem(this, BotPawn, Item);
            BotInventory->RemoveWorldItem(Item);
        }
        if (ItemsOfBot)
        {
            ItemsOfBot->RemoveSingle(OldGadget);
        }
        Held.Powers.RemoveAt(Index);
    }
    Held.bMelee = false;

    // Marvel Knockout's playlist has no pickaxe for its players (bRequirePickaxeInStartingInventory): its bots fight with their
    // powers alone too, once they have a hero's weapon.
    const bool bOnlyPowers = !AFortPlayerControllerAthena::PlaylistRequiresPickaxe(GetWorld());
    UFortWeaponItemDefinition* HeroWeapon = nullptr;
    FGuid HeroWeaponGuid;
    TArray<UFortGadgetItemDefinition*> Jumps;
    for (UFortGadgetItemDefinition* const Gadget : Gadgets)
    {
        int32_t Index = Held.Powers.IndexOfByPredicate([Gadget](const FBotPower& Power) { return Power.Gadget.Get() == Gadget; });
        UFortWorldItem* Item = Index >= 0 ? BotInventory->FindWorldItem(Held.Powers[Index].ItemGuid) : nullptr;
        if (!Item)
        {
            Item = Cast<UFortWorldItem>(static_cast<UFortWorldItemDefinition*>(Gadget)->CreateTemporaryItemInstanceBP(1, -1));
            if (!Item)
            {
                continue;
            }
            BotInventory->AddWorldItem(Item);
            Index = Index >= 0 ? Index : Held.Powers.AddDefaulted();
            Held.Powers[Index].Gadget = Gadget;
            Held.Powers[Index].ItemGuid = static_cast<FFortItemEntry&>(Item->ItemEntry).ItemGuid;
            if (ItemsOfBot)
            {
                ItemsOfBot->AddUnique(Gadget);
            }
        }
        FBotPower& Power = Held.Powers[Index];
        UFortAbilitySet* const AbilitySet = AbilitySetOf(Gadget);
        Power.AbilitySet = AbilitySet;
        ApplyPowerAbilitySet(BotPlayerState, Power, reinterpret_cast<UObject*>(Item));
        if (AbilitySet && UFortAbilitySet::HasAbilitiesActivatedByInput())
        {
            for (UFortWorldItemDefinition* const Additional : static_cast<const TArray<UFortWorldItemDefinition*>&>(AbilitySet->AdditionalItemsToAdd))
            {
                if (UFortGadgetItemDefinition* const Jump = Cast<UFortGadgetItemDefinition>(reinterpret_cast<UObject*>(Additional)))
                {
                    Jumps.AddUnique(Jump);
                }
            }
        }
        UFortWeaponItemDefinition* const Weapon = Cast<UFortWeaponItemDefinition>(const_cast<UFortItemDefinition*>(GadgetWeaponOf(Gadget)));
        if (!Weapon)
        {
            continue;
        }
        HeroWeapon = Weapon;
        HeroWeaponGuid = Power.ItemGuid;
        Held.bMelee = IsHarvestingTool(Weapon);
        // A slot of its own beside the pickaxe's: by the slots' rules (FindSlotFor) She-Hulk's fists and Wolverine's claws
        // would only replace the pickaxe or stay out. Beside a pickaxe they get no rule for the weapon pick (14.10 0x1CB3460): with
        // one, bots held them but no kill came from them on 14.30, 13 against 20 and 3 against 17 without it. With no pickaxe
        // they do: 164 of 224 deaths by the fists and 67 of 79 by the claws in a round of 14.60's Knockout.
        FFortBotInventoryInfo* const Slots = SlotProperty->ContainerPtrToValuePtr<FFortBotInventoryInfo>(this);
        int32_t Slot = -1;
        if (Held.bMelee && bOnlyPowers)
        {
            // The pickaxe's own slot, as the pickaxe goes.
            for (int32_t Other = 1; Other < SlotProperty->ArrayDim; ++Other)
            {
                if (Slots[Other].FortItem == Item)
                {
                    FMemory::Memzero(&Slots[Other], sizeof(FFortBotInventoryInfo));
                }
            }
            Slot = 0;
            LetPickaxeRuleTakeMeleeWeapons(this, Weapon);
        }
        for (int32_t Other = SlotProperty->ArrayDim - 1; Other > 0 && Slot != 0; --Other)
        {
            if (Slots[Other].FortItem == Item)
            {
                Slot = Other;
                break;
            }
            Slot = !Slots[Other].FortItem || !static_cast<FFortItemList&>(BotInventory->Inventory).ItemInstances.Contains(Slots[Other].FortItem) ? Other : Slot;
        }
        if (Slot >= 0)
        {
            Slots[Slot].ItemDefinition = Gadget;
            Slots[Slot].FortItem = Item;
            Slots[Slot].ItemType = ItemTypeOf(Gadget);
            Slots[Slot].WeaponType = WeaponTypeOf(Gadget);
        }
    }
    // A hero's jump comes with their weapon's ability set, as an item that would give a player its abilities.
    for (UFortGadgetItemDefinition* const Jump : Jumps)
    {
        FBotPower& Power = Held.Powers[Held.Powers.AddDefaulted()];
        Power.Gadget = Jump;
        Power.AbilitySet = AbilitySetOf(Jump);
        ApplyPowerAbilitySet(BotPlayerState, Power, nullptr);
    }
    UpdateSlotItems();
    if (HeroWeapon)
    {
        BotPawn->EquipWeaponDefinition(HeroWeapon, HeroWeaponGuid);
        // The last hero's weapon went without its unequip: Iron Man's gauntlets stayed on the hands with Wolverine's claws (#1247).
        BotPlayerState->RemoveStaleWeaponCharacterParts(Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(BotPawn)));
        BotPlayerState->ApplyHeldWeaponCharacterParts(Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(BotPawn)));
        if (bOnlyPowers)
        {
            TArray<UFortWeaponItemDefinition*> Others;
            for (UFortWorldItem* Item : static_cast<FFortItemList&>(BotInventory->Inventory).ItemInstances)
            {
                UFortWeaponItemDefinition* const Other = Cast<UFortWeaponItemDefinition>(DefinitionOf(Item));
                if (Other && (IsHarvestingTool(Other) || Other->ItemType == EFortItemType::GetWeaponRanged()))
                {
                    Others.AddUnique(Other);
                }
            }
            SwapGrantedItems(Others, TArray<UFortWeaponItemDefinition*>(), false);
        }
    }
    // Epic's bots know Iron Man's repulsors and Doctor Doom's lightning (phoebe.weapon.ranged.hightower.*), not the two melee
    // heroes' weapons: their MeleeAttack evaluator only goes for a target within 1.5 m that holds no ranged weapon. With one
    // of those the bot goes for any target it knows of.
    UObject* const SkillSet = CacheAttackingSkillSet;
    if (SkillSet && UFortAthenaAIBotAttackingDigestedSkillSet::IsAvailable() && SkillSet->IsA(UFortAthenaAIBotAttackingDigestedSkillSet::StaticClass()) && !SkillSet->IsTemplate())
    {
        // What each skill set shipped with, for the bot's next hero.
        struct FShippedMelee
        {
            float DistanceSq = 0.0f;
            bool bOnlyUnarmed = false;
        };
        static TMap<TWeakObjectPtr<UObject>, FShippedMelee> ShippedMelees;
        auto* const Attacking = reinterpret_cast<UFortAthenaAIBotAttackingDigestedSkillSet*>(SkillSet);
        const TWeakObjectPtr<UObject> WeakSkillSet(SkillSet);
        if (!ShippedMelees.Contains(WeakSkillSet))
        {
            FShippedMelee Shipped;
            Shipped.DistanceSq = Attacking->MaxDistanceToEngageMeleeSq;
            Shipped.bOnlyUnarmed = Attacking->bOnlyEngageMeleeAgainstThreatThatHasNoRangeWeapon;
            ShippedMelees.Add(WeakSkillSet, Shipped);
        }
        const FShippedMelee Shipped = *ShippedMelees.Find(WeakSkillSet);
        Attacking->MaxDistanceToEngageMeleeSq = Held.bMelee ? FMath::Square(20000.0f) : Shipped.DistanceSq;
        Attacking->bOnlyEngageMeleeAgainstThreatThatHasNoRangeWeapon = Held.bMelee ? false : Shipped.bOnlyUnarmed;
    }
    // The powers without a weapon are a player's inputs (AbilitiesActivatedByInput), which Epic's bots never had: no evaluator or
    // task of BT_Phoebe activates one. Each bot looks for a use at its own pace.
    if (UWorld* const World = GetWorld(); World && Held.Powers.Num() > 0 && UFortAbilitySet::HasAbilitiesActivatedByInput())
    {
        World->GetTimerManager().SetTimer(Held.UseTimerHandle, FTimerDelegate::CreateUObject(this, &AFortAthenaAIBotController::UsePowers), 1.5f + FMath::FRand(), true);
    }
    static int32_t Logged = 0;
    if (Logged < 24)
    {
        ++Logged;
        FString Names;
        for (const FBotPower& Power : Held.Powers)
        {
            Names += FString::Printf(L"%s%s%s", Names.IsEmpty() ? L"" : L", ", *GetNameSafe(reinterpret_cast<UObject*>(Power.Gadget.Get())), Power.Handle.Num() > 0 ? L"" : L" (no ability set)");
        }
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s has the powers %s; %s in hand"), *GetName(), *Names, *GetNameSafe(reinterpret_cast<UObject*>(HeroWeapon)));
    }
#endif
}

void AFortAthenaAIBotController::SetSkydiveDestination(const FVector& Spot)
{
#if WITH_SERVER_CODE
    static const FName HasEverJumpedKey(L"AIEvaluator_Global_HasEverJumpedFromBusKey");
    static const FName HasEverJumpedAndLandedKey(L"AIEvaluator_Global_HasEverJumpedFromBusAndLandedKey");
    AActor* const Self = reinterpret_cast<AActor*>(this);
    // As PrepareRestartInAir does: the evaluator leaves a bot alone that has skydived before.
    AFortPlayerStateZone* const State = Cast<AFortPlayerStateZone>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    if (State && AFortPlayerStateZone::HasEverSkydivedFromBus())
    {
        State->bHasEverSkydivedFromBus = false;
    }
    if (State && AFortPlayerStateZone::HasEverSkydivedFromBusAndLanded())
    {
        State->bHasEverSkydivedFromBusAndLanded = false;
    }
    UObject* const Blackboard = BlackboardOf(Self);
    SetBlackboardBool(Blackboard, HasEverJumpedKey, false);
    SetBlackboardBool(Blackboard, HasEverJumpedAndLandedKey, false);
    // A running tree goes on: stopped and started again in the air (a respawn), it fell to a place of its own, in two of three
    // falls outside the storm shield.
    if (!IsBrainRunning(Self) && static_cast<APawn*>(Pawn))
    {
        RunBehaviorTree(nullptr);
    }
    SetBlackboardVector(Self, JumpOffBusDestinationKey(), Spot);
    BindBotPawnLanded();
#endif
}

void AFortAthenaAIBotController::SkydiveIntoStormShield(const AFortAthenaMutator_Cobalt* Knockout)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* const BotPlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    const AAthenaCobaltStormShield* const Shield = Knockout && BotPlayerState ? Knockout->GetStormShieldForTeam(static_cast<uint8_t>(BotPlayerState->TeamIndex)) : nullptr;
    if (!Shield)
    {
        return;
    }
    // The last fight's move goes on in the air and steers the fall away from its destination.
    StopMovement();
    // Toward where the shield closes in to, as the enemies do, but no further than half its radius from its middle: some of
    // the POIs' AvailableShrinkLocations lie outside the shield as it starts (14.10's PowerPlant: 24000 away, radius 20480).
    // The shield as the fall ends: it loses up to 1500 in one and moves on toward its shrink location meanwhile (14.10's
    // StormShieldShrinkRate: 220 s from 20480 to 1843; a fall takes 4 to 18 s).
    const float RadiusNow = AFortMissionStormShield::HasCurrentLocalRadius() ? FMath::Max(static_cast<float>(Shield->CurrentLocalRadius), 0.0f) : 0.0f;
    const float Radius = FMath::Max(RadiusNow - 1500.0f, RadiusNow * 0.25f);
    const FVector CenterNow = reinterpret_cast<const AActor*>(Shield)->GetTransform().GetLocation();
    const FVector Goal = Shield->GetCachedShrinkLocation();
    const float Moved = RadiusNow > 0.0f ? 1.0f - Radius / RadiusNow : 0.0f;
    const FVector Center(CenterNow.X + (Goal.X - CenterNow.X) * Moved, CenterNow.Y + (Goal.Y - CenterNow.Y) * Moved, CenterNow.Z);
    const float Distance = HorizontalDistance(Center, Goal);
    const float Part = Distance > Radius * 0.5f ? Radius * 0.5f / Distance : 1.0f;
    const float Spread = FMath::Min(Radius * 0.1f, 1500.0f);
    SetSkydiveDestination(FVector(Center.X + (Goal.X - Center.X) * Part + (FMath::FRand() * 2.0f - 1.0f) * Spread,
        Center.Y + (Goal.Y - Center.Y) * Part + (FMath::FRand() * 2.0f - 1.0f) * Spread, Center.Z));
    // SetPowers' timer: a bot without powers (Operation: Knockout) has the run into the shield from it.
    if (PowersOf(this).Powers.Num() == 0)
    {
        StartUsingPowers();
    }
#endif
}

EPathFollowingRequestResult::Type AFortAthenaAIBotController::RunLegToward(const FVector& To, float Leg, bool& bOutOnNavMesh)
{
#if WITH_SERVER_CODE
    AActor* const Self = reinterpret_cast<AActor*>(this);
    UObject* const Brain = IsBrainRunning(Self) ? BrainOf(Self) : nullptr;
    if (UFunction* const StopLogic = Brain ? Brain->FindFunction(FName(L"StopLogic")) : nullptr)
    {
        Reflection::FParams StopParams(StopLogic, true);
        StopParams.Call(Brain);
    }
    const FVector Location = reinterpret_cast<AActor*>(static_cast<APawn*>(Pawn))->GetTransform().GetLocation();
    const float Part = Leg / FMath::Max(HorizontalDistance(Location, To), 1.0f);
    // The last leg ends at To's own height: from the bot's, one at the foot of a raised place found the navmesh beside it.
    const FVector Ahead = Part >= 1.0f ? To : Location + FVector((To.X - Location.X) * Part, (To.Y - Location.Y) * Part, 0.0f);
    FVector Goal;
    bOutOnNavMesh = UNavigationSystem::K2_ProjectPointToNavigation(reinterpret_cast<UObject*>(GetWorld()), Ahead, Goal, nullptr, FVector(1000.0f, 1000.0f, 5000.0f));
    return MoveToLocation(bOutOnNavMesh ? Goal : Ahead, 100.0f, true, bOutOnNavMesh);
#else
    return EPathFollowingRequestResult::Failed;
#endif
}

bool AFortAthenaAIBotController::RunToObjective(const FVector* Objective, float Inside, float InsideHeight, bool bPastEnemies)
{
#if WITH_SERVER_CODE
    FBotPowers* const Held = PowersOfBots.Find(TWeakObjectPtr<AFortAthenaAIBotController>(this));
    const AFortPlayerStateAthena* const BotPlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    APawn* const BotPawn = Pawn;
    if (!Held || !BotPlayerState || !BotPawn || (!Objective && !Held->bRunsToObjective))
    {
        return false;
    }
    UCharacterMovementComponent* const Movement = static_cast<UCharacterMovementComponent*>(reinterpret_cast<ACharacter*>(BotPawn)->CharacterMovement);
    if (!Movement || static_cast<int32_t>(Movement->MovementMode) == 3)
    {
        return Held->bRunsToObjective;
    }
    AActor* const Self = reinterpret_cast<AActor*>(this);
    const FVector Location = reinterpret_cast<AActor*>(BotPawn)->GetTransform().GetLocation();
    const FVector Spot = Objective ? *Objective : Location;
    const float Distance = HorizontalDistance(Location, Spot);
    // An enemy near by is its tree's to fight: no evaluator runs while the tree is stopped, so it is looked for here. A bot that
    // fights runs on only once they are farther.
    const float Near = Held->bRunsToObjective ? 2500.0f : 3500.0f;
    bool bEnemyNear = false;
    // In Impossible Escape's PvE no participant can hurt another.
    const AFortAthenaMutator_Daybreak* const Daybreak = AFortAthenaMutator_Daybreak::GetCurrent();
    AGameStateBase* const GameState = GetWorld() && !(Daybreak && Daybreak->PreventsParticipantDamage()) ? GetWorld()->GetGameState() : nullptr;
    for (APlayerState* const State : GameState ? static_cast<TArray<APlayerState*>&>(GameState->PlayerArray) : TArray<APlayerState*>())
    {
        const AFortPlayerStateAthena* const Other = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(State));
        const AController* const Controller = Other && static_cast<uint8_t>(Other->TeamIndex) != static_cast<uint8_t>(BotPlayerState->TeamIndex) ? State->GetOwningController() : nullptr;
        const AFortPawn* const Enemy = Controller ? Cast<AFortPawn>(reinterpret_cast<UObject*>(Controller->GetPawn())) : nullptr;
        bEnemyNear = bEnemyNear || (Enemy && !Enemy->IsDead() && FVector::Dist(Location, Enemy->GetTransform().GetLocation()) < Near);
    }
    // Nor from a fight at any distance: EAlertLevel's Threatened (3), which only a running tree keeps up to date.
    const bool bFights = !Held->bRunsToObjective && IsBrainRunning(Self)
        && BlackboardEnum(BlackboardOf(Self), FName(L"AIEvaluator_Global_AlertLevel")) == 3;
    // A leg can end at a wall, and the next ones there too: a longer one finds the way round it, and after one all the way the
    // tree has the bot until the next look, with its unstuck behaviour.
    const bool bStuck = Held->bRunsToObjective && FVector::Dist(Location, Held->RunFrom) < 100.0f;
    const bool bGivesUp = bStuck && Held->RunLeg >= Distance;
    const float Leg = FMath::Min(Distance, bStuck ? Held->RunLeg * 2.0f : 3000.0f);
    const bool bRun = Objective && (bPastEnemies || (!bEnemyNear && !bFights)) && !bGivesUp && (Distance > Inside * (Held->bRunsToObjective ? 0.6f : 1.0f) || (InsideHeight > 0.0f && FMath::Abs(Location.Z - Spot.Z) > InsideHeight));
    if (bRun)
    {
        bool bOnNavMesh = false;
        const auto Result = RunLegToward(Spot, Leg, bOnNavMesh);
        Held->RunFrom = Location;
        Held->RunLeg = Leg;
        static int32_t Logged = 0;
        if (!Held->bRunsToObjective && Logged < 20)
        {
            ++Logged;
            UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s runs to its objective at %.0f, %.0f, %.0f away, %s the navmesh, move request %d"), *GetName(), Spot.X, Spot.Y, Distance,
                bOnNavMesh ? L"on" : L"off", static_cast<int32_t>(Result));
        }
    }
    else if (Held->bRunsToObjective && !IsBrainRunning(Self))
    {
        StopMovement();
        RunBehaviorTree(nullptr);
    }
    Held->bRunsToObjective = bRun;
    return bRun;
#else
    return false;
#endif
}

bool AFortAthenaAIBotController::RunToIntel()
{
#if WITH_SERVER_CODE
    const AFortAthenaMutator_Infiltration* const Infiltration = AFortAthenaMutator_Infiltration::GetCurrent(this);
    if (!Infiltration)
    {
        return false;
    }
    // The spawn point makes its intel as the round's players are let in (14.10 0x20C8F90).
    const AInfiltrationCarryObjectSpawnPoint* const SpawnPoint = Infiltration->CurrentSpawnPoint;
    const AActor* const Intel = SpawnPoint ? static_cast<AActor*>(SpawnPoint->CachedIntelActor) : nullptr;
    if (!Intel)
    {
        return RunToObjective(nullptr, 0.0f);
    }
    const FVector Spot = Intel->GetTransform().GetLocation();
    return RunToObjective(&Spot, 1200.0f);
#else
    return false;
#endif
}

#if WITH_SERVER_CODE
// The circle of Marvel Takeover once it goes from place to place, or null.
static const AFortSafeZoneIndicator* TakeoverCircle(const AFortAthenaMutator_Hydrogen* Takeover, const AFortGameStateAthena* GameState)
{
    return Takeover->bStormActive && GameState && AFortSafeZoneIndicator::HasNextCenter() && AFortSafeZoneIndicator::HasShrinkTimes() && AFortSafeZoneIndicator::HasLastRadius()
        ? static_cast<AFortSafeZoneIndicator*>(GameState->SafeZoneIndicator) : nullptr;
}
#endif

AHydrogenObjectiveActor* AFortAthenaAIBotController::PickCapturePoint()
{
#if WITH_SERVER_CODE
    const AFortAthenaMutator_Hydrogen* const Takeover = AFortAthenaMutator_Hydrogen::GetCurrent(this);
    const AFortPlayerStateAthena* const BotPlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    const APawn* const BotPawn = Pawn;
    if (!Takeover || !BotPlayerState || !BotPawn || Takeover->bWinnerDeclared)
    {
        return nullptr;
    }
    const uint8_t Team = static_cast<uint8_t>(BotPlayerState->TeamIndex);
    const FVector Location = reinterpret_cast<const AActor*>(BotPawn)->GetTransform().GetLocation();
    FBotPowers& Held = PowersOf(this);
    // Where the circle goes and for how long yet: a point the storm has by the time the bot is there is none to go for or stay at.
    const AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState()));
    const AFortSafeZoneIndicator* const SafeZone = TakeoverCircle(Takeover, GameState);
    const float TimeToNext = SafeZone ? static_cast<float>(SafeZone->SafeZoneFinishShrinkTime) - GameState->GetServerWorldTimeSeconds() : 0.0f;
    const FVector WayToNext = TimeToNext > 0.0f ? static_cast<const FVector&>(SafeZone->NextCenter) - SafeZone->GetSafeZoneCenter() : FVector(0.0f, 0.0f, 0.0f);
    // The nearest point its team doesn't hold for good; each teammate who goes for one already makes it farther. With all of
    // them held, the nearest is kept.
    AHydrogenObjectiveActor* Best = nullptr;
    float BestCost = 0.0f;
    for (AHydrogenObjectiveActor* const Point : static_cast<const TArray<AHydrogenObjectiveActor*>&>(Takeover->CapturePointActors))
    {
        // Before the circle sets out no point is on yet: those it stands over are the first.
        if (!Point || (!Point->bIsActive && (Takeover->bStormActive || !Takeover->IsInStormShield(Point->GetTransform().GetLocation()))))
        {
            continue;
        }
        const FVector Spot = Point->GetTransform().GetLocation();
        if (TimeToNext > 0.0f)
        {
            // A run is some 500 a second; 10 s to take the point and to get away from it.
            const float Part = FMath::Min((HorizontalDistance(Location, Spot) / 500.0f + 10.0f) / TimeToNext, 1.0f);
            if (!Takeover->IsInStormShield(FVector(Spot.X - WayToNext.X * Part, Spot.Y - WayToNext.Y * Part, Spot.Z)))
            {
                continue;
            }
        }
        int32_t Teammates = 0;
        for (const auto& Other : PowersOfBots)
        {
            const AFortAthenaAIBotController* const Bot = Other.Key.Get();
            const AFortPlayerStateAthena* const State = Bot && Bot != this ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Bot->PlayerState))) : nullptr;
            Teammates += State && static_cast<uint8_t>(State->TeamIndex) == Team && Other.Value.CapturePoint.Get() == Point ? 1 : 0;
        }
        const bool bHeld = Point->OwningTeam == Team && Point->HydrogenCaptureStateEnum == EHydrogenCaptureStateEnum::Captured;
        const float Cost = (HorizontalDistance(Location, Spot) + 3000.0f) * (1.0f + 0.25f * Teammates) + (bHeld ? 100000.0f : 0.0f) - (Held.CapturePoint.Get() == Point ? 1500.0f : 0.0f);
        if (!Best || Cost < BestCost)
        {
            Best = Point;
            BestCost = Cost;
        }
    }
    Held.CapturePoint = Best;
    return Best;
#else
    return nullptr;
#endif
}

void AFortAthenaAIBotController::SkydiveToCapturePoint()
{
#if WITH_SERVER_CODE
    if (!AFortAthenaMutator_Hydrogen::GetCurrent(this))
    {
        return;
    }
    if (const AHydrogenObjectiveActor* const Point = PickCapturePoint())
    {
        const FVector Spot = Point->GetTransform().GetLocation();
        SetSkydiveDestination(FVector(Spot.X + (FMath::FRand() * 2.0f - 1.0f) * 1500.0f, Spot.Y + (FMath::FRand() * 2.0f - 1.0f) * 1500.0f, Spot.Z));
        // SetPowers' timer: a bot without powers has the run to the point from it.
        if (PowersOf(this).Powers.Num() == 0)
        {
            StartUsingPowers();
        }
    }
    else if (FBotPowers* const Held = PowersOfBots.Find(TWeakObjectPtr<AFortAthenaAIBotController>(this)); Held && Held->bRunsToObjective && !IsBrainRunning(reinterpret_cast<AActor*>(this)))
    {
        // It died on its way and there is no point to go for now: its tree flies the fall.
        Held->bRunsToObjective = false;
        RunBehaviorTree(nullptr);
    }
#endif
}

bool AFortAthenaAIBotController::RunToCapturePoint()
{
#if WITH_SERVER_CODE
    // Another mode's objective is not this one's to call off.
    const AFortAthenaMutator_Hydrogen* const Takeover = AFortAthenaMutator_Hydrogen::GetCurrent(this);
    const APawn* const BotPawn = Pawn;
    if (!Takeover || !BotPawn)
    {
        return false;
    }
    const AHydrogenObjectiveActor* const Point = PickCapturePoint();
    const AFortSafeZoneIndicator* const SafeZone = Takeover->bWinnerDeclared ? nullptr : TakeoverCircle(Takeover, Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState())));
    // Out in the storm nothing holds it up: the tree fights whom it meets there, and the circle goes on without it.
    const bool bInStorm = SafeZone && !Takeover->IsInStormShield(reinterpret_cast<const AActor*>(BotPawn)->GetTransform().GetLocation());
    if (!Point && SafeZone)
    {
        // No point to go for: it goes with the circle.
        const FVector Center = SafeZone->GetSafeZoneCenter();
        return RunToObjective(&Center, static_cast<float>(SafeZone->Radius) * 0.6f, 0.0f, bInStorm);
    }
    if (!Point)
    {
        return RunToObjective(nullptr, 0.0f);
    }
    const FVector Spot = Point->GetTransform().GetLocation();
    UPrimitiveComponent* const Collision = static_cast<UPrimitiveComponent*>(Point->CaptureCollisionComponent);
    const FVector Extent = Collision ? Collision->GetBounds().BoxExtent : FVector(500.0f, 500.0f, 500.0f);
    return RunToObjective(&Spot, FMath::Max(FMath::Min(Extent.X, Extent.Y) * 0.6f, 150.0f), FMath::Max(Extent.Z, 200.0f), bInStorm);
#else
    return false;
#endif
}

bool AFortAthenaAIBotController::RunToSquad()
{
#if WITH_SERVER_CODE
    const APawn* const BotPawn = Pawn;
    if (!AFortAthenaMutator_Daybreak::GetCurrent() || !AFortAthenaMutator_AdHocSquads::IsAvailable() || !BotPawn)
    {
        return false;
    }
    const AFortPlayerStateAthena* const BotPlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    const AFortPawn* Player = nullptr;
    for (AActor* const Mutator : UGameplayStatics::GetAllActorsOfClass(this, AFortAthenaMutator_AdHocSquads::StaticClass()))
    {
        Player = static_cast<AFortAthenaMutator_AdHocSquads*>(reinterpret_cast<UObject*>(Mutator))->GetNearestSquadPlayer(BotPlayerState, reinterpret_cast<const AActor*>(BotPawn)->GetTransform().GetLocation());
    }
    if (!Player)
    {
        return RunToObjective(nullptr, 0.0f);
    }
    const FVector Spot = Player->GetTransform().GetLocation();
    return RunToObjective(&Spot, 1500.0f);
#else
    return false;
#endif
}

void AFortAthenaAIBotController::StartOnGround()
{
#if WITH_SERVER_CODE
    UObject* const Blackboard = BlackboardOf(reinterpret_cast<AActor*>(this));
    SetBlackboardBool(Blackboard, FName(L"AIEvaluator_Global_IsInBus"), false);
    SetBlackboardBool(Blackboard, FName(L"AIEvaluator_Global_HasEverJumpedFromBusKey"), true);
    SetBlackboardBool(Blackboard, FName(L"AIEvaluator_Global_HasEverJumpedFromBusAndLandedKey"), true);
    AFortPlayerStateZone* const State = Cast<AFortPlayerStateZone>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    if (State && AFortPlayerStateZone::HasEverSkydivedFromBus())
    {
        State->bHasEverSkydivedFromBus = true;
    }
    if (State && AFortPlayerStateZone::HasEverSkydivedFromBusAndLanded())
    {
        State->bHasEverSkydivedFromBusAndLanded = true;
    }
#endif
}

void AFortAthenaAIBotController::StartUsingPowers()
{
#if WITH_SERVER_CODE
    FBotPowers& Held = PowersOf(this);
    if (UWorld* const World = GetWorld())
    {
        World->GetTimerManager().SetTimer(Held.UseTimerHandle, FTimerDelegate::CreateUObject(this, &AFortAthenaAIBotController::UsePowers), 1.5f + FMath::FRand(), true);
    }
#endif
}

bool AFortAthenaAIBotController::RunIntoStormShield()
{
#if WITH_SERVER_CODE
    FBotPowers* const Held = PowersOfBots.Find(TWeakObjectPtr<AFortAthenaAIBotController>(this));
    AFortAthenaMutator_Cobalt* const Knockout = Held ? AFortAthenaMutator_Cobalt::GetCurrent(this) : nullptr;
    AFortPlayerStateAthena* const BotPlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    APawn* const BotPawn = Pawn;
    if (!Knockout || !BotPlayerState || !BotPawn)
    {
        return false;
    }
    // UsePowers leaves out one that dives or glides; MOVE_Falling here.
    UCharacterMovementComponent* const Movement = static_cast<UCharacterMovementComponent*>(reinterpret_cast<ACharacter*>(BotPawn)->CharacterMovement);
    if (!Movement || static_cast<int32_t>(Movement->MovementMode) == 3)
    {
        return Held->bRunsIntoShield;
    }
    AActor* const Self = reinterpret_cast<AActor*>(this);
    AAthenaCobaltStormShield* const Shield = Knockout->GetStormShieldForTeam(static_cast<uint8_t>(BotPlayerState->TeamIndex));
    const float Radius = Shield && AFortMissionStormShield::HasCurrentLocalRadius() ? static_cast<float>(Shield->CurrentLocalRadius) : 0.0f;
    const FVector Location = reinterpret_cast<AActor*>(BotPawn)->GetTransform().GetLocation();
    const FVector Center = Shield ? reinterpret_cast<AActor*>(Shield)->GetTransform().GetLocation() : Location;
    const float Distance = HorizontalDistance(Location, Center);
    // 1500 is what one runs in two of UsePowers' looks.
    const float Edge = FMath::Min(Radius * 0.9f, FMath::Max(Radius - 1500.0f, Radius * 0.5f));
    const bool bRun = Radius > 0.0f && Distance > Edge * (Held->bRunsIntoShield ? 0.8f : 1.0f);
    if (bRun)
    {
        // A leg at a time: the bots' navmesh is made around them.
        bool bOnNavMesh = false;
        const auto Result = RunLegToward(Center, FMath::Min(Distance - Radius * 0.5f, 3000.0f), bOnNavMesh);
        static int32_t Logged = 0;
        if (!Held->bRunsIntoShield && Logged < 20)
        {
            ++Logged;
            UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s runs into its storm shield, %.0f from the middle, radius %.0f, %s the navmesh, move request %d"), *GetName(), Distance, Radius, bOnNavMesh ? L"on" : L"off",
                static_cast<int32_t>(Result));
        }
    }
    else if (Held->bRunsIntoShield && !IsBrainRunning(Self))
    {
        StopMovement();
        RunBehaviorTree(nullptr);
    }
    Held->bRunsIntoShield = bRun;
    return bRun;
#else
    return false;
#endif
}

#if WITH_SERVER_CODE
static bool IsLeapAbility(const UClass* Ability)
{
    static const FName LeapParent(L"GA_Athena_ActivePower_Leap_Parent_C");
    for (const UClass* Class = Ability; Class; Class = Class->GetSuperClass())
    {
        if (reinterpret_cast<const UObject*>(Class)->GetFName() == LeapParent)
        {
            return true;
        }
    }
    return false;
}

static UProperty* PropertyOf(const UObject* Object, const wchar_t* Name)
{
    return Object ? Object->GetClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
}

// An ability of GA_Athena_ActivePower_StandardActivation_Parent that casts as the input is let go (Mjolnir's Strike). On the
// server a bot is its own input: with nothing held down its WaitInputRelease (bTestAlreadyReleased) fires before the montage
// plays, the jump to the montage's Cast section fails, and the bot loops in the aim until the ability's 30 s failsafe.
// Ball Lightning lets go late enough by its own MinHoldTime.
static bool CastsOnRelease(const UObject* Ability)
{
    UProperty* const OnRelease = PropertyOf(Ability, L"ActivatesOnRelease");
    UProperty* const JumpToCast = PropertyOf(Ability, L"OnActivatedJumpToCastSection");
    return OnRelease && JumpToCast && !PropertyOf(Ability, L"MinHoldTime")
        && OnRelease->GetClass()->HasAnyCastFlag(CASTCLASS_UBoolProperty) && JumpToCast->GetClass()->HasAnyCastFlag(CASTCLASS_UBoolProperty)
        && static_cast<UBoolProperty*>(OnRelease)->GetPropertyValue_InContainer(Ability)
        && static_cast<UBoolProperty*>(JumpToCast)->GetPropertyValue_InContainer(Ability);
}

// The strike's GetAimedAtPoint is where the player's camera looks (AFortPlayerController), which a bot hasn't: its path comes
// out at the map's middle. FindHammerPath's variables, for where the bot's target stands; the Cast section's notify spawns the
// hammer from them. FindHammerPath has played its cue (the clouds) at the wrong place; again with the same parameters.
static void AimHammer(UObject* Ability, const FVector& Location)
{
    UProperty* const Start = PropertyOf(Ability, L"HammerTraceStart");
    UProperty* const End = PropertyOf(Ability, L"HammerTraceEnd");
    UProperty* const Offset = PropertyOf(Ability, L"SpawnOffset");
    if (!Start || !End || !Offset || Start->ElementSize != sizeof(FVector) || End->ElementSize != sizeof(FVector) || Offset->ElementSize != sizeof(FVector))
    {
        return;
    }
    *End->ContainerPtrToValuePtr<FVector>(Ability) = Location;
    *Start->ContainerPtrToValuePtr<FVector>(Ability) = Location + *Offset->ContainerPtrToValuePtr<FVector>(Ability);
    UProperty* const Cue = PropertyOf(Ability, L"GC_CloudFormation");
    UFunction* const PlayBurstGC = Ability->FindFunction(FName(L"PlayBurstGC", FNAME_Find));
    UProperty* const Parameters = PlayBurstGC ? PlayBurstGC->FindPropertyByName(FName(L"GameplayCueParameters", FNAME_Find)) : nullptr;
    if (!Cue || !Parameters || !Parameters->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty))
    {
        return;
    }
    UScriptStruct* const ParametersStruct = static_cast<UStructProperty*>(Parameters)->Struct;
    UProperty* const CueLocation = ParametersStruct->FindPropertyByName(FName(L"Location", FNAME_Find));
    UProperty* const CueNormal = ParametersStruct->FindPropertyByName(FName(L"Normal", FNAME_Find));
    Reflection::FParams Params(PlayBurstGC, true);
    if (CueLocation && CueNormal && CueLocation->ElementSize == sizeof(FVector) && CueNormal->ElementSize == sizeof(FVector) && Params.CopyStruct(L"GameplayCueTag", Cue->ContainerPtrToValuePtr<void>(Ability)) && Params.Set(L"WithParams", true))
    {
        void* const CueParameters = Params.GetAddress(L"GameplayCueParameters");
        *CueLocation->ContainerPtrToValuePtr<FVector>(CueParameters) = *Start->ContainerPtrToValuePtr<FVector>(Ability);
        *CueNormal->ContainerPtrToValuePtr<FVector>(CueParameters) = Location;
        Params.Call(Ability);
    }
}

// Where the target is as the hammer lands, SpawnOffset (5000) at ProjDownwardSpeed (7500) later: a running target is out of
// B_Prj_HighTower_Tapas_SkyStrike's 375 by then. A player aims ahead by eye. Best guess: Phoebe's own aim predicts its target
// too (MaxTrackingPredictionError).
static FVector LeadForHammer(const UObject* Ability, const AActor* Target)
{
    UProperty* const Offset = PropertyOf(Ability, L"SpawnOffset");
    UProperty* const DownwardSpeed = PropertyOf(Ability, L"ProjDownwardSpeed");
    if (!Offset || Offset->ElementSize != sizeof(FVector) || !DownwardSpeed || !FScalableFloat::StaticStruct() || !DownwardSpeed->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty)
        || static_cast<UScriptStruct*>(static_cast<UStructProperty*>(DownwardSpeed)->Struct) != FScalableFloat::StaticStruct())
    {
        return FVector();
    }
    const float Speed = DownwardSpeed->ContainerPtrToValuePtr<FScalableFloat>(Ability)->GetValueAtLevel(0.0f);
    if (Speed <= 0.0f)
    {
        return FVector();
    }
    FVector Lead = Target->GetVelocity() * (Offset->ContainerPtrToValuePtr<FVector>(Ability)->Size() / Speed);
    Lead.Z = 0.0f;
    return Lead;
}

// Both of the Cast section's notifies can come in one animation update (0.087 s apart; #1248's log has the path found up to
// 0.14 s after the release): the hammer is then out before AimHammer, over the map's middle, and falls where nobody is. The
// strike's hammer there goes over the target instead. The projectile falls straight down, so its place is all there is to set.
static bool MoveHammerThatIsOut(UObject* Ability, APawn* Thrower, const FVector& Found, const FVector& Location)
{
    UProperty* const Projectile = PropertyOf(Ability, L"ProjToSpawn");
    UProperty* const Offset = PropertyOf(Ability, L"SpawnOffset");
    if (!Thrower || !Projectile || !Projectile->GetClass()->HasAnyCastFlag(CASTCLASS_UClassProperty) || !Offset || Offset->ElementSize != sizeof(FVector))
    {
        return false;
    }
    UClass* const HammerClass = *Projectile->ContainerPtrToValuePtr<UClass*>(Ability);
    if (!HammerClass)
    {
        return false;
    }
    for (AActor* const Hammer : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(Thrower), HammerClass))
    {
        if (!Hammer || static_cast<APawn*>(Hammer->Instigator) != Thrower)
        {
            continue;
        }
        // An earlier strike's hammer lies where it landed for 2 s.
        FVector Away = Hammer->GetTransform().GetLocation() - Found;
        Away.Z = 0.0f;
        if (Away.Size() < 10.0f)
        {
            return Hammer->SetActorLocation(Location + *Offset->ContainerPtrToValuePtr<FVector>(Ability), false, true);
        }
    }
    return false;
}

// The Cast section's first notify (HighTower_Tapas_SkyStrike_CMM_M 2.4 s) commits the ability and runs FindHammerPath, its
// second (2.487 s) spawns the hammer from HammerTraceStart. For a bot FindHammerPath writes the map's middle over any earlier
// aim, so the aim goes in between: once HammerTraceEnd is no longer what LetGoOfPower put there. Blueprint calls it inside the
// ability, with no delegate to bind; the timer ends with the hammer's aim, after 1 s, or with the ability.
static void AimHammerWhenFound(UObject* Ability, APawn* Thrower, AFortPawn* Target, const FVector& Placed, int32_t Tries)
{
    UWorld* const World = reinterpret_cast<AActor*>(Target)->GetWorld();
    if (!World)
    {
        return;
    }
    const TWeakObjectPtr<UObject> WeakAbility(Ability);
    const TWeakObjectPtr<APawn> WeakThrower(Thrower);
    const TWeakObjectPtr<AFortPawn> WeakTarget(Target);
    FTimerHandle TimerHandle;
    World->GetTimerManager().SetTimer(TimerHandle, FTimerDelegate::CreateLambda([WeakAbility, WeakThrower, WeakTarget, Placed, Tries]()
    {
        UObject* const Strike = WeakAbility.Get();
        AFortPawn* const Victim = WeakTarget.Get();
        UProperty* const End = PropertyOf(Strike, L"HammerTraceEnd");
        if (!Victim || !End)
        {
            return;
        }
        const FVector Found = *End->ContainerPtrToValuePtr<FVector>(Strike);
        if (Found.X == Placed.X && Found.Y == Placed.Y && Found.Z == Placed.Z)
        {
            if (Tries > 1)
            {
                AimHammerWhenFound(Strike, WeakThrower.Get(), Victim, Placed, Tries - 1);
            }
            return;
        }
        const FVector Lead = LeadForHammer(Strike, reinterpret_cast<AActor*>(Victim));
        const FVector Location = reinterpret_cast<AActor*>(Victim)->GetTransform().GetLocation() + Lead;
        AimHammer(Strike, Location);
        const bool bMoved = MoveHammerThatIsOut(Strike, WeakThrower.Get(), Found, Location);
        static int32_t Logged = 0;
        if (Logged < 10)
        {
            ++Logged;
            UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s aimed at (%.0f, %.0f, %.0f), %.0f ahead of its target, its own aim was (%.0f, %.0f, %.0f), the hammer was %s"), *GetNameSafe(Strike), Location.X, Location.Y, Location.Z, Lead.Size(), Found.X, Found.Y, Found.Z, bMoved ? L"out already and moved" : L"not out yet");
        }
    }), 0.02f, false);
}

// What a player's client sends as the key goes up: the input is no longer held (ServerSetInputReleased), and the ability
// task's event for this activation (ServerSetReplicatedEvent).
static void LetGoOfPower(UAbilitySystemComponent* AbilitySystem, FGameplayAbilitySpecHandle Handle, AFortPawn* Target)
{
    FGameplayAbilitySpec* const Spec = AbilitySystem->FindAbilitySpecFromHandle(Handle);
    if (!Spec || !Spec->InputPressed)
    {
        return;
    }
    const TArray<UGameplayAbility*>& Instances = Spec->ReplicatedInstances.Num() > 0 ? Spec->ReplicatedInstances : Spec->NonReplicatedInstances;
    UGameplayAbility* const Ability = Instances.Num() > 0 ? Instances[Instances.Num() - 1] : nullptr;
    const bool bCasts = Ability && Spec->ActiveCount > 0;
    // Before the ability can end and take its instance along.
    Spec->InputPressed = false;
    AbilitySystem->ServerSetInputReleased(Handle);
    if (!bCasts)
    {
        return;
    }
    const FPredictionKey& Key = Ability->CurrentActivationInfo.PredictionKeyWhenActivated;
    UProperty* const End = Target ? PropertyOf(Ability, L"HammerTraceEnd") : nullptr;
    if (End && End->ElementSize == sizeof(FVector))
    {
        const FVector Placed = Target->GetTransform().GetLocation();
        *End->ContainerPtrToValuePtr<FVector>(Ability) = Placed;
        APawn* const Thrower = UAbilitySystemComponent::HasAvatarActor() ? Cast<APawn>(reinterpret_cast<UObject*>(static_cast<AActor*>(AbilitySystem->AvatarActor))) : nullptr;
        AimHammerWhenFound(Ability, Thrower, Target, Placed, 50);
    }
    AbilitySystem->ServerSetReplicatedEvent(EAbilityGenericReplicatedEvent::InputReleased, Handle, Key, Key);
    static int32_t Logged = 0;
    if (Logged < 10)
    {
        ++Logged;
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: a bot lets go of %s"), *GetNameSafe(Ability));
    }
}

// GE_HighTower_Soy_Boarding_Active_Tag's one tag, which the Silver Surfer's board gives the bot while it rides. The board's
// query is NONE of this tag (14.10, 14.20, 14.60). Named here as its CleanupAbility names it, in its bytecode: no property
// has it. The other leaps ask for MovementMode.Falling and have no CleanupAbility.
// The ability takes the tag back in CleanupAbility, when the pawn's movement mode changes after the glide. A bot on its feet
// can still have it (#1248: 1700 presses of the board's Cancel, which only ends a skydive, in place of its powers). Best guess:
// Epic's ability always sees the landing; here the bot's next look runs its CleanupAbility. True while the bot is still riding.
static bool FinishLeap(UAbilitySystemComponent* AbilitySystem, const UFortAbilitySet* AbilitySet, bool bOnFeet)
{
    const FGameplayTag Riding{ FName(L"Granted.HighTower.Power.Soy.Boarding.Active", FNAME_Find) };
    if (Riding.TagName.IsNone() || !UAbilitySystemComponent::FindStaticFunction_RemoveActiveEffectsWithGrantedTags())
    {
        return false;
    }
    FGameplayTagContainer OwnedTags;
    AbilitySystem->GetOwnedGameplayTags(OwnedTags);
    if (!OwnedTags.HasTag(Riding))
    {
        return false;
    }
    const TStructArray<FAbilityActivatedByInputData>& Abilities = AbilitySet->AbilitiesActivatedByInput;
    for (int32_t Index = 0; Index < Abilities.Num(); ++Index)
    {
        UClass* const Ability = Abilities[Index].Ability;
        UFunction* const CleanupAbility = Ability && IsLeapAbility(Ability) ? Ability->GetDefaultObject(false)->FindFunction(FName(L"CleanupAbility", FNAME_Find)) : nullptr;
        const FGameplayTagQuery Query = Abilities[Index].ActivationTagQuery;
        if (!CleanupAbility || Query.TagDictionary.Num() != 1 || !(Query.TagDictionary[0] == Riding))
        {
            continue;
        }
        if (!bOnFeet)
        {
            return true;
        }
        FGameplayAbilitySpec* const Spec = AbilitySystem->FindAbilitySpecFromClass(Ability);
        UGameplayAbility* Instance = nullptr;
        if (Spec)
        {
            const TArray<UGameplayAbility*>& Instances = Spec->ReplicatedInstances.Num() > 0 ? Spec->ReplicatedInstances : Spec->NonReplicatedInstances;
            Instance = Instances.Num() > 0 ? Instances[Instances.Num() - 1] : nullptr;
        }
        const bool bActive = Spec && Spec->ActiveCount != 0;
        if (Instance)
        {
            Reflection::FParams Params(CleanupAbility, true);
            Params.Call(Instance);
        }
        FGameplayTagContainer GrantedTags;
        GrantedTags.AddTag(Riding);
        const int32_t Removed = AbilitySystem->RemoveActiveEffectsWithGrantedTags(GrantedTags);
        static int32_t Logged = 0;
        if (++Logged <= 5 || Logged % 50 == 0)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: a bot on its feet was still in %s (%s, %s), ended; %d effects its CleanupAbility left (time %d)"), *reinterpret_cast<UObject*>(Ability)->GetName(),
                bActive ? L"active" : L"not active", Instance ? L"instanced" : L"no instance", Removed, Logged)
        }
    }
    return false;
}

// The power's input goes down: its first ability whose query the bot's tags match, as for a player's (AbilitiesActivatedByInput).
// OutIndex is that ability's; false when it doesn't start.
static bool PressPowerInput(AFortAthenaAIBotController* Bot, UAbilitySystemComponent* AbilitySystem, const UFortAbilitySet* AbilitySet, AFortPawn* Target, float Distance, bool bSkipLeaps, int32_t& OutIndex)
{
    FGameplayTagContainer OwnedTags;
    AbilitySystem->GetOwnedGameplayTags(OwnedTags);
    const TStructArray<FAbilityActivatedByInputData>& Abilities = AbilitySet->AbilitiesActivatedByInput;
    for (int32_t Index = 0; Index < Abilities.Num(); ++Index)
    {
        UClass* const Ability = Abilities[Index].Ability;
        const FGameplayTagQuery Query = Abilities[Index].ActivationTagQuery;
        if (!Ability || (bSkipLeaps && IsLeapAbility(Ability)) || (!Query.IsEmpty() && !UBlueprintGameplayTagLibrary::DoesContainerMatchTagQuery(OwnedTags, Query)))
        {
            continue;
        }
        FGameplayAbilitySpec* const Spec = AbilitySystem->FindAbilitySpecFromClass(Ability);
        if (!Spec || Spec->ActiveCount != 0)
        {
            return false;
        }
        const FGameplayAbilitySpecHandle Handle = Spec->Handle;
        UWorld* const World = Bot->GetWorld();
        const bool bHold = World && UGameplayAbility::HasCurrentActivationInfo() && UAbilitySystemComponent::FindStaticFunction_ServerSetReplicatedEvent() && CastsOnRelease(Ability->GetDefaultObject(false));
        if (bHold)
        {
            Spec->InputPressed = true;
        }
        if (!AbilitySystem->TryActivateAbility(Handle))
        {
            FGameplayAbilitySpec* const Refused = bHold ? AbilitySystem->FindAbilitySpecFromHandle(Handle) : nullptr;
            if (Refused)
            {
                Refused->InputPressed = false;
            }
            return false;
        }
        if (bHold)
        {
            // The montage's lead-in is 1 s; the ability lets a player aim for 4 (HoverTimeLimit).
            const TWeakObjectPtr<UAbilitySystemComponent> WeakAbilitySystem(AbilitySystem);
            const TWeakObjectPtr<AFortPawn> WeakTarget(Target);
            FTimerHandle TimerHandle;
            World->GetTimerManager().SetTimer(TimerHandle, FTimerDelegate::CreateLambda([WeakAbilitySystem, WeakTarget, Handle]()
            {
                if (UAbilitySystemComponent* const Held = WeakAbilitySystem.Get())
                {
                    LetGoOfPower(Held, Handle, WeakTarget.Get());
                }
            }), 1.0f, false);
        }
        static TMap<FName, int32_t> Uses;
        int32_t& Used = Uses.FindOrAdd(reinterpret_cast<UObject*>(Ability)->GetFName());
        if (++Used <= 3 || Used % 50 == 0)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s uses %s on %s, %.0f away (use %d of it)"), *Bot->GetName(), *reinterpret_cast<UObject*>(Ability)->GetName(), *GetNameSafe(reinterpret_cast<UObject*>(Target)), Distance, Used);
        }
        OutIndex = Index;
        return true;
    }
    return false;
}

// A jump power is the input's second press: on the ground it only jumps (GA_HighTower_Jump), the power asks for
// MovementMode.Falling. UsePowers' next look comes after the landing.
static void PressJumpPowerAgain(AFortAthenaAIBotController* Bot, UAbilitySystemComponent* AbilitySystem, const UFortAbilitySet* AbilitySet, AFortPawn* Target)
{
    UWorld* const World = Bot->GetWorld();
    if (!World)
    {
        return;
    }
    const TWeakObjectPtr<AFortAthenaAIBotController> WeakBot(Bot);
    const TWeakObjectPtr<UAbilitySystemComponent> WeakAbilitySystem(AbilitySystem);
    const TWeakObjectPtr<UFortAbilitySet> WeakAbilitySet(const_cast<UFortAbilitySet*>(AbilitySet));
    const TWeakObjectPtr<AFortPawn> WeakTarget(Target);
    FTimerHandle Handle;
    World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakBot, WeakAbilitySystem, WeakAbilitySet, WeakTarget]()
    {
        AFortAthenaAIBotController* const Jumper = WeakBot.Get();
        APawn* const JumperPawn = Jumper ? static_cast<APawn*>(Jumper->Pawn) : nullptr;
        UCharacterMovementComponent* const Movement = JumperPawn ? static_cast<UCharacterMovementComponent*>(reinterpret_cast<ACharacter*>(JumperPawn)->CharacterMovement) : nullptr;
        AFortPawn* const Victim = WeakTarget.Get();
        // MOVE_Falling.
        if (!Movement || static_cast<int32_t>(Movement->MovementMode) != 3 || !WeakAbilitySystem.IsValid() || !WeakAbilitySet.IsValid() || !Victim || Victim->IsDead())
        {
            return;
        }
        int32_t Index = 0;
        PressPowerInput(Jumper, WeakAbilitySystem.Get(), WeakAbilitySet.Get(), Victim, FVector::Dist(reinterpret_cast<AActor*>(JumperPawn)->GetTransform().GetLocation(), Victim->GetTransform().GetLocation()), false, Index);
    }), 0.3f, false);
}
#endif

void AFortAthenaAIBotController::UsePowers()
{
#if WITH_SERVER_CODE
    FBotPowers* const Held = PowersOfBots.Find(TWeakObjectPtr<AFortAthenaAIBotController>(this));
    AFortPlayerPawnAthena* const BotPawn = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(Pawn)));
    AFortPlayerStateAthena* const BotPlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    UAbilitySystemComponent* const AbilitySystem = BotPlayerState ? static_cast<UAbilitySystemComponent*>(BotPlayerState->AbilitySystemComponent) : nullptr;
    // A survivor of the last round falls from where it stood: it is marked as landed again after the teleport (the build's setters:
    // 14.10 0x2A10140, a skydive's end, and 0x1F096C0, the glide task's), and its FreeFalling evaluator then flies to its own
    // cached place, the world's origin.
    if (BotPawn && BotPlayerState && !BotPawn->IsDead() && (BotPawn->bIsSkydiving || BotPawn->bIsParachuteOpen) && AFortPlayerStateZone::HasEverSkydivedFromBusAndLanded() && BotPlayerState->bHasEverSkydivedFromBusAndLanded)
    {
        SkydiveIntoStormShield(AFortAthenaMutator_Cobalt::GetCurrent(this));
        SkydiveToCapturePoint();
    }
    if (!Held || !AbilitySystem || !BotPawn || BotPawn->IsDead() || BotPawn->bIsDBNO || BotPawn->bIsSkydiving || BotPawn->bIsParachuteOpen || BotPawn->StasisMode != EFortPawnStasisMode::GetNone())
    {
        return;
    }
    if (RunIntoStormShield() || RunToIntel() || RunToCapturePoint() || RunToEscape() || RunToSquad())
    {
        return;
    }
    static const FName TargetActorKey(L"AIEvaluator_Global_TargetActor");
    static const FName HasLoSKey(L"AIEvaluator_Global_HasLoSOnThreat");
    UObject* const Blackboard = BlackboardOf(reinterpret_cast<AActor*>(this));
    AFortPawn* const Target = Cast<AFortPawn>(BlackboardObject(Blackboard, TargetActorKey));
    if (!Target || Target->IsDead() || BlackboardBool(Blackboard, HasLoSKey) == 0)
    {
        return;
    }
    // MOVE_Walking or MOVE_NavWalking. The board's launch is MOVE_Falling, its glide MOVE_Custom (Parachuting or Skydiving), left
    // out above by bIsSkydiving and bIsParachuteOpen too.
    UCharacterMovementComponent* const Movement = static_cast<UCharacterMovementComponent*>(reinterpret_cast<ACharacter*>(BotPawn)->CharacterMovement);
    const int32_t MovementMode = Movement ? static_cast<int32_t>(Movement->MovementMode) : 0;
    const bool bOnFeet = MovementMode == 1 || MovementMode == 2;
    for (const FBotPower& Power : Held->Powers)
    {
        const UFortAbilitySet* const AbilitySet = Power.AbilitySet.IsValid() ? Power.AbilitySet.Get() : AbilitySetOf(Power.Gadget.Get());
        if (AbilitySet && Power.Handle.Num() > 0 && FinishLeap(AbilitySystem, AbilitySet, bOnFeet))
        {
            return;
        }
    }
    const float Distance = FVector::Dist(BotPawn->GetTransform().GetLocation(), Target->GetTransform().GetLocation());
    // The Silver Surfer's board carries a bot some 6000 on, and it doesn't steer: out of a small storm shield,
    // and away from an enemy who is near.
    const AFortAthenaMutator_CobaltHighTower* const Knockout = AFortAthenaMutator_CobaltHighTower::GetCurrent(this);
    const AAthenaCobaltStormShield* const Shield = Knockout ? Knockout->GetStormShieldForTeam(static_cast<uint8_t>(BotPlayerState->TeamIndex)) : nullptr;
    const bool bLeapsOut = Shield && AFortMissionStormShield::HasCurrentLocalRadius()
        && HorizontalDistance(BotPawn->GetTransform().GetLocation(), reinterpret_cast<const AActor*>(Shield)->GetTransform().GetLocation()) + 6000.0f > static_cast<float>(Shield->CurrentLocalRadius) * 0.9f;
    const int32_t First = Held->Powers.Num() > 0 ? FMath::RandHelper(Held->Powers.Num()) : 0;
    for (int32_t Offset = 0; Offset < Held->Powers.Num(); ++Offset)
    {
        const FBotPower& Power = Held->Powers[(First + Offset) % Held->Powers.Num()];
        const UFortAbilitySet* const AbilitySet = Power.AbilitySet.IsValid() ? Power.AbilitySet.Get() : AbilitySetOf(Power.Gadget.Get());
        if (!AbilitySet || Power.Handle.Num() == 0)
        {
            continue;
        }
        // The distances are Core's: a secondary power is an attack, a utility power is for a fight, and a jump brings a melee
        // hero to their target.
        const FString Input = static_cast<FGameplayTag>(AbilitySet->AbilityActivatedByInputTag).TagName.ToString();
        const bool bUse = Input.EndsWith(L".Secondary") ? Distance < 2000.0f : Input.EndsWith(L".Utility") ? Distance < 3000.0f : Input.EndsWith(L".Jump") && Held->bMelee && Distance > 500.0f && Distance < 2500.0f;
        if (!bUse)
        {
            continue;
        }
        int32_t Index = 0;
        if (PressPowerInput(this, AbilitySystem, AbilitySet, Target, Distance, (bLeapsOut || Distance < 1500.0f) && Input.EndsWith(L".Utility"), Index))
        {
            if (Index > 0 && Input.EndsWith(L".Jump"))
            {
                PressJumpPowerAgain(this, AbilitySystem, AbilitySet, Target);
            }
            return;
        }
    }
#endif
}

bool AFortAthenaAIBotController::SwapForBetterItem(UFortWorldItem* NewItem)
{
#if WITH_SERVER_CODE
    AFortInventory* const BotInventory = Inventory;
    const UFortItemDefinition* const NewDefinition = DefinitionOf(NewItem);
    if (!SlotItemsProperty() || !BotInventory || !TakesSlot(NewDefinition) || IsHarvestingTool(NewDefinition))
    {
        return true;
    }
    // Marvel Knockout: SetPowers takes the guns a bot had, and one it finds later goes the same way. Tossed at its feet it would
    // be the bot's next loot.
    const FBotPowers* const Held = PowersOfBots.Find(TWeakObjectPtr<AFortAthenaAIBotController>(this));
    if (Held && Held->Powers.Num() > 0 && NewDefinition->ItemType == EFortItemType::GetWeaponRanged() && !IsPower(NewItem) && !AFortPlayerControllerAthena::PlaylistRequiresPickaxe(GetWorld()))
    {
        static int32_t LoggedGuns = 0;
        if (LoggedGuns < 5)
        {
            ++LoggedGuns;
            UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s has its powers and doesn't keep %s"), *GetName(), *reinterpret_cast<const UObject*>(NewDefinition)->GetName());
        }
        BotInventory->RemoveWorldItem(NewItem);
        return false;
    }
    // More of a stack it holds.
    const FFortBotInventoryInfo* const Slots = SlotItemsProperty()->ContainerPtrToValuePtr<FFortBotInventoryInfo>(this);
    for (int32_t Index = 0; Index < SlotItemsProperty()->ArrayDim; ++Index)
    {
        if (Slots[Index].FortItem == NewItem)
        {
            return true;
        }
    }
    UFortWorldItem* const Out = PlaceInSlots(NewItem, true);
    if (!Out)
    {
        return true;
    }
    AFortPawn* const BotPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Pawn)));
    if (!BotPawn || IsHarvestingTool(DefinitionOf(Out)))
    {
        return Out != NewItem;
    }
    UScriptStruct* const EntryStruct = FFortItemEntry::StaticStruct();
    TArray<uint8_t> Storage;
    Storage.AddZeroed(EntryStruct->GetStructureSize());
    FFortItemEntry* const Copy = reinterpret_cast<FFortItemEntry*>(Storage.GetData());
    EntryStruct->InitializeStruct(Copy);
    EntryStruct->CopyScriptStruct(Copy, &static_cast<FFortItemEntry&>(Out->ItemEntry));
    ForgetItem(this, BotPawn, Out);
    BotInventory->RemoveWorldItem(Out);
    static int32_t Logged = 0;
    if (Logged < 20)
    {
        ++Logged;
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s drops %s (%s)"), *GetName(), *reinterpret_cast<UObject*>(DefinitionOf(Out))->GetName(),
            Out == NewItem ? L"the one it picked up: no slot wants it" : L"swapped out for the one it picked up");
    }
    TossAtFeet(BotPawn, *Copy);
    EntryStruct->DestroyStruct(Copy);
    return Out != NewItem;
#else
    return true;
#endif
}

bool AFortAthenaAIBotController::RemoveInventoryItem(const FGuid& ItemGuid, int32_t Count, bool bForceRemoveFromQuickBars, bool bForceRemoval)
{
#if WITH_SERVER_CODE
    AFortInventory* const BotInventory = Inventory;
    UFortWorldItem* const WorldItem = Role == ROLE_Authority && BotInventory && FCoreAthenaBotManager::HasNativePlayerBots() ? BotInventory->FindWorldItem(ItemGuid) : nullptr;
    if (!WorldItem)
    {
        return false;
    }
    FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
    UFortItemDefinition* const Definition = ItemEntry.ItemDefinition;
    const int32_t Remaining = Count < 0 ? 0 : FMath::Max(static_cast<int32_t>(ItemEntry.Count) - Count, 0);
    if (Remaining <= 0)
    {
        BotInventory->RemoveWorldItem(WorldItem);
        UpdateSlotItems();
    }
    else
    {
        BotInventory->UpdateWorldItemCount(WorldItem, Remaining);
    }
    // Ammo goes with every reload; a consumable (a heal) has its own count.
    static int32_t LoggedAmmo = 0;
    static int32_t LoggedItems = 0;
    int32_t& Logged = TakesSlot(Definition) ? LoggedItems : LoggedAmmo;
    if (Logged < (TakesSlot(Definition) ? 20 : 3))
    {
        ++Logged;
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s uses %s %s (%d left)"), *GetName(), *(Count < 0 ? FString(L"all its") : FString::FromInt(Count)),
            Definition ? *reinterpret_cast<UObject*>(Definition)->GetName() : L"None", Remaining);
    }
    return true;
#else
    return false;
#endif
}

bool AFortAthenaAIBotController::RemoveInventoryItemHK(void* InventoryOwner, const FGuid& ItemGuid, int32_t Count, bool bForceRemoveFromQuickBars, bool bForceRemoval)
{
    AFortAthenaAIBotController* const Bot = reinterpret_cast<AFortAthenaAIBotController*>(static_cast<uint8_t*>(InventoryOwner) - InventoryOwnerInterfaceOffset);
    return Bot->RemoveInventoryItem(ItemGuid, Count, bForceRemoveFromQuickBars, bForceRemoval);
}

void AFortAthenaAIBotController::HookInventoryOwner()
{
#if WITH_SERVER_CODE
    UObject* const BotDefault = StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    void* const InventoryOwner = BotDefault && Natives::UObject_GetInterfaceAddress ? Natives::UObject_GetInterfaceAddress(BotDefault, UFortInventoryOwnerInterface::StaticClass()) : nullptr;
    const int32_t RemoveIndex = Natives::IFortInventoryOwnerInterface_RemoveInventoryItemIndex;
    if (!InventoryOwner || RemoveIndex < 0)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Finder: AFortAthenaAIBotController's IFortInventoryOwnerInterface not found (RemoveInventoryItem slot %d), bots keep what they use"), RemoveIndex);
        return;
    }
    InventoryOwnerInterfaceOffset = reinterpret_cast<uint8_t*>(InventoryOwner) - reinterpret_cast<uint8_t*>(BotDefault);
    void* const Stripped = (*reinterpret_cast<void***>(InventoryOwner))[RemoveIndex];
    if (!Finder::BodyIs(reinterpret_cast<uintptr_t>(Stripped), { 0x32, 0xC0, 0xC3 }))
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Finder: AFortAthenaAIBotController::RemoveInventoryItem (interface +0x%llX, slot 0x%X) isn't the stripped stub, left as it is"), InventoryOwnerInterfaceOffset, RemoveIndex);
        return;
    }
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* const Class = *It;
        UObject* const ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** const InterfaceVTable = ClassDefault ? *reinterpret_cast<void***>(reinterpret_cast<uint8_t*>(ClassDefault) + InventoryOwnerInterfaceOffset) : nullptr;
        if (InterfaceVTable && InterfaceVTable[RemoveIndex] == Stripped)
        {
            Hooks::SwapVTable(L"AFortAthenaAIBotController::RemoveInventoryItem", InterfaceVTable, RemoveIndex, reinterpret_cast<void*>(&RemoveInventoryItemHK));
        }
    }
#endif
}

void AFortAthenaAIBotController::HookSpawnerInventory()
{
#if WITH_SERVER_CODE
    // 13.00+: UFortAthenaAISpawnerDataComponent_InventoryBase::OnSpawned (0x1C973C0) gives a spawned bot its items
    // through the controller's IFortInventoryOwnerInterface: IsInventoryInitialized (+0x10), else CreateInventory (+0x18),
    // then InitializeInventory (+0x20) with GetInventoryItems. 21.40's interface vtable has the same slots 2-4.
    static UClass* const InventoryComponentClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAISpawnerDataComponent_InventoryBase");
    UObject* const BotDefault = InventoryComponentClass && StaticClass() && Member_Inventory.IsAvailable() ? StaticClass()->GetDefaultObject(false) : nullptr;
    void* const InventoryOwner = BotDefault && Natives::UObject_GetInterfaceAddress && UFortInventoryOwnerInterface::StaticClass()
        ? Natives::UObject_GetInterfaceAddress(BotDefault, UFortInventoryOwnerInterface::StaticClass()) : nullptr;
    if (!InventoryOwner)
    {
        if (InventoryComponentClass)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Finder: AFortAthenaAIBotController's IFortInventoryOwnerInterface not found, spawner bots get no items"));
        }
        return;
    }
    const ptrdiff_t InterfaceOffset = reinterpret_cast<uint8_t*>(InventoryOwner) - reinterpret_cast<uint8_t*>(BotDefault);
    if (InventoryOwnerInterfaceOffset >= 0 && InventoryOwnerInterfaceOffset != InterfaceOffset)
    {
        return;
    }
    InventoryOwnerInterfaceOffset = InterfaceOffset;
    void** const VTable = *reinterpret_cast<void***>(InventoryOwner);
    constexpr int32_t IsInitializedIndex = 2;
    constexpr int32_t CreateIndex = 3;
    constexpr int32_t InitializeIndex = 4;
    // The slots are checked by their bodies: IsInventoryInitialized reads Inventory through the interface (13.00
    // 0x1A8E080: mov rax, [rcx+218h]), CreateInventory is `xor al, al; ret`, and InitializeInventory (0x1A8CE10) calls
    // CreateInventory through [rax+18h] when there is no Inventory.
    const uintptr_t IsInitialized = reinterpret_cast<uintptr_t>(VTable[IsInitializedIndex]);
    const int32_t InventoryDisplacement = static_cast<int32_t>(Member_Inventory.GetOffsetChecked() - InterfaceOffset);
    const bool bIsInitializedFound = Finder::BodyIs(IsInitialized, { 0x48, 0x8B, 0x81 }) && *reinterpret_cast<const int32_t*>(IsInitialized + 3) == InventoryDisplacement;
    const bool bCreateStripped = Finder::BodyIs(reinterpret_cast<uintptr_t>(VTable[CreateIndex]), { 0x32, 0xC0, 0xC3 });
    const uintptr_t Initialize = reinterpret_cast<uintptr_t>(VTable[InitializeIndex]);
    bool bInitializeFound = false;
    if (Initialize && !Finder::IsStubFunction(Initialize))
    {
        for (const int32_t Displacement : Finder::DecodedVirtualCallDisplacements(Initialize))
        {
            bInitializeFound |= Displacement == CreateIndex * 8;
        }
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Finder: AFortAthenaAIBotController's IFortInventoryOwnerInterface (+0x%llX): IsInventoryInitialized %s, CreateInventory %s, InitializeInventory %s"),
        InterfaceOffset, bIsInitializedFound ? L"found" : L"not found", bCreateStripped ? L"stripped" : L"not the stub", bInitializeFound ? L"found" : L"not found");
    if (!bIsInitializedFound || !bCreateStripped || !bInitializeFound)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Finder: spawner bots' CreateInventory and InitializeInventory left as they are: spawner bots may get no items"));
        return;
    }
    void* const StrippedCreate = VTable[CreateIndex];
    void* const BuildInitialize = VTable[InitializeIndex];
    InitializeInventoryOG = reinterpret_cast<decltype(InitializeInventoryOG)>(BuildInitialize);
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* const Class = *It;
        UObject* const ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** const InterfaceVTable = ClassDefault ? *reinterpret_cast<void***>(reinterpret_cast<uint8_t*>(ClassDefault) + InterfaceOffset) : nullptr;
        if (InterfaceVTable && InterfaceVTable[CreateIndex] == StrippedCreate)
        {
            Hooks::SwapVTable(L"AFortAthenaAIBotController::CreateInventory", InterfaceVTable, CreateIndex, reinterpret_cast<void*>(&CreateInventoryHK));
        }
        if (InterfaceVTable && InterfaceVTable[InitializeIndex] == BuildInitialize)
        {
            Hooks::SwapVTable(L"AFortAthenaAIBotController::InitializeInventory", InterfaceVTable, InitializeIndex, reinterpret_cast<void*>(&InitializeInventoryHK));
        }
    }
#endif
}

#if WITH_SERVER_CODE
// The handler runs for every bot controller's pawn; Core's backport bots (8.20-10.40) drop theirs themselves. A death on the
// warmup island drops nothing, as a player's (AFortPlayerControllerAthena::DropInventoryOnDeath).
static bool ShouldDropItemsOnDeath(const AActor* ControllerOrPawn)
{
    UWorld* const World = ControllerOrPawn && FCoreAthenaBotManager::HasNativePlayerBots() ? ControllerOrPawn->GetWorld() : nullptr;
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    return GameState && GameState->GamePhase > EAthenaGamePhase::GetWarmup();
}
#endif

void AFortAthenaAIBotController::DropItemsOnDeathCall(const TArray<UFortWorldItem*>* Items, AFortPawn* DeadPawn, AFortInventory* InInventory, int32_t Unused)
{
#if WITH_SERVER_CODE
    if (Items && ShouldDropItemsOnDeath(DeadPawn))
    {
        AFortPlayerController::DropItemsAsPickups(*Items, DeadPawn, InInventory);
    }
#endif
}

TArray<AFortPickup*>* AFortAthenaAIBotController::DropItemsOnDeathReturningPickupsCall(TArray<AFortPickup*>* OutPickups, const TArray<UFortWorldItem*>* Items, AFortPawn* DeadPawn, AFortInventory* InInventory)
{
#if WITH_SERVER_CODE
    if (Items && OutPickups && ShouldDropItemsOnDeath(DeadPawn))
    {
        *OutPickups = AFortPlayerController::DropItemsAsPickups(*Items, DeadPawn, InInventory);
    }
#endif
    return OutPickups;
}

static void (*DropInventoryItemsOnDeathNative)(AFortAthenaAIBotController* This, void* Unused, AFortPawn* DeadPawn) = nullptr;
// The game state's mutators' say in an item: whether it drops (in: the item's own answer) and whether it is destroyed (16.00 0x42DF5E0).
static void (*ShouldDropOrDestroyItemNative)(AFortGameStateAthena* GameState, bool& bShouldDrop, bool& bShouldDestroy, AController* Controller, UFortWorldItemDefinition* Definition) = nullptr;

// The build's body still takes what is destroyed out of the inventory. What it had picked for the pickups is worked out again the
// same way. Unused was the caller's array for the pickups; the build no longer sets it at every call, so it isn't written.
// The mutators' say counts for a character too: Battle Lab's "Drop Items When Eliminated" at Off (PlaygroundMutator_ItemDropOverride,
// DropAllItemsOverride ForceKeep) keeps a duel's weapon from dropping. Its answer (16.00 0x43D4744) leaves out AI that isn't one of
// the match's players only with bRunForAthenaGameParticipantsOnly, which that mutator doesn't set (#1307).
void AFortAthenaAIBotController::DropInventoryItemsOnDeathCall(AFortAthenaAIBotController* This, void* Unused, AFortPawn* DeadPawn)
{
    DropInventoryItemsOnDeathNative(This, Unused, DeadPawn);
#if WITH_SERVER_CODE
    AFortInventory* const BotInventory = This->Inventory;
    if (!BotInventory || !ShouldDropItemsOnDeath(DeadPawn))
    {
        return;
    }
    UWorld* const World = This->GetWorld();
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    TArray<UFortWorldItem*> ItemsToDrop;
    int32_t Kept = 0;
    TArray<UFortWorldItem*>& Items = static_cast<FFortItemList&>(BotInventory->Inventory).ItemInstances;
    for (UFortWorldItem* const Item : Items)
    {
        FFortItemEntry* const Entry = Item ? &static_cast<FFortItemEntry&>(Item->ItemEntry) : nullptr;
        UFortWorldItemDefinition* const Definition = Entry ? Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Entry->ItemDefinition)) : nullptr;
        if (!Definition || !Definition->bCanBeDropped)
        {
            continue;
        }
        const bool bCanBeDropped = Item->CanBeDropped();
        bool bShouldDrop = bCanBeDropped;
        bool bShouldDestroy = false;
        if (GameState)
        {
            ShouldDropOrDestroyItemNative(GameState, bShouldDrop, bShouldDestroy, reinterpret_cast<AController*>(This), Definition);
        }
        if (bShouldDrop && !bShouldDestroy)
        {
            ItemsToDrop.Add(Item);
        }
        else if (bCanBeDropped && !bShouldDestroy)
        {
            ++Kept;
        }
    }
    static int32_t Logged = 0;
    if (Kept > 0 && Logged < 20)
    {
        ++Logged;
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s keeps %d item(s) on death, the game state's mutators say so"), *GetNameSafe(reinterpret_cast<UObject*>(This)), Kept);
    }
    AFortPlayerController::DropItemsAsPickups(ItemsToDrop, DeadPawn, BotInventory);
#endif
}

// One entry of a loot row: what the AI drops when its pawn's tags fit the query (or there is none).
struct FAILootInfoRowEntry
{
    DefineUnrealStruct(FAILootInfoRowEntry, FortniteGame)

    FGameplayTagQuery OptionalTagQuery;
    uint8_t bShouldDropInventoryOnDeath : 1;
    uint8_t bShouldDropLootOnDeath : 1;
    TArray<FName> LootTiers;
};
static_assert(sizeof(FAILootInfoRowEntry) == 0x60);

struct FFortAthenaAILootInfoDataTableRow
{
    DefineUnrealStruct(FFortAthenaAILootInfoDataTableRow, FortniteGame)

    // FTableRowBase's.
    void* VTable;
    TArray<FAILootInfoRowEntry> LootDroppingBehaviors;
};
static_assert(sizeof(FFortAthenaAILootInfoDataTableRow) == 0x18);

static void (*DropLootOnDeathNative)(AFortAthenaAIBotController* This, AFortPawn* DeadPawn) = nullptr;

void AFortAthenaAIBotController::DropLootOnDeathCall(AFortAthenaAIBotController* This, AFortPawn* DeadPawn)
{
    DropLootOnDeathNative(This, DeadPawn);
    This->SpawnLootTiersOnDeath(DeadPawn);
}

void AFortAthenaAIBotController::SpawnLootTiersOnDeath(AFortPawn* DeadPawn)
{
#if WITH_SERVER_CODE
    AActor* const PawnActor = reinterpret_cast<AActor*>(DeadPawn);
    UClass* const ComponentClass = UFortAthenaAIRuntimeParametersComponent::HasExtractedRuntimeParameters() ? UFortAthenaAIRuntimeParametersComponent::StaticClass() : nullptr;
    if (!ShouldDropItemsOnDeath(DeadPawn) || !ComponentClass || !UFortAthenaAIRuntimeParameters_Inventory::HasLootInfo())
    {
        return;
    }
    if (UFortAthenaNPCLoopStateComponent::HasSpawnOutsideTheLoop())
    {
        for (UActorComponent* const Component : PawnActor->GetComponentsByClass(UFortAthenaNPCLoopStateComponent::StaticClass()))
        {
            if (Component && static_cast<UFortAthenaNPCLoopStateComponent*>(Component)->bSpawnOutsideTheLoop)
            {
                return;
            }
        }
    }
    const TArray<UActorComponent*> Components = reinterpret_cast<const AActor*>(this)->GetComponentsByClass(ComponentClass);
    UClass* const ParametersClass = UFortAthenaAIRuntimeParameters_Inventory::StaticClass();
    UObject* const Parameters = Components.Num() > 0 ? static_cast<UFortAthenaAIRuntimeParametersComponent*>(Components[0])->GetOrCreateAIRuntimeParameters(ParametersClass) : nullptr;
    if (!Parameters || !Parameters->IsA(ParametersClass))
    {
        return;
    }
    const FDataTableRowHandle& LootInfo = static_cast<UFortAthenaAIRuntimeParameters_Inventory*>(Parameters)->LootInfo;
    const UDataTable* const Table = LootInfo.DataTable;
    const FName RowName = LootInfo.RowName;
    const FFortAthenaAILootInfoDataTableRow* const Row = Table && !RowName.IsNone() ? Table->FindRow<FFortAthenaAILootInfoDataTableRow>(RowName, TEXT("AFortAthenaAIBotController::DropLootOnDeath")) : nullptr;
    if (!Row)
    {
        return;
    }
    FGameplayTagContainer Tags;
    if (UAbilitySystemComponent* const AbilitySystem = DeadPawn->AbilitySystemComponent)
    {
        AbilitySystem->GetOwnedGameplayTags(Tags);
    }
    const FVector Location = PawnActor->GetTransform().GetLocation();
    for (const FAILootInfoRowEntry& Behavior : Row->LootDroppingBehaviors)
    {
        if (!Behavior.bShouldDropLootOnDeath || (!Behavior.OptionalTagQuery.IsEmpty() && !Behavior.OptionalTagQuery.Matches(Tags)))
        {
            continue;
        }
        for (const FName& LootTier : Behavior.LootTiers)
        {
            // The arguments of 15.50's call (0x1FD26A3): no stack limit, tossed, source type 0x10, source 0.
            UFortKismetLibrary::K2_SpawnPickupInWorldWithLootTier(reinterpret_cast<UObject*>(this), LootTier, Location, 0, true, 0x10, 0);
        }
    }
#endif
}

void AFortAthenaAIBotController::HookDropInventoryItemsOnDeath()
{
#if WITH_SERVER_CODE
    // DropLootOnDeath (16.00 0x404E584) calls it for a loot row that drops the inventory and for a bot without a row. Its log is in
    // the row's lookup (0x4044490), a function of its own.
    if (!Finder::HasColdPieces() || !Member_Inventory.IsAvailable())
    {
        return;
    }
    TArray<uintptr_t> Callers;
    for (const uintptr_t Ref : Finder::StringRefs(L"AFortAthenaAIBotController::DropLootOnDeath"))
    {
        const uintptr_t Owner = Finder::FunctionStart(Ref);
        Callers.AddUnique(Owner);
        for (const uintptr_t Call : Owner ? Finder::CallsTo(Owner, true) : std::vector<uintptr_t>())
        {
            Callers.AddUnique(Finder::FunctionStart(Call));
        }
    }
    // The drop reads the controller's inventory and has one call with an object as its fifth argument, the mutators' say:
    // mov qword ptr [rsp+20h], r64 (0x404E424, the call at 0x404E42C).
    static constexpr int32_t FifthArgument[] = { 0x48, 0x89, -1, 0x24, 0x20 };
    TArray<uintptr_t> Checked;
    uintptr_t Drop = 0;
    uintptr_t ShouldDrop = 0;
    int32_t Matches = 0;
    for (const uintptr_t Caller : Callers)
    {
        for (const std::pair<uintptr_t, uintptr_t>& Call : Caller ? Finder::DecodedDirectCalls(Caller) : std::vector<std::pair<uintptr_t, uintptr_t>>())
        {
            if (Checked.Contains(Call.second) || !Finder::ReadsMemberAt(Call.second, static_cast<int32_t>(Member_Inventory.GetOffsetChecked())))
            {
                continue;
            }
            Checked.Add(Call.second);
            uintptr_t Target = 0;
            int32_t Targets = 0;
            for (const std::pair<uintptr_t, uintptr_t>& Inner : Finder::DecodedDirectCalls(Call.second))
            {
                if (Finder::FindBytes(Inner.first - 0x18, Inner.first, FifthArgument, std::size(FifthArgument)))
                {
                    Target = Inner.second;
                    ++Targets;
                }
            }
            if (Targets == 1)
            {
                Drop = Call.second;
                ShouldDrop = Target;
                ++Matches;
            }
        }
    }
    if (Matches != 1)
    {
        UE_LOG(LogAthenaBots, Warning, TEXT("Finder: the AI's drop on death not found (%d functions fit), it drops nothing"), Matches);
        return;
    }
    DropInventoryItemsOnDeathNative = reinterpret_cast<decltype(DropInventoryItemsOnDeathNative)>(Drop);
    ShouldDropOrDestroyItemNative = reinterpret_cast<decltype(ShouldDropOrDestroyItemNative)>(ShouldDrop);
    // Each found before the first is redirected. DropLootOnDeath's one call is in the pawn's death handler (0x405B75E).
    const uintptr_t DropLootOnDeath = Finder::FunctionStart(Finder::CallsTo(Drop, true).front());
    const std::vector<uintptr_t> LootCalls = DropLootOnDeath ? Finder::CallsTo(DropLootOnDeath, true) : std::vector<uintptr_t>();
    for (const uintptr_t Call : Finder::CallsTo(Drop, true))
    {
        Hooks::RedirectCall(L"AFortAthenaAIBotController's inventory drop on death", reinterpret_cast<uint8_t*>(Call), reinterpret_cast<void*>(&DropInventoryItemsOnDeathCall));
    }
    const UScriptStruct* const EntryStruct = FAILootInfoRowEntry::StaticStruct();
    if (LootCalls.size() != 1 || !EntryStruct || EntryStruct->GetStructureSize() != static_cast<int32_t>(sizeof(FAILootInfoRowEntry)))
    {
        UE_LOG(LogAthenaBots, Warning, TEXT("Finder: AFortAthenaAIBotController::DropLootOnDeath has %d calls, the AI's loot tiers don't drop"), static_cast<int32_t>(LootCalls.size()));
        return;
    }
    DropLootOnDeathNative = reinterpret_cast<decltype(DropLootOnDeathNative)>(DropLootOnDeath);
    Hooks::RedirectCall(L"AFortAthenaAIBotController::DropLootOnDeath", reinterpret_cast<uint8_t*>(LootCalls.front()), reinterpret_cast<void*>(&DropLootOnDeathCall));
#endif
}

// The characters' guns' ammunition (Loot_Gibson_Type01 to 05). To 15.21 their pawn's Blueprint drops it
// (BP_PlayerPawn_NonParticipant's OnDeathServer) and no AILootOnDeathDataTable is in the packages; from 15.30 the table is, and
// 15.50's BP_PlayerPawn_Tandem empties OnDeathServer, so it's never both.
TArray<AFortPickup*>* AFortAthenaAIBotController::SpawnLootTierOnDeathCall(TArray<AFortPickup*>* OutPickups, AFortAthenaAIBotController* This, FName LootTierName, const FVector& Position, int32_t OverrideMaxStackCount, bool bToss,
    uint8_t SourceType, uint8_t Source)
{
    new (OutPickups) TArray<AFortPickup*>();
#if WITH_SERVER_CODE
    if (ShouldDropItemsOnDeath(reinterpret_cast<const AActor*>(This)))
    {
        *OutPickups = UFortKismetLibrary::K2_SpawnPickupInWorldWithLootTier(reinterpret_cast<UObject*>(This), LootTierName, Position, OverrideMaxStackCount, bToss, SourceType, Source);
    }
#endif
    return OutPickups;
}

bool AFortAthenaAIBotController::ExitAircraftCall(AFortAthenaAIBotController* This)
{
    return This->ExitAircraft();
}

#if WITH_SERVER_CODE
static bool FindGetOrCreateAIEvaluator(int32_t AIEvaluatorsOffset)
{
    if (Natives::AFortAthenaAIBotController_GetOrCreateAIEvaluator)
    {
        return true;
    }
    // Default objects missing as the server starts are no answer: asked again at the first use.
    UClass* const ServiceClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaBTService_AIEvaluator");
    UObject* const ServiceDefault = ServiceClass ? ServiceClass->GetDefaultObject(false) : nullptr;
    UClass* const ParentClass = ServiceClass ? ServiceClass->GetSuperClass() : nullptr;
    UObject* const ParentDefault = ParentClass ? ParentClass->GetDefaultObject(false) : nullptr;
    return ServiceDefault && ParentDefault
        && Finder::ResolveGetOrCreateAIEvaluatorLive(*reinterpret_cast<void***>(ServiceDefault), *reinterpret_cast<void***>(ParentDefault), 0x5B, AIEvaluatorsOffset);
}
#endif

void AFortAthenaAIBotController::HookCallSites()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked || !StaticClass())
    {
        return;
    }
    bHooked = true;
    if (Natives::AFortAthenaAIBotController_ExitAircraftCall && Natives::AFortAthenaAIBotController_ExitAircraft)
    {
        Hooks::RedirectCall(L"AFortAthenaAIBotController::ExitAircraft", Natives::AFortAthenaAIBotController_ExitAircraftCall, reinterpret_cast<void*>(&ExitAircraftCall));
    }
    // The bots' restart where the playlist skips the aircraft: without the redirect the list stays empty.
    UClass* const SpawnInAirClass = AFortGameModeAthena::HasServerBotManager() && HasPlayerBotPawn() ? FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaMutator_SpawnInAir") : nullptr;
    UClass* const MutatorClass = SpawnInAirClass ? FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaMutator") : nullptr;
    UObject* const SpawnInAirDefault = SpawnInAirClass ? SpawnInAirClass->GetDefaultObject(false) : nullptr;
    UObject* const MutatorDefault = MutatorClass ? MutatorClass->GetDefaultObject(false) : nullptr;
    if (SpawnInAirDefault && MutatorDefault
        && Finder::ResolveBotRestartInAirLive(*reinterpret_cast<void***>(SpawnInAirDefault), *reinterpret_cast<void***>(MutatorDefault), 0x130, AFortGameModeAthena::ServerBotManagerOffset(),
            PlayerBotPawnOffset(), FFortServerBotInfo::StaticStruct() ? FFortServerBotInfo::StaticStruct()->GetStructureSize() : 0)
        && !Hooks::RedirectCall(L"AFortAthenaAIBotController::RestartInAir", Natives::AFortAthenaAIBotController_RestartInAirPenaltyCall, reinterpret_cast<void*>(&RestartInAirPenaltyCall)))
    {
        Natives::UFortServerBotManagerAthena_PlayerBotsRestartLeftOffset = -1;
    }
    UAthenaAISystem::HookStartPlay();
    UFortAthenaAIBotCustomizationData::HookSpawnBotCall();
    UFortAthenaAISpawnerDataComponent_CosmeticLibrary::HookVTables();
    UFortAthenaAISpawnerDataComponent_AIBotSkillset::HookVTables();
    // Looting's compiled-out pieces. What they run checks for Epic's own bots, so a build on Core's backport (whose bots
    // are this class too) is left as it was.
    UClass* const PickUpLootClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaBTService_PickUpLoot");
    UClass* const ServiceClass = FindObject<UClass>(nullptr, L"/Script/AIModule.BTService");
    UObject* const PickUpLootDefault = PickUpLootClass ? PickUpLootClass->GetDefaultObject(false) : nullptr;
    UObject* const ServiceDefault = ServiceClass ? ServiceClass->GetDefaultObject(false) : nullptr;
    if (PickUpLootDefault && Member_PlayerBotPawn.IsAvailable() && Member_Inventory.IsAvailable()
        && Finder::ResolvePhoebeLootLive(*reinterpret_cast<void***>(PickUpLootDefault), ServiceDefault ? *reinterpret_cast<void***>(ServiceDefault) : nullptr, 0x70,
            Member_PlayerBotPawn.GetOffsetChecked(), Member_Inventory.GetOffsetChecked()))
    {
        UAthenaAIServiceLoot::HookCallSites();
        if (Natives::AFortAthenaAIBotController_DropItemsOnDeathCall)
        {
            Hooks::RedirectCall(L"AFortPlayerController::DropItemsAsPickups", Natives::AFortAthenaAIBotController_DropItemsOnDeathCall,
                Natives::bAFortAthenaAIBotController_DropItemsOnDeathReturnsPickups ? reinterpret_cast<void*>(&DropItemsOnDeathReturningPickupsCall) : reinterpret_cast<void*>(&DropItemsOnDeathCall));
        }
        if (Natives::AFortAthenaAIBotController_SpawnLootTierOnDeathCall)
        {
            Hooks::RedirectCall(L"UFortKismetLibrary::K2_SpawnPickupInWorldWithLootTier", Natives::AFortAthenaAIBotController_SpawnLootTierOnDeathCall, reinterpret_cast<void*>(&SpawnLootTierOnDeathCall));
        }
        // 8.51 and 10.40 (CL-9380822) have the service but no InteractContextInfo on the controller for its observer to read.
        if (Member_InteractContextInfo.IsAvailable())
        {
            UFortAthenaBTService_PickUpLoot::HookObserver();
        }
        HookInventoryOwner();
    }
    if (!Natives::AFortAthenaAIBotController_DropItemsOnDeathCall)
    {
        HookDropInventoryItemsOnDeath();
    }
    HookSpawnerInventory();
    // The evaluators whose initialisation caches the server bot manager from the stripped getter: Loot (11.00+) and
    // ReachBeacon (11.40+; both derive from Movement).
    UClass* const MovementEvaluatorClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotEvaluator_Movement");
    UObject* const MovementEvaluatorDefault = MovementEvaluatorClass ? MovementEvaluatorClass->GetDefaultObject(false) : nullptr;
    static const wchar_t* const EvaluatorClassNames[][3] = {
        { L"/Script/FortniteGame.FortAthenaAIBotEvaluator_Loot", L"UFortAthenaAIBotEvaluator_Loot", L"UFortAthenaAIBotEvaluator_Loot GetServerBotManager" },
        { L"/Script/FortniteGame.FortAthenaAIBotEvaluator_ReachBeacon", L"UFortAthenaAIBotEvaluator_ReachBeacon", L"UFortAthenaAIBotEvaluator_ReachBeacon GetServerBotManager" },
    };
    for (const auto& [ClassPath, ClassName, HookName] : EvaluatorClassNames)
    {
        UClass* const EvaluatorClass = FindObject<UClass>(nullptr, ClassPath);
        UObject* const EvaluatorDefault = EvaluatorClass ? EvaluatorClass->GetDefaultObject(false) : nullptr;
        UProperty* const CachedServerManagerProperty = EvaluatorClass ? EvaluatorClass->FindPropertyByName(FName(L"CachedServerManager", FNAME_Find)) : nullptr;
        if (!EvaluatorDefault || !CachedServerManagerProperty)
        {
            continue;
        }
        if (uint8_t* const Call = Finder::EvaluatorServerBotManagerCall(ClassName, *reinterpret_cast<void***>(EvaluatorDefault),
                MovementEvaluatorDefault ? *reinterpret_cast<void***>(MovementEvaluatorDefault) : nullptr, 0x70, CachedServerManagerProperty->GetOffset_ForInternal()))
        {
            UFortServerBotManagerAthena::HookEvaluatorCall(HookName, Call);
        }
        else if (Finder::HasColdPieces())
        {
            const int32_t ManagerOffset = CachedServerManagerProperty->GetOffset_ForInternal();
            uint8_t* ParentCall = nullptr;
            uint8_t* const Clear = Finder::EvaluatorServerBotManagerClear(ClassName, *reinterpret_cast<void***>(EvaluatorDefault),
                MovementEvaluatorDefault ? *reinterpret_cast<void***>(MovementEvaluatorDefault) : nullptr, 0x70, ManagerOffset, ParentCall);
            if (Clear)
            {
                UFortServerBotManagerAthena::HookEvaluatorClear(HookName, Clear, ParentCall, ManagerOffset);
            }
        }
    }
    // 13.00's SpawnAI (CL-13649278 0x1E55B20) runs each spawner data component's OnSpawned (0x1C95A30), and the team step
    // (UAthenaAIServicePlayerBots::AssignTeamAndSquad in 21.40; 0x1E302B0: PlaceBotOnTeam, then AddToAliveBots) is run by
    // the affiliation component's, which first asks the stripped getter for the manager: with none it logged "Fail to set
    // Affiliation" and the playlist's Phoebe bots had no team, no squad and no place in AliveBots, so PlayerBotsLeft was 0
    // and the first bot out ended the match. 12.61 and older have no such component (their ConfigureBot runs the step).
    UClass* const AffiliationClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAISpawnerDataComponent_AIBotAffiliation");
    UObject* const AffiliationDefault = AffiliationClass ? AffiliationClass->GetDefaultObject(false) : nullptr;
    UClass* const AffiliationSuper = AffiliationClass ? AffiliationClass->GetSuperClass() : nullptr;
    UObject* const AffiliationSuperDefault = AffiliationSuper ? AffiliationSuper->GetDefaultObject(false) : nullptr;
    if (uint8_t* const Call = AffiliationDefault ? Finder::SpawnerComponentServerBotManagerCall(L"UFortAthenaAISpawnerDataComponent_AIBotAffiliation::OnSpawned",
            *reinterpret_cast<void***>(AffiliationDefault), AffiliationSuperDefault ? *reinterpret_cast<void***>(AffiliationSuperDefault) : nullptr, 0x50) : nullptr)
    {
        UFortServerBotManagerAthena::HookAffiliationCall(L"UFortAthenaAISpawnerDataComponent_AIBotAffiliation::OnSpawned GetServerBotManager", Call);
    }
    else if (AffiliationDefault)
    {
        UFortAthenaAISpawnerDataComponent_AIBotAffiliation::HookOnSpawned();
    }
    // 13.20's Marauders (AFortAthenaMutator_Gibson::RequestSpawnSquadMember 0xAD3930) spawn through UAthenaAISpawner, not
    // SpawnAI, which registered them on 13.00. With the manager the spawner registers each pawn as SpawnAI does (0x1EC2CB0).
    if (uint8_t* const Call = Finder::AISpawnerServerBotManagerCall())
    {
        UFortServerBotManagerAthena::HookEvaluatorCall(L"UAthenaAISpawner::ProcessPendingSpawnRequests GetServerBotManager", Call);
    }
    else if (HasPlayerBotPawn() && Member_CachedBotManager.IsAvailable())
    {
        uintptr_t RegisterPawn = 0;
        if (uint8_t* const RequestCall = Finder::AISpawnerSpawnRequestCall(PlayerBotPawnOffset(), Member_CachedBotManager.GetOffsetChecked(), RegisterPawn))
        {
            UFortServerBotManagerAthena::HookSpawnRequestCall(RequestCall, RegisterPawn);
        }
    }
    // 13.00+: found now, before a match. OverrideSkill is two scans of the whole code (0.28 to 0.42 s, spent as the first
    // bot spawned with players in the warmup), GetOrCreateAIEvaluator 0.07 to 0.14 s (spent as the last bot was in).
    if (AffiliationDefault && Member_Skill.IsAvailable())
    {
        Finder::ResolveBotOverrideSkillLive(Member_Skill.GetOffsetChecked());
    }
    if (AffiliationDefault && AIEvaluatorsOffset() > 0)
    {
        FindGetOrCreateAIEvaluator(AIEvaluatorsOffset());
    }
    if (!Member_CachedBotManager.IsAvailable() || !Member_BotPlayerName.IsAvailable())
    {
        return;
    }
    bool bTakesAccountId = false;
    if (uint8_t* const Call = Finder::BotPlayerNameCall(Member_CachedBotManager.GetOffsetChecked(), Member_BotPlayerName.GetOffsetChecked(), bTakesAccountId))
    {
        UFortServerBotManagerAthena::HookGetBotNameCall(Call, bTakesAccountId);
    }
    else if (Finder::HasColdPieces())
    {
        uint8_t Arguments[15] = {};
        uint8_t* Return = nullptr;
        if (uint8_t* const Site = Finder::InlinedBotPlayerNameSite(Member_CachedBotManager.GetOffsetChecked(), Member_BotPlayerName.GetOffsetChecked(), Arguments, Return))
        {
            UFortServerBotManagerAthena::HookInlinedGetBotName(Site, Arguments, Return);
        }
    }
#endif
}

void AFortAthenaAIBotController::SetStartupInventoryCall(AFortAthenaAIBotController* This, UFortAthenaAIBotInventoryItems* InStartupInventory)
{
    if (HasStartupInventory())
    {
        This->SetStartupInventory(InStartupInventory);
    }
    else
    {
        SetStartupInventoryOG(This, InStartupInventory);
    }
    // Every bot of Epic's bot manager is configured with its pawn possessed, whenever it spawns: 10.40's Combine bots come
    // after the last phase change, where the game mode binds the match's pawns (#882).
    BindPossessedPawnDied(This, Cast<AFortPawn>(reinterpret_cast<UObject*>(This->GetPawn())));
    // 13.00+: the island's navigation data is built around Epic's bots first (nothing on older builds).
    UAthenaNavSystem::RegisterPlayerBotNavigationInvoker(reinterpret_cast<AActor*>(This->GetPawn()));
    This->BindDestroyed();
    // A bot spawned after the bus has left starts the match with this pawn.
    This->NotifyPawnLoaded();
}

void AFortAthenaAIBotController::HookCallSite(uint8_t* Call)
{
    SetStartupInventoryOG = reinterpret_cast<decltype(SetStartupInventoryOG)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Call), 1, 5));
    Hooks::RedirectCall(L"AFortAthenaAIBotController::SetStartupInventory", Call, reinterpret_cast<void*>(&SetStartupInventoryCall));
    // Each configured bot binds it (SetStartupInventoryCall); added here already, as the configure step is hooked.
    AddHandleDestroyed();
}

void AFortAthenaAIBotController::HookConfigureCalls()
{
#if WITH_SERVER_CODE
    if (!StaticClass() || HasStartupInventory() || SetStartupInventoryOG || !Member_StartupInventory.IsAvailable())
    {
        return;
    }
    for (uint8_t* Call : Finder::BotManagerSetStartupInventoryCalls(StartupInventoryOffset()))
    {
        HookCallSite(Call);
    }
#endif
}

static AFortPlayerStateAthena* AthenaStateOf(AController* Controller)
{
    return Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
}

DEFINE_FUNCTION(AFortAthenaAIBotController::execOnPossesedPawnDied)
{
    // Read by name: OnDied's signature (11.00 CL-9603448: DamagedActor, Damage, InstigatedBy, DamageCauser, HitLocation,
    // FHitComponent, BoneName, Momentum) isn't the same in every build.
    const uint8_t* Locals = P_STACK.Locals;
    const auto Object = [Locals](const wchar_t* Name) -> UObject*
    {
        UProperty* Property = Locals && PossesedPawnDiedFunction ? PossesedPawnDiedFunction->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
        return Property && Property->ElementSize == sizeof(UObject*) ? *Property->ContainerPtrToValuePtr<UObject*>(Locals) : nullptr;
    };
    UObject* const DamagedActor = Object(L"DamagedActor");
    UObject* const InstigatedBy = Object(L"InstigatedBy");
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaAIBotController*>(Context)->OnPossesedPawnDied(reinterpret_cast<AActor*>(DamagedActor), Cast<AController>(InstigatedBy));
    P_NATIVE_END;
}

void AFortAthenaAIBotController::BindPossessedPawnDied(AController* Controller, AFortPawn* Pawn)
{
#if WITH_SERVER_CODE
    // 11.00's OnPossess (CL-9562734 0x10A0F20) binds only OnAgentDBNO and two native handlers to the pawn (0x109F430, the
    // bot manager's dead-bot bookkeeping, takes no damage information), and the server stores no bot's elimination:
    // ClientReportKill has no caller left, and the only DeathInfo store with bInitialized is the knock's (0x13A6BE0,
    // bDBNO true). 21.40 does it in OnPossesedPawnDied, a UFUNCTION 11.00 doesn't have, bound to OnDied in OnPossess
    // (intact, so not hooked): Core adds it to the class and binds it in the bot manager's configure step, right after the
    // possession (SetStartupInventoryCall), where the bot is possessed again (NotifyPawnLoaded), and where the game mode binds the
    // match's pawns. For Epic's own bots only:
    // Core's backport has controllers of this class too and stores its bots' deaths itself.
    // 11.20 (CL-10297577) has the UFUNCTION (0x113D200) and binds it in OnPossess (0x113D2B0), but the client's body only
    // picks whom the dead bot spectates and runs the dead-bot handler 11.00 bound natively (0x113B6B0): still no DeathInfo,
    // ClientReportKill or kill (#916). That body stays; Core's half is a second function beside it on the same delegate.
    AFortAthenaAIBotController* Bot = Pawn ? Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(Controller)) : nullptr;
    if (!Bot || FCoreAthenaBotManager::IsBotPawn(reinterpret_cast<UObject*>(Pawn)) || !AFortPlayerStateAthena::HasSetDeathInfo())
    {
        return;
    }
    static const bool bAdded = []
    {
        UClass* Class = StaticClass();
        const bool bBuildHasFunction = Class->FindFunctionByName(FName(L"OnPossesedPawnDied", FNAME_Find)) != nullptr;
        const wchar_t* const FunctionName = bBuildHasFunction ? L"CoreOnPossesedPawnDied" : L"OnPossesedPawnDied";
        const UFunction* Signature = AFortPawn::StaticClass()->FindDelegateSignature(L"OnDied");
        PossesedPawnDiedFunction = Signature ? Class->AddNativeFunction(FunctionName, &execOnPossesedPawnDied, Signature) : nullptr;
        // Now rather than at the match's last death (RemoveFromAliveBotsWithFinisher).
        Finder::ResolveRemoveFromAliveBotsLive();
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: AFortAthenaAIBotController::%s %s%s"), FunctionName, bBuildHasFunction ? L"(the build's own OnPossesedPawnDied stores no death) " : L"", PossesedPawnDiedFunction
            ? L"added: a bot's death is stored in its player state (the kill feed)" : L"couldn't be added (no OnDied signature or UClass::FuncMap): bots' deaths have no kill feed line");
        return PossesedPawnDiedFunction != nullptr;
    }();
    FMulticastScriptDelegate& OnDied = Pawn->OnDied;
    if (!bAdded || OnDied.IsAlreadyBound(Bot, PossesedPawnDiedFunction->GetFName()))
    {
        return;
    }
    // Chapter 2's Combine reports no course bot's elimination, 10.40's does: footage of 4 November 2019 (11.10) has neither
    // the kill feed line nor "ELIMINATED", Season X's has both (#882). No client rule was found that hides it, so it was the
    // server's; 11.00 and 11.01 doing as 11.10 is a best guess. The course goes on without this handler: each
    // AthenaCrucibleSpawner binds its own OnDied_Bind to the pawn, which triggers its linked spawners.
    if (FCoreAthenaBotManager::HasNativePlayerBots() && AFortAthenaMutator_Crucible::IsInWorld(reinterpret_cast<UObject*>(Pawn)))
    {
        static bool bLogged = false;
        if (!bLogged)
        {
            bLogged = true;
            UE_LOG(LogAthenaBots, Log, TEXT("The Combine: the course bots' deaths aren't reported (no kill feed line, no elimination), as in Chapter 2"));
        }
        return;
    }
    // 12.00 to 14.60: ahead of the build's own, which OnPossess has just bound (12.00 0x1527ABC, 14.60 0x1D6A04D) and which
    // takes the bot out of the match (12.61 OnAgentDied 0x1692470, OnAgentGameOver 0x1A3B4A0, RemoveFromAliveBots 0x194D860)
    // without who finished it (RemoveFromAliveBotsWithFinisher). 15.00's pawn calls the build's own after the broadcast, so
    // this is the order from there on. 11.20 to 11.31 keep theirs: nothing hands the finisher on there.
    if (Finder::ResolveRemoveFromAliveBotsLive())
    {
        OnDied.AddUniqueDynamicBefore(Bot, PossesedPawnDiedFunction->GetFName(), FName(L"OnPossesedPawnDied"));
        return;
    }
    OnDied.AddUniqueDynamic(Bot, PossesedPawnDiedFunction->GetFName());
#endif
}

DEFINE_FUNCTION(AFortAthenaAIBotController::execHandleDestroyed)
{
    P_GET_OBJECT(AActor, DestroyedActor);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaAIBotController*>(Context)->HandleDestroyed(DestroyedActor);
    P_NATIVE_END;
}

void AFortAthenaAIBotController::HandleDestroyed(AActor* DestroyedActor)
{
#if WITH_SERVER_CODE
    UClass* const LootClass = UFortAthenaAIBotEvaluator_Loot::StaticClass();
    if (!LootClass || !Member_AIEvaluators.IsAvailable())
    {
        return;
    }
    UBehaviorTreeComponent* const OwnerComp = reinterpret_cast<UBehaviorTreeComponent*>(BrainOf(reinterpret_cast<AActor*>(this)));
    int32_t DeInitialized = 0;
    for (UObject* Evaluator : GetMember_AIEvaluators())
    {
        if (Evaluator && Evaluator->IsA(LootClass))
        {
            reinterpret_cast<UFortAthenaAIBotEvaluator_Loot*>(Evaluator)->OnDeInit(OwnerComp);
            ++DeInitialized;
        }
    }
    static int32_t Logged = 0;
    if (DeInitialized > 0 && Logged < 3)
    {
        ++Logged;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is destroyed: its %d loot evaluator%s let go of its inventory delegates (UFortAthenaAIBotEvaluator_Loot::OnDeInit)%s"), *GetName(),
            DeInitialized, DeInitialized == 1 ? L"" : L"s", Logged == 3 ? L" (no more of these lines)" : L"");
    }
#endif
}

UActorComponent* AFortAthenaAIBotController::GetNpcPatrollingComponent()
{
    static UClass* const PatrollingClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaNpcPatrollingComponent");
    if (!PatrollingClass)
    {
        return nullptr;
    }
    const TArray<UActorComponent*> OnController = GetComponentsByClass(PatrollingClass);
    if (OnController.Num() > 0)
    {
        return OnController[0];
    }
    APawn* const BotPawn = Pawn;
    const TArray<UActorComponent*> OnPawn = BotPawn ? BotPawn->GetComponentsByClass(PatrollingClass) : TArray<UActorComponent*>();
    return OnPawn.Num() > 0 ? OnPawn[0] : nullptr;
}

UObject* AFortAthenaAIBotController::GetOrCreateAIEvaluator(UClass* EvaluatorClass)
{
#if WITH_SERVER_CODE
    void* const Owner = Member_AIEvaluators.IsAvailable() ? static_cast<void*>(this) : GetAIEvaluatorComponent();
    const bool bFound = Owner && AIEvaluatorsOffset() > 0 && FindGetOrCreateAIEvaluator(AIEvaluatorsOffset());
    return bFound && EvaluatorClass ? Natives::AFortAthenaAIBotController_GetOrCreateAIEvaluator(Owner, EvaluatorClass) : nullptr;
#else
    return nullptr;
#endif
}

UFortAthenaAIEvaluatorComponent* AFortAthenaAIBotController::GetAIEvaluatorComponent() const
{
    if (!UFortAthenaAIEvaluatorComponent::HasAIEvaluators())
    {
        return nullptr;
    }
    const TArray<UActorComponent*> Components = GetComponentsByClass(UFortAthenaAIEvaluatorComponent::StaticClass());
    return Components.Num() > 0 ? static_cast<UFortAthenaAIEvaluatorComponent*>(Components[0]) : nullptr;
}

TArray<UObject*> AFortAthenaAIBotController::GetAIEvaluators() const
{
    if (Member_AIEvaluators.IsAvailable())
    {
        return AIEvaluators;
    }
    const UFortAthenaAIEvaluatorComponent* const Component = GetAIEvaluatorComponent();
    return Component ? Component->AIEvaluators : TArray<UObject*>();
}

int32_t AFortAthenaAIBotController::AIEvaluatorsOffset()
{
    if (Member_AIEvaluators.IsAvailable())
    {
        return Member_AIEvaluators.GetOffsetChecked();
    }
    return UFortAthenaAIEvaluatorComponent::HasAIEvaluators() ? UFortAthenaAIEvaluatorComponent::AIEvaluatorsOffset() : -1;
}

bool AFortAthenaAIBotController::AddHandleDestroyed()
{
#if WITH_SERVER_CODE
    static const bool bAdded = []
    {
        UClass* const LootClass = UFortAthenaAIBotEvaluator_Loot::StaticClass();
        UObject* const LootDefault = LootClass ? LootClass->GetDefaultObject(false) : nullptr;
        UClass* const ParentClass = LootClass ? LootClass->GetSuperClass() : nullptr;
        UObject* const ParentDefault = ParentClass ? ParentClass->GetDefaultObject(false) : nullptr;
        const UProperty* const ControllerProperty = LootClass ? LootClass->FindPropertyByName(FName(L"CachedBotController", FNAME_Find)) : nullptr;
        // Not from 14.00 on: the evaluators' component there calls OnDeInit itself as it ends (UFortAthenaAIEvaluatorComponent).
        if (!LootDefault || !ControllerProperty || !Member_AIEvaluators.IsAvailable() || !AActor::HasOnDestroyed()
            || !Finder::ResolveLootEvaluatorControllerDelegatesLive(*reinterpret_cast<void***>(LootDefault), ParentDefault ? *reinterpret_cast<void***>(ParentDefault) : nullptr, 0x70,
                ControllerProperty->GetOffset_ForInternal(), LootClass->GetPropertiesSize(), StaticClass()->GetPropertiesSize()))
        {
            return false;
        }
        const UFunction* const Signature = AActor::StaticClass()->FindDelegateSignature(L"OnDestroyed");
        HandleDestroyedFunction = Signature ? StaticClass()->AddNativeFunction(L"CoreHandleDestroyed", &execHandleDestroyed, Signature) : nullptr;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: AFortAthenaAIBotController::CoreHandleDestroyed %s"), HandleDestroyedFunction
            ? L"added: a destroyed bot's loot evaluators let go of its delegates (UFortAthenaAIBotEvaluator_Loot::OnDeInit)"
            : L"couldn't be added (no OnDestroyed signature or UClass::FuncMap): a loot evaluator outliving its bot's controller reads a null one in its BeginDestroy");
        return HandleDestroyedFunction != nullptr;
    }();
    return bAdded;
#else
    return false;
#endif
}

void AFortAthenaAIBotController::BindDestroyed()
{
    if (AddHandleDestroyed())
    {
        OnDestroyed.AddUniqueDynamic(this, HandleDestroyedFunction->GetFName());
    }
}

DEFINE_FUNCTION(AFortAthenaAIBotController::execCoreOnFortPlayerDied)
{
    // OnFortPlayerDied's one parameter (9.41: FortPlayerPawnAthena), the pawn that died.
    UObject* DeadPawn = nullptr;
    UProperty* Property = P_STACK.Locals && CoreFortPlayerDiedFunction ? CoreFortPlayerDiedFunction->FindPropertyByName(FName(L"FortPlayerPawnAthena", FNAME_Find)) : nullptr;
    if (!Property && P_STACK.Locals && CoreFortPlayerDiedFunction)
    {
        Property = CoreFortPlayerDiedFunction->GetChildProperties();
    }
    if (Property && Property->ElementSize == sizeof(UObject*))
    {
        DeadPawn = *Property->ContainerPtrToValuePtr<UObject*>(P_STACK.Locals);
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    FCoreAthenaBotManager* const Manager = FCoreAthenaBotManager::Get();
    if (FCoreAthenaBotController* const Bot = Manager && DeadPawn ? Manager->FindBot(DeadPawn) : nullptr)
    {
        Bot->OnFortPlayerDied(Cast<AFortPlayerPawnAthena>(DeadPawn));
    }
    else
    {
        static_cast<AFortAthenaAIBotController*>(Context)->OnFortPlayerDied(Cast<AFortPlayerPawnAthena>(DeadPawn));
    }
    P_NATIVE_END;
}

void AFortAthenaAIBotController::OnFortPlayerDied(AFortPlayerPawnAthena* DeadPawn)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* const State = AthenaStateOf(this);
    if (!DeadPawn || !State || !AFortPlayerStateAthena::HasEliminator() || !FDeathInfo::HasDowner() || !FDeathInfo::HasInitialized())
    {
        return;
    }
    FDeathInfo& DeathInfo = State->DeathInfo;
    // Finished while down: the knock stored its downer, whose elimination it is (OnPossesedPawnDied).
    if (!(DeathInfo.bInitialized && DeathInfo.bDBNO && DeadPawn->bIsDBNO))
    {
        AFortPlayerStateAthena* const Eliminator = FCoreAthenaBotController::GetLastDamager(DeadPawn, State);
        DeathInfo.FinisherOrDowner = reinterpret_cast<AActor*>(Eliminator ? Eliminator : State);
        DeathInfo.Downer = reinterpret_cast<AActor*>(Eliminator);
        DeathInfo.bDBNO = false;
        DeathInfo.bInitialized = true;
    }
    AFortPlayerStateAthena* const Paid = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<AActor*>(DeathInfo.Downer)));
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's pawn died, its death info names %s before the death is broadcast"), *State->GetPlayerName(), Paid ? *Paid->GetPlayerName() : L"nobody");
#endif
}

bool AFortAthenaAIBotController::BindCoreBotFortPlayerDied(AController* Controller, AFortPlayerPawnAthena* Pawn)
{
#if WITH_SERVER_CODE
    // A player's death is stored by the controller's own handler (AFortPlayerControllerAthena::OnPawnDied, Core's restored
    // one) before the pawn broadcasts OnFortPlayerDied (9.41 CL-7609292 0x11E1EB0: a pawn without a player controller
    // goes straight to the broadcast, then AFortPawn's own death and OnDied). Core's bots see their death later, from their
    // update, so what the broadcast's listeners read of the death (Wick's Bounty's CommonDeadPawn: DeathInfo.Downer) wasn't
    // there yet. The broadcast calls its listeners in the order they were bound (0x56D9CB0 walks the list from the first).
    AFortAthenaAIBotController* Bot = Pawn && AFortPlayerPawnAthena::HasOnFortPlayerDied() ? Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(Controller)) : nullptr;
    if (!Bot)
    {
        return false;
    }
    static const bool bAdded = []
    {
        const UFunction* Signature = AFortPlayerPawnAthena::StaticClass()->FindDelegateSignature(L"OnFortPlayerDied");
        CoreFortPlayerDiedFunction = Signature ? StaticClass()->AddNativeFunction(L"CoreOnFortPlayerDied", &execCoreOnFortPlayerDied, Signature) : nullptr;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: AFortAthenaAIBotController::CoreOnFortPlayerDied %s"), CoreFortPlayerDiedFunction
            ? L"added: a bot's eliminator is in its death info before its pawn's OnFortPlayerDied listeners hear the death" : L"couldn't be added (no OnFortPlayerDied signature)");
        return CoreFortPlayerDiedFunction != nullptr;
    }();
    if (!bAdded)
    {
        return false;
    }
    FMulticastScriptDelegate& OnFortPlayerDied = Pawn->OnFortPlayerDied;
    OnFortPlayerDied.AddUniqueDynamic(Bot, CoreFortPlayerDiedFunction->GetFName());
    return true;
#else
    return false;
#endif
}

void AFortAthenaAIBotController::OnPossesedPawnDied(AActor* DamagedActor, AController* InstigatedBy)
{
#if WITH_SERVER_CODE
    AFortPawn* DeadPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(DamagedActor));
    AFortPlayerStateAthena* PlayerState = AthenaStateOf(this);
    UObject* const Manager = Member_CachedBotManager.IsAvailable() ? static_cast<UObject*>(CachedBotManager) : nullptr;
    if (Manager && UFortServerBotManagerAthena::StaticClass() && Manager->IsA(UFortServerBotManagerAthena::StaticClass()))
    {
        reinterpret_cast<UFortServerBotManagerAthena*>(Manager)->RemovePlayerBotRestartLeft(this);
    }
    if (!DeadPawn || !PlayerState)
    {
        return;
    }
    // A pawn class that turns these off (12.00's MANG henchmen and bosses) gets no kill feed line and gives its killer no
    // elimination. 12.00's client leaves the line out when the death's tags have Pawn.Athena.DoNotDisplayInKillFeed
    // (OnRep_DeathInfo, CL-11556442 0xffff800890445f80), which the knock adds to the pawn's tags for
    // !bShouldPawnDBNODisplayOnKillFeed (0xffff800890421730); the death's own check is stripped and is inferred as the same.
    const AFortPlayerPawnAthena* const DeadAthenaPawn = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(DeadPawn));
    const bool bDisplayOnKillFeed = !DeadAthenaPawn || !AFortPlayerPawnAthena::HasShouldPawnDeathDisplayOnKillFeed() || DeadAthenaPawn->bShouldPawnDeathDisplayOnKillFeed;
    const bool bAwardsPoints = !DeadAthenaPawn || !AFortPlayerPawnAthena::HasShouldPawnAwardPoints() || DeadAthenaPawn->bShouldPawnAwardPoints;
    if (AFortPawn::HasDeathTags() && !bDisplayOnKillFeed)
    {
        DeadPawn->DeathTags.AddTag(FGameplayTag{ FName(L"Pawn.Athena.DoNotDisplayInKillFeed") });
    }
    AActor* const Eliminator = PlayerState->StoreDeath(DeadPawn, InstigatedBy != this ? InstigatedBy : nullptr);
    AFortPlayerStateAthena* const KillerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Eliminator));
    // An elimination by another team's player or bot, once the bus has left (the warmup island's deaths count for nobody),
    // counts as a player's does (AFortPlayerControllerAthena::OnPawnDied): the game state's mutators hear of it and the
    // killer's pawn gets Event.EarnedElimination. A player's also goes to their kills: Core counts kills itself (the match
    // results' KillScore is the players a player eliminated plus FCoreAthenaBotManager::BotKillsOf); an Epic bot has no
    // account there, so its kill goes to its KillScore directly (AddPlayerBotKill). A death to the storm or a fall names whoever hurt the bot last,
    // so it is nobody's earned kill, as for Core's bots (FCoreAthenaBotManager::RemoveFromAliveBots).
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    UWorld* const World = GameMode ? GameMode->GetWorld() : nullptr;
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    // A bot still aboard dies only as its warmup pawn on the island (a player's is destroyed as they board, so they can't):
    // a warmup death, not one of the match's eliminations.
    UClass* const AircraftClass = UFortControllerComponent_Aircraft::StaticClass();
    const TArray<UActorComponent*> AircraftComponents = AircraftClass ? reinterpret_cast<AActor*>(this)->GetComponentsByClass(AircraftClass) : TArray<UActorComponent*>();
    const bool bAboard = AircraftComponents.Num() > 0 && reinterpret_cast<UFortControllerComponent_Aircraft*>(AircraftComponents[0])->IsInAircraft();
    const bool bInMatch = GameState && GameState->GamePhase > EAthenaGamePhase::GetWarmup() && !bAboard;
    const uint8_t DeathCause = AFortPlayerStateAthena::HasToDeathCause() ? static_cast<uint8_t>(PlayerState->DeathInfo.DeathCause) : EDeathCause::GetUnspecified();
    const bool bEnvironmentDeath = DeathCause == EDeathCause::GetOutsideSafeZone() || DeathCause == EDeathCause::GetFallDamage();
    if (GameState && !bInMatch)
    {
        FBotWarmupStats& Stats = BotWarmupStats();
        UObject* const KillerOwner = KillerState && KillerState != PlayerState ? reinterpret_cast<UObject*>(KillerState->GetOwner()) : nullptr;
        ++Stats.WarmupDeaths;
        Stats.WarmupDeathsByBots += KillerOwner && KillerOwner->IsA(StaticClass()) ? 1 : 0;
        Stats.WarmupDeathsByPlayers += Cast<AFortPlayerControllerAthena>(KillerOwner) ? 1 : 0;
    }
    if (KillerState && KillerState != PlayerState && !bEnvironmentDeath)
    {
        if (AFortAthenaAIBotController* const KillerBot = Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(KillerState->GetOwner())))
        {
            KillerBot->OnPawnKilledByBot(DeadPawn, true);
        }
    }
    // bShouldPawnAwardPoints has no reader left in 12.00 either: it is taken as the whole elimination credit (kills, team
    // kills, the mutators' score, Event.EarnedElimination). The henchman's own accolade (AccoladeId_075_ElimMang) comes
    // from the game's XP events, not from here.
    // Midas' Revenge (14.40) has moved a human to the Shadows' team by now: its mutator's part of the death (0x13B0770) runs
    // before OnDied, to which it binds UpdateAnalyticsDataOnPawnDied itself. The Shadow that did it was of another team.
    const UArsenicCorePlayerComponent* const ArsenicComponent = UArsenicCorePlayerComponent::FindFor(this);
    const bool bDiedAsHuman = ArsenicComponent && ArsenicComponent->GetStatus() == EArsenicCorePlayerStatus::Transforming_HumanToGhost;
    if (bInMatch && bAwardsPoints && KillerState && KillerState != PlayerState && !bEnvironmentDeath
        && (bDiedAsHuman || static_cast<uint8_t>(KillerState->TeamIndex) != static_cast<uint8_t>(PlayerState->TeamIndex)))
    {
        if (Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(KillerState->GetOwner())))
        {
            FCoreAthenaBotManager::AddBotKill(GameMode, KillerState);
        }
        else
        {
            AddPlayerBotKill(GameMode, KillerState);
        }
        GameState->OnPostEarnedKill(KillerState);
        AFortPlayerControllerAthena::SendEarnedEliminationEvent(KillerState, DeadPawn);
    }
    // 15.00+: bars, a guard's as well, which awards no points.
    if (bInMatch && KillerState && KillerState != PlayerState && !bEnvironmentDeath && static_cast<uint8_t>(KillerState->TeamIndex) != static_cast<uint8_t>(PlayerState->TeamIndex))
    {
        UFortControllerComponent_InventoryService::GenerateCurrencyOnPawnDeath(Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(DeadPawn)), reinterpret_cast<const AController*>(this));
    }
    if (bInMatch)
    {
        AFortAthenaMutator_Payback::NotifyDeadStateChanged(GameState, PlayerState, true);
    }
    // A bot the playlist brings back isn't out. The pawn's death handler (12.61 AFortPlayerPawnAthena 0x1A05D60 = 21.40
    // AFortPlayerPawnAthena::HandleDeath 0x14914E6C0; 11.31 0x...16DDA80 has the same bot branch) asks the game mode's
    // IsRespawningAllowed before OnDied and, on a yes, starts the controller's RespawnAfterDeathTimerHandle
    // (SetRespawnAfterDeathTimer, 12.61 0x169D000, 21.40 0x1533DB3A0). With it set, OnAgentDied (12.61 0x1692470, 21.40
    // 0x1533CAE20) skips OnAgentGameOver (12.61 0x1A3B4A0) and with it AFortGameModeAthena::RemoveFromAliveBots (12.61
    // 0x194D860): the bot keeps its place in AliveBots and its team's count, and nobody outlived it. The handle is what
    // OnAgentDied reads, and it is set by now (the handler runs before OnDied, whose broadcast brought us here). Core's
    // own IsRespawningAllowed isn't the build's answer for a bot: the build asks before Core has stored the bot's death
    // (so an InfiniteRespawnExceptStorm storm death respawns: 12.61 AFortGameStateAthena 0x198DEA0 lets a death without
    // DeathInfo back), Core's storm rule adds the death cause, and the handler also needs the controller's
    // bCanRespawnOnDeath bit (12.61 SetRespawnAfterDeathTimer: test byte ptr [rcx+79Ch], 2). It stays the answer where
    // the handle isn't found (11.00-11.21 unread), as a player's death asks it (AFortPlayerControllerAthena::OnPawnDied).
    UClass* const BotClass = StaticClass();
    UClass* const BotSuperClass = BotClass ? BotClass->GetSuperClass() : nullptr;
    const ptrdiff_t RespawnTimerHandle = BotSuperClass && Finder::ResolveBotRespawnAfterDeathTimerLive(BotSuperClass->GetPropertiesSize(), BotClass->GetPropertiesSize())
        ? Natives::AFortAthenaAIBotController_RespawnAfterDeathTimerHandle : -1;
    const bool bRespawning = bInMatch && (RespawnTimerHandle > 0 ? *reinterpret_cast<const uint64_t*>(reinterpret_cast<const uint8_t*>(this) + RespawnTimerHandle) != 0
        : GameMode && GameMode->IsRespawningAllowed(PlayerState));
    // Otherwise the players left went down (the game's own bot bookkeeping, OnAgentGameOver above, takes the bot off the
    // count): the players still in the match hear it the tick after, once the count is final (AFortGameModeAthena::
    // SendPlacementUpdateStatEvents). AI that isn't one of the match's players (bIsAnAthenaGameParticipant false: 11.30's
    // stormtroopers, 12.00+'s henchmen and bosses, which BP_PhoebeController_NonParticipant turns off) was never counted:
    // only UAthenaAIServicePlayerBots::AssignTeamAndSquad and PostTeamChange add a bot to the alive bots (21.40
    // AFortGameModeAthena::AddToAliveBots 0x148FA5DA0, which takes only the playlist's own teams), 12.61's bot registration
    // (+0x1A3B410) files a bot with the bit (+0x350) off in a second list, apart from the player bots, and PlaceBotsInAircraft
    // never made it a game member. Its death leaves every count as it was, so it is nobody's opponent and sends no
    // PlacementUpdate: 12.60's henchmen alone despawn some 60 times a match as the storm reaches them
    // (GAB_StormDespawn_MANG's ForceKill), each an outlived opponent and a PlacementUpdate for every player.
    if (bInMatch && IsAnAthenaGameParticipant() && !bRespawning)
    {
        // Every player still in the match outlived the bot ("Outlive opponents", AthenaOutlive), as they outlive a player
        // who is out (AFortPlayerControllerAthena::OnPawnDied) and Core's bots (FCoreAthenaBotManager::RemoveFromAliveBots).
        // 11.00+ has no sender of the event left; Epic's bot was one of the match's players (Core-Backend #522).
        if (GameMode)
        {
            GameMode->SendOutliveStatEvents(DeadPawn);
        }
        // Epic's 11.00 bots aren't game members; Core's PlaceBotsInAircraft makes them so for GetSquadLeader. The bot
        // manager's PerformDeadBotsCleanup (CL-9562734 0x13C8600, CL-9603448 0x13C8CC0) keeps a dead bot while its squad's
        // map (filled from those members) holds any player state, so with the bot itself in it no bot was ever destroyed
        // ("NumDestroyed = 0"). The dead bot leaves its squad: a squad's dead bots go once none of it is left.
        GameState->RemovePlayerStateFromGameMemberInfo(PlayerState);
        if (GameMode)
        {
            GameMode->OnTeamBotOut(this, PlayerState);
        }
        const FWeakObjectPtr WeakGameMode(GameMode);
        World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakGameMode]()
        {
            if (AFortGameModeAthena* Athena = static_cast<AFortGameModeAthena*>(WeakGameMode.Get()))
            {
                Athena->UpdateTeamXPlayersLeft();
                Athena->SendPlacementUpdateStatEvents();
            }
        }));
    }
    // A Marauder leaves its squad's map (AddGibsonBotToSquad) as the players' bots do above, and a Decoy Grenade's copy
    // loses the item its marker came from (MarkDecoyForTeam); no other AI that is not a participant has one.
    else if (GameState && !IsAnAthenaGameParticipant())
    {
        GameState->RemovePlayerStateFromGameMemberInfo(PlayerState);
    }
    // The game asks the mutators (AFortGameModeAthena_OnPawnDeathBeforeRespawning) only for a pawn a player controls.
    if (AFortAthenaMutator_Bodyguard* const Bodyguard = AFortAthenaMutator_Bodyguard::GetCurrent(World))
    {
        Bodyguard->OnPlayerDied(this);
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's death is stored (cause %d, %s%s%s%s)"), *PlayerState->GetPlayerName(), static_cast<int32_t>(DeathCause),
        *(KillerState && KillerState != PlayerState ? L"eliminated by " + KillerState->GetPlayerName() : (Eliminator ? L"eliminated by " + Eliminator->GetName() : FString(L"nobody's elimination"))),
        bDisplayOnKillFeed ? L"" : L", no kill feed line", bAwardsPoints ? L"" : L", no elimination credit", bRespawning ? L", respawns: still in the match" : L"");
    // Last: it can end the match. The finisher is the instigator's pawn, as in 15.50's own (0x1FE572E).
    if (GameMode && bInMatch && !bRespawning && InstigatedBy && InstigatedBy != this && IsAnAthenaGameParticipant())
    {
        GameMode->RemoveFromAliveBotsWithFinisher(this, InstigatedBy->GetPawn());
    }
#endif
}

bool AFortAthenaAIBotController::HasTeamBotsLeft(const AFortPlayerStateAthena* State, const AFortAthenaAIBotController* Except)
{
#if WITH_SERVER_CODE
    AFortTeamInfo* const Team = State && AFortPlayerState::HasPlayerTeam() && AFortTeamInfo::HasTeamMembers() && FCoreAthenaBotManager::HasNativePlayerBots()
        ? static_cast<AFortTeamInfo*>(State->PlayerTeam) : nullptr;
    if (!Team)
    {
        return false;
    }
    const ptrdiff_t RespawnTimerHandle = Natives::AFortAthenaAIBotController_RespawnAfterDeathTimerHandle;
    for (AController* const Member : static_cast<const TArray<AController*>&>(Team->TeamMembers))
    {
        AFortAthenaAIBotController* const Bot = Member ? Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(Member)) : nullptr;
        if (!Bot || Bot == Except || !Bot->IsAnAthenaGameParticipant())
        {
            continue;
        }
        const AFortPawn* const BotPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(Bot->GetPawn()));
        if ((BotPawn && !BotPawn->bTearOff && !BotPawn->bIsDying)
            || (RespawnTimerHandle > 0 && *reinterpret_cast<const uint64_t*>(reinterpret_cast<const uint8_t*>(Bot) + RespawnTimerHandle) != 0))
        {
            return true;
        }
    }
#endif
    return false;
}

bool AFortAthenaAIBotController::AddPlayerBotKill(AFortGameModeAthena* GameMode, AFortPlayerStateAthena* KillerState)
{
#if WITH_SERVER_CODE
    // 21.40's elimination gives the killer's player state its KillScore whoever the killer is (SetKillScore); 12.00's
    // server code for it is stripped. Core counts players' kills from the match results and its backport bots' itself,
    // but no one counted an Epic bot's, so their KillScore stayed 0: Arsenal's tier never moved for a bot
    // (AFortAthenaMutator_GG hears KillScore changes, #1026), and spectating a bot showed no eliminations.
    UObject* const Owner = KillerState ? reinterpret_cast<UObject*>(KillerState->GetOwner()) : nullptr;
    if (!Owner || !StaticClass() || !Owner->IsA(StaticClass()) || !FCoreAthenaBotManager::HasNativePlayerBots())
    {
        return false;
    }
    FCoreAthenaBotManager* const CoreBots = FCoreAthenaBotManager::Get();
    if (CoreBots && CoreBots->FindBot(KillerState))
    {
        return false;
    }
    FCoreAthenaBotManager::AddBotKill(GameMode, KillerState);
    return true;
#else
    return false;
#endif
}

void AFortAthenaAIBotController::OnPawnKilledByBot(AFortPawn* KilledPawn, bool bVictimIsABot)
{
#if WITH_SERVER_CODE
    static UClass* const DanceOnKillClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotEvaluator_DanceOnKill");
    AActor* const Self = reinterpret_cast<AActor*>(this);
    UWorld* const World = KilledPawn && DanceOnKillClass && FCoreAthenaBotManager::HasNativePlayerBots() ? Self->GetWorld() : nullptr;
    UObject* const Blackboard = World && reinterpret_cast<APawn*>(KilledPawn) != GetPawn() ? BlackboardOf(Self) : nullptr;
    if (!Blackboard)
    {
        return;
    }
    // Key ids by name (UBlackboardComponent::GetKeyID inside the setters); a blackboard without the key is left alone.
    static const FName LastKillPositionKey(L"AIEvaluator_Global_LastKillPosition");
    static const FName LastKillTimeKey(L"AIEvaluator_Global_LastKillTime");
    static const FName LastKillVictimWasABotKey(L"AIEvaluator_Global_LastKillVictimWasABot");
    const FVector KillPosition = KilledPawn->GetTransform().GetLocation();
    const float KillTime = World->GetTimeSeconds();
    const bool bPosition = SetBlackboardVector(Self, LastKillPositionKey, KillPosition);
    const bool bTime = SetBlackboardFloat(Blackboard, LastKillTimeKey, KillTime);
    SetBlackboardBool(Blackboard, LastKillVictimWasABotKey, bVictimIsABot);
    static int32_t Logged = 0;
    if (Logged < 3 || !bPosition || !bTime)
    {
        ++Logged;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s eliminated %s: DanceOnKill's last kill at (%.0f, %.0f, %.0f)%s, %.1f s%s"), *GetName(), *KilledPawn->GetName(),
            KillPosition.X, KillPosition.Y, KillPosition.Z, bPosition ? L"" : L" (not set)", KillTime, bTime ? L"" : L" (not set)");
    }
#endif
}

void AFortAthenaAIBotController::LogWarmupSummary(UWorld* World)
{
#if WITH_SERVER_CODE
    FBotWarmupStats& Stats = BotWarmupStats();
    if (Stats.bLogged || !World || !StaticClass() || !FCoreAthenaBotManager::HasNativePlayerBots())
    {
        return;
    }
    Stats.bLogged = true;
    UClass* const RangedClass = AFortWeaponRanged::StaticClass();
    int32_t Bots = 0;
    int32_t WithEmotes = 0;
    int32_t WithRanged = 0;
    int32_t RangedInHand = 0;
    int32_t Fired = 0;
    UObject* ExampleWeapon = nullptr;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), StaticClass()))
    {
        AFortAthenaAIBotController* const Bot = reinterpret_cast<AFortAthenaAIBotController*>(Actor);
        AFortPawn* const BotPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Bot->Pawn)));
        if (!BotPawn)
        {
            continue;
        }
        ++Bots;
        // Whether a bot emoted isn't counted: UFortAthenaBTTask_PlayEmote (CL-9562734 0x1261570, its play 0x1271AE0)
        // gives the pawn's ability system the dance's ability and activates it once, which leaves AFortPawn::EmoteCount
        // and LastEmoteItemDef (ServerPlayEmoteItem's) alone. The engine log's emote props show bots emoting.
        WithEmotes += FFortAthenaLoadout::HasDances() && Bot->CosmeticLoadoutBC.Dances.Num() > 0 ? 1 : 0;
        // The weapons the pawn has had in hand (a weapon actor is made as one is equipped): a ranged one whose magazine
        // isn't full has been fired (or is being reloaded after firing).
        bool bRanged = false;
        bool bFired = false;
        const TArray<AFortWeapon*>& Weapons = BotPawn->CurrentWeaponList;
        for (AFortWeapon* Weapon : Weapons)
        {
            if (!Weapon || !RangedClass || !reinterpret_cast<UObject*>(Weapon)->IsA(RangedClass))
            {
                continue;
            }
            bRanged = true;
            ExampleWeapon = ExampleWeapon ? ExampleWeapon : reinterpret_cast<UObject*>(static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData));
            bFired = bFired || Weapon->AmmoCount < Weapon->GetBulletsPerClip();
        }
        AFortWeapon* const Held = BotPawn->CurrentWeapon;
        WithRanged += bRanged ? 1 : 0;
        RangedInHand += Held && RangedClass && reinterpret_cast<UObject*>(Held)->IsA(RangedClass) ? 1 : 0;
        Fired += bFired ? 1 : 0;
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: the warmup as the bus is boarded: %d bots; %d have had a ranged weapon in hand (%d hold one now, e.g. %s), %d fired one; %d have emotes; ")
        TEXT("%d died in the warmup (%d to bots, %d to players), %d respawned there (%d in all); building isn't part of BT_Phoebe_Warmup"),
        Bots, WithRanged, RangedInHand, ExampleWeapon ? *ExampleWeapon->GetName() : L"none", Fired, WithEmotes, Stats.WarmupDeaths, Stats.WarmupDeathsByBots, Stats.WarmupDeathsByPlayers, Stats.WarmupRespawns, Stats.Respawns);
#endif
}

// TEST ONLY
#include "Items/FortItem.h"
void EscBotProbe(UWorld* World, AFortPlayerPawnAthena* Player)
{
    static TMap<FString, FVector> Was; static TMap<FString, float> Moved; static TMap<FString, int32_t> Ammo; static int32_t Look = 0; ++Look;
    int32_t Index = 0;
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(World, AFortAthenaAIBotController::StaticClass()))
    {
        AFortAthenaAIBotController* const Bot = reinterpret_cast<AFortAthenaAIBotController*>(Actor);
        if (!Bot->IsAnAthenaGameParticipant()) continue;
        ++Index;
        AFortPlayerPawnAthena* const Pawn = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(reinterpret_cast<AController*>(Bot)->Pawn)));
        AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<AController*>(Bot)->PlayerState)));
        UObject* const Board = BlackboardOf(Actor); const FString Name = Actor->GetName();
        if (!Pawn) { UE_LOG(LogAthenaBots, Log, TEXT("ESC %d bot %s no pawn, team %d squad %d"), Look, *Name.Right(5), State ? (int)(uint8_t)State->TeamIndex : -1, State ? (int)(uint8_t)State->SquadId : -1); continue; }
        const FVector At = Pawn->GetTransform().GetLocation();
        float& Total = Moved.FindOrAdd(Name); if (const FVector* const Old = Was.Find(Name)) Total += FVector::Dist(*Old, At); Was.Add(Name, At);
        AFortWeapon* const Weapon = Pawn->CurrentWeapon; const int32_t Loaded = Weapon ? static_cast<int32_t>(Weapon->AmmoCount) : -1;
        UObject* const Target = BlackboardObject(Board, FName(L"AIEvaluator_Global_TargetActor"));
        int32_t Items = -1; if (UProperty* const P = reinterpret_cast<UObject*>(Bot)->GetClass()->FindPropertyByName(FName(L"Inventory"))) { AFortInventory* const Inv = *P->ContainerPtrToValuePtr<AFortInventory*>(Bot); Items = Inv ? static_cast<FFortItemList&>(Inv->Inventory).ReplicatedEntries.Num() : -2; }
        UE_LOG(LogAthenaBots, Log, TEXT("ESC %d bot %s at %.0f %.0f %.0f moved %.0f, team %d squad %d, landed %d jumped %d bus %d, brain %d alert %d, target %s, %s ammo %d, items %d, hp %.0f%s, leader %.0f"), Look, *Name.Right(5), At.X, At.Y, At.Z, Total,
            State ? (int)(uint8_t)State->TeamIndex : -1, State ? (int)(uint8_t)State->SquadId : -1, BlackboardBool(Board, FName(L"AIEvaluator_Global_HasEverJumpedFromBusAndLandedKey")), BlackboardBool(Board, FName(L"AIEvaluator_Global_HasEverJumpedFromBusKey")), BlackboardBool(Board, FName(L"AIEvaluator_Global_IsInBus")),
            IsBrainRunning(Actor) ? 1 : 0, BlackboardEnum(Board, FName(L"AIEvaluator_Global_AlertLevel")), Target ? *Target->GetName() : L"-", Weapon ? *reinterpret_cast<UObject*>(Weapon)->GetClass()->GetName() : L"no weapon", Loaded, Items, Pawn->GetHealth(), Pawn->IsDead() ? L" DEAD" : Pawn->bIsDBNO ? L" DBNO" : L"", Player ? FVector::Dist(At, Player->GetTransform().GetLocation()) : -1.0f);
    }
    UE_LOG(LogAthenaBots, Log, TEXT("ESC %d: %d player bots"), Look, Index);
}
AFortPlayerPawnAthena* EscNearBot(UWorld* World)
{
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(World, AFortAthenaAIBotController::StaticClass()))
    {
        AFortPlayerPawnAthena* const Pawn = reinterpret_cast<AFortAthenaAIBotController*>(Actor)->IsAnAthenaGameParticipant() ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(reinterpret_cast<AController*>(Actor)->Pawn))) : nullptr;
        if (Pawn && !Pawn->IsDead()) return Pawn;
    }
    return nullptr;
}
