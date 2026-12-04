#include "pch.h"
#include "FortGameMode.h"
#include "Containers/ScriptArray.h"
#include "CoreGlobals.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Finder.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "STW/GameDataSTW.h"
#include "FortGameInstance.h"
#include "GameFramework/PlayerState.h"
#include "Hooks.h"
#include "Log.h"
#include "Missions/FortSharedMissionLists.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Online/FortGameSessionDedicated.h"
#include "Online/FortMcpProfileCampaign.h"
#include "Player/FortPlayerController.h"
#include "Player/FortPlayerState.h"
#include "Quests/FortQuestManager.h"
#include "Templates/Casts.h"
#include "Templates/SharedPointer.h"
#include "UObject/CoreOnline.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"

#include <utility>

namespace
{
    struct FPlayerControllerArrayView
    {
        AFortPlayerController** Data;
        int32_t Num;
    };

    FString GetGameSessionId(UWorld* World)
    {
        UGameInstance* GameInstance = World ? static_cast<UGameInstance*>(World->OwningGameInstance) : nullptr;
        const TSharedPtr<const FUniqueNetId> SessionId = GameInstance ? GameInstance->GetGameSessionId() : TSharedPtr<const FUniqueNetId>();
        return SessionId.IsValid() && SessionId->IsValid() ? SessionId->ToString() : FString();
    }
}

namespace
{
    struct FPlaylistMap
    {
        const wchar_t* PlaylistName;
        const wchar_t* MapPackage;
    };

    // Playlists whose map isn't the server's default one. Epic ran them on server pools started on that map with
    // PlaylistsToServe set, the other pools excluding them: server settings, not in the build (no playlist field, asset or
    // ini names the map). The Combine's map has the course and its player starts (FortPlayerStart*).
    constexpr FPlaylistMap PlaylistMaps[] =
    {
        { L"Playlist_Crucible_Solo", L"/Game/Athena/Maps/Crucible/Athena_Crucible" },
    };
}

void AFortGameMode::SetPlaylistsToServe()
{
    if (!Member_PlaylistsToServe.IsAvailable() || !Member_PlaylistsToExclude.IsAvailable())
    {
        return;
    }

    UWorld* World = GetWorld();
    const FString MapPackage = World ? World->GetOutermost()->GetName() : FString();
    // Both lists are config properties, which Epic's server ini set on AFortGameMode's class default object: each class
    // default below it copies them from its parent's as it is made, and each game mode from its class default as it is
    // spawned (config properties are in the class's PostConstructLink). The server restarts its world in place after each
    // match, and the new world's game mode, whose game session registers again, had the class default's empty lists: the
    // next registration was "<netcl>:0:NA:**" with no exclusion, on the Combine's map too (Core-Backend #480). So the lists
    // go on this game mode and on every class default from its class up to AFortGameMode, as the ini's would be, which
    // also covers a Blueprint game mode class made again when the world is.
    TArray<AFortGameMode*> Targets;
    Targets.Add(this);
    for (UClass* Class = GetClass(); Class && Class->IsChildOf(AFortGameMode::StaticClass()); Class = Class->GetSuperClass())
    {
        if (UObject* Default = Class->GetDefaultObject(false))
        {
            Targets.Add(static_cast<AFortGameMode*>(Default));
        }
    }
    for (const FPlaylistMap& Entry : PlaylistMaps)
    {
        const bool bOnItsMap = MapPackage.Len() > 0 && _wcsicmp(*MapPackage, Entry.MapPackage) == 0;
        for (AFortGameMode* Target : Targets)
        {
            TArray<FString>& List = bOnItsMap ? Target->GetMember_PlaylistsToServe() : Target->GetMember_PlaylistsToExclude();
            bool bListed = false;
            for (int32_t Index = 0; Index < List.Num() && !bListed; ++Index)
            {
                bListed = _wcsicmp(*List[Index], Entry.PlaylistName) == 0;
            }
            if (!bListed)
            {
                List.Add(FString(Entry.PlaylistName));
            }
        }
        Log::Info(L"Matchmaking: {} {} ({}), on {}; {} class defaults from {} up keep it for the game modes after a restart", bOnItsMap ? L"this server serves only" : L"this server excludes",
            Entry.PlaylistName, Entry.MapPackage, MapPackage.Len() > 0 ? MapPackage.ToStdString() : L"no map", Targets.Num() - 1, GetClass()->GetName().ToStdString());
    }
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
            Log::Warning(L"nullptr Shared Missions Lists class specified by Game Data; created default Shared Mission Lists anyway, but some settings may be missing.");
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
    UWorld* World = GetWorld();
    for (TObjectIterator<AFortPlayerController> It; It; ++It)
    {
        APlayerState* PlayerState = It->GetWorld() == World ? static_cast<APlayerState*>(It->PlayerState) : nullptr;
        AFortPlayerState* FortPlayerState = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(PlayerState));
        if (const int32_t Removed = FortPlayerState ? FortPlayerState->RemoveUnscoredExperienceDeltas() : 0)
        {
            Log::Info(L"SendEarnScore: took out {} experience delta(s) of {} that no EarnScore was sent for", Removed, It->GetName().ToStdString());
        }
    }
