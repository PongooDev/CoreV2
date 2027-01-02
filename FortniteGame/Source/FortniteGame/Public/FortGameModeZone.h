#pragma once

#include "Containers/Map.h"
#include "Containers/ScriptMap.h"
#include "FortGameMode.h"
#include "GameplayEffect.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"

class AFortAIDirector;
class APlayerController;
class UPlayer;
struct FUniqueNetIdRepl;
class AFortAIGoalManager;
class AFortPlayerControllerZone;
class AFortVisibilityManager;
class UFortTaggedActorsManager;
class UEnvQueryInstanceBlueprintWrapper;
struct FFortPlayerSpawnPadPlacementData;
class UFortItemDefinition;
class UFunction;

struct FItemAndCount
{
    DefineUnrealStruct(FItemAndCount, FortniteGame)
    DefineUProperty(int32_t, Count)
    DefineUProperty(UFortItemDefinition*, Item)
};

class AFortGameModeZone : public AFortGameMode
{
    DefineUnrealClass(AFortGameModeZone, FortniteGame)
    DefineBitfieldUProperty(bAllowEnemyAIItemCacheLootDrops)

public:
    // The named weights of every loot pick in the zone (the dungeons': no ingredients, no Ward traps). Nothing in the
    // client exe reads it but its setter.
    DefineUProperty(FScriptMap, ZoneLootNamedWeightsMapOverride)
    const TMap<FName, float>* GetZoneLootNamedWeights() const
    {
        return Member_ZoneLootNamedWeightsMapOverride.IsAvailable() ? reinterpret_cast<const TMap<FName, float>*>(&GetMember_ZoneLootNamedWeightsMapOverride()) : nullptr;
    }
    // Whether an enemy may drop an item cache.
    bool AllowsEnemyAIItemCacheLootDrops() const { return !Member_bAllowEnemyAIItemCacheLootDrops.IsAvailable() || bAllowEnemyAIItemCacheLootDrops; }
    DefineUProperty(AFortAIDirector*, AIDirector)
    DefineUProperty(AFortAIGoalManager*, AIGoalManager)
    DefineUProperty(UFortTaggedActorsManager*, TaggedActorsManager)
    static bool HasTaggedActorsManager() { return StaticClass() && Member_TaggedActorsManager.IsAvailable(); }
    DefineUProperty(AActor*, ActiveSpawnPad)
    DefineUProperty(int32_t, EndOfZoneRemainTime)
    DefineUProperty(int32_t, OverrideAIDirectorIndex)
    DefineUProperty(TSubclassOf<AFortVisibilityManager>, VisibilityManagerClass)
    // What a player starts a match with (Battle Royale's: the pickaxe, the building pieces, the edit tool and the
    // materials, Athena_GameMode). No native code reads it in the shipping exe.
    DefineUStructArrayProperty(FItemAndCount, StartingItems)
    // What the game mode's HandleMatchHasStarted broadcasts as the match starts (a Blueprint delegate without parameters;
    // 3.2 0xB950B6, 5.30 0xE291AF, 5.40 0xE32C7F), after its subclasses' own part: Battle Royale's has listed the POI
    // volumes by then (AFortPoiManager::HandleMatchHasStarted).
    DefineUProperty(FMulticastScriptDelegate, OnHandleMatchHasStarted)
    static bool HasOnHandleMatchHasStarted() { return StaticClass() && Member_OnHandleMatchHasStarted.IsAvailable(); }

    // 21.40's virtual GetStartingItems(bool, AController*): what the controller starts with. Battle Royale's (8.50
    // 0xFA3A20) is StartingItems with each mutator's FortGameModeAthena_GetInventoryOverride added: Endgame's
    // AshtonInventoryMutator gives its team loadouts there. OutItems is filled from empty; the caller empties it. Only
    // where Finder::ResolveGetStartingItemsLive found the slot (builds with the Endgame mutator).
    static bool HasGetStartingItems() { return Natives::AFortGameModeZone_GetStartingItemsIndex >= 0; }
    void GetStartingItems(TStructArray<FItemAndCount>& OutItems, bool bInitialSpawn, AController* Controller);

