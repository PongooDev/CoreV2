#pragma once

#include "GameFramework/GameMode.h"
#include "GameplayTagContainer.h"
#include "Items/FortQuickBars.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Player/FortPlayerController.h"
#include "StructArray.h"
#include "UObject/AssetPtr.h"
#include "UObject/WeakObjectPtr.h"

class AActor;
class AController;
class AFortGameSession;
class AFortPlayerController;
class AFortWorldManager;
class UDataTable;
class UFortSharedMissionLists;
class UFortPlaylistManager;
class APawn;
class FScriptArray;
struct FAccountIdAndScore;
struct FPlayerScoreSettings;
template <typename T>
class TArray;

// What dying or being downed costs a player (Save the World: DBNODeathPenalty), the game mode's DeathPenaltyData.
class UFortGameDeathPenalty : public UObject
{
    DefineUnrealClass(UFortGameDeathPenalty, FortniteGame)

public:
    DefineUProperty(float, PercentHealthOnRespawn)
    static bool HasPercentHealthOnRespawn() { return Member_PercentHealthOnRespawn.IsAvailable(); }
    DefineUProperty(float, PercentShieldOnRespawn)
    static bool HasPercentShieldOnRespawn() { return Member_PercentShieldOnRespawn.IsAvailable(); }
    DefineUProperty(float, SelfResurrectDurabilityPenalty)
    DefineUProperty(float, TeammateResurrectDurabilityPenalty)
};

// 10.40 on: a build request that waits in AFortGameMode's ContestedBuildingRequests. The struct reflects no members; the
// layout is ProcessContestedBuildingRequests' reads (13.00 0x22F49C2 to 0x22F4A24, the same from 10.40 to 13.20).
struct FContestedBuildingRequest
{
    DefineUnrealStruct(FContestedBuildingRequest, FortniteGame)

    TWeakObjectPtr<AFortPlayerController> PlayerController;
    FBuildingClassData BuildingClassData;
    FVector BuildLoc;
    FRotator BuildRot;
    bool bMirrored = false;
};

static_assert(sizeof(FContestedBuildingRequest) == 0x38);

class AFortGameMode : public AGameMode
{
    DefineUnrealClass(AFortGameMode, FortniteGame)

public:
    DefineUProperty(AFortGameSession*, FortGameSession)
    DefineBitfieldUProperty(bWorldIsReady)
    // Its byte's offset where it is that byte's lowest bit, else -1.
    static ptrdiff_t WorldIsReadyOffset()
    {
        const ptrdiff_t Offset = Member_bWorldIsReady.IsAvailable() ? Member_bWorldIsReady.GetOffsetChecked() : -1;
        return Offset > 0 && Member_bWorldIsReady.GetByteMask() == 1 ? Offset : -1;
    }
    DefineUProperty(UClass*, MissionManagerClass)
    // 11.20+, the dungeons': a searched container's loot is tossed out, not given to the searcher.
    DefineUProperty(bool, bContainersForceTossLoot)
    static bool HasContainersForceTossLoot() { return Member_bContainersForceTossLoot.IsAvailable(); }
    DefineUProperty(FGameplayTagContainer, GameContextTags)
    static bool HasGameContextTags() { return Member_GameContextTags.IsAvailable(); }
    DefineUProperty(UFortSharedMissionLists*, SharedMissionLists)
    // From 1.7.2 (Battle Royale's quickbars: one harvest and five weapon slots, then the building pieces).
    DefineUProperty(bool, bOverrideQuickBars)
    DefineUStructProperty(FQuickBarData, QuickBarDefinitions)
    // The match's playlist (Battle Royale: 2 solo, 10 duo, 9 squad), what the game mode records its winners with.
    DefineUProperty(int32_t, CurrentPlaylistId)
    // The playlist's name with its id (SetCurrentPlaylistName sets both), the matchmaking service's bucket of the match
    // the server was assigned ("Fortnite:Fortnite:<netcl>:0:<region>:<playlist>...", which the game session keeps here
    // from the assignment) and the game mode's playlists.
    DefineUProperty(FName, CurrentPlaylistName)
    static bool HasCurrentPlaylistName() { return Member_CurrentPlaylistName.IsAvailable(); }
    DefineUProperty(FString, CurrentBucketId)
    // From 8.00 (config): the playlists a dedicated server registers for with the matchmaking service, and those it
    // won't take. AFortGameSessionDedicated's bucket patterns (10.40 0x17DD5F0) are "<netcl>:<hotfix>:<region>:<playlist>:**"
    // per playlist served (any playlist, "...:**", without one) and "*:*:*:<playlist>:**" excluded per playlist excluded.
    DefineUProperty(TArray<FString>, PlaylistsToServe)
    DefineUProperty(TArray<FString>, PlaylistsToExclude)
    // Before 9.00 (8.51 +0x448). 9.00 moved it to UFortGameInstance::PlaylistManager: use GetPlaylistManager.
    DefineUProperty(UFortPlaylistManager*, PlaylistManager)
    // From 4.0 the game mode keeps the asset's path in DefaultDeathPenaltyData and the loaded asset in DeathPenaltyData.
    DefineUProperty(TAssetPtr<UFortGameDeathPenalty>, DefaultDeathPenaltyData)
    DefineUProperty(UFortGameDeathPenalty*, DeathPenaltyData)
    // A Blueprint's stand-in for DeathPenaltyData (9.00's Wargames: IronCityMission_Parent sets IronCityDeathPenalty
    // while a Wargame runs, and clears it at the end).
    DefineUProperty(UFortGameDeathPenalty*, DeathPenaltyDataOverride)

private:
    // Before 4.0, DeathPenaltyData was the asset's path (a TAssetPtr), with no DefaultDeathPenaltyData.
    static inline Reflection::FMemberInfo Member_DeathPenaltyDataPath{ &StaticReflectionOwner, TEXT("DeathPenaltyData"), sizeof(TAssetPtr<UFortGameDeathPenalty>), Reflection::EMemberKind::Value, nullptr, Reflection::SoftPathGrowth<TAssetPtr<UFortGameDeathPenalty>> };

public:
    // The death penalty (Save the World's resurrect durability costs), loading it from its path if need be; null when
    // the game mode has none.
    UFortGameDeathPenalty* GetDeathPenaltyData();
    // The playlists: the game mode's PlaylistManager, from 9.00 the world's game instance's (9.00 0x1375970:
    // GetWorld()->OwningGameInstance +0x800). Null without one.
    UFortPlaylistManager* GetPlaylistManager() const;
    // The server's share of the playlists that run on a map of their own (10.40's The Combine: Athena_Crucible; 12.00's
    // Creative: Creative_NoApollo_Terrain): a server on such a map serves only its playlists, any other server excludes
    // The Combine.
    void SetPlaylistsToServe();
    // The mesh network node of the server pool that runs this map's playlists (12.50's Party Royale: Edge), set before
    // the map's actors begin play (UWorld::OnBeforeBeginPlay), and the world's game state's MeshNetworkStatus once it has one.
    static void SetServerMeshNode(UWorld* World);

