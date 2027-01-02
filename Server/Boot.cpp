#include "pch.h"
#include "Boot.h"
#include "Conversation/FortConversationRequirement.h"
#include "Conversation/FortConversationTaskNode.h"
#include "Conversation/FortNPCConversationParticipantComponent.h"
#include "ConversationInstance.h"
#include "Configuration.h"
#include "CrashLog.h"
#include "Finder.h"
#include "HAL/ThreadHeartBeat.h"
#include "GameMapsSettings.h"
#include "Hooks.h"
#include "LaunchEngineLoop.h"
#include "IPlatformFilePak.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Log.h"
#include "Packed.h"
#include "Engine/GameEngine.h"
#include "Engine/GameInstance.h"
#include "Engine/NetDriver.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/World.h"
#include "AI/Navigation/NavCollision.h"
#include "UObject/Linker.h"
#include "UObject/Object.h"
#include "FortAssetManager.h"
#include "FortGameFeaturePluginManager.h"
#include "GameFeatureAction_AddComponents.h"
#include "FortAthenaMutator_CobaltHighTower.h"
#include "FortAthenaMutator_InventoryOverride_CobaltHighTower.h"
#include "FortAthenaMutator_Argon.h"
#include "FortAthenaMutator_Bodyguard.h"
#include "FortAthenaMutator_Rebirth.h"
#include "Athena/Mutators/FortAthenaMutator_ItemPromotion.h"
#include "FortAthenaMutator_Hydrogen.h"
#include "FortAthenaMutator_ArsenicCore.h"
#include "FortAthenaMutator_Daybreak.h"
#include "FortCheatManager_ArsenicInterface.h"
#include "FortAthenaMutator_Vendetta.h"
#include "FortCheatManager_Vendetta.h"
#include "FortAthenaMutator_Nitrogen.h"
#include "FortAthenaMutator_Phosphorus.h"
#include "FortAthenaMutator_Score.h"
#include "FortDagwoodVehicle.h"
#include "FortGameFrameworkComponent_EventMode.h"
#include "FortGameplayAbility_KnockbackMutator.h"
#include "FortControllerComponent_CraftingNetworkEvents.h"
#include "FortGameStateComponent_Crafting.h"
#include "CraftingObjectComponent.h"
#include "PlayspaceComponent_PlayerSpawning.h"
#include "FortGameInstance.h"
#include "FortGameMode.h"
#include "Templates/Casts.h"
#include "FortGameModeOutpost.h"
#include "FortGameModeZone.h"
#include "Athena/AthenaFillFloor.h"
#include "Athena/AthenaMarkerComponent.h"
#include "Athena/AthenaSpecialActorComponent.h"
#include "Athena/FortAthenaExitCraftSpawner.h"
#include "Athena/Mutators/FortAthenaMutator_Ashton.h"
#include "Athena/Mutators/FortAthenaMutator_DeployToVehicle.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Athena/Mutators/FortAthenaMutator_Barrier.h"
#include "Athena/Mutators/FortAthenaMutator_CenterSafezonesOnPOIs.h"
#include "Athena/Mutators/FortAthenaMutator_Cobalt.h"
#include "Athena/Mutators/FortAthenaMutator_DadBro.h"
#include "Athena/Tutorial/FortAthenaTutorialBase.h"
#include "Athena/Mutators/FortAthenaMutator_Encounter.h"
#include "Athena/Mutators/FortAthenaMutator_Wax.h"
#include "Athena/Mutators/FortAthenaMutator_GameModeBase.h"
#include "Athena/Mutators/FortAthenaMutator_GG.h"
#include "Athena/Mutators/FortAthenaMutator_GiveItemsAtGamePhaseStep.h"
#include "Athena/Mutators/FortAthenaMutator_GiveItemsAtPhase.h"
#include "Athena/Mutators/FortAthenaMutator_Crucible.h"
#include "Athena/Mutators/FortAthenaMutator_LoadoutSwap.h"
#include "Athena/Mutators/FortAthenaMutator_Payback.h"
#include "Athena/Mutators/FortAthenaMutator_GiveCosmeticsOnItemPickup.h"
#include "Athena/Mutators/FortAthenaMutator_Mash.h"
#include "Athena/Mutators/FortAthenaMutator_Goose.h"
#include "Athena/FortAthenaSupplyDrop.h"
#include "FortMissionTimerComponent.h"
#include "Missions/FortMissionStormSafeZone.h"
#include "Missions/FortMissionStormShield.h"
#include "Missions/FortMission_VehicleSpawn.h"
#include "Athena/FortAthenaVehicle.h"
#include "Athena/FortAthenaVehicleSpawner.h"
#include "Quests/QuestInteractableComponent.h"
#include "Athena/NightNightBase.h"
#include "Athena/FortAthenaFerretVehicle.h"
#include "Athena/FortOctopusVehicle.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortControllerComponent_MapDiscoverability.h"
#include "Athena/FortIndicatedActorManagementLibrary.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPoiManager.h"
#include "Athena/PapayaPlayerSpawningComponent.h"
#include "Athena/LivingWorld/FortAthenaLivingWorldManager.h"
#include "Misc/CommandLine.h"
#include "FortVisibilityComponent.h"
#include "FortPlayerStartupController.h"
#include "FortTaggedActorsManager.h"
#include "FortWorldManager.h"
#include "GameThread.h"
#include "McpProfileGroup.h"
#include "Athena/AI/AthenaAIPerceptionComponent.h"
#include "Athena/AI/AthenaAISense_Hearing.h"
#include "Athena/AI/FortAthenaAILODComponent.h"
#include "Camera/FortPlayerCameraZone.h"
#include "Building/BuildingPropMusicPlayer.h"
#include "Building/BuildingPropPlaygroundMusicPlayer.h"
#include "Building/BuildingProp_CreaturePlacer.h"
#include "Building/BuildingProp_CaptureArea.h"
#include "Building/BuildingProp_CaptureItemSpawner.h"
#include "Building/BuildingProp_LockDevice.h"
#include "Building/BuildingProp_DeimosSpawner.h"
#include "Building/BuildingRift.h"
#include "Building/BuildingWall.h"
#include "Creative/FortActorOptionsComponent.h"
#include "Creative/FortCreativeCostComponent.h"
#include "Creative/FortCreativePersistenceComponent.h"
#include "Creative/FortCreativeKeyLockComponent.h"
#include "Creative/FortControllerComponent_Portal.h"
#include "Creative/FortMatchmakingActor.h"
#include "Creative/FortPortalComponent.h"
#include "Creative/FortGameplayMessageDispatcherComponent.h"
#include "Creative/FortAthenaCreativePortal.h"
#include "Creative/FortLevelSaveComponent.h"
#include "Creative/FortMinigameSettingsBuilding.h"
#include "Creative/FortVolume.h"
#include "Creative/FortVolumeTimeOfDayComponent.h"
#include "Curie/FortCurieSpatialManager.h"
#include "Minigame/FortMinigame.h"
#include "Items/FortPickupInstigatorRegistryComponent.h"
#include "Minigame/FortMinigameItemListComponent.h"
#include "Minigame/FortMinigameSpawnerComponent.h"
#include "Online/NotForLicensees/FortMcpConfig.h"
#include "OnlineSubsystemImpl.h"
#include "OnlineVoiceImpl.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPickup.h"
#include "Missions/FortMission.h"
#include "Missions/FortMissionManager.h"
#include "Online/FortGameSession.h"
#include "Online/FortHotfixManager.h"
#include "Online/FortMcpProfileWorld.h"
#include "AI/FortAIBuddy.h"
#include "AI/FortAIDirector.h"
#include "AI/FortAIGoalManager.h"
#include "Building/BGAConsumableSpawner.h"
#include "Building/BuildingActor.h"
#include "Building/BuildingContainer.h"
#include "Building/BuildingFoundation.h"
#include "Building/BuildingGameplayActorSpawnMachine.h"
#include "Building/BuildingGameplayActorTransientQuest.h"
#include "Building/BuildingItemCollectorActor.h"
#include "Building/BuildingPhoenixItemCollectorActor.h"
#include "Minigame/FortMinigameScoreRegistry.h"
#include "Minigame/FortMinigameState.h"
#include "Building/BuildingStructuralSupportSystem.h"
#include "Building/BuildingTrapDefender.h"
#include "Building/FortConstructorBASE.h"
#include "AI/FortBTContext_SuppressGoalUpdate.h"
#include "AI/FortBTTask_SetFrustrationDiscouragement.h"
#include "AI/FortQueryContexts.h"
#include "AI/FortQueryGenerators.h"
#include "AI/FortQueryTests.h"
#include "Missions/FortObjectiveBase.h"
#include "Items/FortSchematicItem.h"
#include "Items/FortQuickBars.h"
#include "Pawns/FortAIPawn.h"
#include "Pawns/FortMovementComp_GroundSpline.h"
#include "Athena/Mutators/FortAthenaMutator_Uranium.h"
#include "Athena/Mutators/FortAthenaMutator_RespawnWave.h"
#include "Athena/Mutators/FortAthenaMutator_MarkerUtilities.h"
#include "Athena/Mutators/FortAthenaMutator_RoundHelper.h"
#include "Athena/Mutators/FortAthenaMutator_SafeZoneStateBasedActorSpawner.h"
#include "Athena/Mutators/FortAthenaMutator_SpecialEvent.h"
#include "Athena/Mutators/RegisterWithMutatorComponent.h"
#include "Pawns/FortPlayerPawn.h"
#include "Quests/FortQuestManager.h"
#include "Player/FortControllerComponent_GameplayCinematic.h"
#include "Player/FortControllerComponent_Ghost.h"
#include "Player/FortControllerComponent_SpecialEvent.h"
#include "Player/FortControllerComponent_Interaction.h"
#include "STW/FortGameStateBoss.h"
#include "STW/FortPlayerStateEndless.h"
#include "Player/FortCheatManager.h"
#include "Player/FortCheatManager_Cobalt.h"
#include "Player/FortCheatManager_Coupled.h"
#include "Player/FortHostCommands.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Player/FortControllerComponent_PerkSystem.h"
#include "Player/FortControllerComponent_Collections.h"
#include "Player/FortControllerComponent_InventoryService.h"
#include "Player/FortControllerComponent_RechargeWeapons.h"
#include "Player/FortPlayerController.h"
#include "Player/FortPlayerControllerDeployableBase.h"
#include "DeployableBases/FortDeployableBaseLibrary.h"
#include "Player/FortPlayerControllerOutpost.h"
#include "Player/FortPlayerControllerPvE.h"
#include "Player/FortPlayerControllerZone.h"
#include "Player/FortPlayerState.h"
#include "FortGlobals.h"
#include "FortKismetLibrary.h"
#include "Abilities/FortAbilitySystemComponent.h"
#include "Abilities/FortGameplayAbility.h"
#include "Abilities/FortGameplayAbility_RangedWeapon.h"
#include "Abilities/FortGameplayAbilityAthena_PeriodicItemGrant.h"
#include "Abilities/FortGameplayAbility_SpyTech_GrantItem.h"
#include "Abilities/FortGameplayAbility_SpyTech_GrantItemMulti.h"
#include "Abilities/FortGameplayAbility_ShowFutureStormCircle.h"
#include "Abilities/FortPlayerBountyGameplayAbility.h"
#include "Items/FortHeldObjectComponent.h"
#include "Items/InventoryManagementLibrary.h"
#include "Missions/FortMissionLibrary.h"
#include "AbilitySystemComponent.h"
#include "VivoxVoiceChatToken.h"
#include "Vehicles/FortCharacterVehicle.h"
#include "Vehicles/FortCharacterVehicle_Ostrich.h"
#include "Vehicles/FortVehicleSeatWeaponComponent.h"
#include "Weapons/FortWeapon.h"
#include "Weapons/FortWeaponRangedMountedCannon.h"

