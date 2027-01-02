#include "pch.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "Abilities/FortAbilityKit.h"
#include "Abilities/FortGameplayAbility_RangedWeapon.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerControllerAthenaXPComponent.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/Mutators/FortAthenaMutator_Cobalt.h"
#include "Abilities/FortPlayerAttrSet.h"
#include "Abilities/GameplayAbility.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "AttributeSet.h"
#include "AbilitySystemInterface.h"
#include "BackendRequest.h"
#include "Building/BuildingSMActor.h"
#include "Camera/PlayerCameraManager.h"
#include "Configuration.h"
#include "Containers/Map.h"
#include "Containers/StringConv.h"
#include "Creative/FortActorOptionsComponent.h"
#include "Creative/FortLevelSaveComponent.h"
#include "Creative/FortVolume.h"
#include "Engine/World.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "STW/GameDataSTW.h"
#include "FortGameState.h"
#include "FortGlobals.h"
#include "FortWorldManager.h"
#include "GameThread.h"
#include "HAL/PlatformTime.h"
#include "Heroes/FortHero.h"
#include "Heroes/FortHeroType.h"
#include "Homebase/FortHomebaseManager.h"
#include "Hooks.h"
#include "FortKismetLibrary.h"
#include "FortRuntimeOptions.h"
#include "FortSpottableActorInterface.h"
#include "FortTeamInfo.h"
#include "Items/FortCampaignHeroLoadoutItem.h"
#include "Items/FortInventory.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPickup.h"
#include "Items/FortPickupInstigatorRegistryComponent.h"
#include "Items/FortQuickBars.h"
#include "Items/InventoryManagementLibrary.h"
#include "Kismet/GameplayStatics.h"
#include "Finder.h"
#include "GameFramework/Character.h"
#include "Log.h"
#include "Misc/Char.h"
#include "Misc/CString.h"
#include "Logging/LogMacros.h"
#include "Minigame/FortMinigame.h"
#include "Missions/FortItemDroppedParams.h"
#include "Natives.h"
#include "Online/FortMcpProfileCampaign.h"
#include "Online/NotForLicensees/FortMcpConfig.h"
#include "Pawns/FortPawn.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortCheatManager.h"
#include "Player/FortControllerComponent_Collections.h"
#include "Player/FortControllerComponent_RechargeWeapons.h"
#include "Player/FortPlayerControllerOutpost.h"
#include "Player/FortPlayerControllerPvE.h"
#include "Player/FortPlayerControllerZone.h"
#include "Player/FortPlayerState.h"
#include "Quests/FortQuestManager.h"
#include "RemoteControlledPawn/FortRemoteControlledPawnAthena.h"
#include "Templates/Casts.h"
#include "Templates/UnrealTemplate.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"
#include "UObject/AssetPtr.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"
#include "Vehicles/FortCharacterVehicle.h"
#include "Vehicles/FortVehicleSeatWeaponComponent.h"
#include "Weapons/FortWeapon.h"
#include "UObject/StructOnScope.h"

#include <cfloat>
#include <vector>

DEFINE_LOG_CATEGORY_STATIC(LogFortPlayerController, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPlayerController)

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);

// #469 diagnostics: the homebase stats the server's homebase effects gave the player, which the in-game power level is
// worked out from (UHomeBaseContext::GetTotalHomebaseRating, 6.31 0xFB5880, sums four of them for the player's
// registered player info), against the lobby's, which the client works out from the same profile. Each stat the
// player's ability system has, its personal value (FortCharacterAttrSet) and its team value (FortPlayerAttrSet's _Team),
// each FGameplayAttributeData's CurrentValue (+0xC). Logged once a Save the World pawn has its homebase gadgets.
static void LogHomebaseStats(AFortPlayerController* PlayerController)
{
    AFortPawn* Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    UAbilitySystemComponent* AbilitySystem = Pawn ? UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Pawn) : nullptr;
    if (!AbilitySystem)
    {
        return;
    }
    FString Text;
    for (const wchar_t* Stat : { L"Fortitude", L"Offense", L"Resistance", L"Tech" })
    {
        for (const FString& Name : { FString(Stat), FString(Stat) + L"_Team" })
        {
            const FName PropertyName(*Name, FNAME_Find);
            for (UAttributeSet* Set : static_cast<const TArray<UAttributeSet*>&>(AbilitySystem->SpawnedAttributes))
            {
                const UProperty* Property = Set && !PropertyName.IsNone() ? reinterpret_cast<UObject*>(Set)->GetClass()->FindPropertyByName(PropertyName) : nullptr;
                if (Property && Property->ElementSize >= 0x10)
                {
                    const float Current = *reinterpret_cast<const float*>(Property->ContainerPtrToValuePtr<uint8_t>(reinterpret_cast<UObject*>(Set)) + 0xC);
                    Text += FString::Printf(L"%s%s %.1f", Text.IsEmpty() ? L"" : L", ", *Name, Current);
                }
            }
        }
    }
    UE_LOG(LogFort, Log, TEXT("Possess: %s's homebase stats: %s"), *PlayerController->GetName(), Text.IsEmpty() ? TEXT("none on the pawn's ability system") : *Text);

    // What the stats effect's stat step reads (AFortGameState::ApplyPersonalHomebaseData, 7.00 0xEC3E60, through
    // 0xF34270; 6.31 0xF97D60): the account profile's quantity of each Stat: item, asked with the profile's own
    // virtual that step calls, its slot read from the first `call [rax+disp32]` after the "Stat:fortitude" reference:
    // 0x248 on 6.31, 7.00 and 9.41 (within 0x40 bytes; 9.41 +0x29); 0x270 on 12.00 (CL-11556442, the step at image
    // +0x227D9F0, ref +0x227DBD2 -> call +0x2A) and 12.60 (CL-13315662, ApplyPersonalHomebaseData +0x1E8F630 -> the
    // step at image +0x2504100, ref +0x25042B6 -> call +0x97, after the string's FString is built inline). Against the
    // stats above it tells whether the profile or the effect loses them.
    static const int32_t QuantitySlot = []
    {
        for (const uintptr_t Ref : Finder::StringRefs("Stat:fortitude"))
        {
            const uint8_t* Code = reinterpret_cast<const uint8_t*>(Ref);
            for (int32_t Offset = 0; Offset < 0xA0; ++Offset)
            {
                if (Code[Offset] == 0xFF && Code[Offset + 1] == 0x90)
                {
                    const int32_t Displacement = *reinterpret_cast<const int32_t*>(Code + Offset + 2);
                    // Only the slots checked on those builds: another build's call there is unchecked.
                    return (Displacement == 0x248 && Offset < 0x40) || Displacement == 0x270 ? Displacement / 8 : -1;
                }
            }
        }
        return -1;
    }();
    UFortRegisteredPlayerInfo* PlayerInfo = static_cast<UFortRegisteredPlayerInfo*>(PlayerController->MyPlayerInfo);
    UFortMcpProfileCampaign* AccountProfile = PlayerInfo ? static_cast<UFortMcpProfileCampaign*>(PlayerInfo->AccountProfile) : nullptr;
    if (QuantitySlot < 0 || !AccountProfile)
    {
        UE_LOG(LogFort, Log, TEXT("Possess: %s's profile Stat items: %s"), *PlayerController->GetName(), QuantitySlot < 0 ? TEXT("the quantity getter wasn't found (checked on 6.31, 7.00, 9.41, 12.00 and 12.60 only)") : TEXT("no account profile"));
        return;
    }
    FString Items;
    for (const wchar_t* Template : { L"Stat:fortitude", L"Stat:fortitude_team", L"Stat:offense", L"Stat:offense_team", L"Stat:resistance", L"Stat:resistance_team", L"Stat:technology", L"Stat:technology_team" })
    {
        const FString TemplateId(Template);
        const int32_t Quantity = CallVirtual<int32_t, UFortMcpProfileCampaign, const FString&>(AccountProfile, QuantitySlot, TemplateId);
        Items += FString::Printf(L"%s%s %d", Items.IsEmpty() ? L"" : L", ", Template, Quantity);
    }
    UE_LOG(LogFort, Log, TEXT("Possess: %s's profile Stat items (slot 0x%X of %s): %s"), *PlayerController->GetName(), QuantitySlot, *AccountProfile->GetName(), *Items);
}

// UFortAbilityKit::Gadgets holds object pointers on 1.1 and 1.2, TAssetPtrs (0x20-byte entries) from 1.7.2 and
// TSoftObjectPtrs (0x28-byte entries, the FSoftObjectPath is 8 bytes longer) on 1.10.
static TArray<UFortGadgetItemDefinition*> KitGadgets(UFortAbilityKit* Kit)
{
    static const int32_t EntrySize = []
    {
        UClass* KitClass = UFortAbilityKit::StaticClass();
        const UProperty* Property = KitClass ? KitClass->FindPropertyByName(FName(L"Gadgets", FNAME_Find)) : nullptr;
        const UProperty* Inner = Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UArrayProperty) ? static_cast<const UArrayProperty*>(Property)->Inner : nullptr;
        return Inner ? static_cast<int32_t>(Inner->ElementSize) : static_cast<int32_t>(sizeof(void*));
    }();

    TArray<UFortGadgetItemDefinition*> Gadgets;
    const TArray<UFortGadgetItemDefinition*>& Entries = Kit->Gadgets;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        const uintptr_t Entry = reinterpret_cast<uintptr_t>(Entries.GetData()) + static_cast<uintptr_t>(Index) * EntrySize;
        Gadgets.Add(EntrySize >= static_cast<int32_t>(sizeof(FAssetPtr))
            ? reinterpret_cast<const TAssetPtr<UFortGadgetItemDefinition>*>(Entry)->LoadSynchronous()
            : *reinterpret_cast<UFortGadgetItemDefinition* const*>(Entry));
    }
    return Gadgets;
}
namespace
{

    struct FHeroAbilityKitItems
    {
        TWeakObjectPtr<AFortPlayerController> PlayerController;
        TArray<TWeakObjectPtr<UFortItemDefinition>> GrantedDefinitions;
        TArray<FGuid> PendingQuickBarItems;
        TArray<TWeakObjectPtr<UFortItemDefinition>> GrantedHomebaseGadgets;
    };
}

static TMap<const AFortPlayerController*, FHeroAbilityKitItems> HeroAbilityKitItems;

// The controllers whose first InitializeMcpProfile setup ran, where the build has no server quickbars to tell (7.40:
// Core's first setup ran while QuickBars was still null). Kept by pointer with a weak check, as HeroAbilityKitItems.
static TMap<const AFortPlayerController*, TWeakObjectPtr<AFortPlayerController>> FirstSetupControllers;

// True the first time it is asked for a controller.
static bool TakeFirstSetup(AFortPlayerController* PlayerController)
{
    const TWeakObjectPtr<AFortPlayerController>* Found = FirstSetupControllers.Find(PlayerController);
    if (Found && Found->Get() == PlayerController)
    {
        return false;
    }
    TArray<const AFortPlayerController*> Stale;
    for (const auto& Entry : FirstSetupControllers)
    {
        if (!Entry.Value.Get())
        {
            Stale.Add(Entry.Key);
        }
    }
    for (const AFortPlayerController* Key : Stale)
    {
        FirstSetupControllers.Remove(Key);
    }
    FirstSetupControllers.Add(PlayerController, TWeakObjectPtr<AFortPlayerController>(PlayerController));
    return true;
}

static FHeroAbilityKitItems& GetHeroAbilityKitItems(AFortPlayerController* PlayerController)
{
    const FHeroAbilityKitItems* Found = HeroAbilityKitItems.Find(PlayerController);
    if (!Found || Found->PlayerController.Get() != PlayerController)
    {
        // A new controller (or a new one at a gone one's address): the gone controllers' entries are dropped.
        TArray<const AFortPlayerController*> Stale;
        for (const auto& Entry : HeroAbilityKitItems)
        {
            if (Entry.Key != PlayerController && !Entry.Value.PlayerController.Get())
            {
                Stale.Add(Entry.Key);
            }
        }
        for (const AFortPlayerController* Key : Stale)
        {
            HeroAbilityKitItems.Remove(Key);
        }
        HeroAbilityKitItems.FindOrAdd(PlayerController) = FHeroAbilityKitItems{ TWeakObjectPtr<AFortPlayerController>(PlayerController) };
    }
    return HeroAbilityKitItems.FindChecked(PlayerController);
}

static int32_t AbilityKitItemCount(const FAbilityKitItem& KitItem, int32_t Owned)
{
    const int32_t Quantity = KitItem.Quantity;
    const EFortReplenishmentType Replenishment = KitItem.Replenishment;
    if (Replenishment == EFortReplenishmentType::GetClampMin())
    {
        return Quantity - Owned;
    }
    if (Replenishment == EFortReplenishmentType::GetAdd())
    {
        return Quantity;
    }
    return Owned > 0 ? 0 : Quantity;
}

static TArray<UFortWorldItem*> AddHeroAbilityKitItem(AFortPlayerController* PlayerController, AFortInventory* Inventory, UFortWorldItemDefinition* ItemDefinition, int32_t Count, int32_t Level)
{
    TArray<UFortWorldItem*> Added;
    const int32_t MaxStackSize = FMath::Max(ItemDefinition->GetMaxStackSize(), 1);
    int32_t Remaining = Count;

    FFortItemList& ItemList = Inventory->Inventory;
    TArray<UFortWorldItem*>& Instances = ItemList.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num() && Remaining > 0; ++Index)
    {
        UFortWorldItem* Existing = Instances[Index];
        FFortItemEntry* ExistingEntry = Existing ? &static_cast<FFortItemEntry&>(Existing->ItemEntry) : nullptr;
        if (ExistingEntry && static_cast<UFortItemDefinition*>(ExistingEntry->ItemDefinition) == ItemDefinition && ExistingEntry->Count < MaxStackSize)
        {
            const int32_t Merged = FMath::Min(Remaining, MaxStackSize - ExistingEntry->Count);
            Inventory->UpdateWorldItemCount(Existing, ExistingEntry->Count + Merged);
            Remaining -= Merged;
        }
    }

    while (Remaining > 0)
    {
        const int32_t StackCount = FMath::Min(Remaining, MaxStackSize);
        UFortWorldItem* WorldItem = Cast<UFortWorldItem>(ItemDefinition->CreateTemporaryItemInstanceBP(StackCount, Level));
        if (!WorldItem)
        {
            break;
        }

        WorldItem->SetOwningControllerForTemporaryItem(PlayerController);
        Inventory->AddWorldItem(WorldItem);
        Added.Add(WorldItem);
        Remaining -= StackCount;
    }
    return Added;
}

// Where a player's drop is tossed: 512 out from the pawn, level with it, up to 20 degrees to either side of where it
// faces. The drop itself (ServerSpawnInventoryDrop_Implementation, AFortPlayerController slot 0xF38 on 1.7.2 and 0xF48
// on 1.8) is stripped, so this follows the game's one toss from a player that is left: the death backpack's (1.7.2
// 0x80DB20, 1.8 0x82DB00) throws it 512 out along FMath::VRandCone(Dir, 20 degrees, 20 degrees) (0x12A4CF0, 1.8
// 0x12F3E60), and the toss (0x6622F0) sends a pickup with nowhere to go 512 out too. The backpack goes up off the
// body; a drop goes the way the player faces, along the level part of the same cone. Every drop aimed straight ahead
// came down in one spot, 136 to 143 out (#108): the toss falls short (TossOntoFloor), and its random fly time hardly
// moves it. The cone's up and down is left out, as a drop aimed higher lands further out (up to 290 when measured),
// which would carry two drops made from one spot facing different ways out of each other's CombineRadius.
//
// A valid TossOverrideData (9.20's TossSpecificItem, GA_Flag_Drop's throw) replaces the distance with one between its
// MinTossDist and MaxTossDist and the cone with its SpawnDirectionConeHalfAngle (degrees).
static FVector GetDropTossLocation(const FTransform& PawnTransform, const FFortPickupTossOverrideData* TossOverrideData = nullptr)
{
    constexpr float Pi = 3.1415926535897932f;
    const bool bOverride = TossOverrideData && TossOverrideData->bIsValid;
    const float TossDistance = bOverride ? TossOverrideData->MinTossDist + (TossOverrideData->MaxTossDist - TossOverrideData->MinTossDist) * FMath::FRand() : 512.0f;
    const float ConeHalfAngle = (bOverride ? TossOverrideData->SpawnDirectionConeHalfAngle : 20.0f) * Pi / 180.0f;

    // VRandCone's direction: Phi from Dir (wrapped into the cone), turned Theta round it; its side part is sin(Theta).
    const float Theta = 2.0f * Pi * FMath::FRand();
    const float Phi = ConeHalfAngle > 0.0f ? FMath::Fmod(FMath::Acos(2.0f * FMath::FRand() - 1.0f), ConeHalfAngle) : 0.0f;
    const float Yaw = PawnTransform.Rotation.Rotator().Yaw * (Pi / 180.0f) + FMath::Atan2(FMath::Sin(Phi) * FMath::Sin(Theta), FMath::Cos(Phi));
    const FVector Location = PawnTransform.GetLocation();
    return FVector(Location.X + FMath::Cos(Yaw) * TossDistance, Location.Y + FMath::Sin(Yaw) * TossDistance, Location.Z);
}

// Who may cheat (CoreV2 #138): the admin panel's Settings say "everyone", "admins" (the accounts it lists) or "off",
// and the backend answers for one account at a time (Core-Backend's GET /fortnite/api/game/v2/cheats). An answer is
// used for 30 seconds after it came, so a change in the panel reaches a running match within that; a cheat sent
// after that waits for a new one, which takes a moment.
static constexpr double CheatAnswerLifetime = 30.0;
// How many cheats one account can have waiting for an answer: more are refused until it comes.
static constexpr int32_t MaxWaitingCheats = 16;
namespace
{

    struct FCheatPermission
    {
        // Until when the answer holds (FPlatformTime::Seconds): a cheat after it asks again.
        double Expires = 0.0;
        bool bAsking = false;
        // Whether the backend has ever answered for this account, and its last answer.
        bool bKnown = false;
        bool bAllowed = false;
        // The backend's mode, "off" or "admins", for what a player who may not cheat is told.
        FString Mode;
        // The cheats that came while it was being asked, run or refused once it answers.
        TArray<TPair<TWeakObjectPtr<AFortPlayerController>, FString>> Waiting;
    };
}

// By account id (or "name:" and the player's name, lower-case, when the player state has no account id).
static TMap<FString, FCheatPermission> CheatPermissions;
// The backend has no such route (one from before CoreV2 #138): every player may cheat, as before, and it isn't asked
// again.
static bool bCheatPermissionsUnsupported = false;

// Text for a URL's query: UTF-8, with everything but letters, digits and -_.~ %-escaped.
static FString QueryEscape(const FString& Text)
{
    const FTCHARToUTF8 Utf8(*Text, Text.Len());
    constexpr const wchar_t* Hex = L"0123456789ABCDEF";
    FString Result;
    for (int32_t Index = 0; Index < Utf8.Length(); ++Index)
    {
        const uint8_t Byte = static_cast<uint8_t>(Utf8.Get()[Index]);
        if (Byte < 0x80 && (FChar::IsAlnum(Byte) || Byte == '-' || Byte == '_' || Byte == '.' || Byte == '~'))
        {
            Result.AppendChar(static_cast<wchar_t>(Byte));
            continue;
        }
        Result.AppendChar(L'%');
        Result.AppendChar(Hex[Byte >> 4]);
        Result.AppendChar(Hex[Byte & 0xF]);
    }
    return Result;
}

static FString CheatsRefused(const FString& Mode)
{
    return FString(Mode.Equals(TEXT("admins")) ? L"Cheats are only for this server's admins" : L"Cheats are turned off on this server");
}

// Runs the account's waiting cheats, or tells each player Refusal and runs none.
static void SettleWaitingCheats(FCheatPermission& Permission, bool bRun, const FString& Refusal)
{
    const TArray<TPair<TWeakObjectPtr<AFortPlayerController>, FString>> Waiting = MoveTemp(Permission.Waiting);
    Permission.Waiting.Empty();
    for (const TPair<TWeakObjectPtr<AFortPlayerController>, FString>& Cheat : Waiting)
    {
        AFortPlayerController* PlayerController = Cheat.Key.Get();
        if (!PlayerController)
        {
            continue;
        }
        if (bRun)
        {
            PlayerController->RunServerCheat(Cheat.Value);
        }
        else
        {
            UE_LOG(LogFort, Log, TEXT("ServerCheat: %s may not cheat, \"%s\" not run"), *GetNameSafe(PlayerController), *Cheat.Value);
            PlayerController->ClientMessage(Refusal);
        }
    }
}

static void AskCheatPermission(const FString& Key, const FString& AccountId, const FString& DisplayName)
{
    CheatPermissions.FindOrAdd(Key).bAsking = true;
    BackendRequest::GetJson(FString::Printf(TEXT("cheat permission of %s"), DisplayName.IsEmpty() ? *Key : *DisplayName),
        FString::Printf(TEXT("/fortnite/api/game/v2/cheats?accountId=%s&displayName=%s"), *QueryEscape(AccountId), *QueryEscape(DisplayName)),
        FFortMcpConfig::DedicatedServerClientId, FFortMcpConfig::DedicatedServerClientSecret, [Key](uint32_t Status, const FString& Body)
    {
        // {accountId, displayName, mode, allowed}: allowed is true or false. Anything else (no answer, an error)
        // keeps the last answer, if there was one.
        const FString Allowed = Status == 200 ? BackendRequest::JsonField(Body, L"allowed") : FString();
        const FString Mode = Status == 200 ? BackendRequest::JsonField(Body, L"mode") : FString();
        // The answer comes on the request's own thread; the waiting cheats run on the game thread, once (what an
        // FHttpModule request's completion delegate or AsyncTask(ENamedThreads::GameThread) gives Epic's code).
        GameThread::Enqueue([Key, Status, Allowed, Mode]()
        {
            FCheatPermission& Permission = CheatPermissions.FindOrAdd(Key);
            Permission.bAsking = false;
            if (Status == 404)
            {
                if (!bCheatPermissionsUnsupported)
                {
                    bCheatPermissionsUnsupported = true;
                    UE_LOG(LogFort, Warning, TEXT("ServerCheat: the backend doesn't say who may cheat (CoreV2 #138), so every player may"));
                }
                for (auto& Entry : CheatPermissions)
                {
                    SettleWaitingCheats(Entry.Value, true, FString());
                }
                return;
            }
            if (Allowed.Equals(TEXT("true")) || Allowed.Equals(TEXT("false")))
            {
                const bool bAllowed = Allowed.Equals(TEXT("true"));
                if (!Permission.bKnown || Permission.bAllowed != bAllowed || !Permission.Mode.Equals(Mode))
                {
                    UE_LOG(LogFort, Log, TEXT("ServerCheat: %s %s (cheats: %s)"), *Key, bAllowed ? TEXT("may cheat") : TEXT("may not cheat"), *Mode);
                }
                Permission.bKnown = true;
                Permission.bAllowed = bAllowed;
                Permission.Mode = Mode;
                Permission.Expires = FPlatformTime::Seconds() + CheatAnswerLifetime;
                SettleWaitingCheats(Permission, bAllowed, CheatsRefused(Mode));
                return;
            }
            if (Permission.bKnown)
            {
                // The last answer holds a while longer.
                Permission.Expires = FPlatformTime::Seconds() + CheatAnswerLifetime;
                SettleWaitingCheats(Permission, Permission.bAllowed, CheatsRefused(Permission.Mode));
                return;
            }
            // Never answered: nothing runs, and the next cheat asks again.
            SettleWaitingCheats(Permission, false, FString(L"Couldn't ask the backend whether you may cheat: try again in a moment"));
        });
    });
}

// The pawn of a player whose profiles came late. AFortPlayerController::CanRestartPlayer (12.00 slot 0x19C, 14.20 0x2ABD1B0)
// refuses one while they are fetched ("IsFinalizingMcpLogin() returned true"), and the game mode asks it twice at most: as
// the match starts and in OnReadyToStartMatch (14.20 0x2B321D0: PlayerCanRestart, then RestartPlayer), which this repeats
// once. Epic's own second request, if its server had one, isn't in the builds: Login's completion is unbound.
static void RestartPlayerAfterMcpLogin(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    UWorld* const World = PlayerController->GetWorld();
    AFortGameMode* const GameMode = World ? Cast<AFortGameMode>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
    AFortPlayerState* const FortPlayerState = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState)));
    // Only the first pawn: a player who had one (bHasStartedPlaying) is dead or respawns the mode's own way. A player who
    // isn't ready yet is asked for by their report, and PlayerCanRestart refuses a spectator.
    if (!GameMode || !FortPlayerState || FortPlayerState->bHasStartedPlaying || PlayerController->Pawn || !PlayerController->bReadyToStartMatch)
    {
        return;
    }
    // Not once a bus has flown: it takes the players along without a pawn, and they get theirs as they jump.
    AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    const bool bBusHasFlown = GameState && GameState->GamePhase > EAthenaGamePhase::GetWarmup() && AFortGameStateAthena::HasAircraftStartTime() && GameState->AircraftStartTime > 0.0f;
    const bool bCanRestart = !bBusHasFlown && GameMode->PlayerCanRestart(PlayerController);
    if (bCanRestart)
    {
        GameMode->RestartPlayer(PlayerController);
    }
    UE_LOG(LogFort, Log, TEXT("Late profiles: %s was ready before they came in, %s"), *GetNameSafe(PlayerController),
        PlayerController->Pawn ? TEXT("has a pawn now") : bBusHasFlown ? TEXT("the bus gives the pawn") : bCanRestart ? TEXT("but got no pawn") : TEXT("the game mode gives none now"));
#endif
}

// Epic's InitializeMcpProfile (21.40 0x14AB5AC30, 12.61 0xFFFF80099B3AB4A0, 1.7.2 0x7FF74EEC0CF0) is intact in every
// build and called by Epic's own AFortGameMode::Login (21.40 0x149E2A103, 12.61 0xFFFF80099AE8D560, 1.7.2 0x7FF74EC2ED50),
// ReceivedPlayer and SeamlessTravelFrom. It only sets up the profiles: ReinitializeAllMcpProfiles (21.40 0x14AB87840,
// 12.61 slot 899) spawns the WorldInventory and OutpostInventory actors, then PostCreateMcpProfile and the profile
// delegates; it gives no item. Epic's grant is compiled out of every exe with nothing left to restore or bind: 21.40's
// AFortGameModeAthena::GetStartingItems (0x148FC33A0, StartingItems plus the mutators' overrides) has no caller,
// AFortPlayerController has no InitializeInventory override (only IFortInventoryOwnerInterface's stub 0x14500BB30),
// SpawnQuickBars is client-only from 7.40 (21.40 Athena's spawns ClientQuickBars), and no profile delegate fires for it.
// So Core's setup runs right after Epic's call returns, the first moment the world inventory exists.
bool AFortPlayerController::InitializeMcpProfile(const void* OnComplete)
{
#if WITH_SERVER_CODE
    // Login passes an unbound OnComplete, and a player whose profiles come after both their ready report and the match's
    // start is never asked for again (RestartPlayerAfterMcpLogin): Core's own completion goes in its place.
    TBaseDelegate<void, const FMcpQueryResult&> OnProfilesSynchronized;
    if (bMcpLoginBlocksRestart && Role == ROLE_Authority && OnComplete && !static_cast<const FDelegateBase*>(OnComplete)->IsBound())
    {
        OnProfilesSynchronized.CopyFrom(TBaseDelegate<void, const FMcpQueryResult&>::CreateWeakLambda(this, [this](const FMcpQueryResult&)
        {
            // UFortRegisteredPlayerInfo::UpdateSynchronizeRequest (14.20 0x26AC960) runs this before it takes the request
            // off the list that CanRestartPlayer asks, so the player is still refused here.
            if (UWorld* const World = GetWorld())
            {
                World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this]() { RestartPlayerAfterMcpLogin(this); }));
            }
        }));
        OnComplete = &OnProfilesSynchronized;
    }
#endif
    const bool bInitialized = InitializeMcpProfileOG(this, OnComplete);

#if WITH_SERVER_CODE
    // Cheats are on for every player from the moment they join (#65, #69), pawn or not: Possess grants it too, but a
    // player without a pawn (Battle Royale before its spawn was restored) never got one, and every "cheat" was dropped.
    if (Role == ROLE_Authority && !CheatManager)
    {
        AddCheats(true);
        UE_LOG(LogFort, Log, TEXT("InitializeMcpProfile: %s has cheat manager %s"), *GetNameSafe(this), *GetNameSafe(static_cast<UObject*>(CheatManager)));
    }

    // The controller's first initialisation: its quickbars aren't spawned yet. 7.40 (CL-5046157) has no server quickbars
    // (QuickBars reads as null there), so the first is kept per controller (TakeFirstSetup).
    const bool bFirstInitialization = Role == ROLE_Authority && (HasQuickBars() ? !QuickBars : TakeFirstSetup(this));
    if (bFirstInitialization)
    {
        SpawnQuickBars();
        UWorld* World = GetWorld();
        AFortGameModeAthena* AthenaGameMode = World ? Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
        if (AthenaGameMode)
        {
            AFortPlayerControllerAthena* const AthenaController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(this));
            if (AthenaController)
            {
                AthenaController->SetupBackpackSize();
                // Creative's bIsAllowedToPublish, asked while the profiles are set up so it reaches the client before its
                // island menu is built (FortPlayerControllerAthenaCreativeIslands.cpp).
                AthenaController->QueryPublishingPermission();
                AthenaController->GiveTutorialPickaxe();
            }
            // Without a pickaxe the building pieces stay out too (#1207), Core's: the client equips the first wall it slots
            // (13.00 AddItemInternal 0x24B9D60), and with an empty primary bar neither the build key nor
            // Gameplay.Action.Player.BlockBuildMode, which Party Royale's modifier gives, takes it out of build mode again
            // (0x27E6A80 -> 0x24E2B80, no focus for an empty slot).
            if (!AthenaController || AthenaController->PlaylistRequiresPickaxe())
            {
                GiveStartingItems(AthenaGameMode->StartingItems);
            }
        }
        else if (UGameDataSTW* GameDataSTW = UFortAssetManager::Get().GetGameDataSTW())
        {
            InitializeInventory(GameDataSTW->DefaultInventoryList);
        }
        else if (UFortGameData* GameData = UFortAssetManager::Get().GetGameData())
        {
            InitializeInventory(GameData->DefaultInventoryList);
        }
    }
#endif

    return bInitialized;
}

void AFortPlayerController::SetRotatePawnToCamera(bool bNewRotatePawnToCamera)
{
    Reflection::FParams Params(StaticFunction_SetRotatePawnToCamera());
    Params.Set(L"bNewRotatePawnToCamera", bNewRotatePawnToCamera);
    Params.Call(this);
}

bool AFortPlayerController::GetRotatePawnToCamera() const
{
    Reflection::FParams Params(StaticFunction_GetRotatePawnToCamera());
    return Params.Call(const_cast<AFortPlayerController*>(this)) ? Params.Take<bool>(L"ReturnValue") : true;
}

void AFortPlayerController::ServerSetPartyOwner(const FUniqueNetIdRepl& PartyOwnerUniqueId)
{
    // Called on the server, the RPC runs its own _Implementation (1.7.2 0x828360): the player state's
    // PartyOwnerUniqueId, then the game session's lobby beacon (0x6E8360). The id is copied with its script struct:
    // 1.11's FUniqueNetIdRepl is 4.20's, 0x28 bytes, which Core's 0x18 declaration doesn't cover (#175).
    Reflection::FParams Params(StaticFunction_ServerSetPartyOwner(), true);
    if (Params.CopyStruct(L"PartyOwnerUniqueId", &PartyOwnerUniqueId))
    {
        Params.Call(this);
    }
}

static void AddHeroAbilityKitGadgetsToQuickBars(AFortPlayerController* PlayerController);
static void ApplyHomebaseGadgets(AFortPlayerController* PlayerController);
static void RemoveSurplusBuildingTools(AFortPlayerController* PlayerController);
static bool ApplyHeroLoadoutGadgetsAndItems(AFortPlayerController* PlayerController);
static void EndWeaponAbilities(AFortPlayerController* PlayerController, AFortWeapon* Weapon);

void AFortPlayerController::Possess(APawn* InPawn)
{
    const bool bAthenaPossess = AthenaPossessOG && Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(this));
    const FPossessFunction* ZonePossess = ZonePossessOGs.Find(*reinterpret_cast<void***>(this));
    (ZonePossess ? *ZonePossess : bAthenaPossess ? AthenaPossessOG : PossessOG)(this, InPawn);

