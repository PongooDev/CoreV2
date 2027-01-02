#include "pch.h"
#include "FortAthenaMutator_ArsenicCore.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/FortAthenaVehicle.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Creative/CreativeQuickbarComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortAthenaMutator_ConsumePickups.h"
#include "FortControllerComponent_ConsumePickups.h"
#include "FortKismetLibrary.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogArsenicCore, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogArsenicCore)

static void (*ArsenicCoreOnGamePhaseChanged)(AFortAthenaMutator_ArsenicCore* This, uint8_t NewPhase) = nullptr;
static uint8_t (*ArsenicCoreOnPawnDeathBeforeRespawning)(AFortAthenaMutator_ArsenicCore* This, AFortPlayerPawnAthena* DeadPawn) = nullptr;
static uint8_t (*ArsenicCoreOnPawnDeathNoRespawning)(AFortAthenaMutator_ArsenicCore* This, AFortPlayerPawnAthena* DeadPawn) = nullptr;
static uint8_t (*ArsenicCoreOnFinishRestartPlayer)(AFortAthenaMutator_ArsenicCore* This, AController* RestartedPlayer) = nullptr;
static void (*ArsenicCoreOnLogout)(AFortAthenaMutator_ArsenicCore* This, AController* ExitingController) = nullptr;
static uint8_t (*ArsenicCoreCheckWinCondition)(AFortAthenaMutator_ArsenicCore* This, void* Player, void* KillerPlayerState, void* FinisherPawn, void* FinishingWeapon, void* Param5, uintptr_t DeathCause, uintptr_t Param7) = nullptr;

// The game mode's team change takes the player out of the alive players and adds them again: its win check waits for the
// one the death's own body ends in.
static bool bChangingTeams = false;
// Whose Logout runs: still in the PlayerArray, and part of the match no more.
static TWeakObjectPtr<AController> LeavingPlayer;
// The mutator whose BindVehicles listens to its world's spawns.
static TWeakObjectPtr<AFortAthenaMutator_ArsenicCore> VehicleBinder;

static AFortGameStateAthena* GameStateOf(const AFortAthenaMutator_ArsenicCore* Mutator)
{
    return Mutator->GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(Mutator->GetWorld()->GetGameState())) : nullptr;
}

// Null for who takes no part in the match (the guards and characters).
static AController* ControllerOf(AFortPlayerStateAthena* PlayerState)
{
    AController* const Controller = PlayerState ? Cast<AController>(reinterpret_cast<UObject*>(reinterpret_cast<AActor*>(PlayerState)->GetOwner())) : nullptr;
    return UFortServerBotManagerAthena::IsNonParticipant(reinterpret_cast<const UObject*>(Controller)) ? nullptr : Controller;
}

static AFortPlayerStateAthena* PlayerStateOf(AController* Controller)
{
    return Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
}

static TArray<AFortPlayerStateAthena*> GetParticipants(const AFortAthenaMutator_ArsenicCore* Mutator)
{
    TArray<AFortPlayerStateAthena*> Participants;
    if (AFortGameStateAthena* const GameState = GameStateOf(Mutator))
    {
        for (APlayerState* const PlayerState : static_cast<TArray<APlayerState*>&>(GameState->PlayerArray))
        {
            AFortPlayerStateAthena* const AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
            AController* const Controller = ControllerOf(AthenaState);
            if (Controller && Controller != LeavingPlayer.Get())
            {
                Participants.Add(AthenaState);
            }
        }
    }
    return Participants;
}

bool AFortAthenaMutator_ArsenicCore::IsAvailable()
{
    return StaticClass() && Member_ArsenicCorePlayerComponentClass.IsAvailable() && Member_ConsumePickupsMutator.IsAvailable() && Member_GhostItemList.IsAvailable()
        && Member_GhostPlayerStates.IsAvailable() && Member_HumanPlayerPawnDataList.IsAvailable() && Member_PopulationTracker.IsAvailable() && FArsenicCoreHumanPawnData::IsAvailable()
        && FindStaticFunction_GetGhostTeam() && FindStaticFunction_GetEliminatedPlayersTeamId() && FindStaticFunction_IsGhostThatPermaDiedTeam() && UArsenicCorePlayerComponent::IsAvailable()
        && AFortPlayerStateAthena::HasSquadId();
}

// The squads still in the match, by their SquadId (14.40 +0x830, unreflected: Core's name). The death's body (0x13B09E0)
// takes one out as its last player is out, and places it behind those left.
TArray<uint8_t>& AFortAthenaMutator_ArsenicCore::GetParticipatingSquads()
{
    return *reinterpret_cast<TArray<uint8_t>*>(reinterpret_cast<uint8_t*>(this) + Member_PopulationTracker.GetOffsetChecked() - static_cast<ptrdiff_t>(sizeof(FScriptArray)));
}

// The build numbers the teams in its constructor (14.40 0x13B0080's ArsenicCore one: Shadows 103, the eliminated 104, the
// winners' eliminated 105) and has no question that gives the second, only whether a team is it.
uint8_t AFortAthenaMutator_ArsenicCore::GetGhostLostTeam()
{
    static int32_t LostTeam = -1;
    for (int32_t Team = 0; Team <= 255 && LostTeam < 0; ++Team)
    {
        Reflection::FParams Params(FindStaticFunction_IsGhostThatPermaDiedTeam());
        Params.Set(L"TeamId", static_cast<uint8_t>(Team));
        Params.Call(this);
        LostTeam = Params.Take<bool>(L"ReturnValue") ? Team : -1;
    }
    return static_cast<uint8_t>(FMath::Max(LostTeam, 0));
}

static uint8_t CallGetTeam(AFortAthenaMutator_ArsenicCore* Mutator, UFunction* Function)
{
    Reflection::FParams Params(Function);
    Params.Call(Mutator);
    return Params.Take<uint8_t>(L"ReturnValue");
}

bool AFortAthenaMutator_ArsenicCore::IsPlayingTeam(uint8_t Team)
{
    return Team != GetGhostLostTeam() && Team != CallGetTeam(this, FindStaticFunction_GetEliminatedPlayersTeamId());
}

void AFortAthenaMutator_ArsenicCore::HandleInitNewPlayer(AController* NewPlayer)
{
#if WITH_SERVER_CODE
    UClass* const ComponentClass = ArsenicCorePlayerComponentClass;
    if (!NewPlayer || !ComponentClass || !ComponentClass->IsChildOf(UArsenicCorePlayerComponent::StaticClass()) || UArsenicCorePlayerComponent::FindFor(NewPlayer))
    {
        return;
    }
    UArsenicCorePlayerComponent* const Component = static_cast<UArsenicCorePlayerComponent*>(UCreativeQuickbarComponent::CreateFor(reinterpret_cast<AActor*>(NewPlayer), ComponentClass));
    if (!Component)
    {
        UE_LOG(LogArsenicCore, Warning, TEXT("Midas' Revenge: %s got no ArsenicCorePlayerComponent"), *NewPlayer->GetName());
        return;
    }
    Component->ManagingMutator = this;
    Component->CurrentPlayerStatus = static_cast<uint8_t>(EArsenicCorePlayerStatus::Human);
    if (AFortAthenaMutator_ConsumePickups::IsAvailable())
    {
        AFortAthenaMutator_ConsumePickups* Mutator = ConsumePickupsMutator;
        if (!Mutator)
        {
            const TArray<AActor*> Mutators = UGameplayStatics::GetAllActorsOfClass(this, AFortAthenaMutator_ConsumePickups::StaticClass());
            Mutator = Mutators.Num() > 0 ? static_cast<AFortAthenaMutator_ConsumePickups*>(reinterpret_cast<UObject*>(Mutators[0])) : nullptr;
            ConsumePickupsMutator = Mutator;
        }
        if (Mutator)
        {
            // Epic's place is OnAllGameplayModifiersRegistered, whose slot (14.40 0xE18) is stripped and which nothing calls
            // while a mutator may still load: the first player comes after them all.
            Mutator->SetManagerObject(this);
            Mutator->HandleInitNewPlayer(NewPlayer);
        }
    }
#endif
}