#endif

    if (bScoresForEndMatch)
    {
        // 5.21's SendEarnScore(bIsFinal) (slot 0x140, 0xE07650) has the scores built (0xDF6220) and granted (slot 0x13A,
        // the ExperienceDelta placeholders the earnScore notifications fill), and sends nothing: each player's score
        // goes in their EndMatch entry (AFortMissionManager::OnZoneEnd).
        TStructArray<FAccountIdAndScore> PlayersAndScores;
        Natives::AFortGameMode_GetPlayersAndScores(this, &PlayersAndScores, 1.0f, 1.0f, 1.0f);
        CallVirtual<void>(this, Natives::AFortGameMode_GrantScoreRewardIndex, static_cast<const TStructArray<FAccountIdAndScore>*>(&PlayersAndScores), true);
        for (int32_t Index = 0; Index < PlayersAndScores.Num(); ++Index)
        {
            const FAccountIdAndScore& Entry = PlayersAndScores[Index];
            Log::Info(L"SendEarnScore: {} total score {}, critical match bonus {} (for EndMatch)", static_cast<const FString&>(Entry.AccountId).ToStdString(), static_cast<int32_t>(Entry.TotalScore),
                static_cast<bool>(Entry.bCriticalMatchBonus));
        }
        if (OutPlayersAndScores)
        {
            std::swap(static_cast<FScriptArray&>(*OutPlayersAndScores), static_cast<FScriptArray&>(PlayersAndScores));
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
        Log::Error(L"EarnScore: {} has no account profile, {} players get no score", SendingPlayer ? SendingPlayer->GetName().ToStdString() : std::wstring(L"(none)"), PlayersAndScores.Num());
        return;
    }

    if (!AccountProfile->EarnScore(GetGameSessionId(SendingPlayer->GetWorld()), PlayersAndScores))
    {
        Log::Error(L"EarnScore: {} has no EarnScore command, {} players get no score", AccountProfile->GetClass()->GetName().ToStdString(), PlayersAndScores.Num());
        return;
    }
    for (int32_t Index = 0; Index < PlayersAndScores.Num(); ++Index)
    {
        const FAccountIdAndScore& Entry = PlayersAndScores[Index];
        Log::Info(L"EarnScore: {} total score {}, critical match bonus {}", static_cast<const FString&>(Entry.AccountId).ToStdString(), static_cast<int32_t>(Entry.TotalScore),
            static_cast<bool>(Entry.bCriticalMatchBonus));
    }
#endif
}

void AFortGameMode::Hook()
{
    Hooks::Detour(L"AFortGameMode::GetGameSessionClass", reinterpret_cast<void*>(Natives::AFortGameMode_GetGameSessionClass), &GetGameSessionClassHK, nullptr);
}

void AFortGameMode::HookCallSites()
{
    Finder::FEarnScoreCallSites Sites;
    if (UFortMcpProfileCampaign::HasEndMatch())
    {
        // 5.21: SendEarnScore's scores are built by a callee, whose gate and badges score are the same stripped stubs.
        if (Finder::ResolveMatchEndScoresLive(Sites))
        {
            Hooks::RedirectCall(L"AFortGameMode::SendEarnScore scores -> ShouldPlayerEarnScore", Sites.GateCall, reinterpret_cast<void*>(&ShouldPlayerEarnScore));
            Hooks::RedirectCall(L"AFortGameMode::SendEarnScore scores -> GetPlayerBadgesScore", Sites.ScoreCall, reinterpret_cast<void*>(&GetPlayerBadgesScore));
        }
        return;
    }
    if (!Finder::ResolveEarnScoreLive(AFortPlayerController::CriticalMatchBonusOffset(), Sites))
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
    FScriptArray* const PlayersAndScores = std::exchange(PendingPlayersAndScores, nullptr);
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
