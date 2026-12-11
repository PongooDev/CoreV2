#include "pch.h"
#include "FortGameFeaturePluginManager.h"
#include "FortAssetManager.h"
#include "Finder.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortGameFeatures, Log, All);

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
    uint8_t* const StateChangedSite = Finder::GameFeaturePluginManagerStateChangedFeatureSite(Frontend, Loaded);
    if (!LoadSite)
    {
        // 12.10 (CL-11883027) loads them on the server without that wait.
        UE_LOG(LogFortGameFeatures, Log, TEXT("UFortGameFeaturePluginManager: LoadBuiltInGameFeaturePlugins doesn't wait for the Frontend feature, the server loads the GameFeatures plugins as it is"));
        return;
    }
    const uint8_t Feature[] = { DedicatedServer };
    Hooks::WriteBytes(L"UFortGameFeaturePluginManager::LoadBuiltInGameFeaturePlugins (waits for DedicatedServer)", LoadSite, Feature);
    if (StateChangedSite)
    {
        Hooks::WriteBytes(L"UFortGameFeaturePluginManager's asset manager state handler (waits for DedicatedServer)", StateChangedSite, Feature);
    }
    UE_LOG(LogFortGameFeatures, Log, TEXT("UFortGameFeaturePluginManager: the server loads the GameFeatures plugins once its DedicatedServer feature (%u) is loaded, not Frontend (%u)%s"),
        DedicatedServer, Frontend, StateChangedSite ? L"" : L"; the state change handler wasn't found, so only a load asked after it is ready runs");
#endif
}
