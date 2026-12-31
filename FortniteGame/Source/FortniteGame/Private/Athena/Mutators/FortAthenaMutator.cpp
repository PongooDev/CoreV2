#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator.h"
#include "Abilities/FortAbilitySet.h"
#include "Containers/Set.h"
#include "Engine/World.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Creative/FortVolume.h"
#include "Minigame/FortMinigame.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "FortTeamInfo.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Hooks.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Pawns/FortPawn.h"
#include "Player/FortPlayerController.h"
#include "Templates/Function.h"

#include <cmath>
#include "Logging/LogMacros.h"
#if WITH_SERVER_CODE
#include "FortAthenaMutator_InventoryOverride_CobaltHighTower.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

bool AFortAthenaMutator::HasOnPostEarnedKill()
{
#if WITH_SERVER_CODE
    UClass* const PlayerControllerClass = APlayerController::StaticClass();
    return StaticClass() && AFortGameStateAthena::HasMutatorGenericInts() && PlayerControllerClass
        && Finder::ResolveOnPostEarnedKillLive(AFortGameStateAthena::MutatorGenericInt0Offset(), AFortGameStateAthena::MutatorGenericInt1Offset(),
            PlayerControllerClass->GetPropertiesSize());
#else
    return false;
#endif
}

int32_t AFortAthenaMutator::OnMutatorItemSelectedIndex()
{
#if WITH_SERVER_CODE
    static const int32_t Index = []
    {
        UClass* const PerkSystemClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaMutator_PerkSystemMutator");
        UObject* const ClassDefault = PerkSystemClass ? PerkSystemClass->GetDefaultObject(false) : nullptr;
        void** const VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (!VTable)
        {
            return -1;
        }
        TSet<uintptr_t> Overrides;
        for (const uintptr_t Reference : Finder::StringRefs(L"[AFortAthenaMutator_PerkSystemMutator::OnMutatorItemSelected()] Perk selected after the end of the game."))
        {
            if (const uintptr_t Start = Finder::FunctionStart(Reference))
            {
                Overrides.Add(Start);
            }
        }
        for (int32_t Slot = 0; Overrides.Num() > 0 && Slot < 0x200; ++Slot)
        {
            const uintptr_t Entry = reinterpret_cast<uintptr_t>(VTable[Slot]);
            if (Entry < Finder::TextBegin() || Entry >= Finder::TextEnd())
            {
                break;
            }
            if (Overrides.Contains(Entry))
            {
                UE_LOG(LogFort, Log, TEXT("Finder: AFortGameplayMutator::OnMutatorItemSelected is slot 0x%X"), Slot);
                return Slot;
            }
        }
        return -1;
    }();
    return Index;
#else
    return -1;
#endif
}

void AFortAthenaMutator::OnMutatorItemSelected(AFortPlayerControllerAthena* Controller, int32_t ItemIndex, int32_t PayloadData)
{
#if WITH_SERVER_CODE
    // PayloadData is 13.20's (CL-13777676); older overrides read the controller and the index only.
    if (const int32_t Index = OnMutatorItemSelectedIndex(); Index >= 0)
    {
        CallVirtual<void>(this, Index, Controller, ItemIndex, PayloadData);
    }
#endif
}

AActor* AFortAthenaMutator::GetKillEarner(AFortPlayerStateAthena* KillerPlayerState)
{
#if WITH_SERVER_CODE
    if (!KillerPlayerState || !HasOnPostEarnedKill())
    {
        return nullptr;
    }
    if (Natives::AFortAthenaMutator_OnPostEarnedKillTakesPlayerState)
    {
        return reinterpret_cast<AActor*>(KillerPlayerState);
    }
    UObject* const Owner = reinterpret_cast<UObject*>(KillerPlayerState->GetOwner());
    if (Natives::AFortAthenaMutator_OnPostEarnedKillTakesPawn)
    {
        AController* const Controller = Cast<AController>(Owner);
        return reinterpret_cast<AActor*>(Controller ? Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr);
    }
    return reinterpret_cast<AActor*>(Cast<AFortPlayerController>(Owner));
#else
    return nullptr;
#endif
}

void AFortAthenaMutator::FortGameStateAthena_OnPostEarnedKill(AActor* KillEarner)
{
#if WITH_SERVER_CODE
    if (HasOnPostEarnedKill() && KillEarner)
    {
        CallVirtual<void>(this, Natives::AFortAthenaMutator_OnPostEarnedKillIndex, KillEarner);
    }
#endif
}

uint8_t AFortAthenaMutator::FortGameStateAthena_OnMutatorControlledWinConditionTimeExpired()
{
#if WITH_SERVER_CODE
    if (Natives::AFortAthenaMutator_OnMutatorControlledWinConditionTimeExpiredIndex > 0)
    {
        return CallVirtual<uint8_t>(this, Natives::AFortAthenaMutator_OnMutatorControlledWinConditionTimeExpiredIndex);
    }
#endif
    return 0;
}

uint8_t AFortAthenaMutator::FortGameModeAthena_CheckWinConditionOnPlayerRemoval(AFortPlayerControllerAthena* Player, APlayerState* KillerPlayerState, int32_t PlayersLeft,
    APawn* FinisherPawn, const UFortWeaponItemDefinition* FinishingWeapon, uint8_t DeathCause)
{
#if WITH_SERVER_CODE
    if (Finder::ResolveCheckWinConditionOnPlayerRemovalLive())
    {
        return CallVirtual<uint8_t>(this, Natives::AFortAthenaMutator_CheckWinConditionOnPlayerRemovalIndex, Player, KillerPlayerState, PlayersLeft, FinisherPawn, FinishingWeapon, DeathCause);
    }
#endif
    return 0;
}

uint8_t AFortAthenaMutator::FortGameModeAthena_ShouldRemoveFromAlivePlayers(bool& bShouldRemove)
{
#if WITH_SERVER_CODE
    if (Finder::ResolveCheckWinConditionOnPlayerRemovalLive() && Natives::AFortAthenaMutator_ShouldRemoveFromAlivePlayersIndex >= 0)
    {
        return CallVirtual<uint8_t>(this, Natives::AFortAthenaMutator_ShouldRemoveFromAlivePlayersIndex, &bShouldRemove);
    }
#endif
    return 0;
}

uint8_t AFortAthenaMutator::FortGameModeAthena_ShouldDeferPlayerTeamPlacementOnPawnDied(bool& bOutShouldDefer, AController* Controller)
{
#if WITH_SERVER_CODE
    if (Finder::ResolveShouldDeferPlayerTeamPlacementOnPawnDiedLive())
    {
        return CallVirtual<uint8_t>(this, Natives::AFortAthenaMutator_ShouldDeferPlayerTeamPlacementOnPawnDiedIndex, &bOutShouldDefer, Controller);
    }
#endif
    return 0;
}

