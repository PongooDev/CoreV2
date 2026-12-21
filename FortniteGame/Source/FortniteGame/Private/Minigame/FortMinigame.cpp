#include "pch.h"
#include "Minigame/FortMinigame.h"
#include "Minigame/FortMinigameStatFilter.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortGameModeZone.h"
#include "FortKismetLibrary.h"
#include "GameplayTagContainer.h"
#include "Hooks.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "Packed.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Creative/FortLevelSaveComponent.h"
#include "Creative/FortMinigameSettingsBuilding.h"
#include "Creative/FortVolume.h"
#include "UObject/UnrealType.h"
#include "Pawns/FortPawn.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortCheatManager.h"
#include "Player/FortPlayerControllerZone.h"
#include "Player/FortPlayerState.h"
#include "Quests/FortQuestManager.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/WeakObjectPtr.h"
#include "Weapons/FortWeapon.h"
#include "Algo/Find.h"

// Finder's results stay std::vector by rule; Algo::Find scans them.
#include <vector>

DEFINE_LOG_CATEGORY_STATIC(LogMinigame, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogMinigame)

DEFINE_LOG_CATEGORY_STATIC(LogFortMinigameClasses, Log, All);
DEFINE_LOG_CATEGORY_STATIC(LogFortMinigameStats, Log, All);
DEFINE_LOG_CATEGORY_STATIC(LogFortMinigameVoice, Log, All);

static TWeakObjectPtr<UWorld> InventoryResetWorld;
namespace
{

    // 7.40+ (#542): the players a game's start reset as it sent them to their start, which its InProgress reset skips
    // (RespawnMinigamePlayers, ClearPlayerInventories).
    struct FPlayerResetForStart
    {
        TWeakObjectPtr<AFortMinigame> Minigame;
        TWeakObjectPtr<AFortPlayerControllerAthena> Controller;
    };
}

static TArray<FPlayerResetForStart> PlayersResetForStart;
namespace
{

    // 8.20: each game's Transitioning failsafe timer (TransitionPlayersToMinigameStart), cleared as the game advances.
    struct FTransitionFailsafe
    {
        TWeakObjectPtr<AFortMinigame> Minigame;
        FTimerHandle Handle;
    };
}

static TArray<FTransitionFailsafe> TransitionFailsafes;
namespace
{

    // 11.00+: the class changes waiting for their ClassSwitchDelay, one per player: 21.40's AFortMinigame::PendingClassChanges
    // (TMap<FUniqueNetIdRepl, TTuple<uint8, FTimerHandle>>, after EndGameTimer). 11.x keeps that pair unreflected (11.20's
    // 0x58 bytes at +0x638), so Core keeps its own list instead of guessing the TMap's layout.
    struct FPendingClassSlotChange
    {
        TWeakObjectPtr<AFortMinigame> Minigame;
        TWeakObjectPtr<AFortPlayerState> PlayerState;
        uint8_t ClassSlot;
        FTimerHandle Handle;
    };
}

static TArray<FPendingClassSlotChange> PendingClassSlotChanges;

static int32_t FindPendingClassSlotChange(const AFortMinigame* Minigame, const AFortPlayerState* PlayerState)
{
    for (int32_t Index = 0; Index < PendingClassSlotChanges.Num(); ++Index)
    {
        if (PendingClassSlotChanges[Index].Minigame.Get() == Minigame && PendingClassSlotChanges[Index].PlayerState.Get() == PlayerState)
        {
            return Index;
        }
    }
    return INDEX_NONE;
}

// Core's hook bookkeeping and the unreflected offsets AFortMinigame can't hold in this layout: file scope.
// JoinInProgressType's offset: inside an unreflected FCreativeIslandMatchmakingSettings (11.20 +0xA28, the type +0xA38;
// 11.11 +0xA20), read from the two readers. -1 where the build has no such field.
static int32_t JoinInProgressTypeOffset = -1;
// 12.10+ (CL-11883027): JoinSpecificTeam's team, the byte AddMinigamePlayer reads with it (movzx esi, byte ptr
// [rdi+0B0Ch] at 0x1ECC65A, a 0-based bucket): the struct's JoinInProgressTeam, reflected from 12.10. -1 before.
static int32_t JoinInProgressTeamOffset = -1;
static bool bTimeAliveRestored = false;
static bool bVoiceRestored = false;
static bool bClassSlotsRestored = false;
static void (*SetupGameRules)(AFortMinigame* This, bool bPreview) = nullptr;

static UFunction* ClearPlayerInventoriesFunction = nullptr;
static UFunction* HandleStateChangedForWarmupFunction = nullptr;
static UFunction* HandleVolumeStateChangedForResetFunction = nullptr;
static UFunction* HandleStateChangedForTransitionFunction = nullptr;
// Client: Core's natives for the round/game end slow motion (StateChangedDelegate and the early end
// signals), and one record per minigame it has seen. A cycle is armed once (the transition into
// InProgress, or first being bound mid-game) and consumed by the first end signal; nothing re-arms a spent
// cycle except the next InProgress, so a standing winner value in a hub can never loop it.
static UFunction* HandleStateChangedForRoundEndSlowMoFunction = nullptr;
static UFunction* HandleHideHUDForRoundEndSlowMoFunction = nullptr;
static UFunction* HandleEndGameForRoundEndSlowMoFunction = nullptr;
// MinigameEndGameDelegate's parameter order in this build (0 NextState, 1 EndMethod, 2 InstigatorPC,
// 3 anything else), read off its signature when the handler is added: the exec steps them in that order.
static int32_t EndGameDelegateParams[4] = { -1, -1, -1, -1 };
static int32_t EndGameDelegateParamCount = 0;
struct FRoundEndSlowMoRecord
{
    TWeakObjectPtr<AFortMinigame> Minigame;
    uint8_t LastState = 0;
    bool bArmed = false;
    bool bHasLastState = false;
};
static TArray<FRoundEndSlowMoRecord> RoundEndSlowMoRecords;
static TWeakObjectPtr<UWorld> RoundEndSlowMoClientWorld;
// The build's NotifyStatEvent body; its two callers (the exec and UFortMinigameManager::SendStatEventWithTags) call
// NotifyStatEventCall instead.
static void (*NotifyStatEventOG)(AFortMinigame* This, uint8_t Type, UObject* TargetObject, AFortPlayerController* PlayerController, const FGameplayTagContainer& TargetTags,
    const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count) = nullptr;
// The build's AssignPlayersToBuckets and FindOrAddBucket bodies, and the calls of SetMinigameState and
// AddMinigamePlayer that come to Core's.
static void (*AssignPlayersToBucketsOG)(AFortMinigame* This) = nullptr;
static int32_t (*FindOrAddBucketOG)(AFortMinigame* This, AFortPlayerState* PlayerState) = nullptr;
static int32_t UnmatchedKillsLogged = 0;
// bPendingRestart, the unreflected flag after MinigameStarter (-1 without it). bAutoRestart and bIsRestarting follow
// it (21.40's order; 8.20 +0x690..+0x692, 8.30 and 8.40 +0x730..+0x732).
static ptrdiff_t PendingRestartOffset = -1;

// Core's helpers below (statics, not AFortMinigame members: 21.40 names none of them).
static bool ResetInventoryForNextRound(AFortMinigame* Minigame, AFortPlayerControllerAthena* PlayerController);
static void ReloadAndRestockWeapons(AFortMinigame* Minigame, AFortPlayerControllerAthena* PlayerController);
static void AddPlayerToBucket(AFortMinigame* Minigame, const AFortPlayerState* PlayerState, int32_t BucketIndex);
static int32_t FindOrAddBucket(AFortMinigame* Minigame, AFortPlayerState* PlayerState);
static void AssignPlayersToBucketsCall(AFortMinigame* This);
static int32_t FindOrAddBucketCall(AFortMinigame* This, AFortPlayerState* PlayerState);
static void NotifyStatEventCall(AFortMinigame* This, uint8_t Type, UObject* TargetObject, AFortPlayerController* PlayerController, const FGameplayTagContainer& TargetTags,
    const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count);
static void LogCountedStat(AFortMinigame* Minigame, AFortPlayerState* PlayerState, UClass* Filter, int32_t BucketIndex);
static bool UsesClientAcknowledgedTeleport();
static FMinigamePlayer* FindMinigamePlayer(AFortMinigame* Minigame, const AFortPlayerState* PlayerState);
static bool StartTeleportForMinigameStart(AFortMinigame* Minigame, AController* Controller, APawn* Pawn, const FVector& Location, const FRotator& Rotation, bool bRespawningOnGround);
static void ResumeSkydivingAfterWarmup(AFortMinigame* Minigame);
static void FinishPostGameReset(AFortMinigame* Minigame);
static bool IsRestartPending(AFortMinigame* Minigame);
static bool IsRestarting(AFortMinigame* Minigame);
static int32_t ReturnSpectatorsToGame(AFortMinigame* Minigame);
static bool StateChangedPassesMinigame();
static void TransitionPlayersToMinigameStart(AFortMinigame* Minigame);
static void AdvanceTransitionNextTick(AFortMinigame* Minigame);
static void AdvanceTransitionWhenArrived(AFortMinigame* Minigame, bool bForce);
static bool ApplyClassSlotForPlayer(AFortMinigame* Minigame, AFortPlayerState* PlayerState, uint8_t NewClassSlot, const FScriptDelegate& OnComplete, bool bRespawnPlayer, bool bResetCurrentVitals, bool bClearAllItems);
static void SetDefaultClassSlotForPlayer(AFortMinigame* Minigame, AFortPlayerState* PlayerState, bool bResetCurrentVitals);
static int32_t JoinImmediatelyValue();
static void ApplyJoinInProgressSetting(AFortMinigame* Minigame);
static void HandleStateChangedForClassSlots(AFortMinigame* Minigame, uint8_t NewState);
static bool SetClassSlotForPlayerCall(AFortMinigame* This, AFortPlayerState* PlayerState, uint8_t NewClassSlot, const FScriptDelegate& OnComplete, bool bRespawnPlayer, bool bResetCurrentVitals, float ClassSwitchDelay);
static bool SetClassSlotForPlayerClearItemsCall(AFortMinigame* This, AFortPlayerState* PlayerState, uint8_t NewClassSlot, const FScriptDelegate& OnComplete, bool bRespawnPlayer, bool bResetCurrentVitals, bool bClearAllItems, float ClassSwitchDelay);
static void SetDefaultClassSlotForPlayerCall(AFortMinigame* This, AFortPlayerState* PlayerState);
static void RecordTimeAliveOnDeath(AFortMinigame* Minigame, AFortPlayerState* PlayerState);
static void BindGameEvents(AFortMinigame* Minigame);

// The build's shared empty exec: the one exec many UFunctions have is the empty native the build gives the
// server-only UFunctions it strips (7.00 0x1470620, 7.10 0x14BB380 for those without parameters and 0x14D99A0 for
// those with one object, which only steps over it).
static bool HasStrippedExec(UFunction* Function)
{
    const FNativeFuncPtr Exec = Function ? Function->GetNativeFunc() : nullptr;
    if (!Exec)
    {
        return false;
    }
    int32_t Sharing = 0;
    for (TObjectIterator<UFunction> It; It; ++It)
    {
        if ((*It)->GetNativeFunc() == Exec && ++Sharing > 16)
        {
            return true;
        }
    }
    return false;
}

// Epic's start of an island game respawned its players (#581): AFortGameModeAthena::RestartPlayer, whose last step
// gives the new pawn the health and shield the island's mutators answer (My Island's starting health and shield).
// Core moves the same pawn instead, so that step runs as each player reaches their start.
static bool ApplyStartingHealthAndShield(AFortMinigame* Minigame, AController* Controller)
{
    UWorld* const World = Minigame ? Minigame->GetWorld() : nullptr;
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (!GameState || !GameState->ApplyMutatorHealthAndShield(Controller))
    {
        return false;
    }
    const AFortPawn* const Pawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(Controller->GetPawn()));
    const APlayerState* const PlayerState = static_cast<APlayerState*>(Controller->PlayerState);
    UE_LOG(LogMinigame, Log, TEXT("Minigame: %s's player %s starts with the island's health and shield (%.0f/%.0f, shield %.0f/%.0f)"), *Minigame->GetName(),
        *(PlayerState ? PlayerState->GetPlayerName() : FString(L"?")), Pawn ? Pawn->GetHealth() : 0.0f, Pawn ? Pawn->GetMaxHealth() : 0.0f,
        Pawn ? Pawn->GetShield() : 0.0f, Pawn ? Pawn->GetMaxShield() : 0.0f);
    return true;
}

bool EJoinInProgress::HasJoinOnNextRound()
{
    return FindObject<UEnum>(nullptr, L"/Script/FortniteGame.EJoinInProgress") && StaticEnumInfo().FindValue(L"JoinOnNextRound") != Reflection::InvalidEnumValue;
}

TArray<AFortPlayerState*> AFortMinigame::GetParticipatingPlayers()
{
    TArray<AFortPlayerState*> Players;
    Reflection::FParams Params(FindStaticFunction_GetParticipatingPlayers(), true);
    if (Params.Call(this))
    {
        if (TArray<AFortPlayerState*>* OutPlayers = Params.Get<TArray<AFortPlayerState*>>(L"OutPlayers"))
        {
            Players = *OutPlayers;
        }
    }
    return Players;
}

bool AFortMinigame::DetermineSpawnLocation(AController* PlayerController, FVector& OutLocation, FRotator& OutRotation, bool& bShouldSkydive)
{
    Reflection::FParams Params(FindStaticFunction_DetermineSpawnLocation(), true);
    // 7.20 (CL-4727874) takes the player's state and whether to claim the start it picks (PlayerState, bShouldClaim) in
    // place of their controller. The game's other caller (0x1190EF0) claims it; so does the start of the game here.
    bool bSet = false;
    if (Params.Has(L"PlayerState"))
    {
        APlayerState* PlayerState = PlayerController ? static_cast<APlayerState*>(PlayerController->PlayerState) : nullptr;
        // 7.40 (CL-5046157) takes only the player state: no bShouldClaim.
        bSet = PlayerState && Params.Set(L"PlayerState", reinterpret_cast<UObject*>(PlayerState)) && (!Params.Has(L"bShouldClaim") || Params.Set(L"bShouldClaim", true));
    }
    else
    {
        bSet = Params.Set(L"PlayerController", PlayerController);
    }
    if (!bSet || !Params.Call(this))
    {
        return false;
    }
    const FVector* Location = Params.Get<FVector>(L"OutLocation");
    const FRotator* Rotation = Params.Get<FRotator>(L"OutRotation");
    // 7.40 (CL-5046157) answers whether the player respawns on the ground (bOutRespawningOnGround) instead.
    const bool* Skydive = Params.Has(L"bShouldSkydive") ? Params.Get<bool>(L"bShouldSkydive") : nullptr;
    const bool* OnGround = Skydive ? nullptr : Params.Get<bool>(L"bOutRespawningOnGround");
    const bool* ReturnValue = Params.Get<bool>(L"ReturnValue");
    if (!Location || !Rotation || !ReturnValue || !*ReturnValue)
    {
        return false;
    }
    OutLocation = *Location;
    OutRotation = *Rotation;
    bShouldSkydive = Skydive ? *Skydive : OnGround && !*OnGround;
    return true;
}

void AFortMinigame::FinishPlayerTeleportedForMinigameStart(AFortPlayerPawn* PlayerPawn)
{
    Reflection::FParams Params(FindStaticFunction_FinishPlayerTeleportedForMinigameStart(), true);
    if (Params.Set(L"PlayerPawn", PlayerPawn))
    {
        Params.Call(this);
    }
}

void AFortMinigame::PutPlayerIntoStasis(APawn* PlayerPawn)
{
    // Intact on 7.10 and 7.20 (7.10 0x10B9920, 7.20 0x1192B60): in Warmup only, the pawn's SetStasisMode
    // NoMovementOrFalling, kept in the game's list of pawns in stasis, and bound to the controller's next pawn too. The
    // warmup's end (7.10 0x10A4270, StartMinigame's warmup timer) takes every pawn of that list out of stasis
    // (RemovePlayersFromStasis, 7.10 0x10BAFA0), whatever the warmup's type.
    Reflection::FParams Params(FindStaticFunction_PutPlayerIntoStasis(), true);
    if (Params.Set(L"PlayerPawn", PlayerPawn))
    {
        Params.Call(this);
    }
}

void AFortMinigame::TeleportPlayersToStartLocations()
{
#if WITH_SERVER_CODE
    // The game's own pieces, all intact on 7.00: who plays (GetParticipatingPlayers), where each starts
    // (DetermineSpawnLocation: the game's player start components for the player's team, the air, or where they stand,
    // as SpawnLocationSetting says), and the game's step once a player is there (FinishPlayerTeleportedForMinigameStart,
    // native 0x15C0120, which tells the game's Blueprint through OnPlayerTeleportedForMinigameStart).
    if (Role != ROLE_Authority)
    {
        return;
    }
    int32_t Moved = 0;
    int32_t Skydiving = 0;
    const TArray<AFortPlayerState*> Players = GetParticipatingPlayers();
    for (AFortPlayerState* PlayerState : Players)
    {
        AController* Controller = PlayerState ? Cast<AController>(reinterpret_cast<UObject*>(reinterpret_cast<AActor*>(PlayerState)->GetOwner())) : nullptr;
        APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
        FVector Location;
        FRotator Rotation;
        bool bShouldSkydive = false;
        if (!Pawn || !DetermineSpawnLocation(Controller, Location, Rotation, bShouldSkydive))
        {
            continue;
        }
        if (reinterpret_cast<AActor*>(Pawn)->TeleportTo(Location, Rotation))
        {
            ++Moved;
            // SpawnLocationSetting's Sky (#485): DetermineSpawnLocation gives a point in the air (GetAirSpawnLocation,
            // 7.00 0x1075A20) and bShouldSkydive, and the player starts the game in a skydive from there, as from the bus
            // (AFortPlayerPawnAthena::BeginSkydiving, bFromBus false). Without it they fell from that height as a walking
            // pawn, to their death with fall damage on.
            AFortPlayerPawnAthena* AthenaPawn = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(Pawn));
            if (bShouldSkydive && AthenaPawn && AFortPlayerPawnAthena::HasIsSkydiving()
                && Finder::ResolveBotSkydiveLive(AFortPlayerPawnAthena::IsSkydivingOffset()))
            {
                AthenaPawn->BeginSkydiving(false);
                ++Skydiving;
            }
        }
        FinishPlayerTeleportedForMinigameStart(Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Pawn)));
    }
    UE_LOG(LogMinigame, Log, TEXT("Minigame: %s takes %d of its %d players to their start%s"), *GetName(), Moved, Players.Num(),
        *(Skydiving ? FString::Printf(L", %d of them skydiving from the air", Skydiving) : FString()));
#endif
}

DEFINE_FUNCTION(AFortMinigame::execTeleportPlayersToStartLocations)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMinigame*>(Context)->TeleportPlayersToStartLocations();
    P_NATIVE_END;
}

void AFortMinigame::ClearPlayerInventories()
{
#if WITH_SERVER_CODE
    // Who plays: the game's own list (GetParticipatingPlayers), as at the start's teleport.
    if (Role != ROLE_Authority)
    {
        return;
    }
    int32_t Cleared = 0;
    int32_t ResetAtStart = 0;
    const bool bInProgress = Member_CurrentState.IsAvailable() && CurrentState == EFortMinigameState::GetInProgress();
    const TArray<AFortPlayerState*> Players = GetParticipatingPlayers();
    for (AFortPlayerState* PlayerState : Players)
    {
        AActor* Owner = PlayerState ? reinterpret_cast<AActor*>(PlayerState)->GetOwner() : nullptr;
        AFortPlayerControllerAthena* Controller = Owner ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Owner)) : nullptr;
        if (!Controller)
        {
            continue;
        }
        // Reset already as the start sent them (7.40+): what the start's devices gave them on arrival stays.
        const bool bResetAtStart = bInProgress && PlayersResetForStart.ContainsByPredicate([this, Controller](const FPlayerResetForStart& Entry)
        {
            return Entry.Minigame.Get() == this && Entry.Controller.Get() == Controller;
        });
        if (bResetAtStart)
        {
            ++ResetAtStart;
            continue;
        }
        ClearPlayerInventory(Controller);
        ++Cleared;
    }
    for (int32_t Index = PlayersResetForStart.Num() - 1; Index >= 0; --Index)
    {
        if (!PlayersResetForStart[Index].Minigame.IsValid() || PlayersResetForStart[Index].Minigame.Get() == this)
        {
            PlayersResetForStart.RemoveAt(Index);
        }
    }
    UE_LOG(LogMinigame, Log, TEXT("Minigame: %s resets the inventories of %d of its %d players%s"), *GetName(), Cleared, Players.Num(),
        *(ResetAtStart ? FString::Printf(L" (%d reset as they were sent to their start)", ResetAtStart) : FString()));
#endif
}

void AFortMinigame::ClearPlayerInventory(AFortPlayerControllerAthena* PlayerController)
{
#if WITH_SERVER_CODE
    // The player's own reset (#499): AFortPlayerControllerAthena::ClearDroppableItems, 7.10's and 7.20's native that
    // goes with this one (both stripped), which the trip back to the hub runs too.
    if (!PlayerController || Role != ROLE_Authority)
    {
        return;
    }
    // Between two rounds of one game the Round Settings device's options decide what stays (ResetInventoryForNextRound).
    if (!ResetInventoryForNextRound(this, PlayerController))
    {
        const int32_t Removed = PlayerController->ClearDroppableItems();
        if (Removed > 0)
        {
            UE_LOG(LogMinigame, Log, TEXT("Minigame: %s loses %d items as %s's inventory is reset"), *PlayerController->GetName(), Removed, *GetName());
        }
    }
    // The game's start and end move each player's same pawn (Core's RespawnMinigamePlayers, the post-game place), where
    // Epic's stripped respawn gave a new one: a Movement Modulator's speed and flight don't come along, and the damage
    // taken in the game stays on the pawn at the hub and into the next game (#518). The new pawn came back at full
    // health, so restore it here with the inventory and movement resets.
    PlayerController->ResetCreativeMovementState();
    if (AFortPlayerPawn* FortPawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(PlayerController->GetPawn())))
    {
        const float MaxHealth = FortPawn->GetMaxHealth();
        if (MaxHealth > 0.0f && FortPawn->GetHealth() < MaxHealth)
        {
            FortPawn->SetHealth(MaxHealth);
            UE_LOG(LogMinigame, Log, TEXT("Minigame: %s restores %s to full health as its game's inventory is reset"), *GetName(),
                *FortPawn->GetName());
        }
        // 7.10 to 7.30 reset as the game goes InProgress, after the warmup's respawn gave the island's health and shield.
        if (Member_CurrentState.IsAvailable() && CurrentState == EFortMinigameState::GetInProgress())
        {
            ApplyStartingHealthAndShield(this, reinterpret_cast<AController*>(PlayerController));
        }
    }
#endif
}

// The Round Settings device's carry-over for one player at PostGameReset (see IsBetweenRounds). False when the round
// keeps nothing, and the full reset runs.
static bool ResetInventoryForNextRound(AFortMinigame* Minigame, AFortPlayerControllerAthena* PlayerController)
{
#if WITH_SERVER_CODE
    // Best guess at Epic's stripped reset between rounds, from the device's option texts ("Allows players keep their items
    // from this round to the next", "Percentage of resources to carry into the next round", "Player's weapons reloaded
    // and restocked each round") and the controller's own pair for it, RemoveDroppableItems (everything but the building
    // materials, 10.00+) and ReduceDroppableResources (the materials by a share). A round whose device keeps nothing
    // (the defaults: No, 0%) gets the game's full reset as before.
    if (!Minigame->IsBetweenRounds() || !AFortMinigame::HasCurrentState() || Minigame->CurrentState != EFortMinigameState::GetPostGameReset())
    {
        return false;
    }
    const bool bKeepItems = Minigame->bKeepItemsBetweenRounds;
    const float ResourcesKept = FMath::Clamp(static_cast<float>(Minigame->PercentageOfResourcesKeptBetweenRounds), 0.0f, 1.0f);
    const bool bRestock = Minigame->bReloadAndRestockWeaponsEachRound;
    if (!bKeepItems && ResourcesKept <= 0.0f)
    {
        if (bRestock)
        {
            // Nothing is kept to reload; the full reset runs.
            UE_LOG(LogMinigame, Log, TEXT("Minigame: %s's round %d keeps no items, so %s has no weapons to restock"), *Minigame->GetName(), static_cast<int32_t>(Minigame->CurrentRound), *PlayerController->GetName());
        }
        return false;
    }
    const int32_t ItemsRemoved = bKeepItems ? 0 : PlayerController->RemoveDroppableItems();
    const int32_t ResourcesRemoved = ResourcesKept < 1.0f ? PlayerController->ReduceDroppableResources(1.0f - ResourcesKept) : 0;
    UE_LOG(LogMinigame, Log, TEXT("Minigame: %s goes into round %d of %s with %s (%d items removed), %.0f%% of their building materials (%d removed)"), *PlayerController->GetName(),
        static_cast<int32_t>(Minigame->CurrentRound), *Minigame->GetName(), bKeepItems ? L"their items" : L"none of their items", ItemsRemoved, ResourcesKept * 100.0f, ResourcesRemoved);
    if (bRestock && bKeepItems)
    {
        ReloadAndRestockWeapons(Minigame, PlayerController);
    }
    return true;
#else
    return false;
#endif
}

