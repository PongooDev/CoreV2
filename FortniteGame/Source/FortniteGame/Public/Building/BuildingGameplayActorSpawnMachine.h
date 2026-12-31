#pragma once

#include "Building/BuildingActor.h"
#include "GameFramework/OnlineReplStructs.h"
#include "GameplayEffect.h"
#include "StructArray.h"
#include "UObject/Stack.h"

class AActor;
class AFortGameStateAthena;
class AFortPlayerControllerAthena;
class UWorld;

class ESpawnMachineState
{
    DefineUnrealEnum(ESpawnMachineState, FortniteGame)
    DefineUEnumValue(WaitingForUse)
    DefineUEnumValue(OnCooldown)
};

// A player's Reboot Van component (from 8.30): the ids of the squad's eliminated players whose cards were picked up
// (every squadmate's component gets them, the eliminated player's own too), and, as the van reboots them, where.
class UAthenaResurrectionComponent : public UObject
{
    DefineUnrealClass(UAthenaResurrectionComponent, FortniteGame)

public:
    DefineUStructArrayProperty(FUniqueNetIdRepl, PlayerIdsForResurrection)
    DefineUProperty(FWeakObjectPtr, ResurrectionLocation)
    static bool HasResurrection() { return Member_PlayerIdsForResurrection.IsAvailable() && Member_ResurrectionLocation.IsAvailable(); }
};

// An eliminated player's Reboot Card (BGA_Athena_SCMachine_Pickup_C). Its ServerOnAttemptInteract (8.51 0x10FAA20, 10.40
// 0xFFFF800893D66330) gives its owner's id to the squad's components and runs BlueprintOnInteract, which takes the card
// away; the interacting player controller is only read for analytics, so a bot's pawn alone will do.
class ABuildingGameplayActorSpawnChip : public ABuildingActor
{
    DefineUnrealClass(ABuildingGameplayActorSpawnChip, FortniteGame)

public:
    DefineUProperty(AFortPlayerControllerAthena*, OwnerPlayerController)
    static bool HasOwner() { return Member_OwnerPlayerController.IsAvailable(); }
};

// The Reboot Van (from 8.30, BGA_Athena_SCMachine_C; an ABuildingGameplayActor in Epic's tree). A dead player's
// Reboot Card (BGA_Athena_SCMachine_Pickup_C, which GAS_DefaultPlayer's GA_Athena_SCMachine_Passive spawns on the
// Event.Athena.Player.Died the pawn's death sends) adds their id to each squadmate's UAthenaResurrectionComponent when
// picked up. Holding interact on the van goes through the component's ServerOnBeginResurrectionInteraction (the dead
// teammates' cameras turn to ResurrectLocation, their bResurrectingNow is set); the finished interaction is the van's
// IFortInteractInterface::ServerOnAttemptInteract (8.30 0x1072210), which copies the ids, points the dead teammates'
// components at ResurrectLocation, calls OnResurrectionStarted and sets a timer of ResurrectionStartDelay. 8.30 binds
// that timer to the shared empty function (lea at 0x1072705): the reboot itself is stripped. The Blueprint does the
// rest from the events it is given: OnPlayerPawnResurrected (knock-back, effects, the pistol, ammo and wood) and
// OnResurrectionCompleted (Complete, then OnCooldown for GetCooldownLength, then WaitingForUse again).
class ABuildingGameplayActorSpawnMachine : public ABuildingActor
{
    DefineUnrealClass(ABuildingGameplayActorSpawnMachine, FortniteGame)

public:
    // An AFortPlayerStart: the van's ResurrectionLocation child actor (320 units over it).
    DefineUProperty(AActor*, ResurrectLocation)
    DefineUStructArrayProperty(FUniqueNetIdRepl, PlayerIdsForResurrection)
    DefineUStructProperty(FScalableFloat, ResurrectionNextPlayerDelay)
    static bool HasResurrection() { return Member_ResurrectLocation.IsAvailable() && Member_PlayerIdsForResurrection.IsAvailable() && Member_ResurrectionNextPlayerDelay.IsAvailable(); }
    // The player whose interaction started the reboot (ServerOnAttemptInteract sets it).
    DefineUProperty(FWeakObjectPtr, InstigatorPC)
    static bool HasInstigatorPC() { return Member_InstigatorPC.IsAvailable(); }
    // The team of that player (an EFortTeam; server only), which HandleOnTeamWipedOut compares.
    DefineUProperty(uint8_t, ActiveTeam)
    static bool HasActiveTeam() { return Member_ActiveTeam.IsAvailable(); }

