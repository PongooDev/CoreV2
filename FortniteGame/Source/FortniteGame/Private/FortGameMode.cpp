#include "pch.h"
#include "FortGameMode.h"
#include "Building/BuildingSMActor.h"
#include "Building/BuildingStructuralSupportSystem.h"
#include "Containers/Map.h"
#include "Containers/ScriptArray.h"
#include "CoreGlobals.h"
#include "Creative/FortCreativePortalManager.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Finder.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "STW/GameDataSTW.h"
#include "FortGameInstance.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Hooks.h"
#include "Log.h"
#include "MeshNetworkSubsystem.h"
#include "Misc/CommandLine.h"
#include "Missions/FortSharedMissionLists.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Online/FortGameSessionDedicated.h"
#include "Online/FortMcpProfileCampaign.h"
#include "Player/FortPlayerController.h"
#include "Player/FortPlayerState.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Quests/FortQuestManager.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "Templates/SharedPointer.h"
#include "UObject/CoreOnline.h"
#include "UObject/ObjectKey.h"
#include "UObject/UObjectGlobals.h"
#include "Templates/UnrealTemplate.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

namespace
{
    struct FPlayerControllerArrayView
    {
        AFortPlayerController** Data;
        int32_t Num;
    };
}

FString AFortGameMode::GetGameSessionId(UWorld* World)
{
    UGameInstance* GameInstance = World ? static_cast<UGameInstance*>(World->OwningGameInstance) : nullptr;
    const TSharedPtr<const FUniqueNetId> SessionId = GameInstance ? GameInstance->GetGameSessionId() : TSharedPtr<const FUniqueNetId>();
    return SessionId.IsValid() && SessionId->IsValid() ? SessionId->ToString() : FString();
}

namespace
{
    struct FPlaylistMap
    {
        const wchar_t* PlaylistName;
        const wchar_t* MapPackage;
        // Whether servers on other maps exclude the playlist, as Epic's other pools did.
        bool bExcludedElsewhere;
        // The pool's MeshNode= ("edge"), or null for a pool outside the mesh network.
        const wchar_t* MeshNode;
    };
}

// Playlists whose map isn't the server's default one. Epic ran them on server pools started on that map with
// PlaylistsToServe set, the other pools excluding them: server settings, not in the build (no playlist field, asset or
// ini names the map). The Combine's map has the course and its player starts (FortPlayerStart*).
// Creative (CoreV2 #1109): from 12.00 (CL-11556442) the paks have Creative_NoApollo_Terrain (11.31 has none), Creative's
// persistent map without the Battle Royale island; 12.00's DefaultGame.ini cooks it as a Map primary asset, and nothing
// else in the build names it (12.30 CL-12624643: no string in the exe, Playlist_PlaygroundV2 has only AdditionalLevels).
// The hub its AdditionalLevels stream sits at the world's centre on 12.30 (CreativeHub_S11_01_Creative_Spawns'
// FortPlayerStartCreative_01 at 6276, 2466), which on Apollo_Terrain is the middle of the island. Battle Royale servers
// keep taking Creative parties, as they did before Creative servers ran here (Core-Backend sends a playlist's tickets
// to a server serving it first); a server started on that map takes only Creative.
// Party Royale (12.50 CL-13137020): Playlist_Papaya (and its 32/64-player variants) names no map, only
// PlayspacePluginsToLoad PapayaHub, whose playspace and logic expect the Papaya island; on Apollo_Terrain it would be a
// Battle Royale match. Started on Apollo_Papaya the build picks its own Playspace_GameMode_C and streams the
// PapayaGameplay overlays, so other servers exclude it. Its pool was a mesh network Edge (CoreV2 #1159): 12.50's session
// handles the Papaya shows' mesh event "PapayaShowOpen" (0x23E0480), and the stage screen (BP_VideoMeshTrigger "Papaya2")
// plays only on a mesh node.
// The Zero Crisis Finale (16.00 CL-15685441): the first playlist that names its map (PreloadPersistentLevel), for the client
// to load early; nothing on the server reads it.
static constexpr FPlaylistMap PlaylistMaps[] =
{
    { L"Playlist_Crucible_Solo", L"/Game/Athena/Maps/Crucible/Athena_Crucible", true, nullptr },
    { L"Playlist_PlaygroundV2", L"/Game/Creative/Maps/Creative_NoApollo_Terrain", false, nullptr },
    { L"Playlist_Papaya", L"/Game/Athena/Apollo/Maps/Special/Papaya/Apollo_Papaya", true, L"edge" },
    { L"Playlist_PapayaSmall", L"/Game/Athena/Apollo/Maps/Special/Papaya/Apollo_Papaya", true, L"edge" },
    { L"Playlist_PapayaBig", L"/Game/Athena/Apollo/Maps/Special/Papaya/Apollo_Papaya", true, L"edge" },
    { L"Playlist_Yogurt", L"/Yogurt/Levels/Apollo_Terrain_Yogurt", true, nullptr },
};

// Whether a server on MapPackage serves only Entry's playlist: started on its map, or Creative's on the Battle Royale map
// with -CoreCreativeBattleRoyaleIsland.
static bool ServesOnly(const FPlaylistMap& Entry, const FString& MapPackage)
{
    if (AFortCreativePortalManager::HasBattleRoyaleIsland() && _wcsicmp(Entry.PlaylistName, L"Playlist_PlaygroundV2") == 0)
    {
        return true;
    }
    return MapPackage.Len() > 0 && _wcsicmp(*MapPackage, Entry.MapPackage) == 0;
}