// bReloadAndRestockWeaponsEachRound: every weapon reloaded and its ammo restocked by RestockAmmoAmounts.
static void ReloadAndRestockWeapons(AFortMinigame* Minigame, AFortPlayerControllerAthena* PlayerController)
{
#if WITH_SERVER_CODE
    // Best guess: each weapon's magazine is filled (FFortItemEntry::LoadFullClip, the held weapon's AmmoCount with it) and
    // its ammo is given once per ammo type: RestockAmmoAmounts' count for it (BP_RoundSettings: light 50, medium 30,
    // shells 30, heavy 10, rockets 10), else DefaultRestockAmmoAmount (5).
    AFortInventory* const Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    if (!Inventory)
    {
        return;
    }
    const AFortPawn* const Pawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(PlayerController->GetPawn()));
    AFortWeapon* const HeldWeapon = Pawn && AFortPawn::HasCurrentWeapon() ? static_cast<AFortWeapon*>(Pawn->CurrentWeapon) : nullptr;
    const FScriptMap& Amounts = Minigame->RestockAmmoAmounts;
    const FScriptMapLayout AmountsLayout = FScriptMap::GetScriptLayout(sizeof(UFortWorldItemDefinition*), alignof(UFortWorldItemDefinition*), sizeof(int32_t), alignof(int32_t));
    const int32_t DefaultAmount = Minigame->DefaultRestockAmmoAmount;
    TArray<UFortWorldItemDefinition*> Restocked;
    int32_t Reloaded = 0;
    int32_t AmmoGiven = 0;
    // Copied first: giving ammo changes the item list.
    const TArray<UFortWorldItem*> Instances = Inventory->Inventory.ItemInstances;
    for (UFortWorldItem* const WorldItem : Instances)
    {
        FFortItemEntry* const Entry = WorldItem ? &static_cast<FFortItemEntry&>(WorldItem->ItemEntry) : nullptr;
        UFortWeaponItemDefinition* const Weapon = Entry ? Cast<UFortWeaponItemDefinition>(static_cast<UFortItemDefinition*>(Entry->ItemDefinition)) : nullptr;
        if (!Weapon)
        {
            continue;
        }
        // LoadFullClip fills the entry in place; SetLoadedAmmo then replicates the change from the old count.
        const int32_t LoadedBefore = Entry->LoadedAmmo;
        if (Entry->LoadFullClip())
        {
            const int32_t Full = Entry->LoadedAmmo;
            Entry->LoadedAmmo = LoadedBefore;
            WorldItem->SetLoadedAmmo(Full);
            if (HeldWeapon && static_cast<FGuid>(HeldWeapon->ItemEntryGuid) == static_cast<FGuid>(Entry->ItemGuid))
            {
                HeldWeapon->AmmoCount = static_cast<int32_t>(Entry->LoadedAmmo);
            }
            ++Reloaded;
        }
        UFortWorldItemDefinition* const Ammo = Cast<UFortAmmoItemDefinition>(reinterpret_cast<UObject*>(static_cast<const TAssetPtr<UFortWorldItemDefinition>&>(Weapon->AmmoData).LoadSynchronous()));
        if (!Ammo || Restocked.Contains(Ammo))
        {
            continue;
        }
        Restocked.Add(Ammo);
        int32_t Amount = DefaultAmount;
        for (int32_t Index = 0; Index < Amounts.GetMaxIndex(); ++Index)
        {
            const uint8_t* const Pair = Amounts.IsValidIndex(Index) ? Amounts.GetData(Index, AmountsLayout) : nullptr;
            if (Pair && *reinterpret_cast<UFortWorldItemDefinition* const*>(Pair) == Ammo)
            {
                Amount = *reinterpret_cast<const int32_t*>(Pair + AmountsLayout.ValueOffset);
            }
        }
        if (Amount > 0)
        {
            UFortKismetLibrary::K2_GiveItemToPlayer(reinterpret_cast<AFortPlayerController*>(PlayerController), Ammo, Amount, false);
            AmmoGiven += Amount;
        }
    }
    UE_LOG(LogMinigame, Log, TEXT("Minigame: %s reloads %d of %s's weapons and restocks %d ammo of %d types for the next round"), *Minigame->GetName(), Reloaded, *PlayerController->GetName(),
        AmmoGiven, Restocked.Num());
#endif
}

DEFINE_FUNCTION(AFortMinigame::execClearPlayerInventories)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMinigame*>(Context)->ClearPlayerInventories();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortMinigame::execClearPlayerInventory)
{
    P_GET_OBJECT(AFortPlayerControllerAthena, Z_Param_PlayerController);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMinigame*>(Context)->ClearPlayerInventory(Z_Param_PlayerController);
    P_NATIVE_END;
}

void FFortMinigameGroupStats::AddStat(UClass* Filter, int32_t Value)
{
    // As 8.20's intact add (CL-5625478 0x1319650, under AddStatToPlayer 0x1319700 and AddStatToGroup 0x13196E0): the
    // filter's entry gets Value added, a new entry starts at Value; no Accumulate.
    TStructArray<FFortMinigameStat>& Entries = Stats;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        if (Entries[Index].Filter == Filter)
        {
            Entries[Index].Count = Entries[Index].Count + Value;
            return;
        }
    }
    FFortMinigameStat& Entry = Entries.AddDefaulted();
    Entry.Filter = Filter;
    Entry.Count = Value;
}

FFortMinigamePlayerStats* FFortMinigameStatCollection::FindOrAddPlayerStats(const FUniqueNetIdRepl& PlayerId)
{
    if (!PlayerId.IsValid() || !FUniqueNetIdRepl::StaticStruct())
    {
        return nullptr;
    }
    // 8.30 matches the entry's Player with FUniqueNetIdRepl's operator== (0x4170F0); Core compares the ids' strings,
    // as AFortMinigame::PlayerStateOf does.
    const FString Id = PlayerId.ToString();
    TStructArray<FFortMinigamePlayerStats>& Entries = PlayerStats;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        const FUniqueNetIdRepl& EntryId = Entries[Index].Player;
        if (EntryId.IsValid() && EntryId.ToString().Equals(Id))
        {
            return &Entries[Index];
        }
    }
    FFortMinigamePlayerStats& Entry = Entries.AddDefaulted();
    FUniqueNetIdRepl::StaticStruct()->CopyScriptStruct(&static_cast<FUniqueNetIdRepl&>(Entry.Player), &PlayerId);
    return &Entry;
}

FFortMinigamePlayerBucketStats& FFortMinigameStatCollection::FindOrAddPlayerBucketStats(int32_t BucketIndex)
{
    TStructArray<FFortMinigamePlayerBucketStats>& Entries = PlayerBucketStats;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        if (BucketIndex != -1 && Entries[Index].BucketIndex == BucketIndex)
        {
            return Entries[Index];
        }
    }
    FFortMinigamePlayerBucketStats& Entry = Entries.AddDefaulted();
    Entry.BucketIndex = BucketIndex;
    return Entry;
}

// 8.30's SetStatFor* gate (0x1401450: Role == ROLE_Authority and CurrentState != PreGame).
static bool CanChangeStats(const AFortMinigame* Minigame, uint8_t Role, uint8_t State)
{
    return Minigame && Role == ROLE_Authority && State != EFortMinigameState::GetPreGame();
}

void AFortMinigame::AddStatToPlayer(AFortPlayerState* InPlayer, UClass* InFilter, int32_t InValue)
{
#if WITH_SERVER_CODE
    if (!InPlayer || !CanChangeStats(this, Role, CurrentState))
    {
        return;
    }
    if (FFortMinigamePlayerStats* Entry = static_cast<FFortMinigameStatCollection&>(RoundStats).FindOrAddPlayerStats(static_cast<const FUniqueNetIdRepl&>(InPlayer->UniqueId)))
    {
        Entry->AddStat(InFilter, InValue);
        StatChangedDelegate.ProcessMulticastDelegate(nullptr);
    }
#endif
}

void AFortMinigame::AddStatToGroup(UClass* InFilter, int32_t InValue)
{
#if WITH_SERVER_CODE
    if (!CanChangeStats(this, Role, CurrentState))
    {
        return;
    }
    static_cast<FFortMinigameGroupStats&>(static_cast<FFortMinigameStatCollection&>(RoundStats).GroupStats).AddStat(InFilter, InValue);
    StatChangedDelegate.ProcessMulticastDelegate(nullptr);
#endif
}

void AFortMinigame::AddStatToPlayerBucket(int32_t BucketIndex, UClass* InFilter, int32_t InValue)
{
#if WITH_SERVER_CODE
    if (!CanChangeStats(this, Role, CurrentState))
    {
        return;
    }
    static_cast<FFortMinigameStatCollection&>(RoundStats).FindOrAddPlayerBucketStats(BucketIndex).AddStat(InFilter, InValue);
    StatChangedDelegate.ProcessMulticastDelegate(nullptr);
#endif
}

DEFINE_FUNCTION(AFortMinigame::execAddStatToPlayer)
{
    P_GET_OBJECT(AFortPlayerState, Z_Param_InPlayer);
    P_GET_OBJECT(UClass, Z_Param_InFilter);
    P_GET_PROPERTY(UIntProperty, Z_Param_InValue);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMinigame*>(Context)->AddStatToPlayer(Z_Param_InPlayer, Z_Param_InFilter, Z_Param_InValue);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortMinigame::execAddStatToGroup)
{
    P_GET_OBJECT(UClass, Z_Param_InFilter);
    P_GET_PROPERTY(UIntProperty, Z_Param_InValue);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMinigame*>(Context)->AddStatToGroup(Z_Param_InFilter, Z_Param_InValue);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortMinigame::execAddStatToPlayerBucket)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_BucketIndex);
    P_GET_OBJECT(UClass, Z_Param_InFilter);
    P_GET_PROPERTY(UIntProperty, Z_Param_InValue);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMinigame*>(Context)->AddStatToPlayerBucket(Z_Param_BucketIndex, Z_Param_InFilter, Z_Param_InValue);
    P_NATIVE_END;
}

static void AddPlayerToBucket(AFortMinigame* Minigame, const AFortPlayerState* PlayerState, int32_t BucketIndex)
{
    TStructArray<FMinigamePlayerBucket>& Buckets = Minigame->PlayerBuckets;
    if (!PlayerState || BucketIndex < 0 || BucketIndex >= Buckets.Num() || !FUniqueNetIdRepl::StaticStruct())
    {
        return;
    }
    const FUniqueNetIdRepl& PlayerId = PlayerState->UniqueId;
    if (!PlayerId.IsValid())
    {
        return;
    }
    const FString Id = PlayerId.ToString();
    TStructArray<FUniqueNetIdRepl>& PlayerIds = Buckets[BucketIndex].PlayerIds;
    for (int32_t Index = 0; Index < PlayerIds.Num(); ++Index)
    {
        if (PlayerIds[Index].IsValid() && PlayerIds[Index].ToString().Equals(Id))
        {
            return;
        }
    }
    FUniqueNetIdRepl::StaticStruct()->CopyScriptStruct(&PlayerIds.AddDefaulted(), &PlayerId);
}

static int32_t FindOrAddBucket(AFortMinigame* Minigame, AFortPlayerState* PlayerState)
{
    return FindOrAddBucketOG(Minigame, PlayerState);
}

void AFortMinigame::AssignPlayersToBuckets()
{
    AssignPlayersToBucketsOG(this);
#if WITH_SERVER_CODE
    TArray<AFortPlayerState*> Players;
    FMinigamePlayers& Array = PlayerArray;
    TStructArray<FMinigamePlayer>& Entries = Array.Players;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        if (AFortPlayerState* PlayerState = PlayerStateOf(Entries[Index]))
        {
            Players.Add(PlayerState);
        }
    }
    // A team game (NumTeams set, bTeamMinigame) deals its players to the teams in random order, as the body's
    // GetRandomlyOrderedPlayers does.
    if (NumTeams != -1 && bTeamMinigame)
    {
        for (int32_t Index = Players.Num() - 1; Index > 0; --Index)
        {
            const int32_t Other = FMath::Rand() % (Index + 1);
            AFortPlayerState* const Moved = Players[Index];
            Players[Index] = Players[Other];
            Players[Other] = Moved;
        }
    }
    for (AFortPlayerState* PlayerState : Players)
    {
        AddPlayerToBucket(this, PlayerState, FindOrAddBucket(this, PlayerState));
    }
#endif
}

static void AssignPlayersToBucketsCall(AFortMinigame* This)
{
    This->AssignPlayersToBuckets();
}

static int32_t FindOrAddBucketCall(AFortMinigame* This, AFortPlayerState* PlayerState)
{
    const int32_t BucketIndex = FindOrAddBucket(This, PlayerState);
    AddPlayerToBucket(This, PlayerState, BucketIndex);
    return BucketIndex;
}

int32_t AFortMinigame::GetBucketForPlayerState(const AFortPlayerState* PlayerState) const
{
    Reflection::FParams Params(FindStaticFunction_GetBucketForPlayerState(), true);
    if (!Params.Set(L"PlayerState", reinterpret_cast<UObject*>(const_cast<AFortPlayerState*>(PlayerState))) || !Params.Call(const_cast<AFortMinigame*>(this)))
    {
        return -1;
    }
    return Params.Take<int32_t>(L"ReturnValue");
}

bool AFortMinigame::CanPlayerRespawn(const AFortPlayerState* InPlayerState) const
{
    UFunction* const Function = FindStaticFunction_CanPlayerRespawn();
    Reflection::FParams Params(Function, true);
    if (!Function || !Params.Set(L"InPlayerState", reinterpret_cast<UObject*>(const_cast<AFortPlayerState*>(InPlayerState))) || !Params.Call(const_cast<AFortMinigame*>(this)))
    {
        return true;
    }
    return Params.Take<bool>(L"ReturnValue");
}

void AFortMinigame::NotifyStatEvent(uint8_t Type, UObject* TargetObject, AFortPlayerController* PlayerController, const FGameplayTagContainer& TargetTags,
    const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count)
{
#if WITH_SERVER_CODE
    // The body's gate (8.51 0x1498C76): the server, a game in progress, a player.
    if (Role == ROLE_Authority && CurrentState == EFortMinigameState::GetInProgress() && PlayerController)
    {
        AController* const Controller = reinterpret_cast<AController*>(PlayerController);
        AFortPlayerState* const PlayerState = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState)));
        const TArray<UClass*> Filters = TrackedStats;
        int32_t Matched = 0;
        for (UClass* Filter : Filters)
        {
            const UFortMinigameStatFilter* const FilterDefault = Filter && Filter->IsChildOf(UFortMinigameStatFilter::StaticClass())
                ? static_cast<const UFortMinigameStatFilter*>(Filter->GetDefaultObject()) : nullptr;
            if (!FilterDefault || !FilterDefault->Matches(Type, TargetObject, PlayerController, TargetTags, SourceTags, ContextTags))
            {
                continue;
            }
            ++Matched;
            AddStatToGroup(Filter, Count);
            int32_t BucketIndex = -1;
            if (PlayerState)
            {
                AddStatToPlayer(PlayerState, Filter, Count);
                // The body logs a player without a bucket ("Failed to find player bucket for player %s").
                BucketIndex = GetBucketForPlayerState(PlayerState);
                if (BucketIndex != -1)
                {
                    AddStatToPlayerBucket(BucketIndex, Filter, Count);
                }
            }
            LogCountedStat(this, PlayerState, Filter, BucketIndex);
            if (bTimeAliveRestored && PlayerState && Filter == static_cast<UClass*>(PlayerDeathsStatFilter))
            {
                RecordTimeAliveOnDeath(this, PlayerState);
            }
        }
        // #879: the first kills that no tracked stat takes, with what the game tracks.
        if (!Matched && Type == EFortQuestObjectiveStatEvent::GetKill() && UnmatchedKillsLogged++ < 5)
        {
            FString Tracked;
            for (UClass* Filter : Filters)
            {
                Tracked += Tracked.IsEmpty() ? (Filter ? Filter->GetName() : FString(L"none")) : L", " + (Filter ? Filter->GetName() : FString(L"none"));
            }
            UE_LOG(LogMinigame, Log, TEXT("Minigame: %s counts no stat for %s's kill of %s (tracked: %s)"), *GetName(), *(PlayerState ? PlayerState->GetPlayerName() : FString(L"nobody")),
                *(TargetObject ? TargetObject->GetName() : FString(L"nothing")), Tracked.IsEmpty() ? L"nothing" : *Tracked);
        }
    }
#endif
    NotifyStatEventOG(this, Type, TargetObject, PlayerController, TargetTags, SourceTags, ContextTags, Count);
}

static void NotifyStatEventCall(AFortMinigame* This, uint8_t Type, UObject* TargetObject, AFortPlayerController* PlayerController, const FGameplayTagContainer& TargetTags,
    const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count)
{
    This->NotifyStatEvent(Type, TargetObject, PlayerController, TargetTags, SourceTags, ContextTags, Count);
}

void AFortMinigame::LogHUDSettingsFor(AActor* SettingsMachine)
{
    AFortMinigameSettingsBuilding* const Machine = Cast<AFortMinigameSettingsBuilding>(reinterpret_cast<UObject*>(SettingsMachine));
    if (!Machine || !AFortMinigameSettingsBuilding::HasSettingsVolume() || !Member_Volume.IsAvailable() || !Member_UIExtensionTags.IsAvailable() || !Member_ScoreboardStats.IsAvailable()
        || !Member_MinigameMapWidget.IsAvailable())
    {
        return;
    }
    AFortVolume* const Volume = Machine->SettingsVolume;
    for (TObjectIterator<AFortMinigame> It; Volume && It; ++It)
    {
        AFortMinigame* const Minigame = *It;
        if (!Minigame || Minigame->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) || Minigame->Volume != Volume)
        {
            continue;
        }
        FString Tags;
        for (const FGameplayTag& Tag : static_cast<FGameplayTagContainer&>(Minigame->UIExtensionTags).GameplayTags)
        {
            Tags += Tags.IsEmpty() ? Tag.TagName.ToString() : L", " + Tag.TagName.ToString();
        }
        FString Stats;
        for (UClass* Stat : static_cast<TArray<UClass*>&>(Minigame->ScoreboardStats))
        {
            Stats += Stats.IsEmpty() ? (Stat ? Stat->GetName() : FString(L"none")) : L", " + (Stat ? Stat->GetName() : FString(L"none"));
        }
        UE_LOG(LogMinigame, Log, TEXT("Minigame: %s's HUD after %s's settings: UI extensions [%s], scoreboard stats [%s], map widget %d"), *Minigame->GetName(), *Machine->GetName(),
            *Tags, *Stats, static_cast<int32_t>(static_cast<uint8_t>(Minigame->MinigameMapWidget)));
    }
}

// #879: each counted stat with the counts and the end condition the end-condition check compares them with.
static void LogCountedStat(AFortMinigame* Minigame, AFortPlayerState* PlayerState, UClass* Filter, int32_t BucketIndex)
{
    UFunction* const PlayerStat = AFortMinigame::FindStaticFunction_GetStatForPlayer();
    UFunction* const BucketStat = AFortMinigame::FindStaticFunction_GetStatForPlayerBucket();
    UFunction* const EndValue = AFortMinigame::FindStaticFunction_GetEndConditionValueForStatIfAny();
    if (!PlayerStat || !BucketStat || !EndValue || !Filter)
    {
        return;
    }
    int32_t PlayerCount = -1;
    if (PlayerState)
    {
        Reflection::FParams Params(PlayerStat, true);
        if (Params.Set(L"InPlayer", reinterpret_cast<UObject*>(PlayerState)) && Params.Set(L"InFilter", Filter) && Params.Call(Minigame))
        {
            PlayerCount = Params.Take<int32_t>(L"ReturnValue");
        }
    }
    int32_t BucketCount = -1;
    if (BucketIndex != -1)
    {
        Reflection::FParams Params(BucketStat, true);
        if (Params.Set(L"BucketIndex", BucketIndex) && Params.Set(L"InFilter", Filter) && Params.Call(Minigame))
        {
            BucketCount = Params.Take<int32_t>(L"ReturnValue");
        }
    }
    AFortPlayerStateAthena* const AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
    const uint8_t Team = AthenaState ? static_cast<uint8_t>(AthenaState->TeamIndex) : 0;
    FString EndCondition = L"none";
    Reflection::FParams Params(EndValue, true);
    if (Params.Set(L"TeamNumber", Team) && Params.Set(L"InStat", Filter) && Params.Call(Minigame) && Params.Take<bool>(L"ReturnValue"))
    {
        EndCondition = FString::FromInt(Params.Take<int32_t>(L"OutValue"));
    }
    const int32_t NumBuckets = AFortMinigame::HasPlayerBuckets() ? static_cast<TStructArray<FMinigamePlayerBucket>&>(Minigame->PlayerBuckets).Num() : -1;
    UE_LOG(LogMinigame, Log, TEXT("Minigame: %s counts %s for %s: %d for the player, %d for bucket %d of %d; end condition for team %u: %s"), *Minigame->GetName(), *Filter->GetName(),
        *(PlayerState ? PlayerState->GetPlayerName() : FString(L"nobody")), PlayerCount, BucketCount, BucketIndex, NumBuckets, Team, *EndCondition);
}

bool AFortMinigame::OverridePlayerSpawnLocation(APawn* PlayerPawn, AFortPlayerStateAthena* PlayerState, FVector& OutLocation, FRotator* OutRotation, bool* bOutRespawningOnGround)
{
    // The island game's answer in the game's respawn path (the volume manager's respawn place, 7.10 0xDBAD80, asks it for
    // a death in the island): _Implementation (7.10 slot 201, 0x10B7620), intact. In Warmup and InProgress it is the
    // SpawnLocationSetting's: ChoosePlayerStart (the player's highest checkpoint, else a spawn pad for their team), else
    // the air (GetAirSpawnLocation). 7.40's (slot 200, 0x11E2DE0) is DetermineSpawnLocation (0x11D1310): the start it
    // picks is claimed there, its rotation comes back too, and bOutRespawningOnGround is false for the air.
    Reflection::FParams Params(FindStaticFunction_OverridePlayerSpawnLocation(), true);
    if (!Params.Set(L"PlayerPawn", PlayerPawn) || !Params.Set(L"PlayerState", reinterpret_cast<UObject*>(PlayerState)) || !Params.Call(this))
    {
        return false;
    }
    const FVector* Location = Params.Get<FVector>(L"OutLocation");
    const bool* ReturnValue = Params.Get<bool>(L"ReturnValue");
    if (!Location || !ReturnValue || !*ReturnValue)
    {
        return false;
    }
    OutLocation = *Location;
    const FRotator* Rotation = OutRotation && Params.Has(L"OutRotation") ? Params.Get<FRotator>(L"OutRotation") : nullptr;
    const bool* OnGround = bOutRespawningOnGround && Params.Has(L"bOutRespawningOnGround") ? Params.Get<bool>(L"bOutRespawningOnGround") : nullptr;
    if (Rotation)
    {
        *OutRotation = *Rotation;
    }
    if (OnGround)
    {
        *bOutRespawningOnGround = *OnGround;
    }
    return true;
}

