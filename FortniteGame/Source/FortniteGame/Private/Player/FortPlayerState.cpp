#include "pch.h"
#include "Player/FortPlayerState.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/Mutators/FortAthenaMutator_GG.h"
#include "Athena/Mutators/FortAthenaMutator_SpecialEvent.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "Heroes/FortHero.h"
#include "Finder.h"
#include "GameFramework/Pawn.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "Cosmetics/GameDataCosmetics.h"
#include "Configuration.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Packed.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Player/FortPlayerController.h"
#include "Player/FortPlayerStateComponent_Quests.h"
#include "ReflectionParams.h"
#include "StatManager.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/StructOnScope.h"
#include "UObject/UObjectIterator.h"
#include "Items/FortItemDefinition.h"
#include "Weapons/FortWeapon.h"
#if WITH_SERVER_CODE
#include "FortAthenaMutator_Score.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogFortPlayerController, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPlayerController)

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);

bool AFortPlayerState::HasCharacterParts()
{
    return Member_CharacterParts.IsAvailable() || (Member_CharacterPartsStruct.IsAvailable() && FCustomCharacterParts::HasParts())
        || (Member_CharacterData.IsAvailable() && FCustomCharacterData::HasParts());
}

UCustomCharacterPart*& AFortPlayerState::GetCharacterPart(EFortCustomPartType PartType)
{
    // 1.1-5.40 first, then 5.41's FCustomCharacterParts (a 5.41 Battle Royale server died here, "Member
    // FortPlayerState::CharacterParts is not available", as a player loaded in: CoreV2 #394).
    if (Member_CharacterParts.IsAvailable())
    {
        UCustomCharacterPart*& Parts = CharacterParts;
        return (&Parts)[static_cast<uint8_t>(PartType)];
    }
    if (Member_CharacterPartsStruct.IsAvailable() && FCustomCharacterParts::HasParts())
    {
        UCustomCharacterPart*& Parts = Reflection::AccessMember<FCustomCharacterParts>(this, Member_CharacterPartsStruct).Parts;
        return (&Parts)[static_cast<uint8_t>(PartType)];
    }
    if (Member_CharacterData.IsAvailable() && FCustomCharacterData::HasParts())
    {
        UCustomCharacterPart*& Parts = Reflection::AccessMember<FCustomCharacterData>(this, Member_CharacterData).Parts;
        return (&Parts)[static_cast<uint8_t>(PartType)];
    }

    static bool bReported = false;
    if (!bReported)
    {
        bReported = true;
        UE_LOG(LogFort, Error, TEXT("AFortPlayerState::CharacterParts has a form Core doesn't know, so Core leaves the player states' parts as they are"));
    }
    static UCustomCharacterPart* Unavailable = nullptr;
    Unavailable = nullptr;
    return Unavailable;
}

void AFortPlayerState::SetHeroType(UFortHero* Hero)
{
    SetHeroTypeOG(this, Hero);

#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !Hero || !HasCharacterParts())
    {
        return;
    }

    const EFortCustomPartType NumTypes = EFortCustomPartType::GetNumTypes();
    if (NumTypes == Reflection::InvalidEnumValue)
    {
        return;
    }

    for (uint8_t PartType = 0; PartType < NumTypes; ++PartType)
    {
        GetCharacterPart(EFortCustomPartType{ PartType }) = nullptr;
    }

    for (UCustomCharacterPart* Part : Hero->CharacterParts)
    {
        if (Part && Part->CharacterPartType < NumTypes)
        {
            GetCharacterPart(Part->CharacterPartType) = Part;
        }
    }

    // The hero's CharacterParts only holds the parts that were already loaded when the hero was made, and a dedicated
    // server loads no body or head for anything else: a Ninja such as HID_Ninja_SlashTail_UC_T01 came out with only its
    // charms. Its pawn class (PlayerPawn_Ninja) has no mesh of its own, so the server's pawn got no skeletal mesh and
    // no anim instance, played no montage and ran no root motion: reloads ended at once on the server (#102) and Dragon
    // Slash's movement was corrected away (#103). The specializations name every part; load the missing ones.
    for (UFortHeroSpecialization* Specialization : Hero->Specializations)
    {
        const TArray<TAssetPtr<UCustomCharacterPart>>* SpecializationParts = Specialization ? &static_cast<TArray<TAssetPtr<UCustomCharacterPart>>&>(Specialization->CharacterParts) : nullptr;
        for (int32_t Index = 0; SpecializationParts && Index < SpecializationParts->Num(); ++Index)
        {
            UCustomCharacterPart* Part = SoftElementAt(*SpecializationParts, Index).LoadSynchronous();
            if (Part && Part->CharacterPartType < NumTypes && !GetCharacterPart(Part->CharacterPartType) && (Part->GenderPermitted & CharacterGender) != 0)
            {
                GetCharacterPart(Part->CharacterPartType) = Part;
            }
        }
    }

    // A picked-up item flew down through the player's head (#96). Clients fly it to the backpack part's loot socket
    // (the pawn's 0x7CC3B0 -> 0x504CC0: the part's UCustomCharacterBackpackData::LootSocketName), coming in along the
    // socket's direction; with no backpack part it goes to the actor's location instead, along the pawn's down vector,
    // through a point PickupSplineOffsetRange[1] (175) above it (0x681660). Epic's parts chooser (1.7.2 0x5014B0,
    // UCustomPlayerComponent's ChoosePartsForHero, which the player state's ApplyCharacterCustomization calls, not
    // SetHeroType) gives a hero with no backpack, as every Battle Royale hero is, UFortGameData::DefaultBackpackCharacterPart
    // (NoBackpack: no mesh, the skeleton's LootEntryPosition socket on spine_04, behind the shoulders) when it permits
    // the hero's gender; Core's fill above had left the slot empty.
    const EFortCustomPartType BackpackType = EFortCustomPartType::GetBackpack();
    // 10.10 (CL-7955722) keeps it in UGameDataCosmetics.
    UCustomCharacterPart* DefaultBackpack = nullptr;
    if (BackpackType < NumTypes && !GetCharacterPart(BackpackType))
    {
        UFortAssetManager& AssetManager = UFortAssetManager::Get();
        if (UGameDataCosmetics* GameDataCosmetics = AssetManager.GetGameDataCosmetics())
        {
            DefaultBackpack = GameDataCosmetics->DefaultBackpackCharacterPart.LoadSynchronous();
        }
        else if (UFortGameData* GameData = AssetManager.GetGameData())
        {
            DefaultBackpack = GameData->DefaultBackpackCharacterPart.LoadSynchronous();
        }
    }
    if (DefaultBackpack)
    {
        if (DefaultBackpack->CharacterPartType == BackpackType && (DefaultBackpack->GenderPermitted & CharacterGender) != 0)
        {
            GetCharacterPart(BackpackType) = DefaultBackpack;
            UE_LOG(LogFort, Log, TEXT("SetHeroType: %s's hero has no backpack, it takes the default %s"), *GetName(), *DefaultBackpack->GetName());
        }
        else
        {
            UE_LOG(LogFort, Warning, TEXT("SetHeroType: %s doesn't take the default backpack %s"), *GetName(), *DefaultBackpack->GetName());
        }
    }

    OnRep_CharacterParts();
#endif
}

bool AFortPlayerState::CanApplyCharacterCustomization()
{
    return Natives::AFortPlayerState_ApplyCharacterCustomization != nullptr;
}

void AFortPlayerState::ApplyCharacterCustomization(AFortPlayerPawn* Pawn)
{
#if WITH_SERVER_CODE
    // 3.0 0xE75BB0, authority only: the player state's UCustomPlayerComponent (0xAC62A0) takes the hero that
    // AFortPlayerController::GetHero (vtable +0x1728) returns, the one whose id the player state holds, and sets the
    // CharacterGender and CharacterBodyType it points at (the body type from the hero's head part, ChoosePartsForHero
    // 0xAC6390) and the parts of that gender and body type, the default backpack when the hero has none. From 2.4.2 it
    // then reads the athena profile's favorite back bling (0xAC95F0) and puts on its parts that match both (0xAC6020).
    // Last it hands the parts to the pawn (vtable +0x700, 0xE94C20).
    if (Role != ROLE_Authority || !CanApplyCharacterCustomization())
    {
        return;
    }
    // 14.60: a bot's part list (0x2BFACD0) names the held weapon's EquippedCharacterParts only while the weapon's bIsEquippingWeapon
    // is on (a player's, 0x2BF9870, has a second condition), and OnEquip (0x2EAD9C0) comes here only then too.
    // PlayWeaponEquipAnimation sets it for as long as the equip montage runs, so a bot whose montage didn't play had no gauntlets,
    // and this call took them off (#1248: four bots with Doctor Doom's). On for the call.
    AFortWeapon* const Weapon = Pawn && Packed::Changelist() >= 14211474 && UFortWeaponItemDefinition::HasEquippedCharacterParts() ? static_cast<AFortWeapon*>(Pawn->CurrentWeapon) : nullptr;
    UFortWeaponItemDefinition* const HeldDefinition = Weapon ? static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData) : nullptr;
    const bool bKeepsParts = HeldDefinition && AFortWeapon::HasIsEquippingWeapon() && static_cast<const TArray<UCustomCharacterPart*>&>(HeldDefinition->EquippedCharacterParts).Num() > 0;
    const bool bWasEquipping = bKeepsParts && Weapon->bIsEquippingWeapon;
    if (bKeepsParts)
    {
        Weapon->bIsEquippingWeapon = true;
    }
    Natives::AFortPlayerState_ApplyCharacterCustomization(this, Pawn);
    if (bKeepsParts)
    {
        Weapon->bIsEquippingWeapon = bWasEquipping;
    }

    const EFortCustomPartType NumTypes = EFortCustomPartType::GetNumTypes();
    const auto PartOf = [this, NumTypes](EFortCustomPartType PartType) { return PartType < NumTypes && HasCharacterParts() ? GetCharacterPart(PartType) : nullptr; };
    // Later builds have no Charm among the parts (15.10 and 15.20: MiscOrTail in its place).
    UE_LOG(LogFort, Log, TEXT("ApplyCharacterCustomization: %s wears %s, %s, backpack %s, charm %s"), *GetName(), *GetNameSafe(PartOf(EFortCustomPartType::GetHead())),
        *GetNameSafe(PartOf(EFortCustomPartType::GetBody())), *GetNameSafe(PartOf(EFortCustomPartType::GetBackpack())), *GetNameSafe(PartOf(EFortCustomPartType{ EFortCustomPartType::StaticEnumInfo().FindValue(TEXT("Charm")) })));