    // From 8.x (8.51 has it; 7.40 and earlier don't): whether a dead player spectates (21.40: a BlueprintNativeEvent,
    // IsSpectatingAllowedAfterDeathInternal: bAllowSpectateAfterDeath, Athena's asking its mutators first). The zone's
    // own OnPawnDied asks it and starts the spectate timer itself (Core's StartsSpectateAfterDeathTimer).
    DefineUFunction(IsSpectatingAllowedAfterDeath)
    // The spectate timer's first delay and rate (StartSpectateAfterDeathTimer's GetSpectateAfterDeath_DelayFirst and
    // _DelayRepeating).
    DefineUProperty(float, SpectateAfterDeath_DelayFirst)
    DefineUProperty(float, SpectateAfterDeath_DelayRepeating)
private:
    // 13.30 (CL-13884634) on, the first delay is an FScalableFloat.
    static inline Reflection::FMemberInfo Member_SpectateAfterDeath_DelayFirstScalable{ &StaticReflectionOwner, TEXT("SpectateAfterDeath_DelayFirst"), 0, Reflection::EMemberKind::Struct, &FScalableFloat::StaticReflectionOwner };
public:
    static bool HasSpectateAfterDeathDelays()
    {
        return (Member_SpectateAfterDeath_DelayFirst.IsAvailable() || Member_SpectateAfterDeath_DelayFirstScalable.IsAvailable()) && Member_SpectateAfterDeath_DelayRepeating.IsAvailable();
    }
    float GetSpectateAfterDeath_DelayFirst() const
    {
        return Member_SpectateAfterDeath_DelayFirstScalable.IsAvailable()
            ? Reflection::AccessMember<FScalableFloat>(this, Member_SpectateAfterDeath_DelayFirstScalable).GetValueAtLevel(0.0f) : SpectateAfterDeath_DelayFirst;
    }
    // Whether the build's zone OnPawnDied starts the controller's spectate-after-death timer on its own handle. 21.40
    // calls it AFortPlayerControllerZone::StartSpectateAfterDeathTimer (0x14AC1DCB0, handle SpectateOnDeathHandle, not
    // reflected); 8.51 has it inline in the zone's OnPawnDied (handle +0x20B8), 9.41, 11.21 and 12.50 (0x23B0DE0, handle
    // +0x26D8) as its own function, called from that handler and the pawn's death handler (12.50 0x22E7580). Each asks
    // IsSpectatingAllowedAfterDeath, so a build with the event has the start; none before it was checked to (4.1, 6.00
    // and 7.40 have neither the event nor the start in the zone's handler).
    static bool StartsSpectateAfterDeathTimer() { return StaticClass() && FindStaticFunction_IsSpectatingAllowedAfterDeath() != nullptr; }

    // 9.00+, a Blueprint event (BP_GameModeOutpost): the effect a teammate's revive uses instead of the pawn's, or null.
    UClass* GetTeammateReviveGameplayEffectOverride();

    // The build's own virtual (Core's name; 21.40's GenerateVoiceChatChannel returns the FString instead): the
    // controller's VoiceChatChannel for its team, squad and mutators as they are now. Only where
    // Finder::ResolveVoiceChatChannelLive found the slot.
    static bool HasUpdateVoiceChatChannel() { return Natives::AFortGameModeZone_UpdateVoiceChatChannelIndex >= 0; }
    void UpdateVoiceChatChannel(AFortPlayerControllerZone* PlayerController);

    APawn* SpawnDefaultPawnFor_Implementation(AController* NewPlayer, AActor* StartSpot);
    // 21.40's names for the zone's own pad spawn, whose bodies the client builds strip (SpawnDefaultPawnFor_Implementation
    // above). GetLocationAndRotationForSpawnPad: where on the active spawn pad the player spawns, when it isn't the pad's
    // own spot. TrySpawnDefaultPawn: the player's pawn spawned there as AFortGameMode's spawn spawns one at a start spot.
    bool GetLocationAndRotationForSpawnPad(AController* Player, FVector& OutLocation, FRotator& OutRotation);
    APawn* TrySpawnDefaultPawn(AController* NewPlayer, AActor* StartSpot, const FVector& Location, const FRotator& Rotation);
    TSubclassOf<AFortAIDirector> DetermineAIDirectorClass() const;
    void CreateAIDirector();
    void PostInitializeComponents();
    APlayerController* Login(UPlayer* NewPlayer, ENetRole InRemoteRole, const FString& Portal, const FString& Options, const FUniqueNetIdRepl& UniqueId, FString& ErrorMessage);
    // 21.40's AddKnownPlayer (0x149E0AEA0; NetId by value there, Core copies an id only through its script struct): a
    // player has loaded in. A player the zone doesn't know yet sends NewPlayerHasBegunPlay and is counted in by the
    // PlayerStartupController; one it knows (a rejoin) sends PlayerReconnected. Stripped whole from the client builds
    // (12.00, 12.61 keep only RemoveKnownPlayer and CheckForAllPlayersIn), and its caller is compiled out even of 21.40's
    // exe. The ids go in the build's own unreflected KnownPlayerUniqueNetIds, which the intact RemoveKnownPlayer clears on
    // an abandon.
    void AddKnownPlayer(const FUniqueNetIdRepl& NetId, APlayerController* NewPlayer);
    // Core's: the player's controller has a pawn with its hero set up. Adds a player AddKnownPlayer held back for that.
    void OnNewPlayerPawnPossessed(APlayerController* NewPlayer);
    void FinishWorldInitialization(AFortWorldManager* WorldManager);
    FFortPlayerSpawnPadPlacementData* GetPlayerSpawnPadPlacementData();
    void PlacePlayerSpawnPad(AFortWorldManager* WorldManager);
    // The spawn pad on the placement query's spot, once the query is done: the query's OnQueryFinishedEvent calls Core's
    // native OnPlayerSpawnPadQueryFinished (execOnPlayerSpawnPadQueryFinished), which HookVTables adds to the class.
    void OnPlayerSpawnPadQueryFinished(AFortWorldManager* WorldManager, UEnvQueryInstanceBlueprintWrapper* PlacementQuery);
    // OnPlayerSpawnPadQueryFinished's native, or null where HookVTables couldn't add it (the query is then waited on with
    // a timer).
    static UFunction* GetOnPlayerSpawnPadQueryFinishedFunction() { return OnPlayerSpawnPadQueryFinishedFunction; }