void AFortMinigame::RespawnMinigamePlayers()
{
#if WITH_SERVER_CODE
    // Core's reconstruction: no build has this body (7.10 and 7.20 strip it, its exec is the shared empty one; 7.00 has
    // no such function). Its place is StartMinigame's Respawn warmup (7.10 0x10BFC70: SetMinigameState(Warmup), then
    // PutPlayersIntoStasis for a Stasis warmup, and for a Respawn one the call that went with the stripped body), and
    // its players are put where the game's respawn path puts a player of the game: the island game's own
    // OverridePlayerSpawnLocation, which the game asks in Warmup. 7.10's KillPlayer, which a death-and-respawn would go
    // through, is stripped too, so nobody is killed: each player's pawn goes to that place, skydiving for a game that
    // spawns in the air, and the game hears they arrived (FinishPlayerTeleportedForMinigameStart: the island
    // Blueprint's OnPlayerTeleportedForMinigameStart, its effects). Each player is then held where they arrived for the
    // rest of the warmup (#485): the game's own PutPlayerIntoStasis, which works only in Warmup, and whose pawns the
    // warmup's end releases for either warmup type (7.10 0x10A4270's RemovePlayersFromStasis). A Stasis warmup puts its
    // players into stasis where they stand (PutPlayersIntoStasis, 7.10 0x10B9AC0); a Respawn one does it here, just
    // before the move (#499), since nothing else in StartMinigame holds them. A skydiver is held too (#502): the game's
    // PutPlayerIntoStasis has no exception for one (7.20 0x1192B60), so a game that spawns in the air holds its players
    // in the sky, in the skydive, until the countdown ends. Their hold comes after the skydive starts (below).
    if (Role != ROLE_Authority)
    {
        return;
    }
    const bool bAir = SpawnLocationSetting == EFortMinigamePlayerSpawnLocationSetting::GetAir();
    const bool bHoldInStasis = FindStaticFunction_PutPlayerIntoStasis() != nullptr;
    // 7.40 (CL-5046157): the move goes through the travel screen and the game's client-acknowledged teleport
    // (StartTeleportForMinigameStart); the hold and the skydive's choice stay as below.
    const bool bClientAcknowledged = UsesClientAcknowledgedTeleport();
    UFunction* const OverrideFunction = FindStaticFunction_OverridePlayerSpawnLocation();
    const bool bRotationFromGame = OverrideFunction && OverrideFunction->FindPropertyByName(FName(L"OutRotation", FNAME_Find)) != nullptr;
    // 7.20 and 7.30's DetermineSpawnLocation takes the player state and answers bShouldSkydive, what the Override does for
    // the island's respawn; 7.10's takes the controller and keeps the Override + Air path. A game on start pads that finds
    // no pad for a player still gets the air and bShouldSkydive from it (#513).
    const UFunction* const DetermineFunction = FindStaticFunction_DetermineSpawnLocation();
    const bool bDetermineForRespawn = !bClientAcknowledged && DetermineFunction && DetermineFunction->FindPropertyByName(FName(L"PlayerState", FNAME_Find)) != nullptr;
    int32_t Moved = 0;
    int32_t Skydiving = 0;
    int32_t Held = 0;
    int32_t Travelling = 0;
    int32_t Healed = 0;
    const TArray<AFortPlayerState*> Players = GetParticipatingPlayers();
    for (AFortPlayerState* PlayerState : Players)
    {
        AActor* Owner = PlayerState ? reinterpret_cast<AActor*>(PlayerState)->GetOwner() : nullptr;
        AController* Controller = Owner ? Cast<AController>(reinterpret_cast<UObject*>(Owner)) : nullptr;
        APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
        AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        // The same pawn comes back from the hub or goes into the next game, where Epic's stripped respawn gave a new
        // one at full health: damage from the last game would otherwise stay on it (#518). Heal it here, at the start's
        // Respawn warmup (this function's only caller); the trip back is healed in ClearPlayerInventory.
        if (AFortPlayerPawn* FortPawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Pawn)))
        {
            const float MaxHealth = FortPawn->GetMaxHealth();
            if (MaxHealth > 0.0f && FortPawn->GetHealth() < MaxHealth)
            {
                FortPawn->SetHealth(MaxHealth);
                ++Healed;
            }
        }
        if (!Pawn || !AthenaState)
        {
            continue;
        }
        AFortPlayerPawnAthena* AthenaPawn = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(Pawn));
        FVector Location;
        // 7.40 answers the start's rotation and whether it is on the ground (false for the air); 7.10 keeps the pawn's
        // rotation and SpawnLocationSetting's Air; 7.20 and 7.30's DetermineSpawnLocation answers both.
        FRotator Rotation = reinterpret_cast<AActor*>(Pawn)->GetActorRotation();
        bool bSkydive = false;
        bool bRotationFromSpawn = bRotationFromGame;
        if (bDetermineForRespawn)
        {
            if (!DetermineSpawnLocation(Controller, Location, Rotation, bSkydive))
            {
                continue;
            }
            bSkydive = bSkydive && AthenaPawn && AFortPlayerPawnAthena::HasIsSkydiving() && Finder::ResolveBotSkydiveLive(AFortPlayerPawnAthena::IsSkydivingOffset());
            bRotationFromSpawn = true;
        }
        else
        {
            bool bOnGround = !bAir;
            if (!OverridePlayerSpawnLocation(Pawn, AthenaState, Location, &Rotation, &bOnGround))
            {
                continue;
            }
            bSkydive = !bOnGround && AthenaPawn && AFortPlayerPawnAthena::HasIsSkydiving() && Finder::ResolveBotSkydiveLive(AFortPlayerPawnAthena::IsSkydivingOffset());
        }
        // The hold comes before the move (#499). Epic's respawn put a new pawn into stasis as it was possessed (the
        // controller's pawn binding PutPlayerIntoStasis adds), before it ever moved. Moved first, the pawn was teleported
        // a little above its spawner: the teleport (UCharacterMovementComponent::OnTeleported) sets Falling, and
        // AFortPlayerPawn::OnMovementModeChanged (7.20 0x1380EB0) tags it Gameplay.Action.Player.Fall from Walking. Its
        // ability system blocks InteractSearch while that tag is on (AbilityTagRelationshipMapping). The stasis then
        // went Falling to None and its release None to Walking, and the tag only goes on a landing (from Falling).
        // The player couldn't open a chest until they jumped: the server refused every GA_DefaultPlayer_InteractSearch.
        // Held first, the pawn goes Walking to None to Falling, and nothing tags it. It settles onto the spawner
        // (Falling to Walking) with its input still ignored until the warmup ends.
        // A skydiver (#502) is held after the move and the skydive's start instead. BeginSkydiving (7.20 0x136F620) sets
        // bIsSkydiving and the movement's custom Skydiving mode (SetMovementMode(MOVE_Custom, 4)), and the teleport sets
        // Falling, either of which would take a pawn held first out of the stasis's MOVE_None, and it fell through the
        // countdown. Held last, the stasis (AFortPlayerPawn::SetStasisMode 0x1389830, NoMovementOrFalling: the
        // controller's move input ignored, StopMovementImmediately, DisableMovement) stops it where it is, and its
        // bIsSkydiving keeps the skydive pose. HandleStateChangedForWarmup puts it back into the skydive's movement as
        // the warmup's end releases it.
        const bool bHold = bHoldInStasis;
        if (bHold && !bSkydive)
        {
            PutPlayerIntoStasis(Pawn);
        }
        // 7.40+ with OnPawnTeleportedForMinigame (#542): the start's reset comes as the player is sent, before the arrival,
        // where the game's devices give a game's starting items (the Game Starting Inventory's InitialInventorySetup:
        // its TryGiveAllItemsToPlayer clears the player's droppable items itself, then gives its own). Reset at
        // InProgress instead, after the warmup's arrival, those items went. Core's: Epic's ClearPlayerInventories has
        // no caller left (7.10 BindWorld above), so its moment is Core's choice.
        AFortPlayerControllerAthena* AthenaController = bClientAcknowledged && Member_OnPawnTeleportedForMinigame.IsAvailable()
            ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller)) : nullptr;
        if (AthenaController && ClearPlayerInventoriesFunction)
        {
            ClearPlayerInventory(AthenaController);
            PlayersResetForStart.Add({ this, AthenaController });
        }
        // 7.40: held where they stand through the travel screen (a skydiver is held as it arrives, DelayedTeleportPlayer).
        if (bClientAcknowledged && StartTeleportForMinigameStart(this, Controller, Pawn, Location, Rotation, !bSkydive))
        {
            ++Travelling;
            Held += bHold && !bSkydive ? 1 : 0;
            continue;
        }
        AActor* PawnActor = reinterpret_cast<AActor*>(Pawn);
        if (!PawnActor->TeleportTo(Location, Rotation))
        {
            Held += bHold && !bSkydive ? 1 : 0;
            continue;
        }
        ++Moved;
        ApplyStartingHealthAndShield(this, Controller);
        // The game's rotation is the respawn's (7.30's volume manager hands it to the respawn with the location), and a
        // respawned player looks that way: AGameModeBase::FinishRestartPlayer sets the controller's rotation (without
        // roll) and sends the client ClientSetRotation(rotation, true). A player pawn turns with its controller's
        // rotation, so the teleport's alone would last until the client's next move.
        if (bRotationFromSpawn)
        {
            Controller->SetControlRotation(FRotator(Rotation.Pitch, Rotation.Yaw, 0.0f));
            Controller->ClientSetRotation(Rotation, true);
        }
        if (bSkydive)
        {
            AthenaPawn->BeginSkydiving(false);
            ++Skydiving;
            if (bHold)
            {
                PutPlayerIntoStasis(Pawn);
            }
        }
        Held += bHold ? 1 : 0;
        FinishPlayerTeleportedForMinigameStart(Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Pawn)));
    }
    if (Travelling > 0)
    {
        UE_LOG(LogMinigame, Log, TEXT("Minigame: %s sends %d of its %d players to their respawn place for its warmup through the travel screen (MinigameStart)%s, %d held where they stand meanwhile"),
            *GetName(), Travelling, Players.Num(), *(Moved ? FString::Printf(L"; %d moved at once", Moved) : FString()), Held);
        return;
    }
    UE_LOG(LogMinigame, Log, TEXT("Minigame: %s respawns %d of its %d players for its warmup at their respawn place%s, %d held there until it ends"), *GetName(), Moved, Players.Num(),
        *(Skydiving ? FString::Printf(L", %d of them skydiving", Skydiving) : FString()), Held);
    if (Healed > 0)
    {
        UE_LOG(LogMinigame, Log, TEXT("Minigame: %s restores %d of its %d players to full health for the start or the trip back"), *GetName(), Healed, Players.Num());
    }
#endif
}

// 7.40's (CL-5046157) start of a game: the game's player teleport waits for the client (AFortMinigame::
// DelayedTeleportPlayer, 0x11D0790, on FMinigamePlayer's timer: bServerIsReady, then again until bClientIsReady)
// after the respawn preparation with RespawnCameraData's MinigameStart row and ClientMinigameStartedText, and the
// game's OnClientFinishTeleportingForMinigame or ClearTeleportForMinigame ends it.
static bool UsesClientAcknowledgedTeleport()
{
    // 7.40's shape: no RespawnMinigamePlayers (7.10 to 7.30 have it, a stripped UFunction, and keep the move at once), and
    // the two ends of the client-acknowledged teleport. Checked against 7.40 (CL-5046157) only: a later build's warmup has
    // to be read again at its bring-up.
    return AFortMinigame::StaticClass() && !AFortMinigame::FindStaticFunction_RespawnMinigamePlayers() && AFortMinigame::FindStaticFunction_OnClientFinishTeleportingForMinigame() && AFortMinigame::FindStaticFunction_ClearTeleportForMinigame();
}

AFortPlayerState* AFortMinigame::PlayerStateOf(const FMinigamePlayer& Entry) const
{
    if (FMinigamePlayer::HasPlayerState())
    {
        return static_cast<AFortPlayerState*>(Entry.PlayerState);
    }
    UWorld* World = FMinigamePlayer::HasUniquePlayerId() ? GetWorld() : nullptr;
    AGameStateBase* GameState = World ? static_cast<AGameStateBase*>(World->GetGameState()) : nullptr;
    const FUniqueNetIdRepl& EntryId = Entry.UniquePlayerId;
    if (!GameState || !EntryId.IsValid())
    {
        return nullptr;
    }
    const FString Id = EntryId.ToString();
    for (APlayerState* Candidate : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        const FUniqueNetIdRepl& CandidateId = Candidate ? static_cast<const FUniqueNetIdRepl&>(Candidate->UniqueId) : EntryId;
        if (Candidate && CandidateId.IsValid() && CandidateId.ToString().Equals(Id))
        {
            return Cast<AFortPlayerState>(reinterpret_cast<UObject*>(Candidate));
        }
    }
    return nullptr;
}

// The player's entry in PlayerArray (as 7.40's own lookups find it, 0x11CE480), or null.
static FMinigamePlayer* FindMinigamePlayer(AFortMinigame* Minigame, const AFortPlayerState* PlayerState)
{
    if (!PlayerState || !AFortMinigame::HasPlayerArray() || !FMinigamePlayer::HasTeleportingOrRespawning() || !FMinigamePlayer::StaticStruct())
    {
        return nullptr;
    }
    FMinigamePlayers& Array = Minigame->PlayerArray;
    TStructArray<FMinigamePlayer>& Entries = Array.Players;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        if (Minigame->PlayerStateOf(Entries[Index]) == PlayerState)
        {
            return &Entries[Index];
        }
    }
    return nullptr;
}

void AFortMinigame::OnClientFinishTeleportingForMinigame(AFortPlayerPawn* InPawn)
{
    Reflection::FParams Params(FindStaticFunction_OnClientFinishTeleportingForMinigame(), true);
    if (Params.Set(L"InPawn", InPawn))
    {
        Params.Call(this);
    }
}

void AFortMinigame::ToggleAutoRestartMinigame()
{
    Reflection::FParams Params(FindStaticFunction_ToggleAutoRestartMinigame(), true);
    Params.Call(this);
}

void AFortMinigame::ClearTeleportForMinigame(AFortPlayerPawn* InPawn)
{
    Reflection::FParams Params(FindStaticFunction_ClearTeleportForMinigame(), true);
    if (Params.Set(L"InPawn", InPawn))
    {
        Params.Call(this);
    }
}

// RespawnMinigamePlayers' move of one player on 7.40, through the travel screen. False where nothing was sent (the
// build or the controller lacks the respawn preparation): the caller moves the pawn at once.
static bool StartTeleportForMinigameStart(AFortMinigame* Minigame, AController* Controller, APawn* Pawn, const FVector& Location, const FRotator& Rotation, bool bRespawningOnGround)
{
#if WITH_SERVER_CODE
    // 7.40's warmup (0x11EE110) for a Respawn game keeps only `FName(L"MinigameStart")` of its per-player step
    // (0x11EE17F-0x11EE193: the FName, then straight to the warmup's timer); a player joining a game in progress gets the
    // same name with ClientMinigameStartedText (AddMinigamePlayer, 0x11C8C58), then the game's DelayedTeleportPlayer timer.
    // MinigameStart is RespawnCameraData's row for it (FadeOutTime 0.001, WaitTime 1.75, SafetyTime 5), the respawn
    // preparation's InRespawnCameraBehavior: the server stores the destination in RespawnData and sends
    // ClientStartRespawnPreparation with the row and the text; the client blacks out, streams the place in and answers
    // ServerClientIsReadyToRespawn (bClientIsReady, 0xDA6F40); DelayedTeleportPlayer sets bServerIsReady and waits for the
    // client (0x11D0790). Core's StartDelayedTeleport and FinishDelayedTeleportWhenReady are that preparation and that wait
    // (as #497's rift travel has them). The player is marked teleporting meanwhile (FMinigamePlayer::
    // bIsTeleportingOrRespawningForGameplay, which the game's own teleport ends clear).
    AFortPlayerControllerAthena* AthenaController = Controller ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller)) : nullptr;
    if (!AthenaController || !Pawn || !AFortPlayerControllerAthena::HasDelayedTeleport())
    {
        return false;
    }
    APlayerState* PlayerState = static_cast<APlayerState*>(Controller->PlayerState);
    // A trip already under way (a rift's) is left to finish, as the trip back to the hub leaves one.
    if (AthenaController->IsDelayedTeleporting())
    {
        UE_LOG(LogMinigame, Log, TEXT("Minigame: %s's player %s is travelling already; their trip is left to finish"), *Minigame->GetName(),
            *(PlayerState ? PlayerState->GetPlayerName() : FString(L"?")));
        return true;
    }
    FMinigamePlayer* Entry = FindMinigamePlayer(Minigame, reinterpret_cast<AFortPlayerState*>(PlayerState));
    if (Entry)
    {
        Entry->bIsTeleportingOrRespawningForGameplay = true;
    }
    const FText* Text = AFortMinigame::HasClientMinigameStartedText() ? &Minigame->GetMember_ClientMinigameStartedText() : nullptr;
    // 8.20 names the row in the game (MinigameStartCameraBehavior; WaitingForCameras waits on the same row's time).
    const FName CameraName = AFortMinigame::HasMinigameStartCameraBehavior() ? static_cast<FName>(Minigame->MinigameStartCameraBehavior) : FName();
    const FString Camera = CameraName.IsNone() ? FString(L"MinigameStart") : CameraName.ToString();
    if (!AthenaController->StartDelayedTeleport(Location, Rotation, *Camera, Text))
    {
        if (Entry)
        {
            Entry->bIsTeleportingOrRespawningForGameplay = false;
        }
        return false;
    }
    const TWeakObjectPtr<AFortMinigame> WeakThis(Minigame);
    AthenaController->FinishDelayedTeleportWhenReady([WeakThis, bRespawningOnGround](AFortPlayerControllerAthena* ReadyController, const FVector& ReadyLocation, const FRotator& ReadyRotation)
    {
        if (AFortMinigame* Minigame = WeakThis.Get())
        {
            Minigame->DelayedTeleportPlayer(ReadyController, ReadyLocation, ReadyRotation, bRespawningOnGround);
        }
    });
    return true;
#else
    return false;
#endif
}

void AFortMinigame::DelayedTeleportPlayer(AFortPlayerControllerAthena* PlayerController, const FVector& Location, const FRotator& Rotation, bool bRespawningOnGround)
{
#if WITH_SERVER_CODE
    // Both sides are ready (7.40 0x11D0790 returns at 0x11D0974 with nothing more: the move and the end of the teleport are
    // stripped). Which of the game's two ends goes with which arrival isn't in the image (their binders are stripped);
    // Core's reading: OnClientFinishTeleportingForMinigame starts a skydive unconditionally (0x11E1B10, BeginSkydiving
    // 0x13C1DD0 with bFromBus false), so it is the air's, and ClearTeleportForMinigame, which only clears the player's
    // teleport, the ground's.
    APawn* Pawn = PlayerController && Role == ROLE_Authority ? PlayerController->GetPawn() : nullptr;
    AFortPlayerPawn* PlayerPawn = Pawn ? Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Pawn)) : nullptr;
    if (!PlayerPawn)
    {
        APlayerState* PlayerState = PlayerController ? static_cast<APlayerState*>(reinterpret_cast<AController*>(PlayerController)->PlayerState) : nullptr;
        if (FMinigamePlayer* Entry = FindMinigamePlayer(this, reinterpret_cast<AFortPlayerState*>(PlayerState)))
        {
            Entry->bIsTeleportingOrRespawningForGameplay = false;
        }
        if (EFortMinigameState::HasTransitioning())
        {
            AdvanceTransitionNextTick(this);
        }
        return;
    }
    const bool bMoved = reinterpret_cast<AActor*>(Pawn)->TeleportTo(Location, Rotation);
    const bool bSkydive = bMoved && !bRespawningOnGround;
    if (bMoved)
    {
        ApplyStartingHealthAndShield(this, reinterpret_cast<AController*>(PlayerController));
    }
    if (EFortMinigameState::HasTransitioning())
    {
        // 8.20's OnClientFinishTeleportingForMinigame (0x1334160) is the end for both: it looks for the floor under the
        // pawn and skydives it when there is none, clears the player's teleport, resets their DeathInfo, holds them in
        // stasis before InProgress, and broadcasts OnPawnTeleportedForMinigame. 11.11's (CL-10082788 0x18BF9D0) looks for no
        // floor: it skydives the pawn while the controller's bNextRespawnInAir is set and has it walk otherwise, so a start in the
        // sky stood there and then fell. The stasis' end skydives a skydiver again itself (0x1AF7F30).
        if (bMoved)
        {
            if (AFortPlayerControllerAthena::HasNextRespawnInAir())
            {
                PlayerController->bNextRespawnInAir = bSkydive;
            }
            OnClientFinishTeleportingForMinigame(PlayerPawn);
        }
        else
        {
            ClearTeleportForMinigame(PlayerPawn);
        }
        APlayerState* ArrivedState = static_cast<APlayerState*>(reinterpret_cast<AController*>(PlayerController)->PlayerState);
        UE_LOG(LogMinigame, Log, TEXT("Minigame: %s's player %s %s their start (%.0f, %.0f, %.0f)%s"), *GetName(), *(ArrivedState ? ArrivedState->GetPlayerName() : FString(L"?")),
            bMoved ? L"arrives at" : L"couldn't be moved to", Location.X, Location.Y, Location.Z, bSkydive ? L", in the air" : L"");
        AdvanceTransitionNextTick(this);
        return;
    }
    if (bSkydive)
    {
        OnClientFinishTeleportingForMinigame(PlayerPawn);
    }
    else
    {
        ClearTeleportForMinigame(PlayerPawn);
        // Core's: the ground's end tells the game the player is there too, as OnClientFinishTeleportingForMinigame does
        // for the air (its last step, OnPawnTeleportedForMinigame with the pawn), without the skydive. The game's own
        // devices need it for a game that starts on the spawn pads: the Game Starting Inventory gives its items from it
        // (InitialInventorySetup, which checks IsInProgress: Warmup or InProgress, 8.00 0x17A8945), and ClearTeleport
        // broadcasts nothing (#542).
        if (bMoved && Member_OnPawnTeleportedForMinigame.IsAvailable())
        {
            AFortPlayerPawn* TeleportedPawn = PlayerPawn;
            OnPawnTeleportedForMinigame.ProcessMulticastDelegate(&TeleportedPawn);
        }
    }
    // A skydiver is held in the sky for the rest of the warmup (#502), after its skydive starts. 7.40's
    // PutPlayerIntoStasis (0x11E4610) has no Warmup check of its own (7.20's had one), and the warmup's end releases only
    // the pawns already held (RemovePlayersFromStasis, 0x11E6460), so an arrival after the warmup isn't held.
    const bool bWarmup = Member_CurrentState.IsAvailable() && CurrentState == EFortMinigameState::GetWarmup();
    const bool bHeld = bSkydive && bWarmup && FindStaticFunction_PutPlayerIntoStasis();
    if (bHeld)
    {
        PutPlayerIntoStasis(Pawn);
    }
    APlayerState* PlayerState = static_cast<APlayerState*>(reinterpret_cast<AController*>(PlayerController)->PlayerState);
    UE_LOG(LogMinigame, Log, TEXT("Minigame: %s's player %s %s their start (%.0f, %.0f, %.0f)%s"), *GetName(), *(PlayerState ? PlayerState->GetPlayerName() : FString(L"?")),
        bMoved ? L"arrives at" : L"couldn't be moved to", Location.X, Location.Y, Location.Z,
        bSkydive ? (bHeld ? L", skydiving, held there until the warmup ends" : L", skydiving") : L"");
#endif
}

void AFortMinigame::HandleStateChangedForWarmup(uint8_t NewState)
{
#if WITH_SERVER_CODE
    // SetMinigameState broadcasts the new state as it sets it, before StartMinigame's warmup step.
    if (Role != ROLE_Authority || WarmupType != EFortMinigameWarmupType::GetRespawn())
    {
        return;
    }
    if (NewState == EFortMinigameState::GetWarmup())
    {
        // 7.40: the warmup's Respawn step comes after its SetMinigameState returns (0x11EE153, then 0x11EE158), and that
        // runs the island Blueprint's HandleMinigameWarmup after this broadcast (OnRep_CurrentState 0x11E27C0: the
        // broadcast at 0x11E2953, HandleMinigameWarmup at 0x11E299D), whose AssignTeams sets each player's team that
        // DetermineSpawnLocation's start pads are chosen by. The engine's next tick is after both.
        UWorld* World = UsesClientAcknowledgedTeleport() ? GetWorld() : nullptr;
        if (World)
        {
            const TWeakObjectPtr<AFortMinigame> WeakThis(this);
            World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis]()
            {
                AFortMinigame* Minigame = WeakThis.Get();
                if (Minigame && (!Member_CurrentState.IsAvailable() || Minigame->CurrentState == EFortMinigameState::GetWarmup()))
                {
                    Minigame->RespawnMinigamePlayers();
                }
            }));
            return;
        }
        RespawnMinigamePlayers();
    }
    // 7.20 and 7.30's DetermineSpawnLocation and 7.40's also send a game on start pads to the air for a player it finds
    // no pad for, so every Respawn game is checked; ResumeSkydivingAfterWarmup touches only a skydiver the release left
    // walking.
    else if (NewState == EFortMinigameState::GetInProgress())
    {
        ResumeSkydivingAfterWarmup(this);
    }
#endif
}

// Core's (#502): the players a Respawn warmup held in the sky skydive again once the warmup's end releases them
// (its SetStasisMode(None) leaves them walking on air). Epic's place, the island Blueprint's
// OnPlayerTeleportedForMinigameStart with bWantsToSkydive, went with the stripped RespawnMinigamePlayers' caller.
static void ResumeSkydivingAfterWarmup(AFortMinigame* Minigame)
{
#if WITH_SERVER_CODE
    // The warmup's end (7.20 0x1181770) takes its pawns out of stasis (RemovePlayersFromStasis 0x11947E0:
    // SetStasisMode(None), whose way out of NoMovementOrFalling is the movement's SetMovementMode(MOVE_Walking), vtable
    // +0x568, the slot execSetMovementMode calls) and then runs StartMinigame, whose SetMinigameState(InProgress)
    // broadcasts here in the same frame. A player held in the sky (#502) still has bIsSkydiving but now walks on air,
    // and would drop out of the skydive. Epic's place for a player's skydive at a game's start is the island
    // Blueprint's OnPlayerTeleportedForMinigameStart (Minigame_PlayerCreated: BeginSkydiving(false) when
    // bTeleportedToSky), which FinishPlayerTeleportedForMinigameStart (7.20 0x1182B40) fires with the player's
    // FMinigamePlayer::bWantsToSkydive; its caller went with the stripped RespawnMinigamePlayers. So each such pawn starts
    // its skydive again here (BeginSkydiving: the custom Skydiving movement), and falls from where it was held.
    if (Minigame->Role != ROLE_Authority || !AFortPlayerPawnAthena::HasIsSkydiving() || !Finder::ResolveBotSkydiveLive(AFortPlayerPawnAthena::IsSkydivingOffset()))
    {
        return;
    }
    constexpr uint8_t MOVE_Custom = 6;
    int32_t Resumed = 0;
    const TArray<AFortPlayerState*> Players = Minigame->GetParticipatingPlayers();
    for (AFortPlayerState* PlayerState : Players)
    {
        AActor* Owner = PlayerState ? reinterpret_cast<AActor*>(PlayerState)->GetOwner() : nullptr;
        AController* Controller = Owner ? Cast<AController>(reinterpret_cast<UObject*>(Owner)) : nullptr;
        APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
        AFortPlayerPawnAthena* AthenaPawn = Pawn ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(Pawn)) : nullptr;
        UCharacterMovementComponent* Movement = AthenaPawn ? static_cast<ACharacter*>(Pawn)->CharacterMovement : nullptr;
        if (AthenaPawn && AthenaPawn->bIsSkydiving && Movement && Movement->MovementMode != MOVE_Custom)
        {
            AthenaPawn->BeginSkydiving(false);
            ++Resumed;
        }
    }
    if (Resumed > 0)
    {
        UE_LOG(LogMinigame, Log, TEXT("Minigame: %s starts, and %d of its players held in the sky skydive from there"), *Minigame->GetName(), Resumed);
    }