#endif
}

void AFortPlayerState::RemoveStaleWeaponCharacterParts(AFortPlayerPawn* Pawn)
{
#if WITH_SERVER_CODE
    // 14.60: a weapon's EquippedCharacterParts are put among the player state's by ApplyCharacterCustomization (0x2BEE4C0),
    // which AFortWeapon's OnEquip (0x2EAD9C0) and OnUnEquip (0x2EB0340) call only for a weapon that has such parts, and only
    // with a controller and a pawn. A weapon that goes without that leaves its parts on, and the next one, if it has none of
    // its own, doesn't take them off: Iron Man's gauntlets stayed on She-Hulk's hands (#1247). As OnUnEquip does it.
    if (Role != ROLE_Authority || !Pawn || Packed::Changelist() < 14211474 || !UFortWeaponItemDefinition::HasEquippedCharacterParts() || !HasCharacterParts()
        || !CanApplyCharacterCustomization())
    {
        return;
    }
    // The parts seen on held weapons: only those are a weapon's to leave behind, an outfit's own stay out of it.
    static TArray<FWeakObjectPtr> WeaponParts;
    AFortWeapon* const Weapon = Pawn->CurrentWeapon;
    UFortWeaponItemDefinition* const WeaponDefinition = Weapon ? static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData) : nullptr;
    const TArray<UCustomCharacterPart*> HeldParts = WeaponDefinition ? static_cast<const TArray<UCustomCharacterPart*>&>(WeaponDefinition->EquippedCharacterParts) : TArray<UCustomCharacterPart*>();
    for (UCustomCharacterPart* const Part : HeldParts)
    {
        if (Part)
        {
            WeaponParts.AddUnique(FWeakObjectPtr(reinterpret_cast<UObject*>(Part)));
        }
    }
    const EFortCustomPartType NumTypes = EFortCustomPartType::GetNumTypes();
    for (uint8_t PartType = 0; PartType < static_cast<uint8_t>(NumTypes); ++PartType)
    {
        UCustomCharacterPart* const Part = GetCharacterPart(EFortCustomPartType{ PartType });
        if (!Part || HeldParts.Contains(Part) || !WeaponParts.Contains(FWeakObjectPtr(reinterpret_cast<UObject*>(Part))))
        {
            continue;
        }
        ApplyCharacterCustomization(Pawn);
        ForceNetUpdate();
        UE_LOG(LogFort, Log, TEXT("RemoveStaleWeaponCharacterParts: %s holds %s and still wore %s, now %s"), *GetName(), *GetNameSafe(WeaponDefinition), *GetNameSafe(Part),
            *GetNameSafe(GetCharacterPart(EFortCustomPartType{ PartType })));
        return;
    }
#endif
}

void AFortPlayerState::ApplyHeldWeaponCharacterParts(AFortPlayerPawn* Pawn)
{
#if WITH_SERVER_CODE
    // 14.60: for a bot too AFortWeapon::OnEquip runs ApplyCharacterCustomization (its bot branch, 0x2BEE8C0), whose part list
    // (0x2BFACD0) takes the current weapon's EquippedCharacterParts. The gauntlets of Doctor Doom and Iron Man are such a part
    // and nothing else: without it the hands stay bare (#1248).
    if (Role != ROLE_Authority || !Pawn || Packed::Changelist() < 14211474 || !UFortWeaponItemDefinition::HasEquippedCharacterParts() || !HasCharacterParts()
        || !CanApplyCharacterCustomization())
    {
        return;
    }
    AFortWeapon* const Weapon = Pawn->CurrentWeapon;
    UFortWeaponItemDefinition* const WeaponDefinition = Weapon ? static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData) : nullptr;
    if (!WeaponDefinition)
    {
        return;
    }
    const EFortCustomPartType NumTypes = EFortCustomPartType::GetNumTypes();
    for (UCustomCharacterPart* const Part : static_cast<const TArray<UCustomCharacterPart*>&>(WeaponDefinition->EquippedCharacterParts))
    {
        if (!Part || !(Part->CharacterPartType < NumTypes))
        {
            continue;
        }
        const bool bWorn = GetCharacterPart(Part->CharacterPartType) == Part;
        if (!bWorn)
        {
            ApplyCharacterCustomization(Pawn);
            ForceNetUpdate();
        }
        static int32_t Logged = 0;
        if (Logged < 30)
        {
            ++Logged;
            const EFortCustomPartType BackpackType = EFortCustomPartType::GetBackpack();
            UE_LOG(LogFort, Log, TEXT("ApplyHeldWeaponCharacterParts: %s holds %s, its %s was %s, now %s; backpack %s"), *GetName(), *GetNameSafe(WeaponDefinition), *GetNameSafe(Part),
                bWorn ? L"on" : L"missing", *GetNameSafe(GetCharacterPart(Part->CharacterPartType)), *GetNameSafe(BackpackType < NumTypes ? GetCharacterPart(BackpackType) : nullptr));
        }
        return;
    }
#endif
}

void AFortPlayerState::OnRep_CharacterParts()
{
    UFunction* Function = FindStaticFunction_OnRep_CharacterParts();
    Function = Function ? Function : FindStaticFunction_OnRep_CharacterData();
    if (!Function)
    {
        return;
    }
    Reflection::FParams Params(Function);
    Params.Call(this);
}

void AFortPlayerStateZone::ModifyStat(EFortReplicatedStat StatType, int32_t StatDelta, int32_t ScoreDelta, const FVector& Location)
{
    if (StatType == Reflection::InvalidEnumValue || (Natives::AFortPlayerStateZone_ModifyStatIndex < 0 && !Finder::ResolveBuildingLootLive()))
    {
        return;
    }
    using FModifyStat = void (*)(AFortPlayerStateZone* This, uint8_t StatType, int32_t StatDelta, int32_t ScoreDelta, const FVector* Location);
    const int32_t Before = GetStatValue(StatType, false);
    reinterpret_cast<FModifyStat>((*reinterpret_cast<void***>(this))[Natives::AFortPlayerStateZone_ModifyStatIndex])(this, StatType, StatDelta, ScoreDelta, &Location);

    // 11.00's ModifyStat (CL-9562734 RVA 0x1B9C3B0) changes the stats only while the game state is an AFortGameStatePvE:
    // in Battle Royale it returns before adding, so a match's Wood/Stone/MetalGathered and ContainersLooted stayed 0 (the
    // end-of-match screen's Materials Gathered). Epic's Battle Royale never calls it for these; the stat's own slot in
    // ReplicatedStats_Zone, which SetStat writes and the match report reads, takes the delta here when the native left it.
    if (StatDelta != 0 && GetStatValue(StatType, false) == Before)
    {
        AddZoneStat(StatType, StatDelta, ScoreDelta);
    }
}

void AFortPlayerStateZone::AddAccumulatedItem(UFortItemDefinition* ItemDefinition, int32_t Delta)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !ItemDefinition || Delta == 0)
    {
        return;
    }

    TStructArray<FAccumulatedItemEntry>& Items = AccumulatedItems;
    int32_t Index = 0;
    while (Index < Items.Num() && static_cast<UFortItemDefinition*>(Items[Index].ItemDefinition) != ItemDefinition)
    {
        ++Index;
    }
    if (Index == Items.Num())
    {
        if (Delta < 0)
        {
            return;
        }
        FAccumulatedItemEntry& NewEntry = Items.AddDefaulted();
        NewEntry.ItemDefinition = ItemDefinition;
    }

    FAccumulatedItemEntry& Entry = Items[Index];
    Entry.Quantity = Entry.Quantity + Delta;
    if (Entry.Quantity <= 0)
    {
        Items.RemoveAt(Index);
    }

    ForceNetUpdate();
    OnRep_AccumulatedItems();
