#include "pch.h"
#include "FortGameFeaturePluginManager.h"
#include "FortAssetManager.h"
#include "FortGlobals.h"
#include "GameFeaturesSubsystem.h"
#include "Engine/CurveTable.h"
#include "Engine/DataTable.h"
#include "Finder.h"
#include "GameMapsSettings.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortGameFeatures, Log, All);

namespace
{
    // A plugin's curves or data table, and a copy of the rows it came with.
    struct FOverriddenTable
    {
        UObject* Table = nullptr;
        UObject* OwnRows = nullptr;
    };
}

// The ones a playlist's override has replaced, all rooted: loaded again after a garbage collection, a table would
// have its own rows back.
static TArray<FOverriddenTable> OverriddenTables;

// UFortGameFeaturePluginManager's LoadBuiltInGameFeaturePlugins, and its byte that says the pass of the plugins that aren't
// hotfixable waits for the feature (unreflected: Finder::GameFeaturePluginManagerWaitingPass).
static void (*LoadBuiltInGameFeaturePlugins)(UFortGameFeaturePluginManager* This, bool bHotfixable) = nullptr;
static ptrdiff_t WaitingPassOffset = 0;

// The value of the first tag in a TMap<FGameplayTag, value> that the playlist has, or null. A tag below one found before
// goes first (Athena.Playlist.TeamRumble.Low has TeamRumble's too).
static const uint8_t* FindPlaylistOverride(const FScriptMap& Overrides, int32_t ValueSize, int32_t ValueAlignment, const FGameplayTagContainer& PlaylistTags)
{
    const FScriptMapLayout Layout = FScriptMap::GetScriptLayout(sizeof(FGameplayTag), alignof(FGameplayTag), ValueSize, ValueAlignment);
    const uint8_t* Found = nullptr;
    FGameplayTag FoundTag;
    for (int32_t Index = 0; Index < Overrides.GetMaxIndex(); ++Index)
    {
        const FGameplayTag* const Tag = Overrides.IsValidIndex(Index) ? reinterpret_cast<const FGameplayTag*>(Overrides.GetData(Index, Layout)) : nullptr;
        if (!Tag || !PlaylistTags.HasTag(*Tag))
        {
            continue;
        }
        FGameplayTagContainer TagWithParents;
        TagWithParents.AddTag(*Tag);
        if (!Found || TagWithParents.HasTag(FoundTag))
        {
            Found = Overrides.GetData(Index, Layout) + Layout.ValueOffset;
            FoundTag = *Tag;
        }
    }
    return Found;
}

const FFortGameFeatureLootTableData& UFortGameFeatureData::GetLootTableData(const FGameplayTagContainer& PlaylistTags) const
{
    const UScriptStruct* const ValueStruct = FFortGameFeatureLootTableData::StaticStruct();
    const uint8_t* const Override = FindPlaylistOverride(PlaylistOverrideLootTableData, ValueStruct->GetStructureSize(), ValueStruct->GetMinAlignment(), PlaylistTags);
    return Override ? *reinterpret_cast<const FFortGameFeatureLootTableData*>(Override) : DefaultLootTableData;
}