#endif
}

void AFortMinigame::HandleVolumeStateChangedForReset(uint8_t NewState, AFortVolume* ChangedVolume)
{
#if WITH_SERVER_CODE
    // Ready is the end of PostGameReset's restore (AFortVolumeManager::MinigameExitReadOnlyForVolume, 8.00 0xEFB180: its
    // last step sets the volume Ready), the moment the game's own OnVolumeStateChanged, which PostGameReset binds to the
    // volume, unbinds itself. 7.40's game is in PreGame by then (its PostGameReset set it before the restore).
    if (Role != ROLE_Authority || NewState != EVolumeState::Ready || !ChangedVolume || static_cast<AFortVolume*>(Volume) != ChangedVolume)
    {
        return;
    }
    // The client's play mode (12.30 CL-12624643 RVA 0x1FBF730: a state outside MinigameEditModeStates, or the volume
    // ReadOnly) is worked out only on OnRep_CurrentState, OnRep_Volume and a volume enter, never on the volume's own
    // OnRep_VolumeState (RVA 0x1BC9750, which only broadcasts the volume's native state delegate). If
    // PreGame reaches the client before the volume's Ready, the client stays in play mode and Creative_VisibleInGame
    // devices stay hidden until a rejoin (#1124). So the volume's Ready goes out first and PreGame follows a tick
    // later; 21.40's AFortMinigame::PostGameReset also finishes in a lambda (__l53), not inline.
    reinterpret_cast<AActor*>(ChangedVolume)->ForceNetUpdate();
    UWorld* const World = GetWorld();
    if (!World)
    {
        return;
    }
    const TWeakObjectPtr<AFortMinigame> WeakThis(this);
    const TWeakObjectPtr<AFortVolume> WeakVolume(ChangedVolume);
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis, WeakVolume]()
    {
        AFortMinigame* const Minigame = WeakThis.Get();
        AFortVolume* const ReadyVolume = WeakVolume.Get();
        if (Minigame && ReadyVolume && static_cast<AFortVolume*>(Minigame->Volume) == ReadyVolume && ReadyVolume->VolumeState == EVolumeState::Ready)
        {
            FinishPostGameReset(Minigame);
        }
    }));
#endif
}

static void FinishPostGameReset(AFortMinigame* Minigame)
{
#if WITH_SERVER_CODE
    const uint8_t State = Minigame->CurrentState;
    // 8.20: the game's own AdvanceState takes PostGameReset to PreGame, whose SetMinigameState starts a pending or auto
    // restart itself (0x1341C80).
    if (EFortMinigameState::HasTransitioning())
    {
        if (State == EFortMinigameState::GetPostGameReset())
        {
            UE_LOG(LogMinigame, Log, TEXT("Minigame: %s's island is reset after its game, and the game goes back to PreGame"), *Minigame->GetName());
            Minigame->AdvanceState();
        }
        return;
    }
    const bool bWasPostGame = State == EFortMinigameState::GetPostGameEnd() || State == EFortMinigameState::GetPostGameAbandon();
    if (bWasPostGame)
    {
        Minigame->CurrentState = EFortMinigameState::GetPreGame();
        Reflection::FParams(AFortMinigame::FindStaticFunction_OnRep_CurrentState(), true).Call(Minigame);
        UE_LOG(LogMinigame, Log, TEXT("Minigame: %s's island is reset after its game, and the game is back in PreGame"), *Minigame->GetName());
    }
    // The restart only goes with the PreGame step Core restores (8.00): 7.40's own PostGameReset sets PreGame and reads
    // neither flag, so a 7.40 game is left as Epic's 7.40 leaves it.
    if (!bWasPostGame || PendingRestartOffset < 0)
    {
        return;
    }
    bool& bPendingRestart = *reinterpret_cast<bool*>(reinterpret_cast<uint8_t*>(Minigame) + PendingRestartOffset);
    const bool bAutoRestart = *(reinterpret_cast<const uint8_t*>(Minigame) + PendingRestartOffset + 1) != 0;
    const bool bRequested = bPendingRestart;
    if (!bRequested && !bAutoRestart)
    {
        return;
    }
    bPendingRestart = false;
    AFortPlayerState* Starter = Minigame->MinigameStarter;
    AActor* Owner = Starter ? reinterpret_cast<AActor*>(Starter)->GetOwner() : nullptr;
    AFortPlayerControllerAthena* StarterController = Owner ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Owner)) : nullptr;
    Reflection::FParams Params(AFortMinigame::FindStaticFunction_StartMinigame(), true);
    if (!Params.Has(L"InstigatorPC") || Params.Set(L"InstigatorPC", reinterpret_cast<UObject*>(StarterController)))
    {
        Params.Call(Minigame);
    }
    UE_LOG(LogMinigame, Log, TEXT("Minigame: %s starts again (%s), for %s"), *Minigame->GetName(), bRequested ? L"its pending restart" : L"auto restart",
        *(Starter ? reinterpret_cast<APlayerState*>(Starter)->GetPlayerName() : FString(L"nobody")));
#endif
}

DEFINE_FUNCTION(AFortMinigame::execHandleVolumeStateChangedForReset)
{
    P_GET_PROPERTY(UByteProperty, Z_Param_NewState);
    P_GET_OBJECT(AFortVolume, Z_Param_ChangedVolume);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMinigame*>(Context)->HandleVolumeStateChangedForReset(Z_Param_NewState, Z_Param_ChangedVolume);
    P_NATIVE_END;
}

// 8.20+: a restart (Restart Game, the scoreboard's Play Again, an auto restart, the next round) starts the game
// again from PreGame, which sets bIsRestarting.
static bool IsRestartPending(AFortMinigame* Minigame)
{
    if (PendingRestartOffset < 0)
    {
        return false;
    }
    const uint8_t* const Flags = reinterpret_cast<const uint8_t*>(Minigame) + PendingRestartOffset;
    return Flags[0] != 0 || Flags[1] != 0;
}

static bool IsRestarting(AFortMinigame* Minigame)
{
    // Written by SetMinigameState: set on PreGame's restart, cleared on InProgress (8.20 0x1341CAC/0x1341FC5, 8.30 0x1401983, 8.40
    // 0x141F8E3/0x141FBD9). Setup reads it to go to Transitioning even when every player starts where they stand.
    return PendingRestartOffset >= 0 && EFortMinigameState::HasTransitioning() && *(reinterpret_cast<const uint8_t*>(Minigame) + PendingRestartOffset + 2) != 0;
}

bool AFortMinigame::IsCuratedHub() const
{
    AFortVolume* GameVolume = Volume;
    const UFortLevelSaveComponent* LevelSave = GameVolume ? UFortLevelSaveComponent::GetForVolume(reinterpret_cast<AActor*>(GameVolume)) : nullptr;
    return LevelSave && LevelSave->bCuratedHub;
}

void AFortMinigame::AdvanceState()
{
    Reflection::FParams(FindStaticFunction_AdvanceState(), true).Call(this);
}

uint8_t AFortMinigame::GetSpawnLocationSetting(const AFortPlayerState* PlayerState)
{
    Reflection::FParams Params(FindStaticFunction_GetSpawnLocationSetting(), true);
    const uint8_t* Setting = Params.Set(L"PlayerState", reinterpret_cast<UObject*>(const_cast<AFortPlayerState*>(PlayerState))) && Params.Call(this) ? Params.Get<uint8_t>(L"ReturnValue") : nullptr;
    return Setting ? *Setting : static_cast<uint8_t>(SpawnLocationSetting);
}

// Back in the match before the restart. A player who spent the game dead, out of its spawns (#886) or switched to
// spectating (#583), was taken out of AlivePlayers when their pawn went: AFortPlayerControllerAthena::PawnPendingDestroy
// (11.10 CL-9901083 0x1389000) removes a still-marked-alive player whom the game mode's IsRespawningAllowed refuses
// (#952). Nothing in the build adds them back for a minigame: AddToAlivePlayers (0x12EDB10) is called only by
// HandleStartingNewPlayer, PostTeamChange (when the team changes, which the reset's same team doesn't) and the Reboot
// Van's delegate. Left out, they stayed out of PlayersLeft, TeamsLeft and TeamXPlayersLeft (the client's dead HUD and
// spectating menu after Return to Island) and their later deaths skipped the death handler. Best guess at Epic's
// place: the stripped post-game reset, as Core's Reboot Van reconstruction does after its restart.
static void RestartPlayerInMatch(AFortGameModeAthena* GameMode, AFortPlayerControllerAthena* Controller)
{
    if (!Controller->bMarkedAlive && Finder::ResolveAddToAlivePlayersLive())
    {
        Natives::AFortGameModeAthena_AddToAlivePlayers(GameMode, Controller);
        UE_LOG(LogMinigame, Log, TEXT("Minigame: %s is back among the alive players (%s) before the restart"), *Controller->GetName(),
            Controller->bMarkedAlive ? L"added" : L"not added: no team");
    }
    GameMode->RestartPlayer(reinterpret_cast<AController*>(Controller));
    // A respawn during the game goes through AFortPlayerControllerAthena::RespawnPlayerAfterDeath, which zeroes the
    // player state's DeathInfo after its ServerRestartPlayer (12.00 CL-11556442 0x184BF20's tail, as 4.2's 0xA57AD0).
    // The restart here doesn't, so the last death's bInitialized stayed set: the HUD's own entry and the squad's
    // draw the player dead while it holds (12.00 UAthenaPlayerInfoBase's Image_DeadIndicator and dead name
    // colour, from AFortPlayerStateAthena's DeathInfo.bInitialized && !bDBNO, vtable +0x840), after the reset (#1025).
    AFortPlayerStateAthena* const AthenaState = Controller->GetPawn() && AFortPlayerStateAthena::HasEliminator() && FDeathInfo::HasInitialized()
        ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<AController*>(Controller)->PlayerState)))
        : nullptr;
    if (AthenaState && AthenaState->DeathInfo.bInitialized)
    {
        AthenaState->ClearDeathInfo();
    }
}

// Each spectator back among the game's players (RemoveMinigamePlayer, then AddMinigamePlayer, which adds to
// PlayerArray once the game is post-game) with a pawn again (the game mode's RestartPlayer). How many came back.
static int32_t ReturnSpectatorsToGame(AFortMinigame* Minigame)
{
#if WITH_SERVER_CODE
    UFunction* const AddFunction = AFortMinigame::FindStaticFunction_AddMinigamePlayer();
    UFunction* const RemoveFunction = AFortMinigame::FindStaticFunction_RemoveMinigamePlayer();
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(Minigame);
    if (!AFortMinigame::HasSpectatingPlayerArray() || !FMinigamePlayer::HasResetData() || !AddFunction || !RemoveFunction || !GameMode)
    {
        return 0;
    }
    // 10.20+ (EJoinInProgress::JoinOnNextRound; read on 10.40 0x1745390 and 11.20 0x1987000): a restart's PreGame adds the
    // spectators back itself, when the island's Join in Progress is "Spawn On Next Round" or a new game begins
    // (CurrentRound 1), and keeps them spectating through the rounds otherwise. Only a game that ends without a restart
    // is left to this.
    static const bool bGameReturnsSpectators = EJoinInProgress::HasJoinOnNextRound();
    if (bGameReturnsSpectators && IsRestartPending(Minigame))
    {
        return 0;
    }
    // Copied first: RemoveMinigamePlayer changes the list. From 8.30 an entry keeps the player's UniquePlayerId, not the
    // player state (PlayerStateOf), so 8.30 to 11.20 never found a spectator here and kept them spectating for good.
    TArray<AFortPlayerState*> Spectators;
    TStructArray<FMinigamePlayer>& Entries = Minigame->SpectatingPlayerArray.Players;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        if (AFortPlayerState* PlayerState = Minigame->PlayerStateOf(Entries[Index]))
        {
            Spectators.Add(PlayerState);
        }
    }
    int32_t Returned = 0;
    for (AFortPlayerState* PlayerState : Spectators)
    {
        Reflection::FParams Remove(RemoveFunction, true);
        Reflection::FParams Add(AddFunction, true);
        if (!Remove.Set(L"PlayerState", reinterpret_cast<UObject*>(PlayerState)) || !Remove.Call(Minigame) || !Add.Set(L"PlayerState", reinterpret_cast<UObject*>(PlayerState))
            || !Add.Call(Minigame))
        {
            continue;
        }
        AActor* Owner = reinterpret_cast<AActor*>(PlayerState)->GetOwner();
        AFortPlayerControllerAthena* Controller = Owner ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Owner)) : nullptr;
        if (!Controller)
        {
            continue;
        }
        // The pawn the game killed for the spectating is gone, and nothing respawned them during the game (the Creative
        // mutator's IsRespawningAllowed says no to a player outside PlayerArray while it is in progress).
        if (!Controller->GetPawn())
        {
            RestartPlayerInMatch(GameMode, Controller);
        }
        ++Returned;
    }
    return Returned;
#else
    return 0;
#endif
}

bool AFortMinigame::SetTeamForPlayer(AFortPlayerState* PlayerState, uint8_t NewTeam)
{
    Reflection::FParams Params(FindStaticFunction_SetTeamForPlayer(), true);
    if (!Params.Set(L"PlayerState", reinterpret_cast<UObject*>(PlayerState)) || !Params.Set(L"NewTeam", NewTeam) || !Params.Call(this))
    {
        return false;
    }
    const bool* ReturnValue = Params.Get<bool>(L"ReturnValue");
    return ReturnValue && *ReturnValue;
}

// 11.20 (CL-10297577): the state delegates, the minigame's and its devices', pass the minigame before the state.
static bool StateChangedPassesMinigame()
{
    static const bool bPasses = []()
    {
        const UProperty* const Property = AFortMinigame::StaticClass()->FindPropertyByName(FName(L"StateChangedDelegate"));
        const UStruct* const Signature = Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UMulticastDelegateProperty)
            ? static_cast<const UFunction*>(static_cast<const UMulticastDelegateProperty*>(Property)->SignatureFunction) : nullptr;
        return Signature && Signature->FindPropertyByName(FName(L"Minigame", FNAME_Find));
    }();
    return bPasses;
}

void AFortMinigame::HandleStateChangedForTransition(uint8_t NewState)
{
#if WITH_SERVER_CODE
    // OnRep_CurrentState (0x13351B0) broadcasts the new state from SetMinigameState, before the state's own case.
    if (Role != ROLE_Authority)
    {
        return;
    }
    HandleStateChangedForClassSlots(this, NewState);
    if (NewState == EFortMinigameState::GetSetup())
    {
        ApplyJoinInProgressSetting(this);
        // Core's moment for ClearPlayerInventory at a game's start: Setup comes before anyone is sent to their start,
        // where the Game Starting Inventory gives its items (OnPawnTeleportedForMinigame). The stripped caller is gone.
        // A later round of the same game: PostGameReset already reset its players as the round's Round Settings say.
        if (IsBetweenRounds())
        {
            UE_LOG(LogMinigame, Log, TEXT("Minigame: %s sets up round %d; its players keep what the last round's reset left them"), *GetName(), static_cast<int32_t>(CurrentRound));
            return;
        }
        int32_t Reset = 0;
        for (AFortPlayerState* PlayerState : GetParticipatingPlayers())
        {
            AActor* Owner = PlayerState ? reinterpret_cast<AActor*>(PlayerState)->GetOwner() : nullptr;
            if (AFortPlayerControllerAthena* Controller = Owner ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Owner)) : nullptr)
            {
                ClearPlayerInventory(Controller);
                ++Reset;
            }
        }
        UE_LOG(LogMinigame, Log, TEXT("Minigame: %s sets up its game and resets the inventories of %d players"), *GetName(), Reset);
    }
    else if (NewState == EFortMinigameState::GetTransitioning())
    {
        TransitionPlayersToMinigameStart(this);
    }
    else if (NewState == EFortMinigameState::GetPostGameReset())
    {
        PostGameResetPlayers();
        // PostGameReset starts the island's restore before it sets this state; one that is done already broadcast its
        // Ready before the game could hear it.
        AFortVolume* GameVolume = Volume;
        if (GameVolume && GameVolume->VolumeState == EVolumeState::Ready)
        {
            if (UWorld* World = GetWorld())
            {
                const TWeakObjectPtr<AFortMinigame> WeakThis(this);
                World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis]()
                {
                    AFortMinigame* Minigame = WeakThis.Get();
                    if (Minigame && Minigame->CurrentState == EFortMinigameState::GetPostGameReset())
                    {
                        UE_LOG(LogMinigame, Log, TEXT("Minigame: %s's island was reset already, and the game goes back to PreGame"), *Minigame->GetName());
                        Minigame->AdvanceState();
                    }
                }));
            }
        }
    }
#endif
}

DEFINE_FUNCTION(AFortMinigame::execHandleStateChangedForTransition)
{
    if (StateChangedPassesMinigame())
    {
        P_GET_OBJECT(AFortMinigame, Z_Param_Minigame);
    }
    P_GET_PROPERTY(UByteProperty, Z_Param_NewState);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMinigame*>(Context)->HandleStateChangedForTransition(Z_Param_NewState);
    P_NATIVE_END;
}

// Core's name (21.40 names none) for Transitioning's stripped case: each player not starting where they stand goes
// to the start DetermineSpawnLocation picks, through the travel screen (MinigameStartCameraBehavior,
// ClientMinigameStartedText); once none is still teleporting, AdvanceState (WaitingForCameras).
static void TransitionPlayersToMinigameStart(AFortMinigame* Minigame)
{
#if WITH_SERVER_CODE
    // The players Setup sent here are those whose spawn setting isn't CurrentLocation (Setup's own test in SetMinigameState;
    // with all of them on CurrentLocation it goes straight to Warmup). Each is marked teleporting while the client streams the
    // start in (FMinigamePlayer::bIsTeleportingOrRespawningForGameplay, which OnClientFinishTeleportingForMinigame clears),
    // the way AddMinigamePlayer sends a player who joins in progress (DelayedTeleportPlayer, 0x1321C30, whose move is
    // stripped too). A restart sends everyone (#607): Setup goes to Transitioning on bIsRestarting even when all start
    // where they stand, and DetermineSpawnLocation answers CurrentLocation with the pawn's own place (8.40 0x13FC0D0).
    // The arrival is where the start's stasis and the Game Starting Inventory's items come from.
    // The hub's own game (#868, 11.00): it starts as its first player is added, and the hub has no spawn pads
    // (PlayerStartComponents empty: "ChoosePlayerStart_Implementation - Failed to find valid player start"), so
    // DetermineSpawnLocation (0x18833A0) falls back to GetAirSpawnLocation (0x18869D0), 150 m over the hub. Its players
    // stand at the hub's own starts already (the game mode's spawn, the trip back to the hub), and they stay there.
    if (Minigame->IsCuratedHub())
    {
        UE_LOG(LogMinigame, Log, TEXT("Minigame: %s is the hub's own game, and its players start where they stand"), *Minigame->GetName());
        AdvanceTransitionNextTick(Minigame);
        return;
    }
    const bool bRestarting = IsRestarting(Minigame);
    const uint8_t CurrentLocation = EFortMinigamePlayerSpawnLocationSetting::GetCurrentLocation();
    int32_t Travelling = 0;
    int32_t Moved = 0;
    const TArray<AFortPlayerState*> Players = Minigame->GetParticipatingPlayers();
    for (AFortPlayerState* PlayerState : Players)
    {
        AActor* Owner = PlayerState ? reinterpret_cast<AActor*>(PlayerState)->GetOwner() : nullptr;
        AFortPlayerControllerAthena* Controller = Owner ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Owner)) : nullptr;
        APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
        if (!Pawn || (!bRestarting && Minigame->GetSpawnLocationSetting(PlayerState) == CurrentLocation))
        {
            continue;
        }
        FVector Location;
        FRotator Rotation;
        bool bSkydive = false;
        if (!Minigame->DetermineSpawnLocation(reinterpret_cast<AController*>(Controller), Location, Rotation, bSkydive))
        {
            continue;
        }
        if (Controller->IsDelayedTeleporting())
        {
            UE_LOG(LogMinigame, Log, TEXT("Minigame: %s's player %s is travelling already and starts where they arrive"), *Minigame->GetName(),
                *reinterpret_cast<APlayerState*>(PlayerState)->GetPlayerName());
            continue;
        }
        if (StartTeleportForMinigameStart(Minigame, reinterpret_cast<AController*>(Controller), Pawn, Location, Rotation, !bSkydive))
        {
            ++Travelling;
            continue;
        }
        Minigame->DelayedTeleportPlayer(Controller, Location, Rotation, !bSkydive);
        ++Moved;
    }
    UE_LOG(LogMinigame, Log, TEXT("Minigame: %s sends %d of its %d players to their start through the travel screen%s%s"), *Minigame->GetName(), Travelling, Players.Num(),
        *(Moved ? FString::Printf(L", %d moved at once", Moved) : FString()), bRestarting ? L" (a restart)" : L"");
    UWorld* World = Minigame->GetWorld();
    if (!World)
    {
        return;
    }
    if (Travelling == 0)
    {
        AdvanceTransitionNextTick(Minigame);
        return;
    }
    const TWeakObjectPtr<AFortMinigame> WeakThis(Minigame);
    // Core's failsafe (21.40 keeps a WaitingForPlayersReadyFailsafeTimer): a player who leaves on the way never arrives.
    // FinishDelayedTeleportWhenReady moves a silent client after 10 s, so this only catches the ones who are gone.
    constexpr float FailsafeSeconds = 15.0f;
    FTimerHandle Handle;
    World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakThis]()
    {
        if (AFortMinigame* Minigame = WeakThis.Get())
        {
            AdvanceTransitionWhenArrived(Minigame, true);
        }
    }), FailsafeSeconds, false);
    TransitionFailsafes.Add(FTransitionFailsafe{ WeakThis, Handle });
#endif
}

static void AdvanceTransitionNextTick(AFortMinigame* Minigame)
{
#if WITH_SERVER_CODE
    // Never from inside SetMinigameState (its Transitioning case runs after the broadcast that started the trips), nor
    // before every player of the game has been sent.
    UWorld* World = Minigame->GetWorld();
    if (!World)
    {
        return;
    }
    const TWeakObjectPtr<AFortMinigame> WeakThis(Minigame);
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis]()
    {
        if (AFortMinigame* Minigame = WeakThis.Get())
        {
            AdvanceTransitionWhenArrived(Minigame, false);
        }
    }));
#endif
}

// AdvanceState once Transitioning has no player still teleporting (or bForce, the failsafe's).
static void AdvanceTransitionWhenArrived(AFortMinigame* Minigame, bool bForce)
{
#if WITH_SERVER_CODE
    if (Minigame->Role != ROLE_Authority || Minigame->CurrentState != EFortMinigameState::GetTransitioning())
    {
        return;
    }
    int32_t Teleporting = 0;
    if (AFortMinigame::HasPlayerArray() && FMinigamePlayer::HasTeleportingOrRespawning())
    {
        TStructArray<FMinigamePlayer>& Entries = Minigame->PlayerArray.Players;
        for (int32_t Index = 0; Index < Entries.Num(); ++Index)
        {
            Teleporting += Minigame->PlayerStateOf(Entries[Index]) && Entries[Index].bIsTeleportingOrRespawningForGameplay ? 1 : 0;
        }
    }
    if (Teleporting > 0 && !bForce)
    {
        return;
    }
    UWorld* World = Minigame->GetWorld();
    for (int32_t Index = TransitionFailsafes.Num() - 1; Index >= 0; --Index)
    {
        AFortMinigame* Owner = TransitionFailsafes[Index].Minigame.Get();
        if (!Owner || Owner == Minigame)
        {
            if (Owner && World)
            {
                World->GetTimerManager().ClearTimer(TransitionFailsafes[Index].Handle);
            }
            TransitionFailsafes.RemoveAtSwap(Index);
        }
    }
    if (Teleporting > 0)
    {
        UE_LOG(LogMinigame, Warning, TEXT("Minigame: %s goes on without %d players who never reached their start"), *Minigame->GetName(), Teleporting);
    }
    Minigame->AdvanceState();
#endif
}