#endif
}

void AFortPlayerStateZone::OnRep_AccumulatedItems()
{
    Reflection::FParams Params(StaticFunction_OnRep_AccumulatedItems());
    Params.Call(this);
}

void AFortPlayerStateZone::MulticastTriggerOnGadgetTrackedAttributeDestroyedFX(const UFortGadgetItemDefinition* GadgetItemDefinition)
{
    UFunction* Function = FindStaticFunction_MulticastTriggerOnGadgetTrackedAttributeDestroyedFX();
    Reflection::FParams Params(Function);
    if (Function && Params.Set(L"GadgetItemDefinition", reinterpret_cast<UObject*>(const_cast<UFortGadgetItemDefinition*>(GadgetItemDefinition))))
    {
        Params.Call(this);
    }
}

#if WITH_SERVER_CODE
static FString NameOrNone(const UObject* Object)
{
    return Object ? Object->GetName() : FString(TEXT("None"));
}

// Called when a player boards a special event's bus with the pawn they had during the show. Removes the pawn the way
// AFortGameModeAthena::StartAircraftPhase removes a boarding player's warmup pawn: destroys it, then UnPossess.
// 12.61's Device (Playlist_Fritter_40) ends with AFortAthenaMutator_SpecialEvent::PlacePlayersInAircraft
// (0x1B184A0; 21.40 0x145f692d0). It boards everyone onto its own bus during SafeZones and doesn't touch the pawns.
// The controller kept its living pawn for the whole ride. Its client showed and drove that pawn through the aircraft's
// camera mode (AthenaAircraft_CameraMode_C, about 20 m out) until the jump: Core's Net line had the server's view target
// on the bus and the client's camera 22-24 m from its own pawn (owner's runs, Server_log_18656 and 19884).
// Epic's normal bus never has a pawn aboard, and the jump's ServerRestartPlayer gives the player a new one.
// Best guess: no Epic code found for this. Epic's server likely removes the pawn in server-only code that the client
// exe left out.
static void RemoveSpecialEventBoardingPawn(AFortPlayerStateZone* PlayerState)
{
    AFortPlayerControllerAthena* const Controller = PlayerState ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(PlayerState->GetOwner())) : nullptr;
    APawn* const Pawn = Controller ? Controller->GetPawn() : nullptr;
    // The normal bus boards with no pawn: StartAircraftPhase has already taken the warmup pawn.
    if (!Pawn)
    {
        return;
    }
    UWorld* const World = PlayerState->GetWorld();
    AFortAthenaMutator_SpecialEvent* const SpecialEvent = AFortAthenaMutator_SpecialEvent::GetCurrent(World);
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    // EventAircraft is the 21.40 PDB's name for the member (+0x548; 12.61 +0x380). Only its OnRep is called OnRep_Aircraft.
    AActor* const EventAircraft = SpecialEvent && AFortAthenaMutator_SpecialEvent::HasEventAircraft() ? static_cast<AActor*>(SpecialEvent->EventAircraft) : nullptr;
    if (!EventAircraft || !GameState || GameState->GamePhase <= EAthenaGamePhase::GetAircraft())
    {
        UE_LOG(LogFortPlayerController, Log, TEXT("Special event bus: %s boards an aircraft with its pawn %s, which is left: special event mutator %s, its EventAircraft %s (member %s), game phase %d"),
            *Controller->GetName(), *Pawn->GetName(), *NameOrNone(SpecialEvent), *NameOrNone(EventAircraft),
            AFortAthenaMutator_SpecialEvent::HasEventAircraft() ? L"reflected" : L"not reflected", GameState ? static_cast<int32_t>(GameState->GamePhase) : -1);
        return;
    }
    UClass* const AircraftClass = UFortControllerComponent_Aircraft::StaticClass();
    const TArray<UActorComponent*> Components = AircraftClass ? Controller->GetComponentsByClass(AircraftClass) : TArray<UActorComponent*>();
    const UFortControllerComponent_Aircraft* const Component = Components.Num() > 0 ? reinterpret_cast<const UFortControllerComponent_Aircraft*>(Components[0]) : nullptr;
    const AActor* const ViewTarget = Natives::AController_GetViewTargetIndex >= 0 ? Controller->GetViewTarget() : nullptr;
    UE_LOG(LogFortPlayerController, Log, TEXT("Special event bus: %s boards %s with its pawn %s (view target %s, in aircraft %s): the pawn is destroyed, as the normal bus's StartAircraftPhase destroys a warmup pawn"),
        *Controller->GetName(), *EventAircraft->GetName(), *Pawn->GetName(), *NameOrNone(ViewTarget), Component ? (Component->IsInAircraft() ? L"yes" : L"no") : L"no component");
    Pawn->K2_DestroyActor();
    if (Controller->GetPawn())
    {
        Controller->UnPossess();
    }
}
#endif

void AFortPlayerStateZone::ServerSetInAircraft_Implementation(bool bNewInAircraft)
{
#if WITH_SERVER_CODE
    // On the server, EnterAircraft and ExitAircraft set the player state's bit themselves, just before they call this
    // (12.61 0x2418CC0), so Core sets nothing here.
    if (bNewInAircraft)
    {
        RemoveSpecialEventBoardingPawn(this);
    }
#endif
}

void AFortPlayerStateZone::ServerSetInAircraft_ImplementationHK(AFortPlayerStateZone* This, bool bNewInAircraft)
{
    This->ServerSetInAircraft_Implementation(bNewInAircraft);
}

void AFortPlayerStateZone::HookVTables()
{
#if WITH_SERVER_CODE
    // 10.40 declares the RPC on AFortPlayerStateAthena; 12.61 moved it to AFortPlayerStateZone. The slot is read from the
    // exec (12.61 0x2A84C90: the _Validate at +0x7F0, the _Implementation at +0x7F8). 10.40's slot (259) holds the shared
    // empty function, as 21.40's client body is a stub; each build's slot is checked here before it is swapped.
    UClass* const AthenaClass = Configuration::Get().IsBattleRoyale() ? AFortPlayerStateAthena::StaticClass() : nullptr;
    UFunction* Function = AthenaClass ? FindStaticFunction_ServerSetInAircraft() : nullptr;
    if (AthenaClass && !Function)
    {
        Function = AthenaClass->FindFunctionByName(FName(TEXT("ServerSetInAircraft"), FNAME_Find));
    }
    UObject* const AthenaDefault = Function ? AthenaClass->GetDefaultObject(false) : nullptr;
    const int32_t Index = AthenaDefault ? Finder::ImplementationIndex(Function) : -1;
    void* const Stripped = Index >= 0 ? (*reinterpret_cast<void***>(AthenaDefault))[Index] : nullptr;
    if (!Stripped)
    {
        return;
    }
    if (!Finder::IsStubFunction(reinterpret_cast<uintptr_t>(Stripped)))
    {
        UE_LOG(LogFortPlayerController, Log, TEXT("Finder: AFortPlayerStateZone::ServerSetInAircraft_Implementation (slot 0x%X) has the build's own body"), Index);
        return;
    }
    int32_t Restored = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* const Class = *It;
        UObject* const ClassDefault = Class->IsChildOf(AthenaClass) ? Class->GetDefaultObject(false) : nullptr;
        void** const VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Stripped)
        {
            Restored += Hooks::SwapVTable(L"AFortPlayerStateZone::ServerSetInAircraft_Implementation", VTable, Index, reinterpret_cast<void*>(&ServerSetInAircraft_ImplementationHK)) ? 1 : 0;
        }
    }
    UE_LOG(LogFortPlayerController, Log, TEXT("Finder: AFortPlayerStateZone::ServerSetInAircraft_Implementation (slot 0x%X) is stripped, restored in %d classes"), Index, Restored);
#endif
}

int32_t AFortPlayerState::GetStat(EFortReplicatedStat StatType, bool bCampaign)
{
    return Natives::AFortPlayerState_GetStatIndex >= 0 ? CallVirtual<int32_t>(this, Natives::AFortPlayerState_GetStatIndex, static_cast<int32_t>(StatType), bCampaign) : 0;
}

int32_t AFortPlayerState::GetStatValue(EFortReplicatedStat StatType, bool bCampaign)
{
    Reflection::FMemberInfo& Stats = bCampaign ? Member_ReplicatedStats_Campaign : Member_ReplicatedStats_Zone;
    UScriptStruct* const StatStruct = FReplicatedStatValues::StaticStruct();
    if (StatType == Reflection::InvalidEnumValue || StatType >= EFortReplicatedStat::GetNone() || !Stats.IsAvailable() || !StatStruct)
    {
        return 0;
    }
    uint8_t* const FirstStat = &Reflection::AccessMember<uint8_t>(this, Stats);
    return reinterpret_cast<FReplicatedStatValues*>(FirstStat + static_cast<size_t>(StatType) * StatStruct->GetStructureSize())->StatValue;
}