uint8_t AFortAthenaMutator::FortGameModeAthena_TryToApplyGameplayEffect(AFortPlayerPawn* Pawn)
{
#if WITH_SERVER_CODE
    if (Finder::ResolveTryToApplyGameplayEffectLive(AFortAthenaMutator_GameplayEffect::EnableMutatorOffset()))
    {
        return CallVirtual<uint8_t>(this, Natives::AFortAthenaMutator_TryToApplyGameplayEffectIndex, Pawn);
    }
#endif
    return 0;
}

uint8_t AFortAthenaMutator::FortGameStateAthena_AdjustResourcesEarned(APawn* Pawn, float& ResourcesEarned)
{
#if WITH_SERVER_CODE
    if (Finder::ResolveAdjustResourcesEarnedLive(AFortAthenaMutator_ResourcesEarned::ResourcesEarnedMultiplierOffset()))
    {
        return Natives::AFortAthenaMutator_AdjustResourcesEarnedTakesPawn ? CallVirtual<uint8_t>(this, Natives::AFortAthenaMutator_AdjustResourcesEarnedIndex, Pawn, &ResourcesEarned)
            : CallVirtual<uint8_t>(this, Natives::AFortAthenaMutator_AdjustResourcesEarnedIndex, &ResourcesEarned);
    }
#endif
    return 0;
}

uint8_t AFortAthenaMutator_GameDifficulty::FortGameStateAthena_OnMutatorAdded(AFortGameStateAthena& GameState)
{
#if WITH_SERVER_CODE
    if (Finder::ResolveMutatorOnMutatorAddedLive())
    {
        return CallVirtual<uint8_t>(this, Natives::AFortAthenaMutator_OnMutatorAddedIndex, &GameState);
    }
#endif
    return 0;
}

bool AFortAthenaMutator::OnGameModeMutatorRegistered()
{
#if WITH_SERVER_CODE
    if (Finder::ResolveMutatorOnGameModeMutatorRegisteredLive(AFortAthenaMutator_EnvironmentalDamage::DamageMultiplierOffset()))
    {
        CallVirtual<void>(this, Natives::AFortGameplayMutator_OnGameModeMutatorRegisteredIndex);
        return true;
    }
#endif
    return false;
}

bool AFortAthenaMutator::FortGameStateAthena_IsBlockingXP()
{
#if WITH_SERVER_CODE
    if (Finder::ResolveMutatorIsBlockingXPLive())
    {
        return CallVirtual<bool>(this, Natives::AFortAthenaMutator_IsBlockingXPIndex);
    }
#endif
    return false;
}

bool FFortMutatorIterator::IsAvailable()
{
    return Finder::ResolveMutatorIteratorLive();
}

FFortMutatorIterator::FFortMutatorIterator(const AActor* Actor, AFortGameStateAthena* GameState)
    : ContextActor(reinterpret_cast<const UObject*>(Actor))
{
#if WITH_SERVER_CODE
    if (!IsAvailable() || !GameState)
    {
        return;
    }
    // A player's pawn is an IFortMutatorContext, whose own contexts are the island and the island's game (Creative's
    // CreativeMinigameMutatorList: Player Collision, Harvest Multiplier): the build's constructor asks it.
    if (Natives::FFortMutatorIterator_Constructor)
    {
        Natives::FFortMutatorIterator_Constructor(this, Actor, GameState, bOnlyActive);
        return;
    }
    // Where the constructor is inline (CL-10082788 0x1365710), without the pawn's own: the volume it is in, then the game state.
    AFortVolumeManager* const VolumeManager = Actor && AFortVolumeManager::StaticClass() ? AFortVolumeManager::Get(reinterpret_cast<const UObject*>(Actor)) : nullptr;
    if (AFortVolume* const Volume = VolumeManager ? VolumeManager->GetVolumeForActor(Actor) : nullptr)
    {
        Contexts.Add(Volume);
    }
    Contexts.Add(GameState);
    Natives::FFortMutatorIterator_StartContext(this, 0);
#endif
}

FFortMutatorIterator::~FFortMutatorIterator()
{
    if (Current)
    {
        CallVirtual<void>(Current, Natives::AFortAthenaMutator_ApplyContextActorIndex, static_cast<const AActor*>(nullptr));
    }
}

FFortMutatorIterator& FFortMutatorIterator::operator++()
{
    if (Current)
    {
        Natives::FFortMutatorIterator_Next(this, MutatorIndex + 1);
    }
    return *this;
}

int32_t AFortAthenaMutator::GiveItemToAllPlayers(UFortWorldItemDefinition* ItemDefinition, int32_t Count) const
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* GameMode = AFortGameModeAthena::GetCurrent(this);
    if (!GameMode || !ItemDefinition || Count <= 0)
    {
        return 0;
    }
    int32_t Given = 0;
    // The big team glider: ApplyGadgetData gives a gadget nothing (no charges, no ability) without a pawn, so it isn't
    // given to a player on the bus where ApplyInventoryGadgetData can't do it with the next pawn.
    const UFortGadgetItemDefinition* const Gadget = Cast<UFortGadgetItemDefinition>(ItemDefinition);
    const bool bNeedsPawn = Gadget && UFortGadgetItemDefinition::HasTrackedAttributes() && Gadget->TrackedAttributes.Num() > 0 && !AFortPlayerControllerZone::CanApplyInventoryGadgetData();
    const TArray<AFortPlayerControllerAthena*>& Alive = GameMode->AlivePlayers;
    for (int32_t Index = 0; Index < Alive.Num(); ++Index)
    {
        AFortPlayerControllerAthena* PlayerController = Alive[Index];
        if (!PlayerController || PlayerController->IsPendingKill() || (bNeedsPawn && !PlayerController->MyFortPawn))
        {
            continue;
        }
        // Core's: a weapon comes loaded, as the game's grants of a mutator's items do.
        UFortKismetLibrary::GiveItemToInventoryOwner(TScriptInterface<IFortInventoryOwnerInterface>(PlayerController, nullptr), ItemDefinition, Count, false, 1, true);
        ++Given;
    }
    // Core's player bots aren't in AlivePlayers (their controllers are stock AAIControllers).
    if (FCoreAthenaBotManager* Bots = FCoreAthenaBotManager::Get())
    {
        Given += Bots->GiveItemToBots(ItemDefinition, Count);
    }
    return Given;