#if WITH_SERVER_CODE
    // The server forwards a player's voice only to players whose voice handshake it completed (UNetConnection's
    // ShouldReplicateVoicePacketFrom, 1.7.2 0x223C880: the receiving controller's MuteList.bHasVoiceHandshakeCompleted),
    // which AGameModeBase::UpdateGameplayMuteList does on login. Core-Backend #54's testers never got the handshake on
    // their clients, so it is completed here too if it hasn't been.
    if (Role == ROLE_Authority && Finder::ResolveVoiceHandshake())
    {
        uint8_t& bHandshakeCompleted = *reinterpret_cast<uint8_t*>(reinterpret_cast<uint8_t*>(this) + Natives::APlayerController_VoiceHandshakeCompletedOffset);
        if (!bHandshakeCompleted)
        {
            UE_LOG(LogFortPlayerController, Log, TEXT("Voice chat: %s's voice handshake wasn't completed; Core completes it so they hear voice"), *GetName());
            bHandshakeCompleted = 1;
        }
    }

    // CoreV2 #688 (owner-approved): the server's camera manager has no roll. Each ServerMove (9.00 0x2BB4C50) sets the
    // control rotation to the client's view, roll included (ClientRoll), then runs UpdateRotation (0x17CCBA0), whose
    // ProcessViewRotation (0x1244980 -> 0x2F2E370) clamps it with this camera's LimitViewRoll. Epic's limits are the
    // engine's +-89.9 (MainPlayerCamera_C and the Fort camera classes keep them), so a roll the 8.00+ camera modes left
    // on the client stays in the server's control rotation, and Epic's server code sends that rotation back to the
    // client: the guided missile's StoredControlRotation (SetupRemoteControlPawn 0x1877120, whose OnRep 0x186B3B0 sets
    // the client's control rotation), Core's death view (ClientSetSpectatorCamera). The client's own roll easing
    // (bZeroingCameraRoll) runs only while its camera mode asks for it. Builds without it have no rolling camera.
    if (Role == ROLE_Authority && HasZeroingCameraRoll() && APlayerCameraManager::HasViewRollLimits())
    {
        APlayerCameraManager* const CameraManager = PlayerCameraManager;
        if (CameraManager && (CameraManager->ViewRollMin != 0.f || CameraManager->ViewRollMax != 0.f))
        {
            UE_LOG(LogFort, Log, TEXT("Possess: %s's server camera %s had roll limits %f..%f, now 0"), *GetNameSafe(this),
                *GetNameSafe(reinterpret_cast<UObject*>(CameraManager)), CameraManager->ViewRollMin, CameraManager->ViewRollMax);
            CameraManager->ViewRollMin = 0.f;
            CameraManager->ViewRollMax = 0.f;
        }
    }

    // UpdateRotation only turns the pawn to the camera (FaceRotation) while this is on. The DBNO death montage's
    // AnimNotifyState_DisablePawnRotation turns it off and can't turn it back on once the dying pawn has lost its
    // controller; only ClientRestart_Implementation re-arms it, and that runs on the owning client. Without this the
    // respawned pawn keeps its spawn facing on the server, so moving any other way is backpedalling there (#64).
    // The flag is the pawn's CharacterMovement->bUseControllerDesiredRotation (10.10 0x1A07220). A character vehicle the
    // player drives (the B.R.U.T.E.) turns to its movement with it off, and keeps running physics with no controller
    // once the driver gets out (bRunPhysicsWithNoController): with it on, the Fort character movement's
    // ComputeOrientToMovementRotation (10.10 0x17C5340, from PhysicsRotation 0x2F53F20) asks the null Controller for its
    // desired rotation and the server crashes (10.00 CL-7704164 at 0x17BEF0E).
    if (Role == ROLE_Authority && MyFortPawn && !Cast<AFortCharacterVehicle>(reinterpret_cast<UObject*>(static_cast<AFortPawn*>(MyFortPawn))) && !GetRotatePawnToCamera())
    {
        SetRotatePawnToCamera(true);
        UE_LOG(LogFort, Log, TEXT("Possess: %s had pawn-to-camera rotation off on the server, turned it back on"), *GetNameSafe(this));
    }

    // Cheats are on for every player (#65): ServerCheat_Implementation runs the client's "cheat <command>" on this
    // controller's cheat manager, which the game mode never allows on a dedicated server.
    if (Role == ROLE_Authority && !CheatManager)
    {
        AddCheats(true);
        UE_LOG(LogFort, Log, TEXT("Possess: %s has cheat manager %s"), *GetNameSafe(this), *GetNameSafe(static_cast<UObject*>(CheatManager)));
    }

    // 8.30 on: the player's shots are confirmed to their client, whichever pawn they shoot from.
    if (AFortPawn* const ShootingPawn = Role == ROLE_Authority ? Cast<AFortPawn>(reinterpret_cast<UObject*>(InPawn)) : nullptr)
    {
        UFortGameplayAbility_RangedWeapon::BindConfirmTargetData(ShootingPawn->AbilitySystemComponent);
    }

    // The Guided Missile (#396): the missile is a pawn the player flies (AFortRemoteControlledPawnAthena, a Battle Royale
    // player pawn class), which its SetupRemoteControlPawn possesses with the player's controller while their own pawn
    // stays behind holding the launcher; letting go of it possesses the player's pawn again with its bBeingRepossessed
    // set. Neither is a new pawn for the player, and Epic's code treats them so: AFortPlayerPawnAthena::PossessedBy
    // (5.41 0xC63200) gives the game mode's effects only while bBeingRepossessed isn't set, and the missile's class
    // empties ResetGameplayAttributes (its slot 0x17B is the shared empty function, 0x118A970 its parent's; 4.2's too).
    // What follows sets up a pawn the player plays from now on: the hero's character parts went on the missile
    // (SetupHero's ApplyCharacterCustomization), the quickbar's activation had the client equip the launcher on it
    // (ClientExecuteInventoryItem), and the way back reset the player's health and shield to full. The missile and the
    // pawn it returns to keep the player's hero, items and attributes as they are.
    // A character vehicle (the B.R.U.T.E., 9.10+) is the same (#790): an AFortPlayerPawnAthena its driver possesses while
    // their own pawn waits, given back on exit with bBeingRepossessed set. Its vtable keeps the player pawn's
    // ResetGameplayAttributes (10.10 CL-7955722 0x19B54A0 at slot 0x222 of AFortCharacterVehicle's and
    // AFortCharacterVehicle_Ostrich's), which resets the player state's attributes through its PlayerInfo, so the driver
    // left the mech with the hero's starting shield (none). Nor is the vehicle's death the player's (OnPlayerPossessedPawn).
    if (Role == ROLE_Authority && InPawn)
    {
        UObject* const PawnObject = reinterpret_cast<UObject*>(InPawn);
        const bool bRemoteControlled = Cast<AFortRemoteControlledPawnAthena>(PawnObject) != nullptr;
        const bool bCharacterVehicle = !bRemoteControlled && Cast<AFortCharacterVehicle>(PawnObject) != nullptr;
        const AFortPlayerPawn* const ReturningPawn = bRemoteControlled || bCharacterVehicle ? nullptr : Cast<AFortPlayerPawn>(PawnObject);
        if (bRemoteControlled || bCharacterVehicle || (ReturningPawn && ReturningPawn->IsBeingRepossessed()))
        {
            UE_LOG(LogFort, Log, TEXT("Possess: %s %s %s"), *GetNameSafe(this),
                bRemoteControlled ? TEXT("flies the remote-controlled") : bCharacterVehicle ? TEXT("drives the character vehicle") : TEXT("is back in their pawn"),
                *GetNameSafe(InPawn));
            return;
        }
    }

    // The player's cheats on the pawn they play now, whatever it is (a disguise's too): a dead pawn's cheat speed leaves
    // the player state's movement set, and the boosts, speed and nocooldown's charges go on the new pawn (next tick).
    if (Role == ROLE_Authority)
    {
        AFortPawn::RestoreCheatMoveSpeedsOfDeadPawns();
        UFortCheatManager::ReapplyBoosts(this);
        // An outpost's owner hears of their account inventory's changes (a storm shield upgrade's new level).
        if (AFortPlayerControllerOutpost* OutpostController = Cast<AFortPlayerControllerOutpost>(reinterpret_cast<UObject*>(this)))
        {
            OutpostController->BindToAccountInventoryChanged();
        }
        // 7.40 on: the quest manager the native senders ask (the damage flush's GetQuestManager(Invalid)) lists which
        // quests listen to each stat event (#738, #740).
        if (UFortQuestManager* QuestManager = GetQuestManager(ESubGame::GetInvalid()))
        {
            QuestManager->BindQuestsUpdated();
            if (AFortPawn* const PlayedPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(InPawn)))
            {
                QuestManager->BindDamageDone(PlayedPawn->AbilitySystemComponent);
                QuestManager->BindAbilityCommitted(PlayedPawn->AbilitySystemComponent);
            }
            // 11.00: the match's XP events go to the player's XP component, and its client's XP bar shows once it's registered.
            AFortPlayerControllerAthena* AthenaController = UFortPlayerControllerAthenaXPComponent::IsAvailable() ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(this)) : nullptr;
            if (UFortPlayerControllerAthenaXPComponent* XPComponent = AthenaController ? static_cast<UFortPlayerControllerAthenaXPComponent*>(AthenaController->XPComponent) : nullptr)
            {
                XPComponent->RegisterWithQuestManager(QuestManager);
            }
        }
    }

    // 5.40: the pawn going down (its StartDBNO's OnPlayerStartDBNO) drops what drops on DBNO.
    if (AFortPlayerPawnAthena* AthenaPawn = Role == ROLE_Authority ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(InPawn)) : nullptr)
    {
        AthenaPawn->BindPlayerStartDBNO();
        AthenaPawn->BindMedConsumableCueForDrinker();
        AFortAthenaMutator_Cobalt::BindPowerCancelTagClearing(GetWorld());
    }

    // Battle Royale: the match hears when this pawn dies and when the player leaves (their results), and a player the
    // game moved to another team comes back in its squad.
    if (AFortGameModeAthena* Athena = Role == ROLE_Authority ? AFortGameModeAthena::GetCurrent(this) : nullptr)
    {
        Athena->OnPlayerPossessedPawn(this, InPawn);
    }

    AFortPlayerState* FortPlayerState = Role == ROLE_Authority && MyFortPawn ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState))) : nullptr;
    // A pawn that takes the place of one the player already played (a respawn), before the first one marks them playing.
    const bool bReplacesPlayedPawn = FortPlayerState && FortPlayerState->bHasStartedPlaying;
    if (FortPlayerState && !FortPlayerState->bHasStartedPlaying)
    {
        FortPlayerState->bHasStartedPlaying = true;
        FortPlayerState->ForceNetUpdate();
    }

    // A disguise (#134, "cheat disguise") possesses a pawn of another kind, a husk or another player pawn class, and gives
    // the player's own pawn back after: the player keeps their hero, attributes and items through it, so only what the
    // possessed pawn needs to be played runs (its character parts, and a player pawn's equipped item).
    const bool bDisguisePossess = UFortCheatManager::bDisguisePossess;
    AFortPlayerPawn* const PossessedPlayerPawn = Role == ROLE_Authority ? Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(static_cast<AFortPawn*>(MyFortPawn))) : nullptr;
    if (Role == ROLE_Authority && InPawn && !PossessedPlayerPawn)
    {
        UE_LOG(LogFort, Log, TEXT("Possess: %s plays %s, not a player pawn"), *GetNameSafe(this), *GetNameSafe(InPawn));
        return;
    }

    // The game state's gameplay modifiers on the player's new pawn (#399): a playlist's ModifierList (Soaring Solos' and
    // Soaring 50's RedeployGlider_Modifier: GA_LTM_Player_Redeploy, which Jump in the air triggers, and
    // GE_Athena_Glider_Redeploy's Athena.Ability.RedeployGlider, which lets the glider open again) and a Save the World
    // zone's. The pawn took the player state's ability system in the Possess above (AFortPlayerPawn::PossessedBy, 5.41
    // 0x11894F0, through InitAbilitySystemComponent to InitAbilitySystemComponentFromPlayerState, 0x1180940). An actor
    // whose ability system is ready hands it to AFortGameStateZone::OnAbilitySystemInterfaceReadyForPersistentGameplayEffects
    // (5.41 0xE81110), which applies every active modifier: AFortAIPawn's (0x115EA50, from its PostInitializeComponents)
    // and the building actors' (0xC9A230) still do. The player pawn's call is compiled out of every client build checked
    // (1.8.1, 4.2, 5.21, 5.41 and 6.00 have only those two callers), so after the playlist loaded
    // (AFortGameStateAthena::UpdatePlaylistDependentData, 0xC08BC0, registers the modifiers and applies them to the
    // player pawns there are then) a pawn got nothing. The functions it sits in are intact and run on clients too
    // (OnRep_PlayerState), so Core makes the call here, once the possession that readied the pawn's ability system is done.
    // Not for a pawn taken back from the remote-controlled pawn (returned above): it had them already. What it grants is
    // the player state's and outlives the pawn: the pawn the player leaves the bus with gets no second ability (the ability
    // set skips one the ability system has) and, with the effects of its former pawn taken back first, no second effect.
    UAbilitySystemComponent* const PawnAbilitySystem = PossessedPlayerPawn && !bDisguisePossess ? static_cast<UAbilitySystemComponent*>(PossessedPlayerPawn->AbilitySystemComponent) : nullptr;
    UWorld* const PawnWorld = PawnAbilitySystem ? GetWorld() : nullptr;
    AFortGameStateZone* const GameStateZone = PawnWorld ? Cast<AFortGameStateZone>(reinterpret_cast<UObject*>(PawnWorld->GetGameState())) : nullptr;
    if (GameStateZone && Finder::ResolvePersistentGameplayEffectsLive())
    {
        static UClass* const AbilitySystemInterfaceClass = FindObject<UClass>(nullptr, L"/Script/GameplayAbilities.AbilitySystemInterface");
        void* const PawnInterface = AbilitySystemInterfaceClass ? Natives::UObject_GetInterfaceAddress(PossessedPlayerPawn, AbilitySystemInterfaceClass) : nullptr;
        if (GameStateZone->OnAbilitySystemInterfaceReadyForPersistentGameplayEffects(static_cast<IAbilitySystemInterface*>(PawnInterface)))
        {
            UE_LOG(LogFort, Log, TEXT("Possess: %s's %s has the game state's gameplay modifiers"), *GetNameSafe(this), *GetNameSafe(PossessedPlayerPawn));
        }
    }

    // 8.00 (CL-5203069) on, a player's generic ability set (jump, sprint, crouch, interact, DBNO, ...; GAS_AthenaPlayer in
    // the Athena sub game) comes from UFortGlobals::InitializePlayerGameplayAbilities, on the player state's ability system
    // the pawn has just taken, in every sub game. Epic's player call is server code, compiled out of every client exe
    // (21.40 too). Where it ran: 21.40's UFortGlobals::EquipGameFeaturePlayerAbilitySetForAllInitializedPlayers
    // (0x149E7C330) gives a feature's set to each controller whose pawn is an AFortPlayerPawn with
    // ShouldInitializeGameplayAbilitiesForPlayer() (false for AFortRemoteControlledPawnAthena and AFortCharacterVehicle,
    // returned above), so the grant runs when a controller possesses a player pawn. Best guess: the server half of
    // AFortPlayerPawn::PossessedBy, which this Possess wraps. Before 8.00 the set comes from UFortGlobals::Hook's fallback.
    if (PossessedPlayerPawn && !bDisguisePossess && Natives::UFortGlobals_ApplyHeroEffectsAndAbilitiesCampaignOnly)
    {
        static UClass* const PlayerStateInterfaceClass = FindObject<UClass>(nullptr, L"/Script/GameplayAbilities.AbilitySystemInterface");
        UObject* const PlayerStateObject = reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState));
        void* const PlayerStateInterface = PlayerStateInterfaceClass && PlayerStateObject ? Natives::UObject_GetInterfaceAddress(PlayerStateObject, PlayerStateInterfaceClass) : nullptr;
        UFortGlobals::InitializePlayerGameplayAbilities(static_cast<IAbilitySystemInterface*>(PlayerStateInterface));
    }

    AFortPlayerControllerAthena* AthenaController = !bDisguisePossess && Role == ROLE_Authority && MyFortPawn && AFortGameModeAthena::GetCurrent(this) ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(this)) : nullptr;
    const UFortHero* AthenaHero = AthenaController ? AthenaController->SetupHero() : nullptr;

    // 1.8: no player's pawn reaches the clients with an empty glider (#80). Its loadout was copied from the controller's
    // by the Possess above, and replicates once this returns.
    if (AthenaController)
    {
        AFortPlayerPawnAthena* const AthenaPawn = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<AFortPawn*>(MyFortPawn)));
        AthenaController->RestoreOutfitLockedCosmetics(AthenaPawn);
        AthenaController->FillEmptyLoadout(AthenaPawn);
    }

    if (AFortPlayerPawn* PlayerPawn = PossessedPlayerPawn)
    {
        // A pawn takes the hero's character parts (its skeletal mesh and anim class) when the player state's parts change
        // (1.8 0x88C280, after OnRep_CharacterParts). Save the World sets the hero before the pawn exists, so the server's
        // pawn kept its class defaults; PlayerPawn_Ninja's have no mesh or anim class, so without this its montages and
        // root motion never ran on the server (#102, #103). Battle Royale's SetupHero above already sets them on this pawn.
        AFortPlayerState* PartsState = !AthenaController ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState))) : nullptr;
        // Update v12.10's locker in Save the World (#1092): with Battle Royale outfits on (UsesAthenaOutfitsInSTW), Epic's
        // AFortPlayerState::ApplyCharacterCustomization (12.21 0x22B89A0) dresses the player from the controller's cosmetic
        // loadout, which GetOrInitializeHero (0x2233DA0) filled from the campaign profile's Save the World locker; it
        // falls back to the hero's parts without one. Its caller in Save the World, AFortPlayerStateZone's
        // ApplyCustomizationToCharacter (0x22B97C0, a virtual nothing in the client exe calls), is stripped server code,
        // so the player kept the parts Core's SetHeroType gave from the hero. Called here, as Battle Royale's is from
        // TrySetHeroImplementation, once the pawn exists; builds before that locker keep the hero's parts.
        if (PartsState && !bDisguisePossess && Role == ROLE_Authority && !AFortGameModeAthena::GetCurrent(this) && AFortPlayerState::CanApplyCharacterCustomization()
            && UFortRuntimeOptions::UsesAthenaOutfitsInSTW())
        {
            PartsState->ApplyCharacterCustomization(PlayerPawn);
        }
        if (PartsState)
        {
            PartsState->OnRep_CharacterParts();
        }

        // A disguise keeps the player's health and shield (the player state's attributes) as they were.
        if (!bDisguisePossess)
        {
            PlayerPawn->ResetGameplayAttributes();
        }
        if (AthenaController)
        {
            UFortHeroType* HeroType = AthenaHero ? AthenaHero->GetHeroTypeBP() : nullptr;
            UE_LOG(LogFort, Log, TEXT("Possess: %s plays %s with health %.0f/%.0f, shield %.0f/%.0f"), *GetNameSafe(this), *GetNameSafe(HeroType),
                PlayerPawn->GetHealth(), PlayerPawn->GetMaxHealth(), PlayerPawn->GetShield(), PlayerPawn->GetMaxShield());
        }
    }

    // A gadget the player was given without a pawn (9.00's big team glider, at BusFlying) gets its data now (#672).
    AFortPlayerControllerZone* const GadgetController = AthenaController && PossessedPlayerPawn ? Cast<AFortPlayerControllerZone>(reinterpret_cast<UObject*>(this)) : nullptr;
    if (GadgetController)
    {
        GadgetController->ApplyInventoryGadgetData();
    }

    // "cheat skin" (#134, #136): after a respawn, the look the player chose instead of the one the hero (Battle Royale's
    // SetupHero above) put back. Only its look: the attributes above stay the player's own hero's.
    if (PossessedPlayerPawn && !bDisguisePossess)
    {
        UFortCheatManager::ReapplySkin(this);
        // "cheat maxhealth" and "cheat setmaxshield" (#165): the attribute reset above gave the pawn its hero's maximums.
        UFortCheatManager::ReapplyMaxHealthAndShield(this);
    }

    // 1.8: the backpack size and the pickaxe come with the loadout, made when the pawn first spawns.
    if (AthenaController && OverriddenBackpackSize <= 0)
    {
        AthenaController->SetupBackpackSize();
    }
    if (AthenaController)
    {
        AthenaController->GiveLoadoutPickaxe();
        // 16.10 on: a player who respawns in a Creative game.
        AFortMinigame::NotifyPlayerRespawned(AthenaController);
    }

    AFortQuickBars* Bars = QuickBars;
    // Battle Royale's inventory is the game mode's StartingItems (with its own pickaxe) and what the player loots: no
    // hero gadgets, harvesting tool from the account's attribute or homebase gadgets. The native homebase effects skip
    // Athena too (UFortRegisteredPlayerInfo 0x5DC040, through the Athena check 0x5EAF90).
    // 7.40 (CL-5046157) has no server quickbars (HasQuickBars), so this needed none there (#533: a 7.40 Save the World
    // player had no harvesting tool). Its client builds its own and slots the harvesting tool it finds in the world
    // inventory (AFortPlayerController's quickbar setup 0x1431460 walks UFortGameData::HarvestingTools, "HarvestToolAsset
    // %s is valid"); one that arrives later is slotted by the client's world inventory update (0x14072F0, which calls
    // TryAddToQuickBar 0x1438C20 for each item not yet on its quickbars).
    if (Role == ROLE_Authority && (Bars || !HasQuickBars()) && MyFortPawn && !bDisguisePossess && !AFortGameModeAthena::GetCurrent(this))
    {
        RemoveSurplusBuildingTools(this);
        AddHeroAbilityKitGadgetsToQuickBars(this);
        ApplyHarvestingTool();
        ApplyHomebaseGadgets(this);
        LogHomebaseStats(this);

        // 7.40: the two flags the client's quickbar setup waits on (0x1409670) are set again here. InitializeInventory
        // sets them during Login, and PostLogin clears them: AFortGameMode::GenericPlayerInitialization (0x100D770) calls
        // the controller's slot 0x293 (0x1416A20) and, on the client, the ClientOnGenericPlayerInitialization RPC
        // (0x13F30E0) that runs the same slot; it calls slot 0x297 (0x14259E0), which zeroes both (mov word [+0x170C], 0).
        // Nothing set them after that, so they never reached the client as true and it built no quickbars: no harvesting
        // tool or weapon slot in any 7.40 Save the World mission (#1177, #533). Epic's server set them once the
        // inventories were made, which there came after the player's initialization (stripped; its function wasn't
        // found). They replicate with UpdateQuickBars as their RepNotify.
        if (!HasQuickBars() && HasInitializedInventoryFlags() && WorldInventory && (!bHasInitializedWorldInventory || !bHasInitializedHeroInventory))
        {
            bHasInitializedWorldInventory = true;
            bHasInitializedHeroInventory = true;
            ForceNetUpdate();
            UE_LOG(LogFort, Log, TEXT("Possess: %s's world and hero inventories are ready for its quickbars again (the player's initialization cleared both flags)"), *GetNameSafe(this));
        }

        // 7.40: the layout InitializeInventory cached at login (RestorePlayerQuickBars) goes to the client now. Sent from
        // Login it was lost, as the controller had no connection yet (#533: the client never built its quickbars).
        // The client takes only the first (ClientUpdateQuickBarRecordsCache_Implementation 0x13F4D20 checks
        // bHasReceivedQuickBarRecords), then runs UpdateQuickBars (slot 0x338, 0x143CC30), which builds the quickbars.
        // 8.20+ has the RPC on AFortPlayerControllerPvE: 8.40 CL-6005771's _Implementation 0x1682890 sets +0x246D, the
        // only thing its UpdateQuickBars (slot 0x32F, 0x165A480) waits on (slot 0x32E, 0x16A2290); without it no
        // quickbar was built (#624).
        FQuickBar* PrimaryRecord = nullptr;
        FQuickBar* SecondaryRecord = nullptr;
        if (!HasQuickBars() && GetQuickBarRecordsCache(PrimaryRecord, SecondaryRecord) && ClientUpdateQuickBarRecordsCache(*PrimaryRecord, *SecondaryRecord))
        {
            UE_LOG(LogFort, Log, TEXT("Possess: %s is sent its quickbar layout"), *GetNameSafe(this));
        }
    }

    if (Role == ROLE_Authority && Bars && MyFortPawn)
    {
        // A Battle Royale player spawns holding the harvesting tool (slot 0) when the building bar has the focus. Both
        // bars start focused on slot 0, and adding an item to a bar's focused slot focuses that bar
        // (ServerAddItemInternal_Implementation, 1.8 0x693DF0), which unfocuses the other one (-1). 1.7.2's first
        // starting item is the pickaxe; 1.8's are the building pieces, its pickaxe coming later from the loadout, so the
        // wall was held (#106) and the activation of the primary bar's focused slot (-1) did nothing. A player who died
        // or boarded the aircraft in build mode spawns with the pickaxe too.
        FQuickBar& PrimaryQuickBar = Bars->PrimaryQuickBar;
        int32_t ActivatedSlot = PrimaryQuickBar.CurrentFocusedSlot;
        if (AthenaController && ActivatedSlot < 0)
        {
            UE_LOG(LogFort, Log, TEXT("Possess: %s had the building bar focused, it holds the harvesting tool"), *GetNameSafe(this));
            ActivatedSlot = 0;
        }

        // Save the World's respawn (#424): the quickbar showed the weapon and the new pawn held nothing. The activation
        // equips nothing on the server: AFortQuickBars::ServerActivateSlotInternal_Implementation (6.02 CL-4461277 0xFBF380)
        // focuses the slot and calls AFortPlayerController::ExecuteInventoryItem (0x11E04C0), which sends the client
        // ClientExecuteInventoryItem only while CanPerformAction(Gameplay.Action.Player.ChangeEquipment) holds (0x11D2FA0:
        // a pawn out of stasis whose ability system doesn't block the tag; "Cannot execute inventory item - due to blocked
        // ActionPlayerChangeEquipment tag" otherwise, a Verbose line). The client's ClientExecuteInventoryItem_Implementation
        // (0x11D4840) checks the same against the pawn it has, keeps the item pending while it can't (its PlayerTick,
        // 0x1213A40, tries again) and then sends ServerExecuteInventoryItem, whose ServerExecute (the weapon's, 0x136CA30)
        // equips the server's pawn. At a respawn both checks meet a pawn in passing: on the server the new pawn on the
        // ability system the dead one leaves behind (the player state's), on the client the dead pawn, or none, until the
        // new one and its health have replicated. Battle Royale's respawn equips the slot itself below, as the pawn is
        // skydiving. 4.0's bForceExecution is the game's own way past both checks: the client runs the execute as it
        // arrives, and a weapon's ClientExecute (0x29E340, false) sends ServerExecuteInventoryItem for the server's pawn,
        // whichever pawn the client has yet. Only for a weapon: a gadget's execute is its ability.
        bool bForceExecution = false;
        TStructArray<FQuickBarSlot>& ActivatedSlots = PrimaryQuickBar.Slots;
        if (!AthenaController && bReplacesPlayedPawn && !bDisguisePossess && ActivatedSlot >= 0 && ActivatedSlot < ActivatedSlots.Num())
        {
            const TArray<FGuid>& SlotItems = ActivatedSlots[ActivatedSlot].Items;
            AFortInventory* Inventory = WorldInventory;
            UFortWorldItem* SlotItem = Inventory && SlotItems.Num() > 0 ? Inventory->FindWorldItem(SlotItems[0]) : nullptr;
            FFortItemEntry* SlotEntry = SlotItem ? &static_cast<FFortItemEntry&>(SlotItem->ItemEntry) : nullptr;
            UFortItemDefinition* SlotDefinition = SlotEntry ? static_cast<UFortItemDefinition*>(SlotEntry->ItemDefinition) : nullptr;
            bForceExecution = Cast<UFortWeaponItemDefinition>(SlotDefinition) != nullptr;
            if (bForceExecution)
            {
                UE_LOG(LogFort, Log, TEXT("Possess: %s's new pawn %s takes slot %d's %s (forced execution)"), *GetNameSafe(this), *GetNameSafe(static_cast<AFortPawn*>(MyFortPawn)),
                    ActivatedSlot, *GetNameSafe(SlotDefinition));
            }
        }
        Bars->ServerActivateSlotInternal(EFortQuickBars::GetPrimary(), ActivatedSlot, 0.0f, false, bForceExecution);

        // A pawn leaving the aircraft is already skydiving here (Battle Royale's Possess, 1.7.2 0x441AD0, exits the
        // aircraft). The activation above only asks the client to equip the slot's item (ClientExecuteInventoryItem,
        // 0x8058A0), which needs the client to have the new pawn and nothing blocking a change of equipment. Skydiving only
        // holsters the pawn's current weapon (0x44DDA0) and landing draws it again (0x41AB80), so without one the player
        // landed empty-handed (#82). Equip the focused item now, as the client's request would.
        AFortPlayerPawnAthena* AthenaPawn = AthenaController ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<AFortPawn*>(MyFortPawn))) : nullptr;
        const int32_t FocusedSlot = PrimaryQuickBar.CurrentFocusedSlot;
        TStructArray<FQuickBarSlot>& Slots = PrimaryQuickBar.Slots;
        if (AthenaPawn && AthenaPawn->bIsSkydiving && !static_cast<AFortWeapon*>(AthenaPawn->CurrentWeapon) && FocusedSlot >= 0 && FocusedSlot < Slots.Num())
        {
            const TArray<FGuid>& SlotItems = Slots[FocusedSlot].Items;
            if (SlotItems.Num() > 0)
            {
                ServerExecuteInventoryItem_Implementation(SlotItems[0]);
                UE_LOG(LogFort, Log, TEXT("Possess: %s left the aircraft holding %s"), *GetNameSafe(this), *GetNameSafe(static_cast<AFortWeapon*>(AthenaPawn->CurrentWeapon)));
            }
        }
    }

    // OnPlayerPawnPossessed (#553): 7.30, 7.40 and 8.00 have no broadcast of it left; AFortPlayerController's OnPossess is
    // only a jump to APlayerController's (8.00 0x145E0A0 -> 0x2B74330, 7.40 0x141E4C0 -> 0x2B0BC90). Its listeners: the
    // minigame's OnPlayerPawnPossessed (8.00 0x1229230, the new pawn's OnDied for the game's player data) and
    // PutPlayerIntoStasis (0x122C9B0), and Athena_PlayerController's ReactToPawnPossession, whose PawnPossessedDispatcher
    // the Game Starting Inventory's OnPawnPossessed hears (GrantOnRespawn: TryGiveAllItemsToPlayer). Sent last, after the
    // pawn's loadout, so the device's items aren't followed by anything of Core's. Not for the returns above (a guided
    // missile and the pawn it gives back aren't a new pawn for the player).
    if (Role == ROLE_Authority && InPawn && Member_OnPlayerPawnPossessed.IsAvailable())
    {
        APawn* PossessedPawn = InPawn;
        OnPlayerPawnPossessed.ProcessMulticastDelegate(&PossessedPawn);
    }

    if (Role == ROLE_Authority && MyFortPawn)
    {
        UWorld* const World = GetWorld();
        AGameModeBase* const GameMode = World ? World->GetAuthGameMode() : nullptr;
        if (AFortGameModeZone* const ZoneGameMode = GameMode ? Cast<AFortGameModeZone>(reinterpret_cast<UObject*>(GameMode)) : nullptr)
        {
            ZoneGameMode->OnNewPlayerPawnPossessed(this);
        }
    }
#endif
}

void AFortPlayerController::SpawnQuickBars()
{
#if WITH_SERVER_CODE
    if (!HasQuickBars())
    {
        return;
    }
    FActorSpawnParameters SpawnInfo;
    SpawnInfo.Owner = this;
    QuickBars = GetWorld()->SpawnActor<AFortQuickBars>(AFortQuickBars::StaticClass(), SpawnInfo);
    SetupQuickBars();
#endif
}

void AFortPlayerController::SetupQuickBars()
{
#if WITH_SERVER_CODE
    UFortGameData* GameData = UFortAssetManager::Get().GetGameData();
    UWorld* World = GetWorld();
    AFortGameMode* GameMode = World ? Cast<AFortGameMode>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
    if (!QuickBars)
    {
        return;
    }

    if (GameMode && GameMode->OverridesQuickBars())
    {
        QuickBars->SetupQuickbar(EFortQuickBars::GetPrimary(), GameMode->GetQuickBarDefinition(EFortQuickBars::GetPrimary()));
        QuickBars->SetupQuickbar(EFortQuickBars::GetSecondary(), GameMode->GetQuickBarDefinition(EFortQuickBars::GetSecondary()));
    }
    else if (GameData)
    {
        QuickBars->SetupQuickbar(EFortQuickBars::GetPrimary(), GameData->GetQuickBarDefinition(EFortQuickBars::GetPrimary()));
        QuickBars->SetupQuickbar(EFortQuickBars::GetSecondary(), GameData->GetQuickBarDefinition(EFortQuickBars::GetSecondary()));
    }
#endif
}

void AFortPlayerController::InitializeInventory(const TStructArray<FItemDefinitionAndCount>& Items)
{
#if WITH_SERVER_CODE
    if (!WorldInventory)
    {
        return;
    }

    UWorld* World = GetWorld();
    AFortGameState* GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (AFortWorldManager* WorldManager = GameState ? static_cast<AFortWorldManager*>(GameState->WorldManager) : nullptr)
    {
        WorldManager->RestorePlayerQuickBars(this);
    }

    AFortInventory* Inventory = WorldInventory;
    FFortItemList& ItemList = Inventory->Inventory;
    TArray<UFortWorldItem*>& Instances = ItemList.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        TryAddToQuickBar(Instances[Index]);
    }

    for (int32_t Index = 0; Index < Items.Num(); ++Index)
    {
        const FItemDefinitionAndCount& Entry = Items[Index];
        const TAssetPtr<UFortItemDefinition>& EntryDefinition = Entry.ItemDefinition;
        UFortWorldItemDefinition* ItemDefinition = Cast<UFortWorldItemDefinition>(EntryDefinition.LoadSynchronous());
        if (ItemDefinition && ItemDefinition->ItemType == EFortItemType::GetWeaponHarvest())
        {
            continue;
        }
        if (ItemDefinition && GetItemQuantity(ItemDefinition) <= 0)
        {
            UFortKismetLibrary::K2_GiveItemToPlayer(this, ItemDefinition, Entry.Count, false);
        }
    }

    // 7.40 (CL-5046157): the client builds its quickbars once it has the saved layout (RestorePlayerQuickBars, above,
    // caches it and Possess hands it over) and both of these are set (AFortPlayerController's 0x1409670, which its quickbar setup 0x1431460
    // asks; they replicate with UpdateQuickBars as their RepNotify). Nothing in the exe sets them: the server's code is
    // stripped. Core's: both here, once the world inventory has its items; later items (the hero's kit) reach the client's
    // quickbars as any item it gains. During Login this doesn't last: PostLogin's player initialization clears both, and Possess
    // sets them again (#1177).
    if (!HasQuickBars() && HasInitializedInventoryFlags())
    {
        bHasInitializedWorldInventory = true;
        bHasInitializedHeroInventory = true;
        ForceNetUpdate();
        UE_LOG(LogFort, Log, TEXT("InitializeInventory: %s's world and hero inventories are ready for its quickbars (%d items)"), *GetNameSafe(this), Instances.Num());
    }
#endif
}

// Core gives the building pieces and the edit tool in InitializeInventory, inside Login. Epic's server made the inventories
// at the player's restart, once their profiles were in (CanRestartPlayer: "IsFinalizingMcpLogin() returned true and must be
// false for ConstructInventories to succeed"), so it gave only what the saved backpack lacked. A backpack that was saved with
// its own set brings it after Core's, both are saved, and every zone left five more tools in the profile. By the first
// Possess the backpack is in: one of each stays, the one on a quickbar, or the first. Only the two exact classes: this
// deletes what the player saved, so no other kind of item may be taken for one (21.40's UFortSmartBuildingItemDefinition
// derives from the first).
static void RemoveSurplusBuildingTools(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    AFortInventory* Inventory = PlayerController->WorldInventory;
    static UClass* const BuildingItemClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortBuildingItemDefinition");
    static UClass* const EditToolClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortEditToolItemDefinition");
    if (!Inventory || !AFortPlayerController::HasInventoryRemovalHook())
    {
        return;
    }

    AFortQuickBars* Bars = PlayerController->QuickBars;
    FFortItemList& ItemList = Inventory->Inventory;
    TArray<UFortWorldItem*>& Instances = ItemList.ItemInstances;
    TMap<const UFortItemDefinition*, FGuid> Kept;
    TArray<FGuid> Surplus;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        FFortItemEntry* ItemEntry = Instances[Index] ? &static_cast<FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
        const UFortItemDefinition* ItemDefinition = ItemEntry ? static_cast<UFortItemDefinition*>(ItemEntry->ItemDefinition) : nullptr;
        UClass* const ItemClass = ItemDefinition ? ItemDefinition->GetClass() : nullptr;
        if (!ItemClass || (ItemClass != BuildingItemClass && ItemClass != EditToolClass))
        {
            continue;
        }
        const FGuid ItemGuid = ItemEntry->ItemGuid;
        FGuid* const KeptItem = Kept.Find(ItemDefinition);
        if (!KeptItem)
        {
            Kept.Add(ItemDefinition, ItemGuid);
        }
        else if (Bars && !Bars->ContainsItem(*KeptItem) && Bars->ContainsItem(ItemGuid))
        {
            Surplus.Add(*KeptItem);
            *KeptItem = ItemGuid;
        }
        else
        {
            Surplus.Add(ItemGuid);
        }
    }
    if (Surplus.Num() == 0)
    {
        return;
    }

    int32_t Removed = 0;
    for (const FGuid& ItemGuid : Surplus)
    {
        Removed += UFortKismetLibrary::K2_RemoveItemFromPlayerByGuid(PlayerController, ItemGuid, -1, true);
    }
    UE_LOG(LogFort, Log, TEXT("Possess: %s's backpack had %d surplus building tools, %d removed"), *GetNameSafe(PlayerController), Surplus.Num(), Removed);
#endif
}