#include <chrono>

// A server has no window to show, and Windows 11 doesn't honour the 1ms timer resolution the engine asks for in a
// process whose windows are hidden: its frame wait (Sleep, UEngine::UpdateTimeAndHandleMaxTickRate) ended on the
// 15.6ms system tick, so frames came 15.6, 31.2 or 46.9ms apart (#109). Opting out of that keeps its waits to the ms.
static void HonourTimerResolution()
{
    PROCESS_POWER_THROTTLING_STATE State = {};
    State.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    State.ControlMask = PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
    State.StateMask = 0;
    if (!SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &State, sizeof(State)))
    {
        Log::Warning(L"Timer resolution: SetProcessInformation failed ({}), frame waits may end on the system tick", GetLastError());
    }
}

// The builds' OpenSSL 1.0.2 crashes on any CPU with SHA extensions (Intel Ice Lake/Alder Lake on, AMD Zen), the first
// time it hashes: its Win64 sha1_block_data_order_shaext keeps the caller's rsp in rax (the dispatcher's mov rax, rsp)
// and its loop overwrites rax with the next block's address (lea rax, [rsi+40h]), so the epilogue's
// movaps xmm6, [rax-48h] faults whenever that address isn't 16-byte aligned. 3.5.1 (CL-4000805): dispatcher 0x13C40
// takes the SHA path on OPENSSL_ia32cap_P[2] & 0x20000000 (0x4CD51D8), the fault is at 0x14FA3, under md_rand.c's
// seeding as the engine loads its SSL modules in PreInit (#1137, #1141). Epic's later engines ship an OpenSSL without
// this bug, and 12.x's reads no OPENSSL_ia32cap at all.
//
// OPENSSL_cpuid_setup (3.5.1 0x2B35300) is a C++ initializer of the exe's CRT (.CRT$XCU, 0x307F740): it reads the
// variable with the CRT's getenv, which the exe imports from ucrtbase.dll (api-ms-win-crt-environment), and ucrtbase
// answers from its own copy of the environment. That copy is already built when Core's DllMain runs (3.5.2: ucrtbase's
// __p__environ was set there), so SetEnvironmentVariableW alone never reached OpenSSL (#1141: the reporter's server
// logged it set and still crashed). ucrtbase's _putenv_s changes its copy and the process's environment both: with it,
// a marker value showed up in OPENSSL_ia32cap_P[2] on 3.5.2 (packed) and 1.7.2 (unpacked).
// ":~0x20000000" leaves the CPUID words as they are and clears the SHA bit of word [2]. A value the user set is kept.
static constexpr char OpenSslCapabilityVariable[] = "OPENSSL_ia32cap";
static constexpr char OpenSslWithoutShaExtensions[] = ":~0x20000000";
static constexpr uint32_t OpenSslShaExtensionsBit = 0x20000000;

static void DisableOpenSslShaExtensions()
{
    wchar_t Existing[128] = {};
    const DWORD ExistingLength = GetEnvironmentVariableW(L"OPENSSL_ia32cap", Existing, 128);
    if (ExistingLength != 0)
    {
        Log::Info(L"OpenSSL: OPENSSL_ia32cap is already {} in the environment, left as it is", ExistingLength < 128 ? Existing : L"set");
        return;
    }

    using FPutEnvS = errno_t (__cdecl*)(const char*, const char*);
    const HMODULE Ucrt = GetModuleHandleW(L"ucrtbase.dll");
    const FPutEnvS PutEnvS = Ucrt ? reinterpret_cast<FPutEnvS>(GetProcAddress(Ucrt, "_putenv_s")) : nullptr;
    if (PutEnvS && PutEnvS(OpenSslCapabilityVariable, OpenSslWithoutShaExtensions) == 0)
    {
        Log::Info(L"OpenSSL: OPENSSL_ia32cap set to :~0x20000000 in ucrtbase's environment, so the build's OpenSSL keeps off its SHA extension code");
    }
    else if (SetEnvironmentVariableW(L"OPENSSL_ia32cap", L":~0x20000000"))
    {
        Log::Info(L"OpenSSL: OPENSSL_ia32cap set to :~0x20000000 in the process environment ({})", Ucrt ? L"ucrtbase's _putenv_s failed" : L"ucrtbase isn't loaded yet");
    }
}

// &OPENSSL_ia32cap_P[0] (unsigned int[4]), or null where the build's OpenSSL reads no OPENSSL_ia32cap (12.x). The name is
// a string in .data on 3.5.1 (0x4987D50), not .rdata, so it is looked up in every data section. OPENSSL_cpuid_setup, the
// only reader, passes the vector to OPENSSL_ia32_cpuid (lea rcx, OPENSSL_ia32cap_P; 0x2B3539B, 0x7C bytes after its lea
// of the name) and writes word [2] itself (0x2B353CF, 0x2B35402, 0x2B3540F): the lea target whose +8 it also references
// is the vector.
static uint32_t* FindOpenSslCapabilityVector()
{
    const uintptr_t Base = Finder::ImageBase();
    const IMAGE_NT_HEADERS* const Headers = reinterpret_cast<const IMAGE_NT_HEADERS*>(Base + reinterpret_cast<const IMAGE_DOS_HEADER*>(Base)->e_lfanew);
    const IMAGE_SECTION_HEADER* const Sections = IMAGE_FIRST_SECTION(Headers);
    for (WORD SectionIndex = 0; SectionIndex < Headers->FileHeader.NumberOfSections; ++SectionIndex)
    {
        const IMAGE_SECTION_HEADER& Section = Sections[SectionIndex];
        if ((Section.Characteristics & IMAGE_SCN_MEM_EXECUTE) || !(Section.Characteristics & IMAGE_SCN_MEM_READ))
        {
            continue;
        }
        const uint8_t* const Begin = reinterpret_cast<const uint8_t*>(Base + Section.VirtualAddress);
        const uint8_t* const End = Begin + Section.Misc.VirtualSize;
        const uint8_t* const Name = reinterpret_cast<const uint8_t*>(OpenSslCapabilityVariable);
        const uint8_t* const Found = std::search(Begin, End, Name, Name + sizeof(OpenSslCapabilityVariable));
        if (Found == End)
        {
            continue;
        }

        for (const uintptr_t NameLea : Finder::RipReferencesTo(reinterpret_cast<uintptr_t>(Found)))
        {
            constexpr uintptr_t Window = 0x200;
            const uint8_t* const Code = reinterpret_cast<const uint8_t*>(NameLea);
            for (uintptr_t Offset = 0; Offset + 7 <= Window; ++Offset)
            {
                // lea rcx, [rip+disp32]
                if (Code[Offset] != 0x48 || Code[Offset + 1] != 0x8D || Code[Offset + 2] != 0x0D)
                {
                    continue;
                }
                const uintptr_t Vector = NameLea + Offset + 7 + *reinterpret_cast<const int32_t*>(Code + Offset + 3);
                for (uintptr_t Operand = 1; Operand + 4 <= Window; ++Operand)
                {
                    if ((Code[Operand - 1] & 0xC7) == 0x05
                        && NameLea + Operand + 4 + *reinterpret_cast<const int32_t*>(Code + Operand) == Vector + 8
                        && Finder::IsReadable(reinterpret_cast<const void*>(Vector), 16))
                    {
                        return reinterpret_cast<uint32_t*>(Vector);
                    }
                }
            }
        }
    }
    return nullptr;
}