void AFortAthenaMutator_ArsenicCore::HandleInitNewPlayerForAll(APlayerController* NewPlayer)
{
#if WITH_SERVER_CODE
    if (!NewPlayer || !IsAvailable())
    {
        return;
    }
    for (AActor* const Mutator : UGameplayStatics::GetAllActorsOfClass(NewPlayer, StaticClass()))
    {
        static_cast<AFortAthenaMutator_ArsenicCore*>(reinterpret_cast<UObject*>(Mutator))->HandleInitNewPlayer(reinterpret_cast<AController*>(NewPlayer));
    }
#endif
}

void AFortAthenaMutator_ArsenicCore::SetPlayerStatus(UArsenicCorePlayerComponent* Component, EArsenicCorePlayerStatus NewStatus)
{
#if WITH_SERVER_CODE
    Component->CurrentPlayerStatus = static_cast<uint8_t>(NewStatus);
    AController* const Controller = Cast<AController>(reinterpret_cast<UObject*>(Component->GetOwner()));
    AFortPlayerStateAthena* const PlayerState = PlayerStateOf(Controller);
    if (!PlayerState)
    {
        return;
    }
    Component->GetOwner()->ForceNetUpdate();
    const uint8_t Squad = PlayerState->SquadId;
    for (AFortPlayerStateAthena* const Other : GetParticipants(this))
    {
        UArsenicCorePlayerComponent* const OtherComponent = static_cast<uint8_t>(Other->SquadId) == Squad ? UArsenicCorePlayerComponent::FindFor(ControllerOf(Other)) : nullptr;
        if (OtherComponent)
        {
            OtherComponent->SetSquadMemberArsenicCorePlayerStatus(PlayerState, NewStatus);
        }
    }
    AFortAthenaMutator_ConsumePickups* const Mutator = ConsumePickupsMutator;
    if (Mutator && AFortAthenaMutator_ConsumePickups_ArsenicCore::StaticClass() && Mutator->IsA(AFortAthenaMutator_ConsumePickups_ArsenicCore::StaticClass()))
    {
        static_cast<AFortAthenaMutator_ConsumePickups_ArsenicCore*>(Mutator)->OnPlayerStatusChanged(PlayerState, NewStatus);
    }
    UE_LOG(LogArsenicCore, Log, TEXT("Midas' Revenge: %s (squad %d, team %d) has status %d"), *Controller->GetName(), static_cast<int32_t>(Squad), static_cast<int32_t>(static_cast<uint8_t>(PlayerState->TeamIndex)),
        static_cast<int32_t>(NewStatus));
#endif
}

void AFortAthenaMutator_ArsenicCore::SetHumanPawn(AFortPlayerStateAthena* PlayerState, AFortPlayerPawnAthena* Pawn)
{
#if WITH_SERVER_CODE
    TStructArray<FArsenicCoreHumanPawnData>& List = HumanPlayerPawnDataList;
    for (int32_t Index = List.Num() - 1; Index >= 0; --Index)
    {
        if (static_cast<AFortPlayerStateAthena*>(List[Index].PlayerState) == PlayerState)
        {
            List.RemoveAt(Index);
        }
    }
    if (Pawn)
    {
        FArsenicCoreHumanPawnData& Data = List.AddDefaulted();
        Data.Pawn = reinterpret_cast<AActor*>(Pawn);
        Data.PlayerState = PlayerState;
    }
    ForceNetUpdate();
#endif
}

void AFortAthenaMutator_ArsenicCore::ChangePlayerTeam(AController* Controller, uint8_t NewTeam)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    AFortPlayerControllerAthena* const PlayerController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller));
    bChangingTeams = true;
    if (PlayerController)
    {
        UFortKismetLibrary::ChangeTeam(reinterpret_cast<AActor*>(PlayerController), nullptr, NewTeam, FGameplayTagContainer());
        // The change adds the player to the alive ones again (14.40 0x2058560), which only a Shadow is.
        if (GameMode && Natives::AFortGameModeAthena_RemoveFromAlivePlayers && NewTeam != CallGetTeam(this, FindStaticFunction_GetGhostTeam()))
        {
            Natives::AFortGameModeAthena_RemoveFromAlivePlayers(GameMode, PlayerController, nullptr, nullptr, nullptr, EDeathCause::GetTeamSwitchSuicide(), true);
        }
    }
    else if (GameMode && Finder::ResolveTeamChangeLive())
    {
        CallVirtual<bool>(static_cast<AFortGameMode*>(GameMode), Natives::AFortGameMode_AttemptChangeTeamInfoForControllerIndex, static_cast<uint32_t>(NewTeam), Controller);
    }
    bChangingTeams = false;
#endif
}

void AFortAthenaMutator_ArsenicCore::OnGamePhaseChanged(uint8_t NewPhase)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || (NewPhase != EAthenaGamePhase::GetAircraft() && NewPhase != EAthenaGamePhase::GetSafeZones()))
    {
        return;
    }
    // Everyone is in: the joined players have their squads by now, and the bots had no HandleInitNewPlayer.
    const TArray<AFortPlayerStateAthena*> Participants = GetParticipants(this);
    for (AFortPlayerStateAthena* const PlayerState : Participants)
    {
        HandleInitNewPlayer(ControllerOf(PlayerState));
    }
    for (AFortPlayerStateAthena* const PlayerState : Participants)
    {
        AddToParticipatingSquads(PlayerState);
    }
    BindVehicles();
    UE_LOG(LogArsenicCore, Log, TEXT("Midas' Revenge: %d players in %d squads"), Participants.Num(), GetParticipatingSquads().Num());
#endif
}

void AFortAthenaMutator_ArsenicCore::AddToParticipatingSquads(AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    UArsenicCorePlayerComponent* const Component = UArsenicCorePlayerComponent::FindFor(ControllerOf(PlayerState));
    if (!Component || Component->GetStatus() == EArsenicCorePlayerStatus::EliminatedGhost)
    {
        return;
    }
    const uint8_t Squad = PlayerState->SquadId;
    TArray<uint8_t>& Squads = GetParticipatingSquads();
    if (!Squads.Contains(Squad))
    {
        Squads.Add(Squad);
    }
    for (AFortPlayerStateAthena* const Other : GetParticipants(this))
    {
        UArsenicCorePlayerComponent* const OtherComponent = static_cast<uint8_t>(Other->SquadId) == Squad ? UArsenicCorePlayerComponent::FindFor(ControllerOf(Other)) : nullptr;
        if (OtherComponent)
        {
            Component->SetSquadMemberArsenicCorePlayerStatus(Other, OtherComponent->GetStatus());
            OtherComponent->SetSquadMemberArsenicCorePlayerStatus(PlayerState, Component->GetStatus());
        }
    }
#endif
}

// Before the build's body (14.40 0x13B0770), which wants a human and ends in the win check.
void AFortAthenaMutator_ArsenicCore::AFortGameModeAthena_OnPawnDeathBeforeRespawning(AFortPlayerPawnAthena* DeadPawn)
{
#if WITH_SERVER_CODE
    AController* const Controller = DeadPawn ? static_cast<AController*>(DeadPawn->Controller) : nullptr;
    AFortPlayerStateAthena* const PlayerState = PlayerStateOf(Controller);
    TArray<AFortPlayerStateAthena*>& Ghosts = GhostPlayerStates;
    if (PlayerState && !Ghosts.Contains(PlayerState))
    {
        Ghosts.Add(PlayerState);
    }
    ChangePlayerTeam(Controller, CallGetTeam(this, FindStaticFunction_GetGhostTeam()));
    ForceNetUpdate();
#endif
}