#else
    return 0;
#endif
}

AFortAthenaMutator_TDM* AFortAthenaMutator_TDM::GetCurrent(UWorld* World)
{
    AFortGameStateAthena* const GameState = World && StaticClass() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const TArray<UObject*>* const MutatorList = GameState ? GameState->GetGameplayMutatorList() : nullptr;
    for (int32_t Index = 0; MutatorList && Index < MutatorList->Num(); ++Index)
    {
        if (AFortAthenaMutator_TDM* const TDM = Cast<AFortAthenaMutator_TDM>((*MutatorList)[Index]))
        {
            return TDM;
        }
    }
    return nullptr;
}

void AFortAthenaMutator_TDM::ScoreBotKill(AFortGameStateAthena* GameState, AFortPlayerStateAthena* KillerPlayerState)
{
#if WITH_SERVER_CODE
    // 12.21+: the TDM's own UpdateTeamScore does all of it (and Spy Games' unlocks the team's next perk), as the build's
    // override (0xFFFF80095F166670) calls it with 1 and the earner's team.
    if (KillerPlayerState && GameState && HasUpdateTeamScore())
    {
        UpdateTeamScore(1, static_cast<uint8_t>(KillerPlayerState->TeamIndex));
        return;
    }
    // As 0xD3C1B0: the earner's team's team info, if it is an AFortTeamInfoAthena; its score one more; with
    // bIsTwoTeamTDM, the score into the game state's int for that team.
    AFortTeamInfo* TeamInfo = KillerPlayerState && GameState ? static_cast<AFortTeamInfo*>(KillerPlayerState->PlayerTeam) : nullptr;
    UClass* const TeamInfoAthenaClass = AFortTeamInfoAthena::StaticClass();
    if (!TeamInfo || !TeamInfoAthenaClass || !reinterpret_cast<UObject*>(TeamInfo)->IsA(TeamInfoAthenaClass) || Natives::AFortTeamInfoAthena_CurrentTeamScore < 0)
    {
        return;
    }
    int32_t& CurrentTeamScore = *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(TeamInfo) + Natives::AFortTeamInfoAthena_CurrentTeamScore);
    ++CurrentTeamScore;
    if (!bIsTwoTeamTDM)
    {
        return;
    }
    if (static_cast<uint8_t>(KillerPlayerState->TeamIndex) == EFortTeam::GetHumanPvP_Team1())
    {
        GameState->MutatorGenericInt_0 = CurrentTeamScore;
    }
    else
    {
        GameState->MutatorGenericInt_1 = CurrentTeamScore;
    }
#endif
}

bool AFortAthenaMutator_TDM::HasUpdateTeamScore()
{
    // The search for the OnPostEarnedKill override finds this slot too, on its first call.
    HasOnPostEarnedKill();
    return Natives::AFortAthenaMutator_TDM_UpdateTeamScoreIndex >= 0;
}

void AFortAthenaMutator_TDM::GiveItemToPlayerCall(AFortPlayerController* PlayerController, UFortWorldItemDefinition* ItemDefinition, int32_t NumberToGive, bool bNotifyPlayer)
{
    UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, ItemDefinition, NumberToGive, bNotifyPlayer);
}

void AFortAthenaMutator_TDM::HookNatives()
{
#if WITH_SERVER_CODE
    UClass* const MutatorClass = AFortAthenaMutator::StaticClass();
    UObject* const Default = StaticClass() && MutatorClass ? StaticClass()->GetDefaultObject(false) : nullptr;
    UObject* const MutatorDefault = Default ? MutatorClass->GetDefaultObject(false) : nullptr;
    if (!MutatorDefault)
    {
        return;
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    void** const MutatorVTable = *reinterpret_cast<void***>(MutatorDefault);
    // Of the class's own overrides the one with an empty call that gets false for bNotifyPlayer and a count just returned:
    // xor r9d, r9d; mov rdx, r64; mov r8d, eax; mov rcx, r64; call.
    uint8_t* Site = nullptr;
    int32_t NumSites = 0;
    for (int32_t Slot = 0x80; Slot < 0x200; ++Slot)
    {
        const uintptr_t Entry = reinterpret_cast<uintptr_t>(VTable[Slot]);
        const uintptr_t Base = reinterpret_cast<uintptr_t>(MutatorVTable[Slot]);
        if (Base < Finder::TextBegin() || Base >= Finder::TextEnd())
        {
            break;
        }
        if (Entry == Base || Entry < Finder::TextBegin() || Entry >= Finder::TextEnd() || Finder::FunctionStart(Entry) != Entry)
        {
            continue;
        }
        for (const auto& [Call, Target] : Finder::DecodedDirectCalls(Entry))
        {
            const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Call) - 12;
            if (Finder::IsStubFunction(Target) && Code[0] == 0x45 && Code[1] == 0x33 && Code[2] == 0xC9 && Code[4] == 0x8B && Code[6] == 0x44 && Code[7] == 0x8B && Code[8] == 0xC0 && Code[10] == 0x8B)
            {
                Site = reinterpret_cast<uint8_t*>(Call);
                ++NumSites;
            }
        }
    }
    if (NumSites != 1)
    {
        UE_LOG(LogFort, Log, TEXT("Team Rumble: no single stripped item grant for who joins late (%d)"), NumSites);
        return;
    }
    Hooks::RedirectCall(L"AFortAthenaMutator_TDM::FortGameModeAthena_OnPostLogin -> UFortKismetLibrary::GiveItemToPlayer", Site, reinterpret_cast<void*>(&GiveItemToPlayerCall));
#endif
}

void AFortAthenaMutator_TDM::UpdateTeamScore(int32_t ScoreToAdd, uint8_t Team)
{
#if WITH_SERVER_CODE
    if (HasUpdateTeamScore())
    {
        CallVirtual<void>(this, Natives::AFortAthenaMutator_TDM_UpdateTeamScoreIndex, ScoreToAdd, Team);
    }
#endif
}