void AFortMinigame::PostGameResetPlayers()
{
#if WITH_SERVER_CODE
    // 8.00's PostGameReset (0x122AAF0) did this itself after the island's restore began: each player with reset data
    // gets their team back (SetTeamForPlayer with TeamBeforeMinigameStarted), with its FName "MinigameEnd" left of the
    // stripped trip back. 8.20's PostGameReset (0x1336860) has neither; this UFunction took them. The trip, the
    // inventory reset and the clearing of the reset data are Core's reconstruction.
    if (Role != ROLE_Authority || !Member_PlayerArray.IsAvailable() || !FMinigamePlayer::HasResetData())
    {
        return;
    }
    // Core's reconstruction too: nothing else in the build takes a spectator out of SpectatingPlayerArray, so one who
    // joined during a game stayed dead and spectating through the next (#583).
    const int32_t Spectators = ReturnSpectatorsToGame(this);
    // A restart is set before PostGameReset (RestartMinigame_Implementation, 8.40 0x141C140: bPendingRestart, then
    // PostGameReset 0x1413F00; the next round and bAutoRestart likewise), and PreGame starts the game at once. Sent back
    // now, a player was still on the travel screen at Transitioning, which can't send them to the start (#607): no
    // arrival, so no stasis for the countdown and no starting items. Core's trip back is skipped then; the restart's
    // Transitioning takes them from where they are.
    const bool bRestartPending = IsRestartPending(this);
    const bool bToPreGameLocation = Member_PostGameSpawnLocationSetting.IsAvailable() && PostGameSpawnLocationSetting == EFortMinigamePostGameSpawnLocationSetting::GetPreGameLocation();
    AFortVolume* GameVolume = Volume;
    AFortPlayerStartCreative* IslandStart = GameVolume ? GameVolume->FindIslandStart() : nullptr;
    const FName CameraName = Member_MinigameEndCameraBehavior.IsAvailable() ? static_cast<FName>(MinigameEndCameraBehavior) : FName();
    const FString Camera = CameraName.IsNone() ? FString(L"MinigameEnd") : CameraName.ToString();
    const FText* Text = Member_ClientMinigameEndedText.IsAvailable() ? &GetMember_ClientMinigameEndedText() : nullptr;
    // A player out of the game's spawns (#886) is still dead, with no respawn coming (the pawn's death handler sets
    // bPlayerIsWaiting only for one); the game's end brings them back too, before the trip back or the restart's start.
    AFortGameModeAthena* const GameMode = APlayerController::HasPlayerIsWaiting() ? AFortGameModeAthena::GetCurrent(this) : nullptr;
    int32_t Restarted = 0;
    int32_t Teams = 0;
    int32_t Travelling = 0;
    int32_t Players = 0;
    TStructArray<FMinigamePlayer>& Entries = PlayerArray.Players;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        FMinigamePlayer& Entry = Entries[Index];
        AFortPlayerState* PlayerState = PlayerStateOf(Entry);
        if (!PlayerState)
        {
            continue;
        }
        ++Players;
        const bool bHasResetData = Entry.bHasValidResetData;
        if (bHasResetData && SetTeamForPlayer(PlayerState, Entry.TeamBeforeMinigameStarted))
        {
            ++Teams;
        }
        else if (bVoiceRestored)
        {
            // As SetTeamOrRefreshVoiceChannel does at the start: no team change to take them off the game's channel.
            RefreshVoiceForPlayer(PlayerState);
        }
        AActor* Owner = reinterpret_cast<AActor*>(PlayerState)->GetOwner();
        AFortPlayerControllerAthena* Controller = Owner ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Owner)) : nullptr;
        if (GameMode && Controller && !Controller->GetPawn() && !Controller->bPlayerIsWaiting)
        {
            RestartPlayerInMatch(GameMode, Controller);
            ++Restarted;
        }
        if (Controller)
        {
            ClearPlayerInventory(Controller);
        }
        FVector Location;
        FRotator Rotation;
        bool bDestination = false;
        if (bToPreGameLocation && bHasResetData && !Entry.bIsLocationBeforeGameStartedBlocked)
        {
            Location = Entry.LocationBeforeMinigameStarted;
            Rotation = Entry.RotationBeforeMinigameStarted;
            bDestination = true;
        }
        else if (IslandStart)
        {
            const FTransform Transform = IslandStart->GetTransform();
            Location = Transform.GetLocation();
            Rotation = FRotator(0.0f, Transform.Rotation.Rotator().Yaw, 0.0f);
            bDestination = true;
        }
        Entry.bHasValidResetData = false;
        APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
        if (bRestartPending || !bDestination || !Pawn || Controller->IsDelayedTeleporting())
        {
            continue;
        }
        if (Controller->StartDelayedTeleport(Location, Rotation, *Camera, Text))
        {
            const TWeakObjectPtr<APawn> WeakPawn(Pawn);
            Controller->FinishDelayedTeleportWhenReady([WeakPawn](AFortPlayerControllerAthena* Ready, const FVector& ReadyLocation, const FRotator& ReadyRotation)
            {
                APawn* ReadyPawn = WeakPawn.Get();
                if (ReadyPawn && Ready->GetPawn() == ReadyPawn)
                {
                    reinterpret_cast<AActor*>(ReadyPawn)->TeleportTo(ReadyLocation, ReadyRotation);
                }
            });
            ++Travelling;
        }
        else
        {
            reinterpret_cast<AActor*>(Pawn)->TeleportTo(Location, Rotation);
        }
    }
    UE_LOG(LogMinigame, Log, TEXT("Minigame: %s resets its %d players after the game (%d of them spectators until now, %d out of its spawns): %d back on their team, %s"), *GetName(), Players,
        Spectators, Restarted, Teams, *(bRestartPending ? FString(L"none sent back: the game restarts")
                        : FString::Printf(L"%d sent back to %s through the travel screen", Travelling, bToPreGameLocation ? L"where they were before it" : L"the island's start")));
#endif
}

bool AFortMinigame::SetClassSlotForPlayer(AFortPlayerState* PlayerState, uint8_t NewClassSlot, const FScriptDelegate& OnComplete, bool bRespawnPlayer, bool bResetCurrentVitals, bool bClearAllItems, float ClassSwitchDelay)
{
#if WITH_SERVER_CODE
    FMinigamePlayer* const Player = Role == ROLE_Authority ? FindMinigamePlayer(this, PlayerState) : nullptr;
    if (!Player)
    {
        return false;
    }
    const int32_t Pending = FindPendingClassSlotChange(this, PlayerState);
    if (Pending != INDEX_NONE)
    {
        CancelPendingClassSlotChange(PlayerState, PendingClassSlotChanges[Pending].ClassSlot);
    }
    if (Player->ClassSlotIndex == NewClassSlot)
    {
        return false;
    }
    UWorld* const World = GetWorld();
    if (ClassSwitchDelay <= 0.0f || !World)
    {
        return ApplyClassSlotForPlayer(this, PlayerState, NewClassSlot, OnComplete, bRespawnPlayer, bResetCurrentVitals, bClearAllItems);
    }
    const TWeakObjectPtr<AFortMinigame> WeakThis(this);
    const TWeakObjectPtr<AFortPlayerState> WeakPlayerState(PlayerState);
    FTimerHandle Handle;
    World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakThis, WeakPlayerState, NewClassSlot, OnComplete, bRespawnPlayer, bResetCurrentVitals, bClearAllItems]()
    {
        AFortMinigame* const Minigame = WeakThis.Get();
        AFortPlayerState* const Player = WeakPlayerState.Get();
        const int32_t Index = Minigame && Player ? FindPendingClassSlotChange(Minigame, Player) : INDEX_NONE;
        if (Index != INDEX_NONE)
        {
            PendingClassSlotChanges.RemoveAtSwap(Index);
            ApplyClassSlotForPlayer(Minigame, Player, NewClassSlot, OnComplete, bRespawnPlayer, bResetCurrentVitals, bClearAllItems);
        }
    }), ClassSwitchDelay, false);
    PendingClassSlotChanges.Add(FPendingClassSlotChange{ WeakThis, WeakPlayerState, NewClassSlot, Handle });
    UE_LOG(LogFortMinigameClasses, Log, TEXT("SetClassSlotForPlayer: %s gets class %d in %.1f s"), *PlayerState->GetPlayerName(), NewClassSlot, ClassSwitchDelay);
    return true;
#else
    return false;
#endif
}

// Core's name (21.40 names none) for SetClassSlotForPlayer's step once the delay is over.
static bool ApplyClassSlotForPlayer(AFortMinigame* Minigame, AFortPlayerState* PlayerState, uint8_t NewClassSlot, const FScriptDelegate& OnComplete, bool bRespawnPlayer, bool bResetCurrentVitals, bool bClearAllItems)
{
#if WITH_SERVER_CODE
    FMinigamePlayer* Player = FindMinigamePlayer(Minigame, PlayerState);
    const uint8_t OldClassSlot = Player ? static_cast<uint8_t>(Player->ClassSlotIndex) : NewClassSlot;
    if (OldClassSlot == NewClassSlot)
    {
        return false;
    }
    struct FOnPlayerClassChangedParms
    {
        AFortPlayerState* PlayerState;
        uint8_t ClassSlotIndex;
    };
    // The Class Designer takes its items back here (RemoveItemsFromPlayer), before a respawn could drop them.
    if (OldClassSlot != AFortMinigame::ClassSlotNone)
    {
        FOnPlayerClassChangedParms Parms{ PlayerState, OldClassSlot };
        static_cast<FMulticastScriptDelegate&>(Minigame->OnPlayerClassRemoved).ProcessMulticastDelegate(&Parms);
        Player = FindMinigamePlayer(Minigame, PlayerState);
        if (!Player)
        {
            return false;
        }
    }
    // The Class Selector's "Clear Items On Switch" ("which items should be removed from the player's inventory when the
    // class switch is applied", a yes/no): the droppable items go before the new class gives its own. Only the items:
    // health and shield follow bResetCurrentVitals below.
    AActor* const ClassOwner = bClearAllItems ? reinterpret_cast<AActor*>(PlayerState)->GetOwner() : nullptr;
    if (AFortPlayerControllerAthena* const ClassController = ClassOwner ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(ClassOwner)) : nullptr)
    {
        const int32_t Removed = ClassController->ClearDroppableItems();
        UE_LOG(LogFortMinigameClasses, Log, TEXT("SetClassSlotForPlayer: %s loses %d items with the class switch"), *PlayerState->GetPlayerName(), Removed);
    }
    Player->ClassSlotIndex = NewClassSlot;
    Player->LastClassSwitchTime = Minigame->GetWorld() ? Minigame->GetWorld()->GetTimeSeconds() : 0.0f;
    Minigame->PlayerArray.MarkItemDirty(*Player);
    Minigame->ForceNetUpdate();

    // The respawn is the pawn's death as Gameplay.Damage.MinigameClassSlotSwitchSuicide, which the respawn's class reset
    // (11.01 0x188F600) and MinigameStat_PlayerDeaths leave out. It comes before OnPlayerClassApplied: the Class Designer's
    // handler gives its items to a pawn that isn't dying, else to the new one it is told of.
    AFortPlayerPawn* const Pawn = PlayerState->GetCurrentPawn();
    AController* const Controller = Pawn ? static_cast<AController*>(reinterpret_cast<APawn*>(Pawn)->Controller) : nullptr;
    const FGameplayTag SwitchSuicide{ FName(L"Gameplay.Damage.MinigameClassSlotSwitchSuicide", FNAME_Find) };
    if (bRespawnPlayer && Pawn && !SwitchSuicide.TagName.IsNone())
    {
        Pawn->ForceKillWithReason(SwitchSuicide, nullptr, nullptr);
    }
    else if (Pawn && Controller && !Pawn->bIsDying)
    {
        // The new class's health and shield; without bResetCurrentVitals only its maximums.
        const float Health = Pawn->GetHealth();
        const float Shield = Pawn->GetShield();
        if (ApplyStartingHealthAndShield(Minigame, Controller) && !bResetCurrentVitals)
        {
            Pawn->SetHealth(FMath::Min(Health, Pawn->GetMaxHealth()));
            Pawn->SetShield(FMath::Min(Shield, Pawn->GetMaxShield()));
        }
    }
    UE_LOG(LogFortMinigameClasses, Log, TEXT("SetClassSlotForPlayer: %s goes from class %d to %d%s"), *PlayerState->GetPlayerName(), OldClassSlot, NewClassSlot, bRespawnPlayer ? TEXT(" and respawns") : TEXT(""));

    if (NewClassSlot != AFortMinigame::ClassSlotNone)
    {
        FOnPlayerClassChangedParms Parms{ PlayerState, NewClassSlot };
        static_cast<FMulticastScriptDelegate&>(Minigame->OnPlayerClassApplied).ProcessMulticastDelegate(&Parms);
    }
    struct FOnClassSlotChangeCompleteParms
    {
        AFortPlayerState* PlayerState;
        uint8_t ClassSlotIndex;
        uint8_t OldClassSlotIndex;
    } CompleteParms{ PlayerState, NewClassSlot, OldClassSlot };
    OnComplete.ProcessDelegate(&CompleteParms);
    return true;
#else
    return false;
#endif
}

void AFortMinigame::CancelPendingClassSlotChange(AFortPlayerState* PlayerState, uint8_t PendingClassSlot)
{
#if WITH_SERVER_CODE
    const int32_t Index = PlayerState ? FindPendingClassSlotChange(this, PlayerState) : INDEX_NONE;
    if (Index == INDEX_NONE || PendingClassSlotChanges[Index].ClassSlot != PendingClassSlot)
    {
        return;
    }
    if (UWorld* const World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(PendingClassSlotChanges[Index].Handle);
    }
    PendingClassSlotChanges.RemoveAtSwap(Index);
    UE_LOG(LogFortMinigameClasses, Log, TEXT("CancelPendingClassSlotChange: %s doesn't get class %d"), *PlayerState->GetPlayerName(), PendingClassSlot);
#endif
}

uint8_t AFortMinigame::GetDefaultClassSlot(const AFortPlayerState* PlayerState)
{
    Reflection::FParams Params(FindStaticFunction_GetDefaultClassSlot(), true);
    return Params.Set(L"PlayerState", reinterpret_cast<UObject*>(const_cast<AFortPlayerState*>(PlayerState))) && Params.Call(this) ? Params.Take<uint8_t>(L"ReturnValue") : ClassSlotNone;
}

// Core's name (21.40's GetDefaultClassSlot only returns the class) for 11.01 0x187E210, which asks the mutators for
// the player's default class and, with its call of SetClassSlotForPlayer stripped, drops it. Its two callers are
// intact: AddMinigamePlayer, for a player without a class who joins a game under way, and the respawn (0x188F600),
// where the class resets on an elimination.
static void SetDefaultClassSlotForPlayer(AFortMinigame* Minigame, AFortPlayerState* PlayerState, bool bResetCurrentVitals)
{
    Minigame->SetClassSlotForPlayer(PlayerState, Minigame->GetDefaultClassSlot(PlayerState), FScriptDelegate(), false, bResetCurrentVitals, false, 0.0f);
}

// JoinImmediately is -1 through 11.50 and 2 from 12.00 (CL-11556442; AddMinigamePlayer 0x1E20550 tests
// "cmp dword ptr [rdi+0B08h], 2"). FindValue gives -1 as 0xFF.
static int32_t JoinImmediatelyValue()
{
    const uint8_t Value = EJoinInProgress::StaticEnumInfo().FindValue(L"JoinImmediately");
    return Value == Reflection::InvalidEnumValue ? -1 : Value;
}

// 10.20+: the island's Join in Progress (GAME tab, GameSettingsOption_JoinInProgress: Spectate 0, Spawn -1, Spawn On
// Next Round 1, EJoinInProgress's values) into the game's own JoinInProgressType, which AddMinigamePlayer (11.20
// 0x195D296) and SetMinigameState's PreGame (0x1987181) read and nothing in the build writes but the constructor (-1).
static void ApplyJoinInProgressSetting(AFortMinigame* Minigame)
{
#if WITH_SERVER_CODE
    // Best guess of Epic's source: the build fills JoinInProgressType nowhere (server code; 21.40's struct around it also
    // has MmsType and MmsPrivacy, the published island's matchmaking, which Core's islands don't have). The island's own
    // option is taken at each game's Setup, so a change made between games counts from the next one.
    if (JoinInProgressTypeOffset < 0 || !AFortMinigameSettingsBuilding::HasJoinInProgress())
    {
        return;
    }
    AFortMinigameSettingsBuilding* const Machine = AFortMinigameSettingsBuilding::GetForVolume(static_cast<AFortVolume*>(Minigame->Volume));
    if (!Machine)
    {
        return;
    }
    // The option's Spawn may still be -1 where the enum's JoinImmediately moved (12.00: 2); unconfirmed, so both mean it.
    int32_t Setting = Machine->JoinInProgress == -1 ? JoinImmediatelyValue() : Machine->JoinInProgress;
    // 12.10's option goes on past JoinSpecificTeam: Spawn Team 1 to 16 are 3 to 18, so the team is the value past it.
    const uint8_t SpecificTeamValue = EJoinInProgress::StaticEnumInfo().FindValue(L"JoinSpecificTeam");
    if (JoinInProgressTeamOffset >= 0 && SpecificTeamValue != Reflection::InvalidEnumValue && Setting >= SpecificTeamValue)
    {
        uint8_t& JoinInProgressTeam = *(reinterpret_cast<uint8_t*>(Minigame) + JoinInProgressTeamOffset);
        const uint8_t Team = static_cast<uint8_t>(Setting - SpecificTeamValue);
        if (JoinInProgressTeam != Team)
        {
            UE_LOG(LogMinigame, Log, TEXT("Minigame: %s takes its island's Join in Progress team for this game: Spawn Team %d"), *Minigame->GetName(), Team + 1);
            JoinInProgressTeam = Team;
        }
        Setting = SpecificTeamValue;
    }
    int32_t& JoinInProgressType = *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(Minigame) + JoinInProgressTypeOffset);
    if (JoinInProgressType == Setting)
    {
        return;
    }
    const uint8_t SpectateValue = EJoinInProgress::StaticEnumInfo().FindValue(L"Spectate");
    const uint8_t NextRoundValue = EJoinInProgress::StaticEnumInfo().FindValue(L"JoinOnNextRound");
    const wchar_t* const Name = Setting == JoinImmediatelyValue() ? L"Spawn" : (Setting == SpectateValue ? L"Spectate" : (Setting == NextRoundValue ? L"Spawn On Next Round"
        : (Setting == SpecificTeamValue ? L"Spawn Team" : L"unknown")));
    UE_LOG(LogMinigame, Log, TEXT("Minigame: %s takes its island's Join in Progress for this game: %s (%d, was %d)"), *Minigame->GetName(), Name, Setting, JoinInProgressType);
    JoinInProgressType = Setting;
#endif
}

void AFortMinigame::ResolveJoinInProgressType()
{
#if WITH_SERVER_CODE
    // 10.20+ (EJoinInProgress::JoinOnNextRound): AddMinigamePlayer spectates a joiner unless the type is JoinImmediately
    // (cmp [reg+X], -1; 11.20 0x195D296, 11.11 0x18A6EC6), SetMinigameState's PreGame re-adds spectators when it is
    // JoinOnNextRound (cmp [reg+X], 1; 11.20 0x1987181, 11.11 0x18CBF41). SetMinigameState is AssignPlayersToBuckets' one
    // caller. The field is the one both test, past the reflected bAllowJoinInProgress and inside the class.
    UClass* const Class = StaticClass();
    UFunction* const AddFunction = FindStaticFunction_AddMinigamePlayer();
    if (!Class || !AddFunction || !EJoinInProgress::HasJoinOnNextRound() || !AFortMinigameSettingsBuilding::HasJoinInProgress() || !Member_bAllowJoinInProgress.IsAvailable())
    {
        return;
    }
    uint8_t* const AddCall = Finder::ImplementationCall(AddFunction);
    const uintptr_t AddBody = AddCall ? Finder::RelativeTarget(reinterpret_cast<uintptr_t>(AddCall), 1, 5) : 0;
    const auto AssignRefs = Finder::StringRefs(L"AFortMinigame::AssignPlayersToBuckets - No World!");
    const uintptr_t Assign = AssignRefs.size() == 1 ? Finder::FunctionStart(AssignRefs[0]) : 0;
    const auto AssignCalls = Assign ? Finder::CallsTo(Assign, false) : decltype(Finder::CallsTo(0, false))();
    const uintptr_t SetState = AssignCalls.size() == 1 ? Finder::FunctionStart(AssignCalls[0]) : 0;
    const int32_t Low = static_cast<int32_t>(Member_bAllowJoinInProgress.GetOffsetChecked());
    const int32_t High = Class->GetPropertiesSize() - static_cast<int32_t>(sizeof(int32_t));
    TArray<int32_t> Candidates;
    if (AddBody && SetState)
    {
        // Finder's results (std::vector), kept by rule.
        const std::vector<int32_t> NextRoundTests = Finder::DecodedMemberCompareDisplacements(SetState, 1);
        std::vector<int32_t> SpawnTests = Finder::DecodedMemberCompareDisplacements(AddBody, JoinImmediatelyValue());
        // 12.10 (CL-11883027) adds JoinSpecificTeam (3) after JoinImmediately (2): AddMinigamePlayer (0x1ECC530) spawns a
        // joiner for either, mov edx, [rdi+0B08h]; lea eax, [rdx-2]; cmp eax, 1; jbe (0x1ECC634).
        if (SpawnTests.empty() && JoinImmediatelyValue() > 0)
        {
            const int8_t Minus = static_cast<int8_t>(-JoinImmediatelyValue());
            for (const auto& [Begin, End] : Finder::FunctionChunks(AddBody))
            {
                for (uintptr_t At = Begin; At + 10 <= End; ++At)
                {
                    const uint8_t* Code = reinterpret_cast<const uint8_t*>(At);
                    // mov r32, [base+disp32] (8B, mod 10, no SIB) then lea r32, [that register-JoinImmediately] (8D, mod 01).
                    const uint8_t Load = Code[1];
                    const uint8_t Lea = Code[7];
                    if (Code[0] == 0x8B && (Load & 0xC0) == 0x80 && (Load & 0x07) != 0x04 && (Load & 0x07) != 0x05 && Code[6] == 0x8D && (Lea & 0xC0) == 0x40
                        && (Lea & 0x07) == ((Load >> 3) & 0x07) && static_cast<int8_t>(Code[8]) == Minus && (At == Begin || (Code[-1] & 0xF0) != 0x40))
                    {
                        SpawnTests.push_back(*reinterpret_cast<const int32_t*>(Code + 2));
                    }
                }
            }
        }
        for (const int32_t Displacement : SpawnTests)
        {
            if (Displacement > Low && Displacement <= High && Algo::Find(NextRoundTests, Displacement))
            {
                Candidates.AddUnique(Displacement);
            }
        }
    }
    if (Candidates.Num() == 1)
    {
        JoinInProgressTypeOffset = Candidates[0];
        // The team sits where the struct puts it from the type (12.10: +0x2C and +0x28).
        const UScriptStruct* const Settings = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.CreativeIslandMatchmakingSettings");
        const UProperty* const TypeProperty = Settings ? Settings->FindPropertyByName(FName(L"JoinInProgressType", FNAME_Find)) : nullptr;
        const UProperty* const TeamProperty = Settings ? Settings->FindPropertyByName(FName(L"JoinInProgressTeam", FNAME_Find)) : nullptr;
        if (TypeProperty && TeamProperty)
        {
            JoinInProgressTeamOffset = JoinInProgressTypeOffset + TeamProperty->GetOffset_ForInternal() - TypeProperty->GetOffset_ForInternal();
            UE_LOG(LogMinigame, Log, TEXT("Finder: AFortMinigame's JoinInProgressTeam +0x%X: the island's Spawn Team options"), JoinInProgressTeamOffset);
        }
        UE_LOG(LogMinigame, Log, TEXT("Finder: AFortMinigame's JoinInProgressType +0x%X (AddMinigamePlayer 0x%llX, SetMinigameState 0x%llX): the island's Join in Progress is taken at each game's Setup"),
            JoinInProgressTypeOffset, AddBody - Finder::ImageBase(), SetState - Finder::ImageBase());
    }
    else
    {
        UE_LOG(LogMinigame, Error, TEXT("Finder: AFortMinigame's JoinInProgressType not found (AddMinigamePlayer %s, SetMinigameState %s, %d candidates), so every player who joins a game in progress spawns"),
            AddBody ? L"found" : L"not found", SetState ? L"found" : L"not found", Candidates.Num());
    }
#endif
}

// Core's: the game's start gives each player without a class their default one, and the end of a round or of the game
// takes the classes as ClassResetType says. Nothing in the image reads ClassResetType but the respawn above.
static void HandleStateChangedForClassSlots(AFortMinigame* Minigame, uint8_t NewState)
{
#if WITH_SERVER_CODE
    if (!bClassSlotsRestored)
    {
        return;
    }
    // OnRep_CurrentState (11.01 0x1894F90) writes PreviousState after its broadcast. The state after Setup is the first with
    // the mutators on and the players on their teams, which a default class goes by, and nobody is sent to their start yet.
    const uint8_t LastState = Minigame->PreviousState;
    const bool bStarting = LastState == EFortMinigameState::GetSetup() && NewState != EFortMinigameState::GetSetup();
    const bool bEnding = NewState == EFortMinigameState::GetPostGameReset();
    const bool bRoundEnded = LastState == EFortMinigameState::GetPostRoundEnd();
    const uint8_t ResetType = Minigame->ClassResetType;
    const bool bRevert = bEnding && (ResetType == EFortMinigameClassResetType::GetRoundEnd() || (!bRoundEnded && ResetType == EFortMinigameClassResetType::GetGameEnd()));
    if (!bStarting && !bEnding)
    {
        return;
    }
    for (AFortPlayerState* PlayerState : Minigame->GetParticipatingPlayers())
    {
        const FMinigamePlayer* const Player = FindMinigamePlayer(Minigame, PlayerState);
        if (!Player)
        {
            continue;
        }
        if (bStarting)
        {
            // A class taken before the game (a Class Selector that is on then) stays.
            if (Player->ClassSlotIndex == AFortMinigame::ClassSlotNone)
            {
                SetDefaultClassSlotForPlayer(Minigame, PlayerState, true);
            }
            continue;
        }
        const int32_t Pending = FindPendingClassSlotChange(Minigame, PlayerState);
        if (Pending != INDEX_NONE)
        {
            Minigame->CancelPendingClassSlotChange(PlayerState, PendingClassSlotChanges[Pending].ClassSlot);
        }
        if (bRevert)
        {
            // No class until the next start gives the default one: the mutators it comes from go off with the game.
            Minigame->SetClassSlotForPlayer(PlayerState, AFortMinigame::ClassSlotNone, FScriptDelegate(), false, false, false, 0.0f);
        }
    }
#endif
}