// Before the build's body (14.40 0x13B09E0), which places the squad when none of it is left and ends in the win check.
void AFortAthenaMutator_ArsenicCore::AFortGameModeAthena_OnPawnDeathNoRespawning(AFortPlayerPawnAthena* DeadPawn)
{
#if WITH_SERVER_CODE
    // Eliminated at the wheel: the seat may not be left before the pawn goes.
    if (AFortAthenaVehicle* const Vehicle = DeadPawn ? Cast<AFortAthenaVehicle>(reinterpret_cast<UObject*>(DeadPawn->GetVehicleActor())) : nullptr)
    {
        UpdateVehiclePossession(Vehicle, reinterpret_cast<const AActor*>(DeadPawn));
    }
    EliminatePlayer(DeadPawn ? static_cast<AController*>(DeadPawn->Controller) : nullptr);
#endif
}

void AFortAthenaMutator_ArsenicCore::EliminatePlayer(AController* Controller)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* const PlayerState = PlayerStateOf(Controller);
    UArsenicCorePlayerComponent* const Component = UArsenicCorePlayerComponent::FindFor(Controller);
    if (!PlayerState || !Component || Component->GetStatus() == EArsenicCorePlayerStatus::EliminatedGhost)
    {
        return;
    }
    SetHumanPawn(PlayerState, nullptr);
    static_cast<TArray<AFortPlayerStateAthena*>&>(GhostPlayerStates).RemoveSingle(PlayerState);
    ChangePlayerTeam(Controller, GetGhostLostTeam());
    SetPlayerStatus(Component, EArsenicCorePlayerStatus::EliminatedGhost);
#endif
}

void AFortAthenaMutator_ArsenicCore::FortGameModeAthena_OnFinishRestartPlayer(AController* RestartedPlayer)
{
#if WITH_SERVER_CODE
    UArsenicCorePlayerComponent* const Component = UArsenicCorePlayerComponent::FindFor(RestartedPlayer);
    AFortPlayerStateAthena* const PlayerState = PlayerStateOf(RestartedPlayer);
    if (!Component || !PlayerState)
    {
        return;
    }
    if (Component->GetStatus() == EArsenicCorePlayerStatus::Transforming_HumanToGhost)
    {
        SetHumanPawn(PlayerState, nullptr);
        SetUpGhost(RestartedPlayer);
        SetPlayerStatus(Component, EArsenicCorePlayerStatus::Ghost);
    }
    else if (Component->GetStatus() == EArsenicCorePlayerStatus::Human)
    {
        SetHumanPawn(PlayerState, Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(RestartedPlayer->Pawn))));
        // Who joined after OnGamePhaseChanged took the squads in.
        if (GetParticipatingSquads().Num() > 0)
        {
            AddToParticipatingSquads(PlayerState);
        }
    }
#endif
}

// Before AFortGameModeAthena::Logout (14.40 0x2077480) takes the player off its team. The build's body only counts who left. A
// squad leaves the match with its last player, as the death's body (0x13B09E0) has it, which a leaver doesn't always reach.
void AFortAthenaMutator_ArsenicCore::AFortGameModeAthena_OnLogout(AController* ExitingController)
{
#if WITH_SERVER_CODE
    UArsenicCorePlayerComponent* const Component = UArsenicCorePlayerComponent::FindFor(ExitingController);
    AFortPlayerStateAthena* const PlayerState = PlayerStateOf(ExitingController);
    AFortGameStateAthena* const GameState = GameStateOf(this);
    TArray<uint8_t>& Squads = GetParticipatingSquads();
    if (!Component || !PlayerState || !GameState || Squads.Num() == 0 || static_cast<uint8_t>(GameState->GamePhase) >= EAthenaGamePhase::GetEndGame())
    {
        return;
    }
    LeavingPlayer = ExitingController;
    const uint8_t Squad = PlayerState->SquadId;
    TArray<AFortPlayerStateAthena*> SquadMembers;
    SquadMembers.Add(PlayerState);
    bool bSquadLeft = false;
    for (AFortPlayerStateAthena* const Other : GetParticipants(this))
    {
        const UArsenicCorePlayerComponent* const OtherComponent = static_cast<uint8_t>(Other->SquadId) == Squad ? UArsenicCorePlayerComponent::FindFor(ControllerOf(Other)) : nullptr;
        if (OtherComponent)
        {
            SquadMembers.Add(Other);
            bSquadLeft = bSquadLeft || OtherComponent->GetStatus() != EArsenicCorePlayerStatus::EliminatedGhost;
        }
    }
    // Not the only squad: its place would be 1.
    if (!bSquadLeft && Squads.Num() > 1 && Squads.Contains(Squad))
    {
        const int32_t Place = Squads.Num();
        Squads.RemoveSingle(Squad);
        for (AFortPlayerStateAthena* const Member : SquadMembers)
        {
            Member->Place = Place;
        }
        UE_LOG(LogArsenicCore, Log, TEXT("Midas' Revenge: squad %d left the match, place %d"), static_cast<int32_t>(Squad), Place);
    }
    SetHumanPawn(PlayerState, nullptr);
    static_cast<TArray<AFortPlayerStateAthena*>&>(GhostPlayerStates).RemoveSingle(PlayerState);
    // Who waits to come back is still among the alive players, and Logout takes nobody out whose pawn was hurt a moment ago: it
    // kills that pawn, which is dead already.
    if (Component->GetStatus() == EArsenicCorePlayerStatus::Transforming_HumanToGhost)
    {
        EliminatePlayer(ExitingController);
    }
    GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_ArsenicCore::CheckWinConditionOnPlayerLeft));
#endif
}

// Logout has a win check only for who was still among the alive players, and the leaver's team is certain to be rid of them now.
void AFortAthenaMutator_ArsenicCore::CheckWinConditionOnPlayerLeft()
{
#if WITH_SERVER_CODE
    LeavingPlayer = TWeakObjectPtr<AController>();
    CheckWinConditionOnPlayerRemovalHK(this, nullptr, nullptr, nullptr, nullptr, nullptr, EDeathCause::GetLoggedOut(), 0);
#endif
}