bool AFortAthenaMutator_InventoryOverride::ShouldDropBotItem(const UFortItemDefinition* ItemDefinition, bool& bOutShouldDrop) const
{
#if WITH_SERVER_CODE
    // 0xD3C4C0 (6.31 CL-4573279) goes by the item's type (its definition's GetItemType, slot 0x4E). A DropAllItemsOverride
    // other than NoOverride answers for ammo, consumables, ingredients, gadgets, traps, melee and ranged weapons and
    // resources (ForceDrop drops, ForceKeep keeps); with NoOverride, the override for the item's own kind answers
    // (ranged weapons, resources, traps, gadgets, consumables, ammo), and NoOverride there has no say. The
    // definition's ItemType is what its GetItemType returns for the kinds a bot carries.
    if (!ItemDefinition || !HasDropOverrides() || !UFortItemDefinition::StaticClass())
    {
        return false;
    }
    const uint8_t ItemType = ItemDefinition->ItemType;
    const auto Is = [ItemType](uint8_t Type) { return Type != Reflection::InvalidEnumValue && ItemType == Type; };
    const uint8_t NoOverride = EAthenaLootDropOverride::GetNoOverride();
    const uint8_t ForceDrop = EAthenaLootDropOverride::GetForceDrop();
    if (NoOverride == Reflection::InvalidEnumValue || ForceDrop == Reflection::InvalidEnumValue)
    {
        return false;
    }
    const uint8_t DropAll = DropAllItemsOverride;
    if (DropAll != NoOverride)
    {
        if (Is(EFortItemType::GetAmmo()) || Is(EFortItemType::GetConsumable()) || Is(EFortItemType::GetIngredient()) || Is(EFortItemType::GetAthenaGadget()) || Is(EFortItemType::GetTrap())
            || Is(EFortItemType::GetWeaponMelee()) || Is(EFortItemType::GetWeaponRanged()) || Is(EFortItemType::GetWorldResource()))
        {
            bOutShouldDrop = DropAll == ForceDrop;
            return true;
        }
        return false;
    }
    uint8_t Override = NoOverride;
    if (Is(EFortItemType::GetWeaponRanged()))
    {
        Override = WeaponDropOverride;
    }
    else if (Is(EFortItemType::GetWorldResource()))
    {
        Override = MaterialDropOverride;
    }
    else if (Is(EFortItemType::GetTrap()))
    {
        Override = TrapDropOverride;
    }
    else if (Is(EFortItemType::GetAthenaGadget()))
    {
        Override = GadgetDropOverride;
    }
    else if (Is(EFortItemType::GetConsumable()))
    {
        Override = ConsumableDropOverride;
    }
    else if (Is(EFortItemType::GetAmmo()))
    {
        Override = AmmoDropOverride;
    }
    if (Override == NoOverride)
    {
        return false;
    }
    bOutShouldDrop = Override == ForceDrop;
    return true;
#else
    return false;
#endif
}

AFortAthenaMutator_InventoryOverride_CobaltHighTower* AFortAthenaMutator_InventoryOverride::GetHighTowerLoadouts(AFortAthenaMutator_InventoryOverride* Mutator)
{
#if WITH_SERVER_CODE
    return AFortAthenaMutator_InventoryOverride_CobaltHighTower::IsAvailable() ? Cast<AFortAthenaMutator_InventoryOverride_CobaltHighTower>(reinterpret_cast<UObject*>(Mutator)) : nullptr;
#else
    return nullptr;
#endif
}

#if WITH_SERVER_CODE
static bool IsPower(const UFortGadgetItemDefinition* Gadget)
{
    UFortAbilitySet* const AbilitySet = Gadget && UFortGadgetItemDefinition::HasAbilitySet() ? static_cast<const TAssetPtr<UFortAbilitySet>&>(Gadget->AbilitySet).LoadSynchronous() : nullptr;
    return AbilitySet && AbilitySet->AbilityActivatedByInputTag.TagName.ToString().StartsWith(L"Trait.HighTower.Power.");
}
#endif

bool AFortAthenaMutator_InventoryOverride::GivesPowers() const
{
#if WITH_SERVER_CODE
    if (GetHighTowerLoadouts(const_cast<AFortAthenaMutator_InventoryOverride*>(this)))
    {
        return true;
    }
    if (!FItemLoadoutContainer::HasLoadoutList() || !UFortAbilitySet::HasAbilitiesActivatedByInput() || !Member_bSelectRandomLoadoutPerPlayer.IsAvailable()
        || static_cast<const FScalableFloat&>(bSelectRandomLoadoutPerPlayer).GetValueAtLevel(0.0f) == 0.0f)
    {
        return false;
    }
    const TStructArray<FItemLoadoutContainer>& Loadouts = InventoryLoadouts;
    for (int32_t Index = 0; Index < Loadouts.Num(); ++Index)
    {
        for (const UFortGadgetItemDefinition* const Gadget : AFortAthenaMutator_InventoryOverride_CobaltHighTower::GetGadgets(Loadouts[Index]))
        {
            if (IsPower(Gadget))
            {
                return true;
            }
        }
    }
#endif
    return false;
}

TArray<UFortGadgetItemDefinition*> AFortAthenaMutator_InventoryOverride::GetPowersForBot(const AController* Bot)
{
#if WITH_SERVER_CODE
    if (AFortAthenaMutator_InventoryOverride_CobaltHighTower* const HighTower = GetHighTowerLoadouts(this))
    {
        const FItemLoadoutContainer* const Loadout = HighTower->GetLoadoutForPlayer(Bot);
        return Loadout ? AFortAthenaMutator_InventoryOverride_CobaltHighTower::GetGadgets(*Loadout) : TArray<UFortGadgetItemDefinition*>();
    }
    const int32_t Index = GivesPowers() && GetRandomEnabledLoadoutOG ? GetRandomEnabledLoadout(this, Bot) : -1;
    const TStructArray<FItemLoadoutContainer>& Loadouts = InventoryLoadouts;
    if (Index >= 0 && Index < Loadouts.Num())
    {
        return AFortAthenaMutator_InventoryOverride_CobaltHighTower::GetGadgets(Loadouts[Index]);
    }
#endif
    return TArray<UFortGadgetItemDefinition*>();
}

AFortAthenaMutator_InventoryOverride* AFortAthenaMutator_InventoryOverride::GetActiveLoadoutMutator(const AFortGameStateAthena* GameState)
{
#if WITH_SERVER_CODE
    UClass* const OverrideClass = StaticClass();
    const TArray<UObject*>* MutatorList = GameState && OverrideClass && HasInventoryLoadouts() ? GameState->GetGameplayMutatorList() : nullptr;
    for (int32_t Index = 0; MutatorList && Index < MutatorList->Num(); ++Index)
    {
        UObject* Mutator = (*MutatorList)[Index];
        if (!Mutator || !Mutator->IsA(OverrideClass) || (AFortAthenaMutator::HasMutatorActive() && !reinterpret_cast<AFortAthenaMutator*>(Mutator)->bMutatorActive))
        {
            continue;
        }
        AFortAthenaMutator_InventoryOverride* const Override = reinterpret_cast<AFortAthenaMutator_InventoryOverride*>(Mutator);
        const TStructArray<FItemLoadoutContainer>& Loadouts = Override->InventoryLoadouts;
        // 14.10's Marvel Knockout has its loadouts in LoadoutBuckets, and InventoryLoadouts is empty.
        if (Loadouts.Num() > 0 || GetHighTowerLoadouts(Override))
        {
            return Override;
        }
    }
#endif
    return nullptr;
}