// Packed builds (1.9.1 on) only, from Start, as the packer's stub hands over: the exe's CRT initializers, and
// OPENSSL_cpuid_setup with them, run on the main thread from then on, so OpenSSL may have filled its vector before Core
// gets here. Where it has, and still has the SHA bit (a user's OPENSSL_ia32cap that leaves it, or an environment Core
// couldn't change), the bit is cleared in the vector itself: the dispatchers read it on every call. Called again once
// PreInit is over, to log the value OpenSSL ended with.
static void ClearOpenSslShaCapability(const wchar_t* When)
{
    // Found once: each lookup reads the whole of .text.
    static uint32_t* const Capabilities = FindOpenSslCapabilityVector();
    if (!Capabilities)
    {
        Log::Info(L"OpenSSL {}: no OPENSSL_ia32cap_P in this build (its OpenSSL reads no OPENSSL_ia32cap)", When);
        return;
    }
    const uintptr_t Offset = reinterpret_cast<uintptr_t>(Capabilities) - Finder::ImageBase();
    // OPENSSL_cpuid_setup ends by setting bit 10 of word [0] (bts ecx, 0Ah; 3.5.1 0x2B35434), whatever the CPU.
    if (!(Capabilities[0] & 0x400))
    {
        Log::Info(L"OpenSSL {}: OPENSSL_ia32cap_P (+0x{:X}) not filled yet, OpenSSL will read OPENSSL_ia32cap", When, Offset);
        return;
    }
    const uint32_t Before = Capabilities[2];
    if (Before & OpenSslShaExtensionsBit)
    {
        InterlockedAnd(reinterpret_cast<volatile LONG*>(&Capabilities[2]), ~static_cast<LONG>(OpenSslShaExtensionsBit));
    }
    Log::Info(L"OpenSSL {}: OPENSSL_ia32cap_P (+0x{:X}) word [2] {:08X} -> {:08X}, SHA extensions off", When, Offset, Before, Capabilities[2]);
}

static void Start();
static void InstallHooks();

// Packed builds only: Core lost the race to UEngine::Init (#991: 8.50 on a slow PC, whose finders took 8.5 s past the
// stub's handover against the engine's ~5 s), so Init ran as the client's before Core's swaps of the virtuals it
// calls. On 3.5+ the engine is still held at UEngine::Start, and what Init missed is made up there.
static bool bEngineInitBeforeCore = false;

// Packed builds only. On the other builds the GetSourceIniHierarchyFilenames detour layers DedicatedServerEngine.ini
// over a server's config while the engine loads it, during PreInit, which on a packed build is over by the time Core
// may patch code, and the saved Engine.ini isn't read back into these shipping builds' config (a key written there
// reads as the build ships it), so the keys a server needs are merged into the loaded config instead, through the
// engine's own FConfigFile::CombineFromBuffer: DedicatedServerEngine.ini's bHasVoiceEnabled (the server forwards its
// players' voice) and bEnableDefaultServiceTracker, and the launcher's [XMPP] bEnabled=False (Core-Launcher
// ServerConfig). DedicatedServerEngine.ini's map and game mode are in DefaultEngine.ini too, and its [Core.Log] is
// only log verbosity.
// The identity service's Protocol goes back to the shipped https. The launcher's NoRedist\DefaultEngine.ini sets it to
// http for the client's purchase page (Core-Launcher PurchaseFlowConfig: Protocol://RedirectUrl/exchange), which a
// server never shows, and from 7.10 (CL-4667333) FBaseServiceMcp::GetBaseUrl (slot 10, 0x4B8BC0) has its config check
// the URL first (0x60D5A0): unless Protocol is https and ISslCertificateManager::IsDomainPinned(Domain), it calls
// FPlatformMisc::RequestExit(false), so the server quit as its game mode's auto login built the login URL. CoreRedirect
// sends the identity service's requests to the backend whatever their scheme.
// The sidecar service, which USidecarSys's island upload and checkin take their base URL from (7.00 CL-4629139 on,
// Creative), gets https and a host under .ol.epicgames.com, which CoreRedirect sends to the backend's /api/dss/v1
// routes; Core-Backend's hotfix sends the same section (services/fortnite/cloudstorage.js sidecarSection). The build
// ships it as http://127.0.0.1:8000 (Epic's servers had a sidecar process beside them).
// - 7.00 (#485): with the backend's own address (Protocol=http, Domain=<address>:<port>, the hotfix before #485) the
//   upload went to "https://127.0.0.1:<port>.ol.epicgames.com/api/dss/v1/...", which libcurl refuses ("Port number
//   ended with '.'"; LogSidecar "DssUpload failed: errors.com.epicgames.online.generic.connection_failure"), so no
//   island was saved and every checkout found none.
// - 7.10 (CL-4667333) and later: the base URL comes from the service's GetBaseUrl (its vtable 0x39B2B38, slot 10 =
//   0x4B8BE0; 7.20 0x3ACE940, slot 10 = 0x4D7060 with the check at 0x60F0A0), whose check (above) fails both halves of
//   the shipped URL, so the first island save of a 7.10+ Creative server would quit it. The build pins every host under
//   .ol.epicgames.com (the pin list is built in, no ini has [SSL] PinnedPublicKeys; account-public-service-prod03.
//   ol.epicgames.com passes it through that entry).
static constexpr uint32_t FirstSidecarChangelist = 4629139;

static void CombineServerConfig()
{
    FConfigCacheIni::CombineIntoEngineIni(L"Server config",
        L"[OnlineSubsystem]\r\nbHasVoiceEnabled=true\r\n"
        L"[OnlineSubsystemMcp]\r\nbEnableDefaultServiceTracker=false\r\n"
        L"[OnlineSubsystemMcp.OnlineIdentityMcp]\r\nProtocol=https\r\n"
        L"[XMPP]\r\nbEnabled=false\r\n");
    if (Packed::Changelist() >= FirstSidecarChangelist)
    {
        FConfigCacheIni::CombineIntoEngineIni(L"Sidecar service config",
            L"[OnlineSubsystemMcp.OnlineSidecarServiceMcp]\r\nProtocol=https\r\n"
            L"Domain=mcpsidecar-public-service-prod.ol.epicgames.com\r\n");
    }
}

void Boot::Initialize()
{
    Configuration::Load();
    Log::InitializeOrFallBack(L"Server");
    Log::KeepFromChildProcesses();
    // Which build this is, so a reporter's Server_log says whether a fix was in it: the release workflow passes the run
    // number (the release's build-N tag) and the commit (its first seven hex digits) to the compiler. A local build has
    // neither.
#if defined(CORE_BUILD_NUMBER) && defined(CORE_COMMIT)
    Log::Info(L"Core V2 starting (build-{}, commit {:07x})", CORE_BUILD_NUMBER, static_cast<uint32_t>(CORE_COMMIT));
#else
    Log::Info(L"Core V2 starting (a local build)");
#endif
    Log::Info(L"Made by Core, https://discord.gg/coreuni");
    DisableOpenSslShaExtensions();

    // On a packed build the image is still ciphertext at this point and the stub would overwrite anything patched
    // into it, so hand the rest over to a watcher that runs once the stub has finished. The command line whitelist is in
    // .rdata, which the stub leaves alone, and the engine filters its command line soon after the handover, so it goes
    // in now.
    if (Packed::IsPacked())
    {
        FCommandLine::ApproveServerSwitchesBeforeStub();
    }
    if (Packed::RunAfterStub(&Start))
    {
        return;
    }

    Start();
}