void AFortPlayerState::AddZoneStat(EFortReplicatedStat StatType, int32_t StatDelta, int32_t ScoreDelta)
{
    Reflection::FMemberInfo& Stats = Member_ReplicatedStats_Zone;
    UScriptStruct* const StatStruct = FReplicatedStatValues::StaticStruct();
    if (StatType == Reflection::InvalidEnumValue || StatType >= EFortReplicatedStat::GetNone() || !Stats.IsAvailable() || !StatStruct)
    {
        return;
    }
    uint8_t* const FirstStat = &Reflection::AccessMember<uint8_t>(this, Stats);
    FReplicatedStatValues* Slot = reinterpret_cast<FReplicatedStatValues*>(FirstStat + static_cast<size_t>(StatType) * StatStruct->GetStructureSize());
    Slot->StatValue += StatDelta;
    Slot->ScoreValue += ScoreDelta;
    ForceNetUpdate();
}

bool AFortPlayerState::HasFinalizingExperience()
{
    return Member_bIsFinalizingExperience.IsAvailable();
}

int32_t AFortPlayerState::RemoveUnscoredExperienceDeltas()
{
    int32_t Removed = 0;
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !FFortExperienceDelta::HasFinalXpUpdate())
    {
        return 0;
    }

    TStructArray<FFortExperienceDelta>& Deltas = ExperienceDeltas;
    for (int32_t Index = Deltas.Num() - 1; Index >= 0; --Index)
    {
        if (!Deltas[Index].IsInitialized())
        {
            Deltas.RemoveAt(Index);
            ++Removed;
        }
    }
    if (Removed > 0)
    {
        ForceNetUpdate();
    }
#endif
    return Removed;
}

bool AFortPlayerState::CanSetHomeActor()
{
    return Natives::AFortPlayerState_SetHomeActor != nullptr;
}

void AFortPlayerState::SetHomeActor(AActor* NewHomeActor)
{
    if (Natives::AFortPlayerState_SetHomeActor)
    {
        Natives::AFortPlayerState_SetHomeActor(this, NewHomeActor);
    }
}

void AFortPlayerState::Hook()
{
    // SetHeroType is intact (21.40 names it SetHeroTypeAndGender) and has never set parts: on authority it sets only
    // HeroType and CharacterGender (1.7.2 +0x873D40, 7.40 +0x14A9850, 12.61 +0x24189A0). Its one caller is the
    // player state's SetHero (12.61 +0x24185E0, slot 0x760; 21.40 0x14AC66270), which then sets HeroId and calls
    // OnRep_HeroType. Epic's parts come from AFortPlayerState::ApplyCharacterCustomization (1.7.2 +0x844F60 without its
    // log strings, 12.61 +0x23F6CA0), reached on authority through the player state's no-argument virtual (12.61 slot
    // 0x728, +0x23F7A00: the owner's pawn, then ApplyCharacterCustomization; 1.7.2 +0x8454B0; AFortPlayerStateAthena
    // has an empty function there). The server code that calls that virtual once the hero is set is compiled out
    // whole on every build checked (1.7.2, 7.40, 12.00, 12.61; 21.40's client PDB too): no code in the exe calls it
    // for a hero (12.61: only the homebase UI's backpack toggles), no stub is left to restore, and SetHero's only
    // broadcast, OnRep_HeroType's native OnHeroTypeReplicated (12.61 +0x410), is per player state and passes only
    // the unique id. So the parts fill stays on SetHeroType's exit, the point right after the hero type and gender
    // are set, as Core's stand-in for that stripped call; Battle Royale then runs Epic's ApplyCharacterCustomization
    // from TrySetHeroImplementation (1.9 on), which replaces these parts.
    Hooks::Detour(L"AFortPlayerState::SetHeroType", reinterpret_cast<void*>(Natives::AFortPlayerState_SetHeroType), &SetHeroTypeHK, &SetHeroTypeOG);
}

void AFortPlayerState::SetHeroTypeHK(AFortPlayerState* This, UFortHero* Hero)
{
    This->SetHeroType(Hero);
}

AFortPlayerPawn* AFortPlayerState::GetCurrentPawn() const
{
    UFunction* Function = FindStaticFunction_GetCurrentPawn();
    Reflection::FParams Params(Function);
    return Function && Params.Call(const_cast<AFortPlayerState*>(this)) ? Params.Take<AFortPlayerPawn*>(L"ReturnValue") : nullptr;
}

namespace
{
    // AFortPlayerStateAthena::ResetTeamMemberStateTimer for each player who called out: the member (13.00 +0xD78) is not
    // reflected, and its place was only read on 7.40, 10.40, 12.61 and 13.00.
    struct FResetTeamMemberStateTimer
    {
        TWeakObjectPtr<AFortPlayerStateAthena> Owner;
        FTimerHandle Handle;
    };
}

static TArray<FResetTeamMemberStateTimer> ResetTeamMemberStateTimers;

static FTimerHandle& ResetTeamMemberStateTimerOf(AFortPlayerStateAthena* PlayerState)
{
    const TWeakObjectPtr<AFortPlayerStateAthena> WeakState(PlayerState);
    for (int32_t Index = ResetTeamMemberStateTimers.Num() - 1; Index >= 0; --Index)
    {
        if (!ResetTeamMemberStateTimers[Index].Owner.Get(true))
        {
            ResetTeamMemberStateTimers.RemoveAt(Index);
        }
    }
    for (FResetTeamMemberStateTimer& Entry : ResetTeamMemberStateTimers)
    {
        if (Entry.Owner == WeakState)
        {
            return Entry.Handle;
        }
    }
    return ResetTeamMemberStateTimers[ResetTeamMemberStateTimers.Add({ WeakState, FTimerHandle() })].Handle;
}

void AFortPlayerStateAthena::SetTeamMemberState(uint8_t NewState)
{
#if WITH_SERVER_CODE
    // 21.40 0x1491AAC60: the state, then ResetTeamMemberState one second later. The OnRep is the clients' (13.00
    // 0x1E4BE60) and keeps the callout on their HUD for three seconds. Run here, as Core did, its timer held the state
    // for those three, so the same callout again (the wheel's MinQuickChatCooldown is one second) changed nothing to
    // replicate and the squad never saw it.
    UWorld* World = GetWorld();
    if (!HasTeamMemberState() || Role != ROLE_Authority || !World || static_cast<uint8_t>(ReplicatedTeamMemberState) == NewState)
    {
        return;
    }
    constexpr float ResetDelay = 1.0f;
    ReplicatedTeamMemberState = NewState;
    World->GetTimerManager().SetTimer(ResetTeamMemberStateTimerOf(this), FTimerDelegate::CreateUObject(this, &AFortPlayerStateAthena::ResetTeamMemberState), ResetDelay, false);
    ForceNetUpdate();
#endif
}

void AFortPlayerStateAthena::ResetTeamMemberState()
{
#if WITH_SERVER_CODE
    // 21.40 0x1491A7A90, 13.00 0x1E522D0: the server's half. Sent at once, so that a callout right after it is a change.
    if (HasTeamMemberState() && Role == ROLE_Authority)
    {
        ReplicatedTeamMemberState = static_cast<uint8_t>(0);
        ForceNetUpdate();
    }
#endif
}

uint8_t AFortPlayerStateAthena::InlinedToDeathCause(const FGameplayTagContainer& InTags, bool bWasDBNO)
{
    // 1.9 (CL-3757339) inlines the tags-to-cause mapping in AFortPlayerControllerAthena's pawn-death handler (0x42DB20)
    // and in AFortPlayerPawnAthena's DBNO handling (0x439020), in this order. The global tags are FortGlobals' (0x5D9730),
    // the weapon tags are the ones the pawn (0x416E10) and the controller request. A tag matches a damage tag or its
    // parent (HasTag). 1.8.2 has no grenade, launcher or trap cause but Heavy (Weapon.ranged.heavy); a cause the build's
    // EDeathCause doesn't have is skipped. Nothing matched: Unspecified, as 1.9.1's function (0x43AE20) returns.
    const auto Matches = [&InTags](const wchar_t* TagName)
    {
        const FName Name(TagName, FNAME_Find);
        return !Name.IsNone() && InTags.HasTag(FGameplayTag{ Name });
    };
    if (Matches(L"Gameplay.Damage.Environment.Falling"))
    {
        return bWasDBNO ? EDeathCause::GetDBNOTimeout() : EDeathCause::GetFallDamage();
    }
    if (Matches(L"Gameplay.Damage.OutsideSafeZone"))
    {
        return bWasDBNO ? EDeathCause::GetDBNOTimeout() : EDeathCause::GetOutsideSafeZone();
    }
    if (Matches(L"Gameplay.Damage.DBNOBleedOut"))
    {
        return EDeathCause::GetDBNOTimeout();
    }
    static constexpr TPair<const wchar_t*, const wchar_t*> WeaponCauses[] = {
        { L"Weapon.Melee", L"Melee" },
        { L"Weapon.ranged.pistol", L"Pistol" },
        { L"Weapon.ranged.smg", L"SMG" },
        { L"Weapon.ranged.shotgun", L"Shotgun" },
        { L"Weapon.ranged.assault", L"Rifle" },
        { L"Weapon.ranged.sniper", L"Sniper" },
        { L"Weapon.ranged.heavy.grenade", L"Grenade" },
        { L"Weapon.ranged.heavy.grenade_launcher", L"GrenadeLauncher" },
        { L"Weapon.ranged.heavy.rocket_launcher", L"RocketLauncher" },
        { L"trap", L"Trap" },
        { L"Weapon.ranged.heavy", L"Heavy" },
    };
    for (const auto& [TagName, CauseName] : WeaponCauses)
    {
        const uint8_t Cause = EDeathCause::StaticEnumInfo().FindValue(CauseName);
        if (Cause != Reflection::InvalidEnumValue && Matches(TagName))
        {
            return Cause;
        }
    }
    return EDeathCause::GetUnspecified();
}