void AFortGameMode::SetPlaylistsToServe()
{
    UWorld* World = GetWorld();
    const FString MapPackage = World ? World->GetOutermost()->GetName() : FString();
    if (!Member_PlaylistsToServe.IsAvailable() || !Member_PlaylistsToExclude.IsAvailable())
    {
        // 12.30 (CL-12624643) drops both members: AFortGameSessionDedicatedAthena::GetServerMatchmakingBucketIdsV2
        // (0x208B980) reads the lists from the server's command line instead (FParse::Value "ServesPlaylists=" and
        // "ExcludesPlaylists=", comma-separated, each name checked against the playlists in content), and without a valid
        // one it ends the server with a fatal error ("shipping servers require at least one included or excluded playlist")
        // as the session registers. Epic's fleet started its servers with them; Core adds them to FCommandLine.
        static const bool bReadsCommandLine = !Finder::StringRefs(L"ExcludesPlaylists=").empty();
        if (!bReadsCommandLine)
        {
            return;
        }
        // FParse::Value reads the first switch of a name only, so each list goes in one switch, quoted: the session
        // reads it with bShouldStopOnSeparator (12.60 0x7FF617AF9D10 -> FParse::Value 0x7FF61864A880), which ends an
        // unquoted value at its first ',' and a quoted one at the closing quote, then splits it on ','. Unquoted, a
        // Battle Royale server excluded Playlist_Crucible_Solo alone and took Party Royale's tickets.
        FString Serves;
        FString Excludes;
        for (const FPlaylistMap& Entry : PlaylistMaps)
        {
            const bool bOnItsMap = ServesOnly(Entry, MapPackage);
            if (!bOnItsMap && !Entry.bExcludedElsewhere)
            {
                continue;
            }
            FString& List = bOnItsMap ? Serves : Excludes;
            if (List.Len() > 0)
            {
                List += L",";
            }
            List += Entry.PlaylistName;
        }
        // Core's: a server with the Battle Royale island serves Creative like any other, so Core-Backend couldn't tell the
        // two apart. This one names the playlist whose levels it runs on (SetBattleRoyaleIslandLevels, so the build has it)
        // among the excluded: it takes no such party anyway, and the backend knows it from its registration.
        if (AFortCreativePortalManager::HasBattleRoyaleIsland())
        {
            Excludes += Excludes.Len() > 0 ? L",Playlist_BattleLab" : L"Playlist_BattleLab";
        }
        if (Serves.Len() > 0)
        {
            FCommandLine::AddSwitch(*FString::Printf(L"ServesPlaylists=\"%s\"", *Serves));
        }
        if (Excludes.Len() > 0)
        {
            FCommandLine::AddSwitch(*FString::Printf(L"ExcludesPlaylists=\"%s\"", *Excludes));
        }
        return;
    }

    // Epic's server ini set both lists (config properties) on AFortGameMode's class default object before any Blueprint
    // game mode class loaded. Set on the class defaults afterwards, they don't reach the game modes spawned next: a cooked
    // Blueprint class copies its arrays by a list of elements made as it loads (UBlueprintGeneratedClass::
    // InitPropertiesFromCustomList, 11.10 CL-9901083 0x3147860, arrays 0x31472D0), when both were empty. The server
    // restarts its world after each match, and that world's session registered with no exclusion (CoreV2 #907). So each
    // world's game mode gets them.
    for (const FPlaylistMap& Entry : PlaylistMaps)
    {
        const bool bOnItsMap = ServesOnly(Entry, MapPackage);
        if (!bOnItsMap && !Entry.bExcludedElsewhere)
        {
            continue;
        }
        TArray<FString>& List = bOnItsMap ? GetMember_PlaylistsToServe() : GetMember_PlaylistsToExclude();
        bool bListed = false;
        for (int32_t Index = 0; Index < List.Num() && !bListed; ++Index)
        {
            bListed = _wcsicmp(*List[Index], Entry.PlaylistName) == 0;
        }
        if (!bListed)
        {
            List.Add(FString(Entry.PlaylistName));
        }
        UE_LOG(LogFort, Log, TEXT("Matchmaking: %s %s (%s), on %s"), bOnItsMap ? L"this server serves only" : L"this server excludes", Entry.PlaylistName, Entry.MapPackage,
            MapPackage.Len() > 0 ? *MapPackage : L"no map");
    }
}

#if WITH_SERVER_CODE
// 13.00 (CL-13649278, CoreV2 #1203): Party Royale's two placed BP_VideoMeshTriggers have an empty ScreenName, and a
// client's screen (Athena_Prop_Video_Stream_Trigger1, SetupMeshTrigger) binds only to the trigger that has its own name,
// "Papaya1" (the theatre, BP_Papaya_Screen_01) or "Papaya2" (the main stage, BP_Papaya_Screen_02): the calendar's plays
// reached the client and no screen heard them. In that build ScreenName is replicated and the mesh root's events set it
// (RootPlayVideo's ScreenName); 12.50's and 13.20's maps name the triggers and are left alone. Core has no root, so its
// Edge names them through the Blueprint's own RootDisableLoopVideo: it sets ScreenName, marks it dirty and leaves LoopVideo
// at its default, and unlike RootPlayVideo starts nothing (the calendar's GalPromo does).
// The names are literals in the screens' bytecode, which only clients run, so there is no property to read them from.
// Either trigger may have either name: both are always relevant, they differ only in location, and no screen reads that.
static void NameVideoMeshTriggers(UWorld* World)
{
    UClass* TriggerClass = FindObject<UClass>(nullptr, L"/Game/Movies/Season5/Blueprints/BP_VideoMeshTrigger.BP_VideoMeshTrigger_C");
    UProperty* ScreenName = TriggerClass ? TriggerClass->FindPropertyByName(FName(L"ScreenName", FNAME_Find)) : nullptr;
    if (!ScreenName || static_cast<size_t>(ScreenName->ElementSize) != sizeof(FString))
    {
        return;
    }
    TArray<FString> Names;
    Names.Add(FString(L"Papaya1"));
    Names.Add(FString(L"Papaya2"));
    TArray<AActor*> Unnamed;
    for (AActor* Trigger : UGameplayStatics::GetAllActorsOfClass(World, TriggerClass))
    {
        const FString& Name = *reinterpret_cast<const FString*>(reinterpret_cast<const uint8_t*>(Trigger) + ScreenName->GetOffset_ForInternal());
        if (Name.IsEmpty())
        {
            Unnamed.Add(Trigger);
        }
        else
        {
            Names.RemoveSingle(Name);
        }
    }
    for (int32_t Index = 0; Index < Unnamed.Num() && Index < Names.Num(); ++Index)
    {
        AActor* Trigger = Unnamed[Index];
        Reflection::FParams Params(Trigger->FindFunction(FName(L"RootDisableLoopVideo", FNAME_Find)), true);
        if (Params.Set(L"ScreenName", Names[Index]) && Params.Call(Trigger))
        {
            const FString& Name = *reinterpret_cast<const FString*>(reinterpret_cast<const uint8_t*>(Trigger) + ScreenName->GetOffset_ForInternal());
            UE_LOG(LogFort, Log, TEXT("Mesh network: %s had no screen, it plays on \"%s\" now"), *Trigger->GetName(), *Name);
        }
    }
}
#endif