void AFortMinigame::RefreshGameRulesPreview()
{
#if WITH_SERVER_CODE
    // Only before the game: SetupGameRules empties TeamArray, which holds a running game's round wins.
    if (Role == ROLE_Authority && SetupGameRules && CurrentState == EFortMinigameState::GetPreGame())
    {
        SetupGameRules(this, true);
        // Each device asks on its own as an island loads, so only the first is logged.
        static bool bLogged = false;
        if (!bLogged)
        {
            bLogged = true;
            UE_LOG(LogFortMinigameClasses, Log, TEXT("RefreshGameRulesPreview: %s has its rules' preview"), *GetName());
        }
    }
#endif
}

static bool SetClassSlotForPlayerCall(AFortMinigame* This, AFortPlayerState* PlayerState, uint8_t NewClassSlot, const FScriptDelegate& OnComplete, bool bRespawnPlayer, bool bResetCurrentVitals, float ClassSwitchDelay)
{
    return This->SetClassSlotForPlayer(PlayerState, NewClassSlot, OnComplete, bRespawnPlayer, bResetCurrentVitals, false, ClassSwitchDelay);
}

// 11.10's arguments (call at 0x20729CB).
static bool SetClassSlotForPlayerClearItemsCall(AFortMinigame* This, AFortPlayerState* PlayerState, uint8_t NewClassSlot, const FScriptDelegate& OnComplete, bool bRespawnPlayer, bool bResetCurrentVitals, bool bClearAllItems, float ClassSwitchDelay)
{
    return This->SetClassSlotForPlayer(PlayerState, NewClassSlot, OnComplete, bRespawnPlayer, bResetCurrentVitals, bClearAllItems, ClassSwitchDelay);
}

static void SetDefaultClassSlotForPlayerCall(AFortMinigame* This, AFortPlayerState* PlayerState)
{
    // The new pawn's health and shield follow on their own: the restart's last step, or the joining player's arrival.
    SetDefaultClassSlotForPlayer(This, PlayerState, false);
}

DEFINE_FUNCTION(AFortMinigame::execCancelPendingClassSlotChange)
{
    P_GET_OBJECT(AFortPlayerState, Z_Param_PlayerState);
    P_GET_PROPERTY(UByteProperty, Z_Param_PendingClassSlot);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMinigame*>(Context)->CancelPendingClassSlotChange(Z_Param_PlayerState, Z_Param_PendingClassSlot);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortMinigame::execRefreshGameRulesPreview)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMinigame*>(Context)->RefreshGameRulesPreview();
    P_NATIVE_END;
}

void AFortMinigame::SetLapTimeStat(AFortPlayerController* PlayerController, float LapTimeSeconds)
{
#if WITH_SERVER_CODE
    UClass* const Filter = LapTimeStatFilter;
    AFortPlayerState* const PlayerState = PlayerController
        ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(static_cast<AController*>(PlayerController)->PlayerState))) : nullptr;
    if (!PlayerState || !Filter || !Filter->IsChildOf(UFortMinigameStatFilter::StaticClass()) || !CanChangeStats(this, Role, CurrentState))
    {
        return;
    }
    // In milliseconds, as NotifyStatEvent makes the completion time (11.01 0x1893488). 0 is a time the filter doesn't have.
    const int32_t LapTime = FMath::RoundToInt(LapTimeSeconds * 1000.0f);
    if (LapTime <= 0)
    {
        return;
    }

    const UFortMinigameStatFilter* const FilterDefault = static_cast<const UFortMinigameStatFilter*>(Filter->GetDefaultObject());
    const auto KeepBest = [this, Filter, FilterDefault, LapTime](UFunction* Get, UFunction* Set, auto&& SetOwner)
    {
        Reflection::FParams GetParams(Get, true);
        if (!SetOwner(GetParams) || !GetParams.Set(L"InFilter", Filter) || !GetParams.Call(this))
        {
            return -1;
        }
        const int32_t Best = FilterDefault->Accumulate(GetParams.Take<int32_t>(L"ReturnValue"), LapTime);
        Reflection::FParams SetParams(Set, true);
        return SetOwner(SetParams) && SetParams.Set(L"InFilter", Filter) && SetParams.Set(L"InValue", Best) && SetParams.Call(this) ? Best : -1;
    };
    const int32_t PlayerBest = KeepBest(FindStaticFunction_GetStatForPlayer(), FindStaticFunction_SetStatForPlayer(),
        [PlayerState](Reflection::FParams& Params) { return Params.Set(L"InPlayer", reinterpret_cast<UObject*>(PlayerState)); });
    const int32_t BucketIndex = GetBucketForPlayerState(PlayerState);
    const int32_t BucketBest = BucketIndex == -1 ? -1 : KeepBest(FindStaticFunction_GetStatForPlayerBucket(), FindStaticFunction_SetStatForPlayerBucket(),
        [BucketIndex](Reflection::FParams& Params) { return Params.Set(L"BucketIndex", BucketIndex); });
    const int32_t GroupBest = KeepBest(FindStaticFunction_GetStatForGroup(), FindStaticFunction_SetStatForGroup(), [](Reflection::FParams&) { return true; });
    UE_LOG(LogFortMinigameStats, Log, TEXT("SetLapTimeStat: %s's lap took %d ms (best %d, bucket %d's %d, the game's %d)"), *PlayerState->GetPlayerName(), LapTime, PlayerBest,
        BucketIndex, BucketBest, GroupBest);
#endif
}

DEFINE_FUNCTION(AFortMinigame::execSetLapTimeStat)
{
    P_GET_OBJECT(AFortPlayerController, Z_Param__PlayerController);
    P_GET_PROPERTY(UFloatProperty, Z_Param__LapTimeSeconds);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMinigame*>(Context)->SetLapTimeStat(Z_Param__PlayerController, Z_Param__LapTimeSeconds);
    P_NATIVE_END;
}

void AFortMinigame::HookLapTimeNative()
{
#if WITH_SERVER_CODE
    // 10.20 on: 10.31's exec (0x1CF8B20) calls the shared empty function, as 11.00's. 10.10 (exec 0x1CEEEA0) and older
    // are stripped too but keep the build's (owner's rule for this widening, 2026-12-12: builds before 10.20 unchanged).
    UFunction* const LapTime = FindStaticFunction_SetLapTimeStat();
    if (Packed::Changelist() < 8456527 || !LapTime)
    {
        return;
    }
    if (!Finder::StrippedBodyCall(LapTime, &Finder::IsStubFunction))
    {
        UE_LOG(LogMinigame, Log, TEXT("Finder: AFortMinigame::SetLapTimeStat isn't stripped in this build, left alone"));
        return;
    }
    if (!Member_LapTimeStatFilter.IsAvailable() || !UFortMinigameStatFilter::StaticClass() || !UFortMinigameStatFilter::FindStaticFunction_Accumulate()
        || !FindStaticFunction_GetBucketForPlayerState() || !FindStaticFunction_GetStatForPlayer() || !FindStaticFunction_SetStatForPlayer()
        || !FindStaticFunction_GetStatForPlayerBucket() || !FindStaticFunction_SetStatForPlayerBucket() || !FindStaticFunction_GetStatForGroup() || !FindStaticFunction_SetStatForGroup())
    {
        UE_LOG(LogMinigame, Error, TEXT("Hook AFortMinigame::SetLapTimeStat: not restored (the filter or the stats' natives not found), so the Timer device's lap times count nothing"));
        return;
    }
    LapTime->SetNativeFunc(&execSetLapTimeStat);
    UE_LOG(LogMinigame, Log, TEXT("Hook AFortMinigame::SetLapTimeStat: native"));

    // 11.20: the Time Alive stat beside it (their exec is the same folded one, so the UFunction gets Core's native).
    UFunction* const TimeAlive = FindStaticFunction_SetTimeAliveStat();
    if (!TimeAlive)
    {
        return;
    }
    if (!Finder::StrippedBodyCall(TimeAlive, &Finder::IsStubFunction))
    {
        UE_LOG(LogMinigame, Log, TEXT("Finder: AFortMinigame::SetTimeAliveStat isn't stripped in this build, left alone"));
        return;
    }
    if (!Member_TimeAliveStatFilter.IsAvailable() || !Member_PlayerDeathsStatFilter.IsAvailable() || !FindStaticFunction_GetRuntime() || !FindStaticFunction_GetParticipatingPlayers())
    {
        UE_LOG(LogMinigame, Error, TEXT("Hook AFortMinigame::SetTimeAliveStat: not restored (TimeAliveStatFilter, PlayerDeathsStatFilter or GetRuntime not found), so the Time Alive stat stays empty"));
        return;
    }
    TimeAlive->SetNativeFunc(&execSetTimeAliveStat);
    bTimeAliveRestored = true;
    UE_LOG(LogMinigame, Log, TEXT("Hook AFortMinigame::SetTimeAliveStat: native, set as the game counts a player's elimination%s"), NotifyStatEventOG ? L"" : L" (NotifyStatEvent's adds aren't restored: no elimination reaches it)");
#endif
}

void AFortMinigame::SetTimeAliveStat(AFortPlayerController* PlayerController, float TimeAliveSeconds)
{
#if WITH_SERVER_CODE
    UClass* const Filter = TimeAliveStatFilter;
    AFortPlayerState* const PlayerState = PlayerController
        ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(static_cast<AController*>(PlayerController)->PlayerState))) : nullptr;
    if (!PlayerState || !Filter || !CanChangeStats(this, Role, CurrentState))
    {
        return;
    }
    // Milliseconds, as MinigameStat_Time's FormatStat reads them; 0 is MinigameStat_TimeAlive's "never eliminated".
    const int32_t TimeAlive = FMath::Max(FMath::RoundToInt(TimeAliveSeconds * 1000.0f), 1);
    Reflection::FParams PlayerParams(FindStaticFunction_SetStatForPlayer(), true);
    if (!PlayerParams.Set(L"InPlayer", reinterpret_cast<UObject*>(PlayerState)) || !PlayerParams.Set(L"InFilter", Filter) || !PlayerParams.Set(L"InValue", TimeAlive) || !PlayerParams.Call(this))
    {
        return;
    }
    // Best guess: a bucket (a team) has a time once none of its players is left without one, the time of the last of
    // them; until then it ranks as still standing.
    const int32_t BucketIndex = GetBucketForPlayerState(PlayerState);
    bool bBucketDone = BucketIndex != -1;
    for (AFortPlayerState* Other : GetParticipatingPlayers())
    {
        if (!bBucketDone || !Other || Other == PlayerState || GetBucketForPlayerState(Other) != BucketIndex)
        {
            continue;
        }
        Reflection::FParams GetParams(FindStaticFunction_GetStatForPlayer(), true);
        bBucketDone = GetParams.Set(L"InPlayer", reinterpret_cast<UObject*>(Other)) && GetParams.Set(L"InFilter", Filter) && GetParams.Call(this) && GetParams.Take<int32_t>(L"ReturnValue") > 0;
    }
    if (bBucketDone)
    {
        Reflection::FParams BucketParams(FindStaticFunction_SetStatForPlayerBucket(), true);
        bBucketDone = BucketParams.Set(L"BucketIndex", BucketIndex) && BucketParams.Set(L"InFilter", Filter) && BucketParams.Set(L"InValue", TimeAlive) && BucketParams.Call(this);
    }
    UE_LOG(LogFortMinigameStats, Log, TEXT("SetTimeAliveStat: %s was alive for %d ms%s"), *PlayerState->GetPlayerName(), TimeAlive, bBucketDone ? TEXT(", the last of their bucket") : TEXT(""));
#endif
}

DEFINE_FUNCTION(AFortMinigame::execSetTimeAliveStat)
{
    P_GET_OBJECT(AFortPlayerController, Z_Param_PlayerController);
    P_GET_PROPERTY(UFloatProperty, Z_Param_TimeAliveSeconds);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMinigame*>(Context)->SetTimeAliveStat(Z_Param_PlayerController, Z_Param_TimeAliveSeconds);
    P_NATIVE_END;
}

// Core's moment for SetTimeAliveStat: the player's death as the game counts it (PlayerDeathsStatFilter in NotifyStatEvent).
static void RecordTimeAliveOnDeath(AFortMinigame* Minigame, AFortPlayerState* PlayerState)
{
#if WITH_SERVER_CODE
    // Best guess for the stripped caller: the elimination as the game counts it (PlayerDeathsStatFilter), with the game's
    // own runtime (GetRuntime, intact), as 21.40's OnFortPlayerDied does. A player eliminated again keeps the later time.
    AActor* const Owner = reinterpret_cast<AActor*>(PlayerState)->GetOwner();
    AFortPlayerController* const Controller = Owner ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Owner)) : nullptr;
    Reflection::FParams Runtime(AFortMinigame::FindStaticFunction_GetRuntime(), true);
    if (!Controller || !Runtime.Call(Minigame))
    {
        return;
    }
    Minigame->SetTimeAliveStat(Controller, Runtime.Take<float>(L"ReturnValue"));
#endif
}

void AFortMinigame::RefreshVoiceForPlayer(AFortPlayerState* PlayerState)
{
#if WITH_SERVER_CODE
    AFortGameModeZone* const GameMode = Role == ROLE_Authority ? AFortGameModeAthena::GetCurrent(this) : nullptr;
    AActor* const Owner = PlayerState ? reinterpret_cast<AActor*>(PlayerState)->GetOwner() : nullptr;
    AFortPlayerControllerZone* const PlayerController = Owner ? Cast<AFortPlayerControllerZone>(reinterpret_cast<UObject*>(Owner)) : nullptr;
    if (!GameMode || !PlayerController)
    {
        return;
    }
    const FString OldChannel = PlayerController->VoiceChatChannel;
    GameMode->UpdateVoiceChatChannel(PlayerController);
    const FString NewChannel = PlayerController->VoiceChatChannel;
    UE_LOG(LogFortMinigameVoice, Log, TEXT("RefreshVoiceForPlayer: %s's voice channel is %s (was %s)"), *PlayerState->GetPlayerName(), *NewChannel, *OldChannel);
#endif
}

void AFortMinigame::RefreshVoiceForPlayers()
{
    const TArray<AFortPlayerState*> Players = GetParticipatingPlayers();
    for (AFortPlayerState* PlayerState : Players)
    {
        RefreshVoiceForPlayer(PlayerState);
    }
}

void AFortMinigame::K2_ExitedVolumeEvent_Implementation(AFortPlayerState* LeftPlayerState)
{
#if WITH_SERVER_CODE
    // On the next tick: the channel's mutators come from the island the volume manager has the player on, and whether it
    // has let go of them by this event wasn't read.
    UWorld* const World = LeftPlayerState ? GetWorld() : nullptr;
    if (!World)
    {
        return;
    }
    const TWeakObjectPtr<AFortMinigame> WeakThis(this);
    const TWeakObjectPtr<AFortPlayerState> WeakPlayerState(LeftPlayerState);
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis, WeakPlayerState]()
    {
        if (AFortMinigame* const Minigame = WeakThis.Get())
        {
            Minigame->RefreshVoiceForPlayer(WeakPlayerState.Get());
        }
    }));
#endif
}

DEFINE_FUNCTION(AFortMinigame::execRefreshVoiceForPlayer)
{
    P_GET_OBJECT(AFortPlayerState, Z_Param_PlayerState);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMinigame*>(Context)->RefreshVoiceForPlayer(Z_Param_PlayerState);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortMinigame::execRefreshVoiceForPlayers)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMinigame*>(Context)->RefreshVoiceForPlayers();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortMinigame::execK2_ExitedVolumeEvent)
{
    P_GET_OBJECT(AFortPlayerState, Z_Param_LeftPlayerState);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMinigame*>(Context)->K2_ExitedVolumeEvent_Implementation(Z_Param_LeftPlayerState);
    P_NATIVE_END;
}

void AFortMinigame::HookVoiceNatives()
{
#if WITH_SERVER_CODE
    UFunction* const ForPlayer = FindStaticFunction_RefreshVoiceForPlayer();
    UFunction* const ForPlayers = FindStaticFunction_RefreshVoiceForPlayers();
    if (!ForPlayer || !ForPlayers)
    {
        return;
    }
    if (!Finder::ExecRunsStub(ForPlayer) || !Finder::ExecRunsStub(ForPlayers))
    {
        UE_LOG(LogMinigame, Log, TEXT("Finder: AFortMinigame::RefreshVoiceForPlayer isn't stripped in this build, left alone"));
        return;
    }
    if (!FindStaticFunction_GetParticipatingPlayers() || !Finder::ResolveVoiceChatChannelLive(AFortPlayerControllerZone::VoiceChatChannelOffset()))
    {
        UE_LOG(LogMinigame, Error, TEXT("Hook AFortMinigame::RefreshVoiceForPlayer: not restored (GetParticipatingPlayers or the game mode's channel update not found), so a Creative game's voice chat only follows team changes"));
        return;
    }
    ForPlayer->SetNativeFunc(&execRefreshVoiceForPlayer);
    ForPlayers->SetNativeFunc(&execRefreshVoiceForPlayers);
    bVoiceRestored = true;

    UFunction* const Exited = FindStaticFunction_K2_ExitedVolumeEvent();
    const int32_t ExitedIndex = Exited ? Finder::ImplementationIndex(Exited) : -1;
    const UObject* const Default = StaticClass()->GetDefaultObject();
    const bool bExitedEmpty = ExitedIndex >= 0 && Default && Finder::IsStubFunction(reinterpret_cast<uintptr_t>((*reinterpret_cast<void* const* const*>(Default))[ExitedIndex]));
    if (bExitedEmpty)
    {
        Exited->SetNativeFunc(&execK2_ExitedVolumeEvent);
    }
    UE_LOG(LogMinigame, Log, TEXT("Hook AFortMinigame::RefreshVoiceForPlayer, RefreshVoiceForPlayers: native; K2_ExitedVolumeEvent (slot 0x%X) %s"), ExitedIndex, bExitedEmpty ? L"native" : L"left alone");
#endif
}

void AFortMinigame::HookClassSlotNatives()
{
#if WITH_SERVER_CODE
    UFunction* const SetClassSlot = FindStaticFunction_SetClassSlotForPlayer();
    UFunction* const CancelPending = FindStaticFunction_CancelPendingClassSlotChange();
    UFunction* const RefreshPreview = FindStaticFunction_RefreshGameRulesPreview();
    // 10.20 on: 10.31's SetClassSlotForPlayer (0x1EBD310) and CancelPendingClassSlotChange (0x1DE0180) call the stubs and the
    // default class (0x17451B0) has 11.00's two calls. 10.10 and older keep the build's (owner's rule for this widening,
    // 2026-12-12: builds before 10.20 unchanged; 10.10's RefreshGameRulesPreview is the shared empty exec too).
    if (Packed::Changelist() < 8456527 || !SetClassSlot || !CancelPending || !RefreshPreview)
    {
        return;
    }

    // Its one caller left is SetMinigameState's Setup, with bPreview false. With it true it runs the mutators'
    // FortMinigame_PreviewGameRules, the disabled ones' too, instead of FortMinigame_SetupGameRules (11.01 0x18A2040).
    const auto RulesRefs = Finder::StringRefs(L"AFortMinigame::SetupGameRules - The desired number of teams exceeds the number of teams permitted by the playlist");
    const uintptr_t Rules = RulesRefs.size() == 1 ? Finder::FunctionStart(RulesRefs[0]) : 0;
    if (!Finder::ExecRunsStub(RefreshPreview))
    {
        UE_LOG(LogMinigame, Log, TEXT("Finder: AFortMinigame::RefreshGameRulesPreview isn't stripped in this build, left alone"));
    }
    else if (Rules)
    {
        SetupGameRules = reinterpret_cast<decltype(SetupGameRules)>(Rules);
        RefreshPreview->SetNativeFunc(&execRefreshGameRulesPreview);
        UE_LOG(LogMinigame, Log, TEXT("Hook AFortMinigame::RefreshGameRulesPreview: native (SetupGameRules 0x%llX)"), Rules - Finder::ImageBase());
    }
    else
    {
        UE_LOG(LogMinigame, Error, TEXT("Finder: AFortMinigame::SetupGameRules not found (%llu references of its warning), so the devices' class and team previews stay empty"), RulesRefs.size());
    }

    uint8_t* const SetCall = Finder::StrippedBodyCall(SetClassSlot, &Finder::IsStubFunction);
    const int32_t ClassSlotOffset = FMinigamePlayer::GetClassSlotIndexOffset();
    const bool bReflected = ClassSlotOffset >= 0 && Member_PlayerArray.IsAvailable() && FMinigamePlayer::HasTeleportingOrRespawning() && Member_PreviousState.IsAvailable()
        && Member_ClassResetType.IsAvailable() && Member_OnPlayerClassApplied.IsAvailable() && Member_OnPlayerClassRemoved.IsAvailable() && FindStaticFunction_GetDefaultClassSlot();
    if (!SetCall || !Finder::ExecRunsStub(CancelPending))
    {
        UE_LOG(LogMinigame, Log, TEXT("Finder: AFortMinigame::SetClassSlotForPlayer and CancelPendingClassSlotChange aren't both stripped in this build, left alone"));
        return;
    }
    if (!bReflected)
    {
        UE_LOG(LogMinigame, Error, TEXT("Finder: AFortMinigame's class members aren't as expected (ClassSlotIndex %d), so Creative classes aren't restored"), ClassSlotOffset);
        return;
    }
    const bool bClearItemsParameter = SetClassSlot->FindPropertyByName(FName(L"bClearAllItems", FNAME_Find)) != nullptr;
    Hooks::RedirectCall(L"AFortMinigame::SetClassSlotForPlayer", SetCall, bClearItemsParameter ? reinterpret_cast<void*>(&SetClassSlotForPlayerClearItemsCall) : reinterpret_cast<void*>(&SetClassSlotForPlayerCall));
    CancelPending->SetNativeFunc(&execCancelPendingClassSlotChange);
    bClassSlotsRestored = true;

    // AddMinigamePlayer's call (11.01 0x187BD8A): cmp byte ptr [Player+ClassSlotIndex], 0FFh; jnz; mov rdx, PlayerState;
    // mov rcx, this; call. The respawn's is the function's only other caller (0x188F830).
    uint8_t* const AddCall = FindStaticFunction_AddMinigamePlayer() ? Finder::ImplementationCall(FindStaticFunction_AddMinigamePlayer()) : nullptr;
    const uintptr_t AddBody = AddCall ? Finder::RelativeTarget(reinterpret_cast<uintptr_t>(AddCall), 1, 5) : 0;
    uintptr_t SetDefault = 0;
    for (const auto& [Call, Target] : AddBody ? Finder::DecodedDirectCalls(AddBody) : decltype(Finder::DecodedDirectCalls(0))())
    {
        const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Call) - 12;
        if (Code[0] == 0x80 && (Code[1] & 0xF8) == 0x78 && Code[2] == ClassSlotOffset && Code[3] == 0xFF && Code[4] == 0x75)
        {
            SetDefault = Target;
        }
    }
    const auto DefaultCalls = SetDefault ? Finder::CallsTo(SetDefault, false) : decltype(Finder::CallsTo(0, false))();
    int32_t Redirected = 0;
    if (DefaultCalls.size() == 2)
    {
        for (const uintptr_t Call : DefaultCalls)
        {
            Redirected += Hooks::RedirectCall(L"AFortMinigame's default class (stripped SetClassSlotForPlayer)", reinterpret_cast<uint8_t*>(Call), reinterpret_cast<void*>(&SetDefaultClassSlotForPlayerCall)) ? 1 : 0;
        }
    }
    UE_LOG(LogMinigame, Log, TEXT("Finder: AFortMinigame::SetClassSlotForPlayer (call at 0x%llX) and CancelPendingClassSlotChange are stripped, restored; the default class 0x%llX at %d of %llu calls"),
        reinterpret_cast<uintptr_t>(SetCall) - Finder::ImageBase(), SetDefault ? SetDefault - Finder::ImageBase() : 0, Redirected, DefaultCalls.size());
    if (Redirected != 2)
    {
        UE_LOG(LogMinigame, Error, TEXT("Finder: AFortMinigame's default class isn't restored for players who join or respawn"));
    }
#endif
}