int32_t AFortPlayerStateAthena::GetSecondsAlive()
{
#if WITH_SERVER_CODE
    if ((!Natives::AFortPlayerStateAthena_StrippedGetSecondsAliveCalls[0] && !Natives::AFortPlayerStateAthena_SecondsAliveStoreCalls[0]) || !HasTimeOfPawnCreation())
    {
        return Natives::AFortPlayerStateAthena_GetSecondsAlive ? Natives::AFortPlayerStateAthena_GetSecondsAlive(this) : static_cast<int32_t>(SecondsAlive);
    }
    // The team placement asks for each player of the team: one who is out keeps the time they went out with.
    AFortPlayerControllerAthena* const Controller = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(GetOwner()));
    UWorld* const World = GetWorld();
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (!Controller || !Controller->bMarkedAlive || !GameState)
    {
        return SecondsAlive;
    }
    // Not out of the bus yet, or a mode without one: from the aircraft phase's start, as 8.30 counts for everybody.
    const int32_t AircraftStart = AFortGameStateAthena::HasAircraftStartTime() ? static_cast<int32_t>(static_cast<float>(GameState->AircraftStartTime)) : 0;
    int32_t Start = FMath::Max<int32_t>(TimeOfPawnCreation, AircraftStart);
    // A playlist without a bus (Operation: Payload, Infiltration and Knockout: NoAircraft) leaves AircraftStartTime at -1,
    // and 14.10 no TimeOfPawnCreation either: everybody was 0 s alive, without the XP for the time played. From the end of
    // the warmup there, or the player's own later join. Not in Creative and Party Royale, which have no match to survive.
    const UFortPlaylistAthena* const Playlist = AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    if (Start <= 0 && AFortGameStateAthena::HasWarmupCountdown() && GameState->GamePhase > EAthenaGamePhase::GetWarmup() && static_cast<float>(GameState->WarmupCountdownEndTime) > 0.0f
        && Playlist && !Playlist->IsSocialGameType() && !AFortPlayerControllerAthena::IsCreativeMatch(this))
    {
        const float JoinTime = AActor::FindStaticFunction_GetGameTimeSinceCreation() ? World->GetTimeSeconds() - GetGameTimeSinceCreation() : 0.0f;
        Start = static_cast<int32_t>(FMath::Max(static_cast<float>(GameState->WarmupCountdownEndTime), JoinTime));
    }
    const int32_t Now = static_cast<int32_t>(World->GetTimeSeconds());
    if (Start <= 0 || Now <= Start)
    {
        return SecondsAlive;
    }
    // Core's: the time returned is stored, so the next count starts here. The game writes the time again for most
    // respawns, but not for each (0x12FB4D2), and a win can ask twice.
    TimeOfPawnCreation = Now;
    return SecondsAlive + (Now - Start);
#else
    return SecondsAlive;
#endif
}

int32_t AFortPlayerStateAthena::GetSecondsAliveCall(AFortPlayerStateAthena* This)
{
    return This->GetSecondsAlive();
}

// 16.00: the win and the team placement store no time of their own, so it is stored with the place. Who is out already
// keeps theirs (GetSecondsAlive).
static void SetTeamPlaceAndSecondsAlive(AFortPlayerControllerAthena* Controller, int32_t Place)
{
    Natives::AFortPlayerControllerAthena_SetTeamPlace(Controller, Place);
    if (AFortPlayerStateAthena* const PlayerState = Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr)
    {
        PlayerState->SecondsAlive = PlayerState->GetSecondsAlive();
    }
}

void AFortPlayerStateAthena::HookSecondsAliveCalls()
{
#if WITH_SERVER_CODE
    if (!HasTimeOfPawnCreation())
    {
        return;
    }
    for (uint8_t* const Call : Natives::AFortPlayerStateAthena_StrippedGetSecondsAliveCalls)
    {
        if (Call)
        {
            Hooks::RedirectCall(L"AFortPlayerStateAthena::GetSecondsAlive", Call, reinterpret_cast<void*>(&GetSecondsAliveCall));
        }
    }
    for (uint8_t* const Call : Natives::AFortPlayerStateAthena_SecondsAliveStoreCalls)
    {
        if (Call)
        {
            Hooks::RedirectCall(L"AFortPlayerControllerAthena::SetTeamPlace (SecondsAlive)", Call, reinterpret_cast<void*>(&SetTeamPlaceAndSecondsAlive));
        }
    }
#endif
}

void AFortPlayerStateAthena::SetBotUniqueIdToUniqueId()
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !HasBotUniqueId() || !bIsABot || !UniqueId.IsValid())
    {
        return;
    }
    const FUniqueNetIdRepl& Id = GetMember_UniqueId();
    FUniqueNetIdRepl& BotId = GetMember_BotUniqueId();
    if (BotId.ToString() != Id.ToString())
    {
        FUniqueNetIdRepl::StaticStruct()->CopyScriptStruct(&BotId, &Id);
    }
#endif
}

void AFortPlayerStateAthena::ClearDeathInfo()
{
#if WITH_SERVER_CODE
    if (!HasEliminator() || Role != ROLE_Authority)
    {
        return;
    }
    FDeathInfo& Info = DeathInfo;
    Info.FinisherOrDowner = nullptr;
    // RespawnPlayerAfterDeath's own (15.21 0x218B630) clears both.
    if (FDeathInfo::HasDowner())
    {
        Info.Downer = nullptr;
    }
    Info.bDBNO = false;
    Info.DeathCause = EDeathCause::GetUnspecified();
    if (FDeathInfo::HasDistance())
    {
        Info.Distance = 0.0f;
    }
    if (FDeathInfo::HasDeathLocation())
    {
        Info.DeathLocation = FVector(0.0f, 0.0f, 0.0f);
    }
    if (FDeathInfo::HasInitialized())
    {
        Info.bInitialized = false;
    }
    if (FDeathInfo::HasDeathCircumstance())
    {
        Info.DeathCircumstance = 0;
    }
    ForceNetUpdate();
#endif
}

void AFortPlayerStateAthena::SetDeathInfo(const FDeathInfo& InDeathInfo)
{
    if (Natives::AFortPlayerStateAthena_SetDeathInfo)
    {
        Natives::AFortPlayerStateAthena_SetDeathInfo(this, InDeathInfo);
        return;
    }
#if WITH_SERVER_CODE
    // 10.00's copy inlined in the pawn's DBNO handling (0x12614D0, 0x1261D02 to 0x1261D96): the fields over the player
    // state's, DeathTags by FGameplayTagContainer's assignment (0x2D08EA0), the unreflected byte at +0x48 (the game
    // mode's respawn answer at the knock; the fields here start from the stored info, so it stays as stored), then
    // bInitialized, ForceNetUpdate (slot 0xB8), and the replay's record of the death (0x1245550) while the world's
    // UDemoNetDriver records (0x2FB19F0).
    if (!Natives::AFortPlayerStateAthena_SetDeathInfoInlined || !HasSetDeathInfo())
    {
        return;
    }
    FDeathInfo& Stored = DeathInfo;
    FDeathInfo::StaticStruct()->CopyScriptStruct(&Stored, &InDeathInfo);
    Stored.bInitialized = true;
    ForceNetUpdate();
    UWorld* World = GetWorld();
    UObject* DemoNetDriver = World ? reinterpret_cast<UObject*>(static_cast<UDemoNetDriver*>(World->DemoNetDriver)) : nullptr;
    if (DemoNetDriver && Natives::UDemoNetDriver_IsRecording && Natives::UDemoNetDriver_IsRecording(DemoNetDriver) && Natives::AFortPlayerStateAthena_RecordDeathForReplay)
    {
        Natives::AFortPlayerStateAthena_RecordDeathForReplay(this);
    }
#endif
}