int32_t AFortAthenaMutator_InventoryOverride::GetLoadoutIndexForBot(bool bInitialSpawn, uint8_t TeamIndex, const AFortGameStateAthena* GameState) const
{
#if WITH_SERVER_CODE
    if (!HasInventoryLoadouts())
    {
        return -1;
    }
    const uint8_t Always = EAthenaInventorySpawnOverride::GetAlways();
    const uint8_t InitialSpawn = EAthenaInventorySpawnOverride::GetIntialSpawn();
    const uint8_t AircraftPhaseOnly = EAthenaInventorySpawnOverride::GetAircraftPhaseOnly();
    const uint8_t ForceDrop = EAthenaLootDropOverride::GetForceDrop();
    if (Always == Reflection::InvalidEnumValue || ForceDrop == Reflection::InvalidEnumValue)
    {
        return -1;
    }
    const TStructArray<FItemLoadoutContainer>& Loadouts = InventoryLoadouts;
    uint8_t UpdateOverride = InventoryUpdateOverride;
    uint8_t DropAll = DropAllItemsOverride;
    // The player's team's entry (TeamIndex matches and its LoadoutIndex is a loadout), which brings its own update and
    // drop overrides; else InventoryLoadoutIndex, if it is a loadout.
    int32_t LoadoutIndex = -1;
    if (HasTeamLoadouts())
    {
        const TStructArray<FItemLoadoutTeamMap>& Teams = TeamLoadouts;
        for (int32_t Index = 0; Index < Teams.Num(); ++Index)
        {
            const FItemLoadoutTeamMap& Team = Teams[Index];
            if (Team.TeamIndex == TeamIndex && static_cast<int32_t>(Team.LoadoutIndex) < Loadouts.Num())
            {
                LoadoutIndex = Team.LoadoutIndex;
                UpdateOverride = Team.UpdateOverrideType;
                DropAll = Team.DropAllItemsOverride;
                break;
            }
        }
    }
    if (LoadoutIndex < 0)
    {
        // 13.40 (0x2064640): the one picked at random for everyone comes first.
        const bool bRandomForAll = HasLoadoutRandomization() && static_cast<const FScalableFloat&>(bSelectRandomLoadoutForAll).GetValueAtLevel(0.0f) != 0.0f;
        LoadoutIndex = bRandomForAll ? GetRandomLoadoutIndexForAll() : static_cast<int32_t>(InventoryLoadoutIndex);
        if (LoadoutIndex < 0 || LoadoutIndex >= Loadouts.Num())
        {
            return -1;
        }
        if (!bRandomForAll && FItemLoadoutContainer::HasEnabled() && static_cast<const FScalableFloat&>(Loadouts[LoadoutIndex].bEnabled).GetValueAtLevel(0.0f) == 0.0f)
        {
            return -1;
        }
    }
    const bool bAircraftPhase = GameState && AFortGameStateAthena::StaticClass() && GameState->GamePhase == EAthenaGamePhase::GetAircraft();
    if (DropAll == ForceDrop || (UpdateOverride != Always && !(bInitialSpawn && UpdateOverride == InitialSpawn) && !(UpdateOverride == AircraftPhaseOnly && bAircraftPhase)))
    {
        return -1;
    }
    return LoadoutIndex;
#else
    return -1;
#endif
}

// Every item a loadout gives, with its count: Loadout's, then LoadoutList's where the build has it.
static void ForEachLoadoutItem(const TStructArray<FItemLoadoutContainer>& Loadouts, int32_t LoadoutIndex, TFunctionRef<void(UFortItemDefinition* Item, int32_t Count)> Visit)
{
    if (LoadoutIndex < 0 || LoadoutIndex >= Loadouts.Num())
    {
        return;
    }
    const TStructArray<FItemAndCount>& Items = Loadouts[LoadoutIndex].Loadout;
    for (int32_t Index = 0; Index < Items.Num(); ++Index)
    {
        Visit(Items[Index].Item, Items[Index].Count);
    }
    if (FItemLoadoutContainer::HasLoadoutList())
    {
        const TStructArray<FHotfixableInventoryOverrideItem>& List = Loadouts[LoadoutIndex].LoadoutList;
        for (int32_t Index = 0; Index < List.Num(); ++Index)
        {
            Visit(List[Index].Item, static_cast<int32_t>(static_cast<const FScalableFloat&>(List[Index].Count).GetValueAtLevel(0.0f)));
        }
    }
}

TArray<UFortWeaponItemDefinition*> AFortAthenaMutator_InventoryOverride::GetLoadoutWeapons(int32_t LoadoutIndex) const
{
    TArray<UFortWeaponItemDefinition*> Weapons;
#if WITH_SERVER_CODE
    ForEachLoadoutItem(InventoryLoadouts, LoadoutIndex, [&Weapons](UFortItemDefinition* Item, int32_t)
    {
        if (UFortWeaponItemDefinition* const Weapon = Cast<UFortWeaponItemDefinition>(Item))
        {
            Weapons.AddUnique(Weapon);
        }
    });
#endif
    return Weapons;
}

TArray<UFortAmmoItemDefinition*> AFortAthenaMutator_InventoryOverride::GetLoadoutAmmo(int32_t LoadoutIndex, TArray<int32_t>& OutCounts) const
{
    TArray<UFortAmmoItemDefinition*> Ammo;
#if WITH_SERVER_CODE
    ForEachLoadoutItem(InventoryLoadouts, LoadoutIndex, [&Ammo, &OutCounts](UFortItemDefinition* Item, int32_t Count)
    {
        UFortAmmoItemDefinition* const AmmoItem = Cast<UFortAmmoItemDefinition>(Item);
        if (AmmoItem && Count > 0)
        {
            Ammo.Add(AmmoItem);
            OutCounts.Add(Count);
        }
    });
#endif
    return Ammo;
}