DEFINE_FUNCTION(AFortMinigame::execPostGameResetPlayers)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMinigame*>(Context)->PostGameResetPlayers();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortMinigame::execRespawnMinigamePlayers)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMinigame*>(Context)->RespawnMinigamePlayers();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortMinigame::execHandleStateChangedForWarmup)
{
    if (StateChangedPassesMinigame())
    {
        P_GET_OBJECT(AFortMinigame, Z_Param_Minigame);
    }
    P_GET_PROPERTY(UByteProperty, Z_Param_NewState);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMinigame*>(Context)->HandleStateChangedForWarmup(Z_Param_NewState);
    P_NATIVE_END;
}

static void BindGameEvents(AFortMinigame* Minigame)
{
    // The minigame's own broadcasts, once each (AddUniqueDynamic): its ClearPlayerInventories as the game goes in
    // progress and as it stops being in progress, and Core's warmup handler with each new state.
    if (!Minigame || Minigame->Role != ROLE_Authority)
    {
        return;
    }
    if (ClearPlayerInventoriesFunction)
    {
        const FName Name = ClearPlayerInventoriesFunction->GetFName();
        FMulticastScriptDelegate& Started = Minigame->MinigameStartedDelegate;
        FMulticastScriptDelegate& Ended = Minigame->MinigameEndedDelegate;
        Started.AddUniqueDynamic(Minigame, Name);
        Ended.AddUniqueDynamic(Minigame, Name);
    }
    if (HandleStateChangedForWarmupFunction)
    {
        FMulticastScriptDelegate& StateChanged = Minigame->StateChangedDelegate;
        StateChanged.AddUniqueDynamic(Minigame, HandleStateChangedForWarmupFunction->GetFName());
    }
    if (HandleStateChangedForTransitionFunction)
    {
        FMulticastScriptDelegate& StateChanged = Minigame->StateChangedDelegate;
        StateChanged.AddUniqueDynamic(Minigame, HandleStateChangedForTransitionFunction->GetFName());
    }
    // The world's volume manager relays every island volume's state (its HandleVolumeStateChanged is bound to each as
    // the volume registers, 8.00 0xEE7910); each game keeps to its own Volume.
    AFortVolumeManager* Manager = HandleVolumeStateChangedForResetFunction ? AFortVolumeManager::Get(Minigame) : nullptr;
    if (Manager)
    {
        FMulticastScriptDelegate& VolumeStateChanged = Manager->OnVolumeStateChanged;
        VolumeStateChanged.AddUniqueDynamic(Minigame, HandleVolumeStateChangedForResetFunction->GetFName());
    }
    else if (HandleVolumeStateChangedForResetFunction)
    {
        UE_LOG(LogMinigame, Warning, TEXT("Minigame: %s has no volume manager to hear its island's reset from, so it may stay post-game"), *Minigame->GetName());
    }
}

void AFortMinigame::BindWorld(UWorld* World)
{
#if WITH_SERVER_CODE
    // Nothing in 7.10 calls ClearPlayerInventories any more: no Blueprint references it (none of the paks has the name),
    // there is no FName or dynamic binding of it in the image, and its native callers went with the stripped server code,
    // so there is no call left to restore. 7.01's patch notes put the reset "when a game is started and also after it
    // finishes"; the game's own broadcasts at those two moments are the minigame's MinigameStartedDelegate
    // (HandleMinigameStarted_Implementation, as SetMinigameState goes InProgress) and MinigameEndedDelegate (as it
    // leaves InProgress: EndMinigame's PostGameEnd or PostGameAbandon). Each island volume's UFortMinigameVolumeComponent
    // spawns its minigame (MinigameClass), so the world's spawns from now on are bound, and those already up.
    // RespawnMinigamePlayers likewise (its only caller was StartMinigame's Respawn warmup): the game's broadcast at that
    // moment is the minigame's StateChangedDelegate with Warmup.
    if (!World || (!ClearPlayerInventoriesFunction && !HandleStateChangedForWarmupFunction && !HandleVolumeStateChangedForResetFunction && !HandleStateChangedForTransitionFunction)
        || InventoryResetWorld.Get() == World)
    {
        return;
    }
    InventoryResetWorld = World;
    const FDelegateHandle Handle = World->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateLambda([](AActor* Actor)
    {
        BindGameEvents(Actor ? Cast<AFortMinigame>(reinterpret_cast<UObject*>(Actor)) : nullptr);
    }));
    int32_t Existing = 0;
    for (TObjectIterator<AFortMinigame> It; It; ++It)
    {
        AFortMinigame* Minigame = *It;
        if (Minigame && !Minigame->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) && Minigame->GetWorld() == World)
        {
            BindGameEvents(Minigame);
            ++Existing;
        }
    }
    const FString What = FString::Printf(L"%s%s%s%s%s", ClearPlayerInventoriesFunction ? L"reset their players' inventories as their games start and end (MinigameStartedDelegate, MinigameEndedDelegate)" : L"",
        ClearPlayerInventoriesFunction && HandleStateChangedForWarmupFunction ? L" and " : L"",
        HandleStateChangedForWarmupFunction ? L"respawn their players for a Respawn warmup (StateChangedDelegate)" : L"",
        HandleStateChangedForTransitionFunction ? L"send their players to their start, reset them after the game and set up their inventories (StateChangedDelegate)" : L"",
        HandleVolumeStateChangedForResetFunction ? L"; they return to PreGame and restart once their island is reset after a game (AFortVolumeManager::OnVolumeStateChanged)" : L"");
    UE_LOG(LogMinigame, Log, TEXT("Minigame: the minigames %s (%d already up)"), *(Handle.IsValid() ? What + L", bound as they spawn (UWorld::OnActorSpawned)"
        : FString(L"can't be bound as they spawn: the world's OnActorSpawned wasn't found")), Existing);
#endif
}

// Client: the round/game end slow motion's ear. CurrentState replicates, so OnRep_CurrentState broadcasts
// StateChangedDelegate here with each new state, in a hub game (where the match goes on and no winner notice
// comes) as on a direct island (where the game's end is the match's end and the native notice plays it; the
// cheat manager tells the two apart by GamePhase once the sequence is due). The Post states replicate about
// 2.05s after the win condition on the island this was measured on (the winner display runs first, the HUD
// already gone), so where the build broadcasts them on the client the early signals key the sequence off
// the HUD going away with a winner decided, or the end-game delegate, at the moment the direct route's
// notice plays it; the Post state remains the fallback, and the log line at each end says which signal
// fired. One cycle is armed once (the transition into InProgress, or first being bound mid-game) and
// consumed by the first end signal: a final round that reports PostRoundEnd and PostGameEnd, a repeated
// end state, and a game bound after it ended play it once or not at all, and nothing re-arms a spent cycle
// except the next InProgress, so a hub game's standing winner value cannot loop it. Nothing here runs per
// frame or on a timer: the delegates are the only triggers.
#if !UE_SERVER
// A reflected no-argument query of the minigame (IsGameWinnerShown, IsLastRound, GetCurrentRoundWinner):
// false/-1 where the build has no such function. Called at arm and end moments only, never per frame.
static bool MinigameQueryBool(AFortMinigame* Minigame, const wchar_t* Name)
{
    UFunction* Function = Minigame ? Minigame->FindFunction(FName(Name, FNAME_Find)) : nullptr;
    Reflection::FParams Params(Function);
    return Function && Params.Call(Minigame) && Params.Take<bool>(L"ReturnValue");
}

static int32_t MinigameQueryInt(AFortMinigame* Minigame, const wchar_t* Name)
{
    UFunction* Function = Minigame ? Minigame->FindFunction(FName(Name, FNAME_Find)) : nullptr;
    Reflection::FParams Params(Function);
    return Function && Params.Call(Minigame) ? Params.Take<int32_t>(L"ReturnValue") : -1;
}

static FRoundEndSlowMoRecord* FindRoundEndSlowMoRecord(AFortMinigame* Minigame)
{
    for (FRoundEndSlowMoRecord& Record : RoundEndSlowMoRecords)
    {
        if (Record.Minigame.Get() == Minigame)
        {
            return &Record;
        }
    }
    return nullptr;
}

static FRoundEndSlowMoRecord* RoundEndSlowMoRecordFor(AFortMinigame* Minigame)
{
    RoundEndSlowMoRecords.RemoveAll([](const FRoundEndSlowMoRecord& Record) { return !Record.Minigame.Get(); });
    FRoundEndSlowMoRecord* Record = FindRoundEndSlowMoRecord(Minigame);
    if (!Record && Minigame)
    {
        Record = &RoundEndSlowMoRecords[RoundEndSlowMoRecords.Emplace()];
        Record->Minigame = Minigame;
    }
    return Record;
}

static bool IsArmedRoundEndSlowMo(AFortMinigame* Minigame)
{
    const FRoundEndSlowMoRecord* Record = Minigame ? FindRoundEndSlowMoRecord(Minigame) : nullptr;
    return Record && Record->bArmed;
}

// Arm one cycle. The hub's own game is never armed. The early signals are not gated on the winner
// queries: on 12.30's hub IsGameWinnerShown reads yes and GetCurrentRoundWinner reads -1 from the moment
// a cycle arms (2026-12-19 log), so a winner-clear gate there would hold every signal of every cycle.
static void ArmRoundEndSlowMo(AFortMinigame* Minigame, const wchar_t* Reason)
{
    if (!Minigame || Minigame->Role == ROLE_Authority)
    {
        return;
    }
    FRoundEndSlowMoRecord* Record = RoundEndSlowMoRecordFor(Minigame);
    if (Minigame->IsCuratedHub())
    {
        Record->bArmed = false;
        UE_LOG(LogMinigame, Log, TEXT("RoundEndSlowMo: %s is the hub's own game, never armed (%s)"), *Minigame->GetName(), Reason);
        return;
    }
    Record->bArmed = true;
    UE_LOG(LogMinigame, Log, TEXT("RoundEndSlowMo: %s armed (%s)"), *Minigame->GetName(), Reason);
}

// Consume the cycle: spent until the next InProgress arms a new one. Returns whether it was armed.
static bool SpendRoundEndSlowMo(AFortMinigame* Minigame)
{
    FRoundEndSlowMoRecord* Record = Minigame ? FindRoundEndSlowMoRecord(Minigame) : nullptr;
    const bool bWasArmed = Record && Record->bArmed;
    if (Record)
    {
        Record->bArmed = false;
    }
    return bWasArmed;
}

// An early end signal heard: the same consumption as the Post state's. A game's end waits a short
// delay so a direct match's GamePhase replication (its native winner notice) wins the race it should;
// a round's end is never the match's end, so it plays at once (a 0.2s wait there read as a delay
// against the direct route's immediate notice, 2026-12-19).
static void TriggerEarlyRoundEndSlowMo(AFortMinigame* Minigame, bool bGameEnd, const wchar_t* Signal)
{
    if (!Minigame || Minigame->Role == ROLE_Authority || !IsArmedRoundEndSlowMo(Minigame))
    {
        return;
    }
    if (Minigame->IsCuratedHub())
    {
        SpendRoundEndSlowMo(Minigame);
        UE_LOG(LogMinigame, Log, TEXT("RoundEndSlowMo: %s is the hub's own game, its %s signal plays nothing"), *Minigame->GetName(), Signal);
        return;
    }
    SpendRoundEndSlowMo(Minigame);
    UE_LOG(LogMinigame, Log, TEXT("RoundEndSlowMo: %s's %s end heard early (%s), before its Post state"), *Minigame->GetName(),
        bGameEnd ? L"game" : L"round", Signal);
    UFortCheatManager::OnMinigameRoundOrGameEnded(Minigame, bGameEnd, Signal, bGameEnd ? 0.2f : 0.0f);
}
#endif

void AFortMinigame::HandleHideHUDForRoundEndSlowMo(bool bHideHUD)
{
#if !UE_SERVER
    // The HUD going away is the moment asked for, but a device can hide it mid-round too: it only counts
    // with a winner decided or being shown, which is the end display starting.
    if (!bHideHUD || Role == ROLE_Authority || !IsArmedRoundEndSlowMo(this))
    {
        return;
    }
    if (!MinigameQueryBool(this, L"IsGameWinnerShown") && MinigameQueryInt(this, L"GetCurrentRoundWinner") == -1)
    {
        UE_LOG(LogMinigame, Log, TEXT("RoundEndSlowMo: %s hid the HUD with no winner decided, not an end"), *GetName());
        return;
    }
    TriggerEarlyRoundEndSlowMo(this, MinigameQueryBool(this, L"IsLastRound"), L"HideHUD");
#else
    (void)bHideHUD;
#endif
}

void AFortMinigame::HandleEndGameForRoundEndSlowMo(uint8_t NextState)
{
#if !UE_SERVER
    TriggerEarlyRoundEndSlowMo(this, NextState == EFortMinigameState::GetPostGameEnd(), L"EndGameDelegate");
#else
    (void)NextState;
#endif
}

DEFINE_FUNCTION(AFortMinigame::execHandleHideHUDForRoundEndSlowMo)
{
    P_GET_UBOOL(Z_Param_bHideHUD);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMinigame*>(Context)->HandleHideHUDForRoundEndSlowMo(Z_Param_bHideHUD);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortMinigame::execHandleEndGameForRoundEndSlowMo)
{
    uint8_t Z_Param_NextState = 0;
    for (int32_t Index = 0; Index < EndGameDelegateParamCount; ++Index)
    {
        if (EndGameDelegateParams[Index] == 2)
        {
            P_GET_OBJECT(UObject, Z_Param_InstigatorPC);
            (void)Z_Param_InstigatorPC;
        }
        else if (EndGameDelegateParams[Index] == 0)
        {
            P_GET_PROPERTY(UByteProperty, Z_Param_NextStateValue);
            Z_Param_NextState = Z_Param_NextStateValue;
        }
        else
        {
            P_GET_PROPERTY(UByteProperty, Z_Param_Other);
            (void)Z_Param_Other;
        }
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMinigame*>(Context)->HandleEndGameForRoundEndSlowMo(Z_Param_NextState);
    P_NATIVE_END;
}

void AFortMinigame::HandleStateChangedForRoundEndSlowMo(uint8_t NewState)
{
#if !UE_SERVER
    if (Role == ROLE_Authority)
    {
        return;
    }
    FRoundEndSlowMoRecord* Record = RoundEndSlowMoRecordFor(this);
    const bool bWasInProgress = Record->bHasLastState && Record->LastState == EFortMinigameState::GetInProgress();
    Record->LastState = NewState;
    Record->bHasLastState = true;
    if (NewState == EFortMinigameState::GetInProgress())
    {
        // Only the transition into InProgress arms a cycle; a repeated InProgress broadcast must not
        // re-arm a spent one.
        if (!bWasInProgress)
        {
            ArmRoundEndSlowMo(this, L"InProgress");
        }
        return;
    }
    if (NewState == EFortMinigameState::GetPostGameAbandon())
    {
        SpendRoundEndSlowMo(this);
        UE_LOG(LogMinigame, Log, TEXT("RoundEndSlowMo: %s abandoned, nothing plays"), *GetName());
        return;
    }
    const bool bRoundEnd = EFortMinigameState::HasPostRoundEnd() && NewState == EFortMinigameState::GetPostRoundEnd();
    const bool bGameEnd = NewState == EFortMinigameState::GetPostGameEnd();
    if (!bRoundEnd && !bGameEnd)
    {
        // An intermediate state on the way to the Post end state keeps the arm: on 12.30's hub a round
        // goes InProgress -> state 6 -> PostRoundEnd about 2s later (2026-12-19 log), and spending the
        // arm on state 6 killed the Post fallback every round. Only a return to PreGame, a cycle that
        // reset without an end, spends it; the next InProgress arms afresh either way.
        if (NewState == EFortMinigameState::GetPreGame())
        {
            if (SpendRoundEndSlowMo(this))
            {
                UE_LOG(LogMinigame, Log, TEXT("RoundEndSlowMo: %s back in PreGame without an end, arm spent"), *GetName());
            }
        }
        else if (bWasInProgress && IsArmedRoundEndSlowMo(this))
        {
            UE_LOG(LogMinigame, Log, TEXT("RoundEndSlowMo: %s left InProgress to state %d, arm kept for its end"), *GetName(), NewState);
        }
        return;
    }
    if (IsCuratedHub())
    {
        // The hub's own game, which starts as its first player is added: not an island game, nothing plays.
        SpendRoundEndSlowMo(this);
        UE_LOG(LogMinigame, Log, TEXT("RoundEndSlowMo: %s is the hub's own game, its %s end plays nothing"), *GetName(), bGameEnd ? L"game" : L"round");
        return;
    }
    if (!SpendRoundEndSlowMo(this))
    {
        UE_LOG(LogMinigame, Log, TEXT("RoundEndSlowMo: %s's %s end was not armed (bound after it ended, or a repeated end state), nothing plays"),
            *GetName(), bGameEnd ? L"game" : L"round");
        return;
    }
    UFortCheatManager::OnMinigameRoundOrGameEnded(this, bGameEnd, bGameEnd ? L"PostGameEnd" : L"PostRoundEnd", 0.0f);
#else
    (void)NewState;
#endif
}

DEFINE_FUNCTION(AFortMinigame::execHandleStateChangedForRoundEndSlowMo)
{
    if (StateChangedPassesMinigame())
    {
        P_GET_OBJECT(AFortMinigame, Z_Param_Minigame);
    }
    P_GET_PROPERTY(UByteProperty, Z_Param_NewState);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMinigame*>(Context)->HandleStateChangedForRoundEndSlowMo(Z_Param_NewState);
    P_NATIVE_END;
}

bool AFortMinigame::HookClientNatives()
{
#if !UE_SERVER
    if (HandleStateChangedForRoundEndSlowMoFunction)
    {
        return true;
    }
    static bool bLogged = false;
    const UProperty* Property = StaticClass() && Finder::ResolveClassFunctionMap()
        ? StaticClass()->FindPropertyByName(FName(L"StateChangedDelegate")) : nullptr;
    const UFunction* Signature = Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UMulticastDelegateProperty)
        ? static_cast<const UFunction*>(static_cast<const UMulticastDelegateProperty*>(Property)->SignatureFunction) : nullptr;
    const bool bReflected = EFortMinigameState::StaticEnum()
        && EFortMinigameState::StaticEnumInfo().FindValue(L"PostGameEnd") != Reflection::InvalidEnumValue
        && HasCurrentState() && FindStaticFunction_GetParticipatingPlayers();
    HandleStateChangedForRoundEndSlowMoFunction = Signature && bReflected
        ? StaticClass()->AddNativeFunction(L"HandleStateChangedForRoundEndSlowMo", &execHandleStateChangedForRoundEndSlowMo, Signature) : nullptr;
    // The early signals, where the build has them: MinigameHideHUDDelegate (the HUD going away for the
    // winner display) and MinigameEndGameDelegate (the end itself, with the state it goes to). Either may
    // be broadcast on the server only in a given build; the Post state covers that, and the log line at
    // each end says which signal actually fired.
    const auto DelegateSignature = [](const wchar_t* Name) -> const UFunction*
    {
        const UProperty* Delegate = StaticClass() ? StaticClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
        return Delegate && Delegate->GetClass()->HasAnyCastFlag(CASTCLASS_UMulticastDelegateProperty)
            ? static_cast<const UFunction*>(static_cast<const UMulticastDelegateProperty*>(Delegate)->SignatureFunction) : nullptr;
    };
    if (const UFunction* HideHUDSignature = DelegateSignature(L"MinigameHideHUDDelegate"))
    {
        HandleHideHUDForRoundEndSlowMoFunction = StaticClass()->AddNativeFunction(L"HandleHideHUDForRoundEndSlowMo",
            &execHandleHideHUDForRoundEndSlowMo, HideHUDSignature);
    }
    if (const UFunction* EndGameSignature = DelegateSignature(L"MinigameEndGameDelegate"))
    {
        EndGameDelegateParamCount = 0;
        for (const UProperty* Field = EndGameSignature->GetChildProperties(); Field && EndGameDelegateParamCount < 4; Field = Field->Next)
        {
            const FString ParamName = Field->GetName();
            EndGameDelegateParams[EndGameDelegateParamCount++] = ParamName.Equals(TEXT("NextState")) ? 0
                : ParamName.Equals(TEXT("EndMethod")) ? 1
                : ParamName.Equals(TEXT("InstigatorPC")) ? 2 : 3;
        }
        HandleEndGameForRoundEndSlowMoFunction = StaticClass()->AddNativeFunction(L"HandleEndGameForRoundEndSlowMo",
            &execHandleEndGameForRoundEndSlowMo, EndGameSignature);
    }
    if (!bLogged)
    {
        bLogged = true;
        if (HandleStateChangedForRoundEndSlowMoFunction)
        {
            UE_LOG(LogMinigame, Log, TEXT("Hook AFortMinigame::HandleStateChangedForRoundEndSlowMo: native (StateChangedDelegate on this client; PostRoundEnd %s, PostGameEnd; early signals HideHUD %s, EndGameDelegate %s)"),
                EFortMinigameState::HasPostRoundEnd() ? L"found" : L"not found, the game's end only",
                HandleHideHUDForRoundEndSlowMoFunction ? L"bound" : L"not in this build",
                HandleEndGameForRoundEndSlowMoFunction ? L"bound" : L"not in this build");
        }
        else
        {
            UE_LOG(LogMinigame, Error, TEXT("Hook AFortMinigame::HandleStateChangedForRoundEndSlowMo: not added (StateChangedDelegate's signature %s, the minigame state and GetParticipatingPlayers %s), so a Creative round's and game's end plays no slow motion on this client"),
                Signature ? L"found" : L"not found", bReflected ? L"found" : L"not found");
        }
    }
    return HandleStateChangedForRoundEndSlowMoFunction != nullptr;
#else
    return false;
#endif
}

#if !UE_SERVER
static bool BindClientMinigame(AFortMinigame* Minigame)
{
    if (!Minigame || !HandleStateChangedForRoundEndSlowMoFunction || Minigame->Role == ROLE_Authority)
    {
        return false;
    }
    FMulticastScriptDelegate& StateChanged = Minigame->StateChangedDelegate;
    StateChanged.AddUniqueDynamic(Minigame, HandleStateChangedForRoundEndSlowMoFunction->GetFName());
    const auto BindEarly = [Minigame](const wchar_t* DelegateName, UFunction* Handler)
    {
        const UProperty* Property = Handler ? AFortMinigame::StaticClass()->FindPropertyByName(FName(DelegateName, FNAME_Find)) : nullptr;
        if (Property)
        {
            Property->ContainerPtrToValuePtr<FMulticastScriptDelegate>(Minigame)->AddUniqueDynamic(Minigame, Handler->GetFName());
        }
    };
    BindEarly(L"MinigameHideHUDDelegate", HandleHideHUDForRoundEndSlowMoFunction);
    BindEarly(L"MinigameEndGameDelegate", HandleEndGameForRoundEndSlowMoFunction);
    // First sighting only: bound mid-game (travelled into a hub island game under way, or the minigame
    // spawned after this client arrived) it is armed now, so its end is still caught; bound after the end
    // it stays spent until the next InProgress.
    if (!FindRoundEndSlowMoRecord(Minigame))
    {
        FRoundEndSlowMoRecord* Record = RoundEndSlowMoRecordFor(Minigame);
        Record->LastState = Minigame->CurrentState;
        Record->bHasLastState = true;
        if (Minigame->CurrentState == EFortMinigameState::GetInProgress())
        {
            ArmRoundEndSlowMo(Minigame, L"first bind, already InProgress");
        }
        else
        {
            UE_LOG(LogMinigame, Log, TEXT("RoundEndSlowMo: %s first bound in state %d, not armed"), *Minigame->GetName(), Minigame->CurrentState.Value);
        }
        return true;
    }
    return false;
}

// Binds every minigame already up in the world; returns how many were newly bound. OutInWorld, when
// given, takes how many minigames the world holds at all, bound or not.
static int32_t BindExistingClientMinigames(UWorld* World, int32_t* OutInWorld = nullptr)
{
    int32_t NewlyBound = 0;
    int32_t InWorld = 0;
    for (TObjectIterator<AFortMinigame> It; It; ++It)
    {
        AFortMinigame* Minigame = *It;
        if (Minigame && !Minigame->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) && Minigame->GetWorld() == World)
        {
            ++InWorld;
            if (BindClientMinigame(Minigame))
            {
                ++NewlyBound;
            }
        }
    }
    if (OutInWorld)
    {
        *OutInWorld = InWorld;
    }
    return NewlyBound;
}

// The 1s fallback scan for builds whose OnActorSpawned can't be found (see BindClientWorld): binds
// each minigame once as it replicates in. State changes only are logged: the first scan, the first
// scan that sees a minigame in the world, and every scan that binds one.
static FTimerHandle RoundEndSlowMoFallbackTimer;
static TWeakObjectPtr<UWorld> RoundEndSlowMoFallbackWorld;
static void StartRoundEndSlowMoFallbackScan(UWorld* World)
{
    RoundEndSlowMoFallbackWorld = World;
    TWeakObjectPtr<UWorld> WeakWorld = World;
    World->GetTimerManager().SetTimer(RoundEndSlowMoFallbackTimer, FTimerDelegate::CreateLambda([WeakWorld, Scans = 0, LastInWorld = -1]() mutable
    {
        UWorld* TimerWorld = WeakWorld.Get();
        if (!TimerWorld || RoundEndSlowMoClientWorld.Get() != TimerWorld)
        {
            return;
        }
        ++Scans;
        int32_t InWorld = 0;
        const int32_t NewlyBound = BindExistingClientMinigames(TimerWorld, &InWorld);
        if (NewlyBound)
        {
            UE_LOG(LogMinigame, Log, TEXT("RoundEndSlowMo: bound %d minigame(s) that arrived after this client in %s (1s fallback scan #%d, %d in the world; the world's OnActorSpawned wasn't found)"),
                NewlyBound, *TimerWorld->GetName(), Scans, InWorld);
        }
        else if (Scans == 1 || (InWorld && !LastInWorld))
        {
            UE_LOG(LogMinigame, Log, TEXT("RoundEndSlowMo: 1s fallback scan #%d in %s sees %d minigame(s), none newly bound"),
                Scans, *TimerWorld->GetName(), InWorld);
        }
        LastInWorld = InWorld;
    }), 1.0f, true);
}
#endif