void AFortGameMode::SetServerMeshNode(UWorld* World)
{
#if WITH_SERVER_CODE
    // Epic's fleet started the pool with MeshNode=, which AFortGameSessionDedicated::RegisterServer (12.50 vtable slot 256,
    // 0x210F520: FParse::Value(FCommandLine, "MeshNode=")) passes to SetMeshNodeType (slot 254, 0x2136B50). That one
    // needs -EnableMeshNetwork and a parent to connect its edge's beacon to, which a Core server hasn't, so Core sets the
    // game instance's node type itself, before the map's actors begin play (UWorld::OnBeforeBeginPlay: LoadMap's Listen,
    // before the game mode and game state exist), and stands connected to a root.
    const FString MapPackage = World ? World->GetOutermost()->GetName() : FString();
    const wchar_t* MeshNode = nullptr;
    for (const FPlaylistMap& Entry : PlaylistMaps)
    {
        if (Entry.MeshNode && MapPackage.Len() > 0 && _wcsicmp(*MapPackage, Entry.MapPackage) == 0)
        {
            MeshNode = Entry.MeshNode;
            break;
        }
    }
    UMeshNetworkSubsystem* Mesh = MeshNode && UMeshNetworkSubsystem::HasNodeType() ? UMeshNetworkSubsystem::Get(World) : nullptr;
    if (!Mesh || _wcsicmp(MeshNode, L"edge") != 0)
    {
        return;
    }
    if (Mesh->GetMeshNetworkNodeType() == EMeshNetworkNodeType::Unknown)
    {
        Mesh->SetMeshNetworkNodeType(EMeshNetworkNodeType::Edge);
        Mesh->SetConnectedToRoot(true);
        UE_LOG(LogFort, Log, TEXT("Mesh network: this server is its pool's Edge node (MeshNode=%s), before the map begins play"), MeshNode);
    }
    if (Mesh->GetMeshNetworkNodeType() != EMeshNetworkNodeType::Edge)
    {
        return;
    }
    // Called again once the world is ready (AFortGameModeZone::FinishWorldInitialization): each world's game state gets
    // what the clients learn of their server's node (OnRep_MeshNetworkStatus); the node type outlives the world.
    AFortGameStateAthena* GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    if (GameState && AFortGameStateAthena::HasMeshNetworkStatus())
    {
        FMeshNetworkStatus& Status = GameState->MeshNetworkStatus;
        Status.bEnabled = true;
        Status.bConnectedToRoot = Mesh->bConnectedToRoot;
        Status.GameServerNodeType = static_cast<uint8_t>(EMeshNetworkNodeType::Edge);
        NameVideoMeshTriggers(World);
    }
#endif
}

TSubclassOf<AGameSession> AFortGameMode::GetGameSessionClass() const
{
    if (IsRunningDedicatedServer())
    {
        return AFortGameSessionDedicated::StaticClass();
    }

    return AFortGameSession::StaticClass();
}

APawn* AFortGameMode::SpawnDefaultPawnFor_Implementation(AController* NewPlayer, AActor* StartSpot)
{
    return Natives::AFortGameMode_SpawnDefaultPawnFor(this, NewPlayer, StartSpot);
}

void AFortGameMode::FinishWorldInitialization(AFortWorldManager* WorldManager)
{
    Natives::AFortGameMode_FinishWorldInitialization(this, WorldManager);
}

bool AFortGameMode::OverridesQuickBars()
{
    return Member_bOverrideQuickBars.IsAvailable() && bOverrideQuickBars;
}

bool AFortGameMode::HasLootDataTables()
{
    // Looked for once, the first time a loot roll asks for its tables; only where a playlist names its own (3.5 on).
    // 10.10 (CL-7955722) has no UFortGameData::LootTierDataTables (UGameDataBR and UGameDataSTW hold them).
    static const bool bHas = UFortPlaylist::HasLootTables()
        && Finder::ResolveLootDataTablesLive(UFortGameData::HasLootTierDataTablesMember() ? UFortGameData::LootTierDataTablesOffset() : -1, UFortPlaylist::LootTierDataOffset(), UFortPlaylist::LootPackagesOffset());
    return bHas;
}

void AFortGameMode::GetLootTierDataTables(TArray<UDataTable*>& OutLootTierDataTables)
{
    // The build's own, intact: AFortGameModeAthena's (6.02 0xBCB900) adds the game state's playlist's LootTierData, and
    // when that gives none, AFortGameMode's (0xE43050) the game data's LootTierDataTables.
    if (HasLootDataTables())
    {
        CallVirtual<void>(this, Natives::AFortGameMode_GetLootTierDataTablesIndex, &OutLootTierDataTables);
    }
}

void AFortGameMode::GetLootPackageDataTables(TArray<UDataTable*>& OutLootPackageDataTables)
{
    // AFortGameModeAthena's (6.02 0xBCB830) the playlist's LootPackages, else AFortGameMode's (0xE43030) the game data's.
    if (HasLootDataTables())
    {
        CallVirtual<void>(this, Natives::AFortGameMode_GetLootPackageDataTablesIndex, &OutLootPackageDataTables);
    }
}