bool AFortAthenaMutator_InventoryOverride::GetInventoryOverrideForBot(bool bInitialSpawn, uint8_t TeamIndex, const AFortGameStateAthena* GameState, TArray<const FItemAndCount*>& OutItems) const
{
#if WITH_SERVER_CODE
    const int32_t LoadoutIndex = GetLoadoutIndexForBot(bInitialSpawn, TeamIndex, GameState);
    if (LoadoutIndex < 0)
    {
        return false;
    }
    const TStructArray<FItemLoadoutContainer>& Loadouts = InventoryLoadouts;
    const TStructArray<FItemAndCount>& Items = Loadouts[LoadoutIndex].Loadout;
    for (int32_t Index = 0; Index < Items.Num(); ++Index)
    {
        OutItems.Add(&Items[Index]);
    }
    return true;
#else
    return false;
#endif
}

bool AFortAthenaMutator_InventoryOverride::HasLoadoutRandomization()
{
    // The class ends with LoadoutRandomizationForAll right after its last map; a build that keeps more there is left alone.
    // 15.30 (CL-15341163) adds one bool after it (+0x510: a player's kept loadout must still be in range, 0x22D2823).
    // The map's elements follow the struct's size.
    static const UScriptStruct* const RandomizationStruct = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.InventoryOverrideLoadoutRandomization");
    return RandomizationStruct && RandomizationStruct->GetStructureSize() == sizeof(FInventoryOverrideLoadoutRandomization)
        && StaticClass() && Member_bSelectRandomLoadoutForAll.IsAvailable() && Member_bNoRepeat.IsAvailable() && Member_LoadoutRandomizationPerPlayer.IsAvailable()
        && Member_InventoryLoadouts.IsAvailable() && FItemLoadoutContainer::StaticStruct() && FItemLoadoutContainer::HasEnabled()
        && (StaticClass()->GetPropertiesSize() == GetLoadoutRandomizationForAllOffset() + static_cast<int32_t>(sizeof(FInventoryOverrideLoadoutRandomization))
            || StaticClass()->GetPropertiesSize() == GetLoadoutRandomizationForAllOffset() + static_cast<int32_t>(sizeof(FInventoryOverrideLoadoutRandomization) + alignof(FInventoryOverrideLoadoutRandomization)));
}

int32_t AFortAthenaMutator_InventoryOverride::GetLoadoutRandomizationForAllOffset()
{
    const int32_t LastMap = Member_LoadoutIndexMap.IsAvailable() ? Member_LoadoutIndexMap.GetOffsetChecked() : Member_LoadoutRandomizationPerPlayer.GetOffsetChecked();
    return LastMap + static_cast<int32_t>(sizeof(FScriptMap));
}

int32_t& AFortAthenaMutator_InventoryOverride::GetRandomLoadoutIndexForAll() const
{
    return *reinterpret_cast<int32_t*>(reinterpret_cast<uintptr_t>(this) + Member_LoadoutRandomizationPerPlayer.GetOffsetChecked() - 8);
}

FInventoryOverrideLoadoutRandomization& AFortAthenaMutator_InventoryOverride::GetLoadoutRandomizationForAll() const
{
    return *reinterpret_cast<FInventoryOverrideLoadoutRandomization*>(reinterpret_cast<uintptr_t>(this) + GetLoadoutRandomizationForAllOffset());
}

int32_t AFortAthenaMutator_InventoryOverride::GetRandomEnabledLoadout(AFortAthenaMutator_InventoryOverride* This, const AController* Controller)
{
    // The build's own picks one without bNoRepeat. With it, it only adds the player to the map and returns -1.
    const int32_t Picked = GetRandomEnabledLoadoutOG(This, Controller);
#if WITH_SERVER_CODE
    if (Picked >= 0 || static_cast<const FScalableFloat&>(This->bNoRepeat).GetValueAtLevel(0.0f) == 0.0f)
    {
        return Picked;
    }
    FInventoryOverrideLoadoutRandomization* Randomization = Controller ? nullptr : &This->GetLoadoutRandomizationForAll();
    if (Controller)
    {
        for (TPair<const AController*, FInventoryOverrideLoadoutRandomization>& Player : reinterpret_cast<TMap<const AController*, FInventoryOverrideLoadoutRandomization>&>(This->LoadoutRandomizationPerPlayer))
        {
            Randomization = Player.Key == Controller ? &Player.Value : Randomization;
        }
    }
    return Randomization ? This->GetNextNoRepeatLoadoutIndex(*Randomization) : Picked;
#else
    return Picked;
#endif
}

// Stripped in every build (21.40 0x149305640), so GetRandomEnabledLoadout (0x149306500) ends in -1 with bNoRepeat. Best guess
// from the struct's members: every enabled loadout once, in a random order, then again.
int32_t AFortAthenaMutator_InventoryOverride::GetNextNoRepeatLoadoutIndex(FInventoryOverrideLoadoutRandomization& Randomization)
{
#if WITH_SERVER_CODE
    TArray<int32_t>& Indices = Randomization.LoadoutIndices;
    if (Randomization.Index >= Indices.Num())
    {
        const int32_t Last = Indices.Num() > 0 ? Indices[Indices.Num() - 1] : -1;
        Indices.Empty();
        Randomization.Index = 0;
        const TStructArray<FItemLoadoutContainer>& Loadouts = InventoryLoadouts;
        for (int32_t Index = 0; Index < Loadouts.Num(); ++Index)
        {
            if (static_cast<const FScalableFloat&>(Loadouts[Index].bEnabled).GetValueAtLevel(0.0f) != 0.0f)
            {
                Indices.Add(Index);
            }
        }
        const auto Swap = [&Indices](int32_t A, int32_t B)
        {
            const int32_t Index = Indices[A];
            Indices[A] = Indices[B];
            Indices[B] = Index;
        };
        for (int32_t Index = Indices.Num() - 1; Index > 0; --Index)
        {
            Swap(Index, FMath::RandHelper(Index + 1));
        }
        if (Indices.Num() > 1 && Indices[0] == Last)
        {
            Swap(0, Indices.Num() - 1);
        }
    }
    return Indices.Num() > 0 ? Indices[Randomization.Index++] : -1;
#else
    return -1;
#endif
}