// Who downed a player counts as the one who eliminated them, as everywhere.
void AFortPlayerStateAthena::BroadcastPawnDied(AFortPawn* DeadPawn, AFortPlayerStateAthena* Eliminator, AActor* DamageCauser, float Damage)
{
#if WITH_SERVER_CODE
    if (!Member_OnPawnDiedDelegate.IsAvailable() || !FPawnDamageData::StaticStruct())
    {
        return;
    }
    // The signature's one parameter, by reference, so the struct's memory is the parameters'.
    FStructOnScope PawnDamageInfo(FPawnDamageData::StaticStruct());
    FPawnDamageData& Data = *reinterpret_cast<FPawnDamageData*>(PawnDamageInfo.GetStructMemory());
    Data.DamagedActor = reinterpret_cast<AActor*>(DeadPawn);
    Data.Damage = Damage;
    Data.InstigatedBy = Eliminator ? Cast<AController>(reinterpret_cast<UObject*>(Eliminator->GetOwner())) : nullptr;
    Data.DamageCauser = DamageCauser;
    const FMulticastScriptDelegate& Delegate = OnPawnDiedDelegate;
    if (Delegate.IsBound())
    {
        UE_LOG(LogFort, Log, TEXT("OnPawnDiedDelegate: %s is out, a bounty waited for it"), *GetName());
    }
    Delegate.ProcessMulticastDelegate(PawnDamageInfo.GetStructMemory());
#endif
}

AActor* AFortPlayerStateAthena::StoreDeath(AFortPawn* DeadPawn, AController* InstigatedBy)
{
#if WITH_SERVER_CODE
    // Built apart from the stored info and handed whole to the player state's store, as AFortPlayerControllerAthena's
    // death handler does a player's: the fields it leaves alone are stored as they were.
    FDeathInfo& StoredDeathInfo = DeathInfo;
    const uint8_t* const Stored = reinterpret_cast<const uint8_t*>(&StoredDeathInfo);
    TArray<uint8_t> NewDeathInfo;
    const int32_t InfoSize = FDeathInfo::StaticStruct()->GetStructureSize();
    NewDeathInfo.AddUninitialized(InfoSize);
    FMemory::Memcpy(NewDeathInfo.GetData(), Stored, InfoSize);
    FDeathInfo& NewInfo = *reinterpret_cast<FDeathInfo*>(NewDeathInfo.GetData());
    const bool bHasTags = AFortPawn::HasDeathTags();
    const FGameplayTagContainer NoTags;
    const FGameplayTagContainer& DamageTags = bHasTags ? static_cast<const FGameplayTagContainer&>(DeadPawn->DeathTags) : NoTags;
    if (HasToDeathCause())
    {
        NewInfo.DeathCause = ToDeathCause(DeadPawn, DamageTags, DeadPawn->bIsDBNO);
    }
    // One finished while down is the downer's elimination, as a player's is (the game hands a player's handler the
    // Downer): the knock stored the downer (0x13A6BE0, FinisherOrDowner and Downer both).
    const bool bWasKnocked = FDeathInfo::HasInitialized() && StoredDeathInfo.bInitialized && StoredDeathInfo.bDBNO && DeadPawn->bIsDBNO;
    AActor* const KnockDowner = bWasKnocked ? (FDeathInfo::HasDowner() && StoredDeathInfo.Downer ? static_cast<AActor*>(StoredDeathInfo.Downer) : static_cast<AActor*>(StoredDeathInfo.FinisherOrDowner)) : nullptr;
    AFortPlayerStateAthena* const InstigatorState = InstigatedBy ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(InstigatedBy->PlayerState))) : nullptr;
    AActor* Eliminator = KnockDowner ? KnockDowner : reinterpret_cast<AActor*>(InstigatorState);
    // From 6.20 FinisherOrDowner takes any actor: an instigator without a player state is named by its pawn.
    if (!Eliminator && InstigatedBy && FDeathInfo::FinisherOrDownerIsAnyActor())
    {
        Eliminator = reinterpret_cast<AActor*>(InstigatedBy->GetPawn());
    }
    NewInfo.FinisherOrDowner = Eliminator ? Eliminator : reinterpret_cast<AActor*>(this);
    if (FDeathInfo::HasDowner())
    {
        NewInfo.Downer = Eliminator;
    }
    NewInfo.bDBNO = false;
    if (FDeathInfo::HasDistance())
    {
        AFortPlayerStateAthena* const EliminatorState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Eliminator));
        APawn* const EliminatorPawn = EliminatorState && EliminatorState != this ? reinterpret_cast<APawn*>(EliminatorState->GetCurrentPawn()) : nullptr;
        NewInfo.Distance = AFortPlayerPawnAthena::GetDeathInfoDistance(DeadPawn, EliminatorPawn, DamageTags);
    }
    if (FDeathInfo::HasDeathLocation())
    {
        NewInfo.DeathLocation = DeadPawn->GetTransform().GetLocation();
    }
    if (FDeathInfo::HasDeathCircumstance() && Natives::AFortPlayerPawnAthena_GetDeathCircumstance)
    {
        NewInfo.DeathCircumstance = Natives::AFortPlayerPawnAthena_GetDeathCircumstance(Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(DeadPawn)));
    }
    if (FDeathInfo::HasDeathTags() && bHasTags)
    {
        // The store copies the tags into the player state's; this raw copy only points at the pawn's for that copy.
        FMemory::Memcpy(&static_cast<FGameplayTagContainer&>(NewInfo.DeathTags), &DamageTags, sizeof(FGameplayTagContainer));
    }
    FGameplayTagContainer FinisherTags;
    FGameplayTagContainer VictimTags;
    if (FDeathInfo::HasPawnTags())
    {
        AFortPlayerStateAthena* const FinisherState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Eliminator));
        FDeathInfo::GetPawnTags(FinisherState && FinisherState != this ? static_cast<AFortPawn*>(FinisherState->GetCurrentPawn()) : Cast<AFortPawn>(reinterpret_cast<UObject*>(Eliminator)), FinisherTags);
        FDeathInfo::GetPawnTags(DeadPawn, VictimTags);
        FMemory::Memcpy(&static_cast<FGameplayTagContainer&>(NewInfo.FinisherOrDownerTags), &FinisherTags, sizeof(FGameplayTagContainer));
        FMemory::Memcpy(&static_cast<FGameplayTagContainer&>(NewInfo.VictimTags), &VictimTags, sizeof(FGameplayTagContainer));
    }
    SetDeathInfo(NewInfo);

    AFortPlayerStateAthena* const KillerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Eliminator));
    if (KillerState && KillerState != this)
    {
        KillerState->ClientReportKill(this);
    }
    BroadcastPawnDied(DeadPawn, KillerState, nullptr, 0.0f);
    return Eliminator;
#else
    return nullptr;
#endif
}

void AFortPlayerStateAthena::StoreDBNO(AFortPawn* DownedPawn, AFortPlayerStateAthena* InDowner, const FGameplayTagContainer& DamageTags)
{
#if WITH_SERVER_CODE
    if (!DownedPawn || !HasEliminator() || !HasToDeathCause())
    {
        return;
    }
    if (!FDeathInfo::HasInitialized())
    {
        // Before 4.4 the death report is these fields alone (1.10 0x4528F0): DeathCause from the hit's damage tags, bDBNO, the
        // downer's player state as Killer. OnRep_DeathInfo (1.10 0x4878B0) writes the kill feed's knock line from them.
        DeathInfo.DeathCause = ToDeathCause(DownedPawn, DamageTags, false);
        DeathInfo.bDBNO = true;
        DeathInfo.FinisherOrDowner = InDowner && InDowner != this ? InDowner : nullptr;
        if (FDeathInfo::HasDistance())
        {
            DeathInfo.Distance = 0.0f;
        }
        ForceNetUpdate();
        return;
    }
    // 4.4 to 5.40, whose store Core doesn't look for: their squad bar reads the pawn's bIsDBNO.
    if (!HasSetDeathInfo())
    {
        return;
    }
    // 9.41 (CL-7609292) 0x11F3750, from 0x11F3D87: the knock's info, built apart, goes to the player state's store
    // (0x11E3230, called at 0x11F3F40 and nowhere else). UAthenaRemotePlayerViewData::GetIsDBNO (0x37D67C0) is
    // bInitialized && bDBNO (0x11E3B00), never the pawn's bIsDBNO.
    FDeathInfo& StoredDeathInfo = DeathInfo;
    TArray<uint8_t> NewDeathInfo;
    const int32_t InfoSize = FDeathInfo::StaticStruct()->GetStructureSize();
    NewDeathInfo.AddUninitialized(InfoSize);
    FMemory::Memcpy(NewDeathInfo.GetData(), &StoredDeathInfo, InfoSize);
    FDeathInfo& NewInfo = *reinterpret_cast<FDeathInfo*>(NewDeathInfo.GetData());
    AFortPlayerStateAthena* const DownerState = InDowner ? InDowner : this;
    AFortPlayerPawn* const DownerPawn = DownerState != this ? DownerState->GetCurrentPawn() : nullptr;
    NewInfo.FinisherOrDowner = DownerState;
    if (FDeathInfo::HasDowner())
    {
        NewInfo.Downer = reinterpret_cast<AActor*>(DownerState);
    }
    NewInfo.bDBNO = true;
    NewInfo.DeathCause = ToDeathCause(DownedPawn, DamageTags, false);
    if (FDeathInfo::HasDistance())
    {
        NewInfo.Distance = AFortPlayerPawnAthena::GetDeathInfoDistance(DownedPawn, DownerPawn, DamageTags);
    }
    if (FDeathInfo::HasDeathLocation())
    {
        NewInfo.DeathLocation = DownedPawn->GetTransform().GetLocation();
    }
    if (FDeathInfo::HasDeathCircumstance() && Natives::AFortPlayerPawnAthena_GetDeathCircumstance)
    {
        NewInfo.DeathCircumstance = Natives::AFortPlayerPawnAthena_GetDeathCircumstance(Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(DownedPawn)));
    }
    // The store copies the tags; this raw copy only points at them and is never destroyed (as in StoreDeath).
    if (FDeathInfo::HasDeathTags())
    {
        FMemory::Memcpy(&static_cast<FGameplayTagContainer&>(NewInfo.DeathTags), &DamageTags, sizeof(FGameplayTagContainer));
    }
    FGameplayTagContainer DownerTags;
    FGameplayTagContainer VictimTags;
    if (FDeathInfo::HasPawnTags())
    {
        FDeathInfo::GetPawnTags(DownerPawn, DownerTags);
        FDeathInfo::GetPawnTags(DownedPawn, VictimTags);
        FMemory::Memcpy(&static_cast<FGameplayTagContainer&>(NewInfo.FinisherOrDownerTags), &DownerTags, sizeof(FGameplayTagContainer));
        FMemory::Memcpy(&static_cast<FGameplayTagContainer&>(NewInfo.VictimTags), &VictimTags, sizeof(FGameplayTagContainer));
    }
    SetDeathInfo(NewInfo);
    UE_LOG(LogFort, Log, TEXT("StoreDBNO: %s's death info holds the knock (bDBNO %s, bInitialized %s, cause %d), its squad sees it down"), *GetPlayerName(),
        DeathInfo.bDBNO ? TEXT("true") : TEXT("false"), DeathInfo.bInitialized ? TEXT("true") : TEXT("false"), static_cast<int32_t>(static_cast<uint8_t>(DeathInfo.DeathCause)));
