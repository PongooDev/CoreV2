#pragma once

#include "Containers/Array.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Natives.h"
#include "StructArray.h"
#include "UObject/Object.h"

class AActor;
class AAthenaAIController;
class UAthenaAIServiceManager;
class UFortServerBotManagerAthena;
class UNavigationSystem;
class UWorld;

// From 6.x, the AI perception of Battle Royale's AI (6.20's Fortnitemares Cube Monsters): each tick (6.20 CL-4497486
// 0xAAC8F0, "STAT_DeimosAI_PerceptionManagerTick") every player controller's moving pawn makes a footstep noise for the
// AI's hearing (UAthenaAISense_Hearing), as loud as its speed over MaxPlayerSpeedScaleFootstepSounds, between
// MinFootstepHearingRange and MaxFootstepHearingRange (crouched: times CrouchHearingModifier). The four come from the
// match's UAthenaAISettings (OnAISettingsUpdated, 21.40's name; 6.20 0xA9DEA0). Left at the constructor's -1 (0xA7FB10)
// the noise is never louder than 0 and none is made, so the AI hears no player.
class UAthenaAIPerceptionManager : public UObject
{
    DefineUnrealClass(UAthenaAIPerceptionManager, FortniteGame)

public:
    // The game's: the four footstep settings from Settings (a UAthenaAISettings).
    void OnAISettingsUpdated(const UObject* Settings)
    {
        if (Natives::UAthenaAIPerceptionManager_OnAISettingsUpdated)
        {
            Natives::UAthenaAIPerceptionManager_OnAISettingsUpdated(this, Settings);
        }
        else if (Natives::UAthenaAISystem_StartPlayPerceptionSettings)
        {
            // 13.00 inlines it into StartPlay's step, which reads the world's game mode's AISettings: Core's one caller
            // (AFortGameModeAthena::OverrideAISettings) has stored Settings there first.
            Natives::UAthenaAISystem_StartPlayPerceptionSettings(this);
        }
    }
};

// 14.30+: the match's bots, which the server bot manager kept before.
class UAthenaAIPopulationTracker : public UObject
{
    DefineUnrealClass(UAthenaAIPopulationTracker, FortniteGame)

public:
    // UPROPERTYs: the garbage collector clears the BotController of an entry whose bot is destroyed, the entry stays.
    DefineUStructArrayProperty(FFortServerBotInfo, PlayerBots)
    DefineUStructArrayProperty(FFortServerBotInfo, NoneAthenaParticipantBots)
    static bool HasBots() { return StaticClass() && FFortServerBotInfo::StaticStruct() && Member_PlayerBots.IsAvailable() && Member_NoneAthenaParticipantBots.IsAvailable(); }

    // Leaves each bot its newest entry only, and none to a destroyed one. The build's respawn of a bot (14.60 CL-14786821
    // 0x1D6D180) ends in OnAISpawned (0x1FAC180), which adds the controller again without looking for it (0x1FAFD00), while
    // OnAgentGameOver (0x1FAC2A0) takes out one entry and comes only for a bot that doesn't respawn. In a mode that brings
    // its bots back every elimination left an entry, and the bot manager's UpdateControlRotations (0x2149D40) turned the
    // bot once per entry each frame; once the bots were out and collected it logged "condition failed: BotController"
    // for each entry instead (458 a frame in a Marvel Knockout, #1247). Core's name.
    void RemoveRepeatedBots();
    // RemoveRepeatedBots on the next tick, once: a bot's configure and its restart come before its OnAISpawned.
    static void RemoveRepeatedBotsNextTick(UWorld* World);
};

// From 6.x, the AI system of an Athena game mode's world (AFortWorldSettings::GetAISystemClassName, 6.20 0xFF0050).
// Its StartPlay (6.20 0xAABEA0, as the world begins play) hands the game mode's AISettings to its perception manager.
class UAthenaAISystem : public UObject
{
    DefineUnrealClass(UAthenaAISystem, FortniteGame)

public:
    DefineUProperty(UAthenaAIPerceptionManager*, PerceptionManager)
    // The Athena AI controllers it ticks (UAthenaAISystem::RegisterManagedController, 21.40's name, from the controller's
    // Possess): a UPROPERTY, so the garbage collector clears the entry of one left in it pending kill.
    DefineUProperty(TArray<AAthenaAIController*>, AIControllers)

    static bool HasAIControllers() { return StaticClass() && Member_AIControllers.IsAvailable(); }
    static ptrdiff_t AIControllersOffset() { return Member_AIControllers.GetOffsetChecked(); }
    const TArray<AAthenaAIController*>& GetManagedControllers() const { return AIControllers; }
    bool IsManagedController(const AAthenaAIController* Controller) const;
    int32_t NumManagedControllers() const { return GetManagedControllers().Num(); }