void AFortAthenaMutator_InventoryOverride::HookNatives()
{
#if WITH_SERVER_CODE
    if (!HasLoadoutRandomization())
    {
        return;
    }
    // 13.40 (CL-14113327 0x206DEB0), called from BeginPlay (0x205E267) and FortGameStateAthena_GetInventoryOverride
    // (0x2064711).
    TSet<uintptr_t> Functions;
    for (const uintptr_t Reference : Finder::StringRefs(L"AFortAthenaMutator_InventoryOverride::GetRandomEnabledLoadout: InventoryLoadouts is empty"))
    {
        if (const uintptr_t Start = Finder::FunctionStart(Reference))
        {
            Functions.Add(Start);
        }
    }
    if (Functions.Num() != 1)
    {
        UE_LOG(LogFort, Error, TEXT("Finder: AFortAthenaMutator_InventoryOverride::GetRandomEnabledLoadout not found (%d candidates), Knockout: Shuffle gives no weapons"), Functions.Num());
        return;
    }
    for (const uintptr_t Function : Functions)
    {
        GetRandomEnabledLoadoutOG = reinterpret_cast<decltype(GetRandomEnabledLoadoutOG)>(Function);
        for (const uintptr_t Site : Finder::CallsTo(Function, false))
        {
            Hooks::RedirectCall(L"AFortAthenaMutator_InventoryOverride::GetRandomEnabledLoadout", reinterpret_cast<uint8_t*>(Site), reinterpret_cast<void*>(&GetRandomEnabledLoadout));
        }
    }
#endif
}

void AFortAthenaMutator_InventoryOverride::SelectRandomLoadoutForAll()
{
#if WITH_SERVER_CODE
    if (!GetRandomEnabledLoadoutOG || static_cast<const FScalableFloat&>(bSelectRandomLoadoutForAll).GetValueAtLevel(0.0f) == 0.0f)
    {
        return;
    }
    GetRandomLoadoutIndexForAll() = GetRandomEnabledLoadout(this, nullptr);
    UE_LOG(LogFort, Log, TEXT("%s: loadout %d for everyone"), *GetName(), GetRandomLoadoutIndexForAll());
#endif
}

void AFortAthenaMutator_ItemDropOnDeath::DropBotItemsOnDeath(AFortPawn* DeadPawn, const TMap<UFortItemDefinition*, int32_t>& Ammo) const
{
#if WITH_SERVER_CODE
    if (!DeadPawn || !HasItemsToDrop() || !UFortItemDefinition::StaticClass())
    {
        return;
    }
    // Each pickup at the pawn, facing its way, as 0xD30000 spawns them (K2_SpawnPickupInWorld with the root component's
    // location and rotation, tossed, at a random rotation).
    const FVector Location = DeadPawn->GetTransform().GetLocation();
    constexpr float DegreesToRadians = 3.1415926535897932f / 180.0f;
    const float Yaw = DeadPawn->GetActorRotation().Yaw * DegreesToRadians;
    const FVector Direction(FMath::Cos(Yaw), FMath::Sin(Yaw), 0.0f);
    UFortWorldItemDefinition* Dropped[64] = {};
    int32_t DropCounts[64] = {};
    int32_t NumDrops = 0;
    const auto Drop = [&](UFortItemDefinition* ItemDefinition, int32_t Count)
    {
        if (ItemDefinition && Count > 0 && NumDrops < 64)
        {
            Dropped[NumDrops] = reinterpret_cast<UFortWorldItemDefinition*>(ItemDefinition);
            DropCounts[NumDrops++] = Count;
        }
    };

    // The ammo: PercentAmmoToDrop of each stack (the count times it, rounded down), which the player keeps as well.
    const float PercentAmmo = PercentAmmoToDrop.GetValueAtLevel(0.0f);
    if (PercentAmmo > 0.0f)
    {
        for (const TPair<UFortItemDefinition*, int32_t>& Stack : Ammo)
        {
            Drop(Stack.Key, static_cast<int32_t>(static_cast<float>(Stack.Value) * PercentAmmo));
        }
    }

    // ItemsToDrop: the ammo entries, up to MaxAmmoTypeDrops of them at random; the resource entries, up to
    // MaxResourceTypeDrops; every other entry.
    const int32_t MaxAmmoTypes = static_cast<int32_t>(MaxAmmoTypeDrops.GetValueAtLevel(0.0f));
    const int32_t MaxResourceTypes = static_cast<int32_t>(MaxResourceTypeDrops.GetValueAtLevel(0.0f));
    TArray<const FItemsToDropOnDeath*> AmmoEntries;
    TArray<const FItemsToDropOnDeath*> ResourceEntries;
    TArray<const FItemsToDropOnDeath*> Picked;
    const TStructArray<FItemsToDropOnDeath>& Entries = ItemsToDrop;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        const FItemsToDropOnDeath& Entry = Entries[Index];
        const UFortItemDefinition* ItemDefinition = reinterpret_cast<const UFortItemDefinition*>(static_cast<UFortWorldItemDefinition*>(Entry.ItemToDrop));
        const uint8_t ItemType = ItemDefinition ? static_cast<uint8_t>(ItemDefinition->ItemType) : Reflection::InvalidEnumValue;
        if (ItemType != Reflection::InvalidEnumValue && ItemType == EFortItemType::GetAmmo())
        {
            AmmoEntries.Add(&Entry);
        }
        else if (ItemType != Reflection::InvalidEnumValue && ItemType == EFortItemType::GetWorldResource())
        {
            ResourceEntries.Add(&Entry);
        }
        else
        {
            Picked.Add(&Entry);
        }
    }
    const auto PickAtRandom = [&Picked](TArray<const FItemsToDropOnDeath*>& From, int32_t Max)
    {
        for (int32_t Count = 0; Count < Max && From.Num() > 0; ++Count)
        {
            const int32_t Index = FMath::Rand() % From.Num();
            Picked.Add(From[Index]);
            From.RemoveAt(Index);
        }
    };
    PickAtRandom(AmmoEntries, MaxAmmoTypes);
    PickAtRandom(ResourceEntries, MaxResourceTypes);
    for (const FItemsToDropOnDeath* Entry : Picked)
    {
        Drop(reinterpret_cast<UFortItemDefinition*>(static_cast<UFortWorldItemDefinition*>(Entry->ItemToDrop)), static_cast<int32_t>(Entry->NumberToDrop.GetValueAtLevel(0.0f)));
    }

    for (int32_t Index = 0; Index < NumDrops; ++Index)
    {
        UFortKismetLibrary::K2_SpawnPickupInWorld(reinterpret_cast<UObject*>(DeadPawn), Dropped[Index], DropCounts[Index], Location, Direction, 0, true, true, false);
    }
    UE_LOG(LogFort, Log, TEXT("ItemDropOnDeath: %s leaves %d stacks of ammo and items where it died"), *reinterpret_cast<UObject*>(DeadPawn)->GetName(), NumDrops);
#endif
}