UFortSharedMissionLists* AFortGameMode::GetSharedMissionLists()
{
    if (!SharedMissionLists)
    {
        // 10.10 (CL-7955722) keeps the class in UGameDataSTW.
        UFortAssetManager& AssetManager = UFortAssetManager::Get();
        UGameDataSTW* GameDataSTW = AssetManager.GetGameDataSTW();
        UFortGameData* GameData = GameDataSTW ? nullptr : AssetManager.GetGameData();
        UClass* SharedMissionListsClass = GameDataSTW ? GameDataSTW->SharedMissionListsClass.LoadSynchronous() : GameData ? GameData->GetSharedMissionListsClass() : nullptr;
        if (SharedMissionListsClass && SharedMissionListsClass->IsChildOf(UFortSharedMissionLists::StaticClass()))
        {
            SharedMissionLists = static_cast<UFortSharedMissionLists*>(SharedMissionListsClass->GetDefaultObject());
        }
        else
        {
            SharedMissionLists = NewObject<UFortSharedMissionLists>(StaticFindObject(nullptr, nullptr, L"/Engine/Transient"), UFortSharedMissionLists::StaticClass());
            UE_LOG(LogFort, Warning, TEXT("nullptr Shared Missions Lists class specified by Game Data; created default Shared Mission Lists anyway, but some settings may be missing."));
        }
    }
    return SharedMissionLists;
}

void AFortGameMode::GetPoiTagsFor(AActor* Actor, FGameplayTagContainer& OutTags)
{
#if WITH_SERVER_CODE
    if (Actor && Finder::ResolveGetPoiTagsForLive())
    {
        CallVirtual<void>(this, Natives::AFortGameMode_GetPoiTagsForIndex, Actor, &OutTags);
    }
#endif
}

void AFortGameMode::SetBadgeScores()
{
    if (Natives::AFortGameMode_SetBadgeScores || Finder::ResolveBadgeScoresLive())
    {
        Natives::AFortGameMode_SetBadgeScores(this);
    }
}

// What 13.20's AFortGameMode::GetPlayersAndScores (0x2368930) takes by reference: what each score category is multiplied by
// (stats 30, 31 and 32) and the most each may be before the player's entry is marked (its byte +0x19, set at 0x2368D54).
// SendEarnScore (0x23733A0) passes these values. The struct isn't reflected, so its name is Core's.
struct FPlayerScoreSettings
{
    float CombatScoreMultiplier = 1.0f;
    float BuildingScoreMultiplier = 1.0f;
    float UtilityScoreMultiplier = 1.0f;
    uint8_t Unread[0x18] = {};
    int32_t CombatScoreLimit = INT32_MAX;
    int32_t BuildingScoreLimit = INT32_MAX;
    int32_t UtilityScoreLimit = INT32_MAX;
};
static_assert(sizeof(FPlayerScoreSettings) == 0x30 && offsetof(FPlayerScoreSettings, CombatScoreLimit) == 0x24);

static AFortPlayerStateZone* GetScoredPlayerState(const AFortPlayerController* PlayerController)
{
    return PlayerController ? Cast<AFortPlayerStateZone>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState))) : nullptr;
}

// 15.21's second loop (0x26E1FF3): the score the players made together since the last grant, by GroupScoreRates, for each of them, and
// their own badges.
void AFortGameMode::AddPlayersAndScores(TStructArray<FAccountIdAndScore>& OutPlayersAndScores, const FPlayerScoreSettings& Settings, int32_t NumPlayers, int32_t OldTotalScore, int32_t TotalScore)
{
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    const UGameDataSTW* const GameDataSTW = UFortAssetManager::Get().GetGameDataSTW();
    const float GroupScoreRate = GameDataSTW ? GameDataSTW->GetGroupScoreRate(NumPlayers) : 1.0f;
    for (FConstPlayerControllerIterator Iterator = World->GetPlayerControllerIterator(); Iterator; ++Iterator)
    {
        AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Iterator->Get()));
        if (!PlayerController || !ShouldPlayerEarnScore(PlayerController))
        {
            continue;
        }
        FAccountIdAndScore& Entry = OutPlayersAndScores.AddDefaulted();
        const FUniqueNetIdRepl& UniqueId = static_cast<APlayerState*>(PlayerController->PlayerState)->UniqueId;
        Entry.AccountId = UniqueId.ToString();
        Entry.TotalScore = static_cast<int32_t>(static_cast<double>(TotalScore - OldTotalScore) * GroupScoreRate) + GetPlayerBadgesScore(PlayerController);
        Entry.bCriticalMatchBonus = static_cast<bool>(PlayerController->bShouldReceiveCriticalMatchBonus);
        if (AFortPlayerStateZone* const PlayerState = GetScoredPlayerState(PlayerController))
        {
            const int32_t Combat = PlayerState->GetStat(EFortReplicatedStat::GetCombatScore(), false);
            const int32_t Utility = PlayerState->GetStat(EFortReplicatedStat::GetUtilityScore(), false);
            const int32_t Building = PlayerState->GetStat(EFortReplicatedStat::GetBuildingScore(), false);
            const int32_t CombatAndUtility = static_cast<int32_t>(static_cast<float>(static_cast<int32_t>(Combat * Settings.CombatScoreMultiplier)) + Utility * Settings.UtilityScoreMultiplier);
            Entry.IndividualContribution = static_cast<int32_t>(CombatAndUtility + Building * Settings.BuildingScoreMultiplier);
            Entry.bIsLeecherExempt = Combat > Settings.CombatScoreLimit || Utility > Settings.UtilityScoreLimit || Building > Settings.BuildingScoreLimit;
        }
    }
#endif
}

