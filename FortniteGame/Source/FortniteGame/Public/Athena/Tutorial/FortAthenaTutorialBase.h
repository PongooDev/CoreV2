#pragma once

#include "Engine/EngineTypes.h"
#include "GameFramework/Actor.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/Stack.h"

class AController;
class AFortAIPawn;
class AFortPawn;
class ABuildingActor;
class UFortItemDefinition;

// The guided tutorial (Playlist_Tutorial_1, CoreV2 #912), finished from 10.20 on. The level places one
// AFortAthenaTutorialManager and a tutorial per lesson: Look, Move, Harvest, Pickup, Shoot, Ambush, Heal, Build, Chest, Scoping and
// Completed, each with steps. The server side is intact in the client builds but for AFortAthenaTutorial_Ambush's handlers
// (11.10 CL-9901083, read in the IDB):
// - The manager's BeginPlay (0x148B6F0) pauses the storm and puts the game phase at EndGame, which the match's start takes back to
//   Warmup; the warmup's end skips the aircraft (bSkipAircraft, 0x13281A0) for SafeZones and possesses the same pawn again. Its Tick
//   (0x14AA4E0) makes itself and the tutorials the player's and puts the pawn on Athena_Tutorial_Spawn_Point.
// - The client's manager (0x1492B10) puts Gameplay.Status.DisableSwitchQuickbar and others on the player once the pawn is there, and the
//   lessons take them off one by one: the player has to be on the primary bar before that (GiveTutorialPickaxe).
// - Server_OnClientReadyToStartMatch (0x14A8B90), which the client sends once it's in, starts the first tutorial (0x1493680). Each
//   tutorial's end starts the next.
// - A step ends (0x14935D0) with the client's OnClientStepCompleted_Server, with a screen's Server_OnTutorialScreenCompleted, or on the
//   server itself (targets and shelves destroyed, the Look timer).
class AFortAthenaTutorialBase : public AActor
{
    DefineUnrealClass(AFortAthenaTutorialBase, FortniteGame)
    DefineUFunction(OnClientStepCompleted_Server)

public:
    DefineUProperty(bool, bExecuting)
    DefineUProperty(int32_t, CurrentStepIndex)

    // Ends the running step, through the build's own OnClientStepCompleted_Server, which runs here on the authority.
    bool CompleteCurrentStep();

    // The tutorials' start and end in the log: their server start and stop virtuals are the shared empty function in most of them.
    static void HookVTables();

private:
    static void OnStartTutorial_ServerHK(AFortAthenaTutorialBase* This);
    static void OnStopTutorial_ServerHK(AFortAthenaTutorialBase* This);
};

class AFortAthenaTutorialManager : public AActor
{
    DefineUnrealClass(AFortAthenaTutorialManager, FortniteGame)

public:
    // Whether the world is the tutorial's: its level places the manager. Core's name (21.40 names none).
    static bool IsInWorld(const UObject* WorldContextObject);
};

// One of the shooting lesson's targets, with its marker and an unreflected bDestroyed.
struct FFortAthenaTutorial_TargetInfo
{
    DefineUnrealStruct(FFortAthenaTutorial_TargetInfo, FortniteGame)
    DefineUProperty(ABuildingActor*, TargetActor)
    static bool HasTargetActor() { return Member_TargetActor.IsAvailable(); }
};

// The shooting lesson. Step 0: shoot, until the client's Tick finds AmmoCountToTriggerReload (2) rounds or fewer in the weapon. Step 1:
// reload. Step 2: shoot the rest; the step ends itself when none is left (ExecuteTutorialStep, 15.20 0x23149D0). Each step's
// client half shows the next of the lesson's three screens.
//
// OnTargetDestroyed (intact; 12.50 0x1B5A81F, 12.61, 13.00, 14.60 0x2294ABF, 15.20 0x2326FF0) ends the whole lesson with its last
// target at any step but 1. The map has 5 targets and the shotgun 8 rounds, so five or six shots end it at step 0 with two screens
// never shown. The client's UFortAthenaTutorialHUDContainer only counts screens up (ShowNextTutorialScreen, 15.20 0x5FE4BB0), so
// every later one is two behind: the ambush's "you lost health" is then the second "shoot the targets", which has no Next button,
// the only way out of that step, with the camera and the input held (read, and what fits #1270).
class AFortAthenaTutorial_Shoot : public AFortAthenaTutorialBase
{
    DefineUnrealClass(AFortAthenaTutorial_Shoot, FortniteGame)

public:
    DefineUStructArrayProperty(FFortAthenaTutorial_TargetInfo, FirstShootTargets)

    // Server start, empty in every build read: has HandleOnTargetDamaged hear the targets.
    void OnStartTutorial();