void AFortAthenaMutator_ItemDropOnDeath::DropPlayerItemsOnDeath(AFortAthenaMutator_ItemDropOnDeath* This, AFortPawn* DeadPawn)
{
#if WITH_SERVER_CODE
    TMap<UFortItemDefinition*, int32_t> Ammo;
    AFortPlayerController* const Controller = DeadPawn ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(DeadPawn->Controller))) : nullptr;
    if (AFortInventory* const Inventory = Controller ? static_cast<AFortInventory*>(Controller->WorldInventory) : nullptr)
    {
        for (UFortWorldItem* Item : static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances)
        {
            const FFortItemEntry* const Entry = Item ? &static_cast<FFortItemEntry&>(Item->ItemEntry) : nullptr;
            UFortItemDefinition* const Definition = Entry ? static_cast<UFortItemDefinition*>(Entry->ItemDefinition) : nullptr;
            const uint8_t ItemType = Definition ? static_cast<uint8_t>(Definition->ItemType) : Reflection::InvalidEnumValue;
            if (ItemType != Reflection::InvalidEnumValue && ItemType == EFortItemType::GetAmmo() && Entry->Count > 0)
            {
                Ammo.FindOrAdd(Definition) += Entry->Count;
            }
        }
    }
    This->DropBotItemsOnDeath(DeadPawn, Ammo);
#endif
}

bool AFortAthenaMutator_GravityMultiplier::GetGravityData(FGravityMovementData& OutData) const
{
    if (!IsAvailable())
    {
        return false;
    }
    const TArray<FGravityMovementData>& Data = CustomGravityData;
    const int32_t Index = GravityOverride;
    if (Index < 0 || Index >= Data.Num())
    {
        return false;
    }
    OutData = Data[Index];
    return true;
}

AFortAthenaMutator_CreativeWeaponSettings* AFortAthenaMutator_CreativeWeaponSettings::FindPreventingPickaxe(AFortPlayerControllerAthena* PlayerController)
{
#if WITH_SERVER_CODE
    // The rule is AFortAthenaMutator_WeaponSettings::FortGameModeAthena_ShouldPreventPickaxeInStartingInventory's (15.30
    // 0x2330380): prevented unless the pickaxe component's Enabled is 1. The Creative class overrides it to say nothing
    // (0x9DC160), as its option is for the island's game only.
    if (!PlayerController || !HasEmptyHandsWeapon() || !AFortMinigame::HasCurrentState() || !FFortMutatorIterator::IsAvailable()
        || !AFortPlayerControllerAthena::FindStaticFunction_GetMinigame())
    {
        return nullptr;
    }
    const AFortMinigame* const Minigame = PlayerController->GetMinigame();
    const uint8_t State = Minigame ? static_cast<uint8_t>(Minigame->CurrentState) : 0;
    if (!Minigame || State < EFortMinigameState::GetSetup() || State > EFortMinigameState::GetInProgress())
    {
        return nullptr;
    }
    const APawn* const Pawn = PlayerController->GetPawn();
    const UWorld* const World = PlayerController->GetWorld();
    AFortGameStateAthena* const GameState = Pawn && World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (!GameState)
    {
        return nullptr;
    }
    for (FFortMutatorIterator It(reinterpret_cast<const AActor*>(Pawn), GameState); It; ++It)
    {
        AFortAthenaMutator_CreativeWeaponSettings* const Mutator = Cast<AFortAthenaMutator_CreativeWeaponSettings>(It.operator->());
        const UFortWeaponSettingsComponent* const Settings = Mutator ? static_cast<UFortWeaponSettingsComponent*>(Mutator->PickAxeWeaponSettingsComponent) : nullptr;
        if (Settings && Settings->Enabled != 1)
        {
            return Mutator;
        }
    }
#endif
    return nullptr;
}

UFortWorldItemDefinition* AFortAthenaMutator_CreativeWeaponSettings::LoadEmptyHandsWeapon()
{
    const FPrimaryAssetId AssetId = EmptyHandsWeaponAssetId;
    const FString Path = AssetId.IsValid() ? UKismetSystemLibrary::GetSoftObjectReferenceFromPrimaryAssetId(AssetId) : FString();
    return Path.Len() > 0 ? Cast<UFortWorldItemDefinition>(LoadObject<UObject>(nullptr, *Path)) : nullptr;
}

void AFortAthenaMutator_CreativeWeaponSettings::UpdatePlayerPickaxe(AFortPlayerControllerAthena* PlayerController)
{
#if WITH_SERVER_CODE
    // Best guess: Epic's is likely in BeginPlay and EndPlay, which 21.40 has as overrides that only call the base.
    if (!PlayerController || !HasEmptyHandsWeapon())
    {
        return;
    }
    AFortAthenaMutator_CreativeWeaponSettings* const Mutator = FindPreventingPickaxe(PlayerController);
    const FFortItemEntry* const Held = PlayerController->FindPickaxeEntry(nullptr);
    const UFortItemDefinition* const HeldDefinition = Held ? static_cast<UFortItemDefinition*>(Held->ItemDefinition) : nullptr;
    if (Mutator)
    {
        UFortWorldItemDefinition* const EmptyHands = Mutator->LoadEmptyHandsWeapon();
        if (HeldDefinition && HeldDefinition == EmptyHands)
        {
            return;
        }
        if (Held)
        {
            const FGuid HeldGuid = Held->ItemGuid;
            PlayerController->RemoveInventoryItem(HeldGuid, 1, true, true);
        }
        if (EmptyHands)
        {
            UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, EmptyHands, 1, false);
            const FFortItemEntry* const Entry = PlayerController->FindPickaxeEntry(EmptyHands);
            if (Entry && AFortPlayerController::FindStaticFunction_ClientEquipItem())
            {
                PlayerController->ClientEquipItem(Entry->ItemGuid, true);
            }
        }
        UE_LOG(LogFort, Log, TEXT("CreativeWeaponSettings: %s plays without a pickaxe (%s)"), *PlayerController->GetName(), *GetNameSafe(EmptyHands));
        return;
    }
    // The game is over, or the player left it: only the empty hands go, whatever else a playlist put in the slot stays.
    // The name CreativeMutator_WeaponSettings_C's EmptyHandsWeaponAssetId has: its mutator may be gone with the game.
    static const FName EmptyHandsName(L"WID_EventMode_Hands_Activator");
    if (HeldDefinition && HeldDefinition->GetFName() == EmptyHandsName)
    {
        const FGuid HeldGuid = Held->ItemGuid;
        PlayerController->RemoveInventoryItem(HeldGuid, 1, true, true);
        PlayerController->GiveLoadoutPickaxe();
    }
#endif
}
