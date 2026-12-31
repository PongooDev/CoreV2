#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Online/FortMcpProfileSubgame.h"
#include "UObject/Class.h"
#include "UObject/Object.h"

// UFortRuntimeOptions::PlayerMarkerConfig: how many markers of a type one player may have at once (12.50 CL-13137020
// +0x40 to +0x50, in the options at +0x94C; config). A type without a count here (Location) has one.
struct FPlayerMarkerConfig
{
    DefineUnrealStruct(FPlayerMarkerConfig, FortniteGame)

public:
    DefineUProperty(int32_t, MaxItemMarkers)
    DefineUProperty(int32_t, MaxEnemyMarkers)
    DefineUProperty(int32_t, MaxEliminationMarkers)
    DefineUProperty(int32_t, MaxSpecialLocalMarkers)
    DefineUProperty(int32_t, MaxSpecialServerMarkers)
    static bool IsAvailable()
    {
        return StaticStruct() && Member_MaxItemMarkers.IsAvailable() && Member_MaxEnemyMarkers.IsAvailable() && Member_MaxEliminationMarkers.IsAvailable()
            && Member_MaxSpecialLocalMarkers.IsAvailable() && Member_MaxSpecialServerMarkers.IsAvailable();
    }
};

// The game's runtime switches (DefaultRuntimeOptions.ini, which hotfixes override). The game reads its class defaults
// (4.0 0x10C7C40 returns the class's ClassDefaultObject).
class UFortRuntimeOptions : public UObject
{
    DefineUnrealClass(UFortRuntimeOptions, FortniteGame)

public:
    // 4.0: Save the World's enemy loot drops. AFortAIDirector::GetBaseLootDropData (4.0 0x8C07E0) and
    // GetLootDropModifierData (0x8C5B60) return nothing without it, so no encounter gets loot drop rows.
    DefineUProperty(bool, bEnableSTWLootDrops)
    // 4.0: whether an enemy's account item drop (a Mini-Boss's item cache) drops. Nothing in the client exe reads it: the
    // server code that did is stripped.
    DefineUProperty(bool, bEnableSTWEnemyItemCacheDrops)
    // 5.0+: Mission Control. The missions read it on the server (Retrieve the Data's Mission_DeadDrop for UseNewReadyUp):
    // the ready-up console and its votes instead of the Difficulty Pylon. Off on 5.0's server (CL-4204761), on from 5.10
    // (5.10's constructor, 0x12DF540, sets +0x3F4).
    DefineUProperty(bool, bEnableMissionActivationVote)
    // Toys: whether a toy's CreateMessage (B_Toy_Tomato_Base's hit, B_Toy_BeachBall_Base's keep-up) fills the message it
    // replicates for the clients' message feed. On by default (6.21's constructor, 0x141E760, sets +0x43E).
    DefineUProperty(bool, bToyMessagingEnabled)
    // 7.10+ (PongooDev/CoreV2#488): the hub's featured rifts' island codes, in rift order. Each featured island space's
    // UFortLevelSaveComponent picks its own (LinkCodeNumberToAutoLoad) as it begins play (7.10 0xF5E610).
    DefineUProperty(TArray<FString>, CuratedLinkCodes)
    // 8.51+ (+0x7A0): the keys of a playlist's ConditionalAssetGroup it brings (Epic's hotfix; 8.51's getter 0x18D7250
    // copies the array, and LoadCurrentPlaylistData, 0xFE4E60, is its only caller).
    DefineUProperty(TArray<FString>, PlaylistConditionalFlags)
    // 7.00+: whether a wall the grid finds mostly underground gets a free piece on top (the grid query's
    // FreeWallPieceOnTop, MaxBuildingIntoTerrainIntersectionPercentage 0.3). Off in 7.00's and 7.10's constructors
    // (7.10 0x149A00E), on from 7.20's (0x1583225); config, so a hotfix can change it.
    DefineUProperty(bool, bUsingBuildingExtraPiece)
    // Creative option knobs switched off by config or hotfix: DisabledMatchmakingKnobs by scoped key, or all of them.
    DefineUProperty(bool, bDisableAllKnobs)
    DefineUProperty(TArray<FString>, DisabledMatchmakingKnobs)
    static bool HasMatchmakingKnobs() { return Member_bDisableAllKnobs.IsAvailable() && Member_DisabledMatchmakingKnobs.IsAvailable(); }
    // 9.30 0x1B467B0, an intact UFunction; this reads the same two config members.
    bool IsMatchmakingKnobEnabled(const FString& KnobName) const
    {
        return !DisabledMatchmakingKnobs.Contains(KnobName) && !bDisableAllKnobs;
    }

    // 9.30+ (9.41 +0x240, config): StartAircraftPhase's StartMatchAbandonProcess runs only with it (9.41 0x1161790 reads
    // the class default); 9.20 and 9.21 have AFortGameModeAthena's instead.
    DefineUProperty(bool, bEnableMatchAbandonProcess)
    static bool HasEnableMatchAbandonProcess() { return Member_bEnableMatchAbandonProcess.IsAvailable(); }