// The death's own drop left what can't be dropped, the pickaxe with it: a Shadow has its claws and powers only. The
// building pieces and the edit tool stay (GE_ArsenicCore_BlockActions blocks them), as the client's quick bars want them.
void AFortAthenaMutator_ArsenicCore::SetUpGhost(AController* Controller)
{
#if WITH_SERVER_CODE
    AFortPlayerPawnAthena* const Pawn = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn)));
    if (!Pawn)
    {
        UE_LOG(LogArsenicCore, Warning, TEXT("Midas' Revenge: %s came back without a pawn"), *Controller->GetName());
        return;
    }
    AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Controller));
    AFortAthenaAIBotController* const Bot = !PlayerController && AFortAthenaAIBotController::HasInventory() ? Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(Controller)) : nullptr;
    AFortInventory* const Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : Bot ? static_cast<AFortInventory*>(Bot->Inventory) : nullptr;

    FFortAthenaLoadout* const Loadout = Pawn->GetCosmeticLoadout();
    if (Loadout && FFortAthenaLoadout::HasSkyDiveContrail() && Member_GhostContrails.IsAvailable() && static_cast<UObject*>(GhostContrails))
    {
        Loadout->SkyDiveContrail = static_cast<UObject*>(GhostContrails);
        Pawn->CallCosmeticLoadoutOnRep();
    }

    int32_t Given = 0;
    if (Inventory)
    {
        static UClass* const BuildingClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortBuildingItemDefinition");
        static UClass* const EditToolClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortEditToolItemDefinition");
        const TArray<UFortWorldItem*> Items = static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances;
        for (UFortWorldItem* const Item : Items)
        {
            const UFortItemDefinition* const Definition = Item ? static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(Item->ItemEntry).ItemDefinition) : nullptr;
            if (!Definition || (BuildingClass && Definition->IsA(BuildingClass)) || (EditToolClass && Definition->IsA(EditToolClass)))
            {
                continue;
            }
            const FGuid ItemGuid = static_cast<FFortItemEntry&>(Item->ItemEntry).ItemGuid;
            if (PlayerController)
            {
                PlayerController->RemoveInventoryItem(ItemGuid, -1, false, true);
            }
            else
            {
                Inventory->RemoveWorldItem(Item);
            }
        }
        TStructArray<FItemAndCount>& GhostItems = GhostItemList;
        for (int32_t Index = 0; Index < GhostItems.Num(); ++Index)
        {
            UFortWorldItemDefinition* const Definition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(GhostItems[Index].Item));
            const int32_t Count = GhostItems[Index].Count;
            if (!Definition || Count <= 0)
            {
                continue;
            }
            if (PlayerController)
            {
                UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, Definition, Count, false);
            }
            else if (UFortItem* const Item = Definition->CreateTemporaryItemInstanceBP(Count, 1))
            {
                Inventory->AddWorldItemCopy(nullptr, static_cast<FFortItemEntry&>(static_cast<UFortWorldItem*>(Item)->ItemEntry), Count, Count);
            }
            Given += Inventory->GetItemQuantity(Definition) > 0 ? 1 : 0;
        }
    }
    // What a Shadow drops is what it fed on (AFortAthenaMutator_ConsumePickups, ItemsToDropOnDeath). Its powers' own definitions
    // don't forbid a drop, but their pickups are placeholders ("[PH] Melee"). Best guess at Epic's switch: the
    // pawn's own, which the bots' death (14.40 0x1D83570) and a player's (AFortPlayerControllerAthena::DropInventoryOnDeath) ask.
    if (AFortPlayerPawnAthena::HasShouldDropItemsOnDeath())
    {
        Pawn->bShouldDropItemsOnDeath = false;
    }
    // The items' effects set the maximum (Arsenic.Ghost.MaxHealth), and a Shadow has no shield.
    Pawn->SetHealth(Pawn->GetMaxHealth());
    Pawn->SetShield(0.0f);
    UE_LOG(LogArsenicCore, Log, TEXT("Midas' Revenge: %s is a Shadow, with %d of %d items and %.0f health"), *Controller->GetName(), Given, static_cast<TStructArray<FItemAndCount>&>(GhostItemList).Num(), Pawn->GetHealth());
#endif
}

// A Shadow's spawner data (RespawnSpawnerDataClass, BP_AISpawnerData_Phoebe_Arsenic_Ghost) sets the bot up only after
// FortGameModeAthena_OnFinishRestartPlayer, and its inherited inventory component gives every new pawn the pickaxe. With one in a
// slot the ghosts' own MeleeAttack evaluator (14.40 0x1F92A90) refuses the claws: it takes a gadget's weapon for its attack
// only while no slot has a melee weapon (0x1D80740).
void AFortAthenaMutator_ArsenicCore::OnBotInventoryInitialized(AController* Bot)
{
#if WITH_SERVER_CODE
    const UArsenicCorePlayerComponent* const Component = UArsenicCorePlayerComponent::FindFor(Bot);
    AFortAthenaMutator_ArsenicCore* const Mutator = Component && Component->GetStatus() == EArsenicCorePlayerStatus::Ghost ? static_cast<AFortAthenaMutator_ArsenicCore*>(Component->ManagingMutator) : nullptr;
    AFortAthenaAIBotController* const BotController = Mutator && Member_GhostWeaponItemDefinition.IsAvailable() ? Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(Bot)) : nullptr;
    if (BotController)
    {
        BotController->ReplacePickaxe(Mutator->GhostWeaponItemDefinition);
    }
#endif
}

// A Shadow's scream (GA_ArsenicCore_Scream, CheckPopulationAndRatioNearLocation) asks this for each enemy between its two
// ranges, and leaves out who has more than Arsenic.Scream.OuterRangeMaxNearbyPopulation around or more Shadows for each of the
// living than OuterRangeMaxNearbyGhostHumanRatio. 14.40's body (0x13B73C0) and 14.50's (0x13BAF00) only write two zeros, so all
// of them passed. No build has Epic's body. What it counts is AArsenicCorePopulationTracker's cell
// (FArsenicCorePopulationGridCellData: the players and the bots of both sides, on a flat grid the tracker refreshes a few
// cells a frame); counted here as it is asked, so by the pawns' own places instead of their cells'. Best guesses: a
// tracker that is switched off answers what the stub does, and with none of the living around the ratio is the Shadows' number.
void AFortAthenaMutator_ArsenicCore::GetPopulationAndGhostHumanRatioInRadius(const FVector& CenterLocation, float Radius, float& OutPopulation, float& OutGhostHumanRatio) const
{
    OutPopulation = 0.0f;
    OutGhostHumanRatio = 0.0f;
#if WITH_SERVER_CODE
    if (Radius <= 0.0f || (Member_bEnablePopulationTracker.IsAvailable() && static_cast<const FScalableFloat&>(bEnablePopulationTracker).GetValueAtLevel(0.0f) == 0.0f))
    {
        return;
    }
    int32_t NumHumans = 0;
    int32_t NumGhosts = 0;
    for (AFortPlayerStateAthena* const PlayerState : GetParticipants(this))
    {
        AController* const Controller = ControllerOf(PlayerState);
        const AFortPlayerPawnAthena* const Pawn = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn)));
        if (!Pawn || Pawn->IsDead())
        {
            continue;
        }
        const FVector Offset = reinterpret_cast<const AActor*>(Pawn)->GetTransform().GetLocation() - CenterLocation;
        if (FMath::Square(Offset.X) + FMath::Square(Offset.Y) > FMath::Square(Radius))
        {
            continue;
        }
        const UArsenicCorePlayerComponent* const Component = UArsenicCorePlayerComponent::FindFor(Controller);
        const EArsenicCorePlayerStatus Status = Component ? Component->GetStatus() : EArsenicCorePlayerStatus::None;
        NumHumans += Status == EArsenicCorePlayerStatus::Human ? 1 : 0;
        NumGhosts += Status == EArsenicCorePlayerStatus::Ghost ? 1 : 0;
    }
    OutPopulation = static_cast<float>(NumHumans + NumGhosts);
    OutGhostHumanRatio = static_cast<float>(NumGhosts) / static_cast<float>(FMath::Max(NumHumans, 1));
    UE_LOG(LogArsenicCore, Verbose, TEXT("Midas' Revenge: %d living and %d Shadow(s) within %.0f of (%.0f, %.0f)"), NumHumans, NumGhosts, Radius, CenterLocation.X, CenterLocation.Y);
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_ArsenicCore::execGetPopulationAndGhostHumanRatioInRadius)
{
    P_GET_STRUCT(FVector, Z_Param_CenterLocation);
    P_GET_PROPERTY(UFloatProperty, Z_Param_Radius);
    float PopulationStorage = 0.0f;
    float& Z_Param_Out_OutPopulation = P_STACK.StepCompiledInRef<UFloatProperty, float>(&PopulationStorage);
    float RatioStorage = 0.0f;
    float& Z_Param_Out_OutGhostHumanRatio = P_STACK.StepCompiledInRef<UFloatProperty, float>(&RatioStorage);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_ArsenicCore*>(Context)->GetPopulationAndGhostHumanRatioInRadius(Z_Param_CenterLocation, Z_Param_Radius, Z_Param_Out_OutPopulation, Z_Param_Out_OutGhostHumanRatio);
    P_NATIVE_END;
}