bool AFortMinigame::BindClientWorld(UWorld* World)
{
#if !UE_SERVER
    if (!World || !HookClientNatives())
    {
        return false;
    }
    if (RoundEndSlowMoClientWorld.Get() == World)
    {
        // Bound when this client arrived here; minigames spawned since were bound as they spawned, or
        // by the fallback scan where the spawn broadcast can't be reached. Re-setting that scan here
        // covers a timer the world dropped (a travel that kept the world, a cleared handle): setting
        // the same handle again replaces the timer, it never doubles it.
        if (RoundEndSlowMoFallbackWorld.Get() == World)
        {
            StartRoundEndSlowMoFallbackScan(World);
        }
        return true;
    }
    RoundEndSlowMoClientWorld = World;
    // Each island volume's UFortMinigameVolumeComponent spawns its minigame, in a hub as on a direct
    // island, and it replicates to this client: bound as it spawns, and those already up below.
    const FDelegateHandle Handle = World->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateLambda([](AActor* Actor)
    {
        BindClientMinigame(Actor ? Cast<AFortMinigame>(reinterpret_cast<UObject*>(Actor)) : nullptr);
    }));
    const int32_t Existing = BindExistingClientMinigames(World);
    if (!Handle.IsValid())
    {
        // 12.30's client is such a build: ResolveOnActorSpawned finds no broadcast it can take in
        // UWorld::SpawnActor, and the island's minigame replicates in after the local controller
        // arrives (0 already up at hub entry), so without a spawn event nothing would ever bind.
        // Epic's trigger is the spawn broadcast; where the finder can't reach it, a 1s timer scan is
        // the fallback. It only runs on those builds, binds each minigame once, and stops with the
        // world (the next BindClientWorld replaces it).
        StartRoundEndSlowMoFallbackScan(World);
    }
    else
    {
        RoundEndSlowMoFallbackWorld = nullptr;
    }
    UE_LOG(LogMinigame, Log, TEXT("RoundEndSlowMo: this client's minigames in %s play the CurveFloat_0 slow motion at a round's and game's winner (StateChangedDelegate, %d already up%s)"),
        *World->GetName(), Existing, Handle.IsValid() ? L", bound as they spawn (UWorld::OnActorSpawned)" : L"; can't be bound as they spawn: the world's OnActorSpawned wasn't found, a 1s fallback scan binds them as they arrive");
    return true;
#else
    (void)World;
    return false;
#endif
}

void AFortMinigame::HookNatives()
{
#if WITH_SERVER_CODE
    // 7.00's exec is the empty native the build gives the server-only UFunctions it strips (0x1470620, shared by 277 of
    // them): many UFunctions with the same Func is that exec.
    UFunction* Function = StaticClass() ? FindStaticFunction_TeleportPlayersToStartLocations() : nullptr;
    if (Function && !HasStrippedExec(Function))
    {
        UE_LOG(LogMinigame, Log, TEXT("Finder: AFortMinigame::TeleportPlayersToStartLocations is native in this build"));
    }
    else if (Function)
    {
        Function->SetNativeFunc(&execTeleportPlayersToStartLocations);
        UE_LOG(LogMinigame, Log, TEXT("Hook AFortMinigame::TeleportPlayersToStartLocations: native"));
    }

    // 7.10 and 7.20 (CL-4667333, CL-4727874): the inventory reset's two natives are stripped (7.10's execs 0x14BB380 and
    // 0x14D99A0). 7.00 has neither UFunction.
    UFunction* ClearInventories = StaticClass() ? FindStaticFunction_ClearPlayerInventories() : nullptr;
    UFunction* ClearInventory = ClearInventories ? FindStaticFunction_ClearPlayerInventory() : nullptr;
    if (ClearInventories && ClearInventory && !HasStrippedExec(ClearInventories))
    {
        UE_LOG(LogMinigame, Log, TEXT("Finder: AFortMinigame::ClearPlayerInventories is native in this build"));
    }
    else if (ClearInventories && ClearInventory && !HasStartedAndEndedDelegates())
    {
        UE_LOG(LogMinigame, Error, TEXT("Hook AFortMinigame::ClearPlayerInventories: not restored (the minigame's MinigameStartedDelegate and MinigameEndedDelegate not found), so a Creative game doesn't reset its players' inventories"));
    }
    else if (!ClearInventories && StaticClass() && FindStaticFunction_ClearPlayerInventory() && HasStrippedExec(FindStaticFunction_ClearPlayerInventory()))
    {
        // 8.20 (CL-5625478) drops ClearPlayerInventories; ClearPlayerInventory's exec is the shared empty one (0x1749610).
        FindStaticFunction_ClearPlayerInventory()->SetNativeFunc(&execClearPlayerInventory);
        UE_LOG(LogMinigame, Log, TEXT("Hook AFortMinigame::ClearPlayerInventory: native"));
    }
    else if (ClearInventories && ClearInventory)
    {
        ClearInventories->SetNativeFunc(&execClearPlayerInventories);
        ClearPlayerInventoriesFunction = ClearInventories;
        UE_LOG(LogMinigame, Log, TEXT("Hook AFortMinigame::ClearPlayerInventories: native"));
        if (HasStrippedExec(ClearInventory))
        {
            ClearInventory->SetNativeFunc(&execClearPlayerInventory);
            UE_LOG(LogMinigame, Log, TEXT("Hook AFortMinigame::ClearPlayerInventory: native"));
        }
    }

    // 7.10 and 7.20: the Respawn warmup's RespawnMinigamePlayers is stripped (7.10's exec 0x14BB380, 7.20's 0x83BA30).
    // 7.00 has no such UFunction (nor WarmupType's Respawn). Core's native for the minigame's StateChangedDelegate (its
    // OnStateChanged signature, the new EFortMinigameState) goes in the class's FuncMap.
    UFunction* Respawn = StaticClass() ? FindStaticFunction_RespawnMinigamePlayers() : nullptr;
    const auto AddWarmupHandler = [](const UFunction*& Signature, bool& bReflected)
    {
        const UProperty* Property = Finder::ResolveClassFunctionMap() ? StaticClass()->FindPropertyByName(FName(L"StateChangedDelegate")) : nullptr;
        Signature = Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UMulticastDelegateProperty)
            ? static_cast<const UFunction*>(static_cast<const UMulticastDelegateProperty*>(Property)->SignatureFunction) : nullptr;
        bReflected = FindStaticFunction_OverridePlayerSpawnLocation() && EFortMinigameState::StaticEnum() && EFortMinigameWarmupType::StaticEnum();
        HandleStateChangedForWarmupFunction = Signature && bReflected ? StaticClass()->AddNativeFunction(L"HandleStateChangedForWarmup", &execHandleStateChangedForWarmup, Signature) : nullptr;
        return HandleStateChangedForWarmupFunction != nullptr;
    };
    if (!Respawn && StaticClass() && EFortMinigameState::HasTransitioning())
    {
        // 8.20 (CL-5625478): no warmup types; the start's move is Transitioning's (see HandleStateChangedForTransition).
        const UProperty* Property = Finder::ResolveClassFunctionMap() ? StaticClass()->FindPropertyByName(FName(L"StateChangedDelegate")) : nullptr;
        const UFunction* Signature = Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UMulticastDelegateProperty)
            ? static_cast<const UFunction*>(static_cast<const UMulticastDelegateProperty*>(Property)->SignatureFunction) : nullptr;
        const bool bReflected = FindStaticFunction_AdvanceState() && FindStaticFunction_DetermineSpawnLocation() && FindStaticFunction_GetSpawnLocationSetting()
            && FindStaticFunction_OnClientFinishTeleportingForMinigame() && FindStaticFunction_ClearTeleportForMinigame() && Member_PlayerArray.IsAvailable()
            && FMinigamePlayer::HasTeleportingOrRespawning();
        HandleStateChangedForTransitionFunction = Signature && bReflected
            ? StaticClass()->AddNativeFunction(L"HandleStateChangedForTransition", &execHandleStateChangedForTransition, Signature) : nullptr;
        if (HandleStateChangedForTransitionFunction)
        {
            UE_LOG(LogMinigame, Log, TEXT("Finder: AFortMinigame's Transitioning is stripped in this build (SetMinigameState's case is empty): restored from the minigames' StateChangedDelegate, ")
                TEXT("through the travel screen (the delayed teleport %s, MinigameStartCameraBehavior %s)"), AFortPlayerControllerAthena::HasDelayedTeleport() ? L"found" : L"not found (moved at once)",
                Member_MinigameStartCameraBehavior.IsAvailable() ? L"found" : L"not found");
        }
        else
        {
            UE_LOG(LogMinigame, Error, TEXT("Hook AFortMinigame Transitioning: not restored (StateChangedDelegate's signature %s, the game's natives and PlayerArray %s), so a Creative game's start sends nobody to their start and stays in Transitioning"),
                Signature ? L"found" : L"not found", bReflected ? L"found" : L"not found");
        }
        UFunction* ResetPlayers = FindStaticFunction_PostGameResetPlayers();
        if (ResetPlayers && HasStrippedExec(ResetPlayers))
        {
            ResetPlayers->SetNativeFunc(&execPostGameResetPlayers);
            UE_LOG(LogMinigame, Log, TEXT("Hook AFortMinigame::PostGameResetPlayers: native (reset data %s, SetTeamForPlayer %s)"), FMinigamePlayer::HasResetData() ? L"found" : L"not found",
                FindStaticFunction_SetTeamForPlayer() ? L"found" : L"not found");
        }
    }
    else if (Respawn && !HasStrippedExec(Respawn))
    {
        UE_LOG(LogMinigame, Log, TEXT("Finder: AFortMinigame::RespawnMinigamePlayers is native in this build"));
    }
    else if (!Respawn && UsesClientAcknowledgedTeleport())
    {
        // 7.40 (CL-5046157): no RespawnMinigamePlayers UFunction. The Respawn branch of the warmup (0x11EE110, StartMinigame
        // 0x11ED9D0's call for a game with a WarmupDuration) is stripped down to its FName "MinigameStart" (0x11EE17F) and
        // no call; the Stasis branch beside it is intact (PutPlayerIntoStasis for each player). The same broadcast as on
        // 7.10 to 7.30 (StateChangedDelegate with Warmup: the warmup's SetMinigameState, 0x11EE14C) runs Core's
        // RespawnMinigamePlayers, which moves the players through the travel screen and the game's client-acknowledged
        // teleport.
        const UFunction* Signature = nullptr;
        bool bReflected = false;
        if (AddWarmupHandler(Signature, bReflected))
        {
            UE_LOG(LogMinigame, Log, TEXT("Finder: AFortMinigame's Respawn warmup is stripped in this build (no RespawnMinigamePlayers; the warmup keeps only its FName MinigameStart): restored ")
                TEXT("(Core's RespawnMinigamePlayers from the minigames' StateChangedDelegate, through the travel screen; the delayed teleport %s, PlayerArray's teleport flag %s, ")
                TEXT("ClientMinigameStartedText %s)"), AFortPlayerControllerAthena::HasDelayedTeleport() ? L"found" : L"not found (moved at once)",
                Member_PlayerArray.IsAvailable() && FMinigamePlayer::HasTeleportingOrRespawning() ? L"found" : L"not found", Member_ClientMinigameStartedText.IsAvailable() ? L"found" : L"not found");
        }
        else
        {
            UE_LOG(LogMinigame, Error, TEXT("Hook AFortMinigame Respawn warmup: not restored (StateChangedDelegate's signature %s, OverridePlayerSpawnLocation and the minigame enums %s), so a Respawn warmup moves nobody to the spawn pads"),
                Signature ? L"found" : L"not found", bReflected ? L"found" : L"not found");
        }
    }
    else if (Respawn)
    {
        const UFunction* Signature = nullptr;
        bool bReflected = false;
        if (AddWarmupHandler(Signature, bReflected))
        {
            Respawn->SetNativeFunc(&execRespawnMinigamePlayers);
            UE_LOG(LogMinigame, Log, TEXT("Hook AFortMinigame::RespawnMinigamePlayers: native (Core's reconstruction), from the minigames' StateChangedDelegate"));
        }
        else
        {
            UE_LOG(LogMinigame, Error, TEXT("Hook AFortMinigame::RespawnMinigamePlayers: not restored (StateChangedDelegate's signature %s, OverridePlayerSpawnLocation and the minigame enums %s), so a Respawn warmup moves nobody to the spawn pads"),
                Signature ? L"found" : L"not found", bReflected ? L"found" : L"not found");
        }
    }

    // 7.40+ (#543): the end of the post-game reset (see HandleVolumeStateChangedForReset), from the volume manager's
    // OnVolumeStateChanged. bPendingRestart is the byte before bAutoRestart and after MinigameStarter (7.40 +0x650, 8.00
    // +0x668; 21.40 keeps that order).
    UFunction* ToggleAutoRestart = StaticClass() ? FindStaticFunction_ToggleAutoRestartMinigame() : nullptr;
    const ptrdiff_t AutoRestart = ToggleAutoRestart ? Finder::MinigameAutoRestartOffset(reinterpret_cast<uintptr_t>(ToggleAutoRestart->GetNativeFunc())) : -1;
    const ptrdiff_t Starter = Member_MinigameStarter.IsAvailable() ? static_cast<ptrdiff_t>(Member_MinigameStarter.GetOffsetChecked()) : -1;
    const UProperty* ManagerDelegate = AFortVolumeManager::HasOnVolumeStateChanged() && Finder::ResolveClassFunctionMap()
        ? AFortVolumeManager::StaticClass()->FindPropertyByName(FName(L"OnVolumeStateChanged")) : nullptr;
    const UFunction* VolumeSignature = ManagerDelegate && ManagerDelegate->GetClass()->HasAnyCastFlag(CASTCLASS_UMulticastDelegateProperty)
        ? static_cast<const UFunction*>(static_cast<const UMulticastDelegateProperty*>(ManagerDelegate)->SignatureFunction) : nullptr;
    const bool bPendingRestartFound = AutoRestart > 0 && Starter >= 0 && AutoRestart - 1 == Starter + static_cast<ptrdiff_t>(sizeof(void*));
    if (VolumeSignature && Member_CurrentState.IsAvailable() && Member_Volume.IsAvailable() && FindStaticFunction_OnRep_CurrentState()
        && FindStaticFunction_StartMinigame() && EFortMinigameState::StaticEnum())
    {
        PendingRestartOffset = bPendingRestartFound ? AutoRestart - 1 : -1;
        HandleVolumeStateChangedForResetFunction = StaticClass()->AddNativeFunction(L"HandleVolumeStateChangedForReset", &execHandleVolumeStateChangedForReset, VolumeSignature);
        UE_LOG(LogMinigame, Log, TEXT("Finder: AFortMinigame's post-game reset end %s; bPendingRestart %s"),
            HandleVolumeStateChangedForResetFunction ? L"restored from the volume manager's OnVolumeStateChanged" : L"not restored (AddNativeFunction failed)",
            *(bPendingRestartFound ? FString::Printf(L"+0x%X", PendingRestartOffset)
                : ToggleAutoRestart ? FString(L"not found (no restarts)") : FString(L"none (no ToggleAutoRestartMinigame before 7.40: this build restarts no games itself)")));
    }
    else if (AFortVolumeManager::HasOnVolumeStateChanged())
    {
        UE_LOG(LogMinigame, Log, TEXT("Finder: AFortMinigame's post-game reset end not restored (the volume manager's OnVolumeStateChanged signature %s)"), VolumeSignature ? L"found" : L"not found");
    }

    // 8.30 (CL-5793395): the stat adds' execs end in a call to the shared empty function. 8.20 and older have the
    // bodies (8.20 0x1319700, 0x13196E0) and keep them; their stats are laid out differently (no RoundStats).
    if (StaticClass() && Member_RoundStats.IsAvailable() && Member_StatChangedDelegate.IsAvailable() && FFortMinigameStatCollection::StaticStruct()
        && FFortMinigamePlayerStats::StaticStruct() && FFortMinigamePlayerBucketStats::StaticStruct() && FFortMinigameStat::StaticStruct())
    {
        const TPair<UFunction*, FNativeFuncPtr> StatAdds[] = { { FindStaticFunction_AddStatToPlayer(), &execAddStatToPlayer },
            { FindStaticFunction_AddStatToGroup(), &execAddStatToGroup }, { FindStaticFunction_AddStatToPlayerBucket(), &execAddStatToPlayerBucket } };
        int32_t Restored = 0;
        for (const auto& [StatAdd, Exec] : StatAdds)
        {
            uint8_t* Call = StatAdd ? Finder::ImplementationCall(StatAdd) : nullptr;
            if (Call && Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Call), 1, 5)))
            {
                StatAdd->SetNativeFunc(Exec);
                ++Restored;
            }
        }
        UE_LOG(LogMinigame, Log, TEXT("Finder: AFortMinigame's stat adds (AddStatToPlayer, AddStatToGroup, AddStatToPlayerBucket): %d stripped, restored"), Restored);

        // NotifyStatEvent's adds went with them. Its body has two callers on 8.30-8.51, the exec (8.51 0x1A71B5B) and
        // UFortMinigameManager::SendStatEventWithTags (0x14D4C8F), both with the full arguments (Count at [rsp+38h]).
        UFunction* const Notify = Restored == 3 ? FindStaticFunction_NotifyStatEvent() : nullptr;
        uint8_t* const ExecCall = Notify && Member_TrackedStats.IsAvailable() && FindStaticFunction_GetBucketForPlayerState() && UFortMinigameStatFilter::StaticClass()
            && UFortMinigameStatFilter::FindStaticFunction_Matches() ? Finder::ImplementationCall(Notify) : nullptr;
        const uintptr_t Body = ExecCall ? Finder::RelativeTarget(reinterpret_cast<uintptr_t>(ExecCall), 1, 5) : 0;
        const auto Callers = Body ? Finder::CallsTo(Body, false) : decltype(Finder::CallsTo(0, false))();
        if (Body && Callers.size() <= 2 && Algo::Find(Callers, reinterpret_cast<uintptr_t>(ExecCall)))
        {
            NotifyStatEventOG = reinterpret_cast<decltype(NotifyStatEventOG)>(Body);
            int32_t Redirected = 0;
            for (const uintptr_t Call : Callers)
            {
                Redirected += Hooks::RedirectCall(L"AFortMinigame::NotifyStatEvent (stripped adds)", reinterpret_cast<uint8_t*>(Call), reinterpret_cast<void*>(&NotifyStatEventCall)) ? 1 : 0;
            }
            UE_LOG(LogMinigame, Log, TEXT("Finder: AFortMinigame::NotifyStatEvent's adds restored at %d of %llu calls (body 0x%llX)"), Redirected, Callers.size(), Body - Finder::ImageBase());
        }
        else if (Restored == 3)
        {
            UE_LOG(LogMinigame, Error, TEXT("Finder: AFortMinigame::NotifyStatEvent's adds not restored (body %s, %llu calls), so Creative stat events (creature eliminations, score) count nothing"),
                Body ? L"found" : L"not found", Callers.size());
        }

        // The players' buckets went with the same stripping (8.30+): AssignPlayersToBuckets' body (found by its own
        // warning) reads no PlayerBuckets, and its one caller is SetMinigameState's Setup. FindOrAddBucket is
        // AddMinigamePlayer's call that reads NumTeams and PlayerBuckets' Num.
        const auto AssignRefs = NotifyStatEventOG && Member_NumTeams.IsAvailable() && Member_bTeamMinigame.IsAvailable() && Member_PlayerBuckets.IsAvailable()
            && FMinigamePlayerBucket::StaticStruct() && Member_PlayerArray.IsAvailable() ? Finder::StringRefs(L"AFortMinigame::AssignPlayersToBuckets - No World!") : decltype(Finder::StringRefs(L""))();
        const uintptr_t Assign = AssignRefs.size() == 1 ? Finder::FunctionStart(AssignRefs[0]) : 0;
        const int32_t BucketsOffset = Member_PlayerBuckets.IsAvailable() ? static_cast<int32_t>(Member_PlayerBuckets.GetOffsetChecked()) : -1;
        const int32_t NumTeamsOffset = Member_NumTeams.IsAvailable() ? static_cast<int32_t>(Member_NumTeams.GetOffsetChecked()) : -1;
        // 9.00 (CL-6337466 0x1524C70) reads the buckets' Num for its "Moved player %s to bucket %d" log (idiv dword ptr
        // [rdi+890h]) but still adds nobody: stripped is touching neither the buckets' data nor their address.
        const bool bAssignStripped = Assign && !Finder::ReadsMemberAt(Assign, BucketsOffset) && !Finder::TakesMemberAddressAt(Assign, BucketsOffset);
        const auto AssignCalls = bAssignStripped ? Finder::CallsTo(Assign, false) : decltype(Finder::CallsTo(0, false))();
        uint8_t* const AddCall = bAssignStripped && FindStaticFunction_AddMinigamePlayer() ? Finder::ImplementationCall(FindStaticFunction_AddMinigamePlayer()) : nullptr;
        const uintptr_t AddBody = AddCall ? Finder::RelativeTarget(reinterpret_cast<uintptr_t>(AddCall), 1, 5) : 0;
        uintptr_t FindOrAdd = 0;
        uintptr_t FindOrAddCall = 0;
        int32_t FindOrAddMatches = 0;
        for (const auto& [Call, Target] : AddBody ? Finder::DecodedDirectCalls(AddBody) : decltype(Finder::DecodedDirectCalls(0))())
        {
            if (Target != FindOrAdd && Finder::ReadsMemberAt(Target, NumTeamsOffset) && Finder::ReadsMemberAt(Target, BucketsOffset + 8))
            {
                FindOrAdd = Target;
                FindOrAddCall = Call;
                ++FindOrAddMatches;
            }
        }
        if (AssignCalls.size() == 1 && FindOrAddMatches == 1)
        {
            AssignPlayersToBucketsOG = reinterpret_cast<decltype(AssignPlayersToBucketsOG)>(Assign);
            FindOrAddBucketOG = reinterpret_cast<decltype(FindOrAddBucketOG)>(FindOrAdd);
            const bool bAssign = Hooks::RedirectCall(L"AFortMinigame::AssignPlayersToBuckets (stripped bucket adds)", reinterpret_cast<uint8_t*>(AssignCalls[0]), reinterpret_cast<void*>(&AssignPlayersToBucketsCall));
            const bool bJoin = Hooks::RedirectCall(L"AFortMinigame::AddMinigamePlayer's FindOrAddBucket (stripped bucket add)", reinterpret_cast<uint8_t*>(FindOrAddCall), reinterpret_cast<void*>(&FindOrAddBucketCall));
            UE_LOG(LogMinigame, Log, TEXT("Finder: AFortMinigame's player buckets restored (AssignPlayersToBuckets 0x%llX %s, FindOrAddBucket 0x%llX %s)"), Assign - Finder::ImageBase(),
                bAssign ? L"redirected" : L"not redirected", FindOrAdd - Finder::ImageBase(), bJoin ? L"redirected" : L"not redirected");
        }
        else if (Assign && !bAssignStripped)
        {
            // 9.10 (CL-6639283 0x15A2180) ships AssignPlayersToBuckets whole again (its Custom, Random and Separate
            // Teams adds), and AddMinigamePlayer's bucket pick (0x15A1D90) with it, while the stat adds stay stripped.
            UE_LOG(LogMinigame, Log, TEXT("Finder: AFortMinigame's player buckets are native in this build (AssignPlayersToBuckets 0x%llX adds to PlayerBuckets)"), Assign - Finder::ImageBase());
        }
        else if (NotifyStatEventOG && Member_PlayerBuckets.IsAvailable())
        {
            UE_LOG(LogMinigame, Error, TEXT("Finder: AFortMinigame's player buckets not restored (AssignPlayersToBuckets %s, %llu calls; FindOrAddBucket %d matches), so per-team stats and Team end conditions count nothing"),
                Assign ? (bAssignStripped ? L"stripped" : L"has a body") : L"not found", AssignCalls.size(), FindOrAddMatches);
        }
    }

    // #581: the starting health and shield a game's start gives (ApplyStartingHealthAndShield), found here to be logged.
    if (StaticClass())
    {
        if (HandleStateChangedForTransitionFunction)
        {
            ResolveJoinInProgressType();
        }
        HookClassSlotNatives();
        HookLapTimeNative();
        HookVoiceNatives();
        Finder::ResolveRestartHealthAndShieldLive();
    }

    // The game mode binds its world's minigames as it binds the match's events (AFortGameModeAthena::BindMatchEvents);
    // where that came first, its world is bound here.
    for (TObjectIterator<AFortGameModeAthena> It; It; ++It)
    {
        if (!It->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) && It->GetWorld())
        {
            BindWorld(It->GetWorld());
        }
    }
#endif
}