#endif
}

void AFortPlayerStateAthena::ClientReportKill(const AFortPlayerStateAthena* Player)
{
    UFunction* Function = FindStaticFunction_ClientReportKill();
    Reflection::FParams Params(Function);
    if (!Function || !Player)
    {
        return;
    }
    // 1.10 and 1.11 take the player state; 1.9.1 and earlier the name. Setting the wrong one sent nothing.
    const bool bSet = Params.Has(L"Player") ? Params.Set(L"Player", Player) : Params.Set(L"KilledPlayersName", Player->GetPlayerName());
    if (bSet)
    {
        Params.Call(this);
    }
}

void AFortPlayerStateAthena::ClientReportTeamKill(int32_t TeamKills)
{
    UFunction* Function = FindStaticFunction_ClientReportTeamKill();
    Reflection::FParams Params(Function);
    if (Function && Params.Set(L"TeamKills", TeamKills))
    {
        Params.Call(this);
    }
}

void AFortPlayerStateAthena::ClientNotifyTournamentStatsFinal()
{
    UFunction* Function = FindStaticFunction_ClientNotifyTournamentStatsFinal();
    if (Function)
    {
        Reflection::FParams Params(Function);
        Params.Call(this);
    }
}

bool AFortPlayerStateAthena::TakesMatchEnteredWindow()
{
    UFunction* Function = FindStaticFunction_ClientNotifyMatchEntered();
    return Function && (Function->FindPropertyByName(FName(L"EventWindowId", FNAME_Find)) || FEventTournamentIds::StaticStruct());
}

void AFortPlayerStateAthena::ClientNotifyMatchEntered(const FString& EventId, const FString& EventWindowId, const FString& EventGroupId)
{
    UFunction* const Function = FindStaticFunction_ClientNotifyMatchEntered();
    Reflection::FParams Params(Function, true);
    if (Function && FEventTournamentIds::StaticStruct())
    {
        if (FEventTournamentIds* const EventIds = static_cast<FEventTournamentIds*>(Params.GetAddress(L"EventIds")))
        {
            EventIds->EventId = EventId;
            EventIds->WindowId = EventWindowId;
            EventIds->GroupId = EventGroupId;
            Params.Call(this);
        }
        return;
    }
    if (Function && Function->FindPropertyByName(FName(L"EventGroupId", FNAME_Find)))
    {
        Params.Set(L"EventGroupId", EventGroupId);
    }
    if (Params.Set(L"EventId", EventId) && Params.Set(L"EventWindowId", EventWindowId))
    {
        Params.Call(this);
    }
}

bool AFortPlayerStateAthena::IsTournamentMatch()
{
    UWorld* World = GetWorld();
    AFortGameStateAthena* GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    UFortPlaylistAthena* Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    return Playlist && Playlist->IsShowdownPlaylist();
}

void AFortPlayerStateAthena::SetKillScore(int32_t NewKillScore)
{
    if (!Member_KillScore.IsAvailable())
    {
        return;
    }
    if (KillScore != NewKillScore)
    {
        [[maybe_unused]] const int32_t NewEliminations = NewKillScore - static_cast<int32_t>(KillScore);
        KillScore = NewKillScore;
        ForceNetUpdate();
#if WITH_SERVER_CODE
        // 15.00+: the points are the mutator's own. OnRep_Kills adds up the player state's old counters, which no event
        // reaches any more, and would set the score back to 0.
        AFortAthenaMutator_Score* const ScoreMutator = Role == ROLE_Authority ? AFortAthenaMutator_Score::GetCurrent(GetWorld()) : nullptr;
        if (ScoreMutator)
        {
            ScoreMutator->OnPlayerEliminations(this, NewEliminations);
        }
        // Score Royale's eliminations (5.30's OnRep_Kills, 0xC4FA60: the playlist's Elimination points for each kill,
        // into TotalPlayerScore and the team's score, which AFortGameModeAthena's Tick checks against the GoalScore).
        UFunction* OnRep = Role == ROLE_Authority && !ScoreMutator && IsScoringMatch() ? FindStaticFunction_OnRep_Kills() : nullptr;
        if (OnRep)
        {
            const int32_t ScoreBefore = HasTotalPlayerScore() ? static_cast<int32_t>(TotalPlayerScore) : 0;
            Reflection::FParams Params(OnRep);
            Params.Call(this);
            if (HasTotalPlayerScore())
            {
                UE_LOG(LogFortPlayerController, Log, TEXT("Score Royale: %s has %d eliminations, %d points from them (score %d -> %d)"), *GetPlayerName(), static_cast<int32_t>(KillScore),
                    static_cast<int32_t>(TotalPlayerScore) - ScoreBefore, ScoreBefore, static_cast<int32_t>(TotalPlayerScore));
            }
        }
        // The player state's native OnKillScoreChanged (21.40's FIntStateChange) is what Gun Game's mutator hears the
        // change from; its server binding is stripped with the rest of its server half (10.40 binds it only on clients,
        // for the HUD), so the mutator is told here.
        if (Role == ROLE_Authority)
        {
            if (AFortAthenaMutator_GG* GunGame = AFortAthenaMutator_GG::GetCurrent(GetWorld()))
            {
                GunGame->OnKillScoreChanged(this, NewKillScore);
            }
        }
#endif
    }

    // The kills are the player's AthenaKills stat too, which a progressive cosmetic weapon watches (1.11 and 2.1's Candy
    // Axe: WeaponProgressiveCosmeticStatName). On the server the weapon finds or adds the stat in its controller's
    // StatManager when it's equipped and binds to its changes (2.1 0x9BB77E), each change setting its replicated
    // CosmeticStatValue to the stat's Life value (0x9B8EE0); the owner's client then lights the axe
    // (OnRep_CosmeticStatValue: K2_OnProgressiveCosmeticWatchedStatChanged). Nothing in these builds sets the stat (its
    // FName is made, 0x9BBA0, and never used): the server code that did is compiled out. A weapon equipped after the
    // kills adds the stat at 0, so it's set whenever it differs, not only when KillScore changes.
    static const FName AthenaKills(L"AthenaKills", FNAME_Find);
    AFortPlayerController* Controller = AthenaKills != FName() ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(GetOwner())) : nullptr;
    UStatManager* Stats = Controller ? static_cast<UStatManager*>(Controller->StatManager) : nullptr;
    if (Stats && Stats->FindStat(AthenaKills) && Stats->GetStatValue(AthenaKills, EStatRecordingPeriod::GetLife()) != KillScore)
    {
        Controller->ServerModifyStat_Implementation(AthenaKills, KillScore, EStatMod::GetSet(), false);
    }
    if (!Member_TeamKillScore.IsAvailable())
    {
        return;
    }

    // The team's kills, for each of its players (21.40's SetKillScore does the same for the team's player states).
    UWorld* World = GetWorld();
    AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
    if (!GameState)
    {
        TeamKillScore = KillScore;
        return;
    }
    const TArray<APlayerState*>& PlayerArray = GameState->PlayerArray;
    const uint8_t Team = TeamIndex;
    const auto IsTeammate = [Team](AFortPlayerStateAthena* Member)
    {
        const uint8_t MemberTeam = Member->TeamIndex;
        return MemberTeam == Team;
    };
    int32_t TeamKills = 0;
    for (APlayerState* PlayerState : PlayerArray)
    {
        AFortPlayerStateAthena* Member = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        if (Member && IsTeammate(Member))
        {
            TeamKills += Member->KillScore;
        }
    }
    // From 6.10, in a tournament's match, each of the team's players' client is told the team's count as it grows
    // (ClientReportTeamKill), which the Showdown scoring HUD alert scores; TeamKillScore isn't replicated in these builds,
    // so the RPC is how a client hears it. The alert wants a tier's keyValue exactly, and Core's results can count two
    // eliminations at once (a squad wiped in one frame), so each count on the way is sent, in order (the RPC is
    // reliable): every elimination gets its tier's alert, as one counted at a time does.
    const bool bReportTeamKills = Role == ROLE_Authority && FindStaticFunction_ClientReportTeamKill() && IsTournamentMatch();
    int32_t ReportedPlayers = 0;
    for (APlayerState* PlayerState : PlayerArray)
    {
        AFortPlayerStateAthena* Member = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        if (Member && IsTeammate(Member))
        {
            const int32_t Before = Member->TeamKillScore;
            Member->TeamKillScore = TeamKills;
            // A player's own client: a bot's state (an AI controller's) would run the client's side here on the server.
            if (!bReportTeamKills || TeamKills <= Before || !Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Member->GetOwner())))
            {
                continue;
            }
            for (int32_t Count = FMath::Max(Before, 0) + 1; Count <= TeamKills; ++Count)
            {
                Member->ClientReportTeamKill(Count);
            }
            ++ReportedPlayers;
        }
    }
    if (ReportedPlayers > 0)
    {
        UE_LOG(LogFortPlayerController, Log, TEXT("Tournament: team %d has %d eliminations, sent to its %d players (ClientReportTeamKill)"), static_cast<int32_t>(Team), TeamKills, ReportedPlayers);
    }
}