// Copies the playlist's override over Table, or gives Table its own rows back.
template <class TTable>
static void ApplyPlaylistOverride(const TAssetPtr<TTable>& SoftTable, const FScriptMap& Overrides, const FGameplayTagContainer& PlaylistTags)
{
    const uint8_t* const Override = FindPlaylistOverride(Overrides, sizeof(FSoftObjectPtr), alignof(FSoftObjectPtr), PlaylistTags);
    TTable* const Table = Override || OverriddenTables.Num() > 0 ? SoftTable.LoadSynchronous() : nullptr;
    if (!Table)
    {
        return;
    }
    // The rows of the playlist before go first: an override is a composite with Table for its first parent, and would
    // load with them.
    const FOverriddenTable* const Overridden = OverriddenTables.FindByPredicate([Table](const FOverriddenTable& Entry) { return Entry.Table == Table; });
    if (Overridden)
    {
        Table->CreateTableFromOtherTable(static_cast<TTable*>(Overridden->OwnRows));
    }
    const TTable* const OverrideTable = Override ? reinterpret_cast<const TAssetPtr<TTable>*>(Override)->LoadSynchronous() : nullptr;
    if (!OverrideTable)
    {
        if (Overridden)
        {
            UE_LOG(LogFortGameFeatures, Log, TEXT("UFortGameFeatureData: %s has its own rows again"), *Table->GetName());
        }
        return;
    }
    if (!Overridden)
    {
        UObject* const TransientPackage = StaticFindObject(nullptr, nullptr, L"/Engine/Transient");
        TTable* const OwnRows = TransientPackage ? NewObject<TTable>(TransientPackage, TTable::StaticClass()) : nullptr;
        if (!OwnRows)
        {
            return;
        }
        OwnRows->AddToRoot();
        OwnRows->CreateTableFromOtherTable(Table);
        Table->AddToRoot();
        OverriddenTables.Add(FOverriddenTable{ Table, OwnRows });
    }
    const TArray<FString> Problems = Table->CreateTableFromOtherTable(OverrideTable);
    UE_LOG(LogFortGameFeatures, Log, TEXT("UFortGameFeatureData: %s has the rows of %s, %d problem(s)"), *Table->GetName(), *OverrideTable->GetPathName(), Problems.Num());
}

void UFortGameFeatureData::ApplyPlaylistGameData(const FGameplayTagContainer& PlaylistTags) const
{
    if (Natives::UCurveTable_CreateTableFromOtherTable)
    {
        ApplyPlaylistOverride<UCurveTable>(DefaultGameData, PlaylistOverrideGameData, PlaylistTags);
    }
}

void UFortGameFeatureData::ApplyPlaylistBaseTables(const FGameplayTagContainer& PlaylistTags) const
{
    if (Natives::UDataTable_CreateTableFromOtherTable && FFortGameFeatureDataBaseDataTableOverrides::StaticStruct() && Member_PlaylistBaseDataTableOverrides.IsAvailable())
    {
        const TStructArray<FFortGameFeatureDataBaseDataTableOverrides>& DataTables = PlaylistBaseDataTableOverrides;
        for (int32_t Index = 0; Index < DataTables.Num(); ++Index)
        {
            ApplyPlaylistOverride<UDataTable>(DataTables[Index].BaseTable, DataTables[Index].PlaylistToOverrideTableMap, PlaylistTags);
        }
    }
    if (Natives::UCurveTable_CreateTableFromOtherTable && FFortGameFeatureDataBaseCurveTableOverrides::StaticStruct() && Member_PlaylistBaseCurveTableOverrides.IsAvailable())
    {
        const TStructArray<FFortGameFeatureDataBaseCurveTableOverrides>& CurveTables = PlaylistBaseCurveTableOverrides;
        for (int32_t Index = 0; Index < CurveTables.Num(); ++Index)
        {
            ApplyPlaylistOverride<UCurveTable>(CurveTables[Index].BaseTable, CurveTables[Index].PlaylistToOverrideTableMap, PlaylistTags);
        }
    }
}

UFortGameFeaturePluginManager* UFortGameFeaturePluginManager::Get()
{
    if (UGameFeaturesSubsystem::StaticClass())
    {
        const UGameFeaturesSubsystem* const Subsystem = UGameFeaturesSubsystem::Get();
        UObject* const Policies = Subsystem ? Subsystem->GameSpecificPolicies : nullptr;
        return Policies && Policies->IsA(StaticClass()) ? static_cast<UFortGameFeaturePluginManager*>(Policies) : nullptr;
    }
    const UFortGlobals* const Globals = UFortGlobals::Get();
    return Globals ? Globals->GameFeaturePluginManager : nullptr;
}