// A controller that leaves with a world profile keeps its inventories (1.10 0x6D23B0, from the controller's teardown
// 0x8736B0): each is marked shutting down and loses its owner instead of being destroyed, and the profile still holds
// it. On the player's return the new controller drops the empty inventory it was spawned with and takes that one back.
static AFortInventory* ReconnectInventory(AFortPlayerController* PlayerController, AFortInventory* CurrentInventory, AFortInventory* InInventory)
{
    if (!InInventory || InInventory == CurrentInventory)
    {
        return CurrentInventory;
    }
    if (CurrentInventory)
    {
        CurrentInventory->K2_DestroyActor();
    }
    InInventory->ClearShuttingDown();
    InInventory->SetOwner(PlayerController);
    InInventory->ForceNetUpdate();
    return InInventory;
}

bool AFortPlayerController::ResolveInventoryChangedEvents()
{
    static const bool bFound = []
    {
        UClass* const Class = StaticClass();
        UObject* const Default = Class && Member_WorldInventory.IsAvailable() ? Class->GetDefaultObject(false) : nullptr;
        const ptrdiff_t Offset = Default ? Finder::InventoryChangedEventsOffset(Default, Member_WorldInventory.GetOffsetChecked()) : -1;
        // The default object has it as Epic's constructor left it.
        if (Offset <= 0 || Offset >= Class->GetPropertiesSize() || !FMulticastDelegateBase::IsDefaultConstructedAt(reinterpret_cast<const uint8_t*>(Default) + Offset))
        {
            UE_LOG(LogFort, Error, TEXT("Finder: AFortPlayerController::InventoryChangedEvents not found (+0x%llX)"), static_cast<long long>(Offset));
            return false;
        }
        Natives::AFortPlayerController_InventoryChangedEvents = Offset;
        UE_LOG(LogFort, Log, TEXT("Finder: AFortPlayerController::InventoryChangedEvents +0x%llX"), static_cast<long long>(Offset));
        return true;
    }();
    return bFound;
}

AFortPlayerController::FInventoryChangedEvent* AFortPlayerController::GetWorldInventoryChangedEvent()
{
    return ResolveInventoryChangedEvents() ? reinterpret_cast<FInventoryChangedEvent*>(reinterpret_cast<uint8_t*>(this) + Natives::AFortPlayerController_InventoryChangedEvents) : nullptr;
}

void AFortPlayerController::ReconnectWorldInventory(AFortInventory* InWorldInventory)
{
#if WITH_SERVER_CODE
    AFortInventory* const PreviousInventory = WorldInventory;
    WorldInventory = ReconnectInventory(this, PreviousInventory, InWorldInventory);
    if (static_cast<AFortInventory*>(WorldInventory) != PreviousInventory)
    {
        WorldInventory->HandleInventoryLocalUpdate();
        UE_LOG(LogFort, Log, TEXT("ReconnectWorldInventory: %s gets back its world inventory %s (%d items)"), *GetNameSafe(this), *GetNameSafe(static_cast<AFortInventory*>(WorldInventory)), WorldInventory->Inventory.ItemInstances.Num());
    }
#endif
}

void AFortPlayerController::ReconnectOutpostInventory(AFortInventory* InOutpostInventory)
{
#if WITH_SERVER_CODE
    AFortInventory* const PreviousInventory = OutpostInventory;
    OutpostInventory = ReconnectInventory(this, PreviousInventory, InOutpostInventory);
    if (static_cast<AFortInventory*>(OutpostInventory) != PreviousInventory)
    {
        OutpostInventory->HandleInventoryLocalUpdate();
        UE_LOG(LogFort, Log, TEXT("ReconnectOutpostInventory: %s gets back its storm shield storage %s"), *GetNameSafe(this), *GetNameSafe(static_cast<AFortInventory*>(OutpostInventory)));
    }
#endif
}

void AFortPlayerController::ReconnectWorldInventoryHK(AFortPlayerController* This, AFortInventory* InWorldInventory)
{
    This->ReconnectWorldInventory(InWorldInventory);
}

void AFortPlayerController::ReconnectOutpostInventoryHK(AFortPlayerController* This, AFortInventory* InOutpostInventory)
{
    This->ReconnectOutpostInventory(InOutpostInventory);
}

void AFortPlayerController::HookReconnectVTables()
{
    // Both are stripped to the shared empty function (1.10 0x1729B00, 1.9.1 0x15C4C00, 3.0 0x25A4AD0 at slots 0x2CA /
    // 0x2CC), so a player who rejoined kept the empty inventory their new controller spawned with and lost everything for
    // the rest of the mission (CoreV2 #171, Core-Backend #213).
    UObject* PlayerControllerDefault = StaticClass()->GetDefaultObject(false);
    void** PlayerControllerVTable = PlayerControllerDefault ? *reinterpret_cast<void***>(PlayerControllerDefault) : nullptr;
    struct FReconnectHook
    {
        int32_t Index;
        void* Hook;
        const wchar_t* Name;
    };
    for (const auto& [Index, Hook, Name] : {
             FReconnectHook{ Natives::AFortPlayerController_ReconnectWorldInventoryIndex, reinterpret_cast<void*>(&ReconnectWorldInventoryHK), L"AFortPlayerController::ReconnectWorldInventory" },
             FReconnectHook{ Natives::AFortPlayerController_ReconnectOutpostInventoryIndex, reinterpret_cast<void*>(&ReconnectOutpostInventoryHK), L"AFortPlayerController::ReconnectOutpostInventory" } })
    {
        void* const Native = PlayerControllerVTable && Index >= 0 ? PlayerControllerVTable[Index] : nullptr;
        if (!Native)
        {
            continue;
        }
        if (!Finder::IsStubFunction(reinterpret_cast<uintptr_t>(Native)))
        {
            UE_LOG(LogFortPlayerController, Log, TEXT("Finder: %s is native in this build"), Name);
            continue;
        }
        for (TObjectIterator<UClass> It; It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && VTable[Index] == Native)
            {
                Hooks::SwapVTable(Name, VTable, Index, Hook);
            }
        }
    }
}

void AFortPlayerController::GiveStartingItems(const TStructArray<FItemAndCount>& Items)
{
#if WITH_SERVER_CODE
    for (int32_t Index = 0; WorldInventory && Index < Items.Num(); ++Index)
    {
        const FItemAndCount& Entry = Items[Index];
        UFortWorldItemDefinition* ItemDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Entry.Item));
        if (ItemDefinition && Entry.Count > 0 && GetItemQuantity(ItemDefinition) <= 0)
        {
            UFortKismetLibrary::K2_GiveItemToPlayer(this, ItemDefinition, Entry.Count, false);
        }
    }
#endif
}

void AFortPlayerController::TryAddToQuickBar(UFortWorldItem* Item)
{
#if WITH_SERVER_CODE
    // 7.40 has no server quickbars: the client slots what its replicated inventory gains (ClientQuickBars). Only
    // AFortPlayerControllerAthena's (and Spectating's) HandleInventoryLocalUpdate does that by itself (0xD959F0, 0x14072F0
    // call the client's TryAddToQuickBar 0x1438C20); Zone's, PvE's and Outpost's use AFortPlayerController's (0x1407690),
    // which adds nothing, so there a new item reaches the quickbars only as an Add the server queued
    // (ProcessDelayedQuickBarActions 0x141FF90: Max_None runs TryAddToQuickBar once the item has replicated). The
    // server code that queued it is stripped; Core's queues it here, where the server's quickbars took the item (#1182).
    if (!HasQuickBars())
    {
        if (Item && HasDelayedQuickBarActions() && !HasDelayedQuickBarActionContainer() && !Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(this)))
        {
            AddDelayedQuickBarAction(EFortDelayedQuickBarAction::GetAdd(), Item, EFortQuickBars::GetMax_None(), -1);
        }
        return;
    }
    if (!QuickBars || !Item)
    {
        UE_LOG(LogFort, Warning, TEXT("Failed TryAddToQuickBar due to invalid QuickBars '%s' or Item '%s'"), *GetNameSafe(static_cast<AFortQuickBars*>(QuickBars)), *GetNameSafe(Item));
        return;
    }

    FFortItemEntry& ItemEntry = Item->ItemEntry;
    UFortItemDefinition* ItemDefinition = ItemEntry.ItemDefinition;
    if (!ItemDefinition)
    {
        UE_LOG(LogFort, Warning, TEXT("Failed TryAddToQuickBar due to invalid ItemDefinition for Item '%s'"), *GetNameSafe(Item));
        return;
    }

    const FGuid ItemGuid = ItemEntry.ItemGuid;
    AFortQuickBars* Bars = QuickBars;
    if (Bars->ContainsItem(ItemGuid))
    {
        UE_LOG(LogFort, Log, TEXT("TryAddToQuickBar did not add item '%s' with definition '%s' because it is already on the quickbar"), *GetNameSafe(Item), *GetNameSafe(ItemDefinition));
        return;
    }

    const EFortItemType ItemType = ItemDefinition->ItemType;
    for (EFortQuickBars Bar : { EFortQuickBars::GetPrimary(), EFortQuickBars::GetSecondary() })
    {
        const int32_t NumSlots = Bars->GetQuickBar(Bar).Slots.Num();
        for (int32_t SlotIndex = 0; SlotIndex < NumSlots; ++SlotIndex)
        {
            const TArray<EFortItemType>& AcceptedItemTypes = Bars->GetSlotData(Bar, SlotIndex).AcceptedItemTypes;
            if (AcceptedItemTypes.Contains(ItemType) && Bars->GetSlot(Bar, SlotIndex).Items.Num() == 0)
            {
                Bars->ServerAddItemInternal(ItemGuid, Bar, SlotIndex);
                return;
            }
        }
    }
#endif
}

void AFortPlayerController::AddDelayedQuickBarAction(EFortDelayedQuickBarAction Action, const UFortItem* Item, EFortQuickBars QuickBar, int32_t Slot)
{
#if WITH_SERVER_CODE
    if (Role == ROLE_Authority && Item && Finder::ResolveAddDelayedQuickBarActionLive(DelayedQuickBarActionsOffset()))
    {
        Natives::AFortPlayerController_AddDelayedQuickBarAction(this, Action, Item, QuickBar, Slot);
    }
#endif
}

void AFortPlayerController::ServerUpdateQuickBarRecordsCache_Implementation(const FQuickBar& PrimaryQuickBarRecord, const FQuickBar& SecondaryQuickBarRecord)
{
#if WITH_SERVER_CODE
    // The client sends its layout whenever its quickbars change (0x14082A0, bound to its quickbars' change event once they
    // are built). Core's: kept in the controller's cache, and as the player's saved layout (their world profile's loadout,
    // which a rejoin in this mission hands back, as 7.30's server kept its own quickbars there).
    UScriptStruct* QuickBarStruct = FQuickBar::StaticStruct();
    FQuickBar* CachedPrimary = nullptr;
    FQuickBar* CachedSecondary = nullptr;
    if (!QuickBarStruct || !GetQuickBarRecordsCache(CachedPrimary, CachedSecondary))
    {
        return;
    }
    QuickBarStruct->CopyScriptStruct(CachedPrimary, &PrimaryQuickBarRecord);
    QuickBarStruct->CopyScriptStruct(CachedSecondary, &SecondaryQuickBarRecord);

    UWorld* World = GetWorld();
    AFortGameState* GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    AFortWorldManager* WorldManager = GameState ? static_cast<AFortWorldManager*>(GameState->WorldManager) : nullptr;
    const bool bSaved = WorldManager && WorldManager->UpdatePlayerQuickBarRecords(this);
    static bool bLoggedOnce = false;
    if (!bLoggedOnce)
    {
        bLoggedOnce = true;
        UE_LOG(LogFort, Log, TEXT("ServerUpdateQuickBarRecordsCache: %s's quickbar layout (%d and %d slots)%s"), *GetName(), PrimaryQuickBarRecord.Slots.Num(),
            SecondaryQuickBarRecord.Slots.Num(), bSaved ? TEXT(", saved") : TEXT(", not saved (no world profile)"));
    }
#endif
}

bool AFortPlayerController::HasQuickBarRecordsCache()
{
    return (Member_CachedPrimaryQuickBarRecord.IsAvailable() && Member_CachedSecondaryQuickBarRecord.IsAvailable()) || AFortPlayerControllerPvE::HasQuickBarRecordsCache();
}

bool AFortPlayerController::GetQuickBarRecordsCache(FQuickBar*& OutPrimary, FQuickBar*& OutSecondary)
{
    if (Member_CachedPrimaryQuickBarRecord.IsAvailable() && Member_CachedSecondaryQuickBarRecord.IsAvailable())
    {
        OutPrimary = &static_cast<FQuickBar&>(CachedPrimaryQuickBarRecord);
        OutSecondary = &static_cast<FQuickBar&>(CachedSecondaryQuickBarRecord);
        return true;
    }
    // 8.20+: only Save the World's controllers (AFortPlayerControllerPvE's subclasses) have them.
    AFortPlayerControllerPvE* PvEController = AFortPlayerControllerPvE::HasQuickBarRecordsCache() ? Cast<AFortPlayerControllerPvE>(reinterpret_cast<UObject*>(this)) : nullptr;
    if (!PvEController)
    {
        return false;
    }
    OutPrimary = &static_cast<FQuickBar&>(PvEController->CachedPrimaryQuickBarRecord);
    OutSecondary = &static_cast<FQuickBar&>(PvEController->CachedSecondaryQuickBarRecord);
    return true;
}

bool AFortPlayerController::ClientUpdateQuickBarRecordsCache(const FQuickBar& PrimaryQuickBarRecord, const FQuickBar& SecondaryQuickBarRecord)
{
    if (!FindStaticFunction_ClientUpdateQuickBarRecordsCache())
    {
        AFortPlayerControllerPvE* PvEController = Cast<AFortPlayerControllerPvE>(reinterpret_cast<UObject*>(this));
        if (!PvEController || !AFortPlayerControllerPvE::FindStaticFunction_ClientUpdateQuickBarRecordsCache())
        {
            return false;
        }
        PvEController->ClientUpdateQuickBarRecordsCache(PrimaryQuickBarRecord, SecondaryQuickBarRecord);
        return true;
    }
    Reflection::FParams Params(StaticFunction_ClientUpdateQuickBarRecordsCache(), true);
    Params.CopyStruct(L"PrimaryQuickBarRecord", &PrimaryQuickBarRecord);
    Params.CopyStruct(L"SecondaryQuickBarRecord", &SecondaryQuickBarRecord);
    Params.Call(this);
    return true;
}

ptrdiff_t AFortPlayerController::DelayedQuickBarActionsOffset()
{
    const UProperty* Property = StaticClass()->FindPropertyByName(FName(L"DelayedQuickBarActions", FNAME_Find));
    return Property ? Property->GetOffset_ForInternal() : -1;
}

uint32_t FDelayedQuickBarAction::GetActionId() const
{
    static const UProperty* Property = StaticStruct()->FindPropertyByName(FName(L"ActionId", FNAME_Find));
    if (!Property)
    {
        return 0;
    }
    const uint8_t* Value = reinterpret_cast<const uint8_t*>(this) + Property->GetOffset_ForInternal();
    return Property->ElementSize == sizeof(uint16_t) ? *reinterpret_cast<const uint16_t*>(Value) : *reinterpret_cast<const uint32_t*>(Value);
}

// DelayedQuickBarActions' offset when it is the FDelayedQuickBarActionContainer (8.00 on), else -1.
static ptrdiff_t DelayedQuickBarActionContainerOffset()
{
    static const ptrdiff_t Offset = []
    {
        const UProperty* Property = AFortPlayerController::StaticClass()->FindPropertyByName(FName(L"DelayedQuickBarActions", FNAME_Find));
        const UScriptStruct* Container = FDelayedQuickBarActionContainer::StaticStruct();
        const bool bContainer = Property && Container && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty)
            && reinterpret_cast<const UStruct*>(static_cast<const UStructProperty*>(Property)->Struct) == reinterpret_cast<const UStruct*>(Container);
        return bContainer ? static_cast<ptrdiff_t>(Property->GetOffset_ForInternal()) : static_cast<ptrdiff_t>(-1);
    }();
    return Offset;
}

bool AFortPlayerController::HasDelayedQuickBarActionContainer()
{
    return DelayedQuickBarActionContainerOffset() >= 0;
}

FDelayedQuickBarActionContainer* AFortPlayerController::GetDelayedQuickBarActionContainer() const
{
    const ptrdiff_t Offset = DelayedQuickBarActionContainerOffset();
    return Offset >= 0 ? reinterpret_cast<FDelayedQuickBarActionContainer*>(reinterpret_cast<uint8_t*>(const_cast<AFortPlayerController*>(this)) + Offset) : nullptr;
}

void AFortPlayerController::ServerAcknowledgeDelayedQuickBarAction_Implementation(const TArray<uint16_t>& ProcessedActionIds)
{
#if WITH_SERVER_CODE
    // The server queues changes for the client's quickbars in DelayedQuickBarActions (0x13EB800 and 0x13EB8B0: the next
    // ActionId, from +0x1446; AddItemToQuickBars and the weapons' own on authority call them), the client carries out each
    // new one (0x141FF90, OnRep_DelayedQuickBarActions' handler) and sends the ids it did. Core's: those are taken out of
    // the list, which replicates without them; the client forgets the ids that are no longer in it (0x1419350).
    if (!HasDelayedQuickBarActions())
    {
        return;
    }
    TStructArray<FDelayedQuickBarAction>& Actions = DelayedQuickBarActions;
    int32_t Removed = 0;
    for (int32_t Index = Actions.Num() - 1; Index >= 0; --Index)
    {
        if (ProcessedActionIds.Contains(static_cast<uint16_t>(Actions[Index].GetActionId())))
        {
            Actions.RemoveAt(Index);
            ++Removed;
        }
    }
    static bool bLoggedOnce = false;
    if (!bLoggedOnce && Removed > 0)
    {
        bLoggedOnce = true;
        UE_LOG(LogFort, Log, TEXT("ServerAcknowledgeDelayedQuickBarAction: %s's client did %d queued quickbar changes (%d left)"), *GetName(), Removed, Actions.Num());
    }
#endif
}

void AFortPlayerController::ServerAcknowledgeDelayedQuickBarAction_Implementation(const TArray<uint32_t>& ProcessedActionIds)
{
#if WITH_SERVER_CODE
    // 8.00 (CL-5203069) on, the queue is a fast array and every controller class's _Implementation slot is the shared
    // empty function (9.20, 9.30), so acknowledged actions stayed in it: since 3b7f248e restored Athena's
    // AddDelayedQuickBarAction, the queue only grew through a match. As on 7.40, the done ones are taken out; the
    // container is marked dirty so the removal replicates.
    FDelayedQuickBarActionContainer* Container = GetDelayedQuickBarActionContainer();
    if (!Container)
    {
        return;
    }
    TStructArray<FDelayedQuickBarAction>& Actions = Container->Items;
    int32_t Removed = 0;
    for (int32_t Index = Actions.Num() - 1; Index >= 0; --Index)
    {
        if (ProcessedActionIds.Contains(Actions[Index].GetActionId()))
        {
            Actions.RemoveAt(Index);
            ++Removed;
        }
    }
    if (Removed > 0)
    {
        Container->MarkArrayDirty();
    }
    static bool bLoggedOnce = false;
    if (!bLoggedOnce && Removed > 0)
    {
        bLoggedOnce = true;
        UE_LOG(LogFort, Log, TEXT("ServerAcknowledgeDelayedQuickBarAction: %s's client did %d queued quickbar changes (%d left)"), *GetName(), Removed, Actions.Num());
    }
#endif
}

void AFortPlayerController::ServerAcknowledgeDelayedQuickBarActionContainer_ImplementationHK(AFortPlayerController* This, const TArray<uint32_t>& ProcessedActionIds)
{
    This->ServerAcknowledgeDelayedQuickBarAction_Implementation(ProcessedActionIds);
}

void AFortPlayerController::ServerUpdateQuickBarRecordsCache_ImplementationHK(AFortPlayerController* This, const FQuickBar& PrimaryQuickBarRecord, const FQuickBar& SecondaryQuickBarRecord)
{
    This->ServerUpdateQuickBarRecordsCache_Implementation(PrimaryQuickBarRecord, SecondaryQuickBarRecord);
}

void AFortPlayerController::ServerAcknowledgeDelayedQuickBarAction_ImplementationHK(AFortPlayerController* This, const TArray<uint16_t>& ProcessedActionIds)
{
    This->ServerAcknowledgeDelayedQuickBarAction_Implementation(ProcessedActionIds);
}

void AFortPlayerController::HookQuickBarRecordVTables()
{
    // 7.40 (CL-5046157) declares both on this class, and every controller class's slot is the shared empty function
    // (ServerUpdateQuickBarRecordsCache 0x20F, ServerAcknowledgeDelayedQuickBarAction 0x212; the _Validates before them
    // return true). Builds before 7.40 have neither RPC. From 8.00 (CL-5203069) the acknowledgement takes uint32 ids and
    // the queue is FDelayedQuickBarActionContainer, so its replacement is the container form.
    void* const AcknowledgeImplementation = HasDelayedQuickBarActions() ? reinterpret_cast<void*>(&ServerAcknowledgeDelayedQuickBarAction_ImplementationHK)
                                                                        : reinterpret_cast<void*>(&ServerAcknowledgeDelayedQuickBarActionContainer_ImplementationHK);
    struct FQuickBarImplementation
    {
        UFunction* Function;
        void* Implementation;
        const wchar_t* Name;
        bool bMembers;
    };
    for (const auto& [Function, Implementation, Name, bMembers] : {
             FQuickBarImplementation{ FindStaticFunction_ServerUpdateQuickBarRecordsCache(), reinterpret_cast<void*>(&ServerUpdateQuickBarRecordsCache_ImplementationHK), L"AFortPlayerController::ServerUpdateQuickBarRecordsCache_Implementation", HasQuickBarRecordsCache() },
             FQuickBarImplementation{ FindStaticFunction_ServerAcknowledgeDelayedQuickBarAction(), AcknowledgeImplementation, L"AFortPlayerController::ServerAcknowledgeDelayedQuickBarAction_Implementation", HasDelayedQuickBarActions() || HasDelayedQuickBarActionContainer() } })
    {
        const int32_t Index = Function && bMembers ? Finder::ImplementationIndex(Function) : -1;
        if (!Function || !bMembers)
        {
            continue;
        }
        int32_t Restored = 0;
        for (TObjectIterator<UClass> It; Index >= 0 && It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])))
            {
                Hooks::SwapVTable(Name, VTable, Index, Implementation);
                ++Restored;
            }
        }
        if (Index < 0)
        {
            UE_LOG(LogFortPlayerController, Error, TEXT("Finder: %s slot not found"), Name);
        }
        else
        {
            UE_LOG(LogFortPlayerController, Log, TEXT("Finder: %s (slot 0x%X) %s"), Name, Index, Restored > 0 ? *FString::Printf(L"is stripped, restored in %d vtables", Restored) : L"is native in this build");
        }
    }
}

bool AFortPlayerController::TrySetHeroImplementation(const UFortHero* NewHero, bool bUserRequested, bool bForceRespawn)
{
#if WITH_SERVER_CODE
    // Battle Royale plays one of the controller's DefaultHeroes (HID_Commando_Athena_*), which its GetOrInitializeHero
    // (1.7.2 0x42E5E0, called by the game mode when the player joins, 0x587C70) makes: their GE_Map_Athena_Vitality_Health
    // overrides MaxHealth and the shield cap to 100 and GE_Map_Athena_StartingShields the shield to 0. The account's Save
    // the World hero, which the MCP profile (0x5CAB40) and ServerSetHero (0x827E30) also set here, would bring its own
    // stats into the match instead. Possess sets the hero again (AFortPlayerControllerAthena::SetupHero).
    // 1.8 plays the hero of the loadout's character (#106), which its GetOrInitializeHero (0x4347F0) makes only while
    // the controller has no hero (0x2144), so a Save the World hero set first would also keep the loadout from being
    // made. The loadout is made when the pawn first spawns (AFortGameMode::RestartPlayer, 0x5965F0, under Athena's
    // 0x4044C0, before the pawn is spawned and possessed), once the athena profile the player's join requested has
    // loaded: made now, without it, the player would wear a random character for the whole match.
    AFortGameModeAthena* AthenaGameMode = Role == ROLE_Authority ? AFortGameModeAthena::GetCurrent(this) : nullptr;
    AFortPlayerControllerAthena* AthenaController = AthenaGameMode && NewHero ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(this)) : nullptr;
    if (AthenaController && AthenaController->PlaysBattleRoyaleHeroes() && !AthenaController->IsDefaultHero(NewHero))
    {
        UE_LOG(LogFort, Log, TEXT("TrySetHeroImplementation: %s plays a Battle Royale hero, not %s"), *GetName(), *NewHero->GetName());
        // Whether the controller now has a hero, as the original answers whether it set one.
        return AthenaController->HasDefaultHeroes() && AthenaController->GetOrInitializeHero() != nullptr;
    }
#endif

    // From 8.00 (CL-5203069) Resolve.cpp leaves the native null and Core's hero hook off, because the game's hero
    // loadout system sets the hero (the function itself is still there, 12.61 +0x23ACE00). SetupHero still reaches this when a player
    // possesses, so without this guard the call ran a null pointer (0xC0000005 at 0x0, Core.dll+0x329343, from
    // AFortPlayerControllerAthena::SetupHero). Leave the hero to 8.00's loadout system there.
    bool bHeroSet = false;
    if (CanTrySetHero())
    {
        bHeroSet = TrySetHeroImplementationOG(this, NewHero, bUserRequested, bForceRespawn);
    }

#if WITH_SERVER_CODE
    // The locker's back bling didn't show in a match (#226). The player state's hero setter (3.0 0xE9AED0, which
    // TrySetHeroImplementation calls) sets the hero type, gender and the hero's id; its parts come from
    // AFortPlayerState::ApplyCharacterCustomization (3.0 0xE75BB0), which the player state's virtual at +0x6E0
    // (0xE764F0: its owner's pawn, then ApplyCustomizationToCharacter 0xE76200, which calls it on authority) reaches.
    // AFortPlayerStateAthena overrides that virtual with an empty function (3.0 and 2.5) and nothing in the client exe
    // calls it: stripped server code. The override runs here, once the hero's id is the player state's, with the
    // controller's pawn when it has one; SetHeroType's own fill (the hook) has run inside the setter by then.
    // 8.00 still strips it (AFortPlayerStateAthena's slot 0x6F0 is an empty function, 0x3E25CA0) and Core has no hook
    // there, so SetupHero's call is the only one that reaches this: the game set the hero before Possess (#539: no
    // back bling in 8.00 matches).
    AFortPlayerStateAthena* AthenaPlayerState = AthenaGameMode && NewHero && AFortPlayerState::CanApplyCharacterCustomization()
        ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState))) : nullptr;
    if (AthenaPlayerState)
    {
        AthenaPlayerState->ApplyCharacterCustomization(Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(static_cast<AFortPawn*>(MyFortPawn))));
    }

    // Hero ability kit items are Save the World gadgets and kit items.
    if (!AthenaGameMode && CanTrySetHero())
    {
        ApplyHeroAbilityKitItems(NewHero);
    }
#endif
    return bHeroSet;
}

void AFortPlayerController::ApplyHeroAbilityKitItems(const UFortHero* Hero)
{
#if WITH_SERVER_CODE
    AFortInventory* Inventory = WorldInventory;
    AFortPlayerState* FortPlayerState = Cast<AFortPlayerState>(static_cast<APlayerState*>(PlayerState));
    if (Role != ROLE_Authority || !Inventory || !Hero || !FortPlayerState)
    {
        return;
    }

    TArray<UFortAbilityKit*> Kits;
    const auto AddKit = [&Kits](UFortAbilityKit* Kit)
    {
        if (Kit)
        {
            Kits.AddUnique(Kit);
        }
    };

    UAbilitySystemComponent* AbilitySystemComponent = FortPlayerState->AbilitySystemComponent;
    // 8.00 dropped UFortHeroType::AbilityKits: the hero loadout system grants the hero's kits itself there.
    if (UFortHeroType* HeroType = Hero->GetHeroTypeBP(); HeroType && AbilitySystemComponent && UFortHeroType::HasAbilityKits())
    {
        TStructArray<FHeroAbilityKit>& HeroTypeKits = HeroType->AbilityKits;
        for (int32_t Index = 0; Index < HeroTypeKits.Num(); ++Index)
        {
            FHeroAbilityKit& HeroTypeKit = HeroTypeKits[Index];
            if (AbilitySystemComponent->HasAllMatchingGameplayTags(HeroTypeKit.RequiredGPTags))
            {
                const TAssetPtr<UFortAbilityKit>& InherentAbilityKit = HeroTypeKit.InherentAbilityKit;
                AddKit(InherentAbilityKit.LoadSynchronous());
            }
        }
    }
    for (UFortAbilityKit* Kit : Hero->SpecializationAbilityKits)
    {
        AddKit(Kit);
    }

    TArray<UFortItemDefinition*> Definitions;
    TArray<UFortWorldItemDefinition*> Gadgets;
    TArray<const FAbilityKitItem*> KitItems;
    const auto AddDefinition = [&Definitions](UFortItemDefinition* Definition)
    {
        if (!Definition || Definitions.Contains(Definition))
        {
            return false;
        }
        Definitions.Add(Definition);
        return true;
    };
    for (UFortAbilityKit* Kit : Kits)
    {
        for (UFortGadgetItemDefinition* Gadget : KitGadgets(Kit))
        {
            if (AddDefinition(Gadget))
            {
                Gadgets.Add(Gadget);
            }
        }

        TStructArray<FAbilityKitItem>& Items = Kit->Items;
        for (int32_t Index = 0; Index < Items.Num(); ++Index)
        {
            const FAbilityKitItem& KitItem = Items[Index];
            UFortWorldItemDefinition* ItemDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(KitItem.Item));
            if (ItemDefinition && ItemDefinition->ItemType != EFortItemType::GetWeaponHarvest() && AddDefinition(ItemDefinition))
            {
                KitItems.Add(&KitItem);
            }
        }
    }

    FHeroAbilityKitItems& Granted = GetHeroAbilityKitItems(this);
    TArray<UFortItemDefinition*> PreviousDefinitions;
    for (const TWeakObjectPtr<UFortItemDefinition>& GrantedDefinition : Granted.GrantedDefinitions)
    {
        if (UFortItemDefinition* Definition = GrantedDefinition.Get())
        {
            PreviousDefinitions.Add(Definition);
        }
    }

    TArray<FGuid> StaleItems;
    FFortItemList& ItemList = Inventory->Inventory;
    TArray<UFortWorldItem*>& Instances = ItemList.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        FFortItemEntry* Entry = Instances[Index] ? &static_cast<FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
        UFortItemDefinition* Definition = Entry ? static_cast<UFortItemDefinition*>(Entry->ItemDefinition) : nullptr;
        if (Definition && PreviousDefinitions.Contains(Definition) && !Definitions.Contains(Definition))
        {
            StaleItems.Add(Entry->ItemGuid);
        }
    }
    for (const FGuid& ItemGuid : StaleItems)
    {
        RemoveInventoryItem(ItemGuid, -1, true);
    }

    const auto WasGranted = [&PreviousDefinitions](UFortItemDefinition* Definition)
    {
        return PreviousDefinitions.Contains(Definition);
    };

    const int32_t Level = FMath::Max(Hero->GetLevel(), 1);
    for (UFortWorldItemDefinition* Gadget : Gadgets)
    {
        if (WasGranted(Gadget) || GetItemQuantity(Gadget) > 0)
        {
            continue;
        }
        for (UFortWorldItem* GadgetItem : AddHeroAbilityKitItem(this, Inventory, Gadget, 1, Level))
        {
            FFortItemEntry& GadgetEntry = GadgetItem->ItemEntry;
            Granted.PendingQuickBarItems.Add(GadgetEntry.ItemGuid);
        }
    }

    for (const FAbilityKitItem* KitItem : KitItems)
    {
        UFortWorldItemDefinition* ItemDefinition = static_cast<UFortWorldItemDefinition*>(static_cast<UFortItemDefinition*>(KitItem->Item));
        if (WasGranted(ItemDefinition))
        {
            continue;
        }

        const int32_t Count = AbilityKitItemCount(*KitItem, GetItemQuantity(ItemDefinition));
        if (Count > 0)
        {
            AddHeroAbilityKitItem(this, Inventory, ItemDefinition, Count, Level);
        }
    }

    Granted.GrantedDefinitions.Reset();
    for (UFortItemDefinition* Definition : Definitions)
    {
        Granted.GrantedDefinitions.Emplace(Definition);
    }

    if (QuickBars && GetPawn())
    {
        AddHeroAbilityKitGadgetsToQuickBars(this);
    }
#endif
}