void AFortGameMode::SendEarnScore(TStructArray<FAccountIdAndScore>* OutPlayersAndScores)
{
    const bool bScoresForEndMatch = Natives::AFortGameMode_GetPlayersAndScores && Natives::AFortGameMode_GrantScoreRewardIndex >= 0;
    if (Natives::AFortGameMode_SendEarnScoreIndex < 0 && !bScoresForEndMatch)
    {
        return;
    }

#if WITH_SERVER_CODE
    // From 1.7.2 every score grant (GrantScoreReward, 1.8 0x58A960) first gives each player in the world a placeholder
    // ExperienceDelta (-1s, NotFinal or Final), and each earnScore notification fills the player's first unfilled one
    // (0x840910); the results screen waits until the last delta is a filled Final one (IsDataFinalized, 0x2F1A940).
    // AFortGameMode::OnEndOfDay (slot 0x137, bound to the time of day manager's end of day by SetTimeOfDayManager,
    // 0x5E8F50) grants non-final, but its per-player check is the same stripped stub (32 C0 C3) as SendEarnScore's and
    // the grant's EarnScore send (the call at its end, 0x58AD88) is an empty function, so those placeholders are never
    // filled. A mission that ran past the end of a day left each player a NotFinal placeholder in front of the Final one,
    // and the zone end's earnScore filled that instead. The player the EarnScore went through also gets an empty
    // earnScore in their EndPrimaryMission response (Core-Backend), which filled their Final delta, but every other
    // player got only theirs and their results screen never showed (issue #121). Nothing will fill those placeholders,
    // so take them out first and the zone end's notification fills the Final one.
    UWorld* const World = GetWorld();
    for (FConstPlayerControllerIterator Iterator = World->GetPlayerControllerIterator(); Iterator; ++Iterator)
    {
        APlayerController* const PlayerController = Iterator->Get();
        APlayerState* const PlayerState = PlayerController ? static_cast<APlayerState*>(PlayerController->PlayerState) : nullptr;
        AFortPlayerState* FortPlayerState = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(PlayerState));
        if (const int32_t Removed = FortPlayerState ? FortPlayerState->RemoveUnscoredExperienceDeltas() : 0)
        {
            UE_LOG(LogFort, Log, TEXT("SendEarnScore: took out %d experience delta(s) of %s that no EarnScore was sent for"), Removed, *PlayerController->GetName());
        }
    }
#endif

    if (bScoresForEndMatch)
    {
        // 5.21's SendEarnScore(bIsFinal) (slot 0x140, 0xE07650) has the scores built (0xDF6220) and granted (slot 0x13A,
        // the ExperienceDelta placeholders the earnScore notifications fill), and sends nothing: each player's score
        // goes in their EndMatch entry (AFortMissionManager::OnZoneEnd).
        TStructArray<FAccountIdAndScore> PlayersAndScores;
        if (Natives::AFortGameMode_bGetPlayersAndScoresTakesSettings)
        {
            const FPlayerScoreSettings Settings;
            using FGetPlayersAndScores = void (*)(AFortGameMode* This, FScriptArray* OutPlayersAndScores, const FPlayerScoreSettings& Settings);
#if WITH_SERVER_CODE
            // The build's part makes the total score the old one, so both are read before it.
            int32_t NumPlayers = 0;
            int32_t OldTotalScore = 0;
            int32_t TotalScore = 0;
            for (FConstPlayerControllerIterator Iterator = World->GetPlayerControllerIterator(); Natives::AFortGameMode_bGetPlayersAndScoresReturnsNone && Iterator; ++Iterator)
            {
                if (AFortPlayerStateZone* const PlayerState = GetScoredPlayerState(Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Iterator->Get()))))
                {
                    OldTotalScore += PlayerState->GetStat(EFortReplicatedStat::GetOldTotalScore(), false);
                    TotalScore += PlayerState->GetStat(EFortReplicatedStat::GetTotalScore(), false);
                    ++NumPlayers;
                }
            }
#endif
            reinterpret_cast<FGetPlayersAndScores>(Natives::AFortGameMode_GetPlayersAndScores)(this, &PlayersAndScores, Settings);
#if WITH_SERVER_CODE
            if (Natives::AFortGameMode_bGetPlayersAndScoresReturnsNone)
            {
                AddPlayersAndScores(PlayersAndScores, Settings, NumPlayers, OldTotalScore, TotalScore);
            }
#endif
        }
        else
        {
            Natives::AFortGameMode_GetPlayersAndScores(this, &PlayersAndScores, 1.0f, 1.0f, 1.0f);
        }
        CallVirtual<void>(this, Natives::AFortGameMode_GrantScoreRewardIndex, static_cast<const TStructArray<FAccountIdAndScore>*>(&PlayersAndScores), true);
        for (int32_t Index = 0; Index < PlayersAndScores.Num(); ++Index)
        {
            const FAccountIdAndScore& Entry = PlayersAndScores[Index];
            UE_LOG(LogFort, Log, TEXT("SendEarnScore: %s total score %d, critical match bonus %s (for EndMatch)"), *static_cast<const FString&>(Entry.AccountId), static_cast<int32_t>(Entry.TotalScore),
                (static_cast<bool>(Entry.bCriticalMatchBonus)) ? TEXT("true") : TEXT("false"));
        }
        if (OutPlayersAndScores)
        {
            Swap(static_cast<FScriptArray&>(*OutPlayersAndScores), static_cast<FScriptArray&>(PlayersAndScores));
        }
        PlayersAndScores.Empty();
        return;
    }

    PendingPlayersAndScores = nullptr;
    // bIsFinal: 1.7.2's SendEarnScore(bool) only builds the EarnScore context when it is set; 1.1 and 1.2 ignore it.
    CallVirtual<void>(this, Natives::AFortGameMode_SendEarnScoreIndex, true);
    PendingPlayersAndScores = nullptr;
}

bool AFortGameMode::ShouldPlayerEarnScore(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    APlayerState* PlayerState = PlayerController ? static_cast<APlayerState*>(PlayerController->PlayerState) : nullptr;
    UFortRegisteredPlayerInfo* PlayerInfo = PlayerController ? static_cast<UFortRegisteredPlayerInfo*>(PlayerController->MyPlayerInfo) : nullptr;
    return Cast<AFortPlayerState>(reinterpret_cast<UObject*>(PlayerState)) && PlayerState->UniqueId.IsValid() && PlayerInfo && PlayerInfo->AccountProfile;
#else
    return false;
#endif
}

