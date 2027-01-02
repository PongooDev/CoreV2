#include "pch.h"
#include "Boot.h"
#include "Building/BuildingFoundation.h"
#include "Building/BuildingSMActor.h"
#include "Configuration.h"
#include "CrashLog.h"
#include "Diagnostics.h"
#include "Finder.h"
#include "FortDagwoodVehicle.h"
#include "GameThread.h"
#include "Hooks.h"
#include "Log.h"
#include "Packed.h"
#include "Engine/Console.h"
#include "Engine/GameEngine.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/Character.h"
#include "GameFramework/InputSettings.h"
#include "GameFramework/PlayerController.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "Misc/ConfigCacheIni.h"
#include "Online/FortMatchmakingUtility.h"
#include "OnlineVoiceImpl.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortCheatManager.h"
#include "Player/FortPlayerController.h"
#include "UI/AthenaHUDContext.h"
#include "UI/FortAsyncAction_ShowPartyDialog.h"
#include "UI/FortPartyContext.h"
#include "UI/FortUITeamInfo.h"

static void Start();

// Packed builds: what FConfigCacheIni::EnableVoice's GetBool detour answers on the others, merged into the engine's
// loaded Engine.ini (these shipping builds don't read a saved Engine.ini back into their config).
static void CombineVoiceConfig()
{
    FConfigCacheIni::CombineIntoEngineIni(L"Voice chat", L"[OnlineSubsystem]\r\nbHasVoiceEnabled=true\r\n[Voice]\r\nbEnabled=true\r\n");
}

void Boot::Initialize()
{
    Log::Initialize(L"Client");
    Log::Info(L"Core Client starting");

    // On a packed build the image is still ciphertext at this point and the stub would overwrite anything patched
    // into it, so hand the rest over to a watcher that runs once the stub has finished.
    if (Packed::RunAfterStub(&Start))
    {
        return;
    }

    Start();
}

static void Start()
{
    CrashLog::Install();

    if (MH_Initialize() != MH_OK)
    {
        Log::Error(L"MinHook failed to initialize");
        return;
    }

    // Packed builds only: the GetBool detour that turns voice on for the others can't go in before the packer has checked
    // its code, which is after the online subsystem has started its voice interface. That interface's Init is a vtable
    // slot, data the check doesn't look at, and the engine's own thread calls it before reading either switch, so the
    // switches are merged into the engine's config from there. First, before the longer finders, to be in before Init.
    if (Packed::IsPacked())
    {
        if (Finder::ResolveConfigCombine())
        {
            FOnlineVoiceImpl::BeforeInit = &CombineVoiceConfig;
        }
        FOnlineVoiceImpl::Hook();
    }

    if (!Finder::ResolveRuntime() || !Finder::ResolveClient())
    {
        Log::Error(L"Startup aborted: required addresses are missing");
        return;
    }

    UGameViewportClient::Hook();
    UConsole::Hook();
    UGameEngine::Hook();
    Diagnostics::HookLobbyClient();
    Diagnostics::HookQuestTiles();
    // Before the engine reads its config: the voice module and the online subsystem's voice interface start with it. A
    // packed build merges the switches instead (above).
    if (!Packed::IsPacked())
    {
        FConfigCacheIni::EnableVoice(true);
    }
    FOnlineVoiceImpl::Hook();
    UFortUITeamInfo::Hook();
    UAthenaHUDContext::Hook();
    // Packed builds only: the packer checks its decrypted code as the initial load ends, and patches
    // present at that moment hang the game, so the detours go in once the engine is up.
    Packed::WaitForCodeCheck(true);
    // TryToAutoPickupWeapon's guard (the owner's OK, #523): found from its log line, which a packed build's references
    // hold only once the stub has decrypted the code, so they are read again first.
    if (Packed::IsPacked())
    {
        Finder::RescanStringRefs();
    }
    AFortPlayerPawn::Hook();
    // 16.00's missing null check (the owner's OK for that build), as Epic has it later: no server state reaches it.
    ULandscapeHeightfieldCollisionComponent::Hook();
    // 16.00 and 16.10: the update manager's late answer to a matchmaking that has ended. The client's alone.
    FFortMatchmakingUtility::HookCallSites();
    Hooks::EnableAll();

    Configuration::Load();
    GameThread::Enqueue([]
    {
        UGameViewportClient::CreateConsoleIfMissing();
        UInputSettings::AddConsoleKey(L"F8");
        APlayerController::Hook();
        AFortPlayerController::HookVoice();
        AFortPlayerController::HookClientNatives();
        UFortCheatManager::HookClientNatives();
        AFortPlayerController::HookEditActions();
        UFortAsyncAction_ShowPartyDialog::HookNatives();
        UFortPartyContext::StartAthenaPartyBar();
        ACharacter::HookCheatMovement();
        ACharacter::OnCheatMovement = &UFortCheatManager::OnCheatMovement;
        UFortCheatManager::StartDisguiseView();
        UFortCheatManager::StartInfiniteMagazineView();
        UFortCheatManager::StartSpeedView();
        ABuildingSMActor::HookClientVTables();
        ABuildingFoundation::HookClientNatives();
        AFortDagwoodVehicle::HookClientNatives();
    });

    Log::Info(L"Core Client startup complete");
}