void AFortPlayerController::ApplyHarvestingTool(bool bReplace)
{
#if WITH_SERVER_CODE
    AFortInventory* Inventory = WorldInventory;
    AFortQuickBars* Bars = QuickBars;
    AFortPlayerState* FortPlayerState = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    UAbilitySystemComponent* AbilitySystemComponent = FortPlayerState ? static_cast<UAbilitySystemComponent*>(FortPlayerState->AbilitySystemComponent) : nullptr;
    // 10.10 (CL-7955722) keeps the tools in UGameDataSTW.
    UFortAssetManager& AssetManager = UFortAssetManager::Get();
    UGameDataSTW* GameDataSTW = AssetManager.GetGameDataSTW();
    UFortGameData* GameData = GameDataSTW ? nullptr : AssetManager.GetGameData();
    // 7.40 (CL-5046157) has no server quickbars: the item only goes into the world inventory, and the client slots it.
    if (Role != ROLE_Authority || !Inventory || (!Bars && HasQuickBars()) || (!GameDataSTW && !GameData))
    {
        return;
    }

    TArray<TAssetPtr<UFortWorldItemDefinition>>& HarvestingTools = GameDataSTW ? GameDataSTW->GetMember_HarvestingTools() : GameData->GetMember_HarvestingTools();
    if (HarvestingTools.Num() == 0)
    {
        return;
    }

    int32_t Level = 0;
    if (const UFortPlayerAttrSet* PlayerAttrSet = AbilitySystemComponent ? AbilitySystemComponent->GetSet<UFortPlayerAttrSet>() : nullptr)
    {
        const FFortGameplayAttributeData& HarvestingToolAttribute = PlayerAttrSet->HarvestingTool;
        Level = FMath::Clamp(static_cast<int32_t>(HarvestingToolAttribute.GetCurrentValue()), 0, HarvestingTools.Num() - 1);
    }
    UFortWorldItemDefinition* HarvestingTool = SoftElementAt(HarvestingTools, Level).LoadSynchronous();
    if (!HarvestingTool)
    {
        UE_LOG(LogFort, Warning, TEXT("ApplyHarvestingTool: no harvesting tool for level %d"), Level);
        return;
    }
    // The item is the loadout's pickaxe, whose icon and rarity the quickbar shows (#1300). The equip still gives the weapon the
    // stats of the attribute's tool (GetGameplayHarvestingToolDefinitionForCampaign, 14.60 0x2B653C0), and the client slots any
    // harvesting item (UpdateQuickBarPickaxe, 0x2D55A60). Best guess: Epic's grant is stripped.
    if (Finder::IsCampaignPickaxeFromLoadout() && AFortPlayerControllerAthena::HasCosmeticLoadout())
    {
        // Declared on the Battle Royale controller, a member of AFortPlayerController (14.60 +0x1948).
        UAthenaPickaxeItemDefinition* const Pickaxe = reinterpret_cast<AFortPlayerControllerAthena*>(this)->GetCosmeticLoadout()->Pickaxe;
        UFortWeaponItemDefinition* const PickaxeWeapon = Pickaxe ? static_cast<UFortWeaponItemDefinition*>(Pickaxe->WeaponDefinition) : nullptr;
        if (PickaxeWeapon && PickaxeWeapon->ItemType == EFortItemType::GetWeaponHarvest())
        {
            HarvestingTool = PickaxeWeapon;
        }
    }

    bool bHasHarvestingTool = false;
    TArray<FGuid> ReplacedItems;
    FFortItemList& ItemList = Inventory->Inventory;
    TArray<UFortWorldItem*>& Instances = ItemList.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        FFortItemEntry* Entry = Instances[Index] ? &static_cast<FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
        UFortItemDefinition* Definition = Entry ? static_cast<UFortItemDefinition*>(Entry->ItemDefinition) : nullptr;
        if (!Definition || Definition->ItemType != EFortItemType::GetWeaponHarvest())
        {
            continue;
        }

        if (Definition == HarvestingTool && !bReplace)
        {
            bHasHarvestingTool = true;
        }
        else
        {
            ReplacedItems.Add(Entry->ItemGuid);
        }
    }
    if (ReplacedItems.Num() == 0 && bHasHarvestingTool)
    {
        return;
    }

    int32_t QuickBarSlot = -1;
    FQuickBar* PrimaryQuickBar = Bars ? &static_cast<FQuickBar&>(Bars->PrimaryQuickBar) : nullptr;
    const int32_t NumSlots = PrimaryQuickBar ? static_cast<TStructArray<FQuickBarSlot>&>(PrimaryQuickBar->Slots).Num() : 0;
    for (int32_t SlotIndex = 0; SlotIndex < NumSlots && QuickBarSlot < 0 && ReplacedItems.Num() > 0; ++SlotIndex)
    {
        TStructArray<FQuickBarSlot>& Slots = PrimaryQuickBar->Slots;
        TArray<FGuid>& SlotItems = Slots[SlotIndex].Items;
        for (const FGuid& SlotItem : SlotItems)
        {
            if (SlotItem == ReplacedItems[0])
            {
                QuickBarSlot = SlotIndex;
                break;
            }
        }
    }

    for (const FGuid& ItemGuid : ReplacedItems)
    {
        RemoveInventoryItem(ItemGuid, -1, true);
    }

    if (bHasHarvestingTool)
    {
        return;
    }

    UFortWorldItem* WorldItem = Cast<UFortWorldItem>(HarvestingTool->CreateTemporaryItemInstanceBP(1, 1));
    if (!WorldItem)
    {
        return;
    }

    WorldItem->SetOwningControllerForTemporaryItem(this);
    Inventory->AddWorldItem(WorldItem);
    FFortItemEntry& WorldItemEntry = WorldItem->ItemEntry;
    if (Bars && QuickBarSlot >= 0)
    {
        Bars->ServerAddItemInternal(WorldItemEntry.ItemGuid, EFortQuickBars::GetPrimary(), QuickBarSlot);
    }
    else
    {
        TryAddToQuickBar(WorldItem);
    }
    UE_LOG(LogFort, Log, TEXT("ApplyHarvestingTool: %s gets %s (level %d)"), *GetName(), *HarvestingTool->GetName(), Level);
#endif
}

static void ApplyHomebaseGadgets(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    if (ApplyHeroLoadoutGadgetsAndItems(PlayerController))
    {
        return;
    }

    AFortInventory* Inventory = PlayerController->WorldInventory;
    AFortQuickBars* Bars = PlayerController->QuickBars;
    UFortRegisteredPlayerInfo* PlayerInfo = PlayerController->MyPlayerInfo;
    UFortMcpProfileCampaign* AccountProfile = PlayerInfo ? static_cast<UFortMcpProfileCampaign*>(PlayerInfo->AccountProfile) : nullptr;
    // 10.10 (CL-7955722) keeps the homebase manager in UGameDataSTW.
    UFortAssetManager& AssetManager = UFortAssetManager::Get();
    UGameDataSTW* GameDataSTW = AssetManager.GetGameDataSTW();
    UFortGameData* GameData = GameDataSTW ? nullptr : AssetManager.GetGameData();
    // 7.40 (CL-5046157) has no server quickbars: the gadgets only go into the world inventory, and the client slots them.
    if (PlayerController->Role != ROLE_Authority || !Inventory || (!Bars && AFortPlayerController::HasQuickBars()) || !AccountProfile || (!GameDataSTW && !GameData) || !Finder::ResolveHomebaseGadgetsLive())
    {
        return;
    }

    const FFortSavedModeLoadout ModeLoadout = AccountProfile->GetModeLoadout(FString(L"Default"));
    const TArray<FString>& SelectedGadgets = ModeLoadout.SelectedGadgets;
    const TAssetPtr<UFortHomebaseManager>& HomebaseManagerPtr = GameDataSTW ? GameDataSTW->GetMember_HomebaseManager() : GameData->GetMember_HomebaseManager();
    UFortHomebaseManager* HomebaseManager = SelectedGadgets.Num() > 0 ? HomebaseManagerPtr.LoadSynchronous() : nullptr;
    if (!HomebaseManager)
    {
        return;
    }

    TStructArray<FFortItemEntry> SelectableGadgets;
    HomebaseManager->GetSelectableGadgetItems(AccountProfile, Natives::UFortRegisteredPlayerInfo_GetAbilitySystemInterface ? Natives::UFortRegisteredPlayerInfo_GetAbilitySystemInterface(PlayerInfo) : nullptr, SelectableGadgets);
    TArray<UFortAbilityKit*> Kits;
    HomebaseManager->GetOwnedNodeAbilityKits(AccountProfile, Kits);

    TArray<int32_t> GadgetSlots;
    const int32_t NumSlots = Bars ? Bars->GetQuickBar(EFortQuickBars::GetPrimary()).Slots.Num() : 0;
    for (int32_t SlotIndex = 0; SlotIndex < NumSlots; ++SlotIndex)
    {
        const TArray<EFortItemType>& AcceptedItemTypes = Bars->GetSlotData(EFortQuickBars::GetPrimary(), SlotIndex).AcceptedItemTypes;
        if (AcceptedItemTypes.Contains(EFortItemType::GetHomebaseGadget()))
        {
            GadgetSlots.Add(SlotIndex);
        }
    }

    FHeroAbilityKitItems& Granted = GetHeroAbilityKitItems(PlayerController);
    for (int32_t Index = 0; Index < SelectedGadgets.Num(); ++Index)
    {
        const FString& Selected = SelectedGadgets[Index];
        if (Selected.IsEmpty())
        {
            continue;
        }

        const FFortItemEntry* GadgetEntry = nullptr;
        for (int32_t EntryIndex = 0; EntryIndex < SelectableGadgets.Num() && !GadgetEntry; ++EntryIndex)
        {
            const UFortItemDefinition* Definition = SelectableGadgets[EntryIndex].ItemDefinition;
            if (Definition && _wcsicmp(*Definition->GetPersistentName(), *Selected) == 0)
            {
                GadgetEntry = &SelectableGadgets[EntryIndex];
            }
        }
        UFortWorldItemDefinition* Gadget = GadgetEntry ? Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(GadgetEntry->ItemDefinition)) : nullptr;
        if (!Gadget)
        {
            UE_LOG(LogFort, Warning, TEXT("ApplyHomebaseGadgets: %s selected gadget '%s' is not unlocked"), *PlayerController->GetName(), *Selected);
            continue;
        }

        const bool bWasGranted = Granted.GrantedHomebaseGadgets.ContainsByPredicate([Gadget](const TWeakObjectPtr<UFortItemDefinition>& Definition) { return Definition.Get() == Gadget; });
        if (bWasGranted || PlayerController->GetItemQuantity(Gadget) > 0)
        {
            continue;
        }
        Granted.GrantedHomebaseGadgets.Emplace(Gadget);

        const int32_t Level = GadgetEntry->Level;
        const int32_t Slot = Bars && Index < GadgetSlots.Num() && Bars->GetSlot(EFortQuickBars::GetPrimary(), GadgetSlots[Index]).Items.Num() == 0 ? GadgetSlots[Index] : -1;
        for (UFortWorldItem* GadgetItem : AddHeroAbilityKitItem(PlayerController, Inventory, Gadget, 1, Level))
        {
            FFortItemEntry& ItemEntry = GadgetItem->ItemEntry;
            if (Bars)
            {
                Bars->ServerAddItemInternal(ItemEntry.ItemGuid, EFortQuickBars::GetPrimary(), Slot);
            }
        }

        for (UFortAbilityKit* Kit : Kits)
        {
            const TArray<UFortGadgetItemDefinition*> KitGadgetDefinitions = Kit ? KitGadgets(Kit) : TArray<UFortGadgetItemDefinition*>();
            if (!KitGadgetDefinitions.ContainsByPredicate([Gadget](UFortGadgetItemDefinition* KitGadget) { return static_cast<UFortItemDefinition*>(KitGadget) == Gadget; }))
            {
                continue;
            }

            TStructArray<FAbilityKitItem>& Items = Kit->Items;
            for (int32_t ItemIndex = 0; ItemIndex < Items.Num(); ++ItemIndex)
            {
                const FAbilityKitItem& KitItem = Items[ItemIndex];
                UFortWorldItemDefinition* ItemDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(KitItem.Item));
                const int32_t Count = ItemDefinition && ItemDefinition->ItemType != EFortItemType::GetWeaponHarvest() ? AbilityKitItemCount(KitItem, PlayerController->GetItemQuantity(ItemDefinition)) : 0;
                if (Count > 0)
                {
                    AddHeroAbilityKitItem(PlayerController, Inventory, ItemDefinition, Count, Level);
                }
            }
        }
        UE_LOG(LogFort, Log, TEXT("ApplyHomebaseGadgets: %s gets '%s' at level %d, quickbar slot %d"), *PlayerController->GetName(), *Selected, Level, Slot);
    }

    for (int32_t Index = 0; Index < SelectableGadgets.Num(); ++Index)
    {
        FFortItemEntry::StaticStruct()->DestroyStruct(&SelectableGadgets[Index]);
    }
    FMemory::Free(SelectableGadgets.GetData());
#endif
}

// 8.00+ (CL-5203069), the hero loadout system: the active hero loadout's gadgets and its commander's ability kit
// gadgets and items go into the world inventory, where the client's quickbars find them. False where the build or
// the account has no hero loadout, so the homebase gadgets apply instead.
static bool ApplyHeroLoadoutGadgetsAndItems(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    // 8.00 (CL-5203069) replaced the homebase's gadgets with the hero loadout's: two slotted gadgets, and the commander's
    // ability kits (its hero class abilities, which are gadgets, and their items). Only the client determines them
    // (8.40 CL-6005771: AFortPlayerControllerPvE 0x16A3BF0 calls UFortHero::DetermineCommanderGadgetsAndItems 0x1351470,
    // 0x1697AD0 walks GetGadgetDefinitionBySlotIndex; both return on a dedicated server) and slots the world item it finds
    // for each (0x16A4FE0, 0x16A5180; again on each world inventory update). Nothing on the server puts those items in
    // the world inventory, so the hotbar's gadget and ability slots stayed empty (#624). Core's: the same items, given
    // once at possession, at the commander's level; ones from a previous loadout go.
    // 7.x has hero loadouts too, but there Core's TrySetHeroImplementation hook gives the hero's kits
    // (ApplyHeroAbilityKitItems) and the homebase gives the gadgets: only builds without that hook (8.00+) come here.
    if (AFortPlayerController::CanTrySetHero())
    {
        return false;
    }
    AFortInventory* Inventory = PlayerController->WorldInventory;
    UFortRegisteredPlayerInfo* PlayerInfo = PlayerController->MyPlayerInfo;
    UFortMcpProfileCampaign* AccountProfile = PlayerInfo ? static_cast<UFortMcpProfileCampaign*>(PlayerInfo->AccountProfile) : nullptr;
    if (PlayerController->Role != ROLE_Authority || !Inventory || !AccountProfile || !UFortCampaignHeroLoadoutItem::IsAvailable() || !UFortHero::CanDetermineCommanderGadgetsAndItems())
    {
        return false;
    }
    UFortCampaignHeroLoadoutItem* HeroLoadout = nullptr;
    AccountProfile->GetCurrentHeroLoadoutItem(HeroLoadout);
    if (!HeroLoadout)
    {
        UE_LOG(LogFort, Warning, TEXT("ApplyHeroLoadoutGadgetsAndItems: %s's account has no active hero loadout"), *PlayerController->GetName());
        return true;
    }

    TArray<UFortGadgetItemDefinition*> Gadgets;
    TStructArray<FAbilityKitItem> KitItems;
    HeroLoadout->DetermineHeroLoadoutGadgetsAndItems(Gadgets, KitItems);

    TArray<UFortItemDefinition*> Definitions;
    for (UFortGadgetItemDefinition* Gadget : Gadgets)
    {
        Definitions.Add(static_cast<UFortItemDefinition*>(Gadget));
    }
    for (int32_t Index = 0; Index < KitItems.Num(); ++Index)
    {
        UFortItemDefinition* Definition = KitItems[Index].Item;
        if (Definition && !Definitions.Contains(Definition))
        {
            Definitions.Add(Definition);
        }
    }

    FHeroAbilityKitItems& Granted = GetHeroAbilityKitItems(PlayerController);
    TArray<UFortItemDefinition*> PreviousDefinitions;
    for (const TWeakObjectPtr<UFortItemDefinition>& GrantedDefinition : Granted.GrantedDefinitions)
    {
        if (UFortItemDefinition* Definition = GrantedDefinition.Get())
        {
            PreviousDefinitions.Add(Definition);
        }
    }
    TArray<FGuid> StaleItems;
    TArray<UFortWorldItem*>& Instances = static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        FFortItemEntry* Entry = Instances[Index] ? &static_cast<FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
        UFortItemDefinition* Definition = Entry ? static_cast<UFortItemDefinition*>(Entry->ItemDefinition) : nullptr;
        if (Definition && PreviousDefinitions.Contains(Definition) && !Definitions.Contains(Definition))
        {
            StaleItems.Add(Entry->ItemGuid);
        }
    }
    for (const FGuid& ItemGuid : StaleItems)
    {
        PlayerController->RemoveInventoryItem(ItemGuid, -1, true);
    }

    const UFortHero* Commander = HeroLoadout->GetCommanderHero();
    const int32_t Level = Commander ? FMath::Max(Commander->GetLevel(), 1) : 1;
    int32_t GadgetsGiven = 0;
    for (UFortGadgetItemDefinition* Gadget : Gadgets)
    {
        UFortWorldItemDefinition* GadgetDefinition = static_cast<UFortWorldItemDefinition*>(Gadget);
        if (GadgetDefinition && !PreviousDefinitions.Contains(static_cast<UFortItemDefinition*>(Gadget)) && PlayerController->GetItemQuantity(GadgetDefinition) <= 0)
        {
            GadgetsGiven += AddHeroAbilityKitItem(PlayerController, Inventory, GadgetDefinition, 1, Level).Num() == 0 ? 0 : 1;
        }
    }
    int32_t ItemsGiven = 0;
    for (int32_t Index = 0; Index < KitItems.Num(); ++Index)
    {
        const FAbilityKitItem& KitItem = KitItems[Index];
        UFortWorldItemDefinition* ItemDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(KitItem.Item));
        if (!ItemDefinition || ItemDefinition->ItemType == EFortItemType::GetWeaponHarvest() || PreviousDefinitions.Contains(static_cast<UFortItemDefinition*>(KitItem.Item)))
        {
            continue;
        }
        const int32_t Count = AbilityKitItemCount(KitItem, PlayerController->GetItemQuantity(ItemDefinition));
        if (Count > 0)
        {
            AddHeroAbilityKitItem(PlayerController, Inventory, ItemDefinition, Count, Level);
            ++ItemsGiven;
        }
    }

    Granted.GrantedDefinitions.Reset();
    for (UFortItemDefinition* Definition : Definitions)
    {
        Granted.GrantedDefinitions.Emplace(Definition);
    }
    UE_LOG(LogFort, Log, TEXT("ApplyHeroLoadoutGadgetsAndItems: %s's hero loadout %s (commander %s, level %d): %d gadgets and %d kit items determined, %d and %d given"),
        *PlayerController->GetName(), *HeroLoadout->GetName(), *GetNameSafe(Commander), Level, Gadgets.Num(), KitItems.Num(), GadgetsGiven, ItemsGiven);
    KitItems.Empty();
    return true;
#else
    return false;
#endif
}

static void AddHeroAbilityKitGadgetsToQuickBars(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    AFortQuickBars* Bars = PlayerController->QuickBars;
    AFortInventory* Inventory = PlayerController->WorldInventory;
    FHeroAbilityKitItems& Granted = GetHeroAbilityKitItems(PlayerController);
    const TArray<FGuid> Pending = MoveTemp(Granted.PendingQuickBarItems);
    Granted.PendingQuickBarItems.Reset();
    for (const FGuid& ItemGuid : Pending)
    {
        UFortWorldItem* GadgetItem = Bars && Inventory ? Inventory->FindWorldItem(ItemGuid) : nullptr;
        if (!GadgetItem || Bars->ContainsItem(ItemGuid))
        {
            continue;
        }

        FFortItemEntry& GadgetEntry = GadgetItem->ItemEntry;
        UFortWorldItemDefinition* Gadget = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(GadgetEntry.ItemDefinition));
        FQuickBar& PrimaryQuickBar = Bars->PrimaryQuickBar;
        const int32_t PreferredSlot = Gadget ? static_cast<int32_t>(Gadget->PreferredQuickbarSlot) : -1;
        const TStructArray<FQuickBarSlot>& Slots = PrimaryQuickBar.Slots;
        Bars->ServerAddItemInternal(ItemGuid, EFortQuickBars::GetPrimary(), PreferredSlot >= 0 && PreferredSlot < Slots.Num() ? PreferredSlot : -1);
    }
#endif
}

#if WITH_SERVER_CODE
namespace
{
    // A prefab's item a player has taken in hand and whose record is still being made.
    struct FPrefabToEquip
    {
        FWeakObjectPtr Player;
        FGuid ItemGuid;
    };
}

static TArray<FPrefabToEquip> PrefabsToEquip;
#endif

void AFortPlayerController::ServerExecuteInventoryItem_Implementation(FGuid ItemGuid)
{
#if WITH_SERVER_CODE
    // Whatever the player takes in hand now, a prefab still waiting isn't it any more.
    PrefabsToEquip.RemoveAll([this](const FPrefabToEquip& Prefab) { return !Prefab.Player.Get() || Prefab.Player.Get() == reinterpret_cast<UObject*>(this); });
    AFortInventory* Inventory = WorldInventory;
    UFortWorldItem* WorldItem = Inventory ? Inventory->FindWorldItem(ItemGuid) : nullptr;
    if (!WorldItem)
    {
        return;
    }

    // Where the client has its own quickbar (3.5's Battle Royale), this is the only thing it tells the server about its
    // slots: it focused the item's slot before sending it (ClientExecuteInventoryItem_Implementation, 3.5.2 0xEB8F50, through
    // 0xD0D890). The server's quickbar focuses the same item, so its CurrentFocusedSlot is the client's.
    AFortQuickBars* Bars = QuickBars;
    if (Bars && !Bars->IsReplicatedToOwner())
    {
        // Right after a full-backpack swap, the client's quickbar moved on to the next slot when the held item went and
        // activated it, which dropped the swapped-in weapon's pending execute (#269), or the client went on to another
        // stack of the dropped consumable (#309). That item is executed again instead: the client then has it in the
        // emptied slot, and focuses and equips it there.
        FGuid SwappedInItem;
        FFortItemEntry& ExecutedEntry = WorldItem->ItemEntry;
        if (Bars->GetSwappedInItemFor(ItemGuid, static_cast<UFortItemDefinition*>(ExecutedEntry.ItemDefinition), SwappedInItem) && Bars->ContainsItem(SwappedInItem))
        {
            UE_LOG(LogFort, Log, TEXT("ServerExecuteInventoryItem: %s's client moved off its swapped-in item, which it executes again"), *GetNameSafe(this));
            ClientExecuteInventoryItem(SwappedInItem, 0.0f, false, true);
            return;
        }
        Bars->FocusItem(ItemGuid);
    }

    FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
    if (UFortWorldItemDefinition* ItemDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(ItemEntry.ItemDefinition)))
    {
        // A prefab is thrown from the hand: a playset the build's cook left without a record gets one before that, so the item is
        // equipped once the record is there.
        UClass* const PlaysetGrenadeClass = UFortPlaysetGrenadeItemDefinition::StaticClass();
        if (PlaysetGrenadeClass && ItemDefinition->IsA(PlaysetGrenadeClass))
        {
            if (UFortPlaysetItemDefinition* const Playset = reinterpret_cast<UFortPlaysetGrenadeItemDefinition*>(ItemDefinition)->GetPlaysetToSpawn())
            {
                const FWeakObjectPtr WeakThis(reinterpret_cast<UObject*>(this));
                const bool bWaits = Playset->RebuildLevelSaveRecordAsync(reinterpret_cast<UObject*>(this), [WeakThis, ItemGuid]()
                {
                    AFortPlayerController* const This = reinterpret_cast<AFortPlayerController*>(WeakThis.Get());
                    if (This && PrefabsToEquip.ContainsByPredicate([&](const FPrefabToEquip& Prefab) { return Prefab.Player.Get() == WeakThis.Get() && Prefab.ItemGuid == ItemGuid; }))
                    {
                        This->ServerExecuteInventoryItem_Implementation(ItemGuid);
                    }
                });
                if (bWaits)
                {
                    PrefabsToEquip.Add(FPrefabToEquip{ WeakThis, ItemGuid });
                    return;
                }
            }
        }
        ItemDefinition->ServerExecute(WorldItem, this);
        if (AFortPlayerState* const FortPlayerState = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState))))
        {
            FortPlayerState->RemoveStaleWeaponCharacterParts(Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(static_cast<AFortPawn*>(MyFortPawn))));
        }
    }
#endif
}

void AFortPlayerController::ServerSpawnInventoryDrop_Implementation(const FGuid& ItemGuid, int32_t Count, bool bTrash)
{
#if WITH_SERVER_CODE
    if (bTrash)
    {
        // Best guess: what may be dropped may be trashed, and it leaves the inventory without a pickup.
        AFortInventory* const Inventory = WorldInventory;
        UFortWorldItem* const WorldItem = Inventory ? Inventory->FindWorldItem(ItemGuid) : nullptr;
        FFortItemEntry* const ItemEntry = WorldItem ? &static_cast<FFortItemEntry&>(WorldItem->ItemEntry) : nullptr;
        UFortWorldItemDefinition* const ItemDefinition = ItemEntry ? Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(ItemEntry->ItemDefinition)) : nullptr;
        if (ItemDefinition && ItemDefinition->bCanBeDropped && Count > 0)
        {
            RemoveInventoryItem(ItemGuid, FMath::Min(Count, static_cast<int32_t>(ItemEntry->Count)), false, true);
        }
        return;
    }
    DropInventoryItem(ItemGuid, Count, false);
#endif
}

bool AFortPlayerController::DropInventoryItem(const FGuid& ItemGuid, int32_t Count, bool bIgnoreCanBeDropped, const FFortPickupTossOverrideData* TossOverrideData)
{
#if WITH_SERVER_CODE
    AFortInventory* Inventory = WorldInventory;
    UFortWorldItem* WorldItem = Inventory ? Inventory->FindWorldItem(ItemGuid) : nullptr;
    AFortPawn* Pawn = MyFortPawn;
    if (!WorldItem || !Pawn)
    {
        return false;
    }

    FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
    UFortWorldItemDefinition* ItemDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(ItemEntry.ItemDefinition));
    if (!ItemDefinition || (Count <= 0 && (ItemEntry.Count > 0 || !ItemDefinition->CanBePickupWithCount(Count))) || (!bIgnoreCanBeDropped && !ItemDefinition->bCanBeDropped))
    {
        return false;
    }

    const int32_t DropCount = FMath::Min(Count, static_cast<int32_t>(ItemEntry.Count));
    // An item the profile was sent in the middle of the mission and that hasn't worn yet (ModDurability): marked at the
    // entry's default, 1.0, whoever picks it up would break it within its first uses.
    if (!HasServerModDurability() && !AFortGameModeAthena::GetCurrent(this))
    {
        Inventory->InitializeLoadedDurability(WorldItem);
    }
    WorldItem->SetDurability(ItemEntry.Durability);
    // A gadget's charges (11.00's Bandage Bazooka) go with the pickup, before RemoveGadgetData takes its attribute set.
    AFortPlayerControllerZone::KeepGadgetTrackedAttributes(WorldItem, Pawn);
    UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
    TArray<uint8_t> EntryStorage;
    EntryStorage.AddZeroed(EntryStruct->GetStructureSize());
    FFortItemEntry* DropEntry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
    EntryStruct->InitializeStruct(DropEntry);
    EntryStruct->CopyScriptStruct(DropEntry, &ItemEntry);
    DropEntry->Count = DropCount;
    // The player had it, so it isn't collected again (AFortPickup::CountsForCollectionQuest). What an eliminated player leaves still counts.
    DropEntry->bUpdateStatsOnCollection = false;
    // The held weapon's AmmoCount is the magazine the player sees. The weapon's ModAmmo (11.00 0xDA205540 in the IDB) hands it
    // to the item through the controller's inventory-owner interface (Role check, find by guid, the item's stripped
    // SetLoadedAmmo, which Core restores); the dropped entry takes the weapon's count so the pickup keeps what was shot.
    const AFortWeapon* HeldWeapon = static_cast<AFortWeapon*>(Pawn->CurrentWeapon);
    if (HeldWeapon && static_cast<FGuid>(HeldWeapon->ItemEntryGuid) == ItemGuid && static_cast<int32_t>(HeldWeapon->AmmoCount) >= 0)
    {
        DropEntry->LoadedAmmo = HeldWeapon->AmmoCount;
    }

    // A drop takes the item even where its definition would keep it at 0 (3.3's Remote Explosives): the player drops
    // the whole stack.
    bool bDropped = false;
    if (DropCount >= ItemEntry.Count)
    {
        UFortPickupInstigatorRegistryComponent::ReleaseTrackedIndex(ItemEntry);
    }
    if (RemoveInventoryItem(ItemGuid, DropCount, false, true))
    {
        UFortItemDroppedParams::SendItemDropped(this, ItemDefinition, DropCount);
        if (ItemDefinition->ShouldDestroyOnDrop(DropCount))
        {
            UE_LOG(LogFort, Log, TEXT("Drop: %s drops %d %s, destroyed (its DropBehavior)"), *GetName(), DropCount, *ItemDefinition->GetName());
            bDropped = true;
        }
        else
        {
            bDropped = TossDropPickup(*DropEntry, TossOverrideData) != nullptr;
        }
    }
    EntryStruct->DestroyStruct(DropEntry);
    return bDropped;
#else
    return false;
#endif
}

AActor* AFortPlayerController::TossDropPickup(const FFortItemEntry& DropEntry, const FFortPickupTossOverrideData* TossOverrideData)
{
#if WITH_SERVER_CODE
    AFortPawn* Pawn = MyFortPawn;
    UFortWorldItemDefinition* ItemDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(DropEntry.ItemDefinition));
    if (!Pawn || !ItemDefinition)
    {
        return nullptr;
    }

    const FTransform PawnTransform = Pawn->GetTransform();
    const FVector TossLocation = GetDropTossLocation(PawnTransform, TossOverrideData);
    if (AActor* const DroppedActor = UFortItemEntryComponent::SpawnDroppedActor(Pawn, DropEntry, TossLocation))
    {
        return DroppedActor;
    }
    const FVector Location = PawnTransform.GetLocation();
    AFortPickup* Pickup = SpawnDropPickup(DropEntry, &Location, nullptr);
    if (!Pickup)
    {
        return nullptr;
    }
    // 9.00's SpawnDropPickup (CL-6337466 0x17C3D60) hands CreateFromData no pawn and no source flags, so the dropper is
    // set here. Creative's Item Spawner (Trap_Floor_Minigame_Spawner) only takes a pickup that lands in its DropBox
    // when BlueprintCanInteract(GetPawnWhoDroppedPickup()) passes.
    Pickup->PawnWhoDroppedPickup = Pawn;
    Pickup->TossPickup(TossLocation, Pawn, 0);
    // Said, so a drop the player didn't make (#344: ammo "appearing" at a player) shows in the server log.
    UE_LOG(LogFortPlayerController, Log, TEXT("Drop: %s drops %d %s as %s"), *GetName(), static_cast<int32_t>(DropEntry.Count), *ItemDefinition->GetName(), *Pickup->GetName());
    // 8.20 (CL-5625478) registers Athena.NotifyPickupSpawned as a native tag (FFortGameplayTags +0x1718, set up
    // at 0x11A30AF) that no code left reads, and nothing broadcasts OnItemDropSpawned (+0x24E0; only the
    // constructor 0x113B6E7 touches it): the stripped drop told the controller's listeners here.
    AFortPlayerControllerAthena* AthenaController = AFortPlayerControllerAthena::HasItemDropSpawned() ? Cast<AFortPlayerControllerAthena>(this) : nullptr;
    const FGameplayTagContainer& ItemTags = ItemDefinition->GameplayTags;
    if (AthenaController && ItemTags.HasTag(FGameplayTag{ FName(L"Athena.NotifyPickupSpawned") }))
    {
        struct
        {
            AFortPickup* Pickup;
            UFortItemDefinition* ItemDef;
            FGameplayTagContainer ItemTags;
        } Parms{ Pickup, ItemDefinition, ItemTags };
        const FMulticastScriptDelegate& ItemDropSpawned = AthenaController->OnItemDropSpawnedDelegate;
        ItemDropSpawned.ProcessMulticastDelegate(&Parms);
    }
    return Pickup;
#else
    return nullptr;
#endif
}

// From 7.00. 8.20's exec (0x1749610, folded with AAthenaFillFloor::execOnLavaOverlap) steps DropItemDef and calls the
// empty 0x2C3B30, so GA_Athena_Booty_Active's ForceDrop (sent by Prop_Athena_Booty when its chest is opened) kept the
// treasure map in the inventory (#565).
void AFortPlayerController::DropSpecificItem(const UFortItemDefinition* DropItemDef)
{
#if WITH_SERVER_CODE
    AFortInventory* Inventory = Role == ROLE_Authority ? static_cast<AFortInventory*>(WorldInventory) : nullptr;
    if (!Inventory || !DropItemDef)
    {
        return;
    }

    TArray<UFortWorldItem*>& Instances = Inventory->Inventory.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        FFortItemEntry* ItemEntry = Instances[Index] ? &static_cast<FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
        const UFortWorldItemDefinition* const ItemDefinition = ItemEntry ? Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(ItemEntry->ItemDefinition)) : nullptr;
        if (ItemDefinition && ItemDefinition == DropItemDef && ItemDefinition->CanBePickupWithCount(ItemEntry->Count))
        {
            const FGuid ItemGuid = ItemEntry->ItemGuid;
            ServerSpawnInventoryDrop_Implementation(ItemGuid, static_cast<int32_t>(ItemEntry->Count));
            return;
        }
    }
#endif
}

// From 9.20. GA_Flag_Drop (the Creative flag's SecondaryFireAbility, right click) calls it as the ability ends, to throw
// AGID_Flag_Melee ThrowDistance (AthenaGameData Default.Creative.Flag.ThrowDistance, levels 0 and 1) out. 9.21's exec
// (CL-6922310 0x1CE17F0) steps DropItemDef and TossOverrideData and calls the shared empty 0x3528D0, so the flag stayed
// in the hand (#716).
void AFortPlayerController::TossSpecificItem(const UFortItemDefinition* DropItemDef, const FFortPickupTossOverrideData& TossOverrideData)
{
#if WITH_SERVER_CODE
    AFortInventory* Inventory = Role == ROLE_Authority ? static_cast<AFortInventory*>(WorldInventory) : nullptr;
    if (!Inventory || !DropItemDef)
    {
        return;
    }

    TArray<UFortWorldItem*>& Instances = Inventory->Inventory.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        FFortItemEntry* ItemEntry = Instances[Index] ? &static_cast<FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
        const UFortWorldItemDefinition* const ItemDefinition = ItemEntry ? Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(ItemEntry->ItemDefinition)) : nullptr;
        if (ItemDefinition && ItemDefinition == DropItemDef && ItemDefinition->CanBePickupWithCount(ItemEntry->Count))
        {
            const FGuid ItemGuid = ItemEntry->ItemGuid;
            DropInventoryItem(ItemGuid, static_cast<int32_t>(ItemEntry->Count), false, &TossOverrideData);
            return;
        }
    }
#endif
}

namespace
{
    struct FItemToDrop
    {
        FGuid ItemGuid;
        int32_t Count = 0;
    };
}

static TArray<FItemToDrop> GetItemsToDrop(AFortInventory* Inventory, const UFortItemDefinition* IgnoreItemDef, const UFortItemDefinition* AdditionalIgnoreItemDef, bool bIgnoreBuildingMaterials)
{
    static UClass* const ResourceClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortResourceItemDefinition");
    TArray<FItemToDrop> Drops;
    TArray<UFortWorldItem*>& Instances = Inventory->Inventory.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        FFortItemEntry* ItemEntry = Instances[Index] ? &static_cast<FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
        const UFortWorldItemDefinition* ItemDefinition = ItemEntry ? Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(ItemEntry->ItemDefinition)) : nullptr;
        if (ItemDefinition && ItemDefinition != IgnoreItemDef && ItemDefinition != AdditionalIgnoreItemDef && ItemDefinition->bCanBeDropped && ItemDefinition->CanBePickupWithCount(ItemEntry->Count)
            && !(bIgnoreBuildingMaterials && ResourceClass && ItemDefinition->IsA(ResourceClass)))
        {
            Drops.Add({ ItemEntry->ItemGuid, ItemEntry->Count });
        }
    }
    return Drops;
}

// Each drop changes the inventory's list, so the drops go by guid.
static void DropItems(AFortPlayerController* PlayerController, AFortInventory* Inventory, const TArray<FItemToDrop>& Drops, bool bSpawnPickups)
{
    for (const FItemToDrop& Drop : Drops)
    {
        UFortWorldItem* const WorldItem = Inventory->FindWorldItem(Drop.ItemGuid);
        const int32_t Count = WorldItem ? FMath::Min<int32_t>(Drop.Count, static_cast<FFortItemEntry&>(WorldItem->ItemEntry).Count) : 0;
        if (Count <= 0)
        {
            continue;
        }
        if (bSpawnPickups)
        {
            PlayerController->ServerSpawnInventoryDrop_Implementation(Drop.ItemGuid, Count);
        }
        else
        {
            PlayerController->RemoveInventoryItem(Drop.ItemGuid, Count, true);
        }
    }
}