    // Core's: whether a bot can reboot its team's players here (CanBotsReboot), and the finished interaction of one
    // (RebootByBot). The build's ServerOnAttemptInteract (8.51 0x10FAC80, 10.40 0xFFFF800893D66590) refuses anyone but an
    // AFortPlayerControllerAthena, whose component gives it the ids. So it runs for the eliminated player Player itself, whose
    // component has them too, and what it does for every squadmate but the interacting one is done for Player here.
    static bool CanBotsReboot();
    bool RebootByBot(AFortPawn* BotPawn, AFortPlayerControllerAthena* Player);
    DefineUProperty(uint8_t, SpawnMachineState)
    // The van's item in the game state's SpawnMachineRepData (0 until it has one): its index on 8.20 to 9.41; from 10.00
    // the item's SpawnMachineRepDataHandle instead.
    DefineUProperty(int32_t, IndexIntoGameState)
    DefineUProperty(int32_t, HandleIntoGameState)
    static bool HasRepDataIndex() { return Member_IndexIntoGameState.IsAvailable(); }
    static bool HasRepDataHandle() { return Member_HandleIntoGameState.IsAvailable(); }
    DefineUFunction(SetSpawnMachineState)

    // Core's: what the van's server BeginPlay did and 8.30 strips (its BeginPlay, 0x104FC40, has nothing of it), for every
    // van in World once the match's playlist is final: ResurrectLocation from the van's ResurrectionLocation child actor
    // (without it neither the dead players' cameras nor their components get the place), and, where the match has
    // Reboot (the game state's IsResurrectionEnabled), the van's item in the game state's SpawnMachineRepData, which
    // the clients' map and the card carrier's van marker read. Run when the bus leaves, before anyone can use a van.
    static void SetUpSpawnMachines(UWorld* World);

    // From 8.30: ResurrectPlayer where ServerOnAttemptInteract binds the stripped method (Hooks::RedirectAddress), and
    // SetSpawnMachineState's native, which keeps the van's SpawnMachineRepData item in step. Nothing on builds without
    // the van.
    static void HookNatives();

    // Core's: Controller gets a new pawn. One a van reboots, whose client wasn't ready in time, is finished then.
    static void NotifyPlayerRestarted(class AFortPlayerControllerAthena* Controller);
    // Core's: Team is out of the match, so its players still waiting for their client stay out.
    static void CancelWaitingReboots(uint8_t Team);

private:
    // 21.40's name and signature (0x14958D850, empty there too; its ServerOnAttemptInteract binds a lambda to
    // StartResurrectionTimerHandle, 8.30's a method taking only the van): what the interaction's timer runs once
    // ResurrectionStartDelay is up. Each player whose id the van took and who is still being rebooted comes back through
    // the game's own respawn (RespawnPlayerAfterDeath: AFortGameModeAthena's PlayerCanRestart and ChoosePlayerStart let
    // a player with bResurrectingNow restart at their component's ResurrectionLocation, and FinishRestartPlayer clears
    // it), one every ResurrectionNextPlayerDelay; then OnResurrectionCompleted.
    void ResurrectPlayer();
    // Core's: rebooting the player at Index of the van's PlayerIdsForResurrection, then the next one after
    // ResurrectionNextPlayerDelay, then OnResurrectionCompleted.
    void ResurrectPlayer(int32_t Index);
    // Core's: what the reboot does once the player has their pawn.
    void OnPlayerResurrected(class AFortPlayerControllerAthena* Controller, class AFortPlayerController* Rebooter);
    void OnPlayerPawnResurrected(class APawn* PlayerPawn);
    void OnResurrectionCompleted();
    bool RebootPlayersInAir();

    DECLARE_FUNCTION(execSetSpawnMachineState);
    static inline FNativeFuncPtr SetSpawnMachineStateNative = nullptr;

    // The method the timer's delegate calls (this in rcx, as a member function's).
    static void ResurrectPlayerHK(ABuildingGameplayActorSpawnMachine* This);
};