void AFortPlayerStateAthena::IncrementKillStreak()
{
#if WITH_SERVER_CODE
    // 11.00 has the run (KillStreak, KillStreakHandle) and its window (AFortGameModeAthena::KillStreakTime, the
    // constructor's 4.5 s, CL-9562734 0x12C97EA), and the XP table's elimination rows read it ("Athena.KillStreak == 2"
    // for AccoladeId_002_DoubleKill, up to 6). The body is server code no build has (21.40's is `ret 0`, the client's only
    // writer is the constructor, CL-9562734 0x1383430) and nothing in 21.40 calls it, so Epic's caller is unknown.
    // Core's: one more and (re)start KillStreakHandle, which runs ResetKillStreak KillStreakTime later. The handle is the
    // next 8-aligned member after KillStreak (21.40: +0x10AC, +0x10B0; 12.60: +0xE8C, +0xE90).
    const ptrdiff_t Offset = Natives::AFortPlayerStateAthena_KillStreak;
    AFortGameModeAthena* const GameMode = Offset > 0 && AFortGameModeAthena::HasKillStreakTime() ? AFortGameModeAthena::GetCurrent(this) : nullptr;
    UWorld* const World = GameMode ? GetWorld() : nullptr;
    if (!World)
    {
        return;
    }
    uint8_t* const State = reinterpret_cast<uint8_t*>(this);
    int32_t& KillStreak = *reinterpret_cast<int32_t*>(State + Offset);
    FTimerHandle& KillStreakHandle = *reinterpret_cast<FTimerHandle*>(State + ((Offset + static_cast<ptrdiff_t>(sizeof(int32_t)) + 7) & ~static_cast<ptrdiff_t>(7)));
    ++KillStreak;
    const FScalableFloat& Window = GameMode->KillStreakTime;
    const float Seconds = Window.GetValueAtLevel(0.0f);
    World->GetTimerManager().SetTimer(KillStreakHandle, FTimerDelegate::CreateUObject(this, &AFortPlayerStateAthena::ResetKillStreak), Seconds, false);
    if (KillStreak >= 2)
    {
        UE_LOG(LogFortPlayerController, Log, TEXT("Kill streak: %s has %d eliminations in a row (each within %g s)"), *GetPlayerName(), KillStreak, Seconds);
    }
#endif
}

void AFortPlayerStateAthena::ResetKillStreak()
{
    const ptrdiff_t Offset = Natives::AFortPlayerStateAthena_KillStreak;
    if (Offset > 0)
    {
        *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(this) + Offset) = 0;
    }
}

bool AFortPlayerStateAthena::IsScoringMatch()
{
    UWorld* World = GetWorld();
    AFortGameStateAthena* GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    UFortPlaylistAthena* Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    return Playlist && Playlist->IsScoringPlaylist();
}

void AFortPlayerStateAthena::HandleScoringEvent(const FGameplayTagContainer& EventTags)
{
#if WITH_SERVER_CODE
    // The build's function checks the playlist's win condition itself; a build without it has no scoring to run.
    if (Role != ROLE_Authority || !Finder::ResolveScoringEventLive())
    {
        return;
    }
    const int32_t ScoreBefore = HasTotalPlayerScore() ? static_cast<int32_t>(TotalPlayerScore) : 0;
    Natives::AFortPlayerStateAthena_HandleScoringEvent(this, EventTags);
    if (HasTotalPlayerScore() && static_cast<int32_t>(TotalPlayerScore) != ScoreBefore)
    {
        UE_LOG(LogFortPlayerController, Log, TEXT("Score Royale: %s scored %d points (score %d -> %d)"), *GetPlayerName(), static_cast<int32_t>(TotalPlayerScore) - ScoreBefore, ScoreBefore,
            static_cast<int32_t>(TotalPlayerScore));
    }
#endif
}

void FFortSpectatorZoneArray::AddSpectatingPlayer(AFortPlayerStateAthena* Spectator)
{
    FFortSpectatorZoneItem& Item = SpectatorArray.AddDefaulted();
    Item.ReplicationID = INDEX_NONE;
    Item.ReplicationKey = INDEX_NONE;
    Item.PlayerState = Spectator;
    MarkArrayDirty();
}

void FFortSpectatorZoneArray::RemoveSpectatingPlayer(AFortPlayerStateAthena* Spectator)
{
    TStructArray<FFortSpectatorZoneItem>& Items = SpectatorArray;
    for (int32_t Index = Items.Num() - 1; Index >= 0; --Index)
    {
        if (static_cast<AFortPlayerStateAthena*>(Items[Index].PlayerState) == Spectator)
        {
            Items.RemoveAt(Index);
            MarkArrayDirty();
            return;
        }
    }
}

void AFortPlayerStateAthena::BeginSpectating(AFortPlayerStateAthena* PlayerToSpectate)
{
#if WITH_SERVER_CODE
    if (!HasSpectators() || PlayerToSpectate == SpectatingTarget || PlayerToSpectate == this)
    {
        return;
    }
    EndSpectating();
    if (!PlayerToSpectate)
    {
        return;
    }
    SpectatingTarget = PlayerToSpectate;
    // The others watching the same player see this one, and it sees them (the count every one of them shows).
    TStructArray<FFortSpectatorZoneItem>& Watchers = PlayerToSpectate->Spectators.SpectatorArray;
    for (int32_t Index = 0; Index < Watchers.Num(); ++Index)
    {
        AFortPlayerStateAthena* Other = Watchers[Index].PlayerState;
        if (Other && Other != PlayerToSpectate)
        {
            Other->Spectators.AddSpectatingPlayer(this);
            Spectators.AddSpectatingPlayer(Other);
        }
    }
    PlayerToSpectate->Spectators.AddSpectatingPlayer(this);
    Spectators.AddSpectatingPlayer(this);
    UFortPlayerStateComponent_Quests::OnBeginSpectating(this, PlayerToSpectate);
#endif
}

void AFortPlayerStateAthena::EndSpectating()
{
#if WITH_SERVER_CODE
    if (!HasSpectators())
    {
        return;
    }
    if (AFortPlayerStateAthena* Target = SpectatingTarget)
    {
        Target->Spectators.RemoveSpectatingPlayer(this);
        TStructArray<FFortSpectatorZoneItem>& Watchers = Target->Spectators.SpectatorArray;
        for (int32_t Index = 0; Index < Watchers.Num(); ++Index)
        {
            if (AFortPlayerStateAthena* Other = Watchers[Index].PlayerState)
            {
                Other->Spectators.RemoveSpectatingPlayer(this);
            }
        }
        SpectatingTarget = nullptr;
    }
    FFortSpectatorZoneArray& Own = Spectators;
    Own.SpectatorArray.Empty();
    Own.MarkArrayDirty();
#endif
}