    // Core's, on the targets' OnDamaged, which the building's attribute set raises before the target goes out of health (15.20 0x2A376D0,
    // 0x2A37720) and OnTargetDestroyed runs; OnDied comes after it. Epic's server ran the same OnTargetDestroyed; what kept its
    // screens in step isn't in the client builds.
    void HandleOnTargetDamaged();
    DECLARE_FUNCTION(execHandleOnTargetDamaged);

    // Adds HandleOnTargetDamaged to the class.
    static void AddNatives();

private:
    static inline UFunction* HandleOnTargetDamagedFunction = nullptr;
};

// The lesson with the enemy. Step 0: the player reaches the marker. Step 1: the enemy comes up, its first shot accurate. Step 2: the
// "you lost health" screen. Step 3: the enemy fights until it's down, and its loot is the next lesson's medkit and shield.
class AFortAthenaTutorial_Ambush : public AFortAthenaTutorialBase
{
    DefineUnrealClass(AFortAthenaTutorial_Ambush, FortniteGame)
    DefineUFunction(HandleOnPlayerDamaged)
    DefineUFunction(HandleOnAIDummyDied)

public:
    DefineUProperty(AFortAIPawn*, SpawnedAIPawn)
    // The gate wall (BlockerWallAmbush, an AFortStaticMeshActor): ExecuteTutorialStep (11.20 0x15366E0) takes it away at step 0 and
    // puts it back behind the player at step 1.
    DefineOptionalUProperty(AActor*, BlockerAmbush)
    // From 11.00: 25 and 13 (the constructor, 11.10 0x1485A10).
    DefineUProperty(float, AiFirstShotDamage)
    DefineUProperty(float, AiDamage)

    // Stripped (the build binds them to the player's OnDamaged and the enemy's OnDied). Best guesses from what is left: nothing else
    // ends steps 1 and 3 or reads the two damages, and the build resumes the enemy at step 3 (0x14A8CC0) without ever pausing it.
    // 21.40 has them as empty functions too (0x14946B960, 0x14946AC00).
    void HandleOnPlayerDamaged(AActor* DamagedActor, float Damage, AController* InstigatedBy);
    void HandleOnAIDummyDied(AActor* DamagedActor);
    DECLARE_FUNCTION(execHandleOnPlayerDamaged);
    DECLARE_FUNCTION(execHandleOnAIDummyDied);

    static void HookNatives();

private:
    // 21.40's (0x14948BAA0). The build's own where it has one (11.21+), which pauses a bot enemy's tree; else the Blueprint's event (the turret's).
    void SetAIPaused(bool bPaused, float Delay);

    // Core's: ends step 2 (the "you lost health" screen) for a client that doesn't. In the build only that screen's Next button ends it
    // (Server_OnTutorialScreenCompleted, 15.20 0x232A990), and the client gives the camera and the input it took at step 1 back at step 3
    // (0x2314A20), so a player whose screen has no button, or whose press goes nowhere, stays frozen (#1270, 14.60).
    void EndHealthScreenAfterDelay();

    // 21.40's private member of the class, unreflected (11.10 +0x33C, 100 in the constructor). A server plays one tutorial at a time.
    static inline float RealPlayerHealth = 100.0f;
    static inline FTimerHandle HealthScreenTimer;
};

// The pickup lesson. Its server start (OnStartTutorial) is intact up to 11.31 (11.21 0x...96C0B20, 88 bytes): the world's first
// player controller, if an AFortPlayerController, gets bInfiniteAmmo for the rest of the tutorial. 11.40 (CL-11039906) strips it
// to a jump into the shared empty function (0xA2BCD0).
class AFortAthenaTutorial_Pickup : public AFortAthenaTutorialBase
{
    DefineUnrealClass(AFortAthenaTutorial_Pickup, FortniteGame)

public:
    // Stripped server start (11.40): the player's infinite ammo.
    void OnStartTutorial();
};

// The building lesson. Its client start (11.20 0x15476E0, OnStartTutorial_Client_Implementation) binds the player's wood count and
// waits for InitialQuantityOfWood = the wood the player has + 500: steps 5 and 6 end when wood is spent, step 7 once the player has
// less than that. Nothing in the build gives the 500: the server start (OnStartTutorial, slot 0xC6) is the shared empty function.
// 12.50 the same (client start 0x1B58600, OnStartTutorial slot 0xCB empty; 21.40 keeps it as its own 3-byte body, 0x14947BD50,
// which StartTutorial 0x149490010 calls right before OnStartTutorial_Client).
class AFortAthenaTutorial_Build : public AFortAthenaTutorialBase
{
    DefineUnrealClass(AFortAthenaTutorial_Build, FortniteGame)

public:
    DefineOptionalUProperty(UFortItemDefinition*, WoodItemDef)
    // Reflected from some build after 11.20 (21.40 has it); 11.20 keeps it unreflected at +0x360, 500 in the constructor (0x1528880).
    DefineOptionalUProperty(int32_t, InitialQuantityOfWood)

    // Stripped server start: gives the player the lesson's wood.
    void OnStartTutorial();
};