int32_t AFortGameMode::GetPlayerBadgesScore(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    AFortPlayerState* PlayerState = PlayerController ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState))) : nullptr;
    return PlayerState ? PlayerState->GetStat(EFortReplicatedStat::GetBadgesScore(), false) : 0;
#else
    return 0;
#endif
}

void AFortGameMode::SendEarnScoreCommand(AFortPlayerController* SendingPlayer, const TStructArray<FAccountIdAndScore>& PlayersAndScores)
{
#if WITH_SERVER_CODE
    UFortRegisteredPlayerInfo* PlayerInfo = SendingPlayer ? static_cast<UFortRegisteredPlayerInfo*>(SendingPlayer->MyPlayerInfo) : nullptr;
    UFortMcpProfileCampaign* AccountProfile = PlayerInfo ? static_cast<UFortMcpProfileCampaign*>(PlayerInfo->AccountProfile) : nullptr;
    if (!AccountProfile)
    {
        UE_LOG(LogFort, Error, TEXT("EarnScore: %s has no account profile, %d players get no score"), *(SendingPlayer ? SendingPlayer->GetName() : FString(L"(none)")), PlayersAndScores.Num());
        return;
    }

    if (!AccountProfile->EarnScore(GetGameSessionId(SendingPlayer->GetWorld()), PlayersAndScores))
    {
        UE_LOG(LogFort, Error, TEXT("EarnScore: %s has no EarnScore command, %d players get no score"), *AccountProfile->GetClass()->GetName(), PlayersAndScores.Num());
        return;
    }
    for (int32_t Index = 0; Index < PlayersAndScores.Num(); ++Index)
    {
        const FAccountIdAndScore& Entry = PlayersAndScores[Index];
        UE_LOG(LogFort, Log, TEXT("EarnScore: %s total score %d, critical match bonus %s"), *static_cast<const FString&>(Entry.AccountId), static_cast<int32_t>(Entry.TotalScore),
            (static_cast<bool>(Entry.bCriticalMatchBonus)) ? TEXT("true") : TEXT("false"));
    }
#endif
}

void AFortGameMode::Hook()
{
    Hooks::Detour(L"AFortGameMode::GetGameSessionClass", reinterpret_cast<void*>(Natives::AFortGameMode_GetGameSessionClass), &GetGameSessionClassHK, nullptr);
}

// AFortGameMode's ContestedBuildingRequests (21.40's name), a TMap<FObjectKey, TArray<FContestedBuildingRequest>> by the
// destroyed piece: unreflected, so its offset comes from the function that empties it.
static Finder::FContestedBuildingSites ContestedBuilding;

void AFortGameMode::HookContestedBuildingRequests()
{
#if WITH_SERVER_CODE
    // Before 10.40 there is no such struct: the first request gets the place. A struct of another size has another layout.
    UScriptStruct* RequestStruct = FContestedBuildingRequest::StaticStruct();
    if (!RequestStruct || Natives::AFortPlayerController_CanPlaceBuildableClassInStructuralGridIndex < 0)
    {
        return;
    }
    if (RequestStruct->GetStructureSize() != sizeof(FContestedBuildingRequest))
    {
        UE_LOG(LogFort, Warning, TEXT("Contested walls: FContestedBuildingRequest is 0x%X bytes, not 0x%X, so the first request gets the place"), RequestStruct->GetStructureSize(),
            static_cast<int32_t>(sizeof(FContestedBuildingRequest)));
        return;
    }
    Finder::FContestedBuildingSites Sites;
    if (!Finder::ResolveContestedBuildingLive(ABuildingSMActor::DestroyedTimeOffset(), Sites))
    {
        return;
    }
    if (Sites.ProcessCall)
    {
        if (Hooks::RedirectCall(L"AFortGameMode::Tick -> AFortGameMode::ProcessContestedBuildingRequests", Sites.ProcessCall, reinterpret_cast<void*>(&ProcessContestedBuildingRequestsCall)))
        {
            ContestedBuilding = Sites;
        }
        return;
    }
    for (uint8_t* CreateCall : Sites.CreateCalls)
    {
        if (!Hooks::RedirectCall(L"AFortGameMode::ProcessContestedBuildingRequests -> AFortPlayerController::ServerCreateBuildingActorInternal", CreateCall,
            reinterpret_cast<void*>(&AFortPlayerController::ServerCreateBuildingActorInternalHK)))
        {
            return;
        }
    }
    // Only now may requests wait there: without the calls nobody would get the place.
    ContestedBuilding = Sites;
#endif
}

void AFortGameMode::ProcessContestedBuildingRequestsCall(AFortGameMode* This)
{
    This->ProcessContestedBuildingRequests();
}