    // 9.40+ (9.40 +0x9D1, 10.40 +0xB27; config, off unless an ini or hotfix sets it): consumables join the items a
    // pickup lets the server auto pick up (AFortPickup::IsAllowedToAutoPickUpItemOnServer).
    DefineUProperty(bool, bAutoPickupConsumables)
    static bool HasAutoPickupConsumables() { return Member_bAutoPickupConsumables.IsAvailable(); }
    // 11.10+, in bAutoPickupConsumables' place (11.10 +0xC21, 11.11 +0xC31): consumables and weapons that stack (grenades, fish).
    DefineUProperty(bool, bAthenaAutoPickupStackables)
    static bool HasAthenaAutoPickupStackables() { return Member_bAthenaAutoPickupStackables.IsAvailable(); }
    static ptrdiff_t AthenaAutoPickupStackablesOffset() { return HasAthenaAutoPickupStackables() ? Member_bAthenaAutoPickupStackables.GetOffsetChecked() : -1; }
    // 10.40 (+0xBB8, config; the constructor 0x1C92AE0 sets "NoBernieNo"): the frontend shows the black hole when
    // UFortGameUserSettings' UserPreferredFrontend equals it (0x15BF010), and ClientReportPhaseFound saves it there.
    DefineUProperty(FString, RockyRidgeFlags)
    static bool HasRockyRidgeFlags() { return Member_RockyRidgeFlags.IsAvailable(); }
    // Config, off in the constructor (14.60 +0xDC6, 0x2EF4510): the client goes to sleep after a season's last event only with it. Its own
    // ClientReportPhaseFound_Implementation (14.60 0x20D2D10) asks ShouldAllowNightNightMode first.
    DefineUProperty(bool, bShouldAllowNightNightMode)
    static bool HasNightNightMode() { return Member_bShouldAllowNightNightMode.IsAvailable(); }
    bool ShouldAllowNightNightMode() const { return HasNightNightMode() && bShouldAllowNightNightMode; }
    // Save the World wearing the Battle Royale locker (12.21 +0x8B9 and +0x8BA; Update v12.10's locker in Save the World):
    // AFortPlayerState::ApplyCharacterCustomizationToPlayerOnAuthority (12.21 0x22B8F80) dresses the player from the
    // controller's cosmetic loadout's Character and Backpack instead of the hero's parts while these hold. Config; 12.10's
    // constructor (0x...0FD409B0) turns them on. 14.30 (CL-14456520) dropped every bEnableAthena...InSTW option but kept the
    // locker: its dressing (15.21 0x2CA89C0, 0x260ACA0) takes the loadout's Character with nothing to ask (#1285).
    DefineUProperty(bool, bEnableAthenaOutfitsInSTW)
    DefineUProperty(bool, bEnableAthenaBackpackInSTW)
    static bool UsesAthenaOutfitsInSTW()
    {
        if (!Member_bEnableAthenaOutfitsInSTW.IsAvailable() || !Member_bEnableAthenaBackpackInSTW.IsAvailable())
        {
            return UFortMcpProfileSubgame::HasCosmeticLocker();
        }
        const UFortRuntimeOptions* Options = Get();
        return Options && (Options->bEnableAthenaOutfitsInSTW || Options->bEnableAthenaBackpackInSTW);
    }

    // The marker counts UAthenaMarkerComponent::CreateMarkerInstance reads (12.50 0x1A46580).
    DefineUStructProperty(FPlayerMarkerConfig, PlayerMarkerConfig)
    static bool HasPlayerMarkerConfig() { return FPlayerMarkerConfig::IsAvailable() && Member_PlayerMarkerConfig.IsAvailable(); }

    static UFortRuntimeOptions* GetMutable()
    {
        UClass* Class = StaticClass();
        return Class ? static_cast<UFortRuntimeOptions*>(Class->GetDefaultObject(false)) : nullptr;
    }

    static bool HasUsingBuildingExtraPiece() { return Member_bUsingBuildingExtraPiece.IsAvailable(); }
    static bool HasCuratedLinkCodes() { return Member_CuratedLinkCodes.IsAvailable(); }
    static bool HasPlaylistConditionalFlags() { return Member_PlaylistConditionalFlags.IsAvailable(); }
    static bool HasMissionActivationVote() { return Member_bEnableMissionActivationVote.IsAvailable(); }
    static bool HasToyMessaging() { return Member_bToyMessagingEnabled.IsAvailable(); }
    static bool HasSTWLootDrops() { return Member_bEnableSTWLootDrops.IsAvailable(); }
    static bool HasSTWEnemyItemCacheDrops() { return Member_bEnableSTWEnemyItemCacheDrops.IsAvailable(); }

    static const UFortRuntimeOptions* Get()
    {
        UClass* Class = StaticClass();
        return Class ? static_cast<const UFortRuntimeOptions*>(Class->GetDefaultObject(false)) : nullptr;
    }
};