// 4.1 (CL-4053532; #297). Picking up a gadget whose definition has bDropAllOnEquip (AGID_CarminePack, the Infinity
// Gauntlet) drops everything else its taker carries. The pickup's IFortInteractInterface::LocalOnAttemptInteract (4.1
// 0xD853E0) sends ServerDropAllItems(the gadget) and then ServerHandlePickup, and UFortGadgetItemDefinition::
// ApplyGadgetData (0xD43BA0, "Applying Gadget Data for Gadet Item") checks bDropAllOnEquip on the authority and calls the
// controller's DropAllItems. Both bodies are stripped: ServerDropAllItems_Implementation (slot 0x1A7) is the shared empty
// function in every controller class, and DropAllItems' exec (0x2B5F400) and ApplyGadgetData's call end in it too. So
// the player kept their weapons as Thanos.
//
// This drops what a manual drop could (bCanBeDropped: not the pickaxe, the edit tool or the building pieces), each whole
// stack, except the item being kept, tossed from the pawn as ServerSpawnInventoryDrop tosses one.
//
// The DropAllItems UFunction (from 4.0) is stripped the same way: 8.50's exec (CL-6058028 0x19572D0) reads IgnoreItemDef
// and bIgnoreBuildingMaterials and tail-jumps to the empty function. GA_Blade_InitialEquip calls it as the Infinity
// Blade is pulled from the stone, before it gives AGID_Sword, so the puller kept their inventory (#633).
// bIgnoreBuildingMaterials keeps the wood, stone and metal (UFortResourceItemDefinition) as well.
void AFortPlayerController::DropAllItems(const UFortItemDefinition* IgnoreItemDef, const UFortItemDefinition* AdditionalIgnoreItemDef, bool bIgnoreBuildingMaterials, bool bSpawnPickups)
{
#if WITH_SERVER_CODE
    AFortInventory* Inventory = Role == ROLE_Authority ? static_cast<AFortInventory*>(WorldInventory) : nullptr;
    AFortPawn* Pawn = MyFortPawn;
    if (!Inventory || !Pawn)
    {
        return;
    }

    const TArray<FItemToDrop> Drops = GetItemsToDrop(Inventory, IgnoreItemDef, AdditionalIgnoreItemDef, bIgnoreBuildingMaterials);
    DropItems(this, Inventory, Drops, bSpawnPickups);
    UE_LOG(LogFort, Log, TEXT("DropAllItems: %s %s %d items, keeping %s%s%s%s"), *GetName(), bSpawnPickups ? TEXT("dropped") : TEXT("lost"), Drops.Num(),
        IgnoreItemDef ? *IgnoreItemDef->GetName() : TEXT("nothing"), AdditionalIgnoreItemDef ? TEXT(", ") : TEXT(""), AdditionalIgnoreItemDef ? *AdditionalIgnoreItemDef->GetName() : TEXT(""),
        bIgnoreBuildingMaterials ? TEXT(" and the building materials") : TEXT(""));
#endif
}

// Whether the player holds an item of the definition or stands at a pickup of one.
static bool HoldsOrReachesItem(AFortPlayerController* PlayerController, const UFortItemDefinition* ItemDefinition)
{
    AFortInventory* Inventory = PlayerController->WorldInventory;
    AFortPawn* Pawn = PlayerController->MyFortPawn;
    if (!Inventory || !Pawn)
    {
        return false;
    }
    for (UFortWorldItem* Item : Inventory->Inventory.ItemInstances)
    {
        if (Item && static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(Item->ItemEntry).ItemDefinition) == ItemDefinition)
        {
            return true;
        }
    }
    // Wider than any interact press reaches, for a player and a pickup that moved since. The build reflects no such reach.
    constexpr float MaxDistance = 1000.0f;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(Pawn, AFortPickup::StaticClass()))
    {
        AFortPickup* Pickup = static_cast<AFortPickup*>(Actor);
        if (Pickup && !Pickup->IsPendingKill() && static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(Pickup->PrimaryPickupItemEntry).ItemDefinition) == ItemDefinition
            && Actor->GetDistanceTo(reinterpret_cast<AActor*>(Pawn)) <= MaxDistance)
        {
            return true;
        }
    }
    return false;
}

void AFortPlayerController::ServerDropAllItems_Implementation(const UFortItemDefinition* IgnoreItemDef)
{
#if WITH_SERVER_CODE
    // The client sends it only for a gadget that drops all on equip, just before it takes that gadget's pickup: both of the
    // RPC's callers are the pickup's interact (14.50 0x28134A0, 0x28135D0). A gadget given any other way drops the rest in
    // ApplyGadgetData. The server asks the same of the item it was given, so a client can't empty its inventory onto the
    // floor for anything else.
    const UFortGadgetItemDefinition* Gadget = Cast<UFortGadgetItemDefinition>(const_cast<UFortItemDefinition*>(IgnoreItemDef));
    if (!Gadget || !UFortGadgetItemDefinition::HasDropAllOnEquip() || !Gadget->bDropAllOnEquip)
    {
        UE_LOG(LogFort, Warning, TEXT("ServerDropAllItems: %s asked to drop all for %s, which isn't a gadget that drops all on equip"), *GetName(), IgnoreItemDef ? *IgnoreItemDef->GetName() : TEXT("nothing"));
        return;
    }
    // The gadget has to be the player's own or one it is taking: the RPC names any definition.
    if (!HoldsOrReachesItem(this, IgnoreItemDef))
    {
        UE_LOG(LogFort, Warning, TEXT("ServerDropAllItems: %s asked to drop all for %s, which it neither holds nor stands at"), *GetName(), *IgnoreItemDef->GetName());
        return;
    }
    // 7.40 on, the body asks the item for this tag before the stripped call: the taker keeps the building materials.
    static const FName KeepsMaterialsTag(L"Weapon.KeepsMaterialsOnDropAll", FNAME_Find);
    DropAllItems(IgnoreItemDef, nullptr, !KeepsMaterialsTag.IsNone() && Gadget->GameplayTags.HasTag(FGameplayTag{ KeepsMaterialsTag }));
#endif
}

// Combining two stacks of the same item (from 5.10): the inventory's quick bar slotting (UFortInventoryContext's
// DropItemOnQuickBar path, 7.30 CL-4834550 0x31546B0) sends ServerCombineInventoryItems(the slot's item, the item put on
// it) when both have the same item definition and the slot's stack is below the definition's MaxStackSize, instead of
// moving the item into the slot. Its _Implementation is the shared empty function (7.30 slot 0x208, the same stub from
// 6.31 to 7.40 and in 8.30's image), so nothing happened. No build on hand keeps the body.
void AFortPlayerController::ServerCombineInventoryItems_Implementation(FGuid TargetItemGuid, FGuid SourceItemGuid)
{
#if WITH_SERVER_CODE
    AFortInventory* Inventory = WorldInventory;
    UFortWorldItem* Target = Inventory ? Inventory->FindWorldItem(TargetItemGuid) : nullptr;
    UFortWorldItem* Source = Inventory && !(SourceItemGuid == TargetItemGuid) ? Inventory->FindWorldItem(SourceItemGuid) : nullptr;
    if (!Target || !Source)
    {
        UE_LOG(LogFort, Warning, TEXT("ServerCombineInventoryItems: %s named items that aren't two of its own"), *GetName());
        return;
    }

    // The client's own conditions, held to on the server: the same item, and room left in the target's stack (the
    // inventory's stack limit, which is the definition's or the owner's own).
    FFortItemEntry& TargetEntry = Target->ItemEntry;
    FFortItemEntry& SourceEntry = Source->ItemEntry;
    UFortItemDefinition* ItemDefinition = TargetEntry.ItemDefinition;
    if (!ItemDefinition || static_cast<UFortItemDefinition*>(SourceEntry.ItemDefinition) != ItemDefinition)
    {
        UE_LOG(LogFort, Warning, TEXT("ServerCombineInventoryItems: %s asked to combine two different items"), *GetName());
        return;
    }
    // The client compares the definitions only (14.40 0x5810C90). Save the World's traps of one definition differ in level and
    // perks, and moving one onto the other would give it the other's: they stay apart, as a pickup keeps them (AddItemStacks).
    // Battle Royale's and Creative's levels mean nothing on a stack (loot comes at 0, a give at 1), so those still combine.
    UFortWorldItemDefinition* WorldItemDefinition = Cast<UFortWorldItemDefinition>(ItemDefinition);
    if (WorldItemDefinition && !AFortGameModeAthena::GetCurrent(this))
    {
        if (!Natives::AFortInventory_CanStackWith)
        {
            Finder::ResolveBackpackLive(AFortPickup::PrimaryPickupItemEntryOffset(), UFortWorldItem::ItemEntryOffset());
        }
        if (!Inventory->CanStackWith(Target, SourceEntry, WorldItemDefinition->GetMaxDurability(SourceEntry.Level)))
        {
            UE_LOG(LogFort, Log, TEXT("ServerCombineInventoryItems: %s's two stacks of %s differ (level %d and %d), they stay apart"), *GetName(), *ItemDefinition->GetName(), static_cast<int32_t>(TargetEntry.Level), static_cast<int32_t>(SourceEntry.Level));
            return;
        }
    }

    // Core's: as much of the source as the target's stack has room for goes onto it; what is left stays its own stack,
    // and a source moved whole is removed (with its quick bar slot).
    const int32_t TargetCount = TargetEntry.Count;
    const int32_t Moved = FMath::Min<int32_t>(Inventory->GetMaxStackSize(ItemDefinition) - TargetCount, SourceEntry.Count);
    if (Moved <= 0)
    {
        return;
    }
    Inventory->UpdateWorldItemCount(Target, TargetCount + Moved);
    RemoveInventoryItem(SourceItemGuid, Moved, false, true);
    UE_LOG(LogFort, Log, TEXT("ServerCombineInventoryItems: %s put %d %s onto its stack of %d"), *GetName(), Moved, *ItemDefinition->GetName(), TargetCount);
#endif
}

// 14.00's _Implementation (slot 0x1B9) is the shared empty function.
void AFortPlayerController::MarkCollectionItemSeen_Implementation(const FString& CollectionType, const FString& Category, const FString& Variant)
{
#if WITH_SERVER_CODE
    if (UFortControllerComponent_Collections* const Collections = UFortControllerComponent_Collections::Get(this))
    {
        Collections->MarkSeen(Variant);
    }
#endif
}

void AFortPlayerController::UpdateClientCollection(const FString& CollectionType, const FString& Category, const FFortMcpCollectedItemProperties& Properties, EFortCollectedVariantClientUpdate UpdateKind)
{
    Reflection::FParams Params(FindStaticFunction_UpdateClientCollection(), true);
    Params.Set(L"CollectionType", CollectionType);
    Params.Set(L"Category", Category);
    Params.CopyStruct(L"Properties", &Properties);
    // The enum's underlying type is int32.
    Params.Set(L"UpdateKind", static_cast<int32_t>(UpdateKind));
    Params.Call(this);
}

bool AFortPlayerController::ShouldDropItem(const UFortWorldItemDefinition* ItemDefinition, bool bShouldDrop, bool& bOutShouldDestroy)
{
    bOutShouldDestroy = false;
    const int32_t Index = Natives::AFortPlayerController_ShouldDropItemIndex;
    if (Index >= 0 && ItemDefinition && Natives::AFortPlayerController_ShouldDropItemHasOutParams)
    {
        CallVirtual<void>(this, Index, ItemDefinition, &bShouldDrop, &bOutShouldDestroy);
        return bShouldDrop;
    }
    return Index >= 0 && ItemDefinition ? CallVirtual<bool>(this, Index, ItemDefinition, bShouldDrop) : bShouldDrop;
}

void AFortPlayerController::ServerSpotActor_Implementation(AActor* NewlySpottedActor)
{
#if WITH_SERVER_CODE
    UClass* const SpottableActorInterface = UFortSpottableActorInterface::StaticClass();
    if (!NewlySpottedActor || !Finder::ResolveSpottingLive(SpottableActorInterface))
    {
        return;
    }

    IFortSpottableActorInterface* Spottable = static_cast<IFortSpottableActorInterface*>(Natives::UObject_GetInterfaceAddress(NewlySpottedActor, SpottableActorInterface));
    if (!Spottable || !Spottable->CanBeSpottedBy(this))
    {
        return;
    }

    AFortPlayerState* FortPlayerState = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    if (AFortTeamInfo* Team = FortPlayerState ? static_cast<AFortTeamInfo*>(FortPlayerState->PlayerTeam) : nullptr)
    {
        Team->AddSpottedActor(this, NewlySpottedActor);
    }

    AFortPawn* SpotterPawn = MyFortPawn;
    AFortPawn* SpottedPawn = Cast<AFortPawn>(NewlySpottedActor);
    if (SpotterPawn && SpottedPawn)
    {
        SpotterPawn->TriggerFeedbackEvent(SpottedPawn->SpottedEvent, SpotterPawn, SpottedPawn, 0.f);
    }
#endif
}

void AFortPlayerController::ServerRemoveInventoryStateValue_Implementation(FGuid ItemGuid, EFortItemEntryState StateType)
{
    ServerRemoveInventoryStateValue_ImplementationOG(this, ItemGuid, StateType);

#if WITH_SERVER_CODE
    if (Role != ROLE_Authority)
    {
        return;
    }

    for (AFortInventory* Inventory : { static_cast<AFortInventory*>(WorldInventory), static_cast<AFortInventory*>(OutpostInventory) })
    {
        if (UFortWorldItem* WorldItem = Inventory ? Inventory->FindWorldItem(ItemGuid) : nullptr)
        {
            static_cast<FFortItemEntry&>(WorldItem->ItemEntry).RemoveStateValue(StateType);
            return;
        }
    }
#endif
}

AFortPickup* AFortPlayerController::SpawnDropPickup(const FFortItemEntry& ItemEntry, const FVector* SpawnLocation, const FRotator* SpawnRotation)
{
    if (Natives::AFortPlayerController_SpawnDropPickupIndex < 0 && !Finder::ResolvePlayerDropPickupLive())
    {
        return nullptr;
    }
#if WITH_SERVER_CODE
    // The pickup's prompt shows a weapon's loaded rounds only when its entry says it was dropped: AthenaItemDetailsHeader asks
    // the item's IsDroppedItem (16.10 CL-15913292 0x260AF64: FromDroppedPickup above 0) and shows GetLoadedAmmo, else the
    // definition's GetInitialAmmo, a full magazine (#1302). The build's SpawnDropPickup (16.10 0x4AC0634) doesn't set it; the
    // one place left that does is UFortItemEntryComponent::TakeItemFromInventoryOwner (16.10 0x4670E44), as it takes the item
    // out of the inventory. Best guess: Epic's stripped drop did the same.
    FStructOnScope DropStorage(FFortItemEntry::StaticStruct());
    FFortItemEntry* const DropEntry = reinterpret_cast<FFortItemEntry*>(DropStorage.GetStructMemory());
    FFortItemEntry::StaticStruct()->CopyScriptStruct(DropEntry, &ItemEntry);
    DropEntry->SetStateValue(EFortItemEntryState::GetFromDroppedPickup(), 1);

    // 11.00: a Creative device's tracked item drops as its drop preset's class, marked as a dropped one, so the device isn't
    // told of a new item (AFortPickupCreative, 11.01 0x1374370: NotifyPickupDropped instead of NotifyPickupSpawned). The
    // build's function (0x1B3C380) gives no class, and its AFortPickupAthena doesn't report to the registry.
    const int32_t TrackedIndex = UFortPickupInstigatorRegistryComponent::GetTrackedIndex(ItemEntry);
    const UFortPickupInstigatorRegistryComponent* const Registry = TrackedIndex != INDEX_NONE ? UFortPickupInstigatorRegistryComponent::Get(static_cast<APlayerState*>(PlayerState)) : nullptr;
    if (UClass* const DroppedPickupClass = Registry ? Registry->GetDroppedPickupClass(TrackedIndex) : nullptr)
    {
        return AFortPickup::CreatePickup(GetWorld(), *DropEntry, SpawnLocation, SpawnRotation, nullptr, DroppedPickupClass);
    }
    if (Natives::bCreatePickupDataHoldsItemEntry)
    {
        // 12.00 on, with FFortCreatePickupData holding the location and rotation by value, the build's function takes both
        // by reference and copies them unread (12.00 0x213D890: mov eax, [r9+8]); 11.50's (0x1F25AC0) only stored the pointers.
        const FVector Location = SpawnLocation ? *SpawnLocation : FVector(0.0f, 0.0f, 0.0f);
        const FRotator Rotation = SpawnRotation ? *SpawnRotation : FRotator(0.0f, 0.0f, 0.0f);
        return CallVirtual<AFortPickup*>(this, Natives::AFortPlayerController_SpawnDropPickupIndex, DropEntry, &Location, &Rotation);
    }
    return CallVirtual<AFortPickup*>(this, Natives::AFortPlayerController_SpawnDropPickupIndex, DropEntry, SpawnLocation, SpawnRotation);
#else
    return nullptr;
#endif
}

#if WITH_SERVER_CODE
// The definition's flag for the reason. 21.40's CanDropItemOnDeath (0x14AB22D10) is the flag for a death, or what the virtual
// ShouldAlwaysDropItemOnDeathOrLogout (slot 978) says: false here, and in Battle Royale what can be dropped. No client build Core
// supports reads either bit (12.21: no reader of UFortItemDefinition +0x323's bits 4 and 5).
static bool HasDropFlagFor(const UFortWorldItem* Item, bool bDeath)
{
    const FFortItemEntry* const ItemEntry = Item ? &static_cast<const FFortItemEntry&>(Item->ItemEntry) : nullptr;
    const UFortWorldItemDefinition* const ItemDefinition = ItemEntry ? Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(ItemEntry->ItemDefinition)) : nullptr;
    return ItemDefinition && (bDeath ? ItemDefinition->ShouldDropOnDeath() : ItemDefinition->ShouldDropOnLogout());
}
#endif

void AFortPlayerController::DropItemsOnPawnDestruction(EPawnDestructionReason Reason, const FGameplayTagContainer* DamageTags, AFortPawn* Pawn, bool* bOutDroppedBackpack)
{
#if WITH_SERVER_CODE
    // Stripped in every client build (11.20 slot 0x358: the shared empty function; AFortPlayerControllerZone's pawn-death
    // handler 0x1C67990 calls it at 0x1C67B34 with Death, MyFortPawn and its death report's bDroppedBackpack). No build
    // keeps the body, so its flow is a best guess from what is left around it: the intact ShouldDropItemsBasedOnTags (the
    // next slot) and the definitions' bDropOnDeath / bDropOnLogout,
    // which nothing reads (HasDropFlagFor). The
    // items flagged leave as whole stacks, each its own pickup tossed around the pawn, as Core's other death drops.
    // Two callers reach here: the pawn-death handler (Death) and AFortPlayerController::PawnPendingDestroy (Logout: the
    // pawn of a player who is disconnecting, 12.21 0x2251F60 calls it at 0x225202C with the pawn's tags, the pawn and a
    // local bool), and before it AFortGameStateZone::OnNetCleanupForPlayer (21.40's name; 9.41 0x1517080, 12.21 0x1D9AF90)
    // with no tags and no pawn, as the player's connection closes (AFortPlayerController::OnNetCleanup, 9.41 0x1960750).
    // Inferred: that one means the controller's pawn, which it still has there (21.40 0x14AB76E50 saves the inventory and
    // destroys the controller after it). It is the only one for a Battle Royale player whose pawn stays in the match
    // (PawnLeavingGame, 9.41 0x11BF6A0): that pawn is no longer theirs when it goes.
    if (bOutDroppedBackpack)
    {
        *bOutDroppedBackpack = false;
    }
    AFortInventory* Inventory = WorldInventory;
    if (Role != ROLE_Authority || !Pawn || !Inventory || !ShouldDropItemsBasedOnTags(Reason, DamageTags))
    {
        return;
    }
    const bool bDeath = Reason == EPawnDestructionReason::Death;

    TArray<FGuid> Drops;
    TArray<UFortWorldItem*>& Instances = Inventory->Inventory.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        const UFortWorldItem* WorldItem = Instances[Index];
        const FFortItemEntry* ItemEntry = WorldItem ? &static_cast<const FFortItemEntry&>(WorldItem->ItemEntry) : nullptr;
        const UFortWorldItemDefinition* const ItemDefinition = ItemEntry ? Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(ItemEntry->ItemDefinition)) : nullptr;
        if (ItemDefinition && ItemDefinition->CanBePickupWithCount(ItemEntry->Count) && HasDropFlagFor(WorldItem, bDeath))
        {
            Drops.Add(ItemEntry->ItemGuid);
        }
    }

    int32_t Dropped = 0;
    int32_t Destroyed = 0;
    if (Drops.Num() > 0)
    {
        const FVector DeathLocation = Pawn->GetTransform().GetLocation();
        const TArray<FVector> Spots = AFortPlayerControllerAthena::GetInventoryDropSpots(reinterpret_cast<AActor*>(Pawn), DeathLocation, Drops.Num());
        UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
        TArray<uint8_t> EntryStorage;
        EntryStorage.AddZeroed(static_cast<int32_t>(EntryStruct->GetStructureSize()));
        FFortItemEntry* DropEntry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
        for (int32_t Index = 0; Index < Drops.Num(); ++Index)
        {
            UFortWorldItem* WorldItem = Inventory->FindWorldItem(Drops[Index]);
            if (!WorldItem)
            {
                continue;
            }
            FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
            const int32_t Count = ItemEntry.Count;
            EntryStruct->InitializeStruct(DropEntry);
            EntryStruct->CopyScriptStruct(DropEntry, &ItemEntry);
            UFortPickupInstigatorRegistryComponent::ReleaseTrackedIndex(ItemEntry);
            if (RemoveInventoryItem(Drops[Index], Count, false, true))
            {
                UFortWorldItemDefinition* const DropDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(DropEntry->ItemDefinition));
                UFortItemDroppedParams::SendItemDropped(this, DropDefinition, Count);
                if (DropDefinition && DropDefinition->ShouldDestroyOnDrop(Count))
                {
                    ++Destroyed;
                }
                else if (UFortItemEntryComponent::SpawnDroppedActor(Pawn, *DropEntry, Spots[Index], true))
                {
                    ++Dropped;
                }
                else if (AFortPickup* Pickup = SpawnDropPickup(*DropEntry, &DeathLocation, nullptr))
                {
                    Pickup->PawnWhoDroppedPickup = Pawn;
                    Pickup->TossOntoFloor(Spots[Index], Pawn);
                    ++Dropped;
                }
            }
            EntryStruct->DestroyStruct(DropEntry);
        }
    }

    // 21.40's HandleBackpackDrop (slot 896; 11.20 0x362 0x1C17CE0, 1.7.2 0x2C0; intact) isn't called: nothing shows Epic's
    // death ran it, and an older build's DeathPenaltyData could take resources players keep today. bDroppedBackpack stays false.
    if (Drops.Num() > 0)
    {
        UE_LOG(LogFort, Log, TEXT("DropItemsOnPawnDestruction: %s %s and dropped %d of %d items (%s)%s"), *GetName(), bDeath ? TEXT("died") : TEXT("left the match"), Dropped, Drops.Num(),
            bDeath ? TEXT("bDropOnDeath") : TEXT("bDropOnLogout"), Destroyed > 0 ? *FString::Printf(TEXT(", %d destroyed by their DropBehavior"), Destroyed) : TEXT(""));
    }
#endif
}

bool AFortPlayerController::ShouldDropItemsBasedOnTags(EPawnDestructionReason Reason, const FGameplayTagContainer* DamageTags)
{
    // Before 2.5 the stripped drop is a direct call, which names no slot: no tag stops the drop there.
    return Natives::AFortPlayerController_ShouldDropItemsBasedOnTagsIndex < 0 || !DamageTags
        || CallVirtual<bool>(this, Natives::AFortPlayerController_ShouldDropItemsBasedOnTagsIndex, static_cast<int32_t>(Reason), DamageTags);
}

void AFortPlayerController::DropItemsOnPawnDestructionCall(AFortPlayerController* Controller, EPawnDestructionReason Reason, const FGameplayTagContainer* DamageTags, AFortPawn* Pawn, bool* bOutDroppedBackpack)
{
    if (!Controller)
    {
        return;
    }
    if (!Pawn && Reason == EPawnDestructionReason::Logout)
    {
        // Save the World's pawns always go with their player: PawnPendingDestroy's call has their drop and quest save.
        if (!Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller)))
        {
            return;
        }
        Pawn = Controller->MyFortPawn;
    }
    // Battle Royale's controllers drop their own way on a death, and move to their body there. A Logout (a leaving
    // player's pawn, after any death drop) drops what bDropOnLogout says in every mode.
    if (Reason == EPawnDestructionReason::Death && Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller)))
    {
        AFortPlayerControllerAthena::PawnDiedInventoryDropCall(Controller, nullptr, DamageTags, Pawn, bOutDroppedBackpack);
        return;
    }
    Controller->DropItemsOnPawnDestruction(Reason, DamageTags, Pawn, bOutDroppedBackpack);

    // Save the World: quest progress is saved by a flushed event or the mission's end, which a leaver never reaches. Epic
    // likely saves it as the player unregisters (UFortRegisteredPlayerInfo::StartUnregistration, 13.30 0x24CB520), but its
    // UnbindFromPlayerController (0x24CD140) has emptied the quest manager by then and neither calls anything stripped on it,
    // so it goes here, the leave's last stripped call before the game mode's Logout. On a death too: a player who leaves
    // while waiting to respawn has no pawn to come here with.
    if (!Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller)))
    {
        UFortRegisteredPlayerInfo* const PlayerInfo = Controller->MyPlayerInfo;
        if (UFortQuestManager* const QuestManager = PlayerInfo ? PlayerInfo->GetCampaignQuestManager() : nullptr)
        {
            QuestManager->ProcessPendingStatEvents();
        }
    }
}

void AFortPlayerController::HookDropItemsOnPawnDestruction()
{
    if (uint8_t* Call = Finder::PawnDiedInventoryDropCall())
    {
        Hooks::RedirectCall(L"AFortPlayerControllerZone pawn-death inventory drop", Call, reinterpret_cast<void*>(&DropItemsOnPawnDestructionCall));
    }
    // After the death drop's finder, which names the slot.
    if (uint8_t* Call = Finder::PawnPendingDestroyLogoutDropCall())
    {
        Hooks::RedirectCall(L"AFortPlayerController::PawnPendingDestroy logout inventory drop", Call, reinterpret_cast<void*>(&DropItemsOnPawnDestructionCall));
    }
    if (uint8_t* Call = Finder::OnNetCleanupForPlayerLogoutDropCall())
    {
        Hooks::RedirectCall(L"AFortGameStateZone::OnNetCleanupForPlayer logout inventory drop", Call, reinterpret_cast<void*>(&DropItemsOnPawnDestructionCall));
    }
}

int32_t AFortPlayerController::RemoveFortItemFromPlayer(const UFortItem* Item, int32_t AmountToRemove, bool bForceRemoval)
{
#if WITH_SERVER_CODE
    // No build read has the body (10.40, 12.40, 12.50, 21.40); Core's takes the item's own stack by its guid.
    UFortWorldItem* WorldItem = Cast<UFortWorldItem>(const_cast<UFortItem*>(Item));
    return WorldItem ? UFortKismetLibrary::K2_RemoveItemFromPlayerByGuid(this, static_cast<FFortItemEntry&>(WorldItem->ItemEntry).ItemGuid, AmountToRemove, bForceRemoval) : 0;
#else
    return 0;
#endif
}

int32_t AFortPlayerController::RemoveFortItemFromPlayerHK(AFortPlayerController* This, const UFortItem* Item, int32_t AmountToRemove, bool bForceRemoval)
{
    return This->RemoveFortItemFromPlayer(Item, AmountToRemove, bForceRemoval);
}

bool AFortPlayerController::RemoveInventoryItem(const FGuid& ItemGuid, int32_t Count, bool bForceRemoveFromQuickBars, bool bForceRemoval, bool bForcePersistWhenEmpty)
{
    void* InventoryOwner = reinterpret_cast<uint8_t*>(this) + Natives::AFortPlayerController_InventoryOwnerInterface;
    const bool bRemoved = RemoveInventoryItemOG(InventoryOwner, ItemGuid, Count, bForceRemoveFromQuickBars, bForceRemoval, bForcePersistWhenEmpty);

#if WITH_SERVER_CODE
    if (Role != ROLE_Authority)
    {
        return bRemoved;
    }

    AFortInventory* Inventory = WorldInventory;
    UFortWorldItem* WorldItem = Inventory ? Inventory->FindWorldItem(ItemGuid) : nullptr;
    if (!WorldItem)
    {
        return false;
    }

    FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
    const int32_t Remaining = ItemEntry.Count - Count;
    UFortItemDefinition* ItemDefinition = ItemEntry.ItemDefinition;
    UFortAmmoItemDefinition* AmmoDefinition = Cast<UFortAmmoItemDefinition>(ItemDefinition);
    UFortWorldItemDefinition* WorldItemDefinition = Cast<UFortWorldItemDefinition>(ItemDefinition);
    const auto IsFinalStack = [Inventory, WorldItem, ItemDefinition]()
    {
        FFortItemList& ItemList = Inventory->Inventory;
        TArray<UFortWorldItem*>& Instances = ItemList.ItemInstances;
        for (int32_t Index = 0; Index < Instances.Num(); ++Index)
        {
            if (Instances[Index] && Instances[Index] != WorldItem)
            {
                FFortItemEntry& Entry = Instances[Index]->ItemEntry;
                if (static_cast<UFortItemDefinition*>(Entry.ItemDefinition) == ItemDefinition)
                {
                    return false;
                }
            }
        }
        return true;
    };
    if (Count >= 0 && Remaining <= 0 && AmmoDefinition && AmmoDefinition->GetRegenCooldown() > 0.0f)
    {
        Inventory->UpdateWorldItemCount(WorldItem, 0);
    }
    else if (Count >= 0 && Remaining <= 0 && !bForceRemoval && bForcePersistWhenEmpty)
    {
        Inventory->UpdateWorldItemCount(WorldItem, 0);
    }
    else if (Count >= 0 && Remaining <= 0 && !bForceRemoval && WorldItemDefinition && WorldItemDefinition->ShouldPersistInInventoryWhenFinalStackEmpty() && IsFinalStack())
    {
        // 3.3's Remote Explosives (#249): the last charge thrown (GA_Athena_C4's ammo cost) leaves Athena_C4 at 0 in its
        // slot as the detonator. GA_Athena_C4_Passive and GAT_Athena_c4_Detonate take it with bForceRemoval once no
        // thrown charge is left.
        Inventory->UpdateWorldItemCount(WorldItem, 0);
    }
    else if (Count < 0 || Remaining <= 0)
    {
        if (AFortQuickBars* Bars = QuickBars)
        {
            Bars->ServerRemoveItemInternal(ItemGuid, false, bForceRemoveFromQuickBars);
        }
        Inventory->RemoveWorldItem(WorldItem);
        // 11.00, best guess (nothing calls NotifyItemRemoved any more): a Creative device's tracked item that is gone without
        // becoming a pickup (ReleaseTrackedIndex), so the device can bring it back.
        const int32_t TrackedIndex = UFortPickupInstigatorRegistryComponent::GetTrackedIndex(ItemEntry);
        if (UFortPickupInstigatorRegistryComponent* const Registry = TrackedIndex != INDEX_NONE ? UFortPickupInstigatorRegistryComponent::Get(static_cast<APlayerState*>(PlayerState)) : nullptr)
        {
            Registry->NotifyItemRemoved(TrackedIndex, this, ItemEntry);
        }
    }
    else
    {
        Inventory->UpdateWorldItemCount(WorldItem, Remaining);
    }
    return true;
#else
    return bRemoved;
#endif
}

// The building pieces and the gadget placers (Decoy, B.A.S.E., Air Strike...) have a maximum of 1: a single wear would
// take a tool the player can't craft again. 13.20's 40 have no durability at all, but 8.00 to 12.61's data couldn't be
// read, so Core leaves both classes alone. Traps are placers by class (FortTrapItemDefinition derives
// FortDecoItemDefinition) but can be crafted, and wear as the game has them.
static bool IsPlacerOrBuildingPiece(const UFortWorldItemDefinition* ItemDefinition)
{
    static UClass* const BuildingClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortBuildingItemDefinition");
    static UClass* const DecoClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortDecoItemDefinition");
    static UClass* const TrapClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortTrapItemDefinition");
    return (BuildingClass && ItemDefinition->IsA(BuildingClass))
        || (DecoClass && ItemDefinition->IsA(DecoClass) && !(TrapClass && ItemDefinition->IsA(TrapClass)));
}

bool AFortPlayerController::ModDurability(const FGuid& ItemGuid, float DurabilityMod, bool bForceSet)
{
#if WITH_SERVER_CODE
    if (Role == ROLE_Authority && !(DurabilityMod < 0.0f && CheatManager && bInfiniteDurability))
    {
        AFortInventory* Inventory = WorldInventory;
        UFortWorldItem* WorldItem = Inventory ? Inventory->FindWorldItem(ItemGuid) : nullptr;
        UFortWorldItemDefinition* ItemDefinition = WorldItem ? Cast<UFortWorldItemDefinition>(WorldItem->GetItemDefinitionBP()) : nullptr;
        if (!ItemDefinition || !WorldItem->HasDurability())
        {
            return false;
        }

        if (!bForceSet && DurabilityMod < 0.0f && !HasServerModDurability() && IsPlacerOrBuildingPiece(ItemDefinition))
        {
            return false;
        }

        // An item the profile was sent in the middle of the mission, after the bind that filled in the others.
        if (!bForceSet && !HasServerModDurability())
        {
            Inventory->InitializeLoadedDurability(WorldItem);
        }

        FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
        const float MaxDurability = ItemDefinition->GetMaxDurability(WorldItem->GetLevel());
        float NewDurability = FMath::Clamp(bForceSet ? DurabilityMod : ItemEntry.Durability + DurabilityMod, 0.0f, FMath::Max(MaxDurability, 0.0f));
        // A saved 1.0 reads as never tracked (AFortInventory::InitializeLoadedDurability): the save drops the entry's
        // stateValues (10.40 0x1725D60). A launcher with one use left is kept a step below it, which its next use still ends.
        if (!HasServerModDurability() && NewDurability == 1.0f && MaxDurability > 1.0f)
        {
            NewDurability = 1.0f - FLT_EPSILON;
        }
        Inventory->UpdateWorldItemDurability(WorldItem, NewDurability);
        if (NewDurability <= 0.0f)
        {
            HandleItemZeroDurability(ItemGuid);
        }
        return true;
    }
#endif
    void* InventoryOwner = reinterpret_cast<uint8_t*>(this) + Natives::AFortPlayerController_InventoryOwnerInterface;
    return ModDurabilityOG(InventoryOwner, ItemGuid, DurabilityMod, bForceSet);
}

bool AFortPlayerController::HandleItemZeroDurability(FGuid ItemGuid)
{
#if WITH_SERVER_CODE
    AFortPawn* Pawn = MyFortPawn;
    AFortWeapon* Weapon = Pawn ? static_cast<AFortWeapon*>(Pawn->CurrentWeapon) : nullptr;
    const bool bEquipped = Weapon && static_cast<FGuid&>(Weapon->ItemEntryGuid) == ItemGuid;
    if (bEquipped)
    {
        Weapon->DestroyedDueToDurability();
    }
    const bool bRemoved = RemoveInventoryItem(ItemGuid, -1, true);
    UWorld* const World = bEquipped && Weapon->IsA(AFortWeaponRanged::StaticClass()) ? GetWorld() : nullptr;
    if (World)
    {
        // Once, on the timer manager's next tick (best guess: 21.40 names no lambda of this function, so Epic's exact
        // deferral isn't known): this runs inside the gun's fire ability, whose ApplyCost wore the weapon out
        // (AFortWeapon::UseWeaponDurability), so ending that ability here would end it in the middle of its own commit.
        World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([PlayerController = TWeakObjectPtr<AFortPlayerController>(this),
            BrokenWeapon = TWeakObjectPtr<AFortWeapon>(Weapon)]()
        {
            AFortPlayerController* Controller = PlayerController.Get();
            AFortWeapon* Broken = BrokenWeapon.Get();
            AFortPawn* ControllerPawn = Controller ? static_cast<AFortPawn*>(Controller->MyFortPawn) : nullptr;
            if (Broken && ControllerPawn && static_cast<AFortWeapon*>(ControllerPawn->CurrentWeapon) == Broken)
            {
                EndWeaponAbilities(Controller, Broken);
            }
        }));
    }
    return bRemoved;