TArray<UFortGameFeatureData*> UFortGameFeaturePluginManager::GetGameFeatureData() const
{
    TArray<UFortGameFeatureData*> Loaded;
    const UGameFeaturesSubsystem* const Subsystem = UGameFeaturesSubsystem::StaticClass() ? UGameFeaturesSubsystem::Get() : nullptr;
    if ((!Subsystem && !Member_GameFeaturePluginStateMachines.IsAvailable()) || !UFortGameFeaturePluginStateMachine::StaticClass() || !FGameFeaturePluginStateMachineProperties::StaticStruct())
    {
        return Loaded;
    }
    const FScriptMapLayout Layout = FScriptMap::GetScriptLayout(sizeof(FString), alignof(FString), sizeof(void*), alignof(void*));
    const FScriptMap& StateMachines = Subsystem ? Subsystem->GetMember_GameFeaturePluginStateMachines() : GetMember_GameFeaturePluginStateMachines();
    for (int32_t Index = 0; Index < StateMachines.GetMaxIndex(); ++Index)
    {
        const UFortGameFeaturePluginStateMachine* const StateMachine = StateMachines.IsValidIndex(Index)
            ? *reinterpret_cast<UFortGameFeaturePluginStateMachine* const*>(StateMachines.GetData(Index, Layout) + Layout.ValueOffset) : nullptr;
        UObject* const Data = StateMachine ? StateMachine->StateProperties.GameFeatureData : nullptr;
        if (Data && Data->IsA(UFortGameFeatureData::StaticClass()))
        {
            Loaded.Add(static_cast<UFortGameFeatureData*>(Data));
        }
    }
    return Loaded;
}

void UFortGameFeaturePluginManager::Hook()
{
#if WITH_SERVER_CODE
    // 1.1-1.9 boot Core before the engine has made any object (#615); the manager came with 12.00.
    if (!UObjectInitialized() || !StaticClass())
    {
        return;
    }
    // LoadBuiltInGameFeaturePlugins (12.21 0x1E96AB0) and its handler of the asset manager's state changes (0x1E98140)
    // load the plugins only once EFortGameFeature::Frontend is Loaded, the feature the client build's StartInitialLoading
    // readies. A dedicated server readies DedicatedServer instead (UFortAssetManager::StartInitialLoading), so the
    // plugins never loaded on the server, and /Hoagie/ was no content root there: a client that streamed in one of the
    // Hoagie level overlays (/Hoagie/LevelOverlays/Apollo_Hoagie_Yacht, _Lake, _SJI_a) sent ServerUpdateLevelVisibility,
    // whose intact _Validate (FPackageName::IsValidLongPackageName) refused the path and closed the connection (#1054, a
    // skydive over the Lake on Battle Royale, a run toward the Yacht in Creative). Core's best guess at the server
    // build's compiled-out branch: the same two checks wait on the server's own feature, DedicatedServer.
    // Why the immediates and not a restore or API call (Area CD, 2026-12-11): the client build's own asset manager
    // startup phase (12.21 0x1CD9540) takes DedicatedServer Loaded or Frontend Loaded alike, so Epic's server never had
    // Frontend Loaded and its manager waited on DedicatedServer: a compile-time constant (UE_SERVER), not a stripped call.
    // The only other routes are faking Frontend Loaded (it also drives the asset manager's phase and the frontend's own
    // loads) or copying LoadBuiltInGameFeaturePlugins' intact body (IPluginManager walk, the .uplugin's GameFeature /
    // Hotfixable / BuiltInAutoLoad, the plugin state machine at 0x1E908D0 / 0x1EA4690) into Core.
    // Timing is Epic's: the non-hotfixable pass runs at StartInitialLoading; Hoagie, PhysicsProto and Template are
    // Hotfixable, so they load when UFortUpdateManager's first check completes (0x2154740 -> 0x1E971B0), which the
    // server's game session runs before CreateInternetSession and its MMS ticket. No player can be assigned before they
    // are Active, however long after Core's "Server ready" line that is.
    const uint8_t Frontend = EFortGameFeature::GetFrontend();
    const uint8_t DedicatedServer = EFortGameFeature::GetDedicatedServer();
    const uint8_t Loaded = EFortGameFeatureState::GetLoaded();
    if (Frontend == Reflection::InvalidEnumValue || DedicatedServer == Reflection::InvalidEnumValue || Loaded == Reflection::InvalidEnumValue)
    {
        return;
    }
    uint8_t* const LoadSite = Finder::GameFeaturePluginManagerLoadFeatureSite(Frontend, Loaded);
    uint8_t* const HashSite = Finder::GameFeaturePluginManagerLoadFeatureHashSite(Frontend);
    uint8_t* const StateChangedSite = Finder::GameFeaturePluginManagerStateChangedFeatureSite(Frontend, Loaded);
    if (!LoadSite)
    {
        // 12.10 (CL-11883027) loads them on the server without that wait.
        UE_LOG(LogFortGameFeatures, Log, TEXT("UFortGameFeaturePluginManager: LoadBuiltInGameFeaturePlugins doesn't wait for the Frontend feature, the server loads the GameFeatures plugins as it is"));
        return;
    }
    WaitingPassOffset = Finder::GameFeaturePluginManagerWaitingPass(StateChangedSite);
    LoadBuiltInGameFeaturePlugins = reinterpret_cast<decltype(LoadBuiltInGameFeaturePlugins)>(Finder::GameFeaturePluginManagerLoadBuiltIn());
    const uint8_t Feature[] = { DedicatedServer };
    Hooks::WriteBytes(L"UFortGameFeaturePluginManager::LoadBuiltInGameFeaturePlugins (waits for DedicatedServer)", LoadSite, Feature);
    if (HashSite)
    {
        Hooks::WriteBytes(L"UFortGameFeaturePluginManager::LoadBuiltInGameFeaturePlugins (the hash of DedicatedServer)", HashSite, Feature);
    }
    if (StateChangedSite)
    {
        Hooks::WriteBytes(L"UFortGameFeaturePluginManager's asset manager state handler (waits for DedicatedServer)", StateChangedSite, Feature);
    }
    UE_LOG(LogFortGameFeatures, Log, TEXT("UFortGameFeaturePluginManager: the server loads the GameFeatures plugins once its DedicatedServer feature (%u) is loaded, not Frontend (%u)%s"),
        DedicatedServer, Frontend, StateChangedSite ? L"" : L"; the state change handler wasn't found, so only a load asked after it is ready runs");
#endif
}