void AFortGameMode::ProcessContestedBuildingRequests()
{
#if WITH_SERVER_CODE
    // 15.21's body (CL-15083856 0x26F49B0). Epic also sends an analytics event (0x1ED15D0) for a place more than one wanted.
    using FContestedBuildingRequestMap = TMap<FObjectKey, TArray<FContestedBuildingRequest>>;
    FContestedBuildingRequestMap& ContestedBuildingRequests = *reinterpret_cast<FContestedBuildingRequestMap*>(reinterpret_cast<uint8_t*>(this) + ContestedBuilding.RequestsOffset);
    UWorld* const World = GetWorld();
    if (!World || ContestedBuildingRequests.Num() == 0)
    {
        return;
    }
    static IConsoleVariable* const WallReplacementCooldown = IConsoleManager::Get().FindConsoleVariable(L"fort.WallReplacementCooldown");
    static IConsoleVariable* const WallReplacementFavorOwner = IConsoleManager::Get().FindConsoleVariable(L"fort.WallReplacementFavorOwner");
    static IConsoleVariable* const WallReplacementFavorNonOwner = IConsoleManager::Get().FindConsoleVariable(L"fort.WallReplacementFavorNonOwner");
    const auto CreateBuilding = [](const FContestedBuildingRequest& Request)
    {
        AFortPlayerController* const PlayerController = Request.PlayerController.Get();
        return PlayerController && PlayerController->ServerCreateBuildingActorInternal(Request.BuildingClassData, Request.BuildLoc, Request.BuildRot, Request.bMirrored, 0.0f, false, false, true);
    };
    for (auto It = ContestedBuildingRequests.CreateIterator(); It; ++It)
    {
        const ABuildingSMActor* const Destroyed = Cast<ABuildingSMActor>(It.Key().ResolveObjectPtr());
        if (Destroyed && WallReplacementCooldown && World->GetTimeSeconds() - Destroyed->DestroyedTime <= WallReplacementCooldown->GetFloat())
        {
            continue;
        }
        // Out of the map first: a piece that is placed may itself bring a request.
        TArray<FContestedBuildingRequest> Requests = It.Value();
        It.RemoveCurrent();

        bool bBuilt = false;
        const bool bFavorOwner = WallReplacementFavorOwner && WallReplacementFavorOwner->GetInt() != 0;
        if (Destroyed && (bFavorOwner || (WallReplacementFavorNonOwner && WallReplacementFavorNonOwner->GetInt() != 0)))
        {
            for (int32_t Index = 0; Index < Requests.Num() && !bBuilt; ++Index)
            {
                const AFortPlayerController* const PlayerController = Requests[Index].PlayerController.Get();
                const AFortPlayerStateAthena* const PlayerState = PlayerController ? Cast<AFortPlayerStateAthena>(static_cast<APlayerState*>(PlayerController->PlayerState)) : nullptr;
                const bool bOwner = PlayerState && static_cast<uint8_t>(PlayerState->TeamIndex) == static_cast<uint8_t>(Destroyed->Team);
                bBuilt = PlayerController && bOwner == bFavorOwner && CreateBuilding(Requests[Index]);
                if (bBuilt)
                {
                    UE_LOG(LogFort, Verbose, TEXT("%s won the contested wall bc %s"), *PlayerController->GetName(), bOwner ? TEXT("previous owner") : TEXT("non-owner"));
                }
            }
        }
        while (!bBuilt && Requests.Num() > 0)
        {
            const int32_t Index = FMath::RandHelper(Requests.Num());
            bBuilt = CreateBuilding(Requests[Index]);
            if (bBuilt)
            {
                UE_LOG(LogFort, Verbose, TEXT("%s won the contested wall, Random: %d"), *Requests[Index].PlayerController.Get()->GetName(), Index);
            }
            else
            {
                Requests.RemoveAt(Index);
            }
        }
    }
#endif
}

bool AFortGameMode::AddContestedBuildingRequest(AFortPlayerController* PlayerController, const FBuildingClassData& BuildingClassData, const FVector& BuildLoc, const FRotator& BuildRot, bool bMirrored)
{
#if WITH_SERVER_CODE
    // Epic's rule is fort.WallReplacementCooldown's help text (0.15 s): "When a building is replaced, queue all replacements
    // that are done before this cooldown". ProcessContestedBuildingRequests then takes the previous owner's request
    // (fort.WallReplacementFavorOwner), another team's (fort.WallReplacementFavorNonOwner) or, with both off as shipped, a
    // random one, and goes on to the next where a request can't be built any more.
    UWorld* World = GetWorld();
    UBuildingStructuralSupportSystem* SupportSystem = ContestedBuilding.GetBuildingInGrid ? UBuildingStructuralSupportSystem::GetCurrent(this) : nullptr;
    UClass* BuildingClass = BuildingClassData.BuildingClass;
    ABuildingSMActor* BuildingDefault = BuildingClass && BuildingClass->IsChildOf(ABuildingSMActor::StaticClass()) ? Cast<ABuildingSMActor>(BuildingClass->GetDefaultObject()) : nullptr;
    static IConsoleVariable* const WallReplacementCooldown = IConsoleManager::Get().FindConsoleVariable(L"fort.WallReplacementCooldown");
    if (!World || !SupportSystem || !BuildingDefault || !WallReplacementCooldown)
    {
        return false;
    }
    ABuildingSMActor* Destroyed = ContestedBuilding.GetBuildingInGrid(SupportSystem, BuildingDefault, BuildLoc);
    if (!Destroyed || !Destroyed->bDestroyed || World->GetTimeSeconds() - Destroyed->DestroyedTime > WallReplacementCooldown->GetFloat())
    {
        return false;
    }

    using FContestedBuildingRequestMap = TMap<FObjectKey, TArray<FContestedBuildingRequest>>;
    FContestedBuildingRequestMap& ContestedBuildingRequests = *reinterpret_cast<FContestedBuildingRequestMap*>(reinterpret_cast<uint8_t*>(this) + ContestedBuilding.RequestsOffset);
    TArray<FContestedBuildingRequest>& Requests = ContestedBuildingRequests.FindOrAdd(FObjectKey(reinterpret_cast<UObject*>(Destroyed)));
    FContestedBuildingRequest Request;
    Request.PlayerController = PlayerController;
    Request.BuildingClassData = BuildingClassData;
    Request.BuildLoc = BuildLoc;
    Request.BuildRot = BuildRot;
    Request.bMirrored = bMirrored;
    // Core's: a player has one request, the latest. Turbo building sends one after the other, and each would be another
    // ticket in the random pick.
    for (int32_t Index = 0; Index < Requests.Num(); ++Index)
    {
        if (Requests[Index].PlayerController.Get() == PlayerController)
        {
            Requests[Index] = Request;
            return true;
        }
    }
    Requests.Add(Request);
    if (Requests.Num() > 1)
    {
        UE_LOG(LogFort, Log, TEXT("%s's place is contested: %d players build there within %.2f s"), *Destroyed->GetName(), Requests.Num(), WallReplacementCooldown->GetFloat());
    }
    return true;
#else
    return false;
#endif
}