bool AFortAthenaMutator_ArsenicCore::HasBotScreamData()
{
    return Member_bBotsUseOwnScreamData.IsAvailable() && Member_bBotsUsePlayerScreamData.IsAvailable() && Member_bBotsUseOtherBotsScreamData.IsAvailable()
        && Member_BotScreamDataShareRadius.IsAvailable() && Member_MaxBotScreamStimDistance.IsAvailable() && Member_BotChanceToIgnoreScreamStimFromPlayerScream.IsAvailable()
        && Member_BotChanceToIgnoreScreamStimFromOtherBotScream.IsAvailable() && Member_BotChanceToIgnoreScreamStimFromOwnScream.IsAvailable() && Member_MaxNearbyGhostHumanRatioForBotScreamStim.IsAvailable()
        && Member_MaxNearbyPopulationForBotScreamStim.IsAvailable() && Member_BotScreamStimNearbyRadius.IsAvailable();
}

// GA_ArsenicCore_Scream (CreateGhostBotStimuli) hands over whom a scream found, null for what is no player's pawn; the
// screamer is a player or a bot. 14.40's body (exec 0x13BEB50) and 14.50's (0x13C2500) only free the array. Best guess, no
// build has Epic's: the mutator's bot scream values say who listens and to what, and the build tells its bots of an enemy
// another one knows in one way everywhere (14.40 0x1D86B20, OnServerMarkerAdded; 0x1FCDFE0, 0x1FCF400): QueueStim with
// EStimType::Enemy, strength 1, no direction and no tag. The bot then heads for the enemy's last known position, for as long
// and as far as its skills say (the ghosts' 16 + 5 s, 120 + 50 m). Guessed too: each bot rolls once a scream whether it
// ignores it, at its own skill.
void AFortAthenaMutator_ArsenicCore::CreateGhostBotStimuliFromScream(AFortPlayerPawnAthena* ScreamerPawn, const TArray<AFortPlayerPawnAthena*>& RevealedHumans)
{
#if WITH_SERVER_CODE
    AController* const Screamer = ScreamerPawn ? static_cast<AController*>(ScreamerPawn->Controller) : nullptr;
    if (!Screamer || !AFortAthenaAIBotController::StaticClass() || !HasBotScreamData())
    {
        return;
    }
    const auto LocationOf = [](const AFortPlayerPawnAthena* Pawn) { return reinterpret_cast<const AActor*>(Pawn)->GetTransform().GetLocation(); };
    const auto ValueOf = [](const FScalableFloat& Value, float Level = 0.0f) { return Value.GetValueAtLevel(Level); };

    TArray<AFortPlayerPawnAthena*> Humans;
    for (AFortPlayerPawnAthena* const Human : RevealedHumans)
    {
        if (!Human || Human->IsDead())
        {
            continue;
        }
        float Population = 0.0f;
        float GhostHumanRatio = 0.0f;
        GetPopulationAndGhostHumanRatioInRadius(LocationOf(Human), ValueOf(BotScreamStimNearbyRadius), Population, GhostHumanRatio);
        if (Population <= ValueOf(MaxNearbyPopulationForBotScreamStim) && GhostHumanRatio <= ValueOf(MaxNearbyGhostHumanRatioForBotScreamStim))
        {
            Humans.Add(Human);
        }
    }
    if (Humans.Num() == 0)
    {
        return;
    }

    const bool bScreamerIsBot = Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(Screamer)) != nullptr;
    const FVector ScreamLocation = LocationOf(ScreamerPawn);
    const float ShareRadius = ValueOf(BotScreamDataShareRadius);
    int32_t NumBots = 0;
    for (AFortPlayerStateAthena* const PlayerState : GetParticipants(this))
    {
        AController* const Controller = ControllerOf(PlayerState);
        AFortAthenaAIBotController* const Bot = Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(Controller));
        const AFortPlayerPawnAthena* const BotPawn = Bot ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
        const UArsenicCorePlayerComponent* const Component = BotPawn && !BotPawn->IsDead() ? UArsenicCorePlayerComponent::FindFor(Controller) : nullptr;
        if (!Component || Component->GetStatus() != EArsenicCorePlayerStatus::Ghost)
        {
            continue;
        }
        const bool bOwnScream = Controller == Screamer;
        const FVector BotLocation = LocationOf(BotPawn);
        const float Skill = Bot->Skill;
        const float UseData = bOwnScream ? ValueOf(bBotsUseOwnScreamData) : bScreamerIsBot ? ValueOf(bBotsUseOtherBotsScreamData) : ValueOf(bBotsUsePlayerScreamData);
        const float ChanceToIgnore = bOwnScream ? ValueOf(BotChanceToIgnoreScreamStimFromOwnScream, Skill)
            : bScreamerIsBot                    ? ValueOf(BotChanceToIgnoreScreamStimFromOtherBotScream, Skill)
                                                : ValueOf(BotChanceToIgnoreScreamStimFromPlayerScream, Skill);
        if (UseData == 0.0f || FVector::DistSquared(BotLocation, ScreamLocation) > FMath::Square(ShareRadius) || FMath::FRand() < ChanceToIgnore)
        {
            continue;
        }
        const float MaxDistance = ValueOf(MaxBotScreamStimDistance, Skill);
        bool bTold = false;
        for (AFortPlayerPawnAthena* const Human : Humans)
        {
            const FVector HumanLocation = LocationOf(Human);
            if (FVector::DistSquared(BotLocation, HumanLocation) <= FMath::Square(MaxDistance))
            {
                Bot->QueueStim(reinterpret_cast<AActor*>(Human), HumanLocation, FVector(), EStimType::GetEnemy(), 1.0f, FName());
                bTold = true;
            }
        }
        NumBots += bTold ? 1 : 0;
    }
    static int32_t Logged = 0;
    if (NumBots > 0 && Logged++ < 100)
    {
        UE_LOG(LogArsenicCore, Log, TEXT("Midas' Revenge: %s's scream tells %d Shadow bot(s) of %d of the %d it found"), *Screamer->GetName(), NumBots, Humans.Num(), RevealedHumans.Num());
    }
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_ArsenicCore::execCreateGhostBotStimuliFromScream)
{
    P_GET_OBJECT(AFortPlayerPawnAthena, Z_Param_ScreamerPawn);
    TArray<AFortPlayerPawnAthena*> Z_Param_RevealedHumans;
    P_STACK.StepCompiledIn<UArrayProperty>(&Z_Param_RevealedHumans);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_ArsenicCore*>(Context)->CreateGhostBotStimuliFromScream(Z_Param_ScreamerPawn, Z_Param_RevealedHumans);
    P_NATIVE_END;
}