static void Start()
{
    CrashLog::Install();
    if (Packed::IsPacked())
    {
        ClearOpenSslShaCapability(L"at the stub's handover");
    }
    FCommandLine::ApproveServerSwitches();
    HonourTimerResolution();
    FortHostCommands::Listen();

    // Without its hooks the process would carry on as a game client (a window and a front end, Core-Launcher #4), which
    // the launcher would keep counting as a server: a server that can't start stops.
    if (MH_Initialize() != MH_OK)
    {
        Log::Fatal(L"MinHook failed to initialize");
    }

    // Packed builds only: vtable slots, not code, so they can go in before the packer's check, and first, before the
    // longer finders: the online subsystem starts during PreInit, a second or two after the stub hands over, and makes
    // its voice interface there, as a dedicated server's only when IsDedicated already says so and the config has voice
    // on. The config part goes in on the engine's thread as the subsystem first asks whether it is dedicated. (The
    // config finder reads FOnlineVoiceImpl::Init, so before its slot is swapped.)
    // 16.00 (CL 15685441): 17 s after the handover the engine is at its Init, and its code is whole after 11. Held first, then.
    if (Packed::IsPacked() && Finder::HasColdPieces() && Finder::ResolveEngineInit())
    {
        Packed::HoldEngineInitInImage();
    }
    if (Packed::IsPacked())
    {
        if (Finder::ResolveConfigCombine())
        {
            FOnlineSubsystemImpl::BeforeFirstDedicatedCheck = &CombineServerConfig;
        }
        // 13.00's subsystem can ask IsDedicated 0.3 s after the handover, before this thread has swapped it: the subsystem
        // went unrecorded, the config merge fell to InstallHooks, the voice interface failed and the MCP services lacked
        // the server's permission. The voice Init hook (FOnlineVoiceImpl::InitHK), which is in by then, swaps the slots
        // and runs a merge no ask has run, so Init's own IsDedicated call records the subsystem, as on 12.61.
        FOnlineVoiceImpl::Hook();
        FOnlineSubsystemImpl::HookVTablesOnce();
    }

    if (!Finder::ResolveRuntime())
    {
        Log::Fatal(L"Startup aborted: required addresses are missing");
    }

    // 11.00 (UE 4.24) on: hold UEngine::Init before the server finders, which take 3-5 s. The engine reaches Init about
    // as long after the stub hands over: Core was ahead by 0.4-1 s here, and on a faster PC behind (#831: CL-9603448 set
    // GEngine before ResolveServer ended, initialised as a client and never listened). The engine then waits at Init
    // until RunBeforeEngineInit below names InstallHooks.
    if (Packed::IsPacked() && Packed::Changelist() >= 9562734 && Finder::ResolveEngineInit())
    {
        Packed::HoldEngineInit(L"Default__GameEngine");
    }

    if (!Finder::ResolveServer())
    {
        Log::Fatal(L"Startup aborted: required addresses are missing");
    }

    // Packed builds only: the packer checks its decrypted code once as the engine's initial load ends, and a patch in
    // place by then hangs the game, so the engine starts as the client it is, untouched. Its own thread stops as it
    // enters UEngine::Init, the step after that check, and Core makes it a server there: everything from UEngine::Init
    // on (its game instance, the default map, Listen) then runs with Core's hooks in place, as on the other builds.
    if (Packed::IsPacked())
    {
        if (!Finder::ResolveEngineInit() || !Packed::RunBeforeEngineInit(L"Default__GameEngine", &InstallHooks))
        {
            Log::Error(L"Packed exe: making the engine a server once it is up instead, which may be too late for UEngine::Init");
            bEngineInitBeforeCore = true;
            Packed::WaitForCodeCheck();
            InstallHooks();
        }
        return;
    }

    InstallHooks();
}