void AFortGameMode::HookCallSites()
{
    HookContestedBuildingRequests();

    Finder::FEarnScoreCallSites Sites;
    // The senders read the total score stat with lea edx, [r8+TotalScore]: 27 up to 11.21, 28 from 11.30 (CL-10708866),
    // whose EFortReplicatedStat gained a value before BuildingsBuilt.
    const uint8_t TotalScore = static_cast<uint8_t>(EFortReplicatedStat::GetTotalScore());
    const int32_t TotalScoreStat = TotalScore > 0 && TotalScore < 0x80 ? TotalScore : 0x1B;
    if (UFortMcpProfileCampaign::HasEndMatch())
    {
        // 5.21: SendEarnScore's scores are built by a callee, whose gate and badges score are the same stripped stubs.
        // 16.00 has no such calls left: AddPlayersAndScores asks them.
        if (Finder::ResolveMatchEndScoresLive(Sites, TotalScoreStat) && Sites.GateCall)
        {
            Hooks::RedirectCall(L"AFortGameMode::SendEarnScore scores -> ShouldPlayerEarnScore", Sites.GateCall, reinterpret_cast<void*>(&ShouldPlayerEarnScore));
            Hooks::RedirectCall(L"AFortGameMode::SendEarnScore scores -> GetPlayerBadgesScore", Sites.ScoreCall, reinterpret_cast<void*>(&GetPlayerBadgesScore));
        }
        return;
    }
    if (!Finder::ResolveEarnScoreLive(AFortPlayerController::CriticalMatchBonusOffset(), Sites, TotalScoreStat))
    {
        return;
    }

    Hooks::RedirectCall(L"AFortGameMode::SendEarnScore -> ShouldPlayerEarnScore", Sites.GateCall, reinterpret_cast<void*>(&ShouldPlayerEarnScore));
    Hooks::RedirectCall(L"AFortGameMode::SendEarnScore -> GetPlayerBadgesScore", Sites.ScoreCall, reinterpret_cast<void*>(&GetPlayerBadgesScore));
    Hooks::RedirectCall(L"AFortGameMode::SendEarnScore -> PlayersAndScores grow", Sites.GrowCall, reinterpret_cast<void*>(&ResizeGrowPlayersAndScoresCall));
    Hooks::RedirectCall(L"AFortGameMode::SendEarnScore -> EarnScore context", Sites.ContextCall, reinterpret_cast<void*>(&MakeEarnScoreContextCall));
}

void AFortGameMode::ResizeGrowPlayersAndScoresCall(FScriptArray* PlayersAndScores, int32_t OldNum)
{
    Natives::TArray_FAccountIdAndScore_ResizeGrow(PlayersAndScores, OldNum);
    PendingPlayersAndScores = PlayersAndScores;
}

void* AFortGameMode::MakeEarnScoreContextCall(void* Result, void* Players)
{
    void* const Context = Natives::AFortGameMode_MakeEarnScoreContext(Result, Players);

#if WITH_SERVER_CODE
    const FPlayerControllerArrayView* View = static_cast<const FPlayerControllerArrayView*>(Players);
    FScriptArray* const PlayersAndScores = Exchange(PendingPlayersAndScores, nullptr);
    if (View && View->Num > 0 && View->Data && View->Data[0] && PlayersAndScores)
    {
        SendEarnScoreCommand(View->Data[0], *static_cast<const TStructArray<FAccountIdAndScore>*>(PlayersAndScores));
    }
#endif
    return Context;
}

TSubclassOf<AGameSession>* AFortGameMode::GetGameSessionClassHK(const AFortGameMode* This, TSubclassOf<AGameSession>* Result)
{
    // GetGameSessionClass is virtual. AFortGameModeAthena's override (5.0 0xBB7ED0) is stripped to its Super call, which
    // lands here, so the override is dispatched to from here.
    if (const AFortGameModeAthena* Athena = Cast<AFortGameModeAthena>(This))
    {
        *Result = Athena->GetGameSessionClass();
        return Result;
    }
    *Result = This->GetGameSessionClass();
    return Result;
}

UFortPlaylistManager* AFortGameMode::GetPlaylistManager() const
{
    if (Member_PlaylistManager.IsAvailable())
    {
        return PlaylistManager;
    }
    if (!UFortGameInstance::HasPlaylistManager())
    {
        return nullptr;
    }
    UWorld* World = GetWorld();
    UFortGameInstance* GameInstance = World ? Cast<UFortGameInstance>(reinterpret_cast<UObject*>(static_cast<UGameInstance*>(World->OwningGameInstance))) : nullptr;
    return GameInstance ? static_cast<UFortPlaylistManager*>(GameInstance->PlaylistManager) : nullptr;
}

UFortGameDeathPenalty* AFortGameMode::GetDeathPenaltyData()
{
    // 9.00 (CL-6337466) 0x1374690: DeathPenaltyDataOverride, else DeathPenaltyData, else DefaultDeathPenaltyData loaded.
    if (Member_DeathPenaltyDataOverride.IsAvailable())
    {
        if (UFortGameDeathPenalty* Override = DeathPenaltyDataOverride)
        {
            return Override;
        }
    }
    // 4.0 split the member: DefaultDeathPenaltyData holds the path and DeathPenaltyData the loaded asset. Before 4.0,
    // DeathPenaltyData was the path itself.
    if (Member_DeathPenaltyData.IsAvailable())
    {
        if (UFortGameDeathPenalty* DeathPenalty = DeathPenaltyData)
        {
            return DeathPenalty;
        }
        return Member_DefaultDeathPenaltyData.IsAvailable() ? DefaultDeathPenaltyData.LoadSynchronous() : nullptr;
    }
    if (Member_DeathPenaltyDataPath.IsAvailable())
    {
        return Reflection::AccessMember<TAssetPtr<UFortGameDeathPenalty>>(this, Member_DeathPenaltyDataPath).LoadSynchronous();
    }
    return nullptr;
}