// Nothing in 14.40 reads PossessionGameplayCueTagForVehicle (+0x700) and PossessionGameplayEffectsForVehicle (+0x6F0) but
// the constructor and destructor: the step that gives them to the vehicle is stripped, the clients' half (GCN_VehiclePossession)
// is whole. Best guess at Epic's trigger: the vehicle's own seat events, for the driver only.
void AFortAthenaMutator_ArsenicCore::BindVehicles()
{
#if WITH_SERVER_CODE
    if (!HandlePawnEnteredVehicleSeatFunction || !HandlePawnExitedVehicleSeatFunction || VehicleBinder.Get() == this)
    {
        return;
    }
    VehicleBinder = this;
    const TArray<AActor*> Vehicles = UGameplayStatics::GetAllActorsOfClass(this, AFortAthenaVehicle::StaticClass());
    for (AActor* const Vehicle : Vehicles)
    {
        BindVehicle(static_cast<AFortAthenaVehicle*>(reinterpret_cast<UObject*>(Vehicle)));
    }
    const FDelegateHandle Handle = GetWorld()->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateLambda([WeakThis = TWeakObjectPtr<AFortAthenaMutator_ArsenicCore>(this)](AActor* Spawned)
    {
        AFortAthenaMutator_ArsenicCore* const Mutator = WeakThis.Get();
        AFortAthenaVehicle* const Vehicle = Mutator ? Cast<AFortAthenaVehicle>(reinterpret_cast<UObject*>(Spawned)) : nullptr;
        if (Vehicle)
        {
            Mutator->BindVehicle(Vehicle);
        }
    }));
    UE_LOG(LogArsenicCore, Log, TEXT("Midas' Revenge: a Shadow's vehicle glows, %d vehicles so far%s"), Vehicles.Num(), Handle.IsValid() ? TEXT("") : TEXT(" (later ones don't: the world's OnActorSpawned wasn't found)"));
#endif
}

void AFortAthenaMutator_ArsenicCore::BindVehicle(AFortAthenaVehicle* Vehicle)
{
#if WITH_SERVER_CODE
    FMulticastScriptDelegate& OnEntered = Vehicle->OnPawnEnteredVehicleSeat;
    OnEntered.AddUniqueDynamic(this, HandlePawnEnteredVehicleSeatFunction->GetFName());
    FMulticastScriptDelegate& OnExited = Vehicle->OnPawnExitedVehicleSeat;
    OnExited.AddUniqueDynamic(this, HandlePawnExitedVehicleSeatFunction->GetFName());
    // OnExitVehicle's (14.40 0x275F0C0), the same parameters: for who gets out instead of changing seats.
    FMulticastScriptDelegate& OnLeft = Vehicle->OnPawnExitedVehicleFromSeat;
    OnLeft.AddUniqueDynamic(this, HandlePawnExitedVehicleSeatFunction->GetFName());
#endif
}

// LeavingPawn: on its way out, whether or not its seat is empty yet.
void AFortAthenaMutator_ArsenicCore::UpdateVehiclePossession(AFortAthenaVehicle* Vehicle, const AActor* LeavingPawn)
{
#if WITH_SERVER_CODE
    if (!HandlePawnExitedVehicleSeatFunction)
    {
        return;
    }
    // The driver's seat is 0 (the vehicle interface's own check, 14.40 0x1065170).
    AFortPawn* const Driver = Vehicle->GetPawnAtSeat(0);
    AFortPlayerStateAthena* const PlayerState = Driver && reinterpret_cast<const AActor*>(Driver) != LeavingPawn ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Driver->PlayerState))) : nullptr;
    const UArsenicCorePlayerComponent* const Component = UArsenicCorePlayerComponent::FindFor(ControllerOf(PlayerState));
    SetVehiclePossessed(Vehicle, Component && Component->GetStatus() == EArsenicCorePlayerStatus::Ghost);
#endif
}

void AFortAthenaMutator_ArsenicCore::SetVehiclePossessed(AFortAthenaVehicle* Vehicle, bool bPossessed)
{
#if WITH_SERVER_CODE
    UAbilitySystemComponent* const AbilitySystem = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Vehicle);
    const FGameplayTag CueTag = PossessionGameplayCueTagForVehicle;
    if (!AbilitySystem || CueTag.TagName.IsNone() || static_cast<FActiveGameplayCueContainer&>(AbilitySystem->ActiveGameplayCues).HasCue(CueTag) == bPossessed)
    {
        return;
    }
    const TArray<UClass*>& Effects = PossessionGameplayEffectsForVehicle;
    for (UClass* const Effect : Effects)
    {
        if (Effect && bPossessed)
        {
            AbilitySystem->BP_ApplyGameplayEffectToSelf(Effect, 0.0f);
        }
        else if (Effect)
        {
            AbilitySystem->RemoveActiveGameplayEffectBySourceEffect(Effect);
        }
    }
    if (bPossessed)
    {
        AbilitySystem->AddGameplayCue(CueTag);
    }
    else
    {
        AbilitySystem->RemoveGameplayCue(CueTag);
    }
    UE_LOG(LogArsenicCore, Log, TEXT("Midas' Revenge: %s is %s"), *Vehicle->GetName(), bPossessed ? TEXT("driven by a Shadow, and glows") : TEXT("no longer driven by a Shadow"));
#endif
}

// Both seat events: the vehicle (a script interface, its object first), the pawn and the seat.
DEFINE_FUNCTION(AFortAthenaMutator_ArsenicCore::execHandlePawnEnteredVehicleSeat)
{
    static UProperty* const VehicleProperty = HandlePawnEnteredVehicleSeatFunction->FindPropertyByName(FName(L"Vehicle", FNAME_Find));
    UObject* const Vehicle = P_STACK.Locals && VehicleProperty ? *VehicleProperty->ContainerPtrToValuePtr<UObject*>(P_STACK.Locals) : nullptr;
    P_FINISH;
    P_NATIVE_BEGIN;
    if (AFortAthenaVehicle* const AthenaVehicle = Cast<AFortAthenaVehicle>(Vehicle))
    {
        static_cast<AFortAthenaMutator_ArsenicCore*>(Context)->UpdateVehiclePossession(AthenaVehicle, nullptr);
    }
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_ArsenicCore::execHandlePawnExitedVehicleSeat)
{
    static UProperty* const VehicleProperty = HandlePawnExitedVehicleSeatFunction->FindPropertyByName(FName(L"Vehicle", FNAME_Find));
    static UProperty* const PawnProperty = HandlePawnExitedVehicleSeatFunction->FindPropertyByName(FName(L"PlayerPawn", FNAME_Find));
    static UProperty* const SeatProperty = HandlePawnExitedVehicleSeatFunction->FindPropertyByName(FName(L"SeatIndex", FNAME_Find));
    const bool bHasParams = P_STACK.Locals && VehicleProperty && PawnProperty && SeatProperty;
    UObject* const Vehicle = bHasParams ? *VehicleProperty->ContainerPtrToValuePtr<UObject*>(P_STACK.Locals) : nullptr;
    const AActor* const Pawn = bHasParams ? *PawnProperty->ContainerPtrToValuePtr<AActor*>(P_STACK.Locals) : nullptr;
    const int32_t SeatIndex = bHasParams ? *SeatProperty->ContainerPtrToValuePtr<int32_t>(P_STACK.Locals) : -1;
    P_FINISH;
    P_NATIVE_BEGIN;
    // Who left another seat may be the driver by now.
    AFortAthenaVehicle* const AthenaVehicle = Cast<AFortAthenaVehicle>(Vehicle);
    if (AthenaVehicle && SeatIndex == 0)
    {
        static_cast<AFortAthenaMutator_ArsenicCore*>(Context)->UpdateVehiclePossession(AthenaVehicle, Pawn);
    }
    P_NATIVE_END;
}