    TSubclassOf<AGameSession> GetGameSessionClass() const;
    APawn* SpawnDefaultPawnFor_Implementation(AController* NewPlayer, AActor* StartSpot);
    void FinishWorldInitialization(AFortWorldManager* WorldManager);
    void SetBadgeScores();
    // Scores the players and grants it. Before 5.21 the game sends it as EarnScore; 5.21 (EndMatch) has no such send,
    // so the scores go in OutPlayersAndScores for EndMatch to carry.
    void SendEarnScore(TStructArray<FAccountIdAndScore>* OutPlayersAndScores = nullptr);
    UFortSharedMissionLists* GetSharedMissionLists();
    // The location tags of where Actor is (Battle Royale's POI volumes: Athena.Location.POI.FlushFactory...), added to
    // OutTags, as the stat senders add them to their events. Nothing on builds before 3.0 or outside Battle Royale.
    void GetPoiTagsFor(AActor* Actor, FGameplayTagContainer& OutTags);
    // The game mode's own quickbars (1.7.2's native quickbar setup, 0x6813D0, reads them before GameData's).
    bool OverridesQuickBars();
    // The loot tables the loot rolls read (from 5.21; 21.40's names): the game mode's virtuals, the game data's tables,
    // and in Battle Royale the game state's playlist's LootTierData and LootPackages while it has them
    // (AFortGameModeAthena's overrides). HasLootDataTables: whether the build has them (Finder::ResolveLootDataTablesLive);
    // before 5.21 ApplyPlaylistDataTables copies the playlist's rows into the game data's tables instead.
    static bool HasLootDataTables();
    void GetLootTierDataTables(TArray<UDataTable*>& OutLootTierDataTables);
    void GetLootPackageDataTables(TArray<UDataTable*>& OutLootPackageDataTables);
    const FQuickBarData& GetQuickBarDefinition(EFortQuickBars InQuickBar) const
    {
        const FQuickBarData& Definitions = QuickBarDefinitions;
        const uint8_t* Definition = reinterpret_cast<const uint8_t*>(&Definitions) + static_cast<size_t>(InQuickBar) * FQuickBarData::StaticStruct()->GetStructureSize();
        return *reinterpret_cast<const FQuickBarData*>(Definition);
    }

    // 10.40 on: queues a build where a piece was destroyed less than fort.WallReplacementCooldown ago, for
    // ProcessContestedBuildingRequests to pick the winner once that time is over. False where it can be built at once.
    // Core's name: Epic's own queueing went with ServerCreateBuildingActor_Implementation.
    bool AddContestedBuildingRequest(AFortPlayerController* PlayerController, const FBuildingClassData& BuildingClassData, const FVector& BuildLoc, const FRotator& BuildRot, bool bMirrored);

    // Core's: the id of the game session the server has registered, as text; empty without one, or before the zone end finder has run.
    static FString GetGameSessionId(UWorld* World);
    static bool ShouldPlayerEarnScore(AFortPlayerController* PlayerController);
    static int32_t GetPlayerBadgesScore(AFortPlayerController* PlayerController);
    // GetPlayersAndScores' entries, which 16.00 no longer builds. OldTotalScore and TotalScore: both stats' sums over the zone's
    // NumPlayers players before it ran.
    void AddPlayersAndScores(TStructArray<FAccountIdAndScore>& OutPlayersAndScores, const FPlayerScoreSettings& Settings, int32_t NumPlayers, int32_t OldTotalScore, int32_t TotalScore);
    static void SendEarnScoreCommand(AFortPlayerController* SendingPlayer, const TStructArray<FAccountIdAndScore>& PlayersAndScores);

    static void Hook();
    static void HookCallSites();

private:
    static void HookContestedBuildingRequests();
    // 21.40's name. 10.40 to 15.50 have it but for its create calls; on 16.00 nothing of use is left of it.
    void ProcessContestedBuildingRequests();
    static void ProcessContestedBuildingRequestsCall(AFortGameMode* This);
    static TSubclassOf<AGameSession>* GetGameSessionClassHK(const AFortGameMode* This, TSubclassOf<AGameSession>* Result);
    static void ResizeGrowPlayersAndScoresCall(FScriptArray* PlayersAndScores, int32_t OldNum);
    static void* MakeEarnScoreContextCall(void* Result, void* Players);

    static inline FScriptArray* PendingPlayersAndScores = nullptr;
};