void UFortGameFeaturePluginManager::LoadBuiltInGameFeaturePluginsMissed()
{
#if WITH_SERVER_CODE
    // The manager's init asks for the pass of the "Hotfixable": false plugins before StartInitialLoading, and the state
    // change to DedicatedServer Loaded runs it then. On a packed build both come before UEngine::Start, while Hook()'s two
    // patches are held (Hooks::HoldCode), so the handler still looked for Frontend and the pass waited for good. 15.00's
    // BattlepassS15 is such a plugin: its characters' places (Apollo_Terrain_LevelOverlay_Islanders), quest overlays and
    // loot tables. 14.60 has none.
    UFortGameFeaturePluginManager* const Manager = LoadBuiltInGameFeaturePlugins && WaitingPassOffset > 0 ? Get() : nullptr;
    uint8_t* const bWaits = Manager ? reinterpret_cast<uint8_t*>(Manager) + WaitingPassOffset : nullptr;
    if (!bWaits || *bWaits != 1)
    {
        return;
    }
    *bWaits = 0;
    LoadBuiltInGameFeaturePlugins(Manager, false);
    UE_LOG(LogFortGameFeatures, Log, TEXT("UFortGameFeaturePluginManager: the plugins that aren't hotfixable load now, their pass waited for the held code patches"));
#endif
}

void UFortGameFeaturePluginManager::LoadBuiltInGameFeaturePluginsForStartMap()
{
#if WITH_SERVER_CODE
    // 16.00's Zero Crisis Finale (/Yogurt/Levels/Apollo_Terrain_Yogurt, its playlist too) is the first map in a plugin.
    // Yogurt.uplugin has BuiltInAutoRegister without "Hotfixable": false, so its pass comes with the update manager's check, after
    // the first map: LoadMap would find no /Yogurt/ root. That pass runs here then, and again at its own time, which leaves the
    // plugins it has as they are. Epic's server for it had travelled there, or its fleet's command line named the plugin.
    const FString Map = UGameMapsSettings::GetGameDefaultMap();
    UFortGameFeaturePluginManager* const Manager = LoadBuiltInGameFeaturePlugins && Map.StartsWith(L"/") && !Map.StartsWith(L"/Game/") && !Map.StartsWith(L"/Engine/")
        && !Map.StartsWith(L"/Temp/") ? Get() : nullptr;
    if (Manager)
    {
        LoadBuiltInGameFeaturePlugins(Manager, true);
        UE_LOG(LogFortGameFeatures, Log, TEXT("UFortGameFeaturePluginManager: the hotfixable plugins load before the first map, %s is in one"), *Map);
    }
#endif
}