void AFortAthenaMutator_ArsenicCore::HookVehiclePossession()
{
#if WITH_SERVER_CODE
    const bool bAvailable = Member_PossessionGameplayCueTagForVehicle.IsAvailable() && Member_PossessionGameplayEffectsForVehicle.IsAvailable() && AFortAthenaVehicle::HasSeatDelegates() && AFortAthenaVehicle::HasEverySeatDelegates()
        && UAbilitySystemComponent::StaticClass() && UAbilitySystemComponent::HasActiveGameplayCues();
    const UFunction* const EnteredSignature = bAvailable ? AFortAthenaVehicle::StaticClass()->FindDelegateSignature(L"OnPawnEnteredVehicleSeat") : nullptr;
    const UFunction* const ExitedSignature = bAvailable ? AFortAthenaVehicle::StaticClass()->FindDelegateSignature(L"OnPawnExitedVehicleSeat") : nullptr;
    if (EnteredSignature && ExitedSignature)
    {
        HandlePawnEnteredVehicleSeatFunction = StaticClass()->AddNativeFunction(L"HandlePawnEnteredVehicleSeat", &execHandlePawnEnteredVehicleSeat, EnteredSignature);
        HandlePawnExitedVehicleSeatFunction = StaticClass()->AddNativeFunction(L"HandlePawnExitedVehicleSeat", &execHandlePawnExitedVehicleSeat, ExitedSignature);
    }
    const bool bRestored = HandlePawnEnteredVehicleSeatFunction && HandlePawnExitedVehicleSeatFunction;
    UE_LOG(LogArsenicCore, Log, TEXT("Finder: AFortAthenaMutator_ArsenicCore's possessed vehicles are stripped, %s"), bRestored ? TEXT("restored") : TEXT("not restored (a member, a seat event or AddNativeFunction is missing)"));
#endif
}

void AFortAthenaMutator_ArsenicCore::SetEliminatedWinners()
{
#if WITH_SERVER_CODE
    const TArray<AFortPlayerStateAthena*> Participants = GetParticipants(this);
    int32_t WinningTeam = -1;
    for (AFortPlayerStateAthena* const PlayerState : Participants)
    {
        const uint8_t Team = static_cast<uint8_t>(PlayerState->TeamIndex);
        if (Team == WinningTeam || !IsPlayingTeam(Team))
        {
            continue;
        }
        // The build (14.40 0x13B7160) counts a bot only while it is alive.
        if (reinterpret_cast<APlayerState*>(PlayerState)->bIsABot)
        {
            const AFortPlayerPawnAthena* const Pawn = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(ControllerOf(PlayerState)->Pawn)));
            if (!Pawn || Pawn->IsDead())
            {
                continue;
            }
        }
        if (WinningTeam >= 0)
        {
            return;
        }
        WinningTeam = Team;
    }
    if (WinningTeam < 0)
    {
        return;
    }
    TArray<uint8_t> WinningSquads;
    for (AFortPlayerStateAthena* const PlayerState : Participants)
    {
        if (static_cast<uint8_t>(PlayerState->TeamIndex) == WinningTeam)
        {
            WinningSquads.Add(PlayerState->SquadId);
        }
    }
    const uint8_t LostTeam = GetGhostLostTeam();
    const uint8_t EliminatedWinnersTeam = CallGetTeam(this, FindStaticFunction_GetEliminatedPlayersTeamId());
    int32_t Moved = 0;
    for (AFortPlayerStateAthena* const PlayerState : Participants)
    {
        if (static_cast<uint8_t>(PlayerState->TeamIndex) == LostTeam && WinningSquads.Contains(static_cast<uint8_t>(PlayerState->SquadId)))
        {
            ChangePlayerTeam(ControllerOf(PlayerState), EliminatedWinnersTeam);
            ++Moved;
        }
    }
    UE_LOG(LogArsenicCore, Log, TEXT("Midas' Revenge: team %d is the last, %d of its squads' eliminated players win too"), WinningTeam, Moved);
#endif
}

void AFortAthenaMutator_ArsenicCore::OnGamePhaseChangedHK(AFortAthenaMutator_ArsenicCore* This, uint8_t NewPhase)
{
    ArsenicCoreOnGamePhaseChanged(This, NewPhase);
    This->OnGamePhaseChanged(NewPhase);
}

uint8_t AFortAthenaMutator_ArsenicCore::OnPawnDeathBeforeRespawningHK(AFortAthenaMutator_ArsenicCore* This, AFortPlayerPawnAthena* DeadPawn)
{
    // Nobody comes back who is leaving: out for good, as a Shadow's death is.
    if (DeadPawn && LeavingPlayer.Get() && static_cast<AController*>(DeadPawn->Controller) == LeavingPlayer.Get())
    {
        return OnPawnDeathNoRespawningHK(This, DeadPawn);
    }
    UArsenicCorePlayerComponent* const Component = DeadPawn ? UArsenicCorePlayerComponent::FindFor(static_cast<AController*>(DeadPawn->Controller)) : nullptr;
    const bool bHuman = Component && Component->GetStatus() == EArsenicCorePlayerStatus::Human && This->GetParticipatingSquads().Num() > 0;
    if (bHuman)
    {
        This->AFortGameModeAthena_OnPawnDeathBeforeRespawning(DeadPawn);
    }
    const uint8_t Result = ArsenicCoreOnPawnDeathBeforeRespawning(This, DeadPawn);
    if (bHuman)
    {
        This->SetPlayerStatus(Component, EArsenicCorePlayerStatus::Transforming_HumanToGhost);
    }
    return Result;
}

uint8_t AFortAthenaMutator_ArsenicCore::OnPawnDeathNoRespawningHK(AFortAthenaMutator_ArsenicCore* This, AFortPlayerPawnAthena* DeadPawn)
{
    if (This->GetParticipatingSquads().Num() > 0)
    {
        This->AFortGameModeAthena_OnPawnDeathNoRespawning(DeadPawn);
    }
    return ArsenicCoreOnPawnDeathNoRespawning(This, DeadPawn);
}

uint8_t AFortAthenaMutator_ArsenicCore::OnFinishRestartPlayerHK(AFortAthenaMutator_ArsenicCore* This, AController* RestartedPlayer)
{
    const uint8_t Result = ArsenicCoreOnFinishRestartPlayer(This, RestartedPlayer);
    This->FortGameModeAthena_OnFinishRestartPlayer(RestartedPlayer);
    return Result;
}

void AFortAthenaMutator_ArsenicCore::OnLogoutHK(AFortAthenaMutator_ArsenicCore* This, AController* ExitingController)
{
    ArsenicCoreOnLogout(This, ExitingController);
    This->AFortGameModeAthena_OnLogout(ExitingController);
}

uint8_t AFortAthenaMutator_ArsenicCore::CheckWinConditionOnPlayerRemovalHK(AFortAthenaMutator_ArsenicCore* This, void* Player, void* KillerPlayerState, void* FinisherPawn, void* FinishingWeapon, void* Param5,
    uintptr_t DeathCause, uintptr_t Param7)
{
    // 2: the mutator has answered, whatever it found (the build's body always does).
    if (bChangingTeams)
    {
        return 2;
    }
    if (This->GetParticipatingSquads().Num() > 0)
    {
        This->SetEliminatedWinners();
    }
    return ArsenicCoreCheckWinCondition(This, Player, KillerPlayerState, FinisherPawn, FinishingWeapon, Param5, DeathCause, Param7);
}

#if WITH_SERVER_CODE
// The vtable slot of the function that logs Text; -1 when it isn't one of the table's first NumSlots.
static int32_t FindSlotByString(void** VTable, const wchar_t* Text, int32_t NumSlots)
{
    for (const uintptr_t Reference : Finder::StringRefs(Text))
    {
        const uintptr_t Function = Finder::FunctionStart(Reference);
        for (int32_t Index = 0; Function && Index < NumSlots; ++Index)
        {
            if (Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[Index])) == Function)
            {
                return Index;
            }
        }
    }
    return -1;
}
#endif