    // 13.40+.
    DefineUProperty(UAthenaAIServiceManager*, AIServiceManager)
    static bool HasAIServiceManager() { return StaticClass() && Member_AIServiceManager.IsAvailable(); }

    // 14.30+: the match's bots (its PlayerBots and NoneAthenaParticipantBots, which the server bot manager kept before).
    // The constructor makes it.
    DefineUProperty(UObject*, AIPopulationTracker)
    static bool HasAIPopulationTracker() { return StaticClass() && Member_AIPopulationTracker.IsAvailable(); }

    // The world's AI system when it is a UAthenaAISystem, else null (builds before 6.x, Save the World's worlds).
    static UAthenaAISystem* Get(const UWorld* World);
    // Where the match's AI settings arrive after the world began play (Core's playlist steps, after the map loaded),
    // they reach the perception manager as StartPlay would have given them (21.40's UAthenaAISystem::OnAISettingsUpdated).
    void OnAISettingsUpdated(const UObject* Settings);

    // 11.00+: the match's server bot manager (Phoebe), which StartPlay links. See SetPlayerBotManager.
    DefineUProperty(UFortServerBotManagerAthena*, PlayerBotManager)

    // 11.00 (CL-9603448 0x104E8B0) StartPlay's call to the getter of the server bot manager is stripped to `xor eax, eax;
    // ret`: it goes to UFortServerBotManagerAthena::GetServerBotManager (the world's game mode's), as the loot evaluator's
    // stripped call does. Also resolves what SetPlayerBotManager needs.
    static void HookStartPlay();
    // StartPlay's link of a server bot manager (12.41 keeps it as its own function, 0x1601210; 11.00 inlines it): Manager
    // becomes PlayerBotManager, its two delegates (its bot removal's once none is left, its configure step's per bot) call
    // UpdateNavigationLocks, which runs. On Core's servers the playlist, whose bots mutator makes the manager, arrives
    // after the world began play: StartPlay found no manager, and with no Athena AI either its UpdateNavigationLocks locked
    // the navigation and unregistered every navmesh (NavDataSet empty, main AthenaNavMesh-Phoebe), which nothing in 11.00
    // undoes once bots come (the manager branch only suspends or resumes rebuilding). So the manager made later is linked
    // here, from AFortGameModeAthena::CreateServerBotManager, after that no-AI step is undone (RestoreNavigation). Nothing
    // when StartPlay already linked one.
    void SetPlayerBotManager(UFortServerBotManagerAthena* Manager);
    // The build's: with a bot manager, the Phoebe navmesh's rebuilding is suspended while it has no player bots (and its
    // agent dropped once all spawned bots are gone).
    void UpdateNavigationLocks();
    // What StartPlay binds to the manager's second delegate (+0xE90), which its bot configure step (CL-9603448 0x13C7580)
    // broadcasts with the bot's controller once it has counted the bot: UpdateNavigationLocks, the controller unused (the
    // build's thunk 0x10433E0).
    void OnPlayerBotConfigured(AActor* BotController);

    // Takes each pending-kill controller still in AIControllers out with the build's UnregisterManagedController, as
    // AAthenaAIController::BeginDestroy would (6.21 0xA899F0, 7.20 0xAFF570), but while its entry still points at it: an
    // entry its ManagedTickIndex doesn't point at (a controller listed twice) goes too, through the same unregister with
    // the index set to that entry. Returns how many entries left (Twice: how many of them were second entries).
    int32_t UnregisterPendingKillControllers(int32_t& Twice);

private:
    // FCoreUObjectDelegates::GetPreGarbageCollectDelegate's handler (bound once, by the first system to watch):
    // UnregisterPendingKillControllers for each watched system, before the collector marks what is reachable.
    static void HandlePreGarbageCollect();
    // Has this system's list cleared of pending-kill controllers as each garbage collection begins (#419). Needs the
    // build's unregister (AAthenaAIController::BindDestroyedForWorld resolves it) and the delegate; logged once.
    void WatchGarbageCollection();
    // Undoes UpdateNavigationLocks' no-AI step for the world's main navigation data: its agent back in SupportedAgentsMask,
    // the data registered again (RegisterNavData), the build and octree locks it added cleared and the octree populated, as
    // the navigation system's own unlock does (CL-9603448 0x1130D50). Nothing when the data is still registered.
    void RestoreNavigation(UNavigationSystem* NavSys);
};