static void InstallHooks()
{
    // On a packed build this runs once PreInit is over. FApp::ShouldUseThreadingForPerformance only matters to PreInit,
    // and its GIsServer/GIsClient stores have run, so HookAfterPreInit sets the globals themselves.
    const bool bAfterPreInit = Packed::IsPacked();
    if (bAfterPreInit)
    {
        ClearOpenSslShaCapability(L"after PreInit");
    }
    // The string references were first read as the packer's stub handed over, while its worker threads were still
    // decrypting part of the code; the finders from here on (UFortGameInstance::Init's on 5.40, #385) read them anew.
    if (bAfterPreInit)
    {
        Finder::RescanStringRefs();
        // 10.00 on: before the engine's first tick, where one of the packer's guards would add its unset key to GMalloc.
        Packed::ArmGuardKeys();
    }
    // 3.5+ packed builds check the code again on the engine's first ticks, and a patch in place by then crashes them at
    // frame 0. Everything below that changes data (GIsClient, the merged config, the MCP permissions, vtable slots)
    // still goes in now, before UEngine::Init; the detours and patched calls and branches are held, and so is the engine,
    // at UEngine::Start: it ticks with no map on unpatched code, and is then patched, made a server (GIsServer) and
    // started. The default map, Listen and the matchmaking registration all come after that, with every hook in place.
    const bool bHoldCode = Packed::ChecksCodeOnFirstTicks();
    if (bHoldCode)
    {
        Hooks::HoldCode();
    }
    if (!bAfterPreInit)
    {
        FApp::Hook();
    }
    FConfigCacheIni::Hook();
    UObject::Hook();
    FLinker::Hook();
    if (bAfterPreInit)
    {
        if (bHoldCode)
        {
            FEngineLoop::HookAfterPreInitUntilStart();
        }
        else
        {
            FEngineLoop::HookAfterPreInit();
        }
        // With GIsClient off, before UGameEngine::Init: a window the PreLoadScreen handed the engine gets no viewport.
        UGameEngine::ReleasePreLoadScreenWindow();
        if (void (*Combine)() = FOnlineSubsystemImpl::BeforeFirstDedicatedCheck.Exchange(nullptr))
        {
            Log::Warning(L"Server config: the online subsystem never asked whether it is dedicated, merging the server settings now");
            Combine();
        }
        // The MCP services read their configs during PreInit, before the FortMcpConfig hook below, so the server's
        // client permission goes into them here, before anyone can join.
        FFortMcpConfig::AddDedicatedServerPermissionsToLoadedServices();
        // 8.40+ reject Core's server assets pak in PreInit (it carries no signature of Epic's), so it goes in here, before
        // UEngine::Init loads anything from it.
        FPakPlatformFile::MountServerAssets();
        if (!Configuration::Get().IsBattleRoyale())
        {
            FPakPlatformFile::MountUnrequestedPaks();
        }
    }
    else
    {
        FEngineLoop::Hook();
    }
    UGameMapsSettings::Hook();
    UWorld::Hook();
    // 7.30's Polar Peak ice (CoreV2 #519): Athena_POI_Foundations' level Blueprint calls the stripped
    // SetDynamicFoundationTransform from its BeginPlay, before the game-thread queue below restores it. 9.40's placed
    // vehicle spawners bind their SpawnVehicle in their own BeginPlay (stripped to its Super call). The game mode makes
    // its AI director in PostInitializeComponents (InitializeActorsForPlay, after Listen): 10.10's Athena_GameMode has
    // AISettings from the start, and its CoreGameModeModifiers' PinkOatmealDeimosEncounterModifier spawns an
    // AFortAthenaMutator_Encounter (Retail Row's Fiends) whose BeginPlay needs the director; the first match had none.
    // 8.30+ (CL-5793395): the static meshes' navigation collision (UNavCollision::CreateOnServer, #792), which the
    // navigation octree reads as InitializeActorsForPlay registers the map's components, also after Listen. From the game
    // thread's first frame (below) it came after the first map's, which kept Athena_Terrain's meshes irrelevant.
    // 10.40+'s The Combine (#883): the course's item spawners spawn their pickups from their BeginPlay.
    // 11.40+'s quest pickups (the XP coins) bind their server half in their BeginPlay (Quests/QuestInteractableComponent.h).
    // 12.10+ map-placed portals (12.50's Party Royale bus, BP_Papaya_MatchmakingBus, CoreV2 #1161) ask for their link
    // (ServerSetLinkCode) as they begin play.
    // 12.50's Party Royale stage screen (BP_VideoMeshTrigger, CoreV2 #1159) reads its server's mesh node type as it begins
    // play; Epic's session set it as it registered (RegisterServer's MeshNode=).
    if (Configuration::Get().IsBattleRoyale())
    {
        UWorld::OnBeforeBeginPlay = [](UWorld* World)
        {
            // Out of the hang detector as the start-up task below is. A build held at UEngine::Start loads its first map with
            // the detector already running (FEngineLoop::Init ends by starting it): the finders here take 3.6 s on 14.00, and
            // 54 s on a PC short of processor time, where it ended the server.
            FSlowHeartBeatScope SuspendHeartBeat;
            // Builds with in-game matchmaking: the players who ready up on an ended match's end screen may wait for the server's next (HoldNextMatchPlayers).
            UWorld::bCanHoldConnections = AFortGameModeAthena::HasInGameMatchmaking();
            AFortGameMode::SetServerMeshNode(World);
            ABuildingFoundation::HookNatives();
            UFortKismetLibrary::HookSpawnPickupNatives();
            // 15.00+: conversations with characters, their server side (stripped).
            UConversationInstance::HookNatives();
            UFortNPCConversationParticipantComponent::HookNatives();
            UAthenaSpecialActorComponent::HookVTables();
            UFortConversationRequirement_HasService::HookVTables();
            // 16.00+: a character's storm service, before the services that sell it.
            UFortGameplayAbility_ShowFutureStormCircle::HookVTables();
            UFortConversationTaskNode::HookVTables();
            AFortAthenaVehicleSpawner::HookVTables();
            // 16.00's islands: their encounter group (stripped). After the spawners, which find the actors' BeginPlay slot.
            AFortVolume::HookVTables();
            // 13.40's cars: their starting fuel (stripped). After the spawners, which find the actors' BeginPlay slot.
            AFortDagwoodVehicle::HookVTables();
            UQuestInteractableComponent::HookVTables();
            // 16.00's crafting: the requests' server side, the giving and the match's results (stripped). After the quest
            // component, which finds the components' BeginPlay slot.
            UCraftingObjectComponent::HookCallSites();
            UFortControllerComponent_CraftingNetworkEvents::HookVTables();
            UFortGameStateComponent_Crafting::HookVTables();
            // 13.00+'s living world, the Loot Sharks: its manager's start, places and spawns (stripped). After the quest
            // component, which finds the components' BeginPlay slot.
            UFortAthenaLivingWorldManager::HookVTables();
            // 12.50+'s Party Royale: the item its Event Mode gives players instead of a pickaxe (stripped). After the quest
            // component as well.
            UFortGameFrameworkComponent_EventMode::HookVTables();
            // 13.00+'s fire: a burning building's look-up of the buildings around it (stripped).
            UFortCurieSpatialManager::HookCalls();
            UFortCurieSpatialManager::HookLandscapeFireCalls();
            // 12.10+ Creative: the Matchmaking Portal's island code (ServerSetLinkCode, its _Complete and the player's
            // ServerSetPortalLinkCode, stripped), and its "On With Timeout" lock at the game's start (OnMinigameStarted,
            // and the BeginPlay and EndPlay that bind it, stripped).
            UFortPortalComponent::HookNatives();
            UFortPortalComponent::HookVTables();
            UFortControllerComponent_Portal::HookVTables();
            // 12.50+'s Party Royale bus: its interaction prompt asks for a party, which a server doesn't have.
            AFortMatchmakingActor::HookVTables();
            // 12.50's Operation: Payload: the route splines and cameras register with the mutator, and its cart (stripped).
            URegisterWithMutatorComponent::HookVTables();
            AFortAthenaMutator_Uranium::HookVTables();
            // 13.40's Joy Ride: the way from the warmup to the squads' starts, the countdown and the respawns (stripped).
            AFortAthenaMutator_Nitrogen::HookVTables();
            // 16.20's Comeback: the better weapons, and a rarity for what a player picks up (stripped).
            AFortAthenaMutator_ItemPromotion::HookVTables();
            AFortAthenaMutator_Rebirth::HookVTables();
            // 15.50's Mando's Bounty: its hunters, which come with the storm's circles (stripped; 15.30 has them).
            AFortAthenaMutator_SafeZoneStateBasedActorSpawner::HookVTables();
            // 16.40's Impossible Escape (stripped). Before Midas' Revenge: it finds its slots by that class's own functions.
            AFortAthenaMutator_Daybreak::HookVTables();
            AFortAthenaMutator_ArsenicCore::HookVTables();
            // 14.10's Marvel Knockout: the rounds and each round's powers (stripped).
            AFortAthenaMutator_CobaltHighTower::HookVTables();
            AFortAthenaMutator_InventoryOverride_CobaltHighTower::HookVTables();
            // 14.20+'s modes with rules of their own: their warmup waits until the mode is set up (stripped).
            AFortAthenaMutator_GameModeBase::HookVTables();
            // 14.20's Marvel Takeover: the capture points, the storm circle's way and the win (stripped).
            AFortAthenaMutator_Hydrogen::HookVTables();
            // 14.30's Rally Royale: the route, the cars, the start, the race's order and its end (stripped).
            AFortAthenaMutator_Argon::HookVTables();
            // 15.00+'s Score Royale: the points, the teams' list and the bonus windows (stripped).
            AFortAthenaMutator_Score::HookVTables();
            // 15.10's Shockwave: the rounds, the pods and the end (stripped).
            AFortAthenaMutator_Phosphorus::HookVTables();
            // 16.10+'s Knockback, which 16.20 keeps without Shockwave: storing a player's multiplier (stripped).
            UFortGameplayAbility_KnockbackMutator::HookNatives();
            // 15.50's Bodyguard: the VIPs, their items, the squad's end with its VIP (stripped).
            AFortAthenaMutator_Bodyguard::HookVTables();
            // Its respawn waves (12.40+'s AFortAthenaMutator_RespawnWave, stripped): a team's dead come back together.
            AFortAthenaMutator_RespawnWave::HookVTables();
            // 14.20+'s Food Fight: a player whose team still respawns comes back (the playlist's time is 0).
            AFortAthenaMutator_Barrier::HookVTables();
            AFortGameModeZone::HookCreateAIDirector();
            if (Packed::Changelist() >= 5793395)
            {
                UNavCollision::CreateOnServer();
            }
        };
    }
    UNetDriver::Hook();
    AActor::Hook();
    UGameInstance::Hook();
    UFortGameInstance::Hook();
    UFortAssetManager::Hook();
    UGameFeatureAction_AddComponents::Hook();
    UFortGameFeaturePluginManager::Hook();
    UFortHotfixManager::Hook();
    FOnlineSubsystemImpl::Hook();
    FOnlineVoiceImpl::Hook();
    FFortMcpConfig::Hook();
    UMcpProfileGroup::Hook();
    AFortGameMode::Hook();
    AFortGameModeZone::Hook();
    AFortWorldManager::Hook();
    UFortTaggedActorsManager::Hook();
    AFortPlayerStartupController::Hook();
    AFortPlayerController::Hook();
    AFortPlayerState::Hook();
    UFortGlobals::Hook();
    UEngine::Hook();
    UGameEngine::Hook();
    UBuildingStructuralSupportSystem::Hook();
    if (Configuration::Get().IsBattleRoyale())
    {
        UGameMapsSettings::ModeDefaultMap = &AFortGameModeAthena::DefaultMatchURL;
    }
    UFortQuestManager::Hook();
    AFortPlayerPawn::Hook();
    Hooks::EnableAll();
    // Before the engine's Start is let go: the first map's OnBeforeBeginPlay above suspends the heartbeat.
    Finder::ResolveThreadHeartBeat();
    if (bHoldCode)
    {
        static constexpr void (*AtStart)() = []
        {
            // 16.20 on: the packer's periodic code checker (an FTicker delegate into a .text#2 VM) crashes the server
            // ~20 s in when it sees Core's .text patches. The ticker is running and its delegates are registered by now,
            // so redirect them to an inert tick before the hooks land; no .text is touched. No-op on older builds.
            Packed::DisablePeriodicCheckers();
            Hooks::ReleaseCode();
            FEngineLoop::ServerAtStart();
            UEngine::SuspendHeartBeatDuringLoadMap();
            UEngine::BindNetworkFailureLog();
            // UGameEngine::Start's StartGameInstance moves a dedicated server's game instance to the DedicatedServer
            // feature (8.30+), which it refuses until the asset manager has it: without these the server stayed in
            // /Temp/Untitled_0, never loaded its map or registered its session.
            if (bEngineInitBeforeCore)
            {
                UFortGameInstance::InitMissed();
                UFortAssetManager::StartInitialLoadingMissed();
            }
            UFortGameFeaturePluginManager::LoadBuiltInGameFeaturePluginsMissed();
            UFortGameFeaturePluginManager::LoadBuiltInGameFeaturePluginsForStartMap();
        };
        if (!Packed::RunBeforeEngineStart(AtStart))
        {
            Log::Error(L"Packed exe: patching the code now, before the packer's check on the first ticks, which it may not survive");
            AtStart();
        }
    }

    GameThread::Enqueue([]
    {
        // This runs in the engine's first frame with the map (after LoadMap), before its world ticks, and takes seconds
        // (9.10 CL-6639283: about 11 s here, more on a slower PC). The engine's hang detector ends a game thread that sends
        // no heartbeat for HangDuration (25 s; fatal on 9.10, #690), so Core's start-up is held out of it as the engine's
        // own slow work is (FSlowHeartBeatScope).
        const auto Start = std::chrono::steady_clock::now();
        FSlowHeartBeatScope SuspendHeartBeat;
        // A build that isn't held at UEngine::Start loads its first map before the detector starts (FEngineLoop::Init).
        UEngine::SuspendHeartBeatDuringLoadMap();
        UEngine::BindNetworkFailureLog();
        CrashLog::ReserveStack();
        CrashLog::LogEngineHangs();
        FCommandLine::CheckServerSwitches();
        // Battle Royale servers register with the matchmaking service after "Dedicated Server Ready!" (Core-Docs
        // Athena-Boot-1.7.2.md §1 B7).
        if (Configuration::Get().IsBattleRoyale())
        {
            FCommandLine::AddSwitch(L"EnableMMS");
        }
        FCommandLine::RestoreSwitch(L"EnableMMS");
        // The bots-only test match (-CoreBotMatch) has nobody in it but the replay recorder's spectator, whose logout
        // when its upload fails restarts the session ("Logout called on final player"): it records no replay.
        if (Configuration::Get().bBotMatch)
        {
            FCommandLine::AddSwitch(L"noreplays");
        }
        UGameEngine::SetServerTickRate();
        // Where Core's natives go for the game's Blueprint delegates to call (UClass::AddNativeFunction), before the
        // HookVTables and HookNatives below add theirs.
        Finder::ResolveClassFunctionMap();
        AFortGameModeZone::HookVTables();
        AFortGameModeAthena::HookVTables();
        UFortVisibilityComponent::HookVTables();
        UAbilitySystemComponent::HookVTables();
        UFortAbilitySystemComponent::HookCallSites();
        // The quests' Ability events, bound as each player possesses a pawn, and the waves their conditions ask for (1.1 to
        // 1.9's own SendStatEventWithTags reads those itself).
        Finder::ResolveAbilityCommittedCallbacksLive();
        if (Natives::UFortQuestManager_bStatEventsStripped)
        {
            Finder::ResolveMissionLastWaveLive();
        }
        // The shots' hit markers (8.30 on), bound as each player possesses a pawn.
        UFortGameplayAbility_RangedWeapon::CanConfirmTargetData();
        UFortGameplayAbility_RangedWeapon::InstallShotgunFixup();
        UFortKismetLibrary::HookNatives();
        ABuildingSMActor::HookVTables();
        ABuildingContainer::HookVTables();
        ABuildingActor::HookVTables();
        UFortMissionLibrary::HookNatives();
        AFortMission::HookNatives();
        AFortPlayerStartupController::HookNatives();
        AFortMission_RiftSpawners::HookNatives();
        UFortGameplayAbility::HookNatives();
        UFortGameplayAbilityAthena_PeriodicItemGrant::HookNatives();
        UFortHeldObjectComponent::HookNatives();
        AFortWeapon::HookNatives();
        AFortPlayerController::HookVTables();
        // After AFortPlayerController::HookVTables: RemoveItem asks for the RemoveInventoryItem slot found there.
        UInventoryManagementLibrary::HookNatives();
        AFortPlayerControllerZone::HookVTables();
        // Each player's own camera cache (#567), before ServerUpdateCamera and the replication graph read it.
        AFortPlayerCameraZone::HookVTables();
        AFortPlayerControllerPvE::HookVTables();
        AFortPlayerControllerOutpost::HookVTables();
        AFortPlayerControllerDeployableBase::HookVTables();
        UFortDeployableBaseLibrary::HookNatives();
        AFortGameStateZone::HookApplyWaveBasedModifiers();
        AFortGameStateZone::HookNatives();
        AFortQuickBars::HookVTables();
        AFortPickup::HookVTables();
        AFortPickup::HookNatives();
        AFortObjectiveBase::HookVTables();
        UFortSchematicItem::HookVTables();
        UFortWorldItem::HookVTables();
        UFortNeverPersistItemDefinition::HookVTables();
        AFortMission::HookCallSites();
        AFortMission::HookVTables();
        AFortMissionManager::HookVTables();
        AFortGameMode::HookCallSites();
        AFortWorldManager::HookCallSites();
        UFortMcpProfileWorld::HookVTables();
        AFortGameSession::HookVTables();
        AFortGameSession::HookCallSites();
        AFortPlayerController::HookReconnectVTables();
        // The pawn-death handler's stripped death drop: Battle Royale's and Save the World's.
        AFortPlayerController::HookDropItemsOnPawnDestruction();
        AFortAIGoalManager::HookCallSites();
        AFortAIGoalManager::HookNatives();
        AFortMission::HookEncounterAssignmentNatives();
        AFortAIDirector::HookNatives();
        UFortAIEncounterInfo::HookCallSites();
        UFortBTTask_SetFrustrationDiscouragement::HookVTables();
        UFortQueryGenerator_Enemies::HookVTables();
        UFortQueryGenerator_LootGoalsAthena::HookCallSites();
        UFortQueryContext_EncounterPrimaryAssignmentGoals::HookVTables();
        UFortQueryContext_EncounterGoalsCenterLocation::HookVTables();
        // After the two above, which find the EQS slots and the goal checks these need.
        UFortQueryGenerator_AssignmentGoal::HookVTables();
        UFortQueryTest_HasNearbyEncounterGoals::HookVTables();
        UFortQueryTest_GoalBase::HookVTables();
        UFortQueryGenerator_LootGoalsAthena::HookVTables();
        UFortQueryContext_AllGoals::HookVTables();
        UFortBTContext_SuppressGoalUpdate::HookVTables();
        AFortAIPawn::HookVTables();
        AFortAIPawn::HookNatives();
        ABuildingTrapDefender::HookNatives();
        // The B.A.S.E.'s effects on the traps in its area.
        AFortConstructorBASE::HookTimers();
        AFortPlayerPawn::HookVTables();
        AFortPlayerPawn::HookPickupVTables();
        AFortPlayerPawn::HookZiplineVTables();
        AFortPlayerPawn::HookCallSites();
        AFortPlayerPawn::HookLastEquippedWeaponVTables();
        AFortPlayerPawn::HookNatives();
        AFortPlayerPawn::HookManualReviveNative();
        AFortPlayerPawn::HookGameStateModifiedGravityNative();
        AFortPlayerPawn::HookServerThrowCarriedPlayerNative();
        AFortPlayerPawn::HookGroupEmoteNative();
        AFortPlayerPawn::HookForceOpenParachuteNative();
        AFortPawn::HookEmoteNatives();
        AFortPawn::HookEquipMontageNatives();
        // 12.40: Ride the Lightning's escort and spotter vehicles' stripped speed setter.
        UFortMovementComp_GroundSpline::HookNatives();
        UNetDriver::AddPreReplicationCallback(&AFortPawn::RemoveDestroyedWeaponsFromLists);
        ACharacter::HookCheatMovement();
        ACharacter::OnCheatMovement = &UFortCheatManager::OnCheatMovement;
        // Before UFortCheatManager's, which hides the child cheat managers' cheats without a body.
        UFortCheatManager_ArsenicInterface::HookNatives();
        UFortCheatManager_Vendetta::HookNatives();
        UFortCheatManager_Cobalt::HookNatives();
        UFortCheatManager::HookNatives();
        UFortCheatManager::HookVTables();
        UFortCheatManager_Coupled::HookVTables();
        Finder::ResolveNavigationSystemLive();
        // Save the World (#469): the zones' static meshes get the navigation collision a server's have, which the husks'
        // navmeshes are built on. Battle Royale from 8.30 gets it before the map's components register (OnBeforeBeginPlay
        // above): its AI walks Epic's navmeshes (10.10's Retail Row Fiends: Athena_Nav_Mall's Deimos navmesh had only the
        // landscape under the mall, so every rift's Deimos_EQS_RiftSlots failed, the Fiends spawned in the rift or in the
        // ground and couldn't path to a player, #792). Older Battle Royale keeps the bot backport's navmesh as it is.
        if (!Configuration::Get().IsBattleRoyale())
        {
            UNavCollision::CreateOnServer();
        }
        // The server-only plugin that gives the game mode its players' Vivox tokens (the "VoiceChatToken" modular
        // feature), which the client builds lack: registered once the backend has shared its Vivox signing.
        FVivoxVoiceChatTokenModule::StartupModule();
        // The supply drop's stripped pickup natives: Battle Royale's crates and Supply Llamas, and Save the World's Frostnite
        // supply drops (EndlessModeSupplyDrop_C is an AthenaSupplyDrop_C).
        AFortAthenaSupplyDrop::HookNatives();
        // The perks of the weapons Frostnite's supply drops give.
        UFortWeaponItemDefinition::HookNatives();
        // 12.00: a shakedown's reveal (GAB_InterrogatePlayer_Reveal): the indicated actors' stripped natives (#999).
        UFortIndicatedActorManagementLibrary::HookNatives();
        UFortControllerComponent_IndicatedActorManagement::HookNatives();
        // 7.40 on: the quest lists the native senders' listener check reads (#738, #740).
        UFortQuestManager::HookNatives();
        // 15.00: the server half of the map discovery (#1245).
        UFortControllerComponent_MapDiscoverability::Hook();
        // 9.00's Wargames: the Time Cheats' wave timer and the Safety Zone's generator bubbles (#655).
        UFortMissionTimerComponent::HookNatives();
        AFortMissionStormShield::HookNatives();
        AFortMissionStormSafeZone::HookNatives();
        // Save the World's placed hoverboards (Mission_VehiclePlacement).
        if (!Configuration::Get().IsBattleRoyale())
        {
            AFortMission_VehicleSpawn::HookVTables();
        }
        // The Storm Shield's admin structure limit, set again after the game's own at the match's start.
        if (!Configuration::Get().IsBattleRoyale())
        {
            AFortGameModeOutpost::HookNatives();
            // From 10.x (absent in 9.30, present in 10.40): the game state's mission start status, which the Storm Shield console's expansion reads (#1048).
            AFortGameModeOutpost::HookVTables();
        }
        // The Storm King's fight reports (Mission_DUDEBRO).
        AFortGameStateBoss::HookNatives();
        // Frostnite: the score for putting BluGlo in the Burner.
        AFortPlayerStateEndless::HookNatives();
        // The dungeons' ghosts (Mission_Starlight).
        UFortControllerComponent_Ghost::HookNatives();
        if (Configuration::Get().IsBattleRoyale())
        {
            // The Athena AI controllers' sight (#605), before the first one is made.
            UAthenaAIPerceptionComponent::EnableServerSenses();
            // The players' footsteps reaching that AI's hearing (#730).
            UAthenaAISense_Hearing::HookCallSites();
            // 13.00+: the AI pawns' detail levels, which only the AI director raises again (a hooked Loot Shark).
            UFortAthenaAILODComponent::HookCallSites();
            // 10.40's The End (BP_NightNight_Scripting): its three natives' bodies are missing from the exe.
            ANightNightBase::HookNatives();
            // 14.50+: a season's last event sends its players to sleep.
            AFortAthenaMutator_SpecialEvent::HookNatives();
            UFortControllerComponent_SpecialEvent::HookVTables();
            UFortControllerComponent_GameplayCinematic::HookNatives();
            Finder::ResolveLootTierRedirectLive();
            Finder::ResolvePlaylistDataTablesLive();
            AFortPlayerControllerAthena::HookCallSites();
            AFortPlayerControllerAthena::HookVTables();
            UFortControllerComponent_Aircraft::HookVTables();
            // 12.00+: items that give their uses back over time (the Bottomless Chug Jug, #1202).
            UFortControllerComponent_RechargeWeapons::HookVTables();
            // 14.00+: the Fishing Collection's catches.
            UFortControllerComponent_Collections::HookNatives();
            // 15.00+: bars for the match's place.
            UFortControllerComponent_InventoryService::HookNatives();
            // 15.00+: the bounty boards say whether there is a bounty.
            ABuildingGameplayActorTransientQuest::HookNatives();
            // 15.20+: who spectates a player with a bounty sees it.
            UFortPlayerBountyGameplayAbility::HookNatives();
            // A special event's bus (12.61's Device): the boarding player's pawn goes.
            AFortPlayerStateZone::HookVTables();
            // 14.20+'s Party Royale: a player who joins or dies is queued for a pawn (stripped, #1241).
            UPlayspaceComponent_PlayerSpawning::HookNatives();
            // 15.30+: Party Royale's own places to spawn (stripped).
            UPapayaPlayerSpawningComponent::HookVTables();
            // 12.40's long-use notifies (the Spy Games' intel drop's searching sound for the other players).
            UFortControllerComponent_Interaction::HookVTables();
            AFortPlayerPawnAthena::HookNatives();
            AFortPlayerPawnAthena::HookVTables();
            AFortAthenaExitCraftSpawner::HookNatives();
            ABuildingFoundation::HookNatives();
            ABGAConsumableSpawner::HookNatives();
            AFortPoiManager::HookNatives();
            AFortAthenaVehicle::HookVTables();
            // 13.40's cars: a rider who leans out breaks the window (stripped).
            AFortDagwoodVehicle::HookCallSites();
            // ... and a Gas Can or a pump fills the tank (the second interaction, stripped).
            AFortDagwoodVehicle::HookInteract();
            // 16.20 on: off-road tyres count for the quests and the XP (the event is stripped).
            AFortDagwoodVehicle::HookNatives();
            // 12.60+: Bud the Mushroom takes the wood he is fed (stripped).
            AFortAIBuddy::HookCallSites();
            // 8.20+: a player's map and world markers shown to their squad.
            UAthenaMarkerComponent::HookVTables();
            // 8.40's Air Royale: the mutator's planes and its floating upgrades (#609, #611).
            AFortAthenaMutator_Goose::HookNatives();
            // Team Rumble's items for who joins late (off unless a config turns it on).
            AFortAthenaMutator_TDM::HookNatives();
            // 8.50's Endgame: the stone capture, the gauntlet's give, the team loadouts and the death removals.
            AFortAthenaMutator_Ashton::HookNatives();
            // 9.01's Wick's Bounty: the bots' pawns told of as a client's loaded pawn is (the token payout on death).
            AFortAthenaMutator_Wax::HookNatives();
            // 15.30's Mando's Bounty, after its parent's: the bounties, the hunters' credits, the Mandalorian (stripped).
            AFortAthenaMutator_Vendetta::HookVTables();
            // 10.10's Retail Row Rift Zone: the encounter mutator kills the rifts it is told of (#792).
            AFortAthenaMutator_Encounter::HookNatives();
            // 11.10's Storm King: the team's place only at the end, his weak points' challenge (#905).
            AFortAthenaMutator_DadBro::HookNatives();
            // 10.20+'s guided tutorial: the ambush's stripped handlers, and each lesson in the log (#912).
            AFortAthenaTutorial_Ambush::HookNatives();
            AFortAthenaTutorialBase::HookVTables();
            // The storm circles on given places (9.40+; 11.10's on the Storm King), stripped but for their data (#905).
            AFortAthenaMutator_CenterSafezonesOnPOIs::HookVTables();
            // 12.20+ Spy Games' Knockout: the bracket's rounds, stripped from the mutator's OnGamePhaseChanged (Core-Backend #518).
            AFortAthenaMutator_Cobalt::HookVTables();
            // 12.60 to 14.20's Operation: Infiltration: its rounds.
            AFortAthenaMutator_RoundHelper::HookNatives();
            // Score Royale: the best teams' players on every map.
            AFortAthenaMutator_MarkerUtilities::HookNatives();
            // 13.40+: Knockout: Shuffle's random loadouts.
            AFortAthenaMutator_InventoryOverride::HookNatives();
            // 9.00+ deploy-to-vehicle mutators (9.30's Storm Chasers Driftboard): the bus jump's vehicle and its seating (#728).
            AFortAthenaMutator_DeployToVehicle::HookVTables();
            // 8.00+ LTM items: the give-items mutators' natives (Food Fight's glider and grappler, Gun Game, Air Royale; #643).
            AFortAthenaMutator_GiveItemsAtGamePhaseStep::HookNatives();
            // The same under 7.40's name, its one give-items mutator.
            AFortAthenaMutator_GiveItemsAtPhase::HookNatives();
            // 13.30+: Payback!'s marks and double points.
            AFortAthenaMutator_Payback::HookNatives();
            // 9.30's Swap: each rotation's loadout, stripped from SetLoadout (#731).
            AFortAthenaMutator_LoadoutSwap::HookNatives();
            // 6.31 on: the slot the eliminations of Team Rumble and the other respawn modes are scored by, found here so a
            // boot's log says whether it is (#906).
            AFortAthenaMutator::HasOnPostEarnedKill();
            // 9.00 on: the slot of Creative's Harvest Multiplier and the mutator loop that reaches it, found here so a boot's log
            // says whether it works.
            if (Finder::ResolveAdjustResourcesEarnedLive(AFortAthenaMutator_ResourcesEarned::ResourcesEarnedMultiplierOffset()))
            {
                FFortMutatorIterator::IsAvailable();
            }
            // 9.20 on: a player's change of teams (9.30's Tag makes its two teams with it).
            UFortKismetLibrary::HookChangeTeam();
            // 9.21 on, Horde Rush: each area's enemies drop from the area's loot tier group.
            AFortAthenaMutator_Mash::HookNatives();
            // 15.20's The Floor is Lava tournament: the outfit and pickaxe that come with the bucket (stripped).
            AFortAthenaMutator_GiveCosmeticsOnItemPickup::HookVTables();
            // 10.40's Arsenal (Gun Game): the tier weapons, the server half of OnGamePhaseChanged and the kill handler (#888).
            AFortAthenaMutator_GG::HookNatives();
            // 12.00+'s Spy Games: the perk component's stripped bodies (the perk screen's offer, the pick, the tech; Core-Backend #518).
            UFortControllerComponent_PerkSystem::HookCallSites();
            // 12.00+: the weapon or gadget a picked tech gives (its timer callback is stripped; CoreV2 #1068).
            UFortGameplayAbility_SpyTech_GrantItem::HookCallSites();
            // ... and the ammo its modes, Knockout and Payload give every few seconds.
            UFortGameplayAbility_SpyTech_GrantItemMulti::HookCallSites();
            // 10.40's The Combine: the player's control type, stripped from DetermineControlType (#850).
            AFortAthenaMutator_Crucible::HookNatives();
            // 8.40's Food Fight: Deep Fried: the lava stops at the mascots (#614).
            AAthenaFillFloor::HasSetCapHeight();
            // 8.30's Pirate Cannon: firing the passenger (ServerFireActorInCannon_Implementation, stripped).
            AFortWeaponRangedMountedCannon::HookVTables();
            // 9.10's vehicle seat weapons (the Pirate Cannon's): EquipVehicleWeapon, stripped, after OnPawnEnterSeat (#693).
            UFortVehicleSeatWeaponComponent::HookVTables();
            // ... and taking it back on the way out: OnExitVehicle's step and ForceEquipValidWeapon, both stripped (#698).
            AFortAthenaVehicle::HookVehicleInterfaceVTables();
            // 10.00+'s B.R.U.T.E.: the same step in AFortCharacterVehicle's OnExitVehicle and seat change (#787).
            AFortCharacterVehicle::HookVehicleInterfaceVTables(AFortAthenaVehicle::OnExitVehicleSlot());
            // ... and the pickups it walks over, stripped.
            AFortCharacterVehicle_Ostrich::HookNatives();
            AFortPlayerController::HookForceEquipValidWeaponVTables();
            // ... and an ability's own weapon for the seat (EquipVehicleWeapon, stripped).
            UFortGameplayAbility::HookVehicleWeaponNative();
            AFortOctopusVehicle::HookCallSites();
            // ... and what it does to a building it runs into (cut).
            AFortOctopusVehicle::HookDispatchPhysicsCollisionHit();
            // ... and the towhook aim its driver sends (ServerUpdateTowhook_Implementation, stripped).
            AFortOctopusVehicle::HookVTables();
            // The X-4 Stormwing: the damage it takes from the buildings it flies through (AddImpact, stripped).
            AFortAthenaFerretVehicle::HookCallSites();
            Finder::ResolveAthenaHeroLive();
            AFortPlayerController::HookPostPlaceDecoActor();
            ABuildingItemCollectorActor::HookVTables();
            // 8.30's Reboot Van: the reboot its interaction's timer runs.
            ABuildingGameplayActorSpawnMachine::HookNatives();
            AFortMinigameScoreRegistry::HookNatives();
            AFortMinigameState::HookNatives();
            // 7.00's Creative: the rifts, the islands' load and save, the Creative RPCs and the minigames' start.
            AFortAthenaCreativePortal::HookNatives();
            AFortPlayerControllerAthena::HookCreativeVTables();
            // 7.10's island codes, publishing and backups (#488).
            AFortPlayerControllerAthena::HookCreativeIslandTools();
            // 12.00+ Creative (#1056): the island's budget takes the actors put on it (after HookCreativeVTables, whose
            // move tool finder finds CanAddActors).
            UFortVolumeObjectTrackingComponent::HookNatives();
            // 15.30+: the record in a playset's or prop's own package stays as it is loaded (before the two below, which need it).
            ULevelSaveRecord::HookVTables();
            // Prop prefabs and galleries (bUsePlaysetProps, #1123): their props loaded as the volume takes the record.
            UFortPlaysetItemDefinition::HookVTables();
            UFortPlaysetPropItemDefinition::HookVTables();
            // 7.30's island edit permissions: the players on the island told of a change (the Creative phone).
            UFortLevelSaveComponent::HookPermissions();
            AFortMinigame::HookNatives();
            // Creative's creature spawner (8.00 on, #566): its rift, the rift's RiftCreated event and the settings its knobs pick.
            ABuildingProp_DeimosSpawner::HookVTables();
            // 10.40+ Creative (#847): the creature placer's rift as its game sets up.
            ABuildingProp_CreaturePlacer::HookVTables();
            // 11.00 Creative: the Lock Device (LockObject, stripped).
            ABuildingProp_LockDevice::HookVTables();
            // 12.00's Season 12 locks (ID scanners, keycard doors): the door walls' IOpenableInterface Open / Close (stripped).
            ABuildingWall::HookVTables();
            // 10.20+ Creative: the Conditional Button's lock (Unlock, stripped).
            UFortCreativeKeyLockComponent::HookNatives();
            // 16.00: what its devices charge for an item (TakeWorldResourcesFromPlayer, which takes nothing).
            UFortCreativeCostComponent::HookNatives();
            // 16.10+: the Save Point device's loads and the island's answer whether players may clear their saves (stripped).
            UFortCreativePersistenceComponent::HookNatives();
            UFortVolumePersistenceOptions::HookNatives();
            // 10.20+ Creative: the Capture Area's item capture (CaptureItemsFromPickup / FromPlayer, RemoveItemsFromPlayer, stripped) and its
            // watch on the inventories of the players inside (BindToControllerInventoryChangedEvent, stripped).
            ABuildingProp_CaptureArea::HookCallSites();
            // 10.20+ Creative: the devices' item lists (AddItem, AddItemsFromSpawnParams, RemoveItem, ClearItems, stripped).
            UFortMinigameItemListComponent::HookNatives();
            // 12.10+ Creative (#1098): the vending machine's and Item Spawner's Clear Items (ClearAllItems, stripped).
            UFortMinigameSpawnerComponent::HookNatives();
            // 10.20+ Creative: what becomes of a device's items (AddPickupInstigator, stripped), for the Capture Item Spawner's team, score,
            // drop and respawn (its item count, stripped).
            UFortPickupInstigatorRegistryComponent::HookNatives();
            ABuildingProp_CaptureItemSpawner::HookNatives();
            // 7.40+ Creative: the radio's track and playback options (StartSongForOptionsChange, stripped).
            ABuildingPropMusicPlayer::HookNatives();
            // 10.20+ Creative: the radio's "Play During ..." options and its play and stop channels (OnMinigameStateChanged,
            // PlayReceiver, StopReceiver, stripped).
            ABuildingPropPlaygroundMusicPlayer::HookNatives();
            // 9.10 Creative: device and prop options (SetPropertyOverrideValues, stripped).
            UFortActorOptionsComponent::HookCallSites();
            // 9.20+ Creative (#714): the devices' channels (trigger to receiver messages, stripped).
            UFortGameplayMessageDispatcherComponent::HookMessageComponents();
            // Creative: only players with edit rights change a device's options and channels. After the two above.
            AFortPlayerController::HookActorOptionsNatives();
            // 10.31+ Creative: the creature placer's channel as its creature is eliminated (SendTriggerMessage, stripped).
            ABuildingProp_CreaturePlacer::HookCallSites();
            // 13.40+ Creative: the AI director's list of the creature spawners, which the nav mesh builds around first.
            ABuildingProp_AISpawner::HookCallSites();
            AAthenaCreativeRift::HookVTables();
            // 8.00+ Creative (#596): an island's Time of Day setting, its own time of day manager.
            UFortVolumeTimeOfDayComponent::HookVTables();
            // 9.00+ Creative (#684): the machine's SettingsVolume, which links it to its volume on the clients (the GAME tab).
            AFortMinigameSettingsBuilding::HookVTables();
            AFortGameModeAthena::HookBuildingVTables();
            AFortGameModeAthena::HookCallSites();
            AFortGameStateAthena::HookCallSites();
            AFortSafeZoneIndicator::HookCallSites();
            // 8.20+: the server's team and squad maps from the game members Core adds (CoreV2 #586), found now for the log.
            if (AFortGameStateAthena::HasGameMemberInfoArray())
            {
                Finder::ResolveGameMemberAddedLive(FGameMemberInfoArray::OwningGameStateOffset());
                // Two scans of the whole code (0.22 to 0.27 s on 13.x): left to the first elimination, it held the match for that long.
                Finder::ResolveGameMemberRemovedLive(FGameMemberInfoArray::OwningGameStateOffset());
            }
            // 12.00+: scans of the whole code too (0.15 to 0.19 s on 13.00), which the first player's elimination spent
            // (AFortPlayerControllerAthena::PlaceTeamOut).
            if (Natives::AFortPlayerControllerAthena_SetTeamPlace)
            {
                Finder::ResolveTeamIsDeadLive();
            }
            AFortGameModeAthena::HookMatchAssignmentVTables();
            UNetDriver::AddPreReplicationCallback(&AFortPlayerController::ReplicateServerFinishedLoadingAfterGameState);
            UCharacterMovementComponent::HookServerMove(L"/Script/FortniteGame.FortMovementComp_CharacterAthena");
        }
        else
        {
            // Save the World's hoverboards (the zones' JackalVehicle_Campaign_C and the personal one): the driver's state,
            // stripped from the server as in Battle Royale (11.x AFortPhysicsPawn::ServerMove_Implementation, slot 0xEC).
            // Without it the server's board never moved: the rider was stuck on it and left it where they got on (#927).
            AFortAthenaVehicle::HookVTables();
            // 9.10+ Save the World: the R.O.S.I.E. turrets' guns, given and taken back as Battle Royale's vehicle seats' are
            // above, and War R.O.S.I.E.'s energy gun.
            UFortVehicleSeatWeaponComponent::HookVTables();
            AFortAthenaVehicle::HookVehicleInterfaceVTables();
            AFortPlayerController::HookForceEquipValidWeaponVTables();
            UFortGameplayAbility::HookVehicleWeaponNative();
            // The BluGlo pylons' output: the Difficulty Pylon's vote, the storm shield's growth.
            ABuildingItemCollectorActor::HookCampaignVTables();
            // Ventures' weapon vending machines (13.30).
            ABuildingPhoenixItemCollectorActor::HookVTables();
        }
        // An inventory's stack and overflow rules and its InitializeExistingItem: 0.6 to 0.8 s on 13.x, which the first item
        // given or picked up spent in one frame.
        Finder::ResolveBackpackLive(AFortPickup::PrimaryPickupItemEntryOffset(), UFortWorldItem::ItemEntryOffset());
        Finder::ResolveInventoryLive();
        // More searches that waited for play and read the whole code on some builds: an item entry's states where MarkDirty is
        // inlined into SetStateValue (the first item), and the gameplay modifiers' function where the build has no stat names
        // (1.7.2: the first player's possession). Each is searched for once, here or there.
        Finder::ResolveItemEntryStateLive();
        Finder::ResolvePersistentGameplayEffectsLive();
        // The profile requests Core sends (UFortMcpProfileSubgame::UpdateQuests and others): 0.2 s on 13.00, which the first
        // quest save spent in the frame of a player's elimination.
        Finder::ResolveOutpostMcpRequestLive();
        if (SuspendHeartBeat.IsSuspended())
        {
            Log::Info(L"Core's start-up on the game thread took {} ms with the hang detector's heartbeat suspended",
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - Start).count());
        }
    });

    Log::Info(L"Core V2 startup complete");
}