#else
    return false;
#endif
}

void AFortPlayerController::ServerDisassembleInventoryItem_Implementation(const FGuid& ItemGuid)
{
    DisassembleInventoryItem(ItemGuid);
}

void AFortPlayerController::ServerDisassembleInventoryItems_Implementation(const TArray<FGuid>& ItemGuids, const TArray<int32_t>& ItemCounts)
{
    for (int32_t Index = 0; Index < ItemGuids.Num() && Index < ItemCounts.Num(); ++Index)
    {
        DisassembleInventoryItem(ItemGuids[Index], ItemCounts[Index]);
    }
}

bool AFortPlayerController::DisassembleInventoryItem(const FGuid& ItemGuid, int32_t ItemCount)
{
    if (Natives::AFortPlayerController_DisassembleInventoryItem)
    {
        if (!Natives::AFortPlayerController_DisassembleInventoryItem(this, ItemGuid))
        {
            return false;
        }
    }
    else
    {
        // 1.10 checks a batch of { GUID, count } pairs.
        struct FGuidAndCount
        {
            FGuid ItemGuid;
            int32_t Count;
        };
        static_assert(sizeof(FGuidAndCount) == 20);
        TArray<FGuidAndCount> Pairs;
        Pairs.Add(FGuidAndCount{ ItemGuid, ItemCount });
        if (ItemCount <= 0 || !Natives::AFortPlayerController_DisassembleInventoryItems(this, reinterpret_cast<const FScriptArray&>(Pairs)))
        {
            return false;
        }
    }

#if WITH_SERVER_CODE
    AFortInventory* Inventory = Role == ROLE_Authority ? static_cast<AFortInventory*>(WorldInventory) : nullptr;
    UFortWorldItem* WorldItem = Inventory ? Inventory->FindWorldItem(ItemGuid) : nullptr;
    UFortWorldItemDefinition* ItemDefinition = WorldItem ? Cast<UFortWorldItemDefinition>(WorldItem->GetItemDefinitionBP()) : nullptr;
    if (!ItemDefinition)
    {
        return true;
    }

    TStructArray<FFortItemEntry> Results;
    ItemDefinition->GetDisassemblyResults(Results, WorldItem->GetNormalizedDurability());
    // A batch (1.10) names how many of a stack go: the results are per item.
    const FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
    ItemCount = FMath::Clamp<int32_t>(ItemCount, 1, FMath::Max<int32_t>(ItemEntry.Count, 1));
    for (int32_t Index = 0; Index < Results.Num() && ItemCount > 1; ++Index)
    {
        Results[Index].Count = Results[Index].Count * ItemCount;
    }
    if (RemoveInventoryItem(ItemGuid, ItemCount, false))
    {
        AFortPawn* Pawn = MyFortPawn;
        for (int32_t Index = 0; Index < Results.Num(); ++Index)
        {
            FFortItemEntry& Result = Results[Index];
            UFortWorldItemDefinition* ResultDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Result.ItemDefinition));
            const int32_t Count = Result.Count;
            if (!ResultDefinition || Count <= 0)
            {
                continue;
            }

            const int32_t Given = Inventory->AddItemStacks(Result, Count - Inventory->GetOverflowAmount(Result, false), -1, true, true,
                [Inventory](UFortWorldItem* Existing, int32_t Added)
                {
                    FFortItemEntry& ExistingEntry = Existing->ItemEntry;
                    Inventory->UpdateWorldItemCount(Existing, ExistingEntry.Count + Added);
                    ExistingEntry.AddNewItemCount(Added, false);
                },
                [&](int32_t StackCount, bool bOverflow) -> UFortWorldItem*
                {
                    UFortWorldItem* NewItem = Cast<UFortWorldItem>(ResultDefinition->CreateTemporaryItemInstanceBP(StackCount, Result.Level));
                    if (!NewItem)
                    {
                        return nullptr;
                    }

                    FFortItemEntry& NewEntry = NewItem->ItemEntry;
                    NewEntry.inventory_overflow_date = bOverflow;
                    NewItem->SetOwningControllerForTemporaryItem(this);
                    Inventory->AddWorldItem(NewItem);
                    NewEntry.SetNewItemCount(StackCount, false);
                    if (!bOverflow)
                    {
                        TryAddToQuickBar(NewItem);
                    }
                    return NewItem;
                });

            if (Given < Count && Pawn)
            {
                Result.Count = Count - Given;
                const FVector Location = Pawn->GetTransform().GetLocation();
                if (AFortPickup* Pickup = AFortPickup::CreatePickup(GetWorld(), Result, &Location))
                {
                    Pickup->TossPickup(Location, Pawn, 0);
                }
            }
        }
    }

    for (int32_t Index = 0; Index < Results.Num(); ++Index)
    {
        FFortItemEntry::StaticStruct()->DestroyStruct(&Results[Index]);
    }
    FMemory::Free(Results.GetData());
#endif
    return true;
}

static void EndWeaponAbilities(AFortPlayerController* PlayerController, AFortWeapon* Weapon)
{
#if WITH_SERVER_CODE
    AFortPlayerState* FortPlayerState = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState)));
    UAbilitySystemComponent* AbilitySystemComponent = FortPlayerState ? static_cast<UAbilitySystemComponent*>(FortPlayerState->AbilitySystemComponent) : nullptr;
    if (!AbilitySystemComponent || !Weapon)
    {
        return;
    }

    TArray<TWeakObjectPtr<UGameplayAbility>> ActiveInstances;
    FGameplayAbilitySpecContainer& Container = AbilitySystemComponent->ActivatableAbilities;
    TStructArray<FGameplayAbilitySpec>& Specs = Container.Items;
    for (int32_t Index = 0; Index < Specs.Num(); ++Index)
    {
        FGameplayAbilitySpec& Spec = Specs[Index];
        UObject* SourceObject = Spec.SourceObject;
        const uint8_t ActiveCount = Spec.ActiveCount;
        if (SourceObject != Weapon || ActiveCount == 0)
        {
            continue;
        }
        TArray<UGameplayAbility*>& ReplicatedInstances = Spec.ReplicatedInstances;
        TArray<UGameplayAbility*>& NonReplicatedInstances = Spec.NonReplicatedInstances;
        for (TArray<UGameplayAbility*>* Instances : { &ReplicatedInstances, &NonReplicatedInstances })
        {
            for (UGameplayAbility* Instance : *Instances)
            {
                if (Instance)
                {
                    ActiveInstances.Emplace(Instance);
                }
            }
        }
    }

    for (const TWeakObjectPtr<UGameplayAbility>& Instance : ActiveInstances)
    {
        if (UGameplayAbility* Ability = Instance.Get())
        {
            Ability->K2_EndAbility();
        }
    }
#endif
}

void AFortPlayerController::SetClientPawnNewRotation(const FRotator& NewRotation)
{
#if WITH_SERVER_CODE
    // Best guess (21.40 keeps only the UFunction's name): the server-only GA_Creative_Teleport calls it right after
    // UFortMissionLibrary::TeleportPlayerPawn with the teleporter's yaw and pitch (GetTeleportedPawnYaw/Pitch). The
    // teleport turns the pawn on the server alone; the owning client keeps aiming its old way until it hears its new
    // control rotation, as AGameModeBase::FinishRestartPlayer tells a restarted player (roll dropped, camera reset).
    // 13.00's other callers fit a view rotation: GA_TeleportPlayerToActor passes the look-at pitch and yaw to its target
    // and turns the pawn no other way, GA_Athena_PapayaBooth the way out of the hiding booth.
    const FRotator Rotation(NewRotation.Pitch, NewRotation.Yaw, 0.0f);
    SetControlRotation(Rotation);
    ClientSetRotation(Rotation, true);
#endif
}

DEFINE_FUNCTION(AFortPlayerController::execSetClientPawnNewRotation)
{
    // The build's exec takes the rotator by reference; the native only reads it.
    P_GET_STRUCT(FRotator, Z_Param_NewRotation);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerController*>(Context)->SetClientPawnNewRotation(Z_Param_NewRotation);
    P_NATIVE_END;
}

void AFortPlayerController::HookClientPawnRotationNatives()
{
#if WITH_SERVER_CODE
    // 11.40 and 12.21 (CL-12353830: exec 0x28D9090, shared with AFortPlayerStateEndless::AddBluGloActivityScoreForPlayer,
    // steps the rotator and calls the shared empty function), so the function gets its own native. Builds without the
    // UFunction, or with its body, are left alone.
    UFunction* const Function = FindStaticFunction_SetClientPawnNewRotation();
    if (!Function || !AController::FindStaticFunction_ClientSetRotation() || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }
    const bool bStripped = Finder::ExecRunsStub(Function);
    if (bStripped)
    {
        Function->SetNativeFunc(&execSetClientPawnNewRotation);
    }
    UE_LOG(LogFortPlayerController, Log, TEXT("Finder: AFortPlayerController::SetClientPawnNewRotation %s"), bStripped ? L"is stripped, restored (native)" : L"is native in this build");
#endif
}

void AFortPlayerController::HookVTables()
{
    UObject* PlayerControllerDefault = StaticClass()->GetDefaultObject(false);
    void** PlayerControllerVTable = PlayerControllerDefault ? *reinterpret_cast<void***>(PlayerControllerDefault) : nullptr;

    // 8.30 on: the slot is AController::OnPossess, which the non-virtual Possess calls before ReceivePossess.
    const int32_t ExecPossessIndex = Finder::ImplementationIndex(AController::StaticFunction_Possess());
    const int32_t PossessIndex = ExecPossessIndex >= 0 ? ExecPossessIndex : Finder::WrappedImplementationIndex(AController::StaticFunction_Possess());
    void* const PlayerControllerPossess = PlayerControllerVTable && PossessIndex >= 0 ? PlayerControllerVTable[PossessIndex] : nullptr;
    if (PlayerControllerPossess)
    {
        PossessOG = reinterpret_cast<decltype(PossessOG)>(PlayerControllerPossess);
        for (TObjectIterator<UClass> It; It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && VTable[PossessIndex] == PlayerControllerPossess)
            {
                Hooks::SwapVTable(L"AFortPlayerController::Possess", VTable, PossessIndex, reinterpret_cast<void*>(&PossessHK));
            }
        }

        // Battle Royale's controller overrides it (1.7.2 0x441AD0: this class's, then the pawn leaves the aircraft if the
        // player is in it), so the loop above never reached it and nothing here ran on Battle Royale: not the hero's
        // attributes (#73), not the quickbar's activation (#82). Its classes get the same hook, which calls their own.
        UClass* AthenaClass = AFortPlayerControllerAthena::StaticClass();
        UObject* AthenaDefault = AthenaClass ? AthenaClass->GetDefaultObject(false) : nullptr;
        void** AthenaVTable = AthenaDefault ? *reinterpret_cast<void***>(AthenaDefault) : nullptr;
        void* const AthenaPossess = AthenaVTable ? AthenaVTable[PossessIndex] : nullptr;
        if (AthenaPossess && AthenaPossess != PlayerControllerPossess && AthenaPossess != reinterpret_cast<void*>(&PossessHK))
        {
            AthenaPossessOG = reinterpret_cast<decltype(AthenaPossessOG)>(AthenaPossess);
            for (TObjectIterator<UClass> It; It; ++It)
            {
                UClass* Class = *It;
                UObject* ClassDefault = Class->IsChildOf(AthenaClass) ? Class->GetDefaultObject(false) : nullptr;
                void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
                if (VTable && VTable[PossessIndex] == AthenaPossess)
                {
                    Hooks::SwapVTable(L"AFortPlayerControllerAthena::Possess", VTable, PossessIndex, reinterpret_cast<void*>(&PossessHK));
                }
            }
        }

        // 8.20 (CL-5625478) on, AFortPlayerControllerZone overrides it too (8.20 0x15A8C40, 8.40 0x1693940: this class's,
        // called directly, then its own part), so the loop above missed every Save the World controller and Possess's
        // Save the World part never ran there (#624: no quickbar layout for the client, so no hotbar). 8.40's Save the
        // World classes override Zone's again (0x1693330, which calls it directly). Each class below Zone with its own
        // gets the hook, which calls that class's. Up to 8.00 Zone keeps this class's and nothing changes.
        UClass* ZoneClass = AFortPlayerControllerZone::StaticClass();
        UObject* ZoneDefault = ZoneClass ? ZoneClass->GetDefaultObject(false) : nullptr;
        void** ZoneVTable = ZoneDefault ? *reinterpret_cast<void***>(ZoneDefault) : nullptr;
        if (ZoneVTable && ZoneVTable[PossessIndex] != PlayerControllerPossess && ZoneVTable[PossessIndex] != reinterpret_cast<void*>(&PossessHK))
        {
            for (TObjectIterator<UClass> It; It; ++It)
            {
                UClass* Class = *It;
                const bool bZoneClass = Class->IsChildOf(ZoneClass) && !(AthenaClass && Class->IsChildOf(AthenaClass));
                UObject* ClassDefault = bZoneClass ? Class->GetDefaultObject(false) : nullptr;
                void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
                void* const ClassPossess = VTable ? VTable[PossessIndex] : nullptr;
                if (ClassPossess && ClassPossess != PlayerControllerPossess && ClassPossess != reinterpret_cast<void*>(&PossessHK) && !ZonePossessOGs.Contains(VTable))
                {
                    ZonePossessOGs.Add(VTable, reinterpret_cast<FPossessFunction>(ClassPossess));
                    Hooks::SwapVTable(L"AFortPlayerControllerZone::Possess", VTable, PossessIndex, reinterpret_cast<void*>(&PossessHK));
                }
            }
        }
    }
    else
    {
        UE_LOG(LogFortPlayerController, Error, TEXT("Finder: AFortPlayerController::Possess slot not found"));
    }
    // 7.40 (CL-5046157) drops ActivateSlot and SwapQuickBarFocus with the server's quickbars (AFortQuickBars is client-only
    // there, the controller's ClientQuickBars): nothing to put back.
    if (UFunction* ActivateSlotFunction = FindStaticFunction_ActivateSlot(); ActivateSlotFunction && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        ActivateSlotFunction->SetNativeFunc(&execActivateSlot);
        UE_LOG(LogFortPlayerController, Log, TEXT("Hook AFortPlayerController::ActivateSlot: native"));
    }
    if (UFunction* GivePlayerAmmoFunction = StaticFunction_GivePlayerAmmo(); GivePlayerAmmoFunction && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        GivePlayerAmmoFunction->SetNativeFunc(&execGivePlayerAmmo);
        UE_LOG(LogFortPlayerController, Log, TEXT("Hook AFortPlayerController::GivePlayerAmmo: native"));
    }
    if (UFunction* DropSpecificFunction = FindStaticFunction_DropSpecificItem(); DropSpecificFunction && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        const uint8_t* DropCall = Finder::ImplementationCall(DropSpecificFunction);
        if (DropCall && !Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(DropCall), 1, 5)))
        {
            UE_LOG(LogFortPlayerController, Log, TEXT("Hook AFortPlayerController::DropSpecificItem: the build's own (not stripped)"));
        }
        else
        {
            DropSpecificFunction->SetNativeFunc(&execDropSpecificItem);
            UE_LOG(LogFortPlayerController, Log, TEXT("Hook AFortPlayerController::DropSpecificItem: native"));
        }
    }
    if (UFunction* TossSpecificFunction = FindStaticFunction_TossSpecificItem(); TossSpecificFunction && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        const uint8_t* TossCall = Finder::ImplementationCall(TossSpecificFunction);
        if (TossCall && !Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(TossCall), 1, 5)))
        {
            UE_LOG(LogFortPlayerController, Log, TEXT("Hook AFortPlayerController::TossSpecificItem: the build's own (not stripped)"));
        }
        else
        {
            TossSpecificFunction->SetNativeFunc(&execTossSpecificItem);
            UE_LOG(LogFortPlayerController, Log, TEXT("Hook AFortPlayerController::TossSpecificItem: native"));
        }
    }
    // DropAllItems (#633): only where its exec ends in a stub. 8.50's tail-jumps to the empty function (CL-6058028
    // 0x19572D0 -> jmp 0x1957382) instead of calling it, so the exec's jumps are read as well as its call.
    if (UFunction* DropAllFunction = FindStaticFunction_DropAllItems(); DropAllFunction && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        const uint8_t* DropAllCall = Finder::ImplementationCall(DropAllFunction);
        bool bStripped = DropAllCall && Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(DropAllCall), 1, 5));
        const uintptr_t Exec = reinterpret_cast<uintptr_t>(DropAllFunction->GetNativeFunc());
        const uintptr_t ExecEnd = !DropAllCall && Exec ? Finder::FunctionEnd(Exec) : 0;
        for (uintptr_t Site = Exec; ExecEnd && !bStripped && Site + 5 <= ExecEnd; ++Site)
        {
            const uintptr_t Target = *reinterpret_cast<const uint8_t*>(Site) == 0xE9 ? Finder::RelativeTarget(Site, 1, 5) : 0;
            bStripped = Target && (Target < Exec || Target >= ExecEnd) && Finder::IsStubFunction(Target);
        }
        // 16.00 (0x4E2FA7C) inlines the empty body: its exec only reads the parameters.
        bStripped = bStripped || Finder::ExecHasNoBody(DropAllFunction);
        if (bStripped)
        {
            DropAllFunction->SetNativeFunc(&execDropAllItems);
            UE_LOG(LogFortPlayerController, Log, TEXT("Hook AFortPlayerController::DropAllItems: native"));
        }
        else
        {
            UE_LOG(LogFortPlayerController, Log, TEXT("Hook AFortPlayerController::DropAllItems: the build's own (not stripped, or its end not read)"));
        }
    }
    // SwapQuickBarFocus is stripped only where its exec calls a stub (Cert's, 0xA313C0). Other builds keep their own
    // (3.3 0xED0250: QuickBars->SwapQuickBarFocus(InQuickBar, -1)), and 5.10 adds SlotOverride to it (5.30 0x11D3170,
    // 5.41 0x11E0640, 6.00 0x1230E00); those stay. Core's took their place too, and stepped only InQuickBar (#405).
    if (UFunction* SwapQuickBarFocusFunction = FindStaticFunction_SwapQuickBarFocus(); SwapQuickBarFocusFunction && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        const uint8_t* SwapCall = Finder::ImplementationCall(SwapQuickBarFocusFunction);
        if (SwapCall && !Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(SwapCall), 1, 5)))
        {
            UE_LOG(LogFortPlayerController, Log, TEXT("Hook AFortPlayerController::SwapQuickBarFocus: the build's own (not stripped)"));
        }
        else
        {
            SwapQuickBarFocusFunction->SetNativeFunc(&execSwapQuickBarFocus);
            UE_LOG(LogFortPlayerController, Log, TEXT("Hook AFortPlayerController::SwapQuickBarFocus: native"));
        }
    }

    if (Finder::ResolveInventoryOwnerLive(StaticFunction_ServerRemoveInventoryItem(), PlayerControllerDefault, Member_WorldInventory.GetOffsetChecked()))
    {
        const ptrdiff_t InterfaceOffset = Natives::AFortPlayerController_InventoryOwnerInterface;
        const int32_t RemoveIndex = Natives::IFortInventoryOwnerInterface_RemoveInventoryItemIndex;
        void* const PlayerControllerRemove = (*reinterpret_cast<void***>(reinterpret_cast<uint8_t*>(PlayerControllerDefault) + InterfaceOffset))[RemoveIndex];
        RemoveInventoryItemOG = reinterpret_cast<decltype(RemoveInventoryItemOG)>(PlayerControllerRemove);
        for (TObjectIterator<UClass> It; It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** InterfaceVTable = ClassDefault ? *reinterpret_cast<void***>(reinterpret_cast<uint8_t*>(ClassDefault) + InterfaceOffset) : nullptr;
            if (InterfaceVTable && InterfaceVTable[RemoveIndex] == PlayerControllerRemove)
            {
                Hooks::SwapVTable(L"AFortPlayerController::RemoveInventoryItem", InterfaceVTable, RemoveIndex, reinterpret_cast<void*>(&RemoveInventoryItemHK));
            }
        }

#if WITH_SERVER_CODE
        // UFortCreativeCostComponent::TakeWorldResourcesFromPlayer (10.40 0x14CD0E0, 12.50 0x1D5A420, 21.40 0x149A47430) takes
        // its cost from each of the player's resource stacks with RemoveFortItemFromPlayer(Item, Cost, true), a call of
        // the return-0 stub (12.50 0x1D5A615 -> 0x6879D0: "mov r9b, 1; mov rdx, rsi; mov rcx, r15; call"), so what
        // AFortPickupCreative::SetPickupTarget charges for a pickup was never taken. Only that one call, proven by its
        // bForceRemoval; a build without the UFunction or with another shape keeps its own.
        UFunction* const TakeWorldResourcesFromPlayer = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortCreativeCostComponent:TakeWorldResourcesFromPlayer");
        uint8_t* const TakeCall = TakeWorldResourcesFromPlayer ? Finder::ImplementationCall(TakeWorldResourcesFromPlayer) : nullptr;
        const uintptr_t Take = TakeCall ? Finder::RelativeTarget(reinterpret_cast<uintptr_t>(TakeCall), 1, 5) : 0;
        uint8_t* const RemoveCall = Take && !Finder::IsStubFunction(Take) && Finder::FunctionEnd(Take) ? Finder::StrippedCallIn(Take, &Finder::IsStubFunction) : nullptr;
        static constexpr uint8_t ForceRemoval[] = { 0x41, 0xB1, 0x01 };
        if (RemoveCall && std::search(RemoveCall - 16, RemoveCall, std::begin(ForceRemoval), std::end(ForceRemoval)) != RemoveCall)
        {
            Hooks::RedirectCall(L"UFortCreativeCostComponent::TakeWorldResourcesFromPlayer -> AFortPlayerController::RemoveFortItemFromPlayer", RemoveCall, reinterpret_cast<void*>(&RemoveFortItemFromPlayerHK));
            UE_LOG(LogFortPlayerController, Log, TEXT("Finder: UFortCreativeCostComponent::TakeWorldResourcesFromPlayer (0x%llX) charges with the stripped AFortPlayerController::RemoveFortItemFromPlayer at 0x%llX, restored"),
                Take - Finder::ImageBase(), reinterpret_cast<uintptr_t>(RemoveCall) - Finder::ImageBase());
        }
        // 16.00 on: UFortCreativeCostComponent::HookNatives.
        else if (TakeWorldResourcesFromPlayer && !Finder::HasColdPieces())
        {
            UE_LOG(LogFortPlayerController, Log, TEXT("Finder: UFortCreativeCostComponent::TakeWorldResourcesFromPlayer (0x%llX) has no stripped RemoveFortItemFromPlayer call, it keeps its own"), Take ? Take - Finder::ImageBase() : 0);
        }
#endif

        if (ResolveDurability())
        {
            const int32_t ModIndex = Natives::IFortInventoryOwnerInterface_ModDurabilityIndex;
            void* const PlayerControllerMod = (*reinterpret_cast<void***>(reinterpret_cast<uint8_t*>(PlayerControllerDefault) + InterfaceOffset))[ModIndex];
            ModDurabilityOG = reinterpret_cast<decltype(ModDurabilityOG)>(PlayerControllerMod);
            for (TObjectIterator<UClass> It; It; ++It)
            {
                UClass* Class = *It;
                UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
                void** InterfaceVTable = ClassDefault ? *reinterpret_cast<void***>(reinterpret_cast<uint8_t*>(ClassDefault) + InterfaceOffset) : nullptr;
                if (InterfaceVTable && InterfaceVTable[ModIndex] == PlayerControllerMod)
                {
                    Hooks::SwapVTable(L"AFortPlayerController::ModDurability", InterfaceVTable, ModIndex, reinterpret_cast<void*>(&ModDurabilityHK));
                }
            }
        }
    }

    // 1.10 disassembles a batch instead (ServerDisassembleInventoryItems, item GUIDs and counts), each item as before.
    UFunction* const SingleDisassembleFunction = FindStaticFunction_ServerDisassembleInventoryItem();
    UFunction* const DisassembleFunction = SingleDisassembleFunction ? SingleDisassembleFunction : FindStaticFunction_ServerDisassembleInventoryItems();
    void* const DisassembleHook = SingleDisassembleFunction ? reinterpret_cast<void*>(&ServerDisassembleInventoryItem_ImplementationHK) : reinterpret_cast<void*>(&ServerDisassembleInventoryItems_ImplementationHK);
    if (!DisassembleFunction)
    {
        UE_LOG(LogFortPlayerController, Error, TEXT("AFortPlayerController: no ServerDisassembleInventoryItem(s) in this build, nothing can be disassembled"));
    }
    else if (const int32_t DisassembleIndex = Finder::ImplementationIndex(DisassembleFunction);
        PlayerControllerVTable && DisassembleIndex >= 0 && Finder::ResolveDisassemblyLive(DisassembleFunction, PlayerControllerDefault))
    {
        void* const PlayerControllerDisassemble = PlayerControllerVTable[DisassembleIndex];
        for (TObjectIterator<UClass> It; It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && VTable[DisassembleIndex] == PlayerControllerDisassemble)
            {
                Hooks::SwapVTable(SingleDisassembleFunction ? L"AFortPlayerController::ServerDisassembleInventoryItem_Implementation" : L"AFortPlayerController::ServerDisassembleInventoryItems_Implementation", VTable, DisassembleIndex, DisassembleHook);
            }
        }
    }

    if (const int32_t StateValueIndex = Finder::ImplementationIndex(StaticFunction_ServerRemoveInventoryStateValue()); PlayerControllerVTable && StateValueIndex >= 0)
    {
        void* const PlayerControllerRemoveStateValue = PlayerControllerVTable[StateValueIndex];
        ServerRemoveInventoryStateValue_ImplementationOG = reinterpret_cast<decltype(ServerRemoveInventoryStateValue_ImplementationOG)>(PlayerControllerRemoveStateValue);
        for (TObjectIterator<UClass> It; It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && VTable[StateValueIndex] == PlayerControllerRemoveStateValue)
            {
                Hooks::SwapVTable(L"AFortPlayerController::ServerRemoveInventoryStateValue_Implementation", VTable, StateValueIndex, reinterpret_cast<void*>(&ServerRemoveInventoryStateValue_ImplementationHK));
            }
        }
    }
    else
    {
        UE_LOG(LogFortPlayerController, Error, TEXT("Finder: AFortPlayerController::ServerRemoveInventoryStateValue_Implementation slot not found"));
    }

    if (const int32_t CheatIndex = Finder::ImplementationIndex(StaticFunction_ServerCheat());
        PlayerControllerVTable && CheatIndex >= 0 && Finder::ResolvePlayerControllerConsoleCommand(reinterpret_cast<uintptr_t>(PlayerControllerVTable[CheatIndex])))
    {
        void* const PlayerControllerCheat = PlayerControllerVTable[CheatIndex];
        for (TObjectIterator<UClass> It; It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && VTable[CheatIndex] == PlayerControllerCheat)
            {
                Hooks::SwapVTable(L"AFortPlayerController::ServerCheat_Implementation", VTable, CheatIndex, reinterpret_cast<void*>(&ServerCheat_ImplementationHK));
            }
        }
    }
    else
    {
        UE_LOG(LogFortPlayerController, Error, TEXT("Finder: AFortPlayerController::ServerCheat_Implementation slot not found"));
    }

    UFunction* const AttemptDrop = FindStaticFunction_ServerSpawnInventoryDrop() ? nullptr : StaticFunction_ServerAttemptInventoryDrop();
    void* const DropImplementation = AttemptDrop && AttemptDrop->FindPropertyByName(FName(L"bTrash", FNAME_Find)) ? reinterpret_cast<void*>(&ServerAttemptInventoryDrop_ImplementationHK)
        : reinterpret_cast<void*>(&ServerSpawnInventoryDrop_ImplementationHK);
    struct FInventoryImplementation
    {
        UFunction* Function;
        void* Implementation;
        const wchar_t* Name;
    };
    for (const auto& [Function, Implementation, Name] : {
             FInventoryImplementation{ StaticFunction_ServerExecuteInventoryItem(), reinterpret_cast<void*>(&ServerExecuteInventoryItem_ImplementationHK), L"AFortPlayerController::ServerExecuteInventoryItem_Implementation" },
             FInventoryImplementation{ FindStaticFunction_ServerSpawnInventoryDrop() ? StaticFunction_ServerSpawnInventoryDrop() : StaticFunction_ServerAttemptInventoryDrop(), DropImplementation, L"AFortPlayerController::ServerSpawnInventoryDrop_Implementation" },
             FInventoryImplementation{ StaticFunction_ServerSpotActor(), reinterpret_cast<void*>(&ServerSpotActor_ImplementationHK), L"AFortPlayerController::ServerSpotActor_Implementation" },
         })
    {
        const int32_t Index = Finder::ImplementationIndex(Function);
        if (Index < 0)
        {
            UE_LOG(LogFortPlayerController, Error, TEXT("Finder: %s slot not found"), Name);
            continue;
        }

        for (TObjectIterator<UClass> It; It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && VTable[Index] == Natives::SharedEmptyFunction)
            {
                Hooks::SwapVTable(Name, VTable, Index, Implementation);
            }
        }
    }

    // ServerDropAllItems (#297): only where the build has the RPC and its body is the shared empty function (4.1's slot
    // 0x1A7 in every controller class) or, from 7.40, only asks for the item's tag.
    if (UFunction* DropAllFunction = FindStaticFunction_ServerDropAllItems())
    {
        const int32_t DropAllIndex = Finder::ImplementationIndex(DropAllFunction);
        int32_t Swapped = 0;
        for (TObjectIterator<UClass> It; DropAllIndex >= 0 && It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && (VTable[DropAllIndex] == Natives::SharedEmptyFunction || Finder::IsStrippedServerDropAllItems(reinterpret_cast<uintptr_t>(VTable[DropAllIndex]))))
            {
                Hooks::SwapVTable(L"AFortPlayerController::ServerDropAllItems_Implementation", VTable, DropAllIndex, reinterpret_cast<void*>(&ServerDropAllItems_ImplementationHK));
                ++Swapped;
            }
        }
        if (DropAllIndex < 0)
        {
            UE_LOG(LogFortPlayerController, Error, TEXT("Finder: AFortPlayerController::ServerDropAllItems_Implementation slot not found"));
        }
        else if (Swapped == 0)
        {
            UE_LOG(LogFortPlayerController, Log, TEXT("Finder: AFortPlayerController::ServerDropAllItems_Implementation (slot 0x%X) is native in this build"), DropAllIndex);
        }
    }

    // The gadget's own drop, for one that comes without a pickup's interact (8.50 Endgame: the villain promoted to Thanos).
    if (UFortGadgetItemDefinition::HasDropAllOnEquip())
    {
        if (uint8_t* const Site = Finder::GadgetDropAllItemsCall(UFortGadgetItemDefinition::DropAllOnEquipOffset(), UFortGadgetItemDefinition::DropAllOnEquipMask()))
        {
            Hooks::RedirectCall(L"UFortGadgetItemDefinition::ApplyGadgetData -> AFortPlayerController::DropAllItems", Site, reinterpret_cast<void*>(&ApplyGadgetDataDropAllItemsCall));
        }
        else
        {
            UE_LOG(LogFortPlayerController, Log, TEXT("Finder: UFortGadgetItemDefinition::ApplyGadgetData has no stripped DropAllItems call"));
        }
    }

    // ServerCombineInventoryItems: only where the build has the RPC (5.10 on) and its body is the shared empty function
    // (7.30's slot 0x208 in every controller class).
    if (UFunction* CombineFunction = FindStaticFunction_ServerCombineInventoryItems())
    {
        const int32_t CombineIndex = Finder::ImplementationIndex(CombineFunction);
        int32_t Swapped = 0;
        for (TObjectIterator<UClass> It; CombineIndex >= 0 && It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && VTable[CombineIndex] == Natives::SharedEmptyFunction)
            {
                Swapped += Hooks::SwapVTable(L"AFortPlayerController::ServerCombineInventoryItems_Implementation", VTable, CombineIndex, reinterpret_cast<void*>(&ServerCombineInventoryItems_ImplementationHK)) ? 1 : 0;
            }
        }
        if (CombineIndex < 0)
        {
            UE_LOG(LogFortPlayerController, Error, TEXT("Finder: AFortPlayerController::ServerCombineInventoryItems_Implementation slot not found"));
        }
        else if (Swapped == 0)
        {
            UE_LOG(LogFortPlayerController, Log, TEXT("Finder: AFortPlayerController::ServerCombineInventoryItems_Implementation (slot 0x%X) is native in this build"), CombineIndex);
        }
        else
        {
            UE_LOG(LogFortPlayerController, Log, TEXT("Finder: AFortPlayerController::ServerCombineInventoryItems_Implementation (slot 0x%X) is stripped, restored in %d controller classes"), CombineIndex, Swapped);
        }
    }

#if WITH_SERVER_CODE
    // MarkCollectionItemSeen, where the build's fish have a collection.
    if (UFunction* const MarkSeenFunction = UFortControllerComponent_Collections::ReportsCatches() ? FindStaticFunction_MarkCollectionItemSeen() : nullptr)
    {
        const int32_t MarkSeenIndex = Finder::ImplementationIndex(MarkSeenFunction);
        int32_t Swapped = 0;
        for (TObjectIterator<UClass> It; MarkSeenIndex >= 0 && It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && VTable[MarkSeenIndex] == Natives::SharedEmptyFunction)
            {
                Swapped += Hooks::SwapVTable(L"AFortPlayerController::MarkCollectionItemSeen_Implementation", VTable, MarkSeenIndex, reinterpret_cast<void*>(&MarkCollectionItemSeen_ImplementationHK)) ? 1 : 0;
            }
        }
        UE_LOG(LogFortPlayerController, Log, TEXT("Finder: AFortPlayerController::MarkCollectionItemSeen_Implementation (slot 0x%X) restored in %d controller classes"), MarkSeenIndex, Swapped);
    }
#endif

    // Leave Match and Return To Lobby send ServerReturnToMainMenu, and the client waits for the ClientReturnToMainMenu it
    // answers with. 1.8's Battle Royale controller overrides it with the empty stub (1.8 0x4070898 slot 0x230, where 1.7.2's
    // has this class's 0x827A10), so the client got no answer and gave up only after its 30 s timeout (#79). Those classes
    // get this class's, which answers.
    if (const int32_t ReturnIndex = Finder::ImplementationIndex(StaticFunction_ServerReturnToMainMenu());
        PlayerControllerVTable && ReturnIndex >= 0 && PlayerControllerVTable[ReturnIndex] != Natives::SharedEmptyFunction)
    {
        for (TObjectIterator<UClass> It; It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && VTable[ReturnIndex] == Natives::SharedEmptyFunction)
            {
                Hooks::SwapVTable(L"AFortPlayerController::ServerReturnToMainMenu_Implementation", VTable, ReturnIndex, PlayerControllerVTable[ReturnIndex]);
            }
        }
    }
    else
    {
        UE_LOG(LogFortPlayerController, Error, TEXT("Finder: AFortPlayerController::ServerReturnToMainMenu_Implementation slot not found"));
    }

    HookBuildingVTables();
    HookEmoteVTables();
    HookSprayVTables();
    HookToyNatives();
    HookClientPawnRotationNatives();
    HookPersonalVehicleVTables();
    HookQuickBarRecordVTables();
}