void AFortAthenaMutator_ArsenicCore::HookVTables()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked || !IsAvailable())
    {
        return;
    }
    bHooked = true;
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        UE_LOG(LogArsenicCore, Warning, TEXT("Finder: FFrame::Step not found, Midas' Revenge isn't restored"));
        return;
    }
    if (UFunction* const Function = FindStaticFunction_GetPopulationAndGhostHumanRatioInRadius())
    {
        Function->SetNativeFunc(&execGetPopulationAndGhostHumanRatioInRadius);
        UE_LOG(LogArsenicCore, Log, TEXT("Finder: AFortAthenaMutator_ArsenicCore::GetPopulationAndGhostHumanRatioInRadius is stripped, restored"));
    }
    if (UFunction* const Function = FindStaticFunction_CreateGhostBotStimuliFromScream())
    {
        Function->SetNativeFunc(&execCreateGhostBotStimuliFromScream);
        UE_LOG(LogArsenicCore, Log, TEXT("Finder: AFortAthenaMutator_ArsenicCore::CreateGhostBotStimuliFromScream is stripped, restored (bot scream values %d, QueueStim %d)"), HasBotScreamData() ? 1 : 0,
            AFortAthenaAIBotController::HasQueueStim() ? 1 : 0);
    }
    void** const VTable = *reinterpret_cast<void***>(StaticClass()->GetDefaultObject(false));
    // OnGamePhaseChanged's slot is the one the base's UFunction calls.
    UFunction* const PhaseFunction = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortAthenaMutator_GameModeBase:OnGamePhaseChanged");
    const auto Calls = PhaseFunction && PhaseFunction->GetNativeFunc() ? Finder::DecodedVirtualCallDisplacements(reinterpret_cast<uintptr_t>(PhaseFunction->GetNativeFunc())) : std::vector<int32_t>();
    const int32_t PhaseIndex = Calls.size() == 1 && Calls.front() % 8 == 0 ? Calls.front() / 8 : -1;
    const int32_t BeforeIndex = FindSlotByString(VTable, L"AFortAthenaMutator_ArsenicCore::AFortGameModeAthena_OnPawnDeathBeforeRespawning: Failed: Input DeadPawn is null", PhaseIndex);
    const int32_t NoRespawningIndex = FindSlotByString(VTable, L"AFortAthenaMutator_ArsenicCore::AFortGameModeAthena_OnPawnDeathNoRespawning: Failed: Input DeadPawn is null", PhaseIndex);
    const int32_t RestartIndex = FindSlotByString(VTable, L"AFortAthenaMutator_ArsenicCore::FortGameModeAthena_OnFinishRestartPlayer: Failed: RestartedPlayer is null.", PhaseIndex);
    const int32_t WinIndex = FindSlotByString(VTable, L"AFortAthenaMutator_ArsenicCore::FortGameModeAthena_CheckWinConditionOnPlayerRemoval: Failed: There are no teams with participating members!", PhaseIndex);
    int32_t LogoutIndex = FindSlotByString(VTable, L"AFortAthenaMutator_ArsenicCore::AFortGameModeAthena_OnLogout: Player %s is on unhandled team %d", PhaseIndex);
    // 16.40 (CL-16218553 0x3C83550, slot 0x11A) renames it, and counts the same.
    LogoutIndex = LogoutIndex >= 0 ? LogoutIndex : FindSlotByString(VTable, L"AFortAthenaMutator_ArsenicCore::AFortGameModeAthena_HandleLogout: Player %s is on unhandled team %d", PhaseIndex);
    // The squads' array is the member before PopulationTracker: the death's body reads its Num.
    const int32_t SquadsNum = static_cast<int32_t>(Member_PopulationTracker.GetOffsetChecked()) - 8;
    bool bReadsSquads = false;
    if (NoRespawningIndex >= 0)
    {
        for (const auto& [Begin, End] : Finder::FunctionChunks(Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[NoRespawningIndex]))))
        {
            for (uintptr_t Address = Begin; Address + sizeof(SquadsNum) <= End && !bReadsSquads; ++Address)
            {
                bReadsSquads = FMemory::Memcmp(reinterpret_cast<const void*>(Address), &SquadsNum, sizeof(SquadsNum)) == 0;
            }
        }
    }
    if (PhaseIndex < 0 || BeforeIndex < 0 || NoRespawningIndex < 0 || RestartIndex < 0 || WinIndex < 0 || LogoutIndex < 0 || !bReadsSquads)
    {
        UE_LOG(LogArsenicCore, Warning, TEXT("Finder: AFortAthenaMutator_ArsenicCore's slots not found (phase 0x%X, deaths 0x%X 0x%X, restart 0x%X, win check 0x%X, logout 0x%X, squads %d), Midas' Revenge isn't restored"),
            PhaseIndex, BeforeIndex, NoRespawningIndex, RestartIndex, WinIndex, LogoutIndex, bReadsSquads ? 1 : 0);
        return;
    }
    Finder::ResolveTeamChangeLive();
    Finder::ResolveAttemptChangeTeamLive(FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerControllerAthena:ServerSetTeam"));
    // The playlists' mutators are Blueprint children, which share the native class's vtable.
    Hooks::SwapVTable(L"AFortAthenaMutator_ArsenicCore::OnGamePhaseChanged", VTable, PhaseIndex, reinterpret_cast<void*>(&OnGamePhaseChangedHK), reinterpret_cast<void**>(&ArsenicCoreOnGamePhaseChanged));
    Hooks::SwapVTable(L"AFortAthenaMutator_ArsenicCore::AFortGameModeAthena_OnPawnDeathBeforeRespawning", VTable, BeforeIndex, reinterpret_cast<void*>(&OnPawnDeathBeforeRespawningHK),
        reinterpret_cast<void**>(&ArsenicCoreOnPawnDeathBeforeRespawning));
    Hooks::SwapVTable(L"AFortAthenaMutator_ArsenicCore::AFortGameModeAthena_OnPawnDeathNoRespawning", VTable, NoRespawningIndex, reinterpret_cast<void*>(&OnPawnDeathNoRespawningHK),
        reinterpret_cast<void**>(&ArsenicCoreOnPawnDeathNoRespawning));
    Hooks::SwapVTable(L"AFortAthenaMutator_ArsenicCore::FortGameModeAthena_OnFinishRestartPlayer", VTable, RestartIndex, reinterpret_cast<void*>(&OnFinishRestartPlayerHK), reinterpret_cast<void**>(&ArsenicCoreOnFinishRestartPlayer));
    Hooks::SwapVTable(L"AFortAthenaMutator_ArsenicCore::FortGameModeAthena_CheckWinConditionOnPlayerRemoval", VTable, WinIndex, reinterpret_cast<void*>(&CheckWinConditionOnPlayerRemovalHK), reinterpret_cast<void**>(&ArsenicCoreCheckWinCondition));
    Hooks::SwapVTable(L"AFortAthenaMutator_ArsenicCore::AFortGameModeAthena_OnLogout", VTable, LogoutIndex, reinterpret_cast<void*>(&OnLogoutHK), reinterpret_cast<void**>(&ArsenicCoreOnLogout));
    HookVehiclePossession();
    UArsenicCorePlayerComponent::HookVTables();
    AFortAthenaMutator_ConsumePickups::HookVTables(NoRespawningIndex);
    AFortAthenaMutator_ConsumePickups_ArsenicCore::HookNatives();
    UFortControllerComponent_ConsumePickups::HookInteract();
    UE_LOG(LogArsenicCore, Log, TEXT("Finder: AFortAthenaMutator_ArsenicCore's Shadows are stripped, restored (phase slot 0x%X, deaths 0x%X and 0x%X, restart 0x%X, win check 0x%X, logout 0x%X)"), PhaseIndex, BeforeIndex, NoRespawningIndex,
        RestartIndex, WinIndex, LogoutIndex);
#endif
}