    void OnZoneEnd();
    // The game's own (a UFunction): whether matchmaking may send new players here.
    DefineUFunction(SetJoinability)
    void SetJoinability(bool bMatchJoinable);

    static ptrdiff_t EndOfZoneRemainTimeOffset();
    static ptrdiff_t StartingItemsOffset();
    static ptrdiff_t ActiveSpawnPadOffset();

    static void Hook();
    static void HookVTables();
    // CreateAIDirector's restoration, in the zone's slot and at AFortGameModeAthena's Super:: call (once; HookVTables
    // calls it too). A packed build's boot queue runs after the first map's InitializeActorsForPlay, where
    // AFortGameModeZone::PostInitializeComponents makes the director, so Battle Royale also calls it from
    // UWorld::OnBeforeBeginPlay. False where the slot wasn't found.
    static bool HookCreateAIDirector();
    // Whether GameMode's Login runs Core's (its slot is LoginHK, or its own Login's Super::Login call was redirected to
    // it). False where Core's Login isn't hooked, or where a subclass's own Login doesn't call the zone's.
    static bool LoginReachesCore(const AFortGameModeZone* GameMode);

private:
    DECLARE_FUNCTION(execOnPlayerSpawnPadQueryFinished);
    static inline UFunction* OnPlayerSpawnPadQueryFinishedFunction = nullptr;

    static APawn* SpawnDefaultPawnFor_ImplementationHK(AFortGameModeZone* This, AController* NewPlayer, AActor* StartSpot);
    static AActor* PickFriendlyPlayerSpawnActorCall(AFortGameModeZone* This, AController* Player, UClass* PawnClass, TArray<AActor*>* Candidates, float DangerExclusionRadius, float ObjectiveExclusionRadius);
    static AActor* PickInitialPlayerSpawnActorCall(AFortGameModeZone* This, AController* Player, UClass* PawnClass, TArray<AActor*>* Candidates, float DangerExclusionRadius, float ObjectiveExclusionRadius);
    static AActor* PickBackupPlayerSpawnActorCall(AFortGameModeZone* This, AController* Player, UClass* PawnClass, TArray<AActor*>* Candidates, float DangerExclusionRadius, float ObjectiveExclusionRadius);

    void GatherPlayerSpawnActors(AController* Player, bool bInitialTags, bool bNearFriendlyPlayers, TArray<AActor*>& OutCandidates);
    static void FinishWorldInitializationHK(AFortGameModeZone* This, AFortWorldManager* WorldManager);
    static void SubclassFinishWorldInitializationHK(AFortGameModeZone* This, AFortWorldManager* WorldManager);
    static void CreateAIDirectorHK(AFortGameModeZone* This);
    // AFortGameModeAthena's own CreateAIDirector where the build has its Super:: call inlined away (16.00).
    static inline void (*AthenaCreateAIDirectorOG)(AFortGameModeZone* This) = nullptr;
    static void AthenaCreateAIDirectorHK(AFortGameModeZone* This);
    static inline void (*PostInitializeComponentsOG)(AFortGameModeZone* This) = nullptr;
    static void PostInitializeComponentsHK(AFortGameModeZone* This);
    static inline APlayerController* (*LoginOG)(AFortGameModeZone* This, UPlayer* NewPlayer, ENetRole InRemoteRole, const FString& Portal, const FString& Options, const FUniqueNetIdRepl& UniqueId, FString& ErrorMessage) = nullptr;
    static APlayerController* LoginHK(AFortGameModeZone* This, UPlayer* NewPlayer, ENetRole InRemoteRole, const FString& Portal, const FString& Options, const FUniqueNetIdRepl& UniqueId, FString& ErrorMessage);
};