int32_t AFortPlayerController::GetItemQuantity(const UFortItemDefinition* ItemDefinition)
{
    AFortInventory* Inventory = WorldInventory;
    return Inventory && ItemDefinition ? Inventory->GetItemQuantity(ItemDefinition) : 0;
}

ptrdiff_t AFortPlayerController::CriticalMatchBonusOffset()
{
    return Member_bShouldReceiveCriticalMatchBonus.GetOffsetChecked();
}

ptrdiff_t AFortPlayerController::QuickBarsOffset()
{
    // -1 from 7.40, which has no server quickbars.
    return Member_QuickBars.IsAvailable() ? Member_QuickBars.GetOffsetChecked() : -1;
}

bool AFortPlayerController::HasServerModDurability()
{
    static const bool bHasServerModDurability = FindStaticFunction_ServerModDurability() != nullptr;
    return bHasServerModDurability;
}

bool AFortPlayerController::ResolveDurability()
{
    // Null from 8.00 on, which drops the RPC; the weapon's wear still goes through the interface.
    return Finder::ResolveDurabilityLive(FindStaticFunction_ServerModDurability(), StaticClass()->GetDefaultObject(false), FFortItemEntry::DurabilityOffset(),
        AFortWeapon::PendingDestroyDueToDurabilityOffset(), AFortWeapon::PendingDestroyDueToDurabilityMask(), AFortWeapon::ItemEntryGuidOffset());
}

// The game's own: its exec (6.00 0x1524540) calls the virtual (vtable +0x1948) that the native stat event senders call
// with ESubGame::Invalid (dl 2), which in Battle Royale gives the Athena quest manager. Builds without the function (or
// the enum) get the player info's, the current sub game's being Battle Royale's when this server runs it.
UFortQuestManager* AFortPlayerController::GetQuestManager(ESubGame SubGame) const
{
    const uint8_t SubGameValue = static_cast<uint8_t>(SubGame);
    if (UFunction* Function = SubGameValue != Reflection::InvalidEnumValue ? FindStaticFunction_GetQuestManager() : nullptr)
    {
        Reflection::FParams Params(Function);
        if (Params.Has(L"SubGame") && Params.Set(L"SubGame", SubGameValue) && Params.Call(const_cast<AFortPlayerController*>(this)))
        {
            return Params.Take<UFortQuestManager*>(L"ReturnValue");
        }
    }

    UFortRegisteredPlayerInfo* PlayerInfo = MyPlayerInfo;
    if (!PlayerInfo)
    {
        return nullptr;
    }
    const bool bAthena = SubGameValue == Reflection::InvalidEnumValue || SubGameValue == static_cast<uint8_t>(ESubGame::GetInvalid())
        ? Configuration::Get().IsBattleRoyale() : SubGameValue == static_cast<uint8_t>(ESubGame::GetAthena());
    UFortQuestManager* AthenaQuestManager = bAthena ? PlayerInfo->GetAthenaQuestManager() : nullptr;
    return AthenaQuestManager ? AthenaQuestManager : PlayerInfo->GetCampaignQuestManager();
}

UFortMinigameManager* AFortPlayerController::GetMinigameManager(ESubGame SubGame) const
{
    // 10.40 slot 0x365 (0x19A3050): MyPlayerInfo's MinigameManagers entry for the sub game (Invalid: the current one).
    const uint8_t SubGameValue = static_cast<uint8_t>(SubGame);
    UFunction* const Function = SubGameValue != Reflection::InvalidEnumValue ? FindStaticFunction_GetMinigameManager() : nullptr;
    if (!Function)
    {
        return nullptr;
    }
    Reflection::FParams Params(Function);
    if (!Params.Set(L"SubGame", SubGameValue) || !Params.Call(const_cast<AFortPlayerController*>(this)))
    {
        return nullptr;
    }
    return Params.Take<UFortMinigameManager*>(L"ReturnValue");
}

UFortSchematicItem* AFortPlayerController::GetSchematicForItem(const UFortItemDefinition* ItemDefinition)
{
    if (!Natives::AFortPlayerController_GetSchematicForItem && !Finder::ResolveCraftingLive())
    {
        return nullptr;
    }
    return Natives::AFortPlayerController_GetSchematicForItem(this, ItemDefinition);
}

void AFortPlayerController::ActivateSlot(EFortQuickBars InQuickBar, int32_t Slot, float ActivateDelay, bool bUpdatePreviousFocusedSlot, bool bForceExecution)
{
    if (AFortQuickBars* Bars = QuickBars)
    {
        Bars->ServerActivateSlotInternal(InQuickBar, Slot, ActivateDelay, bUpdatePreviousFocusedSlot, bForceExecution);
    }
}

DEFINE_FUNCTION(AFortPlayerController::execActivateSlot)
{
    P_GET_PROPERTY(UByteProperty, Z_Param_InQuickBar);
    P_GET_PROPERTY(UIntProperty, Z_Param_Slot);
    P_GET_PROPERTY(UFloatProperty, Z_Param_ActivateDelay);
    P_GET_UBOOL(Z_Param_bUpdatePreviousFocusedSlot);
    // 7.20 and 7.30 add bForceExecution (7.20 exec 0x174D210 steps all five and passes it to 0x1397820, which hands
    // everything to the quickbars' ServerActivateSlotInternal). Left unread, P_FINISH skips its one-byte literal and
    // the caller's script resumes on EX_EndFunctionParms, whose handler (0x1AFB460) only steps Code back: the server's
    // game thread spun there forever. Mission_FarmsteadFort's Delay(5) resume calls ActivateSlot, so the STW
    // tutorial froze 5 s after the intro (#439, #511).
    static UFunction* const Function = StaticFunction_ActivateSlot();
    static const bool bHasForceExecution = Function && Function->FindPropertyByName(FName(L"bForceExecution", FNAME_Find));
    uint32_t Z_Param_bForceExecution = 0;
    if (bHasForceExecution)
    {
        P_STACK.StepCompiledIn<UBoolProperty>(&Z_Param_bForceExecution);
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerController*>(Context)->ActivateSlot(EFortQuickBars{ Z_Param_InQuickBar }, Z_Param_Slot, Z_Param_ActivateDelay, Z_Param_bUpdatePreviousFocusedSlot, !!Z_Param_bForceExecution);
    P_NATIVE_END;
}

void AFortPlayerController::GivePlayerAmmo(int32_t AmmoCount)
{
#if WITH_SERVER_CODE
    AFortPawn* Pawn = MyFortPawn;
    AFortWeapon* Weapon = Role == ROLE_Authority && Pawn ? static_cast<AFortWeapon*>(Pawn->CurrentWeapon) : nullptr;
    if (!Weapon || AmmoCount <= 0)
    {
        return;
    }

    const int32_t BulletsPerClip = Weapon->GetBulletsPerClip();
    const int32_t Refunded = FMath::Min(AmmoCount, BulletsPerClip - static_cast<int32_t>(Weapon->AmmoCount));
    if (Refunded > 0)
    {
        Weapon->ModAmmo(Refunded);
    }
#endif
}

DEFINE_FUNCTION(AFortPlayerController::execGivePlayerAmmo)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_AmmoCount);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerController*>(Context)->GivePlayerAmmo(Z_Param_AmmoCount);
    P_NATIVE_END;
}

void AFortPlayerController::SwapQuickBarFocus(EFortQuickBars InQuickBar, int32_t SlotOverride, bool bForceExecution)
{
#if WITH_SERVER_CODE
    AFortQuickBars* Bars = QuickBars;
    if (Bars && Bars->GetCurrentQuickBar() != InQuickBar)
    {
        Bars->SwapQuickBarFocus(InQuickBar, SlotOverride, bForceExecution);
    }
#endif
}

void AFortPlayerController::ClientConfirmTargetData(uint16_t UniqueId, bool bSuccess, const TArray<uint8_t>& HitReplaces)
{
    // No thunk for this client RPC is left (11.11 CL-10082788: nothing reads its name global, 0x67F9480).
    Reflection::FParams Params(StaticFunction_ClientConfirmTargetData(), true);
    Params.Set(L"UniqueId", UniqueId);
    Params.Set(L"bSuccess", bSuccess);
    Params.Set(L"HitReplaces", HitReplaces);
    Params.Call(this);
}

void AFortPlayerController::ClientReportDamagedResourceBuilding(ABuildingSMActor* BuildingSMActor, EFortResourceType PotentialResourceType, int32_t PotentialResourceCount, bool bDestroyed, bool bJustHitWeakspot)
{
    // 1.2 has no thunk for this client RPC left; send it through ProcessEvent.
    Reflection::FParams Params(StaticFunction_ClientReportDamagedResourceBuilding());
    Params.Set(L"BuildingSMActor", BuildingSMActor);
    Params.Set(L"PotentialResourceType", static_cast<uint8_t>(PotentialResourceType));
    Params.Set(L"PotentialResourceCount", PotentialResourceCount);
    Params.Set(L"bDestroyed", bDestroyed);
    Params.Set(L"bJustHitWeakspot", bJustHitWeakspot);
    Params.Call(this);
}

void AFortPlayerController::ClientReportGotResourceFromVehicle(AActor* Vehicle, int32_t ResourceCount)
{
    if (!FindStaticFunction_ClientReportGotResourceFromVehicle())
    {
        return;
    }
    Reflection::FParams Params(FindStaticFunction_ClientReportGotResourceFromVehicle());
    Params.Set(L"Vehicle", Vehicle);
    Params.Set(L"ResourceCount", ResourceCount);
    Params.Call(this);
}

void AFortPlayerController::ClientExecuteInventoryItem(FGuid ItemGuid, float Delay, bool bForceExecute, bool bActivateSlotAfterSettingFocused)
{
    Reflection::FParams Params(StaticFunction_ClientExecuteInventoryItem());
    Params.Set(L"ItemGuid", ItemGuid);
    Params.Set(L"Delay", Delay);
    Params.Set(L"bForceExecute", bForceExecute);
    // 3.5 adds it.
    if (Params.Has(L"bActivateSlotAfterSettingFocused"))
    {
        Params.Set(L"bActivateSlotAfterSettingFocused", bActivateSlotAfterSettingFocused);
    }
    Params.Call(this);
}

void AFortPlayerController::ClientEquipItem(const FGuid& ItemGuid, bool bForceExecution)
{
    Reflection::FParams Params(StaticFunction_ClientEquipItem());
    Params.Set(L"ItemGuid", ItemGuid);
    Params.Set(L"bForceExecution", bForceExecution);
    Params.Call(this);
}

DEFINE_FUNCTION(AFortPlayerController::execDropSpecificItem)
{
    P_GET_OBJECT(UFortItemDefinition, Z_Param_DropItemDef);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerController*>(Context)->DropSpecificItem(Z_Param_DropItemDef);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortPlayerController::execTossSpecificItem)
{
    P_GET_OBJECT(UFortItemDefinition, Z_Param_DropItemDef);
    P_GET_STRUCT(FFortPickupTossOverrideData, Z_Param_TossOverrideData);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerController*>(Context)->TossSpecificItem(Z_Param_DropItemDef, Z_Param_TossOverrideData);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortPlayerController::execDropAllItems)
{
    static const bool bHasIgnoreBuildingMaterials = StaticFunction_DropAllItems()->FindPropertyByName(FName(L"bIgnoreBuildingMaterials", FNAME_Find)) != nullptr;
    // 11.20 (CL-10297577 0x21D4640) adds a second item to keep and whether the items drop as pickups.
    static const bool bHasAdditionalIgnore = StaticFunction_DropAllItems()->FindPropertyByName(FName(L"AdditionalIgnoreItemDef", FNAME_Find)) != nullptr;
    static const bool bHasSpawnPickups = StaticFunction_DropAllItems()->FindPropertyByName(FName(L"bSpawnPickups", FNAME_Find)) != nullptr;
    P_GET_OBJECT(UFortItemDefinition, Z_Param_IgnoreItemDef);
    const UFortItemDefinition* Z_Param_AdditionalIgnoreItemDef = nullptr;
    if (bHasAdditionalIgnore)
    {
        P_GET_OBJECT(UFortItemDefinition, Z_Param_AdditionalIgnoreItemDefParam);
        Z_Param_AdditionalIgnoreItemDef = Z_Param_AdditionalIgnoreItemDefParam;
    }
    bool Z_Param_bIgnoreBuildingMaterials = false;
    if (bHasIgnoreBuildingMaterials)
    {
        P_GET_UBOOL(Z_Param_bIgnoreBuildingMaterialsParam);
        Z_Param_bIgnoreBuildingMaterials = Z_Param_bIgnoreBuildingMaterialsParam;
    }
    bool Z_Param_bSpawnPickups = true;
    if (bHasSpawnPickups)
    {
        P_GET_UBOOL(Z_Param_bSpawnPickupsParam);
        Z_Param_bSpawnPickups = Z_Param_bSpawnPickupsParam;
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerController*>(Context)->DropAllItems(Z_Param_IgnoreItemDef, Z_Param_AdditionalIgnoreItemDef, Z_Param_bIgnoreBuildingMaterials, Z_Param_bSpawnPickups);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortPlayerController::execSwapQuickBarFocus)
{
    P_GET_PROPERTY(UByteProperty, Z_Param_InQuickBar);
    // Where the function takes SlotOverride (5.10), it's stepped as well: a native that leaves an argument unread
    // leaves the caller's script inside it. BP_PlayerSpawnTeleportPad's TeleportAllPlayers passes (Primary, -1) at the
    // end-of-zone teleport, and the -1's bytes then ran as script ("Unknown code token" is fatal), #405.
    // 6.21 adds bForceExecution (its exec, 0x15D6F20, steps all three).
    static UFunction* const Function = StaticFunction_SwapQuickBarFocus();
    static const bool bHasSlotOverride = Function && Function->FindPropertyByName(FName(L"SlotOverride", FNAME_Find));
    static const bool bHasForceExecution = Function && Function->FindPropertyByName(FName(L"bForceExecution", FNAME_Find));
    int32_t Z_Param_SlotOverride = -1;
    if (bHasSlotOverride)
    {
        P_STACK.StepCompiledIn<UIntProperty>(&Z_Param_SlotOverride);
    }
    uint32_t Z_Param_bForceExecution = 0;
    if (bHasForceExecution)
    {
        P_STACK.StepCompiledIn<UBoolProperty>(&Z_Param_bForceExecution);
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerController*>(Context)->SwapQuickBarFocus(EFortQuickBars{ Z_Param_InQuickBar }, Z_Param_SlotOverride, !!Z_Param_bForceExecution);
    P_NATIVE_END;
}

void AFortPlayerController::Cheat(const FString& Msg)
{
    // The native Cheat (Cert 0x740C20, 1.2 0x140737A00, 1.7.2 0x7F7C40) sends the command through the matchmaking lobby
    // beacon whenever the client still has one (UFortGameInstance::Matchmaking->LobbyBeaconClient), which a Save the
    // World player keeps for the whole match. The server's ALobbyBeaconClient::ServerCheat_Implementation is empty in
    // these builds, so every "cheat" was dropped without a word (#75). It goes to this controller's ServerCheat instead.
    //
    // "fly 3000" (#129): this game predicts the pawn's movement, so it moves at the speed the server will. Nothing the
    // server could replicate holds the speed, so the speed this player sends waits here for the server's ClientCheatFly
    // or ClientCheatGhost (UFortCheatManager::OnCheatMovement). The server refuses a speed for another player
    // ("/Name/"), so none is kept for one.
    //
    // "disguiseview" (#137) is how this player sees their own disguise, which only their game knows: it stays here. So do
    // "togglebloom" and "togglerecoil" (#152), the spread and recoil of this player's shots, which only their game
    // simulates, and "copytargetpath" (#152), which puts what they look at on their clipboard.
    if (UFortCheatManager::RunDisguiseViewCommand(this, Msg) || UFortCheatManager::RunClientCheatCommand(this, Msg))
    {
        return;
    }
    // "buildwith" (#155) sets the material and level this player's build tool places, which only their game knows: it runs
    // here as well as on the server, which answers.
    UFortCheatManager::RunClientBuildWith(this, Msg);
    FString Command;
    FString TargetName;
    FString MovementCommand;
    FString MovementError;
    float MoveSpeed = 0.0f;
    const bool bTargeted = UFortCheatManager::SplitCheatTarget(Msg, Command, TargetName);
    if (UFortCheatManager::ParseCheatMovement(bTargeted ? Command : Msg, MovementCommand, MoveSpeed, MovementError))
    {
        UFortCheatManager::CheatMoveSpeed = bTargeted || !MovementError.IsEmpty() ? 0.0f : MoveSpeed;
    }
    ServerCheat(Msg);
}

DEFINE_FUNCTION(AFortPlayerController::execCheat)
{
    P_GET_PROPERTY(UStrProperty, Z_Param_Msg);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerController*>(Context)->Cheat(Z_Param_Msg);
    P_NATIVE_END;
}

void AFortPlayerController::ServerCheat(const FString& Msg)
{
    Reflection::FParams Params(StaticFunction_ServerCheat());
    Params.Set(L"Msg", Msg);
    Params.Call(this);
}

void AFortPlayerController::ServerCheat_Implementation(const FString& Msg)
{
#if WITH_SERVER_CODE
    // Who may cheat is the backend's (CoreV2 #138): its admin panel lets every player, only the accounts it lists, or
    // nobody. It is asked for the player who typed the command, so "<command> /Name/" on another player needs the one
    // who typed it to be allowed. A player who may not is told so and nothing runs, Core's own commands included. A
    // backend from before it (404) leaves cheats on for every player, as they were.
    if (bCheatPermissionsUnsupported)
    {
        RunServerCheat(Msg);
        return;
    }
    APlayerState* const State = PlayerState;
    FString AccountId = State ? State->UniqueId.ToString() : FString();
    if (!BackendRequest::IsAccountId(AccountId))
    {
        AccountId = FString();
    }
    const FString DisplayName = State ? State->GetPlayerName() : FString();
    const FString Key = AccountId.IsEmpty() ? (TEXT("name:") + DisplayName).ToLower() : AccountId;

    FCheatPermission& Permission = CheatPermissions.FindOrAdd(Key);
    if (Permission.bKnown && !Permission.bAsking && FPlatformTime::Seconds() < Permission.Expires)
    {
        if (!Permission.bAllowed)
        {
            UE_LOG(LogFort, Log, TEXT("ServerCheat: %s may not cheat, \"%s\" not run"), *GetNameSafe(this), *Msg);
            ClientMessage(CheatsRefused(Permission.Mode));
            return;
        }
        RunServerCheat(Msg);
        return;
    }
    if (Permission.Waiting.Num() >= MaxWaitingCheats)
    {
        ClientMessage(FString(L"Still asking the backend whether you may cheat: try again in a moment"));
        return;
    }
    Permission.Waiting.Add(TPair<TWeakObjectPtr<AFortPlayerController>, FString>{ TWeakObjectPtr<AFortPlayerController>(this), Msg });
    if (!Permission.bAsking)
    {
        AskCheatPermission(Key, AccountId, DisplayName);
    }
#endif
}

void AFortPlayerController::RunServerCheat(const FString& Msg)
{
#if WITH_SERVER_CODE
    // Cheats are on for every player the backend allows (#65, #69, #138); a controller that came another way gets its
    // cheat manager here.
    if (!CheatManager)
    {
        AddCheats(true);
    }
    UE_LOG(LogFort, Log, TEXT("ServerCheat: %s runs \"%s\" (cheat manager %s)"), *GetNameSafe(this), *Msg, *GetNameSafe(static_cast<UObject*>(CheatManager)));

    // "<command> /Name/" runs the command as another player (#122): their controller's cheat manager runs it, so it gives
    // them the items, moves their pawn, and so on. The token comes off before the command parses its arguments.
    FString Command = Msg;
    FString TargetName;
    AFortPlayerController* Runner = this;
    if (UFortCheatManager::SplitCheatTarget(Msg, Command, TargetName))
    {
        FString Error;
        Runner = UFortCheatManager::FindCheatTarget(this, TargetName, Error);
        if (!Runner)
        {
            ClientMessage(Error);
            return;
        }
        if (!Runner->CheatManager)
        {
            Runner->AddCheats(true);
        }
    }

    // Core's own commands, which no exec function of these builds has, run on the player they run on:
    // "spawnactor <class or path> [scale | x y z]" (#132; or "spawn", #863) spawns an actor in front of them at a scale,
    // "spawnbot [count]" (or "bot") spawns the match's Phoebe bots around them (11.00+), "spawnai <number or name>"
    // (#1238) spawns a henchman, boss or other AI where they look (12.00+), "skin <HID or CID>"
    // (or "hero"; #134, #136) gives them a hero's look, "disguise <class> [scale]" and "undisguise" (#134, #136) turn them
    // into a prop or a pawn, "tpactor <class, name or path> [n]" (#146) puts them on top of the nearest actor that matches,
    // "tvvideo <id | reset>" (#1226) gives the Creative TV they look at a video ID longer than its option takes,
    // "nocooldown [on | off]" (#148; also for the game's ToggleNoCoolDown, which sets a flag nothing reads) ends their
    // ability and gadget cooldowns, "infinitemag [on | off]" (#149) keeps their magazine full, "infiniteammo [on | off]"
    // (#155; also for the game's ToggleInfiniteAmmo, whose flag it sets and answers for) keeps their reserve from running
    // out, "infiniteconsumables [on | off]" (#155; or "toggleinfiniteconsumables") keeps their consumables from being
    // used up, "sethealth", "setshield", "setmaxshield", "clearequippeditem", "setscale" and "progressquest" (#155, from
    // PongooDev/Core) set their health, shield and size, take away the item they hold and move a quest on, "repair
    // [all]" (#150) restores their weapon's durability, "firerate <multiplier | reset>"
    // (#150) changes how fast their guns fire, "weapondamage <multiplier | reset>" (#152) how much damage their weapons
    // do, "dance [EID]" (#152) plays an emote, "maxhealth <value | reset>" (or "setmaxhealth") and "speed <multiplier |
    // reset>" (#155) change their maximum health and how fast they move, "teleportto <player>" and "bring <player | all>"
    // (#155) move them to another player or another player to them, and "possessplayer <player>" and "unpossess" (#155)
    // have them play another player's pawn while that player watches. Core also takes over two of the game's cheats that
    // answer nothing (#155): "sethealthpercent", which says what it set and takes a percent too, and
    // "toggleinfinitedurability", whose answer only reached the server's console, and "unlimitedhealth" (or
    // "toggleunlimitedhealth"), which the game's flips without a word, and "buildwith", whose material and level never
    // reached the pieces (its client runs it too) and which answered nothing, and "switchteam [team]" (#1279), whose
    // exec has no parameter. "showenemies [on | off]" (#1279) marks the living enemies for them alone (12.00+).
    // "infinitegas [on | off]" (#1293) keeps the vehicle they are in from using fuel.
    // "spawnbosses" (#1293) puts the season's bosses at their own places (12.00+).
    // "killscore <kills>" (or "setkillscore"; Core-Backend #145) sets their kill count, for trying what reads it.
    // "stoptimer [on | off]" and "resumetimer" (#186) stop and resume Save the World's mission timer, for every player
    // in the world.
    using FCoreCommand = void (UFortCheatManager::*)(const FString&);
    static constexpr TPair<const wchar_t*, FCoreCommand> CoreCommands[] = {
        { L"spawnactor", &UFortCheatManager::SpawnActor },
        { L"spawn", &UFortCheatManager::SpawnActor },
        { L"spawnbot", &UFortCheatManager::SpawnBot },
        { L"bot", &UFortCheatManager::SpawnBot },
        { L"spawnai", &UFortCheatManager::SpawnAI },
        { L"spawnbosses", &UFortCheatManager::SpawnBosses },
        { L"fiendsenses", &UFortCheatManager::FiendSenses },
        { L"tpactor", &UFortCheatManager::TpActor },
        { L"tvvideo", &UFortCheatManager::TvVideo },
        { L"nocooldown", &UFortCheatManager::NoCooldown },
        { L"togglenocooldown", &UFortCheatManager::NoCooldown },
        { L"stoptimer", &UFortCheatManager::StopTimer },
        { L"resumetimer", &UFortCheatManager::ResumeTimer },
        { L"infinitemag", &UFortCheatManager::InfiniteMag },
        { L"infiniteammo", &UFortCheatManager::InfiniteAmmo },
        { L"toggleinfiniteammo", &UFortCheatManager::InfiniteAmmo },
        { L"infiniteconsumables", &UFortCheatManager::InfiniteConsumables },
        { L"toggleinfiniteconsumables", &UFortCheatManager::InfiniteConsumables },
        { L"sethealth", &UFortCheatManager::SetHealth },
        { L"setshield", &UFortCheatManager::SetShield },
        { L"setmaxshield", &UFortCheatManager::SetMaxShield },
        { L"clearequippeditem", &UFortCheatManager::ClearEquippedItem },
        { L"giveitem", &UFortCheatManager::GiveItem },
        { L"give", &UFortCheatManager::GiveItem },
        { L"spawnpickup", &UFortCheatManager::SpawnPickup },
        { L"forcedrop", &UFortCheatManager::ForceDrop },
        { L"setscale", &UFortCheatManager::SetScale },
        { L"progressquest", &UFortCheatManager::ProgressQuest },
        { L"unlimitedhealth", &UFortCheatManager::UnlimitedHealth },
        { L"toggleunlimitedhealth", &UFortCheatManager::UnlimitedHealth },
        { L"repair", &UFortCheatManager::Repair },
        { L"firerate", &UFortCheatManager::FireRate },
        { L"weapondamage", &UFortCheatManager::WeaponDamage },
        { L"dance", &UFortCheatManager::Dance },
        { L"maxhealth", &UFortCheatManager::MaxHealth },
        { L"setmaxhealth", &UFortCheatManager::MaxHealth },
        { L"killscore", &UFortCheatManager::KillScore },
        { L"setkillscore", &UFortCheatManager::KillScore },
        { L"sethealthpercent", &UFortCheatManager::HealthPercent },
        { L"toggleinfinitedurability", &UFortCheatManager::InfiniteDurability },
        { L"speed", &UFortCheatManager::Speed },
        { L"infinitegas", &UFortCheatManager::InfiniteGas },
        { L"buildwith", &UFortCheatManager::BuildWith },
        { L"teleportto", &UFortCheatManager::TeleportTo },
        { L"bring", &UFortCheatManager::Bring },
        { L"possessplayer", &UFortCheatManager::PossessPlayer },
        { L"unpossess", &UFortCheatManager::Unpossess },
        { L"skin", &UFortCheatManager::Skin },
        { L"hero", &UFortCheatManager::Skin },
        { L"disguise", &UFortCheatManager::Disguise },
        { L"undisguise", &UFortCheatManager::Undisguise },
        { L"switchteam", &UFortCheatManager::SwitchTeam },
        { L"showenemies", &UFortCheatManager::ShowEnemies },
    };
    static constexpr auto IsCoreCommand = [](const FString& Candidate)
    {
        if (Candidate.Equals(TEXT("corecheats")) || Candidate.Equals(TEXT("help")))
        {
            return true;
        }
        for (const TPair<const wchar_t*, FCoreCommand>& Entry : CoreCommands)
        {
            if (Candidate.Equals(Entry.Key))
            {
                return true;
            }
        }
        return false;
    };
    const auto IsSpaceOrTab = [](wchar_t Char) { return Char == L' ' || Char == L'\t'; };

    // "set" and "toggle" may be left out (#155): "healthpercent 50", "infiniteammo", "safezoneradius 500". A name that is
    // a command itself stays one; the line goes on with the full name.
    const FString TypedLine = Command;
    const int32_t TypedStart = TypedLine.IndexOfByPredicate([&IsSpaceOrTab](wchar_t Char) { return !IsSpaceOrTab(Char); });
    if (TypedStart != INDEX_NONE)
    {
        const int32_t TypedLength = TypedLine.RightChop(TypedStart).IndexOfByPredicate(IsSpaceOrTab);
        const int32_t TypedEnd = TypedLength == INDEX_NONE ? INDEX_NONE : TypedStart + TypedLength;
        const FString Typed = TypedEnd == INDEX_NONE ? TypedLine.Mid(TypedStart) : TypedLine.Mid(TypedStart, TypedEnd - TypedStart);
        const FString Resolved = UFortCheatManager::ResolveCommandName(Runner, Typed, IsCoreCommand);
        if (!Resolved.Equals(Typed, ESearchCase::IgnoreCase))
        {
            Command = Resolved + (TypedEnd == INDEX_NONE ? FString() : TypedLine.Mid(TypedEnd));
            UE_LOG(LogFort, Log, TEXT("ServerCheat: \"%s\" is \"%s\""), *Typed, *Resolved);
        }
    }

    // Core's own command lists the cheats it supports (#101); "help" is its other name (#863).
    const FString Line = Command;
    const int32_t NameEnd = Line.IndexOfByPredicate(IsSpaceOrTab);
    const FString Name = NameEnd == INDEX_NONE ? Line : Line.Left(NameEnd);
    if (Name.Equals(TEXT("corecheats"), ESearchCase::IgnoreCase) || Name.Equals(TEXT("help"), ESearchCase::IgnoreCase))
    {
        if (UFortCheatManager* FortCheatManager = Cast<UFortCheatManager>(static_cast<UObject*>(CheatManager)))
        {
            FortCheatManager->ListCoreCheats(NameEnd == INDEX_NONE ? FString() : Line.Mid(NameEnd));
        }
        return;
    }

    for (const auto& [CommandName, Run] : CoreCommands)
    {
        if (!Name.Equals(CommandName, ESearchCase::IgnoreCase))
        {
            continue;
        }
        if (UFortCheatManager* FortCheatManager = Cast<UFortCheatManager>(static_cast<UObject*>(Runner->CheatManager)))
        {
            AFortPlayerController* const PreviousReplyTo = UFortCheatManager::ReplyTo;
            if (Runner != this)
            {
                UFortCheatManager::ReplyTo = this;
            }
            (FortCheatManager->*Run)(NameEnd == INDEX_NONE ? FString() : Line.Mid(NameEnd));
            UFortCheatManager::ReplyTo = PreviousReplyTo;
        }
        else
        {
            ClientMessage(FString::Printf(TEXT("%s needs Fortnite's cheat manager"), CommandName));
        }
        return;
    }

    // "fly 3000" and "ghost 3000" (#129): the speed comes off before the console parses the command, and the pawn's Fly
    // or Ghost body moves it at that speed (UFortCheatManager::OnCheatMovement). The pawn's own client predicts its
    // movement at the speed its player typed, so a speed only goes with the player's own pawn.
    FString MovementCommand;
    FString MovementError;
    float MoveSpeed = 0.0f;
    if (UFortCheatManager::ParseCheatMovement(Command, MovementCommand, MoveSpeed, MovementError))
    {
        if (!MovementError.IsEmpty())
        {
            ClientMessage(MovementError);
            return;
        }
        if (MoveSpeed > 0.0f && !TargetName.IsEmpty())
        {
            ClientMessage(FString::Printf(TEXT("A speed only works on your own pawn: %s's game wouldn't know it (\"cheat %s /%s/\" works at their own speed)"),
                *TargetName, *MovementCommand, *TargetName));
            return;
        }
        Command = MovementCommand;
    }

    // The native body runs ConsoleCommand(Msg, true), which writes the output to the server's log and replies with an
    // empty ClientMessage. Collecting it instead sends the player what the command printed, "Command not recognized"
    // included; the cheats' own replies ("God mode on") are ClientMessages of their own. Core's cheats answer the player
    // who typed the command when it runs on someone else; the game's own go to the player it ran on.
    AFortPlayerController* const PreviousReplyTo = UFortCheatManager::ReplyTo;
    if (Runner != this)
    {
        UFortCheatManager::ReplyTo = this;
    }
    // Save the World's cheats (givebluglo, #1091) are on child cheat managers, which the build's stripped
    // UFortCheatManager::InitCheatManager never makes. Core's restored one makes Epic's; this makes the rest (the
    // coupled and survey ones) and, where it isn't restored, all of them.
    if (UFortCheatManager* RunnerCheatManager = Cast<UFortCheatManager>(static_cast<UObject*>(Runner->CheatManager)))
    {
        RunnerCheatManager->CreateChildCheatManagers();
    }
    // "giveathenaxp <XpAmount>" (#1155): 12.21+ has the exec on the player's Athena quest manager, not on the controller,
    // its cheat manager or its pawn (21.40 moved it to UFortCheatManager::Quests_GiveAthenaXp). Best guess at Epic's 12.x
    // route: the controller passes the command to its quest manager; Core does it here, where the build's own forwarding
    // (if it has any) isn't known.
    if (Name.Equals(TEXT("giveathenaxp"), ESearchCase::IgnoreCase) && UFortQuestManager::HasGiveAthenaXp())
    {
        UFortRegisteredPlayerInfo* const RunnerInfo = Runner->MyPlayerInfo;
        if (UFortQuestManager* const QuestManager = RunnerInfo ? RunnerInfo->GetAthenaQuestManager() : nullptr)
        {
            QuestManager->GiveAthenaXp(NameEnd == INDEX_NONE ? 0.0f : FCString::Atof(*Line.Mid(NameEnd)));
        }
        else
        {
            ClientMessage(FString(L"giveathenaxp needs the player's Battle Royale quest manager"));
        }
        UFortCheatManager::ReplyTo = PreviousReplyTo;
        return;
    }
    // Up to 5.10 the exec reaches UCheatManager's own body, which fails without a word (UFortCheatManager::Teleport, #1259):
    // Core's on every build.
    if (Name.Equals(TEXT("teleport"), ESearchCase::IgnoreCase))
    {
        if (UFortCheatManager* const RunnerCheats = Cast<UFortCheatManager>(static_cast<UObject*>(Runner->CheatManager)))
        {
            RunnerCheats->Teleport();
            UFortCheatManager::ReplyTo = PreviousReplyTo;
            return;
        }
    }
    // Builds before the game's own TeleportToMapMarker (4.1 has none, 5.41 does): Core's body, typed the same.
    if (Name.Equals(TEXT("teleporttomapmarker"), ESearchCase::IgnoreCase) && !UFortCheatManager::HasTeleportToMapMarker())
    {
        if (UFortCheatManager* const RunnerCheats = Cast<UFortCheatManager>(static_cast<UObject*>(Runner->CheatManager)))
        {
            RunnerCheats->TeleportToMapMarker();
        }
        UFortCheatManager::ReplyTo = PreviousReplyTo;
        return;
    }
    UFortCheatManager::CheatMoveSpeed = MoveSpeed;
    FString Result = Runner->ConsoleCommand(Command, false);
    UFortCheatManager::CheatMoveSpeed = 0.0f;
    UFortCheatManager::ReplyTo = PreviousReplyTo;
    // #855: AFortPlayerController::Suicide (11.00 0x1B3D480) sends ServerSuicide only while the controller is in
    // NAME_Playing (ServerSuicide_Implementation logs when it runs), and the pawn's suicide (0x1AE26B0 -> 0x1AC2B60) and
    // ForceKill (0x1AA6BB0) do nothing unless the server's pawn has ROLE_Authority. This says which a dud suicide met.
    if (Name.Equals(TEXT("suicide"), ESearchCase::IgnoreCase))
    {
        const UProperty* StateProperty = AController::StaticClass()->FindPropertyByName(FName(L"StateName", FNAME_Find));
        const FName* State = StateProperty ? reinterpret_cast<const FName*>(reinterpret_cast<const uint8_t*>(Runner) + StateProperty->GetOffset_ForInternal()) : nullptr;
        APawn* const SuicidePawn = Runner->GetPawn();
        UE_LOG(LogFort, Log, TEXT("ServerCheat: %s's suicide, controller state %s, pawn %s (role %d)"), *GetNameSafe(Runner), State ? *State->ToString() : TEXT("?"),
            *GetNameSafe(SuicidePawn), SuicidePawn ? static_cast<int32_t>(SuicidePawn->Role) : -1);
    }
    while (!Result.IsEmpty() && (Result.EndsWith(L"\n") || Result.EndsWith(L"\r")))
    {
        Result = Result.Left(Result.Len() - 1);
    }
    if (!Result.IsEmpty())
    {
        UE_LOG(LogFort, Log, TEXT("ServerCheat: %s"), *Result);
        ClientMessage(Result);
    }
    if (Runner != this)
    {
        APlayerState* TargetState = Runner->PlayerState;
        const FString RunnerName = TargetState ? TargetState->GetPlayerName() : GetNameSafe(Runner);
        UE_LOG(LogFort, Log, TEXT("ServerCheat: %s ran \"%s\" on %s"), *GetNameSafe(this), *Command, *RunnerName);
        ClientMessage(FString::Printf(TEXT("Ran \"%s\" on %s"), *Command, *RunnerName));
    }
#endif
}

void AFortPlayerController::OnRep_CheatMovement()
{
    // The native notify (1.7.2 0x81B850) runs this game's own cheat manager's Ghost, Fly or Walk, which answers "You feel
    // much lighter" a second time (the server's already did) and only calls the pawn's ClientCheat* again, which the
    // server has already sent. It moves the pawn the same way, without the reply (#100).
    if (ACharacter* const Character = Cast<ACharacter>(GetPawn()))
    {
        Character->ApplyCheatMovement(bCheatGhost ? ECheatMovement::Ghost : bCheatFly ? ECheatMovement::Fly : ECheatMovement::Walk);
    }
}

DEFINE_FUNCTION(AFortPlayerController::execOnRep_CheatMovement)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerController*>(Context)->OnRep_CheatMovement();
    P_NATIVE_END;
}

static AFortPlayerController* FromInventoryOwner(IFortInventoryOwnerInterface* InventoryOwner)
{
    if (!InventoryOwner || Natives::AFortPlayerController_InventoryOwnerInterface < 0)
    {
        return nullptr;
    }
    return reinterpret_cast<AFortPlayerController*>(reinterpret_cast<uint8_t*>(InventoryOwner) - Natives::AFortPlayerController_InventoryOwnerInterface);
}

bool AFortPlayerController::RemoveInventoryItemHK(void* InventoryOwner, const FGuid& ItemGuid, int32_t Count, bool bForceRemoveFromQuickBars, bool bForceRemoval, bool bForcePersistWhenEmpty)
{
    // 3.2 added bForceRemoval (ServerRemoveInventoryItem's fourth parameter, which its _Implementation passes on);
    // before it the callers leave the register unset.
    static const bool bHasForceRemoval = StaticFunction_ServerRemoveInventoryItem()->FindPropertyByName(FName(L"bForceRemoval", FNAME_Find)) != nullptr;
    bForceRemoval = bHasForceRemoval && bForceRemoval;
    // 12.00 added bForcePersistWhenEmpty, a fifth argument on the stack. A weapon's ammo use (13.00 0x2AF75E0) passes whether
    // the recharge component has the weapon's data, so the Bottomless Chug Jug's last use leaves it at 0 (#1202).
    static const bool bHasForcePersistWhenEmpty = StaticFunction_ServerRemoveInventoryItem()->FindPropertyByName(FName(L"bForcePersistWhenEmpty", FNAME_Find)) != nullptr;
    bForcePersistWhenEmpty = bHasForcePersistWhenEmpty && bForcePersistWhenEmpty;
    AFortPlayerController* PlayerController = FromInventoryOwner(static_cast<IFortInventoryOwnerInterface*>(InventoryOwner));
#if WITH_SERVER_CODE
    // "cheat infiniteconsumables" (#155): the game spends a consumable it uses through here (a self-ammo weapon's ammo
    // use, an ability's item cost). For a player with it on, that use takes nothing and counts as done, so the entry,
    // the quick bar and the HUD keep the count, and the last one stays. Core's own removals (drops, deaths, the
    // aircraft's reset) call RemoveInventoryItem directly and still take it.
    // "cheat nocooldown" (#148, #155): an ability's Item cost and a gadget's charge are kept the same way.
    if (Count > 0 && PlayerController->Role == ROLE_Authority
        && (UFortCheatManager::KeepsConsumable(PlayerController, ItemGuid) || UFortCheatManager::KeepsAbilityCharge(PlayerController, ItemGuid)))
    {
        return true;
    }
#endif
    const bool bRemoved = PlayerController->RemoveInventoryItem(ItemGuid, Count, bForceRemoveFromQuickBars, bForceRemoval, bForcePersistWhenEmpty);
#if WITH_SERVER_CODE
    // Best guess: the weapon's ammo use told the component itself. No call of its OnWeaponConsumedAmmo is left in the build.
    if (bRemoved && Count > 0 && bForcePersistWhenEmpty && !bForceRemoval && PlayerController->Role == ROLE_Authority)
    {
        if (UFortControllerComponent_RechargeWeapons* const RechargeWeapons = UFortControllerComponent_RechargeWeapons::Get(PlayerController))
        {
            RechargeWeapons->OnWeaponConsumedAmmo(ItemGuid);
        }
    }
#endif
    return bRemoved;
}

bool AFortPlayerController::ModDurabilityHK(void* InventoryOwner, const FGuid& ItemGuid, float DurabilityMod, bool bForceSet)
{
    AFortPlayerController* PlayerController = FromInventoryOwner(static_cast<IFortInventoryOwnerInterface*>(InventoryOwner));
    // 8.00 on it is restored for Save the World only: Battle Royale and Creative keep what those builds do now (nothing
    // wears). Their items' durability data wasn't checked against limited uses that are counted another way.
    if (!HasServerModDurability() && AFortGameModeAthena::GetCurrent(PlayerController))
    {
        return ModDurabilityOG(InventoryOwner, ItemGuid, DurabilityMod, bForceSet);
    }
    return PlayerController->ModDurability(ItemGuid, DurabilityMod, bForceSet);
}

void AFortPlayerController::ServerDisassembleInventoryItem_ImplementationHK(AFortPlayerController* This, const FGuid& ItemGuid)
{
    This->ServerDisassembleInventoryItem_Implementation(ItemGuid);
}

void AFortPlayerController::ServerDisassembleInventoryItems_ImplementationHK(AFortPlayerController* This, const TArray<FGuid>& ItemGuids, const TArray<int32_t>& ItemCounts)
{
    This->ServerDisassembleInventoryItems_Implementation(ItemGuids, ItemCounts);
}

void AFortPlayerController::PossessHK(AFortPlayerController* This, APawn* InPawn)
{
    This->Possess(InPawn);
}

bool AFortPlayerController::TrySetHeroImplementationHK(AFortPlayerController* This, const UFortHero* NewHero, bool bUserRequested, bool bForceRespawn)
{
    return This->TrySetHeroImplementation(NewHero, bUserRequested, bForceRespawn);
}

void AFortPlayerController::ServerExecuteInventoryItem_ImplementationHK(AFortPlayerController* This, FGuid ItemGuid)
{
    This->ServerExecuteInventoryItem_Implementation(ItemGuid);
}

void AFortPlayerController::ServerSpotActor_ImplementationHK(AFortPlayerController* This, AActor* NewlySpottedActor)
{
    This->ServerSpotActor_Implementation(NewlySpottedActor);
}

void AFortPlayerController::ServerDropAllItems_ImplementationHK(AFortPlayerController* This, const UFortItemDefinition* IgnoreItemDef)
{
    This->ServerDropAllItems_Implementation(IgnoreItemDef);
}

void AFortPlayerController::ApplyGadgetDataDropAllItemsCall(AFortPlayerController* This, UFortItemDefinition* IgnoreItemDef)
{
#if WITH_SERVER_CODE
    AFortInventory* const Inventory = This ? static_cast<AFortInventory*>(This->WorldInventory) : nullptr;
    if (!Inventory || !IgnoreItemDef || !static_cast<AFortPawn*>(This->MyFortPawn) || !This->GetWorld())
    {
        return;
    }
    // Only as the gadget comes into the inventory. ApplyGadgetData also runs for a gadget its holder already had: with
    // the inventory of a player who comes back (ReconnectWorldInventory), and from ApplyInventoryGadgetData after a respawn.
    UFortWorldItem* const Item = AFortInventory::GetItemBeingAdded();
    if (!Item || static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(Item->ItemEntry).ItemDefinition) != IgnoreItemDef || Inventory->FindWorldItem(static_cast<FFortItemEntry&>(Item->ItemEntry).ItemGuid) != Item)
    {
        return;
    }
    // What the player has now goes on the next tick, out of the inventory's update that adds the gadget; what they are
    // given after the gadget stays. The build passes false for bIgnoreBuildingMaterials (8.51 xor r8d, r8d; 14.10 xor r9d,
    // r9d), whatever the gadget's tags: only ServerDropAllItems asks for Weapon.KeepsMaterialsOnDropAll.
    const TArray<FItemToDrop> Drops = GetItemsToDrop(Inventory, IgnoreItemDef, nullptr, false);
    if (Drops.Num() == 0)
    {
        return;
    }
    const TWeakObjectPtr<AFortPlayerController> WeakThis(This);
    const TWeakObjectPtr<AFortInventory> WeakInventory(Inventory);
    UE_LOG(LogFort, Log, TEXT("ApplyGadgetData: %s drops %d items for %s"), *This->GetName(), Drops.Num(), *IgnoreItemDef->GetName());
    This->GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis, WeakInventory, Drops]()
    {
        if (WeakThis.Get() && WeakInventory.Get() && static_cast<AFortInventory*>(WeakThis.Get()->WorldInventory) == WeakInventory.Get())
        {
            DropItems(WeakThis.Get(), WeakInventory.Get(), Drops, true);
        }
    }));
