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