#endif
}

void AFortPlayerController::ServerCombineInventoryItems_ImplementationHK(AFortPlayerController* This, FGuid TargetItemGuid, FGuid SourceItemGuid)
{
    This->ServerCombineInventoryItems_Implementation(TargetItemGuid, SourceItemGuid);
}

void AFortPlayerController::MarkCollectionItemSeen_ImplementationHK(AFortPlayerController* This, const FString& CollectionType, const FString& Category, const FString& Variant)
{
    This->MarkCollectionItemSeen_Implementation(CollectionType, Category, Variant);
}

void AFortPlayerController::ServerCheat_ImplementationHK(AFortPlayerController* This, const FString& Msg)
{
    This->ServerCheat_Implementation(Msg);
}

void AFortPlayerController::ServerRemoveInventoryStateValue_ImplementationHK(AFortPlayerController* This, FGuid ItemGuid, EFortItemEntryState StateType)
{
    This->ServerRemoveInventoryStateValue_Implementation(ItemGuid, StateType);
}

void AFortPlayerController::ServerSpawnInventoryDrop_ImplementationHK(AFortPlayerController* This, const FGuid& ItemGuid, int32_t Count)
{
    This->ServerSpawnInventoryDrop_Implementation(ItemGuid, Count);
}

void AFortPlayerController::ServerAttemptInventoryDrop_ImplementationHK(AFortPlayerController* This, const FGuid& ItemGuid, int32_t Count, bool bTrash)
{
    This->ServerSpawnInventoryDrop_Implementation(ItemGuid, Count, bTrash);
}

void AFortPlayerController::HookClientNatives()
{
    if (UFunction* CheatFunction = StaticFunction_Cheat(); CheatFunction && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        CheatFunction->SetNativeFunc(&execCheat);
        UE_LOG(LogFortPlayerController, Log, TEXT("Hook AFortPlayerController::Cheat: native"));
    }
    if (UFunction* CheatMovementFunction = StaticFunction_OnRep_CheatMovement(); CheatMovementFunction && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        CheatMovementFunction->SetNativeFunc(&execOnRep_CheatMovement);
        UE_LOG(LogFortPlayerController, Log, TEXT("Hook AFortPlayerController::OnRep_CheatMovement: native"));
    }
}

void AFortPlayerController::Hook()
{
    bMcpLoginBlocksRestart = Natives::IDelegateInstance_GetHandleIndexResolved && HasReadyToStartMatch() && AGameModeBase::FindStaticFunction_PlayerCanRestart() && AGameModeBase::FindStaticFunction_RestartPlayer()
        && !Finder::StringRefs(L"AFortPlayerController::CanRestartPlayer() failed because IsFinalizingMcpLogin() returned true and must be false for ConstructInventories to succeed.").empty();
    // A post-call detour on intact code, kept because Epic's inventory and quickbar grant has no surviving call site,
    // stub or delegate (AFortPlayerController::InitializeMcpProfile's comment).
    Hooks::Detour(L"AFortPlayerController::InitializeMcpProfile", reinterpret_cast<void*>(Natives::AFortPlayerController_InitializeMcpProfile), &InitializeMcpProfileHK, &InitializeMcpProfileOG);
    // A detour on intact code (1.x-7.40; 7.40 +0x1439170 has 21.40's 0x14ABB9AF0 flow: the player state's SetHero,
    // MyHero, the registered player info (21.40: lobby beacon), the client's ServerSetHero, one more virtual).
    // It stays because none of its three additions has a trigger of Epic's to move to:
    // - refusing a Save the World hero in Battle Royale has to stop the call itself (the MCP profile and ServerSetHero
    //   set the account's hero through it);
    // - Epic's server call of the player state's ApplyCustomizationToCharacter virtual after SetHero is compiled out on
    //   every build checked, with no stub or delegate (AFortPlayerState::Hook's comment);
    // - the hero kit items' grant to the world inventory has no surviving caller: 21.40's TrySetHeroImplementation ends
    //   in ApplyHeroAccountItems (0x14AB19360, Zone override 0x14ABD1A00), which only adds the kits' schematics to the
    //   account items, the PvE override's gadget refresh (0x14AF575F0) is client-only, and 8.00 replaced hero kits
    //   with the hero loadout.
    // From 8.00 the native is null (Resolve.cpp): CanTrySetHero stays false there.
    if (Natives::AFortPlayerController_TrySetHeroImplementation)
    {
        Hooks::Detour(L"AFortPlayerController::TrySetHeroImplementation", reinterpret_cast<void*>(Natives::AFortPlayerController_TrySetHeroImplementation), &TrySetHeroImplementationHK, &TrySetHeroImplementationOG);
    }
}

bool AFortPlayerController::InitializeMcpProfileHK(AFortPlayerController* This, const void* OnComplete)
{
    return This->InitializeMcpProfile(OnComplete);
}

// Stripped in 9.10 and 9.20 (CL-6573057 slot 0x2C2 and CL-6822798 slot 0x2C5 are a return-zero stub in every controller
// class). Its callers have just taken the held weapon away or found a tool in hand: UnEquipVehicleWeapon (0x1160F80)
// after it unequips the seat's weapon and before it removes the item, the ability weapon cleanup (0xE15070), and a
// controller step that finds a deco or building tool held (0x186DD80). Core's: the server equips the pawn's last weapon
// (LastEquippedWeaponOrGadgetGUID; the seat's weapon is not bValidForLastEquipped), else its default weapon, the pickaxe.
// Not EquipLastWeapon: it equips through ExecuteInventoryItem (0x180E8C0), which refuses while the pawn is still in its
// seat ("Cannot execute inventory item - due to blocked ActionPlayerChangeEquipment tag or operating a turret"), and
// UnEquipVehicleWeapon runs before the seat lets the pawn go; the owning client then never heard of a new weapon and kept
// the seat's in hand (#698).
// Core's body of ForceEquipValidWeapon, for the pawn of the controller's own inventory.
static bool EquipLastOrDefaultWeapon(AFortPlayerController* Controller, AFortPlayerPawn* PlayerPawn)
{
    AFortInventory* const Inventory = Controller->WorldInventory;
    const FGuid LastGuid = *reinterpret_cast<const FGuid*>(reinterpret_cast<const uint8_t*>(PlayerPawn) + AFortPlayerPawn::LastEquippedWeaponGUIDOffset());
    UFortWorldItem* const LastItem = Inventory && LastGuid.IsValid() ? Inventory->FindWorldItem(LastGuid) : nullptr;
    FFortItemEntry* const LastEntry = LastItem ? &LastItem->ItemEntry : nullptr;
    const UFortWeaponItemDefinition* const LastDefinition = LastEntry ? Cast<UFortWeaponItemDefinition>(static_cast<UFortItemDefinition*>(LastEntry->ItemDefinition)) : nullptr;
    AFortWeapon* Held = LastDefinition ? PlayerPawn->EquipWeaponDefinition(LastDefinition, LastGuid) : nullptr;
    bool bEquipped = Held || PlayerPawn->EquipDefaultWeapon();
    Held = static_cast<AFortWeapon*>(PlayerPawn->CurrentWeapon);
    AFortPlayerControllerAthena* const AthenaController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller));
    const bool bInSeat = AFortPlayerPawn::HasVehicleStateLocal() && PlayerPawn->VehicleStateLocal.Vehicle;
    const bool bNoPickaxe = AthenaController && !AthenaController->PlaylistRequiresPickaxe() && !bInSeat;
    // EquipDefaultWeapon knows only weapons that have been equipped before: a player who picked up a runestone as the first
    // thing held had nothing to go back to (16.00 0x494B784). Core's: the pickaxe of the inventory.
    if (AthenaController && !bNoPickaxe && !bInSeat && Inventory && (!Held || !Inventory->FindWorldItem(Held->ItemEntryGuid)))
    {
        const FFortItemEntry* const PickaxeEntry = AthenaController->FindPickaxeEntry(nullptr);
        const UFortWeaponItemDefinition* const Pickaxe = PickaxeEntry ? Cast<UFortWeaponItemDefinition>(static_cast<UFortItemDefinition*>(PickaxeEntry->ItemDefinition)) : nullptr;
        if (Pickaxe && PlayerPawn->EquipWeaponDefinition(Pickaxe, PickaxeEntry->ItemGuid))
        {
            Held = static_cast<AFortWeapon*>(PlayerPawn->CurrentWeapon);
            bEquipped = true;
        }
    }
    // EquipDefaultWeapon equips the first of CurrentWeaponList and answers true (14.60 0x2ABDCA0). Without a pickaxe that
    // can be a weapon whose item is gone: a gas pump's nozzle, which the Marvel modes' players kept in hand when they
    // walked away from the pump (#1247; the drop takes only the item). The server's hands are emptied first, then the
    // client's below, as EquipWeapon (14.60 0x2ABDCD0) does for no weapon.
    if (Held && bNoPickaxe && Inventory && !Inventory->FindWorldItem(Held->ItemEntryGuid))
    {
        PlayerPawn->ClientInternalEquipWeapon_Implementation(nullptr);
        Held = nullptr;
        bEquipped = false;
    }
    UE_LOG(LogFortPlayerController, Log, TEXT("ForceEquipValidWeapon: %s now holds %s%s"), *PlayerPawn->GetName(), Held ? *Held->GetName() : L"nothing",
        LastDefinition ? L"" : L" (no last weapon to go back to)");
    // Nothing to equip in a playlist without a pickaxe (#1207): only an equip is sent to the owning client, which would
    // keep the seat's weapon in hand. 13.00's client empties the hands for no weapon (0x276BE00). Not while the pawn is in
    // its seat: ForceEquipValidWeapon asks again then.
    if (!Held && bNoPickaxe && AFortPawn::FindStaticFunction_ClientInternalEquipWeapon())
    {
        PlayerPawn->ClientInternalEquipWeapon(nullptr);
    }
    return bEquipped;
}

bool AFortPlayerController::ForceEquipValidWeapon()
{
#if WITH_SERVER_CODE
    AFortPlayerPawn* const PlayerPawn = Cast<AFortPlayerPawn>(static_cast<AFortPawn*>(MyFortPawn));
    // A B.R.U.T.E. driver who moved from the gunner seat: UnEquipVehicleWeapon (10.00 CL-7658179 0x129CB90) asks this
    // controller, which possesses the vehicle, while the player's own pawn sits in the driver seat. Core's: the vehicle
    // holds none of the player's items.
    if (!PlayerPawn || PlayerPawn->Role != ROLE_Authority || Cast<AFortCharacterVehicle>(reinterpret_cast<UObject*>(PlayerPawn)))
    {
        return false;
    }
    const bool bEquipped = EquipLastOrDefaultWeapon(this, PlayerPawn);

    // 11.00 (CL-9603448, #838): AFortPlayerPawnAthena's equip (vtable slot 0x17E, 0x1395260) refuses a weapon while the
    // pawn's VehicleStateLocal names a vehicle whose seat (IFortVehicleInterface slot 165) holds the pawn to the seat's
    // weapons and the weapon's definition lacks their tags (0x1C6D4F0). UnEquipVehicleWeapon (0x1404590) asks here from
    // the vehicle's OnExitVehicle, while the pawn is still in the boat's seat, so nothing was equipped and the client kept
    // the boat's weapon HUD and camera. Core's: the same equip once more on the timer manager's next tick, once
    // ServerOnExitVehicle (0x1ADA310) has let the pawn go. Builds whose equip has no such check equip above and skip this.
    UWorld* const World = GetWorld();
    if (!static_cast<AFortWeapon*>(PlayerPawn->CurrentWeapon) && World && AFortPlayerPawn::HasVehicleStateLocal() && PlayerPawn->VehicleStateLocal.Vehicle)
    {
        UE_LOG(LogFortPlayerController, Log, TEXT("ForceEquipValidWeapon: %s is still in its seat of %s; equipping again on the next tick"), *PlayerPawn->GetName(),
            *PlayerPawn->VehicleStateLocal.Vehicle->GetName());
        World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda(
            [WeakController = TWeakObjectPtr<AFortPlayerController>(this), WeakPawn = TWeakObjectPtr<AFortPlayerPawn>(PlayerPawn)]()
            {
                AFortPlayerController* const Controller = WeakController.Get();
                AFortPlayerPawn* const Pawn = WeakPawn.Get();
                if (Controller && Pawn && static_cast<AFortPawn*>(Controller->MyFortPawn) == Pawn && !static_cast<AFortWeapon*>(Pawn->CurrentWeapon))
                {
                    EquipLastOrDefaultWeapon(Controller, Pawn);
                }
            }));
    }
    return bEquipped;
#else
    return false;
#endif
}

bool AFortPlayerController::ForceEquipValidWeaponHK(AFortPlayerController* This)
{
    return This->ForceEquipValidWeapon();
}

void AFortPlayerController::HookForceEquipValidWeaponVTables()
{
#if WITH_SERVER_CODE
    if (UFortVehicleSeatWeaponComponent::OnPawnExitSeatSlot() < 0)
    {
        return;
    }
    const int32_t Index = Finder::ForceEquipValidWeaponSlot();
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    void** const DefaultVTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    void* const Stub = DefaultVTable && Index >= 0 ? DefaultVTable[Index] : nullptr;
    if (!Stub || !Finder::IsStubFunction(reinterpret_cast<uintptr_t>(Stub)))
    {
        UE_LOG(LogFortPlayerController, Error, TEXT("Finder: AFortPlayerController::ForceEquipValidWeapon (slot %d) isn't the stub Core expects, so a seat's weapon leaves the hands empty"), Index);
        return;
    }
    int32_t Swapped = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UObject* const ClassDefault = It->IsChildOf(StaticClass()) ? It->GetDefaultObject(false) : nullptr;
        void** const VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Stub)
        {
            Hooks::SwapVTable(L"AFortPlayerController::ForceEquipValidWeapon", VTable, Index, reinterpret_cast<void*>(&ForceEquipValidWeaponHK));
            ++Swapped;
        }
    }
    UE_LOG(LogFortPlayerController, Log, TEXT("Finder: AFortPlayerController::ForceEquipValidWeapon (slot 0x%X) is stripped, restored in %d controller classes"), Index, Swapped);
#endif
}

#if WITH_SERVER_CODE
// Intact code is wrapped here by the owner's exception (2026-12-25), for these two requests only. Epic's own bodies check
// nothing about the sender (ServerUpdateActorOptions_Implementation 13.40 0x29864F0, 14.10 0x2A96E60, 14.20 0x2AFE560,
// 21.40 0x14AB975E0; ServerUpdateMessageComponents_Implementation 13.40 0x29872C0, 14.10 0x2A97C30, 14.20 0x2AFF330, 21.40 0x14AB9AE60):
// only the client's menu, which doesn't open without edit rights, kept a guest from changing somebody's devices.
static FNativeFuncPtr ServerUpdateActorOptionsNative = nullptr;
static FNativeFuncPtr ServerUpdateMessageComponentsNative = nullptr;

// UFortMinigameItemContainerComponent::CanEditItemContainer's tests (14.20 0x27E10E0), which the item list's request asks
// of its sender: the edit rights, an island that isn't read-only or never saved, and the device on that island. Else the
// options menu's own CanEditOptionsComponent, so that no menu that opens is refused.
static bool CanEditDevice(AFortPlayerControllerAthena* PlayerController, AActor* Device)
{
    AFortVolumeManager* const VolumeManager = AFortVolumeManager::Get(PlayerController);
    APlayerState* const PlayerState = static_cast<APlayerState*>(PlayerController->PlayerState);
    if (!VolumeManager || !PlayerState)
    {
        return true;
    }
    if (!PlayerController->CanPlayerCreateInCurrentVolume())
    {
        return false;
    }
    AFortVolume* const Volume = VolumeManager->GetVolumeForPlayerState(PlayerState);
    AFortVolume* const DeviceVolume = VolumeManager->GetVolumeForActor(Device);
    // Battle Lab's volume may be one that never saves; its players may all create there.
    UWorld* const World = static_cast<const UObject*>(PlayerController)->GetWorld();
    const AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const bool bBattleLab = GameState && GameState->IsBattleLabModePlaylist();
    const bool bLocked = Volume && !bBattleLab && (static_cast<uint8_t>(Volume->VolumeState) == 1 || (AFortVolume::HasNeverAllowSaving() && Volume->bNeverAllowSaving));
    if (!bLocked && (!DeviceVolume || DeviceVolume == Volume))
    {
        return true;
    }
    AFortPawn* const Pawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(PlayerController->GetPawn()));
    if (Pawn && UFortActorOptionsComponent::FindStaticFunction_CanEditOptionsComponent())
    {
        for (UActorComponent* const Component : Device->GetComponentsByClass(UFortActorOptionsComponent::StaticClass()))
        {
            if (static_cast<UFortActorOptionsComponent*>(Component)->CanEditOptionsComponent(Pawn))
            {
                return true;
            }
        }
    }
    return false;
}

static void LogRefusedDeviceChange(const AFortPlayerControllerAthena* PlayerController, const AActor* Device)
{
    static TArray<FWeakObjectPtr> Logged;
    Logged.RemoveAll([](const FWeakObjectPtr& Player) { return !Player.Get(); });
    const FWeakObjectPtr Player(reinterpret_cast<const UObject*>(PlayerController));
    if (!Logged.Contains(Player))
    {
        Logged.Add(Player);
        UE_LOG(LogFortPlayerController, Log, TEXT("Creative: %s may not change %s's settings, refused (logged once per player)"), *GetNameSafe(reinterpret_cast<const UObject*>(PlayerController)),
            *GetNameSafe(reinterpret_cast<const UObject*>(Device)));
    }
}

// A parameter of a request that came through ProcessEvent (no bytecode), read without stepping it.
template <typename ParameterType>
static const ParameterType* PeekParameter(FFrame& Stack, const UFunction* Function, const wchar_t* Name)
{
    const UProperty* const Property = !Stack.Code && Stack.Locals ? Function->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    return Property && Property->ElementSize == sizeof(ParameterType) ? Property->ContainerPtrToValuePtr<ParameterType>(static_cast<const uint8_t*>(Stack.Locals)) : nullptr;
}

DEFINE_FUNCTION(AFortPlayerController::execServerUpdateActorOptions)
{
    AActor* const* const Target = PeekParameter<AActor*>(P_STACK, FindStaticFunction_ServerUpdateActorOptions(), L"OptionsTarget");
    AFortPlayerControllerAthena* const PlayerController = Cast<AFortPlayerControllerAthena>(Context);
    if (!PlayerController || !Target || !*Target || CanEditDevice(PlayerController, *Target))
    {
        // It steps the parameters itself.
        ServerUpdateActorOptionsNative(Context, TheStack, Z_Param__Result);
        return;
    }
    P_GET_OBJECT(AActor, Z_Param_OptionsTarget);
    P_GET_STRUCT(TArray<FString>, Z_Param_OptionsKeys);
    P_GET_STRUCT(TArray<FString>, Z_Param_OptionsValues);
    P_FINISH;
    // Nothing goes back: the client's menu changes nothing itself (14.20 0x58275B0 only sends this), so it shows the
    // replicated values when it opens again.
    LogRefusedDeviceChange(PlayerController, Z_Param_OptionsTarget);
}

DEFINE_FUNCTION(AFortPlayerController::execServerUpdateMessageComponents)
{
    const TArray<UActorComponent*>* const Components = PeekParameter<TArray<UActorComponent*>>(P_STACK, FindStaticFunction_ServerUpdateMessageComponents(), L"ModifiedComponents");
    AFortPlayerControllerAthena* const PlayerController = Cast<AFortPlayerControllerAthena>(Context);
    AActor* Refused = nullptr;
    for (int32_t Index = 0; PlayerController && Components && !Refused && Index < Components->Num(); ++Index)
    {
        const UActorComponent* const Component = (*Components)[Index];
        AActor* const Device = Component ? Component->GetOwner() : nullptr;
        Refused = Device && !CanEditDevice(PlayerController, Device) ? Device : nullptr;
    }
    if (!Refused)
    {
        ServerUpdateMessageComponentsNative(Context, TheStack, Z_Param__Result);
        return;
    }
    P_GET_STRUCT(TArray<UActorComponent*>, Z_Param_ModifiedComponents);
    P_GET_STRUCT(TArray<FGameplayTagContainer>, Z_Param_NewChannelIds);
    P_FINISH;
    LogRefusedDeviceChange(PlayerController, Refused);
}
#endif

void AFortPlayerController::HookActorOptionsNatives()
{
#if WITH_SERVER_CODE
    UFunction* const Options = StaticClass() ? FindStaticFunction_ServerUpdateActorOptions() : nullptr;
    UFunction* const Channels = StaticClass() ? FindStaticFunction_ServerUpdateMessageComponents() : nullptr;
    if ((!Options && !Channels) || ServerUpdateActorOptionsNative || ServerUpdateMessageComponentsNative)
    {
        return;
    }
    const bool bCanCheck = AFortPlayerControllerAthena::StaticClass() && AFortPlayerControllerAthena::FindStaticFunction_CanPlayerCreateInCurrentVolume()
        && UFortActorOptionsComponent::StaticClass() && AFortVolumeManager::FindStaticFunction_GetVolumeForPlayerState() && AFortVolumeManager::FindStaticFunction_GetVolumeForActor()
        && AFortVolume::VolumeStateOffset() >= 0 && ((Natives::FFrame_Locals >= 0 && Natives::FFrame_StepExplicitProperty) || Finder::ResolveScriptFrame());
    const bool bOptions = bCanCheck && Options && Options->GetNativeFunc() && Options->NumParms == 3;
    const bool bChannels = bCanCheck && Channels && Channels->GetNativeFunc() && Channels->NumParms == 2;
    if (bOptions)
    {
        ServerUpdateActorOptionsNative = Options->GetNativeFunc();
        Options->SetNativeFunc(&execServerUpdateActorOptions);
    }
    if (bChannels)
    {
        ServerUpdateMessageComponentsNative = Channels->GetNativeFunc();
        Channels->SetNativeFunc(&execServerUpdateMessageComponents);
    }
    UE_LOG(LogFortPlayerController, Log, TEXT("Hook AFortPlayerController: edit rights asked by ServerUpdateActorOptions %s, by ServerUpdateMessageComponents %s"),
        bOptions ? TEXT("true") : TEXT("false (as the build has it)"), bChannels ? TEXT("true") : TEXT("false (as the build has it)"));
#endif
}

TArray<AFortPickup*> AFortPlayerController::DropItemsAsPickups(const TArray<UFortWorldItem*>& ItemsToDropViaPickup, AFortPawn* DestructionPawn, AFortInventory* Inventory)
{
    TArray<AFortPickup*> Pickups;
#if WITH_SERVER_CODE
    UWorld* const World = DestructionPawn ? DestructionPawn->GetWorld() : nullptr;
    if (!World || !Inventory || ItemsToDropViaPickup.Num() == 0)
    {
        return Pickups;
    }
    const FVector DeathLocation = DestructionPawn->GetTransform().GetLocation();
    const TArray<FVector> Spots = AFortPlayerControllerAthena::GetInventoryDropSpots(DestructionPawn, DeathLocation, ItemsToDropViaPickup.Num());
    UScriptStruct* const EntryStruct = FFortItemEntry::StaticStruct();
    TArray<uint8_t> Storage;
    Storage.AddZeroed(EntryStruct->GetStructureSize());
    FFortItemEntry* const Copy = reinterpret_cast<FFortItemEntry*>(Storage.GetData());
    int32_t Dropped = 0;
    FString Described;
    for (int32_t Index = 0; Index < ItemsToDropViaPickup.Num(); ++Index)
    {
        UFortWorldItem* const Item = ItemsToDropViaPickup[Index];
        if (!Item || Inventory->FindWorldItem(static_cast<FFortItemEntry&>(Item->ItemEntry).ItemGuid) != Item)
        {
            continue;
        }
        EntryStruct->InitializeStruct(Copy);
        EntryStruct->CopyScriptStruct(Copy, &static_cast<FFortItemEntry&>(Item->ItemEntry));
        Inventory->RemoveWorldItem(Item);
        const UFortWorldItemDefinition* const DropDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Copy->ItemDefinition));
        if (DropDefinition && DropDefinition->ShouldDestroyOnDrop(Copy->Count))
        {
            // Destroyed by its DropBehavior, as a player's death drop does.
        }
        else if (AFortPickup* const Pickup = AFortPickup::CreatePickup(World, *Copy, &DeathLocation))
        {
            Pickups.Add(Pickup);
            Pickup->PawnWhoDroppedPickup = DestructionPawn;
            if (Spots.Num() > 0)
            {
                Pickup->TossOntoFloor(Spots[Index % Spots.Num()], DestructionPawn);
            }
            if (++Dropped <= 6)
            {
                const UFortItemDefinition* const Definition = Copy->ItemDefinition;
                Described += FString::Printf(L"%s%d %s", Described.IsEmpty() ? L"" : L", ", static_cast<int32_t>(Copy->Count),
                    *(Definition ? reinterpret_cast<const UObject*>(Definition)->GetName() : FString(L"None")));
            }
        }
        EntryStruct->DestroyStruct(Copy);
    }
    static int32_t Logged = 0;
    if (Logged < 20)
    {
        ++Logged;
        AActor* const Owner = Inventory->GetOwner();
        UE_LOG(LogFort, Log, TEXT("Phoebe: %s drops %d of %d item(s) on death: %s"), Owner ? *Owner->GetName() : L"a bot", Dropped, ItemsToDropViaPickup.Num(),
            Described.IsEmpty() ? L"none" : *Described);
    }
#endif
    return Pickups;
}
