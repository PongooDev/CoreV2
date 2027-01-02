#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "Templates/SharedPointerInternals.h"

class FOutputDevice;
class FPlatformFileManager;
class IPlatformFile;
class FPakPlatformFile;
class FLinkerInstancingContext;
class UFortAssetManager;
class UFortGameData;
class UGameDataBR;
class UGameDataCosmetics;
class UGameDataSTW;
class IModularFeatures;
class FThreadHeartBeat;
class UFortAbilitySystemComponent;
class UAthenaAIPerceptionManager;
class UAthenaMarkerComponent;
class AAthenaAIController;
struct FActiveGameplayCueContainer;
struct FActiveGameplayModifier;
struct FFortAthenaLoadout;
struct FGameplayAbilityActivationInfo;
struct FGameplayAbilityRepSharedAnim;
struct FWeakObjectPtr;
class UNavigationSystem;
class ANavigationData;
class AFortAthenaAIBotController;
class AFortNavigationGraph;
class UBuildingStructuralSupportSystem;
struct FMinimalGameplayCueReplicationProxy;
struct FNavGraphCells;
struct FBox;
class FOutputDeviceRedirector;
class AActor;
class AWorldSettings;
class AFortAthenaMutator_Bots;
class FNetGUIDCache;
class FNetworkObjectList;
class FObjectReplicator;
class FOutBunch;
class AActor;
class AController;
class AFortGameMode;
class AFortInventory;
class AFortWeapon;
class UFortWorldItem;
class UFortItem;
class UFortWorldItemDefinition;
struct FGuid;
struct FFortCreatePickupData;
class AFortGameState;
class AFortGameStateZone;
class UFortMissionInfo;
struct FFortMissionManagerRecord;
class AFortGameModeZone;
class AOnlineBeaconHost;
class AFortPlayerController;
class UFortPickupInstigatorRegistryComponent;
class AFortPlayerControllerAthena;
class AFortPlayerPawnAthena;
class AFortPlayerStateAthena;
class AFortPlayerStateZone;
class AFortTeamInfo;
class AFortTeamPrivateInfo;
class AFortGameModeAthena;
class AFortAthenaMapInfo;
class AFortGameStateAthena;
class AFortAthenaSupplyDrop;
class AFortSpecialActorReplicationInfo;
struct FSpecialActorInitData;
class ABuildingActor;
class ABuildingFoundation;
struct FFortBuildingRandomList;
class APlayerState;
class APlayerController;
class AFortPlayerState;
class AFortPlayerPawn;
class UFortItemDefinition;
class UFortWeaponItemDefinition;
class UFortSchematicItem;
class UFortSchematicItemDefinition;
class UFortQuestManager;
class UFortRegisteredPlayerInfo;
class UGameInstance;
struct FGameplayTagContainer;
class AFortWorldManager;
class APawn;
class FGameServiceMcp;
class FOnlineSubsystemImpl;
class FOnlineSubsystemMcp;
class FUniqueNetId;
class IOnlineSession;
class IHttpRequest;
class UMcpProfile;
class UMcpProfileGroup;
struct FMcpServiceConfig;
struct FProfileHttpRequest;
class FString;
struct FUniqueNetIdRepl;
class AFortAthenaAircraft;
class UFortControllerComponent_Aircraft;
class UActorChannel;
class UChannel;
class UNetConnection;
struct FNetViewer;
class FTextLocalizationManager;
class IConsoleManager;
template <typename T>
class TArray;
template <typename InElementType>
class TArrayView;
class AFortAthenaVehicle;
class FScriptArray;
class UGameViewportClient;
class UFortUITeamInfo;
struct FFortTeamMemberInfo;
class UAthenaHUDContext;
class ULandscapeHeightfieldCollisionComponent;
class FFortMatchmakingUtility;
class ULocalPlayer;
class FUObjectArray;
class UClass;
class UEngine;
class UFunction;
class UGameEngine;
class UGameInstance;
class UNetDriver;
class UObject;
class UActorComponent;
class UAbilitySystemComponent;
class IAbilitySystemInterface;
class UFortHero;
class UFortGadgetItemDefinition;
class UFortAbilityKit;
class UFortHomebaseManager;
class UFortMcpProfileCampaign;
class UFortPersonalVehicleItem;
struct FFortSavedModeLoadout;
class UGameplayAbility;
class UScriptStruct;
struct FGameplayAbilitySpec;
struct FGameplayAbilitySpecHandle;
struct FActiveGameplayEffectHandle;
struct FGameplayEventData;
class UCompositeCurveTable;
class UCurveTable;
class UDataTable;
class UWorld;
struct FActorSpawnParameters;
struct FFrame;
struct FFastArraySerializer;
struct FFortItemEntry;
struct FRotator;
struct FVector;
struct FVector2D;
struct FDeathInfo;
class AFortPawn;
class AFortPickup;
class UFortItemDefinition;
class UProperty;
struct FTransform;
struct FLevelCollection;
struct FLogCategoryBase;
enum class ELevelCollectionType;
enum class ESetChannelActorFlags : uint32_t;
struct FName;
struct FAIStimulus;
struct FURL;
struct FWorldContext;

namespace Natives
{
    struct FMalloc;

    inline FUObjectArray* GUObjectArray = nullptr;
    inline void** GNames = nullptr;
    inline FMalloc** GMalloc = nullptr;
    inline UEngine** GEngine = nullptr;
    inline UWorld** GWorld = nullptr;
    inline bool* GIsClient = nullptr;
    inline bool* GIsServer = nullptr;
    inline bool* PRIVATE_GIsRunningCommandlet = nullptr;
    inline bool* GIsRunning = nullptr;
    inline bool* GIsRequestingExit = nullptr;
    inline uint32_t* GGameThreadId = nullptr;
    inline bool* GIsGameThreadIdInitialized = nullptr;

    inline FName* (*FName_Construct)(FName* This, const wchar_t* Name, int32_t FindType) = nullptr;
    inline void (*FName_AppendString)(const FName* This, FString& Out) = nullptr;
    // UE 4.24's FNamePool (11.00 CL-9603448 first): an FName's ComparisonIndex is a pool handle (block << 16 | offset),
    // FName(EName) looks the hardcoded name up (11.00 0x22E8F10), and GetTypeHash(FNameEntryId) mixes the handle (0x22ED9D0).
    inline bool bNamePool = false;
    // The pool's lazy-init flag, set once its constructor is done.
    inline const uint8_t* bNamePoolInitialized = nullptr;
    inline FName* (*FName_FromEName)(FName* This, int32_t Name) = nullptr;
    // 16.00 (CL-15685441) inlines FName(EName): the pool's handles of the hardcoded names, by EName.
    inline const int32_t* FNamePool_ENameToEntry = nullptr;
    inline FString* (*FName_ToString)(const FName* This, FString* Out) = nullptr;
    // From 8.20 (UE 4.23's sparse delegates; Finder::ResolveSparseDelegateStorageLive): FSparseDelegateStorage::Add (8.20
    // 0x1CC06D0; Delegate is the FScriptDelegate passed by value, the caller's copy) and Remove (0x1CD5DF0). Each
    // returns whether the delegate is still bound.
    inline bool (*FSparseDelegateStorage_Add)(const UObject* DelegateOwner, FName DelegateName, const void* Delegate) = nullptr;
    inline bool (*FSparseDelegateStorage_Remove)(const UObject* DelegateOwner, FName DelegateName, const UObject* UserObject, FName FunctionName) = nullptr;
    // IModularFeatures::Get (Core's Features/ModularFeatures.cpp: the static FModularFeatures), from the game's own lookups
    // of its "VoiceChatToken" feature (Finder::ResolveModularFeaturesLive). 7.00 0x16F3FC0, 6.31 0x1703DE0, 7.10 0x174B6F0.
    inline IModularFeatures& (*IModularFeatures_Get)() = nullptr;
    // 10.00+: the game mode asks for the feature as "VivoxVoiceChatToken" (or "GVoiceVoiceChatToken", by [VoiceChatManager]
    // VoiceChatImplementation; 11.01 CL-9728272 0x16EAB90). The interface is 8.20's. Finder::ResolveModularFeaturesLive.
    inline bool bVivoxVoiceChatTokenFeature = false;
    // 13.00 on: the join's slot 2 takes the client's address after the account id (IVoiceChatTokenFeatureWithClientIP).
    // Finder::ResolveModularFeaturesLive, from the call's six arguments.
    inline bool bVoiceChatTokenJoinTakesClientIP = false;
    // FThreadHeartBeat::GetNoInit, SuspendHeartBeat and ResumeHeartBeat (Finder::ResolveThreadHeartBeat). 9.10 CL-6573057
    // 0x1D7DF90, 0x1D8B200, 0x1D88E00; 9.01 0x1CE1F90, 0x1CEEFD0, 0x1CECBC0; 3.3 0x11FBA90, 0x120B100, 0x1207340.
    inline FThreadHeartBeat* (*FThreadHeartBeat_GetNoInit)() = nullptr;
    inline void (*FThreadHeartBeat_SuspendHeartBeat)(FThreadHeartBeat* This, bool bAllThreads) = nullptr;
    inline void (*FThreadHeartBeat_ResumeHeartBeat)(FThreadHeartBeat* This, bool bAllThreads) = nullptr;

    inline int (*CRT_rand)() = nullptr;
    inline float (*FMath_SRand)() = nullptr;
    inline int32_t (*FUObjectArray_AllocateSerialNumber)(FUObjectArray* This, int32_t Index) = nullptr;
    // 5.0 (UE 4.21): AllocateSerialNumber is inlined into FWeakObjectPtr::operator=(const UObject*), called instead.
    inline void (*FWeakObjectPtr_Assign)(FWeakObjectPtr* This, const UObject* Object) = nullptr;
    inline FOutputDeviceRedirector* (*GetGlobalLogSingleton)() = nullptr;
    inline void (*FOutputDeviceRedirector_AddOutputDevice)(FOutputDeviceRedirector* This, FOutputDevice* OutputDevice) = nullptr;

    inline const wchar_t* (*FPlatformMisc_GameDir)() = nullptr;
    // 8.40+ (Finder::ResolvePakPlatformFileMount): FPlatformFileManager::Get and FindPlatformFile (8.40 0x21466B0,
    // 0x2144A70), FPakPlatformFile::Mount (0x2883A10) and the offset of FPakPlatformFile::bSigned (+0x30), which Mount
    // hands to every FPakFile it makes.
    // 16.00 has the first two inlined everywhere: there only the manager itself is found.
    inline FPlatformFileManager* FPlatformFileManager_Instance = nullptr;
    inline FPlatformFileManager& (*FPlatformFileManager_Get)() = nullptr;
    inline IPlatformFile* (*FPlatformFileManager_FindPlatformFile)(FPlatformFileManager* This, const wchar_t* Name) = nullptr;
    // UE 4.25's signature, with bLoadIndex (11.00 CL-9603448 Mount 0x2FC2EA0 hands its fifth argument, from the stack, to
    // FPakFile's constructor 0x2FB26E0 and on to Initialize, which reads no index when it is false). Builds before it take
    // four arguments and never read the fifth, so it is always passed.
    inline bool (*FPakPlatformFile_Mount)(FPakPlatformFile* This, const wchar_t* InPakFilename, uint32_t PakOrder, const wchar_t* InPath, bool bLoadIndex) = nullptr;
    inline ptrdiff_t FPakPlatformFile_bSigned = -1;
    // Finder::ResolveUncompressMemory (14.40 0x34DCFC0), UE 4.23's signature on: with the format's name.
    inline bool (*FCompression_UncompressMemory)(FName FormatName, void* UncompressedBuffer, int32_t UncompressedSize, const void* CompressedBuffer, int32_t CompressedSize, int32_t Flags,
        uintptr_t CompressionFormatData) = nullptr;
    // 8.40+ (Finder::ResolvePakPlatformFileVTable): FPakPlatformFile's vtable (8.40 0x4899308), found from GetName's
    // "PakFile" at slot 14. CoreRedirect takes over the OpenRead slot (25) on it to turn pak signing off: Initialize
    // (slot 4) and InitializeAfterSetActive (slot 5) are called on the concrete type here, not through the vtable, so a
    // vtable swap can't catch them, whereas file operations always go through IPlatformFile* -- and OpenRead is the one
    // the engine routes through the pak platform file while the config system is still reading the inis.
    inline void** FPakPlatformFile_VTable = nullptr;
    // 9.00+ (Finder::ResolvePakPrecacher): FPakPrecacher::PakPrecacherSingleton (9.00 0x5CAA380), which
    // FPakPlatformFile::InitializeNewAsyncIO (slot 8, 0x2A285F0) makes, and the offset of the precacher's SigningKey
    // (TSharedPtr object, +0x290), set from GetPakSigningKey() by its constructor (0x2A1BFA0). RegisterPakFile
    // (0x2A2DE80) loads a pak's FPakSignatureFile and the read callback (0x2A1D810) starts DoSignatureCheck only while
    // it is set.
    inline uint8_t** FPakPrecacher_PakPrecacherSingleton = nullptr;
    inline ptrdiff_t FPakPrecacher_SigningKey = -1;
    // 11.00+ (UE 4.24 proper), in place of SigningKey: FPakPrecacher::bEnableSignatureChecks (+0x2C0), set by its
    // constructor (0x2FB2BB0) from GetPakSigningKeysDelegate().IsBound(). The read callback (0x2FB4880) starts
    // DoSignatureCheck only while it is set.
    inline ptrdiff_t FPakPrecacher_bEnableSignatureChecks = -1;
    inline const wchar_t* (*FPlatformProcess_UserName)(bool bOnlyAlphaNumeric) = nullptr;
    inline bool (*FPackageName_FindPackagesInDirectory)(TArray<FString>& OutPackages, const FString& RootDir) = nullptr;
    inline FString* FPackageName_MapPackageExtension = nullptr;
    inline IConsoleManager** IConsoleManager_Singleton = nullptr;
    inline void (*IConsoleManager_SetupSingleton)() = nullptr;
    inline FTextLocalizationManager** GTextLocalizationManager = nullptr;
    inline FTextLocalizationManager& (*FTextLocalizationManager_Get)() = nullptr;
    inline void* (*FTextLocalizationManager_FindDisplayString)(const FTextLocalizationManager* This, void* Result, const FString* Namespace, const FString* Key, const FString* SourceString) = nullptr;
    inline void* UConsole_RegisterConsoleAutoCompleteEntries = nullptr;

    inline void (*FMsg_Logf_Internal)(const char* File, int32_t Line, const FName& Category, int32_t Verbosity, const wchar_t* Format, ...) = nullptr;
    inline void (*FLogCategoryBase_FLogCategoryBase)(FLogCategoryBase* This, const wchar_t* CategoryName, uint8_t InDefaultVerbosity, uint8_t InCompileTimeVerbosity) = nullptr;
    // 12.00 (CL-11556442) on: the constructor takes the category as const FName& (0x2918CA0), so the slot above holds
    // FLogCategoryBase(FLogCategoryBase*, const FName&, uint8_t, uint8_t) instead.
    inline bool bLogCategoryTakesName = false;
    inline void (*FDebug_AssertFailed)(const char* Expr, const char* File, int32_t Line, const wchar_t* Format, ...) = nullptr;
    inline void (*LowLevelFatalErrorHandler)(const char* File, int32_t Line, const wchar_t* Format, ...) = nullptr;

    inline UObject* (*StaticFindObject)(UClass* Class, UObject* InOuter, const wchar_t* Name, bool ExactClass) = nullptr;
    inline UObject* (*StaticLoadObject)(UClass* Class, UObject* InOuter, const wchar_t* Name, const wchar_t* Filename, uint32_t LoadFlags, void* Sandbox, bool bAllowObjectReconciliation, const FLinkerInstancingContext* InstancingContext) = nullptr;
    inline UObject* (*StaticConstructObject_Internal)(UClass* Class, UObject* InOuter, FName Name, int32_t SetFlags, int32_t InternalSetFlags, UObject* Template, bool bCopyTransientsFromClassDefaults, void* InstanceGraph, bool bAssumeTemplateIsArchetype, UObject* ExternalPackage) = nullptr;
    // 16.00 (CL-15685441) on: the slot above holds StaticConstructObject_Internal(const FStaticConstructObjectParameters&).
    inline bool bStaticConstructObjectTakesParameters = false;
    inline void (*CollectGarbage)(int32_t KeepFlags, bool bPerformFullPurge) = nullptr;

    inline const wchar_t* (*FCommandLine_Get)() = nullptr;
    inline bool (*FParse_Param)(const wchar_t* Stream, const wchar_t* Param) = nullptr;

    inline void (*GetSourceIniHierarchyFilenames)(const wchar_t* InBaseIniName, const wchar_t* InPlatformName, const wchar_t* EngineConfigDir, const wchar_t* SourceConfigDir, void* OutHierarchy, bool bRequireDefaultIni) = nullptr;
    inline bool (*FConfigCacheIni_GetBool)(void* This, const wchar_t* Section, const wchar_t* Key, bool& Value, const FString& Filename) = nullptr;
    inline void* (*FConfigCacheIni_Find)(void* This, const FString& Filename, bool bCreateIfNotFound) = nullptr;
    inline bool (*FConfigCacheIni_GetString)(void* This, const wchar_t* Section, const wchar_t* Key, FString& Value, const FString& Filename) = nullptr;
    inline void (*FConfigFile_CombineFromBuffer)(void* This, const FString& Buffer) = nullptr;
    inline void** GConfig = nullptr;
    inline const FString* GEngineIni = nullptr;
    inline const FString* GGameIni = nullptr;
    inline int32_t (*FConfigCacheIni_GetArray)(void* This, const wchar_t* Section, const wchar_t* Key, TArray<FString>& OutArray, const FString& Filename) = nullptr;
    // Sorts an FFortKeyChain's keys and sets its Hash from them (8.00 0xFA6A40), which FFortContentEncryptionManager::
    // MergeInKeyChain compares with its own before merging anything.
    inline void (*FFortKeyChain_UpdateHash)(void* KeyChain) = nullptr;
    inline void** FOnlineVoiceImpl_VTable = nullptr;
    inline int32_t FOnlineVoiceImpl_InitIndex = -1;
    inline int32_t FOnlineVoiceImpl_SerializeRemotePacketIndex = -1;
    inline int32_t FOnlineVoiceImpl_RegisterLocalTalkerIndex = -1;
    inline int32_t FOnlineVoiceImpl_GetLocalPacketIndex = -1;
    inline int32_t FOnlineVoiceImpl_TickIndex = -1;
    inline int32_t FOnlineVoiceImpl_StartNetworkedVoiceIndex = -1;
    inline int32_t FOnlineVoiceImpl_StopNetworkedVoiceIndex = -1;
    // Where the voice engine's Init asks its own GetOnlineSubSystem (FVoiceEngineImpl).
    inline ptrdiff_t FOnlineVoiceImpl_OnlineSubsystemOffset = -1;
    inline void** FVoiceEngineImpl_VTable = nullptr;
    inline int32_t FVoiceEngineImpl_GetOnlineSubSystemIndex = -1;
    inline int32_t FVoicePacket_GetSenderIndex = -1;
    inline ptrdiff_t APlayerController_VoiceHandshakeCompletedOffset = -1;
    // AFortPlayerControllerZone's unreflected TMap<const UFortGadgetItemDefinition*, FGuid>: each applied gadget with
    // tracked attributes and its item (7.20 +0x1DF8), from Finder::GadgetTrackedAttributeBind; on 3.5-6.10 the reflected
    // FGuid GadgetTrackedAttributeItemInstanceId (5.10 +0x1A80). -1 when not found.
    inline ptrdiff_t AFortPlayerControllerZone_GadgetTrackedAttributeItemInstanceIds = -1;
    // 7.30+: that member is a TSet<FGuid> of the items (Finder::GadgetTrackedAttributeBind's bItemGuidSet).
    inline bool AFortPlayerControllerZone_bGadgetTrackedAttributeItemGuidSet = false;
    // 11.00: the restored handler is bound with an FGameplayAttribute payload, and only for a gadget with
    // bDestroyGadgetWhenTrackedAttributesIsZero (Finder::GadgetTrackedAttributeBind's bAttributePayload).
    inline bool AFortPlayerControllerZone_bGadgetTrackedAttributeHandlerHasPayload = false;
    // UFortGadgetItemDefinition::ApplyGadgetData(InventoryOwner, Item, bArg) (9.00 CL-6337466 0x14F62B0, 8.51 0x144ED60,
    // 8.50 0x1450510), from Finder::GadgetTrackedAttributeBind. InventoryOwner is the controller's
    // IFortInventoryOwnerInterface. Its ability set (ApplyGadgetItemAbilitySet, 9.00 0x17D5490) and attribute set
    // (ApplyGadgetItemAttributeSet, 0x17D5620) each skip a gadget item they applied already; both need the controller's pawn.
    inline void (*UFortGadgetItemDefinition_ApplyGadgetData)(UObject* This, void* InventoryOwner, UFortWorldItem* Item, bool bArg) = nullptr;
    // UFortGadgetItemDefinition::RemoveGadgetData(InventoryOwner, Item) (9.00 0x150B8D0, 8.51 0x1464F50), the same finder:
    // ApplyGadgetData's undo, through RemoveGadgetItemAbilitySet (9.00 0x17F3430) and RemoveGadgetItemAttributeSet
    // (0x17F3570, which drops the item from the controller's set of applied items).
    inline void (*UFortGadgetItemDefinition_RemoveGadgetData)(UObject* This, void* InventoryOwner, UFortWorldItem* Item) = nullptr;
    inline FString* (*UGameMapsSettings_GetGameDefaultMap)(FString* Result) = nullptr;
    inline const FString* (*UGameMapsSettings_GetGlobalDefaultGameMode)() = nullptr;

    inline void (*UGameInstance_StartGameInstance)(UGameInstance* This) = nullptr;
    inline bool (*UGameInstance_IsDedicatedServerInstance)(const UGameInstance* This) = nullptr;
    inline bool (*UObject_CanCreateInCurrentContext)(UObject* Template) = nullptr;
    inline UClass** (*AFortGameMode_GetGameSessionClass)(const AFortGameMode* This, UClass** Result) = nullptr;
    inline APawn* (*AFortGameMode_SpawnDefaultPawnFor)(AFortGameMode* This, AController* NewPlayer, AActor* StartSpot) = nullptr;
    inline APawn* (*AFortGameModeZone_SpawnDefaultPawnFor)(AFortGameModeZone* This, AController* NewPlayer, AActor* StartSpot) = nullptr;
    // 11.00 (CL-9562734, CL-9603448), where AFortGameModeAthena::ReadyToStartMatch_Implementation is stripped
    // (Finder::StrippedAthenaReadyToStartMatchIndex): the game mode's count of the players ready to start (the
    // remnant's one call, 9603448 0x12D6C50: Fort controllers whose player state isn't bOnlySpectator and whose
    // bReadyToStartMatch is set; 21.40 has no name for it), AFortGameState::AreAllAdditionalPlaylistLevelsVisible
    // (0x16E1E90) and the offset of the AdditonalPlaylistLevels array both read (+0x328, 24-byte entries).
    // From 13.00 (0x1D31090) it can leave out the controllers with a flag of their own set (14.00 0x1EF77D0: +0x2F11,
    // unreflected; the parameter's name is Core's); the remnant passes false. Older builds ignore it.
    inline int32_t (*AFortGameModeAthena_NumReadyPlayers)(const AFortGameModeAthena* This, bool bOnlyUnflagged) = nullptr;
    inline bool (*AFortGameState_AreAllAdditionalPlaylistLevelsVisible)(const AFortGameState* This) = nullptr;
    inline ptrdiff_t AFortGameState_AdditonalPlaylistLevelsOffset = -1;
    // 12.00 (CL-11556442): AreAllAdditionalPlaylistLevelsVisible is inlined away; Core asks each entry's level streaming.
    inline bool (*ULevelStreaming_IsLevelVisible)(const UObject* LevelStreaming) = nullptr;
    // 11.00 (CL-9603448), Finder::ResolvePhoebeWarmupUnpauseLive: the game mode's warmup pause bit (UpdateWarmupPhase
    // 0x13100A0 tests [+0xCA0] & 2), the bots mutator's spawning-done flag (+0x429), its UnpauseWarmupFailSafe timer
    // callback (0x1404970) with the lea that binds it (in the mutator's spawning update, 0x1406040), and its
    // OnAllBotsSpawned vtable slot (0x164, 0x13FDCC0). The names are 21.40's (UAthenaAIServicePlayerBots).
    inline ptrdiff_t AFortGameModeAthena_PauseWarmupOffset = -1;
    // 16.00 (Finder::ResolveAthenaHearingUpdate): what UAISense_Hearing::Update (0x60EB864) uses, for UAthenaAISense_Hearing's.
    inline int32_t UAISense_PerceptionSystemInstanceOffset = -1;
    inline int32_t UAISense_SenseIDOffset = -1;
    inline int32_t UAIPerceptionSystem_ListenerContainerOffset = -1;
    inline bool (*FAISenseAffiliationFilter_ShouldSenseTeam)(uint8_t TeamA, uint8_t TeamB, uint8_t AffiliationFlags) = nullptr;
    inline FAIStimulus* (*FAIStimulus_FAIStimulus)(FAIStimulus* This, const UObject* Sense, float StimulusStrength, const FVector* StimulusLocation, const FVector* ReceiverLocation, int32_t Result, FName Tag) = nullptr;
    inline void (*UAIPerceptionSystem_RegisterDelayedStimulus)(void* This, const int32_t* ListenerId, float Delay, AActor* Instigator, const FAIStimulus* Stimulus) = nullptr;
    // 13.00+: the director's view cones (Finder::ResolvePlayerLODViewConeSettings).
    inline ptrdiff_t AFortAIDirector_PlayerLODViewConeSettings = -1;
    // 13.30+: the view cones a pawn that already has their level is held to; -1 on a build without them.
    inline ptrdiff_t AFortAIDirector_PlayerLODViewConeHysteresisSettings = -1;
    inline ptrdiff_t AFortAIDirector_NotInViewConeLODLevel = -1;
    // 16.00 (Finder::ResolveLODAIPawnRegistration): the director's unreflected free indices, which the lists of the AI pawns'
    // detail levels lie around, and the pawn's virtual that says whether it goes on them.
    inline ptrdiff_t AFortAIDirector_LODFreeIndicesOffset = -1;
    inline int32_t AFortPawn_IsLODAIPawnIndex = -1;
    inline uint8_t AFortGameModeAthena_PauseWarmupMask = 0;
    inline ptrdiff_t AFortAthenaMutator_Bots_AllBotsSpawnedOffset = -1;
    inline void (*AFortAthenaMutator_Bots_UnpauseWarmupFailSafe)(AFortAthenaMutator_Bots* This) = nullptr;
    inline uint8_t* AFortAthenaMutator_Bots_UnpauseWarmupFailSafeBinding = nullptr;
    // 13.40 (CL-14113327 0x20199B0): sets the flag and clears the fail safe's timer; the calls are the spawning update's
    // (0x201B450), which has no bots to spawn there. Core's name; null on the builds that set the flag inline.
    inline void (*AFortAthenaMutator_Bots_SpawningDone)(AFortAthenaMutator_Bots* This) = nullptr;
    inline uint8_t* AFortAthenaMutator_Bots_SpawningDoneCalls[4] = {};
    inline int32_t AFortAthenaMutator_Bots_OnAllBotsSpawnedIndex = -1;
    // 11.00 (CL-9603448 0x13F5670, CL-9562734 0x13F4FB0; named by its own log), Finder::ResolvePhoebeInitializeMMRInfosLive:
    // builds the mutator's ELO spawning infos and bot count (the playlist's MaxPlayers less the reserved players).
    // BeginPlay (slot 0x61, 0x13E33A0) runs it at once only with reserved players or -nomcp, otherwise binds it to the
    // match assignment broadcast (AFortGameSessionDedicatedAthena slot 0x111, 0x1941770). Only -CoreBotMatch calls it.
    inline void (*AFortAthenaMutator_Bots_InitializeMMRInfos)(AFortAthenaMutator_Bots* This) = nullptr;
    // The mutator's count of the match assignment's players (+0x438 in both CLs; BeginPlay reads it from the game
    // session's reservations), the `cmp [rcx+disp32], reg; jg` at InitializeMMRInfos' start. Its spawn check (0x13F6330)
    // spawns no bot while it is 0 (without -nomcp), and the bot count is the playlist's MaxPlayers less it.
    inline ptrdiff_t AFortAthenaMutator_Bots_AssignedPlayersOffset = -1;
    // 11.50+ (12.10 CL-11883027 0x190EBB0, 12.41 CL-12905909 0x19C9080), Finder::ResolveBusDropPOILocationsLive: the intact
    // first call of UFortServerBotManagerAthena::SetBotMutator (12.10 0x192B6D0), Core's name after 21.40's
    // bBusDropPOILocationsCached, which it sets. From CachedValidPOIVolumeLocations it fills both bus lists' ValidPOIVolumeList
    // by POIFilterQuery, gives each FBattleBusPOI its DistanceFromBusLine (+0x80) to the first flight path and
    // WeigthChanceDigested (+0x84, TagQueryWeightChance or 1 - normalised distance), sums them into
    // SumOfAllValidMainTagQueryWeight / SumOfAllValidMainAndSecondaryTagQueryWeight, and sets RemainingSquadsToUseAllPOIs
    // (12.10 0x19115C0: the mutator's OverridePOISpreadingSquadCount, else AlreadyUsedBotsSquadId.Num() *
    // UseAllBattleBusPOIsSquadRatio). A cached volume without places gets FindLocationsAroundPOIQuery run on it.
    inline void (*UFortServerBotManagerAthena_CacheBusDropPOILocations)(void* This) = nullptr;
    // 12.00+ (12.00 0x1897EF0, 12.21 0x1952DD0, 12.50 0x1A110C0, 12.61 0x1A2E1F0, 13.00 CL-13649278 0x1E36E60, 13.20
    // 0x1EB2EA0), Finder::ResolveRemainingSquadsToUseAllPOIsLive: the setup's last step alone, which sets
    // RemainingSquadsToUseAllPOIs (13.00 +0x900; unreflected) from the squads the bots have by then.
    inline void (*UFortServerBotManagerAthena_InitRemainingSquadsToUseAllPOIs)(void* This) = nullptr;
    inline ptrdiff_t UFortServerBotManagerAthena_RemainingSquadsToUseAllPOIsOffset = -1;
    // 13.00+ (CL-13649278 +0x838), Finder::ResolveCachePointsOnNavMeshTimerLive: the manager's unreflected handle of the
    // timer UFortServerBotManagerAthena::CachePointsOnNavMesh (0x1E33910) tries again on each second with no navmesh yet.
    inline ptrdiff_t UFortServerBotManagerAthena_CachePointsOnNavMeshTimerOffset = -1;
    // 11.00 (CL-9603448), where UFortControllerComponent_Aircraft::ServerAttemptAircraftJump_Implementation is stripped:
    // what AFortGameModeAthena::FinishRestartPlayer (0x12DD630) reads for a player who jumped, the component's jump flag
    // (+0xF2; 10.40's AFortPlayerController +0x616) and the controller's jump rotation (+0x608, 12 bytes; the same
    // offset in 10.40). Finder::ResolveAircraftJumpLive; -1 where not found.
    inline ptrdiff_t UFortControllerComponent_Aircraft_JumpedOffset = -1;
    inline ptrdiff_t AFortPlayerController_AircraftJumpRotationOffset = -1;
    // 11.00: UFortControllerComponent_Aircraft::EnterAircraft (CL-9562734 0x15B2010, CL-9603448 0x15B27D0), off its
    // "EnterAircraft: [%s] is attempting to enter aircraft after having already exited." log. Finder::ResolveEnterAircraftLive.
    inline void (*UFortControllerComponent_Aircraft_EnterAircraft)(UFortControllerComponent_Aircraft* This, AFortAthenaAircraft* InAircraft) = nullptr;
    // 11.00: the bot controller's exit from the bus (CL-9562734 0x10945E0; Core's name, 21.40's isn't exported), which
    // UFortAthenaBTService_JumpOffBus's blackboard observer (0x12448C0) runs once AIEvaluator_JumpOffBus_ExecutionStatus is
    // 4. Needs the component's bInAircraft, the team's aircraft, the blackboard and bAircraftIsLocked clear; true when the
    // bot left. Finder::ResolveBotExitAircraftLive.
    inline bool (*AFortAthenaAIBotController_ExitAircraft)(AActor* This) = nullptr;
    // The observer's call to it (CL-9562734 0x1244958), which Core redirects to AFortAthenaAIBotController::ExitAircraft.
    inline uint8_t* AFortAthenaAIBotController_ExitAircraftCall = nullptr;
    // 11.00+: the bots of a playlist that skips the aircraft (Finder::ResolveBotRestartInAirLive; 11.01 CL-9728272).
    // AFortAthenaMutator_SpawnInAir's restart override (slot 0xEF, 0x1446F50) places a restarted player in the air, then
    // has the bot manager (0x13CC220; 21.40 keeps its SpawnAllRemainingBotsAroundPlayersTimerHandle and
    // MaxNumberOfBotsToSpawnAroundPlayer) restart a share of PlayerBotsRestartLeft (+0x50) around that player. What is
    // left after 10 s restarts at the mutator's own places (0x13CEE20). Nothing in 11.00 or 11.01 fills
    // PlayerBotsRestartLeft.
    // On 14.30 PlayerBots counts from the manager's CachedAIPopulationTracker (UFortServerBotManagerAthena::GetPlayerBots).
    inline ptrdiff_t UFortServerBotManagerAthena_PlayerBotsOffset = -1;
    inline ptrdiff_t UFortServerBotManagerAthena_PlayerBotsRestartLeftOffset = -1;
    // The third UFortGameDeathPenalty call (the penalty, PlayerBotPawn) of the bot's restart both use (0x10A7200, call
    // 0x10A72C1), after the restart and before the pawn is moved to its place: stripped to the shared empty function.
    inline uint8_t* AFortAthenaAIBotController_RestartInAirPenaltyCall = nullptr;
    // 16.00 only (0x467684C, Core's name): the penalty's shield restore, whose call is the one taken there, as the third call is folded away.
    inline void (*UFortGameDeathPenalty_RestoreShield)(UObject* This, AFortPlayerPawnAthena* PlayerPawn) = nullptr;
    // 11.00: the bot controller's behavior tree start (CL-9562734 0x10A90D0; Core's name, 21.40 keeps its
    // StopBehaviorTree): keeps InBehaviorTree (null: the kept BehaviorTree), and runs it (AAIController::RunBehaviorTree)
    // only while CachedBotManager is null or has bCanActivateBotsBrain (+0x3D0, 21.40's UAthenaAIServicePlayerBots name),
    // then writes the alert level and the game phase and step to the blackboard. Its only caller is the bot manager's
    // configure step (0x13C6EC0). 12.30 (CL-12624643 0x1611730) made it the RunBehaviorTree override the configure step
    // calls through the vtable (+0x7A8), and it hands AAIController::RunBehaviorTree its own argument, not the kept tree:
    // call it through AFortAthenaAIBotController::RunBehaviorTree. Returns whether the tree runs.
    // Finder::ResolveBotBrainActivationLive.
    inline bool (*AFortAthenaAIBotController_StartBehaviorTree)(AActor* This, UObject* InBehaviorTree) = nullptr;
    inline ptrdiff_t UFortServerBotManagerAthena_CanActivateBotsBrainOffset = -1;
    // 13.00+ (CL-13649278 0x1A93CC0, 13.20 0x1AF5190; intact), Finder::ResolveBotOverrideSkillLive: stores the skill and
    // digests the bot's skill sets again at it. Its own caller (0x1EB14B0, from the storm circles) gives the living bots
    // the skills PhoebeMMRSpawning's bracket has for circles 3, 4 and 5.
    inline void (*AFortAthenaAIBotController_OverrideSkill)(AActor* This, float NewSkill) = nullptr;
    // 13.40 CL-14113327 0x1BC5770, 14.00 CL-14211474 0x1C1D120; intact. Finder::ResolveBotInitializeSkillsLive.
    inline void (*AFortAthenaAIBotController_InitializeSkills)(AActor* This, const float* Skill, const void* SkillSets) = nullptr;
    // 11.00+: the bot manager's team and squad of the last bot it placed (AFortTeamInfoAthena*, uint8; Core's names; CL-9603448
    // and CL-9728272 +0xEB8, +0xEC0): the next bot joins them while the team has room. Finder::ResolveBotTeamLive.
    inline ptrdiff_t UFortServerBotManagerAthena_LastBotTeamOffset = -1;
    inline ptrdiff_t UFortServerBotManagerAthena_LastBotSquadOffset = -1;
    // 11.00+: AFortGameModeAthena::PlaceBotOnTeam(APlayerState* PlayerState, AFortTeamInfo* Team, uint8 SquadId) (21.40's
    // name; 12.21 CL-12353830 0x186FB10): the game mode's AttemptChangeTeamInfoForController (slot 0x168) puts the bot's
    // controller in Team, then its SquadId is set. Called by the bot manager's team step (12.21 0x194D304).
    // Finder::ResolvePlaceBotOnTeamLive.
    inline void (*AFortGameModeAthena_PlaceBotOnTeam)(void* GameMode, void* PlayerState, void* Team, uint8_t SquadId) = nullptr;
    // 11.00: FAILootOctree::AddLootActor (21.40's name; CL-9562734 0x1230E40, CL-9603448 0x1231500): this is the bot
    // manager's loot octree (+0x510, UFortServerBotManagerAthena_LootOctreeOffset), EntryType ELootElementType (Pickup
    // 0, Chest 1, SupplyDrop 2), EntryState 0. Adds nothing for an actor already in. Its only caller left is
    // UpdateSupplyDropStatus (0x13D3E60). Finder::ResolvePhoebeLootLive.
    inline void (*FAILootOctree_AddLootActor)(void* Octree, AActor* LootActor, uint8_t EntryType, uint8_t EntryState) = nullptr;
    inline ptrdiff_t UFortServerBotManagerAthena_LootOctreeOffset = -1;
    // 11.00: FAILootOctree::RemoveLootActor (21.40's name; CL-9562734 0x124BE00, CL-9603448 0x124C4C0): takes the actor's
    // element out by its object index (ActorToOctreeId), nothing for an actor not in it. Its only caller left is
    // UpdateSupplyDropStatus (a supply drop that moves again). Finder::ResolvePhoebeLootLive.
    inline void (*FAILootOctree_RemoveLootActor)(void* Octree, AActor* LootActor) = nullptr;
    // 11.00: the bot manager's LastNewPickupLootTime (21.40's UAthenaAIServiceLoot name; float, CL-9562734 and CL-9603448
    // +0xD70), read off UFortAthenaAIBotEvaluator_Loot's interaction-status observer (CL-9562734 0x1244588, CL-9603448
    // 0x1244C48): `or dword ptr [rbx+254h], 1; mov rax, [rbx+270h] (CachedServerManager); mov edx, [rbx+254h];
    // mov ecx, [rax+0D70h]; mov [rbx+258h], ecx`. Only the constructor writes it. Finder::ResolvePhoebeLootLive.
    inline ptrdiff_t UFortServerBotManagerAthena_LastNewPickupLootTimeOffset = -1;
    // 13.40 (CL-14113327): the loot tracking moved to UAthenaAIServiceLoot (21.40's names), so both offsets above stay -1
    // there. Finder::ResolveAthenaAIServiceLootLive: its octree (+0x200) and its register functions (0x1E27800, 0x1E27540
    // and 0x1E27CB0), which LookForExistingLootActors (0x1E1E4F0) calls.
    inline ptrdiff_t UAthenaAIServiceLoot_LootOctreeOffset = -1;
    inline void (*UAthenaAIServiceLoot_RegisterPickupLoot)(UObject* Service, AActor* Pickup) = nullptr;
    inline void (*UAthenaAIServiceLoot_RegisterChestLoot)(UObject* Service, AActor* Container, uint8_t State) = nullptr;
    inline void (*UAthenaAIServiceLoot_RegisterSupplyDrop)(UObject* Service, AActor* SupplyDrop) = nullptr;
    // 13.40+: UAthenaAIServiceManager makes its AIServices from a UAthenaAISettings' classes (14.20 CL-14384759 0x1F52170), then
    // starts them (0x1F5B390: each one's own start looks for what is in the world already). Its handler of the loaded playlist
    // (0x1F61130) calls both with the game mode's AISettings. Finder::ResolveAthenaAIServiceManagerLive.
    inline void (*UAthenaAIServiceManager_CreateServices)(UObject* Manager, const TArray<UClass*>* Classes) = nullptr;
    inline void (*UAthenaAIServiceManager_InitializeServices)(UObject* Manager) = nullptr;
    // 11.00: UFortAthenaBTService_PickUpLoot::OnBecomeRelevant's lea of the observer it binds to
    // AIEvaluator_Loot_InteractionExecutionStatus (CL-9562734 0x126C4D5, CL-9603448 0x126CB95): the shared
    // `mov al, 1; ret`. Finder::ResolvePhoebeLootLive.
    inline uint8_t* UFortAthenaBTService_PickUpLoot_InteractionStatusObserverLea = nullptr;
    // 12.21: UFortGameplayAbility_SpyTech_GrantItem::ActivateAbility's (0xFFFF80095EC72950) `lea rcx, nullsub_3` at
    // 0xFFFF80095EC729A0, the method of the FTimerDelegate it sets on the game instance's timer manager, whose body
    // (the item grant) is stripped. Finder::ResolveSpyTechGrantItemLive.
    inline uint8_t* UFortGameplayAbility_SpyTech_GrantItem_ItemsLoadedLea = nullptr;
    // 12.30: ActivateAbility no longer sets that timer (ItemDefToGrant is a hard reference, so the grant was a direct
    // call to the stripped function and was compiled out). Its slot (12.30 0x7C, 0x15846D0: Super::ActivateAbility,
    // then EndAbility when ItemDefToGrant is null) is swapped (UFortGameplayAbility_SpyTech_GrantItem::HookCallSites);
    // -1 before 12.30. The timer's lea is then UpgradeTagApplied's (12.30 0x15A5DC2 in 0x15A5D80, bound by OnGiveAbility
    // 0x1599020 to each UpgradeData tag): the next-tick re-grant after Gunsmith.
    inline int32_t UFortGameplayAbility_SpyTech_GrantItem_ActivateAbilityIndex = -1;
    // 11.00: the bot controller's pawn-death handler's call (CL-9562734 0x109F55B in 0x109F430, CL-9603448 0x109FC1B)
    // that hands the droppable items it gathered, PlayerBotPawn and Inventory to the shared empty function.
    // Finder::ResolvePhoebeLootLive.
    inline uint8_t* AFortAthenaAIBotController_DropItemsOnDeathCall = nullptr;
    // From 15.30 the call returns the pickups (TArray<AFortPickup*>, by its hidden first argument).
    inline bool bAFortAthenaAIBotController_DropItemsOnDeathReturnsPickups = false;
    // From 15.20: DropLootOnDeath's call for each LootTiers entry of the bot's AI loot row (15.50 CL-15526472 0x1FD26A3 in
    // 0x1FD2350), into the shared empty TArray function. Finder::ResolvePhoebeLootLive.
    inline uint8_t* AFortAthenaAIBotController_SpawnLootTierOnDeathCall = nullptr;
    // 11.00+: the bot controller's check whether it wants an item, and the slot it goes in (OutSlot -1 for none or a stack
    // it tops up): 12.00 CL-11556442 0x1538590 (11.11 CL-10082788 0x10CC870). Its name isn't in the 21.40 PDB; Core's
    // best guess. The loot evaluator's EvaluateNearestLoots asks it for each pickup near the bot (on the bot's
    // CachedWorldItem made from the pickup's first entry) and blacklists what it refuses; the writer that used it on a
    // pickup's arrival is compiled out. Finder::ResolvePhoebeLootLive. 13.00 (CL-13649278 0x1AA4730) takes a fourth
    // argument, a bool it always writes (the bot manager's check at the top; EvaluateNearestLoots 0x1C875DC blacklists a
    // refused pickup for 4 s instead of 10 when it is set); unnamed here. Older builds ignore r9, so it is always passed.
    inline bool (*AFortAthenaAIBotController_ShouldPickupItem)(void* Bot, UFortWorldItem* Item, int32_t* OutSlot, bool* OutFlag) = nullptr;
    // 11.00: UFortAthenaAIBotEvaluator_Loot's initialisation (own slot 0x48; CL-9562734 0x12405B0, CL-9603448 0x1240C70)
    // stores the server bot manager in CachedServerManager from a call to the shared `xor eax, eax; ret` (0x124076B,
    // CL-9603448 0x1240E2B; the behavior tree component in rcx). Finder::EvaluatorServerBotManagerCall.
    inline uint8_t* UFortAthenaAIBotEvaluator_Loot_ServerBotManagerCall = nullptr;
    // 11.00+: UFortAthenaAIBotEvaluator_Loot::BeginDestroy's removals of its handles from CachedBotController's native
    // inventory delegates (12.10 CL-11883027 0x17441D0: [this+2C8h] from controller+530h, [this+2D0h] from +518h, each
    // `mov rcx, [this+CachedBotController]; mov rdx, [this+Handle]; add rcx, Delegate; call Remove`) and the Remove
    // (TMulticastDelegate::RemoveDelegateInstance, 0x605F00). Finder::ResolveLootEvaluatorControllerDelegatesLive.
    struct FEvaluatorControllerDelegate
    {
        int32_t HandleOffset;
        int32_t DelegateOffset;
    };
    inline FEvaluatorControllerDelegate UFortAthenaAIBotEvaluator_Loot_ControllerDelegates[4]{};
    inline int32_t UFortAthenaAIBotEvaluator_Loot_NumControllerDelegates = 0;
    inline bool (*TMulticastDelegate_RemoveDelegateInstance)(void* Delegate, uint64_t Handle) = nullptr;
    // 13.00 0x1C72480: the controller's AIEvaluators entry of exactly this class, else a new one, initialized
    // (UFortAthenaAIEvaluator::OnInit) with its behavior tree component (Finder::ResolveGetOrCreateAIEvaluatorLive).
    // From 14.00 (0x1E28D50) its owner is the controller's UFortAthenaAIEvaluatorComponent.
    inline UObject* (*AFortAthenaAIBotController_GetOrCreateAIEvaluator)(void* Owner, UClass* EvaluatorClass) = nullptr;
    // 11.00: UAthenaAISystem::StartPlay (CL-9603448 0x104E8B0) gets the server bot manager from a getter stripped to the
    // shared `xor eax, eax; ret` (call at 0x104E936), stores it in PlayerBotManager, binds the manager's two delegates (+0xE78,
    // broadcast by the manager's bot removal once no bot is left; +0xE90, broadcast with the bot's controller by its configure
    // step 0x13C7580) to UpdateNavigationLocks (21.40's name; 0x10511F0) and runs it. With neither Athena AI nor a manager it locks the navigation (NavBuildingLockFlags |=
    // UAthenaAISystem_NavBuildingLock, the octree lock |= UAthenaAISystem_NavOctreeLock), sets the system's
    // SupportedAgentsMask to none and unregisters every navigation data (ai.athena.SupportRuntimeNavmeshDisabling).
    // Finder::ResolveAthenaAISystemBotManagerLive.
    inline uint8_t* UAthenaAISystem_StartPlayBotManagerCall = nullptr;
    inline void (*UAthenaAISystem_UpdateNavigationLocks)(void* This) = nullptr;
    inline uint8_t UAthenaAISystem_NavBuildingLock = 0;
    inline uint8_t UAthenaAISystem_NavOctreeLock = 0;
    // 12.00: UAthenaNavSystem::RemoveNavigationLocks (21.40's name; CL-11556442 0x1688A0): with the octree lock on, clears it,
    // populates the octree, releases the initial building lock (ReleaseInitialBuildingLock, slot 0x68 in 12.00) and runs
    // the AI system's UpdateNavigationLocks. Finder::ResolveAthenaNavSystemRemoveNavigationLocks.
    inline void (*UAthenaNavSystem_RemoveNavigationLocks)(void* This) = nullptr;
    inline int32_t UAthenaNavSystem_ReleaseInitialBuildingLockIndex = -1;
    inline ptrdiff_t UFortServerBotManagerAthena_PlayerBotsEmptiedDelegateOffset = -1;
    inline ptrdiff_t UFortServerBotManagerAthena_PlayerBotsAddedDelegateOffset = -1;
    // UNavigationSystemV1::SetSupportedAgentsMask (CL-9603448 0x390CC20) and RegisterNavData's slot (0x71).
    inline void (*UNavigationSystem_SetSupportedAgentsMask)(void* This, const uint32_t* InSupportedAgentsMask) = nullptr;
    inline int32_t UNavigationSystem_RegisterNavDataIndex = -1;
    // What AFortGameMode::SpawnDefaultPawnFor_Implementation binds a player's start spot with when they have no home
    // actor yet (6.02 0x1244330, 6.10 0x128B260, 6.20 0x130D950): Finder::ResolveSetHomeActorLive.
    inline void (*AFortPlayerState_SetHomeActor)(AFortPlayerState* This, AActor* NewHomeActor) = nullptr;
    inline AActor* (*AFortGameMode_PickPlayerSpawnActor)(AFortGameMode* This, AController* Player, UClass* PawnClass, TArray<AActor*>* Candidates, float DangerExclusionRadius, float ObjectiveExclusionRadius) = nullptr;
    inline int32_t AFortGameMode_GetFriendlyPlayerPawnsIndex = -1;
    inline void (*AFortGameMode_FinishWorldInitialization)(AFortGameMode* This, AFortWorldManager* WorldManager) = nullptr;
    inline bool (*AFortPlayerController_InitializeMcpProfile)(AFortPlayerController* This, const void* OnComplete) = nullptr;
    inline bool (*AFortPlayerController_TrySetHeroImplementation)(AFortPlayerController* This, const UFortHero* NewHero, bool bUserRequested, bool bForceRespawn) = nullptr;
    inline void (*AFortPlayerState_SetHeroType)(AFortPlayerState* This, UFortHero* Hero) = nullptr;
    // From 1.9 (1.9 0x87A800, 2.5 0xE4FAE0, 3.0 0xE75BB0); null on 1.1 to 1.8.2, which don't have it.
    inline void (*AFortPlayerState_ApplyCharacterCustomization)(AFortPlayerState* This, AFortPlayerPawn* Pawn) = nullptr;
    inline FFortSavedModeLoadout* (*UFortMcpProfileCampaign_GetModeLoadout)(const UFortMcpProfileCampaign* This, FFortSavedModeLoadout* Result, FString LoadoutName) = nullptr;
    inline IAbilitySystemInterface* (*UFortRegisteredPlayerInfo_GetAbilitySystemInterface)(const UFortRegisteredPlayerInfo* This) = nullptr;
    // Without the ability system (and with that getter null) on 7.40, whose array is the third argument.
    inline bool bGetSelectableGadgetItemsTakesAbilitySystem = true;
    inline void (*UFortHomebaseManager_GetSelectableGadgetItems)(const UFortHomebaseManager* This, const UFortMcpProfileCampaign* AccountProfile, IAbilitySystemInterface* AbilitySystem, FScriptArray& OutItems) = nullptr;
    // Null from 5.0, which inlines it into GetSelectableGadgetItems (Core then does it from GetOwnedNodes).
    inline void (*UFortHomebaseManager_GetOwnedNodeAbilityKits)(const UFortHomebaseManager* This, const UFortMcpProfileCampaign* AccountProfile, TArray<UFortAbilityKit*>& OutKits) = nullptr;
    inline TArray<FName>* (*UFortHomebaseManager_GetOwnedNodes)(const UFortHomebaseManager* This, TArray<FName>* Result, const UFortMcpProfileCampaign* McpProfile) = nullptr;
    // 6.30+ (no skill tree, no GetOwnedNodes): the account's items of an EFortItemType that are UFortHomebaseNodeItems
    // with a definition (6.31 0xF8F210; OutItems is emptied first), and a node item's ability kits, those of its
    // FHomebaseNodeLevels up to its level (0x10679D0, returned by value). Both are what GetSelectableGadgetItems calls.
    inline void (*UFortMcpProfile_GetHomebaseNodeItemsByType)(const UFortMcpProfileCampaign* This, uint8_t ItemType, TArray<UObject*>& OutItems) = nullptr;
    inline TArray<UFortAbilityKit*>* (*UFortHomebaseNodeItem_GetAbilityKits)(const UObject* This, TArray<UFortAbilityKit*>* Result) = nullptr;
    inline void (*UFortGlobals_ApplyHeroEffectsAndAbilities)(UFortHero* Hero, IAbilitySystemInterface* AbilitySystem, TArray<FActiveGameplayEffectHandle>& OutEffectHandles, FScriptArray& OutAbilitySetHandles) = nullptr;
    // 7.00 (CL-4629139) on: ApplyHeroEffectsAndAbilities takes the account's UFortCampaignHeroLoadoutItem first (null for
    // a player with none), so the hero is the second argument and the ability system the third (CoreV2 #472).
    inline bool UFortGlobals_ApplyHeroEffectsAndAbilitiesTakesHeroLoadout = false;
    // 8.00 (CL-5203069) on: AFortGameState::ApplyHomebaseEffectsOnPlayerSetup (0x1053430) calls ApplyHeroEffectsAndAbilities
    // only in Save the World (its subgame test, ESubGame::Campaign, before the call at 0x10539E8); 7.30 (0xFF4B8D) called it in
    // every mode. Every player then gets the generic ability set from UFortGlobals::InitializePlayerGameplayAbilities.
    inline bool UFortGlobals_ApplyHeroEffectsAndAbilitiesCampaignOnly = false;
    // 8.00 (CL-5203069) on: UFortHero::DetermineCommanderGadgetsAndItems (8.40 0x1351470): the hero loadout commander's
    // ability kit gadgets and items (OutItems is a TArray<FAbilityKitItem>). Null before the hero loadout system.
    inline void (*UFortHero_DetermineCommanderGadgetsAndItems)(const UFortHero* Hero, TArray<UFortGadgetItemDefinition*>& OutGadgets, FScriptArray& OutItems) = nullptr;
    inline void* (*FScopedPredictionWindow_FScopedPredictionWindow)(void* This, UAbilitySystemComponent* AbilitySystemComponent, void* InPredictionKey, bool InSetReplicatedPredictionKey) = nullptr;
    inline void (*FScopedPredictionWindow_Destructor)(void* This) = nullptr;
    inline bool (*UAbilitySystemComponent_InternalTryActivateAbility)(UAbilitySystemComponent* This, FGameplayAbilitySpecHandle AbilityToActivate, const void* InPredictionKey, UGameplayAbility** OutInstancedAbility, void* OnGameplayAbilityEndedDelegate, const FGameplayEventData* TriggerEventData) = nullptr;
    // Without WasAddOrChange a server-only ability's spec isn't sent (14.00 0x9E17B0). Builds that don't take it ignore it.
    inline void (*UAbilitySystemComponent_MarkAbilitySpecDirty)(UAbilitySystemComponent* This, FGameplayAbilitySpec& Spec, bool WasAddOrChange) = nullptr;
    inline void (*UAbilitySystemComponent_IncrementAbilityListLock)(UAbilitySystemComponent* This) = nullptr;
    inline void (*UAbilitySystemComponent_DecrementAbilityListLock)(UAbilitySystemComponent* This) = nullptr;
    // AbilityScopeLockCount, for builds that inline every IncrementAbilityListLock (11.31); 0 when the native is found.
    inline int32_t UAbilitySystemComponent_AbilityScopeLockCount = 0;
    // GiveAbilityAndActivateOnce(const FGameplayAbilitySpec&) returns its handle through Result. 15.20 (0xA6F200) also takes
    // the event data, hands it to InternalTryActivateAbility and copies it unless it is null: always pass it, the builds
    // that don't take it ignore it. The static counter
    // FGameplayAbilitySpecHandle::GenerateNewHandle takes handles from (Finder::ResolveAbilitySpecLive).
    inline FGameplayAbilitySpecHandle* (*UAbilitySystemComponent_GiveAbilityAndActivateOnce)(UAbilitySystemComponent* This, FGameplayAbilitySpecHandle* Result, const FGameplayAbilitySpec& Spec, const FGameplayEventData* GameplayEventData) = nullptr;
    inline int32_t* FGameplayAbilitySpecHandle_GHandleID = nullptr;
    // 3.0's AFortPlayerController::GetCurrentlySelectedPersonalVehicle (0xE31910): the MainMcpProfile's campaign loadout
    // vehicle, else its first EFortItemType::PersonalVehicle item (Finder::ResolvePersonalVehicleLive).
    inline UFortPersonalVehicleItem* (*AFortPlayerController_GetCurrentlySelectedPersonalVehicle)(const AFortPlayerController* This) = nullptr;
    inline void* SharedEmptyFunction = nullptr;
    // FortMcpServiceConfig::ConfigureServicePermissions (21.40 0x14A705470). 9.41 on: (const FString& EpicBackendEnvironment,
    // const FString& FortniteAppBackend, const FName& InstanceName, FServiceConfigMcp& OutConfigMcp); 7.40 and before
    // have no InstanceName, so the config is the third argument (..._TakesInstanceName false).
    inline void (*FortMcpServiceConfig_ConfigureServicePermissions)(const FString& EpicBackendEnvironment, const FString& FortniteAppBackend, void* InstanceNameOrConfig, FMcpServiceConfig* OutConfigMcp) = nullptr;
    inline bool FortMcpServiceConfig_ConfigureServicePermissions_TakesInstanceName = false;
    // FBaseServiceMcp::GetBasicAuth: a service's client credentials, from its config's ServicePermissions. Packed builds
    // only (Finder::ResolveMcpBasicAuth), where it tells Core which objects are MCP services.
    inline void* FBaseServiceMcp_GetBasicAuth = nullptr;
    // Online::GetSubsystem(const UWorld* World, const FName& SubsystemName) (OnlineSubsystemUtils): IOnlineSubsystem::Get,
    // the OnlineSubsystem module's subsystem of that name (World is read in editor builds only). Returns IOnlineSubsystem*,
    // FOnlineSubsystemImpl's first base (Finder::ResolveOnlineGetSubsystem).
    inline FOnlineSubsystemImpl* (*Online_GetSubsystem)(const UWorld* World, const FName& SubsystemName) = nullptr;
    inline void (*UMcpProfileGroup_SendRequestNow)(UMcpProfileGroup* This, FProfileHttpRequest& Request) = nullptr;
    // 7.40 (CL-5046157 0xA7D080): SendRequestNow takes the HTTP request and its context credentials instead of an
    // FProfileHttpRequest, its caller having prepared the request (0xA7C970 -> 0xA69280, the profile's PrepareRequest).
    inline bool UMcpProfileGroup_SendRequestNowTakesHttpRequest = false;
    // UMcpProfile::QueryProfile(const FMcpQueryComplete& OnComplete): the profile's whole query, by whichever URL its group
    // needs (another account's: the public one). 2.5 (0x79D250) and 3.0 (0x7A1800) take FBaseUrlContext's
    // bImmediateMode too (r8b, false from every caller of the game's); a build whose QueryProfile has no third argument
    // ignores it.
    inline void (*UMcpProfile_QueryProfile)(UMcpProfile* This, const void* OnComplete, bool bImmediateMode) = nullptr;
    inline bool (*FOnlineSubsystemMcp_QueueRequestForUser)(FOnlineSubsystemMcp* This, FGameServiceMcp& Service, const FUniqueNetId& UserId, const TSharedRef<IHttpRequest>& HttpRequest, FString& OutError) = nullptr;
    inline bool (*FOnlineSubsystemMcp_QueueRequestForClient)(FOnlineSubsystemMcp* This, FGameServiceMcp& Service, const FString& ClientId, const TSharedRef<IHttpRequest>& HttpRequest, FString& OutError) = nullptr;
    // From 15.50 both take no OutError and return nothing: a request that can't start fails through its own delegate.
    inline bool FOnlineSubsystemMcp_QueueRequestHasNoOutError = false;
    inline bool (*FOnlineSubsystemImpl_IsDedicated)(const FOnlineSubsystemImpl* This) = nullptr;
    inline void (*UGameEngine_Tick)(UGameEngine* This, float DeltaSeconds, bool bIdleMode) = nullptr;
    // UGameEngine::GameViewportWindow (TWeakPtr<SWindow>); GameViewportWidget is 0x20 after it. 0 when not found.
    inline ptrdiff_t UGameEngine_GameViewportWindow = 0;
    inline void (*UFortAssetManager_ChangeGameFeatureState)(UFortAssetManager* This, uint8_t Feature, uint8_t TargetState, bool bUpdateFeature) = nullptr;
    inline int32_t UFortAssetManager_StartInitialLoadingIndex = -1;
    // 13.20 (Finder::ResolveFortAssetManagerItemMapsLive): 0x22D7F40 and 0x22D7AF0, and the unreflected maps each clears
    // first (item to schematic +0x570, item to the item it is converted from +0x660; 0 when not found).
    inline void (*UFortAssetManager_InitializeItemToSchematicMaps)(UFortAssetManager* This) = nullptr;
    inline void (*UFortAssetManager_InitializeItemToParentItemMaps)(UFortAssetManager* This) = nullptr;
    inline ptrdiff_t UFortAssetManager_ItemToSchematicMap = 0;
    inline ptrdiff_t UFortAssetManager_ItemToConversionParentItemMap = 0;
    // 10.10 (CL-7955722, Finder::ResolveFortAssetManagerGameDataLive): UFortAssetManager::GetGameData (0x15586B0),
    // GetGameDataCosmetics (0x15587B0), GetGameDataBR (0x1558730) and GetGameDataSTW (0x1558AA0), which load their part
    // of the game data (GetGameDataOfClass 0x1558830) the first time they are asked.
    inline UFortGameData* (*UFortAssetManager_GetGameData)(UFortAssetManager* This) = nullptr;
    inline UGameDataCosmetics* (*UFortAssetManager_GetGameDataCosmetics)(UFortAssetManager* This) = nullptr;
    inline UGameDataBR* (*UFortAssetManager_GetGameDataBR)(UFortAssetManager* This) = nullptr;
    inline UGameDataSTW* (*UFortAssetManager_GetGameDataSTW)(UFortAssetManager* This) = nullptr;
    inline bool (*UEngine_CreateNamedNetDriver)(UEngine* This, UWorld* InWorld, FName NetDriverName, FName NetDriverDefinition) = nullptr;
    inline UNetDriver* (*UEngine_FindNamedNetDriver)(UEngine* This, const UWorld* InWorld, FName NetDriverName) = nullptr;
    inline void (*UEngine_DestroyNamedNetDriver)(UEngine* This, UWorld* InWorld, FName NetDriverName) = nullptr;
    inline FWorldContext* (*UEngine_GetWorldContextFromWorldChecked)(UEngine* This, const UWorld* InWorld) = nullptr;
    inline void (*FOnNetworkFailure_Broadcast)(void* Delegate, UWorld* World, UNetDriver* NetDriver, int32_t FailureType, const FString& ErrorString) = nullptr;
    inline void (*UEngine_BroadcastNetworkFailure)(UEngine* This, UWorld* World, UNetDriver* NetDriver, int32_t FailureType, const FString& ErrorString) = nullptr;

    inline ULocalPlayer* (*UGameViewportClient_SetupInitialLocalPlayer)(UGameViewportClient* This, FString& OutError) = nullptr;
    inline bool (*UFortUITeamInfo_GetTeamMemberInfo)(UFortUITeamInfo* This, UFortRegisteredPlayerInfo* PlayerInfo, FFortTeamMemberInfo& OutInfo) = nullptr;
    inline void (*UAthenaHUDContext_BindLocalPawn)(UAthenaHUDContext* This) = nullptr;
    // 16.00 0x594E688 and +0x4E8 (Finder::ResolveFillHeightTile). HeightfieldRef isn't reflected.
    inline bool (*ULandscapeHeightfieldCollisionComponent_FillHeightTile)(const ULandscapeHeightfieldCollisionComponent* This, const TArrayView<float>& Heights, int32_t Offset, int32_t Stride) = nullptr;
    inline ptrdiff_t ULandscapeHeightfieldCollisionComponent_HeightfieldRefOffset = -1;
    // 16.00 0x48A91A4, +0x178 and 46, EMatchmakingUtilityState::QoSSettings_UpdateManager (Finder::UpdateManagerCheckCompleteCall).
    inline void (*FFortMatchmakingUtility_ChangeState)(FFortMatchmakingUtility* This, uint8_t NewState) = nullptr;
    inline ptrdiff_t FFortMatchmakingUtility_StateOffset = -1;
    inline uint8_t FFortMatchmakingUtility_WaitsForUpdateManagerState = 0;

    // int64 ReplicateActor() (UE 4.22's: the bits written), or bool on the builds where the flag below is false: only
    // al is defined then.
    inline int64_t (*UActorChannel_ReplicateActor)(UActorChannel* This) = nullptr;
    // Whether ReplicateActor returns the bits it wrote (3.3 on) rather than a bool (3.0 and older), as the engine's own
    // caller UDemoNetDriver::DemoReplicateActor reads it: "test rax, rax; setg" (3.3 0x208872D, 7.20 0x27ED2D9) against
    // "movzx r15d, al" (3.0 0x1FEDB48, 1.1 0x1F3CCA6). False when that caller isn't found.
    inline bool UActorChannel_bReplicateActorReturnsBits = false;
    // 10.10 CL-7955722's (0x3011C40) takes ESetChannelActorFlags and skips FindOrCreateReplicator on bit 0, leaving
    // ActorReplicator null for ReplicateActor; builds without the parameter ignore r8.
    inline void (*UActorChannel_SetChannelActor)(UActorChannel* This, AActor* InActor, ESetChannelActorFlags Flags) = nullptr;
    inline UChannel* (*UNetConnection_CreateChannel)(UNetConnection* This, int32_t Type, bool bOpenedLocally, int32_t ChannelIndex) = nullptr;
    // 6.10 (UE 4.22's networking) names its channels and has no CreateChannel by type: CreateChannelByName(const FName&
    // ChName, EChannelCreateFlags CreateFlags, int32 ChannelIndex) (CL-4480234 0x26EDF50). Null on the builds before it.
    inline UChannel* (*UNetConnection_CreateChannelByName)(UNetConnection* This, const FName& ChName, uint32_t CreateFlags, int32_t ChannelIndex) = nullptr;
    inline FNetViewer* (*FNetViewer_FNetViewer)(FNetViewer* This, UNetConnection* InConnection, float DeltaSeconds) = nullptr;
    inline void (*AActor_CallPreReplication)(AActor* This, UNetDriver* NetDriver) = nullptr;
    // 14.00 0x9E92E0 (Finder::ResolveGameplayCueProxy).
    inline void (*FMinimalGameplayCueReplicationProxy_PreReplication)(FMinimalGameplayCueReplicationProxy* This, const FActiveGameplayCueContainer& SourceContainer) = nullptr;
    inline void (*AActor_ReceiveTick)(AActor* This, float DeltaSeconds) = nullptr;
    inline UNetDriver* (*AActor_GetNetDriver)(const AActor* This) = nullptr;
    inline void (*AActor_FlushNetDormancy)(AActor* This) = nullptr;
    inline void (*AActor_SetNetDormancy)(AActor* This, int32_t NewDormancy) = nullptr;
    // AActor::Destroy(bool bNetForce, bool bShouldModifyLevel) (6.21 0x23FBBC0, 1.8.2 0x1F3E6B0): World->DestroyActor.
    // AActor::K2_DestroyActor (6.21 0xA89A80) is "mov r8b, 1; xor edx, edx; jmp" to it: Finder::ResolveActorDestroyLive.
    inline bool (*AActor_Destroy)(AActor* This, bool bNetForce, bool bShouldModifyLevel) = nullptr;
    inline void (*FNetworkObjectList_Remove)(FNetworkObjectList* This, AActor* Actor) = nullptr;
    // FNetworkObjectInfo's members after Actor: 1.8 adds a TWeakObjectPtr<AActor> after it, moving them all by 8.
    inline ptrdiff_t FNetworkObjectInfo_NextUpdateTime = 0x8;
    inline ptrdiff_t FNetworkObjectInfo_LastNetReplicateTime = 0x10;
    inline ptrdiff_t FNetworkObjectInfo_OptimalNetUpdateDelta = 0x18;
    inline ptrdiff_t FNetworkObjectInfo_LastNetUpdateTime = 0x1C;
    inline ptrdiff_t FNetworkObjectInfo_Flags = 0x20;
    inline ptrdiff_t FNetworkObjectInfo_DormantConnections = 0x28;
    inline ptrdiff_t FNetworkObjectInfo_RecentlyDormantConnections = 0x78;
    // FActorDestructionInfo's members and size: 1.10 (UE 4.19) puts a TWeakObjectPtr<ULevel> first, moving them all by 8.
    inline ptrdiff_t FActorDestructionInfo_ObjOuter = 0x0;
    inline ptrdiff_t FActorDestructionInfo_DestroyedPosition = 0x8;
    inline ptrdiff_t FActorDestructionInfo_NetGUID = 0x14;
    inline ptrdiff_t FActorDestructionInfo_PathName = 0x18;
    inline ptrdiff_t FActorDestructionInfo_StreamingLevelName = 0x28;
    inline size_t FActorDestructionInfo_Size = 0x30;
    // 4.22's networking (7.20): why the destroyed actor's channel closes (EChannelCloseReason), after StreamingLevelName.
    inline ptrdiff_t FActorDestructionInfo_Reason = -1;
    // SupportsObject(Object, const TWeakObjectPtr<UObject>* WeakObjectPtr): 1.8 (0x22B2090) reads WeakObjectPtr when it
    // isn't null, 1.7.2 (0x223CCA0) takes no such argument.
    inline bool (*FNetGUIDCache_SupportsObject)(const FNetGUIDCache* This, const UObject* Object, const void* WeakObjectPtr) = nullptr;
    // 4.2's (0x1519300) takes a fifth argument, bUseUpToDateClass, which UObject::GetArchetype passes false; the builds
    // before it take four and leave the fifth's stack slot unread.
    inline UObject* (*UObject_GetArchetypeFromRequiredInfo)(UClass* Class, UObject* Outer, FName Name, int32_t ObjectFlags, bool bUseUpToDateClass) = nullptr;
    inline AWorldSettings* (*UWorld_GetWorldSettings)(const UWorld* This, bool bCheckStreamingPersistent, bool bChecked) = nullptr;
    inline void (*UWorld_AddNetworkActor)(UWorld* This, AActor* Actor) = nullptr;
    inline AActor* (*UWorld_SpawnActor)(UWorld* This, UClass* Class, const FTransform* UserTransformPtr, const FActorSpawnParameters& SpawnParameters) = nullptr;
    // UE 4.24 (11.00 CL-9603448 0x3368FD0): FActorSpawnParameters' bRemoteOwned..bAllowDuringConstructionScript are uint8
    // bits at +0x29 and ESpawnActorNameMode NameMode is at +0x2A. Before (10.40 0x315A830) they are uint16 bits at +0x2A.
    // ResolveSpawnContext (Resolve.cpp) reads which from SpawnActor's own tests.
    inline bool bSpawnParametersFlagsAt29 = false;
    inline void (*UScriptStruct_CopyScriptStruct)(const UScriptStruct* This, void* Dest, const void* Src, int32_t ArrayDim) = nullptr;
    inline void (*FFrame_Step)(FFrame* This, UObject* Context, void* const Result) = nullptr;
    // 16.00 (CL-15685441, 0x91C0040) inlines FFrame::Step everywhere: the table it calls through (Core's own body then).
    using FNativeFuncPtr = void (*)(UObject* Context, FFrame& TheStack, void* const Result);
    inline FNativeFuncPtr* GNatives = nullptr;
    inline void (*FFastArraySerializer_MarkArrayDirty)(FFastArraySerializer* This) = nullptr;
    // 5.0 (UE 4.21) inlines MarkArrayDirty: ItemMap.Reset() (TMap<int32, int32>::Reset, ItemMap at +0).
    inline void (*FFastArraySerializer_ItemMapReset)(FFastArraySerializer* This) = nullptr;
    inline FFortItemEntry* (*FFortItemEntry_FFortItemEntry)(FFortItemEntry* This, const UFortItemDefinition* InItemDefinition, int32_t InCount, int32_t InLevel, const void* InAlterations) = nullptr;
    // The state type is a byte; 16.00's (0x4544F3C) compares all of edx, so it is passed as the whole register.
    inline void (*FFortItemEntry_SetStateValue)(FFortItemEntry* This, uint32_t StateType, int32_t IntValue) = nullptr;
    inline void (*FFortItemEntry_MarkDirty)(FFortItemEntry* This) = nullptr;
    // 1.10 adds a seventh argument, which its callers pass as 0 (older builds ignore it). Later builds up to 4.0 read two
    // more (the first is the pickup's bRandomRotation; 4.1's FFortCreatePickupData carries both): Core passes them as 0,
    // where it left them to whatever was on the stack. A build that reads fewer ignores them.
    inline AFortPickup* (*AFortPickup_CreatePickup)(UWorld* World, const FFortItemEntry& ItemEntry, const FVector* SpawnLocation, const FRotator* SpawnRotation, AFortPlayerController* OptionalOwner, UClass* OverrideClass, uint64_t Unused, uint64_t Extra0, uint64_t Extra1) = nullptr;
    // 4.1 (CL-4053532) on: CreatePickup takes its arguments as one FFortCreatePickupData (AFortPickup::CreateFromData).
    // AFortPickup_CreatePickup then holds the same function, for the finders that look for its calls.
    inline AFortPickup* (*AFortPickup_CreateFromData)(const FFortCreatePickupData& PickupData) = nullptr;
    // AFortPickup::SpawnedTime (unreflected; 12.30 +0x544), where TryToAutoPickupWeapon checks it: Finder::PickupSpawnedTimeOffset.
    inline ptrdiff_t AFortPickup_SpawnedTime = -1;
    // 12.00 (CL-11556442) on: the data holds the FFortItemEntry itself at +0x8, then the spawn location and rotation by
    // value, the controller, override class and spawn owner, and the byte flags (CreateFromData 0x1DFBA10).
    inline bool bCreatePickupDataHoldsItemEntry = false;
    // Where the data's tail (SpawnLocation onward) starts after the entry (12.00: +0x150).
    inline int32_t CreatePickupDataTailOffset = -1;

    inline void (*FFrame_StepExplicitProperty)(FFrame* This, void* const Result, UProperty* Property) = nullptr;
    inline bool (*UNetDriver_IsAdaptiveNetUpdateFrequencyEnabled)() = nullptr;
    inline void (*UNetDriver_TickFlush)(UNetDriver* This, float DeltaSeconds) = nullptr;
    inline FOutBunch* (*FOutBunch_FOutBunch)(FOutBunch* This, UChannel* InChannel, bool bClose) = nullptr;
    inline bool (*FObjectReplicator_ValidateAgainstState)(FObjectReplicator* This, const UObject* ObjectState) = nullptr;

    inline int32_t (*UWorld_InternalGetNetMode)(const UWorld* This) = nullptr;
    inline int32_t (*UWorld_AttemptDeriveFromURL)(const UWorld* This) = nullptr;
    // 5.0 (UE 4.21): AttemptDeriveFromURL is inlined into InternalGetNetMode, so UWorld_AttemptDeriveFromURL becomes the
    // original InternalGetNetMode (its trampoline), which derives from the URL when both net drivers are null.
    inline bool bInternalGetNetModeDerivesFromURL = false;
    inline FLevelCollection* (*UWorld_FindCollectionByType)(UWorld* This, ELevelCollectionType InType) = nullptr;
    inline int32_t (*UNetDriver_GetNetMode)(const UNetDriver* This) = nullptr;
    inline void (*UNetDriver_SetWorld)(UNetDriver* This, UWorld* InWorld) = nullptr;

    inline bool (*FURL_HasOption)(const FURL* This, const wchar_t* Test) = nullptr;
    inline FString* (*FURL_ToString)(const FURL* This, FString* Result, bool FullyQualified) = nullptr;

    inline int32_t ProcessEventIndex = -1;
    inline int32_t UClass_CreateDefaultObjectIndex = -1;
    inline int32_t UNetDriver_InitListenIndex = -1;
    inline int32_t UNetDriver_TickFlushIndex = -1;
    inline int32_t UNetDriver_IsServerIndex = -1;
    inline int32_t UNetDriver_ServerReplicateActorsIndex = -1;
    inline int32_t UReplicationDriver_ServerReplicateActorsIndex = -1;
    // The replication graph (Finder::ResolveReplicationGraphActorInfoLive): where a UNetReplicationGraphConnection keeps
    // its per-actor infos (ActorInfoMap's map keyed by the actor's address; -1 unknown). UE 4.21's (6.00 to 6.31) with
    // the engine's own remove-by-key of that map's type (TMap<pointer, TSharedPtr<FConnectionReplicationActorInfo>>::
    // Remove, the one NotifyActorChannelCleanedUp calls on the ChannelMap beside it).
    inline ptrdiff_t UNetReplicationGraphConnection_ActorMapOffset = -1;
    inline int32_t (*FPerConnectionActorInfoMap_RemoveByKey)(void* Map, const void* Key) = nullptr;
    // UE 4.20's (3.5.1 to 4.2): the infos are the map's values (TMap<AActor*, FConnectionReplicationActorInfo>; 4.4 to
    // 5.0 TSharedPtr<FConnectionReplicationActorInfo>), and the build has no remove-by-key of that type, only its two halves:
    // TSet::FindId (the lookup NotifyActorTearOff and NotifyActorFullyDormantForConnection make; the FSetElementId, an
    // int32 index, -1 for none, comes back through a return pointer) and TSet::Remove(FSetElementId) (the removal
    // NotifyActorChannelCleanedUp's iterator makes).
    inline int32_t* (*FPerConnectionActorInfoMap_FindId)(void* Map, int32_t* Result, const void* Key) = nullptr;
    inline void (*FPerConnectionActorInfoMap_RemoveId)(void* Map, int32_t ElementId) = nullptr;
    // UFortReplicationGraphNode_AlwaysRelevant_ForConnection's PastRelevantActors (Finder::ResolveAlwaysRelevantPastActorsLive;
    // 9.00 and 9.01 +0x278, -1 elsewhere), for ForgetDestroyedPawn (CoreV2 #671). 9.00's has a TInlineAllocator<4>
    // (the inline entries, then the heap data at +0x40 and ArrayNum at +0x48); 9.01's (CL-6428087) is a plain TArray,
    // as 21.40's.
    inline ptrdiff_t UFortReplicationGraphNode_AlwaysRelevant_ForConnection_PastRelevantActorsOffset = -1;
    inline bool UFortReplicationGraphNode_AlwaysRelevant_ForConnection_bPastRelevantActorsInline = false;
    // The size of one entry: 0x10 ({Connection, LastPawn}), 0x18 where LastTetherPawn follows (13.00, as 21.40).
    inline int32_t UFortReplicationGraphNode_AlwaysRelevant_ForConnection_PastRelevantActorStride = 0x10;
    // AFortSafeZoneIndicatorFuture's static TArray<FObjectKey> WhitelistedPlayers (Finder::ResolveSafeZoneWhitelistedPlayersLive).
    inline void* AFortSafeZoneIndicatorFuture_WhitelistedPlayers = nullptr;
    inline int32_t UConsole_BuildRuntimeAutoCompleteListIndex = -1;
    // 8 up to UE 4.19 (2.4.2); UE 4.20 (2.5) drops five delegate instance virtuals and has GetHandle at 4.
    inline int32_t IDelegateInstance_GetHandleIndex = 8;
    // Whether IDelegateInstance_GetHandleIndex was read from the build (the client's console delegates, the server's MCP
    // request delegate) rather than left at its default.
    inline bool IDelegateInstance_GetHandleIndexResolved = false;
    // The build's NUM_DELEGATE_INLINE_BYTES: 32 (TInlineAllocator<2>) up to 4.1. 4.2 takes UE 4.21's 0 (FHeapAllocator),
    // with NUM_MULTICAST_DELEGATE_INLINE_ENTRIES 0 too, so an FDelegateBase is { Data, DelegateSize } (#303).
    inline int32_t NumDelegateInlineBytes = 32;
    inline int32_t UObject_NeedsLoadForClientIndex = -1;
    inline int32_t UObject_GetWorldIndex = -1;
    inline int32_t AFortGameMode_FinishWorldInitializationIndex = -1;
    inline int32_t UAbilitySystemComponent_InternalServerTryActiveAbilityIndex = -1;
    inline int32_t UFortWorldItemDefinition_ServerExecuteIndex = -1;
    inline void (*AFortInventory_InitializeExistingItem)(AFortInventory* This, UFortWorldItem* Item) = nullptr;
    // 1.11+: the native bool InitializeExistingItem checks before it adds an item it doesn't have (-1 before 1.11).
    inline ptrdiff_t AFortInventory_bAllowMcpItemCreation = -1;
    // 7.40: AFortPlayerController::AddDelayedQuickBarAction(EFortDelayedQuickBarAction, const UFortItem*, EFortQuickBars,
    // int32), where AddItemToQuickBars calls it directly (Finder::ResolveAddDelayedQuickBarActionLive).
    inline void (*AFortPlayerController_AddDelayedQuickBarAction)(AFortPlayerController* This, uint8_t Action, const UFortItem* Item, uint8_t QuickBar, int32_t Slot) = nullptr;
    inline int32_t (*AFortInventory_GetOverflowAmount)(AFortInventory* This, const FFortItemEntry& ItemEntry) = nullptr;
    inline int32_t (*AFortInventory_GetMaxStackSize)(AFortInventory* This, const UFortItemDefinition* ItemDefinition) = nullptr;
    inline bool (*AFortInventory_CanStackWith)(AFortInventory* This, UFortWorldItem* Item, const FFortItemEntry& ItemEntry, float MaxDurability) = nullptr;
    // 5.0 inlines CanStackWith into the stack limit (CL-4204761 0xF142B0); these are its pieces, which Core puts back
    // together (AFortInventory::CanStackWith): the item entries' same-item test (the definition, the level and the
    // alterations; 5.0 0xF01CF0, 4.5 0xD7B320, ItemEntry first) and UFortWorldItem::BaseRegenCooldown's offset (5.0
    // 0xF46890 reads +0x1A8). Null and -1 where the build still has CanStackWith.
    inline bool (*FFortItemEntry_IsSameItem)(const FFortItemEntry& ItemEntry, const FFortItemEntry& Other) = nullptr;
    inline ptrdiff_t UFortWorldItem_BaseRegenCooldown = -1;
    inline ptrdiff_t AFortInventory_InventoryInterfaceOffset = -1;
    inline int32_t IFortInventoryInterface_GetMaxItemsIndex = -1;
    inline int32_t IFortInventoryInterface_GetNumItemsIndex = -1;
    inline bool AFortInventory_bControllerLimits = false;
    inline uintptr_t UAbilitySystemComponent_GiveAbility = 0;
    inline int32_t AFortPickup_GivePickupToIndex = -1;
    // What the build left of GivePickupTo: the shared empty function, or (1.10) its authority check and Destroy.
    inline void* AFortPickup_GivePickupToStripped = nullptr;
    // 9.10+: GivePickupTo(InventoryOwner, bDestroyPickup), the body Destroys only when its third argument is set.
    inline bool AFortPickup_GivePickupToTakesDestroyPickup = false;
    // AFortPickup::OnPickupGivenTo(IFortInventoryOwnerInterface*), the slot after GivePickupTo. 9.00+ only (proven by
    // AFortGameModePickup_Wax's override); -1 elsewhere.
    inline int32_t AFortPickup_OnPickupGivenToIndex = -1;
    // AFortPickup::SupportsPickupCombine(), the last of the class's virtuals (15.10 0xEB); -1 where it isn't found.
    inline int32_t AFortPickup_SupportsPickupCombineIndex = -1;
    // The B.R.U.T.E.'s own IFortVehicleInterface::AttemptSharePickupWithAllSeats and AttemptShareInventoryWithAllSeats, slots
    // in the interface's vtable (10.40 0xDB and 0xDC), and the second's call of the stripped give of a building's resources.
    inline int32_t IFortVehicleInterface_AttemptSharePickupWithAllSeatsIndex = -1;
    inline int32_t IFortVehicleInterface_AttemptShareInventoryWithAllSeatsIndex = -1;
    inline uint8_t* AFortCharacterVehicle_Ostrich_GiveResourcesCall = nullptr;
    inline int32_t AFortPlayerController_SpawnDropPickupIndex = -1;
    // AFortPlayerController::ShouldDropItemsBasedOnTags(EPawnDestructionReason, const FGameplayTagContainer*), the slot
    // after the stripped DropItemsOnPawnDestruction (21.40 887/886; 11.20 0x359, 0x1C41020). Only where the handler's
    // stripped drop is a virtual call (2.5+); -1 before, where the drop's slot isn't named by its call.
    inline int32_t AFortPlayerController_ShouldDropItemsBasedOnTagsIndex = -1;
    // The stripped drop's own slot, from the pawn-death handler's call (4.1 0x2E4, 5.41 0x315); -1 where that is a direct call.
    inline int32_t AFortPlayerController_DropItemsOnPawnDestructionIndex = -1;
    inline void (*AFortPickup_SetPickupTarget)(AFortPickup* Pickup, AFortPawn* PickupTarget, float InFlyTime, const FVector& InStartDirection, bool bPlayPickupSound) = nullptr;
    // AFortPickup::SetPickupTarget's slot from 10.00, where it is virtual (21.40 slot 219; 10.40 0xC0, 12.50 0xC8) and
    // AFortPickupCreative overrides it; -1 on older builds, whose callers call it directly.
    inline int32_t AFortPickup_SetPickupTargetIndex = -1;
    // The pickup's IFortInteractInterface::CanInteract(const FInteractionType&) slot, in the interface's own vtable.
    inline int32_t IFortInteractInterface_CanInteractIndex = -1;
    // bool AFortPickup::IsAllowedToAutoPickUpItemOnServer(const AFortPlayerController*), where the build has it whole (11.10+).
    inline int32_t AFortPickup_IsAllowedToAutoPickUpItemOnServerIndex = -1;
    // IFortInteractInterface::ServerOnAttemptInteract(const FInteractionType&)'s slot in the interface's own vtable.
    inline int32_t IFortInteractInterface_ServerOnAttemptInteractIndex = -1;
    // 12.50 (Finder::ResolveServerNotifyLongUseLive): IFortInteractInterface::ServerNotifyStartLongUse(AFortPlayerPawn*)
    // and ServerNotifyEndLongUse(AFortPlayerPawn*)'s slots in the interface's own vtable (21.40's names).
    inline int32_t IFortInteractInterface_ServerNotifyStartLongUseIndex = -1;
    inline int32_t IFortInteractInterface_ServerNotifyEndLongUseIndex = -1;
    // From 3.5 (Finder::ResolveItemCollectorGrantOutputLive): the vtable of the timer delegate instance that
    // ABuildingItemCollectorActor::CheckDepositGoalReached (3.5.1 0xA866C0) sets to grant a collector's output
    // (0x32CDEB8), and its Execute and ExecuteIfSafe slots (7 and 8).
    inline void** ABuildingItemCollectorActor_GrantOutputDelegateVTable = nullptr;
    inline int32_t ABuildingItemCollectorActor_GrantOutputDelegateExecuteIndex = -1;
    // ABuildingItemCollectorActor::CheckDepositGoalReached, found by the timer it sets.
    inline uintptr_t ABuildingItemCollectorActor_CheckDepositGoalReached = 0;
    // 9.00+: the output timer's delegate is a weak lambda (the collector its context), not a plain lambda.
    inline bool ABuildingItemCollectorActor_bGrantOutputDelegateIsWeakLambda = false;
    // 11.00+ (CL-9603448): the interface's interact calls the collector's virtual ConsumeItems (slot 0x146), whose
    // CheckDepositGoalReached sets the timer, and the delegate's intact Execute calls the virtual GrantOutput (slot
    // 0x147), stripped to a nullsub in ABuildingItemCollectorActor and ABuildingItemWeaponUpgradeActor.
    inline int32_t ABuildingItemCollectorActor_ConsumeItemsIndex = -1;
    inline int32_t ABuildingItemCollectorActor_GrantOutputIndex = -1;
    inline int32_t AFortGameModeZone_CreateAIDirectorIndex = -1;
    // Where AFortGameModeAthena::CreateAIDirector has the stripped Super:: call inlined away (16.00): the byte of its
    // AISettings whose first bit is bAllowAIDirector. -1 where the call is there.
    inline int32_t UAthenaAISettings_bAllowAIDirectorOffset = -1;
    // AFortGameModeZone::CreateAIGoalManager's slot (intact; 6.20 CL-4497486 0xECF550, slot 0x181), the call
    // AFortGameModeZone::PostInitializeComponents makes right after CreateAIDirector's (Finder::ResolveAIDirectorLive).
    inline int32_t AFortGameModeZone_CreateAIGoalManagerIndex = -1;
    // 16.00: AFortAIDirector::ResolveStartEncounter.
    inline UObject* (*AFortAIDirector_StartEncounter)(UObject* This, UObject* EncounterTemplate, void* StartParams) = nullptr;
    inline void* (*FFortAIEncounterStartParams_Construct)(void* This, const FString* MissionName, uint8_t MissionType, const void* TargetActors, UObject* AIDirector, bool bUseAssignments, UObject* AssignmentSettings) = nullptr;
    inline void (*FFortAIEncounterStartParams_Destruct)(void* This) = nullptr;
    inline void (*AFortMission_RegenerateEncounterOptions)(UObject* This, int32_t GeneratedEncounterProfileIndex, bool bUnknown, const void* InjectedOverrideCategories) = nullptr;
    inline ptrdiff_t AFortMission_ActiveEncounters = -1;
    inline void (*AFortAIDirector_StopEncounter)(UObject* This, UObject* EncounterToStop, uint8_t EncounterStopReason, bool bForceKillAI, bool bBroadcastStop) = nullptr;
    inline void (*AFortWorldManager_ServerTickLoadingOrCreatingWorld)(AFortWorldManager* This) = nullptr;
    inline FFortMissionManagerRecord* (*FFortMissionManagerRecord_FFortMissionManagerRecord)(FFortMissionManagerRecord* This, UClass* InMissionManagerClass) = nullptr;
    inline void (*AFortGameState_SpawnMissionManager)(AFortGameState* This, const FFortMissionManagerRecord& MissionManagerRecord) = nullptr;
    // AFortGameState::OnMissionManagerCreatedEvent (21.40's name; an unreflected TMulticastDelegate<void()>), which
    // SpawnMissionManager broadcasts last, once the mission manager has loaded its record's missions (7.10 0xEEF970:
    // lea rcx, [rbx+678h]; call). Read from SpawnMissionManager on first use (AFortGameState::GetOnMissionManagerCreatedEvent):
    // -1 not read yet, 0 not there.
    inline ptrdiff_t AFortGameState_OnMissionManagerCreatedEvent = -1;
    // AFortGameState::OnAllAdditionalPlaylistLevelsVisibleDelegate (21.40's name; an unreflected TMulticastDelegate<void()>),
    // which OnFinishedShowingAdditionalPlaylistLevel broadcasts once every additional playlist level is visible (12.50
    // 0x1E69F90: lea rcx, [rsi+608h]; call). Read on first use (AFortGameState::GetOnAllAdditionalPlaylistLevelsVisibleDelegate):
    // -1 not read yet, 0 not there.
    inline ptrdiff_t AFortGameState_OnAllAdditionalPlaylistLevelsVisibleDelegate = -1;
    // AFortPlayerPawn::SetStasisMode(EFortPawnStasisMode), read from AFortAthenaMutator_Uranium::StartEndOfRoundStasis's
    // body (12.50 0x1B07BA0 -> 0x230D500). Null where not read.
    inline void (*AFortPlayerPawn_SetStasisMode)(void* This, uint8_t NewStasisMode) = nullptr;
    inline void* (*UFortMissionInfo_GenerateMissionDifficultyOptions)(UFortMissionInfo* This, void* Result, void* RandomStream, const void* GenerationParams) = nullptr;
    inline ptrdiff_t AFortWorldManager_MissionGenerationRandomStream = -1;
    inline int32_t AFortWorldManager_ConditionalFoundationRequestSize = 0;
    inline ptrdiff_t AFortWorldManager_ConditionalFoundationRequestClasses = -1;
    inline ptrdiff_t AFortWorldManager_ConditionalFoundationRequestsArray = -1;
    inline void (*AFortWorldManager_ConditionalFoundationQuota)(AFortWorldManager* This) = nullptr;
    inline ptrdiff_t AFortWorldManager_ConditionalFoundationTierIndex = -1;
    // 16.00 on, where the quota pass has no selection left: streams a chosen conditional foundation in (0x448E4C0), and the world
    // manager's random list both draw from.
    inline void (*ABuildingFoundation_StreamInConditionalFoundation)(void* This, void* RandomList) = nullptr;
    inline ptrdiff_t AFortWorldManager_ConditionalFoundationRandomList = -1;
    inline int32_t AFortMission_ObjectiveStatusUpdatedIndex = -1;
    inline bool (*AFortMission_InitializeActorsForMission)(UObject* Context, UObject* Mission, void* OutActorsInitialized) = nullptr;
    inline int32_t AFortMission_CustomHandleMissionEventIndex = -1;
    inline int32_t AFortMission_HandleDeferredMissionEventIndex = -1;
    inline int32_t AFortMission_GrantBadgeIndex = -1;
    inline void* (*AFortWorldManager_GetTheaterMapData)(AFortWorldManager* This) = nullptr;
    inline int32_t AFortObjectiveBase_ActivateObjectiveIndex = -1;
    // Creates Object's missing UFortMissionEventParams objects (2.5 0xC720E0); see Finder::ResolveMissionEventParamsLive.
    // Null where the build inlines it into AFortMissionState::PostInitializeComponents (5.30 to 6.01), with the slot found.
    inline void (*InitializeMissionEventParams)(UObject* Object) = nullptr;
    inline int32_t AActor_PostInitializeComponentsIndex = -1;
    inline ptrdiff_t UFortGameData_MissionGenerationData = -1;
    inline bool (*UFortSchematicItem_CanCraftSchematic)(UFortSchematicItem* This, AFortPlayerController* PlayerController, uint8_t* OutFailCause, bool bConsiderReservedItems, int32_t Count) = nullptr;
    inline UFortSchematicItem* (*AFortPlayerController_GetSchematicForItem)(AFortPlayerController* This, const UFortItemDefinition* ItemDefinition) = nullptr;
    inline int32_t UFortSchematicItem_ServerCraftSchematicIndex = -1;
    // From 7.10. Null where it isn't found: a craft below the schematic's own tier is refused.
    inline UFortSchematicItemDefinition* (*UFortSchematicItem_GetSchematicDefinitionAtTier)(const UFortSchematicItem* This, uint8_t RequestedTier) = nullptr;
    inline bool (*AFortPlayerController_DisassembleInventoryItem)(AFortPlayerController* This, const FGuid& ItemGuid) = nullptr;
    // 1.10's batch check, over { FGuid ItemGuid; int32_t Count; } pairs (20 bytes each).
    inline bool (*AFortPlayerController_DisassembleInventoryItems)(AFortPlayerController* This, const FScriptArray& GuidsAndCounts) = nullptr;
    // The last flag (from 8.51 at the latest, up to 9.41; the game's callers pass true) scales the amounts by the
    // durability; older builds don't read it. By 10.40 the third and last arguments are gone and the durability is third.
    inline FScriptArray* (*UFortWorldItemDefinition_GetDisassemblyResults)(const UFortWorldItemDefinition* This, FScriptArray* OutResults, int32_t Unused, float NormalizedDurability, bool bScaleByDurability) = nullptr;
    inline bool bGetDisassemblyResultsTakesDurabilityThird = false;
    inline int32_t UFortWorldItem_SetLoadedAmmoIndex = -1;
    // 13.20+ (0xA4), with the item entry's PhantomReserveAmmo.
    inline int32_t UFortWorldItem_SetPhantomReserveAmmoIndex = -1;
    inline int32_t UFortWorldItem_SetNumInStackIndex = -1;
    inline int32_t UFortWorldItem_GetMaxStackRegenIndex = -1;
    // Up to 10.x GetMaxStackRegen isn't virtual (9.30 CL-7095426 0x1670EE0).
    inline int32_t (*UFortWorldItem_GetMaxStackRegen)(UFortWorldItem* This) = nullptr;
    inline int32_t UFortWorldItem_SetDurabilityIndex = -1;
    // Finder::ResolveWorldItemCanBeDroppedLive: UFortWorldItem's virtual that says whether the item can be dropped now
    // (12.00 slot 0x7E, 13.00 0x7F, 13.30 0x82). -1 where not looked for or not found.
    inline int32_t UFortWorldItem_CanBeDroppedIndex = -1;
    inline int32_t UFortNeverPersistItemDefinition_OnItemCountAddedIndex = -1;
    inline int32_t UFortNeverPersistItemDefinition_OnItemCountRemovedIndex = -1;
    inline int32_t AFortMissionManager_OnZoneEndIndex = -1;
    inline int32_t UFortMcpProfileWorld_BindToPlayerControllerIndex = -1;
    inline int32_t AFortGameSession_OnVerifyAuthCompleteIndex = -1;
    // Whether AFortGameSession::OnVerifyAuthComplete returns on a successful verify (to 2.3), or kicks either way (2.4).
    inline bool AFortGameSession_bOnVerifyAuthCompleteTestsSuccess = true;
    // 13.40 (Finder::ResolveReservationAbandonmentLive): AFortGameSessionDedicated::ReservationAbandonedTimerHandle (21.40's
    // name; +0x3E0, unreflected), the timer BeginPlay sets for ReservationAbandonmentTime. -1 where there is none.
    inline int32_t AFortGameSessionDedicated_ReservationAbandonedTimerHandleOffset = -1;
    inline UObject* (*AFortAIGoalManager_FindAssignmentInList)(UObject* This, const void* Identifier, void* Assignments, int32_t Kind) = nullptr;
    inline UObject* (*AFortAIGoalManager_FindOrCreateAssignment)(UObject* This, UObject* AI, const void* Identifier, UObject* EncounterInfo, UObject* AssignmentSettings, UClass* const* GoalProvider, uint8_t* CreationResult) = nullptr;
    inline uint64_t (*FEnvQueryInstance_AddItemData)(void* This, const FWeakObjectPtr& Item) = nullptr;
    inline ptrdiff_t FEnvQueryInstance_RawData = -1;
    inline ptrdiff_t FEnvQueryInstance_ValueSize = -1;
    inline ptrdiff_t FEnvQueryInstance_Owner = -1;
    inline ptrdiff_t UFortAIAssignment_Goals = -1;
    // Up to 10.10 they take the pawn and the controller; 10.20 (CL-8456527) passes the controller's UAIGoalComponent to
    // both (AFortAIController::GetGoalUser).
    inline bool (*UFortAIAssignment_CanPawnUse)(UObject* This, UObject* User) = nullptr;
    inline bool (*FFortAIGoal_CanAIUse)(const void* Goal, UObject* AI, UObject* Settings) = nullptr;
    inline void* (*AFortAIGoalManager_GetAssignmentInfo)(UObject* This, UObject* AI) = nullptr;
    // 5.0+ keeps AFortAIGoalManager::SetFrustrationDiscouragement(AFortAIController*, float) (6.00 CL-4395664 0xA93B00,
    // 5.41 0xA6C840, 5.30 0xA69490): the BT task's intact ExecuteTask calls it; only SetCurrentGoalDiscouragement's exec
    // is stripped. Null on 1.1-4.5, where Core restores both.
    inline bool (*AFortAIGoalManager_SetFrustrationDiscouragement)(UObject* This, UObject* AI, float DiscouragementDuration) = nullptr;
    inline ptrdiff_t FAIAssignmentInfo_DiscouragedGoalTimers = -1;
    // AFortAIGoalManager::GetCurrent's stripped body (return 0), and the calls to it AFortAIGoalManager::HookCallSites
    // redirected (they may still read as calls to the stub while a packed build holds code writes). A function that
    // calls neither lost its GetCurrent to the compiler, and everything after it (6.21 CL-4526925, 3.2).
    inline uintptr_t AFortAIGoalManager_GetCurrentStub = 0;
    inline std::vector<uint8_t*> AFortAIGoalManager_GetCurrentCalls;
    // AFortAIGoalManager::RegisterAIForGoalDetection / UnregisterAIForGoalDetection(AFortAIController*) (6.21 CL-4526925
    // 0xAF6C30 / 0xAFC520, 6.20 CL-4497486 0xACEAA0 / 0xAD7480): an AI's entry in the goal manager's assignments.
    inline void (*AFortAIGoalManager_RegisterAIForGoalDetection)(UObject* This, UObject* AI) = nullptr;
    inline void (*AFortAIGoalManager_UnregisterAIForGoalDetection)(UObject* This, UObject* AI) = nullptr;
    // What AFortAIGoalManager::OnReceiveGoalQueryResult does with a goal query's result when the AI's goal updates aren't
    // suppressed (6.21 0xAEEA70, 6.20 0xAC6E00): (AI, its FAIAssignmentInfo, const TSharedPtr<FEnvQueryResult>&).
    inline void (*AFortAIGoalManager_HandleGoalQueryResult)(UObject* This, UObject* AI, void* AssignmentInfo, const void* Result) = nullptr;
    // FAIAssignmentInfo's unreflected TSharedPtr<FEnvQueryResult> LastQueryResult (+0x58 on 3.2 to 6.21).
    inline ptrdiff_t FAIAssignmentInfo_LastQueryResult = -1;
    // 16.00 (CL-15685441), Finder::ResolveFoldedGoalManagerLive: every AFortAIGoalManager::GetCurrent was folded away with
    // what follows it, and the goal manager's functions only those callers used are gone. What it keeps: ActiveAIAssignments
    // (+0x250) and the components whose goal query is due (+0x2A0), what starts one's goal query (0x4068D90), and what
    // clears an info (0x404B3B8: info, component, world time).
    inline bool AFortAIGoalManager_bFolded = false;
    inline ptrdiff_t AFortAIGoalManager_ActiveAIAssignments = -1;
    inline ptrdiff_t AFortAIGoalManager_PendingGoalUpdates = -1;
    inline void (*AFortAIGoalManager_UpdateGoal)(UObject* This, UObject* GoalComponent, void* AssignmentInfo) = nullptr;
    inline void (*FAIAssignmentInfo_Clear)(void* This, UObject* GoalComponent, float CurrentTime) = nullptr;
    // UAIGoalComponent's virtuals: Register at the index and Unregister after it, then the one that says whether the
    // component takes goals, which the goal manager's Tick asks (16.00 slots 0x81 to 0x83).
    inline int32_t UAIGoalComponent_RegisterForGoalDetectionIndex = -1;
    inline int32_t UAIGoalComponent_EndPlayIndex = -1;
    // Core's name (Finder::ResolveEncounterDataManagerLive).
    inline int32_t AFortAIDirectorDataManager_InitializeDataManagerIndex = -1;
    // UFortBTService_ContextOverride::ApplyValueOverrides / RevertValueOverrides, which its OnBecomeRelevant and
    // OnCeaseRelevant forward to (slots 0x56 / 0x57 on 3.2 to 6.21).
    inline int32_t UFortBTService_ContextOverride_ApplyValueOverridesIndex = -1;
    inline int32_t UFortBTService_ContextOverride_RevertValueOverridesIndex = -1;
    inline int32_t UBTTaskNode_ExecuteTaskIndex = -1;
    inline int32_t UEnvQueryGenerator_GenerateItemsIndex = -1;
    // What a scoring UEnvQueryTest::RunTest calls (Finder::ResolveQueryTestLive). FEnvQueryItemIterator is
    // FEnvQueryInstance::ItemIterator.
    inline int32_t UEnvQueryTest_RunTestIndex = -1;
    inline void (*FAIDataProviderValue_BindData)(void* This, const UObject* Owner, int32_t RequestId) = nullptr;
    inline bool (*FAIDataProviderBoolValue_GetValue)(const void* This) = nullptr;
    inline float (*FAIDataProviderFloatValue_GetValue)(const void* This) = nullptr;
    inline void* (*UEnvQueryTest_GetItemLocation)(const void* This, void* Result, void* QueryInstance, int32_t ItemIndex) = nullptr;
    inline void* (*FEnvQueryItemIterator_Construct)(void* This, const void* QueryTest, void* QueryInstance) = nullptr;
    inline void (*FEnvQueryItemIterator_SetScoreBool)(void* This, int32_t TestPurpose, int32_t FilterType, bool bScore, bool bExpected) = nullptr;
    inline void (*FEnvQueryItemIterator_Increment)(void* This) = nullptr;
    inline ptrdiff_t FEnvQueryInstance_bFoundSingleResult = -1;
    inline ptrdiff_t FEnvQueryInstance_CurrentTestStartingItem = -1;
    // UFortInfluenceMap's (Finder::BuildInfluenceMapCall, 16.00 on).
    inline UObject* (*UFortInfluenceMap_GetCurrent)(UWorld* World) = nullptr;
    inline void (*UFortInfluenceMap_AddInfluenceSource)(void* This, const FVector& Position, const FString& SourceName, float Strength) = nullptr;
    inline void (*UFortInfluenceMap_UpdateInfluence)(void* This) = nullptr;
    // FEnvQueryInstance::PrepareContext(TSubclassOf<UEnvQueryContext>, TArray<FVector>&) (16.00 0x60BD4E8).
    inline bool (*FEnvQueryInstance_PrepareContext)(void* This, UClass* Context, TArray<FVector>& OutLocations) = nullptr;
    inline int32_t UEnvQueryContext_ProvideContextIndex = -1;
    // 6.21 (CL-4526925, 0x1068E10) adds bForceExecution, which it hands on to the slot activation ([vtable+0x680]); the
    // builds before it never read r9 there.
    inline void (*AFortQuickBars_SwapQuickBarFocus)(UObject* This, int32_t InQuickBar, int32_t SlotOverride, bool bForceExecution) = nullptr;
    inline int32_t (*AFortQuickBars_FocusSlot)(UObject* This, int32_t InQuickBar, int32_t Slot, bool bUpdatePreviousFocusedSlot) = nullptr;
    inline int32_t IFortSpottableActorInterface_CanBeSpottedByIndex = -1;
    // 12.50 [vtable+0x18], 21.40 +0x20: void (IFortMarkableActorInterface*, AFortPlayerController*, FFortWorldMarkerData*).
    inline int32_t IFortMarkableActorInterface_SetupMarkerForIndex = -1;
    inline void* (*UObject_GetInterfaceAddress)(UObject* This, UClass* InterfaceClass) = nullptr;
    inline UFortPickupInstigatorRegistryComponent* (*UFortPickupInstigatorRegistryComponent_Get)(const AActor* ActorContext) = nullptr;
    // AFortAthenaMutator_Ashton's FortGameStateAthena_CanInteractWithGameObject (8.50 slot 0xFC):
    // char (Mutator, bool* bOutResult, IFortInteractInterface* Interactable, AFortPlayerController* Controller); 2 answers.
    inline int32_t AFortAthenaMutator_Ashton_CanInteractWithGameObjectIndex = -1;
    inline int32_t AFortAthenaMutator_Ashton_OnPawnDeathBeforeRespawningIndex = -1;
    // UAbilitySystemComponent::UpdateTagMap's parts (inline in the engine), from Finder::ResolveAshtonTeamTagLive (8.50
    // 0x8E5330, +0x1080, slot 0xFC): bool UpdateTagCount(FGameplayTagCountContainer*, const FGameplayTag&, int32 CountDelta),
    // true when the tag came or went; then the component's virtual OnTagUpdated(const FGameplayTag&, bool TagExists).
    // 12.61 (0x744960) has UpdateTagCount inlined, so this is UpdateTagCount_Internal: it reads bDeferParentTagsOnRemove from r9 (its
    // callers pass false). 13.00 (0x9C9910) has no such parameter and clears r9 first, so passing it does nothing there.
    inline bool (*FGameplayTagCountContainer_UpdateTagCount)(void* This, const void* Tag, int32_t CountDelta, bool bDeferParentTagsOnRemove) = nullptr;
    inline ptrdiff_t UAbilitySystemComponent_GameplayTagCountContainer = -1;
    inline int32_t UAbilitySystemComponent_OnTagUpdatedIndex = -1;
    // AFortAthenaMutator's FortGameModeAthena_CheckWinConditionOnPlayerRemoval (21.40's name; 8.50/8.51 slot 0xD2,
    // Endgame's 0x105CBE0 on 8.51): char (Mutator, AFortPlayerControllerAthena*, APlayerState* Killer, int32 PlayersLeft
    // before the removal, APawn* Finisher, const UFortWeaponItemDefinition*, uint8 DeathCause); 2 answers. -1 where not found.
    inline int32_t AFortAthenaMutator_CheckWinConditionOnPlayerRemovalIndex = -1;
    // AFortAthenaMutator's FortGameModeAthena_ShouldRemoveFromAlivePlayers (21.40's name; asked by RemoveFromAlivePlayers
    // itself from 12.50 on, 12.61 slot 0x107): char (Mutator, bool& bShouldRemove); 2 answers. From the same finder;
    // -1 where RemoveFromAlivePlayers asks no such question (12.00 and older).
    inline int32_t AFortAthenaMutator_ShouldRemoveFromAlivePlayersIndex = -1;
    // From 12.50, where AFortGameStateAthena::OnServerPlaylistTimerLooped is stripped (Finder::ResolvePlaylistTimerLive):
    // AFortGameStateAthena::StartPlaylistInducedLastSafeZone, AFortGameModeAthena::CheckWinConditionScoringBased and
    // GrantVictoryToAllRemainingTeams, and AFortAthenaMutator's
    // FortGameStateAthena_OnMutatorControlledWinConditionTimeExpired (21.40's name): char (Mutator); 2 answers.
    inline void (*AFortGameStateAthena_StartPlaylistInducedLastSafeZone)(void* This) = nullptr;
    inline bool (*AFortGameModeAthena_CheckWinConditionScoringBased)(void* This, uint8_t WinCondition, bool bTimeExpired, int32_t GoalScore, bool bRankOnly) = nullptr;
    inline void (*AFortGameModeAthena_GrantVictoryToAllRemainingTeams)(void* This) = nullptr;
    inline int32_t AFortAthenaMutator_OnMutatorControlledWinConditionTimeExpiredIndex = -1;
    // AFortAthenaMutator's FortGameModeAthena_ShouldDeferPlayerTeamPlacementOnPawnDied (21.40's name; from 11.10, CL-9901083
    // slot 0xE1): char (Mutator, bool& bOutShouldDefer, AController*); 2 answers. -1 where not found.
    inline int32_t AFortAthenaMutator_ShouldDeferPlayerTeamPlacementOnPawnDiedIndex = -1;
    // AFortAthenaMutator's FortGameModeAthena_TryToApplyGameplayEffect (21.40's name; 15.10 slot 0x17A): char (Mutator,
    // AFortPlayerPawn*); 2 when it gave the effect. -1 where not found.
    inline int32_t AFortAthenaMutator_TryToApplyGameplayEffectIndex = -1;
    // AFortAthenaMutator's FortGameStateAthena_OnMutatorAdded (21.40's name, slot 0x140 there; CL-5046157 slot 0xDB): char
    // (Mutator, AFortGameStateAthena&). AFortAthenaMutator_GameDifficulty alone has a body (0xE00740). -1 where not found.
    inline int32_t AFortAthenaMutator_OnMutatorAddedIndex = -1;
    // AFortGameplayMutator's OnGameModeMutatorRegistered (21.40's name, slot 0xD8 there; 12.61 slot 0xC5): void (Mutator).
    // -1 where not found.
    inline int32_t AFortGameplayMutator_OnGameModeMutatorRegisteredIndex = -1;
    // AFortAthenaMutator's FortGameStateAthena_IsBlockingXP (21.40's name, slot 0x155 there; 12.61 slot 0x119): bool
    // (Mutator). AFortAthenaMutator_SpecialEvent alone has a body (12.61 0x1B0E670). -1 where not found.
    inline int32_t AFortAthenaMutator_IsBlockingXPIndex = -1;
    // AFortGameStateAthena::ShouldBlockBuilding (21.40's name; 15.00 slot 0xF4 0x20B2AF0): bool (const AActor* Context), the
    // answer of the mutators around Context (its volume's and the match's). -1 where not found.
    inline int32_t AFortGameStateAthena_ShouldBlockBuildingIndex = -1;
    // AFortPlayerController::ShouldDestroyBuildingsOnPlacement (21.40's name; 15.10 slot 0x372, Athena's 0x2180930): bool ().
    // Finder::ResolveShouldDestroyBuildingsOnPlacementLive. -1 where not found.
    inline int32_t AFortPlayerController_ShouldDestroyBuildingsOnPlacementIndex = -1;
    // AFortAthenaMutator's FortGameModeAthena_InitializeSafeZoneLocations (21.40's name; CL-9901083 slot 0xDC, CL-9728272
    // 0xDC): char (Mutator); 2 answers. And its BeginPlay (slot 0x61). -1 where not found.
    inline int32_t AFortAthenaMutator_InitializeSafeZoneLocationsIndex = -1;
    inline int32_t AFortAthenaMutator_BeginPlayIndex = -1;
    // UActorComponent's BeginPlay slot (13.00 0x64), as UQuestInteractableComponent::HookVTables finds it (11.40+).
    inline int32_t UActorComponent_BeginPlayIndex = -1;
    // The last slot UFortVisibilityComponent overrides only to call its Super (16.00 0x5B), as its HookVTables finds it.
    inline int32_t UActorComponent_OnUnregisterIndex = -1;
    // AActor's BeginPlay slot (13.00 0x65), as AFortAthenaVehicleSpawner::HookVTables finds it (9.40+).
    inline int32_t AActor_BeginPlayIndex = -1;
    // The game mode's safe zone locations made around a centre (CL-9901083 0x13042A0; the name is Core's): the map info's
    // own generation from the current SafeZonePhase on, with bAll every location at the centre itself; then
    // bSafeZoneLocationsInitialized. The storm mutators' calls pass true for the flag before bAll.
    inline void (*AFortGameModeAthena_CenterSafeZoneLocations)(AFortGameModeAthena* This, const FVector& Center, bool bKeepCenter, bool bAll) = nullptr;
    // The game's loop over the mutators of an actor's surroundings (FFortMutatorIterator, its name Core's): the step to a
    // context's mutators (CL-10082788 0x13939F0) and to one of them (0x1393B90), which leave Current null at the end.
    inline void (*FFortMutatorIterator_StartContext)(void* This, int32_t ContextIndex) = nullptr;
    inline void (*FFortMutatorIterator_Next)(void* This, int32_t MutatorIndex) = nullptr;
    // The loop's constructor (15.10 0x2133400, 14.00 0x1F70F10), which starts it. Null where the build has it inline.
    inline void (*FFortMutatorIterator_Constructor)(void* This, const void* Actor, void* GameState, bool bOnlyActive) = nullptr;
    // AFortAthenaMutator::ApplyContextActor (21.40's name; CL-10082788 slot 0xCE): void (Mutator, const AActor*). -1 where not found.
    inline int32_t AFortAthenaMutator_ApplyContextActorIndex = -1;
    // AFortAthenaMutator's FortGameStateAthena_AdjustResourcesEarned (21.40's name; CL-10082788 slot 0x151): char (Mutator,
    // APawn*, float&), in 9.00 char (Mutator, float&); 2 answers. -1 where not found.
    inline int32_t AFortAthenaMutator_AdjustResourcesEarnedIndex = -1;
    inline bool AFortAthenaMutator_AdjustResourcesEarnedTakesPawn = false;
    // AFortAthenaMutator's FortGameStateAthena_GetRespawnTimeOverride (21.40's name, slot 0x1DA; 12.40 0x169, 12.50 0x16C):
    // char (Mutator, const AController&, float& OutRespawnTime); 2 answers. -1 where not found.
    inline int32_t AFortAthenaMutator_GetRespawnTimeOverrideIndex = -1;
    inline int32_t IFortAIEncounterInfoOwnerInterface_GetEncounterInfoIndex = -1;
    inline void (*UFortQueryItemType_Goal_SetContextHelper)(void* ContextData, const FScriptArray& Goals) = nullptr;
    inline ptrdiff_t UNavigationSystem_NavBuildingLockFlags = -1;
    // From 6.20: UFortMovementComp_Character::ManagedTickIndex, the component's place in the list that ticks it
    // (AFortGameState::ManagedCharMovementComponents, or the AI mutator's DeimosMoveComponents), off the clear in
    // AFortGameState::RemoveManagedCharacterMovementComponent (Finder::ResolveManagedCharacterMovementLive).
    inline ptrdiff_t UFortMovementComp_Character_ManagedTickIndex = -1;
    // Where Build calls RebuildAll raw (6.00 0x2BC9AEE; 9.41 right after UpdateInvokers). Null where it is virtual
    // (UNavigationSystemV1_RebuildAllIndex below).
    inline void (*UNavigationSystem_RebuildAll)(UNavigationSystem* This, bool bIsLoadTime) = nullptr;
    inline void (*UNavigationSystem_ConditionalPopulateNavOctree)(UNavigationSystem* This) = nullptr;
    inline ptrdiff_t UNavigationSystem_bNavOctreeLock = -1;
    inline void (*UNavigationSystem_RequestRegistration)(UNavigationSystem* This, ANavigationData* NavData, bool bTriggerRegistrationProcessing) = nullptr;
    // UNavigationSystem::Build's two calls before RebuildAll (6.00 CL-4395664 0x2BC9AD7 "call [rax+308h]", 0x2BC9AE3 "call
    // [rax+2B0h]"): SpawnMissingNavigationData's slot, and ProcessRegistrationCandidates' slot (virtual from 4.2) or, on
    // older builds, the function itself.
    inline int32_t UNavigationSystem_SpawnMissingNavigationDataIndex = -1;
    inline int32_t UNavigationSystem_ProcessRegistrationCandidatesIndex = -1;
    inline void (*UNavigationSystem_ProcessRegistrationCandidates)(UNavigationSystem* This) = nullptr;
    // Where Build calls UpdateInvokers directly and RebuildAll virtually (13.00 0x4E6969A "call 0x4E8CF80", 0x4E696A7 "call
    // [rax+3C0h]"; 10.40 to 12.61 too), UNavigationSystemV1::RebuildAll's slot, void (This, bool bIsLoadTime), from Build's
    // shape or the name it logs. Before 9169b357 and this, Core's RebuildAll called UpdateInvokers there. -1 where not found.
    inline int32_t UNavigationSystemV1_RebuildAllIndex = -1;
    // The navigation data slots those two call: ANavigationData::RebuildAll (13.00 0xD3), ARecastNavMesh::UpdateActiveTiles
    // (0xF4), and the one UpdateActiveTiles hands the tiles that left the invokers to (0xF5). -1 where not found.
    inline int32_t ANavigationData_RebuildAllIndex = -1;
    // ANavigationData::CancelBuild, two slots on (RebuildAll, EnsureBuildCompletion, CancelBuild): it hands the call to its
    // generator, whose own virtuals keep that order (13.00 0x4E6B020: `mov rcx, [rcx+2E0h]; test rcx, rcx; jz; mov rax, [rcx];
    // jmp [rax+18h]`). The generator forgets its pending tiles and discards the running ones (13.00 0x4E99F40).
    inline int32_t ANavigationData_CancelBuildIndex = -1;
    inline int32_t ARecastNavMesh_UpdateActiveTilesIndex = -1;
    inline int32_t ARecastNavMesh_RemoveTilesIndex = -1;
    // static UNavigationSystem::InitializeForWorld(UWorld*, FNavigationSystemRunMode): makes the world's navigation system
    // (CreateNavigationSystem) when it has none and its settings enable navigation, then runs its OnWorldInitDone.
    inline void (*UNavigationSystem_InitializeForWorld)(UWorld* World, uint8_t Mode) = nullptr;
    // 4.2 (UE 4.20's NavigationSystem module): FNavigationSystem::AddNavigationSystemToWorld(UWorld&, RunMode,
    // bInitializeForWorld) (4.2 0x1E9D8F0) in its place. When the world has no navigation system it makes one from the
    // world settings' NavigationSystemConfig (UNavigationSystemConfig::CreateAndConfigureNavigationSystem, then
    // UWorld::SetNavigationSystem), then runs the system's InitializeForWorld(World, Mode).
    inline void (*FNavigationSystem_AddNavigationSystemToWorld)(UWorld& WorldOwner, uint8_t RunMode, bool bInitializeForWorld) = nullptr;
    // From 6.00 it takes the config third, AddNavigationSystemToWorld(UWorld&, RunMode, UNavigationSystemConfig*
    // NavigationSystemConfig, bInitializeForWorld) (6.00 0x232AFD0): a null config is the world settings'
    // NavigationSystemConfigOverride, else their NavigationSystemConfig. The pointer above is then this one.
    inline bool FNavigationSystem_AddNavigationSystemToWorldTakesConfig = false;
    // Battle Royale's navmesh tile cache (UAthenaNavSystem), from FRecastNavMeshGenerator::AddGeneratedTiles: Detour's
    // dtNavMesh::addTile (dtStatus, 64-bit tile refs), ARecastNavMesh's RecastNavMeshImpl, FPImplRecastNavMesh's
    // DetourNavMesh and the generator's DestNavMesh, ActiveTiles and NumActiveTiles.
    inline uint32_t (*dtNavMesh_addTile)(void* This, uint8_t* Data, int32_t DataSize, int32_t Flags, uint64_t LastRef, uint64_t* Result) = nullptr;
    inline ptrdiff_t ARecastNavMesh_RecastNavMeshImpl = -1;
    inline ptrdiff_t FPImplRecastNavMesh_DetourNavMesh = -1;
    inline ptrdiff_t FRecastNavMeshGenerator_DestNavMesh = -1;
    inline ptrdiff_t FRecastNavMeshGenerator_ActiveTiles = -1;
    inline ptrdiff_t FRecastNavMeshGenerator_NumActiveTiles = -1;
    // The size of a PendingDirtyTiles element; -1 where it isn't read.
    inline int32_t FRecastNavMeshGenerator_PendingTileSize = -1;
    // The three above and these two also from Finder::ResolveRecastNavMeshTilesLive: ANavigationData's generator, and
    // dtMeshTile::next (13.00's struct is 8 bytes shorter: +96).
    inline ptrdiff_t ANavigationData_NavDataGenerator = -1;
    inline ptrdiff_t dtMeshTile_next = 104;
    // MinCellZ is 5.0+'s seventh argument (the grid's bottom Z in cells); the six-argument 1.1-4.5 function never reads it.
    inline void (*UBuildingStructuralSupportSystem_InitializeGrid)(UBuildingStructuralSupportSystem* This, const FVector* GridCenter, int32_t TileCells, int32_t TilesX, int32_t TilesY, int32_t CellsZ, int32_t MinCellZ) = nullptr;
    inline ptrdiff_t UBuildingStructuralSupportSystem_GridSize = -1;
    inline ptrdiff_t UBuildingStructuralSupportSystem_GridOrigin = -1;
    // Before 3.5: K2_GetGridBoxFromWorldLoc's unreflected native (1.8.2 CL-3741772 0x4CAFE0, 3.1 0xAB0120); from 3.5 the
    // reflected function is called. Finder::BuildingStructuralSupportSystemGetGridBoxFromWorldLoc.
    inline FBox* (*UBuildingStructuralSupportSystem_K2_GetGridBoxFromWorldLoc)(const UBuildingStructuralSupportSystem* This, FBox* Result, const FVector* WorldLocation) = nullptr;
    inline ptrdiff_t AFortNavigationGraph_Cells = -1;
    inline ptrdiff_t AFortNavigationGraph_BlockLinks = -1;
    inline ptrdiff_t AFortNavigationGraph_DirtyBlocks = -1;
    inline ptrdiff_t AFortNavigationGraph_Flags = -1;
    inline ptrdiff_t AFortNavigationGraph_PathSearch = -1;
    inline void (*AFortNavigationGraph_UpdateDirtyBlocks)(AFortNavigationGraph* This) = nullptr;
    // The game's own AFortNavigationGraph::OnWorldInitialized where the build keeps its body (12.10 CL-11883027
    // 0x1623B70, 10.40 0x1039480); UFortNavSystem::PrepareBoundsAndUnlock calls it. Null where it is stripped (1.7.2).
    inline void (*AFortNavigationGraph_OnWorldInitialized)(AFortNavigationGraph* This) = nullptr;
    inline int32_t (*FNavGraphCells_GetCellIndex)(FNavGraphCells* This, const int32_t* Coords) = nullptr;
    inline void* (*FNavGraphPathSearch_Construct)(void* This, AFortNavigationGraph* Graph) = nullptr;
    // The game's terrain loader, which AFortNavigationGraph::OnWorldInitialized calls (6.02 CL-4461277 0xAD4620 from
    // 0xAD84C0): every loaded level's AFortWorldSettings::WorldCells into the graph's cells. Null where it isn't found.
    inline void (*AFortNavigationGraph_LoadTerrainCells)(UWorld* World, UBuildingStructuralSupportSystem* SupportSystem, AFortNavigationGraph* Graph) = nullptr;
    inline ptrdiff_t UFortMcpProfileWorld_Inventory = -1;
    inline ptrdiff_t UFortMcpProfileWorld_bIsInventoryInitialized = -1;
    // AFortPlayerController slots BindToPlayerController hands a rejoining player's existing inventory to (-1 when the
    // bind has no such branch).
    inline int32_t AFortPlayerController_ReconnectWorldInventoryIndex = -1;
    inline int32_t AFortPlayerController_ReconnectOutpostInventoryIndex = -1;
    inline int32_t AFortGameModeZone_OnZoneEndIndex = -1;
    inline int32_t AFortMissionManager_OnMissionStatusChangeIndex = -1;
    inline int32_t AFortGameStateZone_SetGameplayStateIndex = -1;
    inline void (*UFortQuestManager_SendStatEvent)(UFortQuestManager* This, uint8_t Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count, bool bFlush) = nullptr;
    // SendStatEventWithTags(This, the custom stat name (16 bytes, empty for a typed event), Type, ..., Count, bFlush), and its
    // flush, which takes the completion delegate by value (0x38 bytes, all zero: unbound) and destroys it.
    inline void (*UFortQuestManager_SendStatEventWithTags)(UFortQuestManager* This, const void* CustomStatName, uint8_t Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count, bool bFlush) = nullptr;
    inline void (*UFortQuestManager_FlushStatEvents)(UFortQuestManager* This, void* OnComplete) = nullptr;
    // Builds that strip SendStatEventWithTags and SaveStatEvents (1.10): SendCustomStatEvent(This, the stat's
    // FDataTableRowHandle, Count, bForceFlush), which only validates the stat, and the calls the game makes to the shared
    // empty function in place of the typed wrapper (Finder::StrippedQuestStatEventCalls). Core sends the events itself.
    inline void (*UFortQuestManager_SendCustomStatEvent)(UFortQuestManager* This, const void* ObjectiveStat, int32_t Count, bool bForceFlush) = nullptr;
    inline bool UFortQuestManager_bStatEventsStripped = false;
    // 15.20 on: sends the updates HandleQuestUpdated queued to the controller's client and empties the queue
    // (Finder::ResolveUpdateQuestDisplayLive). Null where HandleQuestUpdated sends each itself.
    inline void (*UFortQuestManager_UpdateQuestDisplay)(UFortQuestManager* This, AFortPlayerControllerAthena* PlayerController) = nullptr;
    // 15.00: whether the controller's visits count now (0x214C340: not a spectator, and its pawn not in the bus or on the way
    // down from it), as ProcessTagDeltaForController asks before it sends Visit (Finder::StrippedPoiVisitCall). Core's name.
    inline bool (*AFortPoiManager_CanControllerVisitPOI)(AFortPlayerController* Controller) = nullptr;
    // 12.00 on: the quest managers' shared copy of the XP event table and the function that makes it for a world
    // (Finder::ResolveQuestXPEventTable). Core's names: unnamed in the builds.
    inline bool (*UFortQuestManager_InitializeXPEventTable)(UWorld* World) = nullptr;
    inline UDataTable** UFortQuestManager_XPEventTable = nullptr;
    // 6.00 to 10.20: sends a Damage event for each entry of the controller's pawn's recorded damage and empties it
    // (9.00 0x17B45E0; Finder::ResolveFlushDamageDoneLive).
    inline void (*AFortPlayerController_FlushDamageDone)(AFortPlayerController* This) = nullptr;
    // 7.40 on: UFortQuestManager's unreflected per-stat-event quest lists (TArray, Max_None of them, indexed by
    // EFortQuestObjectiveStatEvent), whose Num the listener check reads (Finder::ResolveQuestStatEventListenersLive).
    inline ptrdiff_t UFortQuestManager_StatEventQuestsOffset = -1;
    inline void (*UFortQuestManager_SendEndPrimaryMission)(UFortQuestManager* This, const FString& MatchmakingSessionId, const FString& MissionName, const FString& MissionStatus, FScriptArray& EarnedBadges, int32_t NumMissionPoints, bool bCriticalMatchBonus) = nullptr;
    inline void* (*UGameInstance_GetGameSessionId)(UGameInstance* This, void* Result) = nullptr;
    inline FString* (*UEnum_GetEnumName)(const UObject* This, FString* Result, int32_t Index) = nullptr;
    inline void (*AFortGameMode_SetBadgeScores)(AFortGameMode* This) = nullptr;
    inline int32_t AFortGameMode_SendEarnScoreIndex = -1;
    // 5.21's SendEarnScore (slot 0x140, 0xE07650) is these two steps: the players' scores (0xDF6220, an out
    // TArray<FAccountIdAndScore>) and the score grant (slot 0x13A, 0xE0E460: PlayersAndScores, bIsFinal). Its EarnScore
    // send is gone, as EndMatch carries each player's score.
    // 11.10 (CL-9901083 0x1708880) also takes what each score category is multiplied by (stats 29, 31 and 30, by the leecher
    // multipliers of AFortMission that go with them); SendEarnScore (0x1712B30) passes 1 for each. Older builds read only two.
    inline void (*AFortGameMode_GetPlayersAndScores)(AFortGameMode* This, FScriptArray* OutPlayersAndScores, float CombatScoreMultiplier, float BuildingScoreMultiplier, float UtilityScoreMultiplier) = nullptr;
    // 13.20 (0x2368930) takes them in a struct by reference (r8) instead: FPlayerScoreSettings in FortGameMode.cpp.
    inline bool AFortGameMode_bGetPlayersAndScoresTakesSettings = false;
    // 16.00 on: its players' entries are stripped, it only moves each player's old total score up.
    inline bool AFortGameMode_bGetPlayersAndScoresReturnsNone = false;
    inline int32_t AFortGameMode_GrantScoreRewardIndex = -1;
    inline void* (*AFortGameMode_MakeEarnScoreContext)(void* Result, void* Players) = nullptr;
    inline void (*TArray_FAccountIdAndScore_ResizeGrow)(FScriptArray* Array, int32_t OldNum) = nullptr;
    inline int32_t AFortPlayerState_GetStatIndex = -1;
    inline void (*AFortGameMode_SendStayWithParty)(AFortGameMode* This) = nullptr;
    inline int32_t AGameMode_ReturnToMainMenuHostIndex = -1;
    inline void* (*FDelegateBase_Allocate)(void* Delegate, int32_t Size) = nullptr;
    inline uint64_t (*FDelegateHandle_GenerateNewID)() = nullptr;
    // UE_DelegateHandle's counter, from 16.00, where GenerateNewID is inlined.
    inline volatile int64_t* GNextDelegateHandleID = nullptr;
    inline void* McpRequestDelegateInstanceVTable = nullptr;
    inline ptrdiff_t FBaseUrlContext_Delegate = -1;
    inline ptrdiff_t FBaseUrlContext_UrlConfigName = -1;
    inline ptrdiff_t FBaseUrlContext_ContextCredentials = -1;
    // 4.2: the context's delegate is a heap FDelegateBase (Data, DelegateSize), whose Allocate the build inlines.
    inline bool FBaseUrlContext_bHeapDelegate = false;
    inline void* (*FDateTime_UtcNow)(int64_t* Result) = nullptr;
    inline bool (*AFortPlayerControllerOutpost_GetFabricatorProgress)(AFortPlayerController* This, int64_t* DisintegrationStartTime, int32_t* QuantumGooCompleted, int32_t* QuantumGooIncoming) = nullptr;
    // Intact game code (12.61 0xFFFF80099AF839E0, 12.00 0xFFFF8008908BACF0, 21.40 0x14A024C00: expeditions, then the hero
    // reload for some item types; 21.40 adds the profile revision). Called only through the delegate below.
    inline void (*UFortRegisteredPlayerInfo_OnAccountInventoryChanged)(UFortRegisteredPlayerInfo* This, const void* ItemChangeFlags, int64_t ProfileRevision) = nullptr;
    // The account profile's native multicast delegate the player info binds OnAccountInventoryChanged to as it creates the
    // profile (Finder::ResolveAccountInventoryChangedLive): 12.61 +0xE8 (binder 0xFFFF80099AF892E0), 12.00 +0xF8 (binder
    // 0xFFFF8008908C07C0), UMcpProfile's changed items' delegate there. -1 where the binding wasn't decoded.
    inline ptrdiff_t UFortRegisteredPlayerInfo_AccountInventoryChangedDelegate = -1;
    // The player info's member that binding loads the profile from (12.61 and 12.00 +0xE8, AccountProfile).
    inline ptrdiff_t UFortRegisteredPlayerInfo_AccountInventoryChangedProfile = -1;
    inline int32_t AFortPlayerPawn_ResetGameplayAttributesIndex = -1;
    inline int32_t AFortGameMode_RedirectLootTierGroupIndex = -1;
    // From 1.11 (Finder::ResolvePlaylistDataTablesLive).
    inline void (*AFortGameModeAthena_ApplyPlaylistDataTables)(AFortGameModeAthena* This) = nullptr;
    // 16.30 on it is AFortGameStateAthena's, and takes that.
    inline bool bApplyPlaylistDataTablesOnGameState = false;
    // Found with it. Returns Result, which it constructs.
    inline TArray<FString>* (*UCurveTable_CreateTableFromOtherTable)(UCurveTable* This, TArray<FString>* Result, const UCurveTable* InTable) = nullptr;
    // Found with it, UDataTable's of the same text.
    inline TArray<FString>* (*UDataTable_CreateTableFromOtherTable)(UDataTable* This, TArray<FString>* Result, const UDataTable* InTable) = nullptr;
    // Found with it, by the only use of its text namespace (7.40 to 15.10).
    inline void (*UCompositeCurveTable_UpdateCachedRowMap)(UCompositeCurveTable* This, bool bWarnOnInvalidChildren) = nullptr;
    // From 3.0 (Finder::ResolvePoiVolumeLive): the two calls that make a POI volume's body in
    // AFortPoiVolume::PostInitializeComponents (3.0 0x9FDF20): FInitBodySpawnParams' constructor (0x21F5570) and
    // FBodyInstance::InitBody (0x2206250).
    inline void* (*FInitBodySpawnParams_Construct)(void* This, const void* PrimComp) = nullptr;
    inline void (*FBodyInstance_InitBody)(void* This, void* Setup, const FTransform& Transform, void* PrimComp, void* InRBScene, const void* SpawnParams) = nullptr;
    // From 3.3 (Finder::ResolveSupplyDropSpawnLive): AFortAthenaMapInfo::PickSupplyDropLocation (3.3 0x9F8E80) and
    // SpawnSupplyDropAtLocation (0xA03800), which the Supply Llamas are placed with. From 3.6 SpawnSupplyDropAtLocation
    // also takes the heights its ground trace runs between (3.6 0xA08A90, 4.2 0xA28200: TraceStartZ, TraceEndZ, passed on
    // to AFortAthenaSupplyDrop::FindGroundLocationAt); before, FindGroundLocationAt read them from the map info. The two
    // extra arguments are ignored by the older four-argument function.
    // Chapter 2's PickSupplyDropLocation (11.21 0x1349650, 12.00 0x1773AA0, 13.00 0x1CE80D0; not 10.40's 0x1177CE0) also takes whether to
    // pick again over a water body and the heights of its trace for one, on the stack. The older one ignores them.
    inline FVector* (*AFortAthenaMapInfo_PickSupplyDropLocation)(AFortAthenaMapInfo* This, FVector* Result, const FVector& Center, float Radius, bool bAvoidWater, float TraceStartZ, float TraceEndZ) = nullptr;
    inline AFortAthenaSupplyDrop* (*AFortAthenaMapInfo_SpawnSupplyDropAtLocation)(AFortAthenaMapInfo* This, const FVector& Location, const FRotator& Rotation, UClass* SupplyDropClass, float TraceStartZ, float TraceEndZ) = nullptr;
    inline bool AFortAthenaMapInfo_SpawnSupplyDropAtLocationTakesHeights = false;
    // 4.2 (Finder::ResolveFlightPathLive): AFortAthenaMapInfo::IsMapInfoValidForAircraft (4.2 0xA19370) and
    // InitializeFlightPath(GameState) (0xA17EB0; 21.40's names), the aircraft paths' build, which 4.2 runs only from
    // AFortGameModeAthena::OnPlaylistDataLoaded (0xA1BE40). Null on 3.5 to 4.1, whose StartAircraftPhase builds them too.
    inline bool (*AFortAthenaMapInfo_IsMapInfoValidForAircraft)(AFortAthenaMapInfo* This) = nullptr;
    inline void (*AFortAthenaMapInfo_InitializeFlightPath)(AFortAthenaMapInfo* This, AFortGameStateAthena* GameState) = nullptr;
    // The same from 9.41 (Finder::ResolveFlightPathWithCenterLive; 9.41 0x110DF00, CL-9901083 0x12AAD60) with the
    // parameters OnPlaylistDataLoaded and the mutators that redo the paths pass: false, 0, 0 and 360 (names are Core's).
    inline void (*AFortAthenaMapInfo_InitializeFlightPathWithCenter)(AFortAthenaMapInfo* This, AFortGameStateAthena* GameState, bool bUseFirstCircle, float AngleMin, float Deviation, float AngleMax) = nullptr;
    // 3.5 to 4.5 (Finder::ResolveSetCurrentPlaylistIdLive): AFortGameStateAthena::SetCurrentPlaylistId (4.1 0xA6DD20,
    // 4.2 0xA592E0, 4.5 0xA7FF10), which gives the game state the game mode's playlist and loads its assets
    // (OnPlaylistDataLoaded follows). 4.1's AFortGameModeAthena::InitGameState (0xA2B880) calls it at the world's start;
    // 4.2 only from OnGivenMatchAssignment (0xA1B5F0). Null from 5.0, which inlines it there.
    inline void (*AFortGameStateAthena_SetCurrentPlaylistId)(AFortGameStateAthena* This, int32_t PlaylistId) = nullptr;
    // Finder::ResolveMatchAssignmentLive. AFortGameMode::OnGivenMatchAssignment(bSuccess, MatchOptions) (5.21 0xE0F360,
    // 5.30 0xE31710): the match options' custom key and playtest name; the matchmaking service's assignment reaches the
    // game mode through it (a delegate on its vtable slot). MatchOptions: the assignment's TMap<FString, FString> of
    // match.option.* values. AFortGameMode::SetCurrentPlaylistName (5.30 0xE40340): the game mode's CurrentPlaylistName
    // and CurrentPlaylistId from its playlist manager's playlist of that name. AFortGameState::
    // StartStreamingAdditionalPlaylistLevel (21.40's name; 5.21 0xE1FE60, 5.30 0xE42750): streams one of the playlist's
    // AdditionalLevels in. 12.00 (0x1C8FE20) takes a third argument, bIsServerOnly, kept in its pending entry and then in
    // AdditionalPlaylistLevelsStreamed (FAdditionalLevelStreamed), whose clients' OnRep (0x1C82EE0) skips server-only
    // levels; earlier builds ignore it.
    inline void (*AFortGameMode_OnGivenMatchAssignment)(AFortGameMode* This, bool bSuccess, const void* MatchOptions) = nullptr;
    inline int32_t AFortGameMode_OnGivenMatchAssignmentIndex = -1;
    inline void (*AFortGameMode_SetCurrentPlaylistName)(AFortGameMode* This, FName PlaylistName) = nullptr;
    inline void (*AFortGameState_StartStreamingAdditionalPlaylistLevel)(AFortGameState* This, FName LevelName, bool bIsServerOnly) = nullptr;
    // From 6.01 (Finder::ResolveMatchAssignmentLive): AFortGameState::MatchOptions (21.40's name; unreflected, 6.01
    // +0x5F0), the TMap<FString, FString> AFortGameMode::OnGivenMatchAssignment leaves the assignment's match options in,
    // with the party's custom match options as pairs of their own (0xE4C2A0 splits match.option.customMatchOptions).
    // -1 where the game mode gives the game state none.
    inline ptrdiff_t AFortGameState_MatchOptions = -1;
    // From 6.01 (Finder::ResolveShouldDropItemLive): AFortPlayerController's virtual that says whether an item drops,
    // given what it would otherwise do (slot 0x31D; AFortPlayerControllerAthena's, 0xC26970, asks the game state's
    // mutators). -1 where the build has none.
    inline int32_t AFortPlayerController_ShouldDropItemIndex = -1;
    inline bool AFortPlayerController_ShouldDropItemHasOutParams = false;
    // Where Finder::ResolveOnPostEarnedKillLive finds it (6.31): the slot of AFortAthenaMutator's
    // FortGameStateAthena_OnPostEarnedKill (21.40's name; 6.31 CL-4573279 slot 0xD4, the empty function in AFortAthenaMutator,
    // AFortAthenaMutator_TDM's 0xD3C1B0), which 6.31 calls with the killer's controller. The game state's mutators hear
    // of a kill through it, and Team Rumble's scores it. Nothing in the client build calls it; the server's call was
    // stripped with its kill handling. -1 where not found.
    inline int32_t AFortAthenaMutator_OnPostEarnedKillIndex = -1;
    // With it: whether it takes the killer's pawn (11.01, 11.10) or player state (21.40) in place of the controller.
    inline bool AFortAthenaMutator_OnPostEarnedKillTakesPawn = false;
    inline bool AFortAthenaMutator_OnPostEarnedKillTakesPlayerState = false;
    // With it, from 12.21 CL-12353830 (where the override calls it): AFortAthenaMutator_TDM's UpdateTeamScore(int32, uint8)
    // (21.40's name; slot 0x190), which adds to the team's CurrentTeamScore, copies it to MutatorGenericInt_0/_1 and, in
    // Spy Games' AFortAthenaMutator_SpyRumble, unlocks the team's next perk. -1 where the override keeps the score itself.
    inline int32_t AFortAthenaMutator_TDM_UpdateTeamScoreIndex = -1;
    // Where Finder::ResolveShouldOverrideLightingLive finds it (9.30+): the slot of AFortAthenaMutator_TODOverride's
    // FortGameStateAthena_ShouldOverrideLighting (21.40's name; 9.30 0x119, 10.40 0x11D). -1 where not found.
    inline int32_t AFortAthenaMutator_ShouldOverrideLightingIndex = -1;
    // With it, where AFortAthenaMutator_TODOverride overrides the slot before: FortGameStateAthena_ShouldOverrideTimeOfDay's
    // (21.40's name; 11.30 0x128). -1 where not found.
    inline int32_t AFortAthenaMutator_ShouldOverrideTimeOfDayIndex = -1;
    // With it: AFortTeamInfoAthena's CurrentTeamScore (21.40's name; unreflected, 6.31 +0x428), the team's score that the
    // TDM mutator adds its kills to and the game mode's Tick ranks the teams by. -1 where not found.
    inline ptrdiff_t AFortTeamInfoAthena_CurrentTeamScore = -1;
    // AFortTeamInfoAthena::bTeamIsDead (21.40's name; unreflected, 12.00 CL-11556442 +0x37C): Finder::ResolveTeamIsDeadLive.
    inline ptrdiff_t AFortTeamInfoAthena_bTeamIsDead = -1;
    // From 5.41 (Finder::ResolveIsRespawningAllowedLive): the slot of AFortGameModeAthena's own IsRespawningAllowed
    // (6.01 0xBCF370, 6.02 0xBD08A0, both slot 0x135), which the pawn's death asks before it has the player respawn.
    // 6.00 (0xFFFF80091AE35CC0) and 5.41 (0xBF1BF0) have it in the same slot, found by its storm rule's reads. -1 where
    // it isn't found: the builds before 5.41, and 6.30 on (the game state's own UFunction).
    inline int32_t AFortGameModeAthena_IsRespawningAllowedIndex = -1;
    // AFortAthenaAIBotController::RespawnAfterDeathTimerHandle (21.40's name; unreflected, 11.31 +0x778, 12.00 +0x818,
    // 12.61 +0x860): Finder::ResolveBotRespawnAfterDeathTimerLive. Set while the build brings the dead bot back.
    inline ptrdiff_t AFortAthenaAIBotController_RespawnAfterDeathTimerHandle = -1;
    // The byte whose lowest bit is AFortAthenaAIBotController::bCanBeRespawnedOnDeath from 15.10, where it is no reflected
    // member (15.10 +0x448, 15.20, 15.30 and 15.50 +0x478): found with the handle above.
    inline ptrdiff_t AFortAthenaAIBotController_bCanBeRespawnedOnDeath = -1;
    // Where Finder::ResolveDBNOEnabledLive finds it (6.31 0xC9B300): the game mode's DBNO check for a player, which the
    // player pawn's knock asks (AFortPlayerPawnAthena 0xD1C4A0) before it downs one. The game mode's mutators first, then
    // the playlist's DBNOType: no knock for NotWhenRespawning while the player would respawn (the game mode's
    // IsRespawningAllowed, slot 0x137), nor for Off. bDBNOEnabled without a game state.
    inline bool (*AFortGameModeAthena_GetDBNOEnabled)(AFortGameModeAthena* This, AFortPlayerState* PlayerState, AFortGameStateAthena* GameState) = nullptr;
    // From 5.21 (Finder::ResolveLootDataTablesLive): the slots of AFortGameMode::GetLootTierDataTables and
    // GetLootPackageDataTables (21.40's names; 6.02 slots 0x132 and 0x133), the loot tables every roll reads. The game
    // mode's own (6.02 0xE43050, 0xE43030) are the game data's LootTierDataTables and LootPackageDataTables;
    // AFortGameModeAthena's (6.02 0xBCB900, 0xBCB830) are the game state's playlist's LootTierData and LootPackages,
    // else its Super's. -1 where they aren't found: before 5.21 ApplyPlaylistDataTables copies the playlist's rows into
    // the default tables instead.
    inline int32_t AFortGameMode_GetLootTierDataTablesIndex = -1;
    inline int32_t AFortGameMode_GetLootPackageDataTablesIndex = -1;
    // Finder::ResolvePersistentGameplayEffectsLive. AFortGameStateZone::OnAbilitySystemInterfaceReadyForPersistentGameplayEffects
    // (21.40's name; 4.2 0xC3D5E0, 5.21 0xE5FC60, 5.41 0xE81110, 6.00 0xEC4B30): every active gameplay modifier's
    // persistent effects and ability sets (the playlist's ModifierList, a Save the World zone's modifiers) on an actor
    // whose ability system is ready, from the game state's global environment ability actor. Null where the build has no
    // stat name to find it by (1.x).
    inline void (*AFortGameStateZone_OnAbilitySystemInterfaceReadyForPersistentGameplayEffects)(AFortGameStateZone* This, IAbilitySystemInterface* AbilitySystemInterface) = nullptr;
    // Finder::ResolveApplyGameplayModifierLive. FActiveGameplayModifier::ApplyModifierToAbilitySystemInterface (5.0 0xDE85B0,
    // 5.41 0xE6AC60, 7.40 0x103A130, 11.10 0x17399C0): what that function does with each modifier. Source is the global
    // environment ability actor; with bSupportRuntimeModifierShutdown the modifier remembers what it gave, so
    // UnregisterGameplayModifier takes it back.
    inline void (*FActiveGameplayModifier_ApplyModifierToAbilitySystemInterface)(FActiveGameplayModifier* This, IAbilitySystemInterface* Source, IAbilitySystemInterface* Target, bool bSupportRuntimeModifierShutdown) = nullptr;
    inline int32_t AFortPlayerController_GetOrInitializeHeroIndex = -1;
    // Finder::ResolveAthenaLoadoutWithOverridesLive. AFortPlayerController::GetAthenaLoadoutWithOverridesInternal (12.50
    // 0x233B4A0, 21.40's name): the player's loadout from their athena profile with the game's overrides, which
    // GetOrInitializeHero (0x2341040) sets as the controller's cosmetic loadout. bForceRefresh has the profile rebuild its
    // loadout from the locker first; bOutValid is false while the profile isn't there.
    inline FFortAthenaLoadout* (*AFortPlayerController_GetAthenaLoadoutWithOverridesInternal)(AFortPlayerController* This, FFortAthenaLoadout* OutLoadout, bool bForceRefresh, bool* bOutValid) = nullptr;
    // Finder::ResolvePostPlaceDecoActorLive: AFortPlayerController::PostPlaceDecoActor (21.40's name; 1.7.2 slot 0x2A0, 15.10
    // 0x339), empty in the builds.
    inline int32_t AFortPlayerController_PostPlaceDecoActorIndex = -1;
    // From 7.40 (Finder::ResolveCreateBuildingAndSpawnDecoLive): the call in AFortDecoTool::ServerCreateBuildingAndSpawnDeco_
    // Implementation (7.40 0x15C20D0, 8.00 0x15F9AE5) that should create the floor or wall a trap is placed on, a call into
    // the shared return-zero stub. Null on builds without the RPC.
    inline uint8_t* AFortDecoTool_ServerCreateBuildingAndSpawnDeco_CreateBuildingCall = nullptr;
    // The same call in AFortDecoTool_ContextTrap's override (8.00 0x15F9D4E, 8.20 0x170117C), which the Chiller and Damage Trap use.
    inline uint8_t* AFortDecoTool_ContextTrap_ServerCreateBuildingAndSpawnDeco_CreateBuildingCall = nullptr;
    // 10.20 on: both calls pass three more bools after the world's time, from the trap item's Trap.* tags.
    inline bool AFortDecoTool_ServerCreateBuildingAndSpawnDeco_bCreateBuildingIgnoreFlags = false;
    // From 8.00 (Finder::ResolveOctopusTowhookLive): the Baller's grapple. The call in AFortOctopusTowhookAttachableProjectile::
    // OnRep_ReplicatedAttachedInfo (8.00 0x161C3BD, 8.20 CL-5625478 0x1723E7C) that hands the hit to the owning
    // AFortOctopusVehicle, a call into the shared empty function. UPrimitiveComponent::GetBodyInstance's slot and
    // FBodyInstance::GetUnrealWorldTransform (8.20 0x2BAC2F0, 8.00 0x2B06090), which FTowhookAttachState's world getter
    // (8.20 0xF57770, 8.00 0xE60900) places the attach point with.
    inline uint8_t* AFortOctopusTowhookAttachableProjectile_OnRep_ReplicatedAttachedInfo_SetTowhookAttachStateCall = nullptr;
    // 12.00 on (CL-11556442 0x242BB98: mov rdx, [rsp+0A0h]) the call passes the TWeakObjectPtr by value; up to 11.50
    // (CL-11265652 0x2208B4C: lea rdx, [rsp+0A8h]) by reference (#1032).
    inline bool AFortOctopusTowhookAttachableProjectile_OnRep_ReplicatedAttachedInfo_bComponentByValue = false;
    // 16.00 (CL 15685441, 0x4BF7080) inlined the empty function away; the call that asks the vehicle whether it may attach to
    // the component stays, its answer unused if it's yes.
    inline uint8_t* AFortOctopusTowhookAttachableProjectile_OnRep_ReplicatedAttachedInfo_CanAttachCall = nullptr;
    // 16.30's has neither: its Super call, which the attach follows.
    inline uint8_t* AFortOctopusTowhookAttachableProjectile_OnRep_ReplicatedAttachedInfo_SuperCall = nullptr;
    inline int32_t UPrimitiveComponent_GetBodyInstanceIndex = -1;
    inline FTransform* (*FBodyInstance_GetUnrealWorldTransform)(const void* This, FTransform* Result, bool bWithProjection, bool bForceGlobalPose) = nullptr;
    inline int32_t AFortGameMode_ScoreBuildingConstructionIndex = -1;
    // From 3.0 (Finder::ResolveGetPoiTagsForLive): AFortGameMode::GetPoiTagsFor, a pawn's location tags (slot 0x144 on
    // 3.6 and 4.0; AFortGameModeAthena's asks its POI manager, AFortGameModeZone's is the shared empty function).
    inline int32_t AFortGameMode_GetPoiTagsForIndex = -1;
    // The native helpers of the building RPCs 1.8.1 strips (Finder::ResolveBuildingRestorationLive).
    inline int32_t AFortGameMode_ScoreBuildingRepairIndex = -1;
    inline int32_t AFortGameMode_ScoreBuildingEditIndex = -1;
    inline int32_t AFortPlayerController_CanPerformActionIndex = -1;
    inline int32_t AFortPlayerController_HasPermissionToEditWorldIndex = -1;
    inline int32_t AFortPlayerController_CanAffordToPlaceBuildableClassIndex = -1;
    inline int32_t AFortPlayerController_CanAffordToRepairIndex = -1;
    inline int32_t AFortPlayerController_IsBuildingRestrictedIndex = -1;
    inline int32_t AFortPlayerController_HasRequiredBuildingLevelIndex = -1;
    inline int32_t AFortPlayerController_CanPlaceBuildableClassInStructuralGridIndex = -1;
    inline int32_t AFortPlayerController_PayBuildableClassPlacementCostIndex = -1;
    inline int32_t AFortPlayerController_PayBuildingRepairCostIndex = -1;
    inline int32_t ABuildingActor_DieIndex = -1;
    // ABuildingActor::GetStructuralGridWorldLocation (21.40 slot 343; 3.5.2 and 4.2 slot 281, 9.00 300, 12.10 308).
    // Finder::BuildingActorGetStructuralGridWorldLocationSlot.
    inline int32_t ABuildingActor_GetStructuralGridWorldLocationIndex = -1;
    // ABuildingActor::SpawnBuildingActor (21.40's name), what ReplaceBuildingActor spawns the new piece through: UWorld::SpawnActor
    // with the level of the Creative volume the piece stands in as OverrideLevel (15.10 0x237A770, 10.40 0x1381740). Null
    // before 10.30, whose ReplaceBuildingActor calls UWorld::SpawnActor. Takes FActorSpawnParameters in the build's layout.
    inline ABuildingActor* (*ABuildingActor_SpawnBuildingActor)(UWorld* World, UClass* Class, const FTransform* Transform, const FActorSpawnParameters* SpawnParameters) = nullptr;
    inline int32_t ABuildingActor_InitializeBuildingActorIndex = -1;
    inline int32_t ABuildingActor_PostInitializeSpawnedBuildingActorIndex = -1;
    inline int32_t ABuildingSMActor_SetMirroredIndex = -1;
    inline int32_t ABuildingSMActor_OnServerAttemptBuildingUpgradeIndex = -1;
    inline int32_t ABuildingSMActor_IsBeingPlayerEditedIndex = -1;
    inline int32_t ABuildingSMActor_ReplaceBuildingActorIndex = -1;
    inline int32_t ABuildingSMActor_CanBePlayerEditedIndex = -1;
    inline int32_t ABuildingSMActor_GetEditingPlayerIndex = -1;
    inline int32_t ABuildingSMActor_SetEditingPlayerIndex = -1;
    // 9.00 (CL-6337466): the intact code AFortCreativeMoveTool's restored server functions call (Finder::
    // ResolveCreativeMoveToolLive). Null or -1 where the build doesn't have that shape.
    inline uintptr_t AFortCreativeMoveTool_DetermineActorMoveMode = 0;
    inline uintptr_t AFortCreativeMoveTool_GetInteractionBehaviorForActor = 0;
    inline uintptr_t AFortCreativeMoveTool_IsOverlappingIdenticalActor = 0;
    inline uintptr_t FFortCreativeBudgetTracker_CanAddActors = 0;
    // 12.00 (CL-11556442 0x1C017B0): CanAddActors takes a 12-byte value before the actors and a pointer after them
    // (this, const <12 bytes>&, const TArray<AActor*>&, void*), and reads neither.
    inline bool bFortCreativeBudgetCanAddActorsTakesKey = false;
    // 16.20 (CL-15987165) cut the budget's checks and costs out (16.10's CanAddActors 0x474F678 had callers nothing called), with
    // Creative.Budget.Enabled and the asset cost's log: nothing limits what an island takes.
    inline bool bFortCreativeBudgetCutOut = false;
    // The global table of asset costs FFortCreativeBudgetTracker reads (TMap<FCreativeActorId, FCreativeAssetCost>).
    inline void* FortCreativeAssetCosts = nullptr;
    // 12.00+ (Finder::ResolveCreativeBudgetTrackingLive): what the restored FFortCreativeBudgetTracker::AddActorInternal and
    // RemoveActorInternal call. CostUsedByActors (12.21 CL-12353830 0x1CE8550, CanAddActors' call), the asset maps' FindId
    // (0x15E97C0) and Emplace (0x1CDCC60) (CostUsedByAssets' calls, 0x1CE8870), and the volume's check that an actor is one
    // the island saves (ILevelSaveSpawnable and CanBeSavedToCreativeVolume, STAT_Check_Actor_ShouldSave, 0x1B86160).
    inline uintptr_t FFortCreativeBudgetTracker_CostUsedByActors = 0;
    // 16.00 (CL 15685441) drops CostUsedByActors' (0x464C170) last two parameters, bRemoving and OutDependencies: no caller
    // that is left uses them. The dependencies come from its asset cost lookup (0x464DDB8): bool (const TSoftObjectPtr&
    // Asset, int32& OutCost, TArray<dependency>& OutDependencies, uint8 Category). 0 on older builds.
    inline uintptr_t FFortCreativeBudgetTracker_FindAssetCost = 0;
    inline uintptr_t FortCreativeAssetCountMap_FindId = 0;
    inline uintptr_t FortCreativeAssetCountMap_Emplace = 0;
    inline bool (*FortVolume_ShouldSaveActor)(const AActor* Actor) = nullptr;
    // 9.10 (CL-6573057, CL-6639283), UFortActorOptionsComponent::HookCallSites: the intact code the restored
    // SetPropertyOverrides/SetPropertyOverrideValues call. FPropertyOverrideData::SetPropertyOverrides(NewOptions,
    // bReplaceExisting: an override already set takes the new value)
    // (CL-6573057 0x14B1290) and UPlaylistUserOptionBase::GetOptionValueFromName (0x149ECA0).
    inline bool (*FPropertyOverrideData_SetPropertyOverrides)(void* This, const void* NewOptions, bool bReplaceExisting) = nullptr;
    inline void* (*UPlaylistUserOptionBase_GetOptionValueFromName)(const void* This, void* Result, const void* OptionName) = nullptr;
    // 10.10 (CL-7955722) has no body of GetOptionValueFromName left: the vtable offset of its GetOptionValueFromName_Internal
    // (0x258), which Core's UPlaylistUserOptionBase::GetOptionValueFromName calls as the game's did. -1 where the build's
    // own function is used.
    inline int32_t UPlaylistUserOptionBase_GetOptionValueFromNameOffset = -1;
    // 9.30 (CL-7095426), FPropertyOverrideData::HookCallSites: the intact code the restored FPropertyOverrideData writers
    // call. ApplyPropertyOverrideToObject (0x155D9F0), ApplyPropertyOverridesToTarget (0x155DDB0), FPropertyOverrideMk2::
    // ImportPropertyData's Impl (0x15764B0) and UPlaylistUserOptionBase::GetDefaultOptionValue_Internal's vtable offset
    // (0x258).
    inline void* (*FPropertyOverrideData_ApplyPropertyOverrideToObject)(void* This, void* Result, void* PropertyOverride, void* Target) = nullptr;
    inline bool (*FPropertyOverrideData_ApplyPropertyOverridesToTarget)(void* This) = nullptr;
    // SetBaseTarget (Core's name; 10.40 0x1661050: OverrideMode, BaseObject, MutableObject cleared, then a tail jump to
    // ApplyPropertyOverridesToTarget), the device options' BeginPlay's last call.
    inline bool (*FPropertyOverrideData_SetBaseTarget)(void* This, void* Target, uint8_t OverrideMode) = nullptr;
    inline bool (*FPropertyOverrideMk2_ImportPropertyData)(const void* PropertyData, void* Property, void* Target) = nullptr;
    inline int32_t UPlaylistUserOptionBase_GetDefaultOptionValueOffset = -1;
    // 15.00+: UFortAthenaAIRuntimeParametersComponent::GetOrCreateAIRuntimeParameters (15.21 0x2018E70; 21.40 0x153631C40).
    inline UObject* (*UFortAthenaAIRuntimeParametersComponent_GetOrCreateAIRuntimeParameters)(UActorComponent* This, UClass* const* InParametersClass, int32_t Level, uint8_t ExtractedLevelConflictBehavior, uint32_t* CRC) = nullptr;
    inline uintptr_t LevelSave_CreateTemplate = 0;
    inline uintptr_t LevelSave_ApplyTemplate = 0;
    // 12.00 (CL-11556442 0x1E231C0) puts the actor's saved GUID before the transform:
    // ApplyTemplateRecord(AActor*, FGuid, const FTransform&, const FActorTemplateRecord&, PreFinishSpawning's actor).
    inline bool bLevelSaveApplyTemplateTakesGuid = false;
    // FActorTemplateRecord's component record size: 0x40, 0x48 from 10.40 (CL-9380822), which appends its DataHash.
    inline int32_t LevelSave_ComponentRecordSize = 0x40;
    inline uintptr_t KismetSystemLibrary_ConfigureCollisionParams = 0;
    // 12.10 (CL-11883027) inlines ConfigureCollisionParams: FCollisionQueryParams(FName, const TStatId&, bool bTraceComplex,
    // const AActor* IgnoreActor) (0x3E4FF90) and FCollisionQueryParams::AddIgnoredActors(const TArray<AActor*>&) (0x3E52A30).
    inline uintptr_t FCollisionQueryParams_Constructor = 0;
    inline uintptr_t FCollisionQueryParams_AddIgnoredActors = 0;
    inline uintptr_t UWorld_LineTraceSingleByChannel = 0;
    inline uintptr_t UWorld_LineTraceMultiByChannel = 0;
    inline uintptr_t ABuildingSMActor_ApplySavedSupportStatus = 0;
    // 12.30+: the restore is a lambda's body, called with a capture whose +8 is the actor.
    inline bool bApplySavedSupportStatusTakesCapture = false;
    inline uintptr_t ABuildingSMActor_AddToStructuralGrid = 0;
    // void ABuildingSMActor::DelayedRetestSupportedByWorld() (12.21 0x1AED640).
    inline uintptr_t ABuildingSMActor_DelayedRetestSupportedByWorld = 0;
    // What the start of a move does to a building (9.00 0x11B7160: stops its build animation, among others).
    inline uintptr_t ABuildingSMActor_PrepareForMove = 0;
    // The static TMulticastDelegate<void(AActor*)> a building's move start and end broadcast (relevancy).
    inline void* BuildingActorRelevancyChanged = nullptr;
    // From 12.00 (0x19CD2C0) it takes a bool: with it a timer runs the function again while a player it can't move is still
    // inside (14.50 0x22F5C2F). The phone's own calls pass true (14.50 0x2E6A22E, 0x2E7AD52); older builds don't read it.
    inline int32_t ABuildingActor_ResolveCollisionTouchesIndex = -1;
    inline int32_t AActor_GetComponentsBoundingBoxIndex = -1;
    inline int32_t AActor_CalculateComponentsBoundingBoxInLocalSpaceIndex = -1;
    inline int32_t ABuildingSMActor_NeedsRepairIndex = -1;
    inline int32_t ABuildingSMActor_RepairBuildingIndex = -1;
    inline int32_t UCharacterMovementComponent_ServerMove_ImplementationIndex = -1;
    inline int32_t AFortPlayerPawn_EquipLastWeaponIndex = -1;
    inline int32_t AFortPawn_EquipDefaultWeaponIndex = -1;
    // UFortGameplayAbility::AbilityGrantedWeapon (21.40: the TWeakObjectPtr<AFortWeapon> after AbilityGrantedWeaponItem),
    // where the build's EndAbility cleanup reads it to give the ability's weapon its lifespan (7.00 0x9ED226, 7.10
    // 0x9FEC16: lea rsi, [rdi+8F0h] ... SetLifeSpan(3.0)); -1 where the cleanup has no such step.
    inline ptrdiff_t UFortGameplayAbility_AbilityGrantedWeapon = -1;
    // UFortGameplayAbility::GetActivatingPawn, the C++ function its exec thunk calls (6.31 0xA88B20, 7.00 0x9EDB60, 7.10
    // 0x9FF550, 7.20 0xAD6CD0: Cast<AFortPawn>(CurrentActorInfo->AvatarActor)). Called directly, not through ProcessEvent,
    // which rejects an ability that its EndAbility has already marked pending kill; null where the thunk doesn't call it.
    inline AFortPawn* (*UFortGameplayAbility_GetActivatingPawn)(const UGameplayAbility* This) = nullptr;
    // The game code a DBNO revive runs (1.8 AFortPlayerPawn::ServerReviveFromDBNO_Implementation, 0x7FF160), for the
    // builds that strip that implementation (1.8.1): Finder::ResolveDBNOReviveLive.
    inline int32_t AFortPlayerPawn_CanReviveFromDBNOIndex = -1;
    inline int32_t AFortPawn_StopNativeActionIndex = -1;
    inline void (*UAbilitySystemComponent_CancelAbilities)(UAbilitySystemComponent* This, const FGameplayTagContainer* WithTags, const FGameplayTagContainer* WithoutTags, UGameplayAbility* Ignore) = nullptr;
    inline void (*AFortPlayerPawn_UpdateDBNOInteractCollision)(AFortPawn* This) = nullptr;
    // The AFortPawn slot of Die(FGameplayTag DeathReason, AController*, AActor*) (21.40's name) where the build's
    // ForceKill hands it FortGlobals' tag in place of its DeathReason (Finder::ForceKillDieIndex, 1.10), else -1.
    inline int32_t AFortPawn_DieIndex = -1;
    // AFortPlayerPawn::TryToAutoPickupWeapon (7.40 0x13DF6D0, 8.00 0x141E6E0) and the local player controller lookup it
    // opens with (7.40 0x10A9FA0, called (World, true, true)), where the game's tick reaches it: Finder::ResolveAutoPickupLive.
    inline void (*AFortPlayerPawn_TryToAutoPickupWeapon)(AFortPlayerPawn* This, AFortPickup* Pickup) = nullptr;
    inline APlayerController* (*AFortPlayerPawn_AutoPickupLocalPlayerController)(UWorld* World, bool bArg1, bool bArg2) = nullptr;
    inline ptrdiff_t AFortPlayerPawn_DBNOTimerHandle = -1;
    // 11.10+: the DBNO bit's setter as a virtual (-1 before).
    inline int32_t AFortPawn_SetIsDBNOIndex = -1;
    // 7.40 to before 11.10: the same setter as a plain function (10.40 0x1945CF0), null elsewhere.
    inline void (*AFortPawn_SetIsDBNO)(AFortPawn* This, bool bInIsDBNO) = nullptr;
    inline void (*AFortPawn_ForgetPawnForAllAI)(AFortPawn* This) = nullptr;
    inline int32_t AFortPlayerControllerZone_OnPawnRevivedIndex = -1;
    inline int32_t AFortPlayerControllerZone_ApplyResurrectDurabilityPenaltyIndex = -1;
    // 6.21 (CL-4526925) adds the bool (true: then back to the primary bar); the builds before it never read dl there.
    inline void (*AFortPlayerController_RefocusQuickBars)(AFortPlayerController* This, bool bSwapToPrimaryQuickBar) = nullptr;
    // Set only where StartAircraftPhase's call to it is compiled in (2.2 0x85DCA0), see Finder::AircraftPhasePlayerCleanupCall.
    // 7.20 (CL-4727874 0x137B7F0): AFortPlayerPawn::OnRep_ZiplineState, a native function there (the pawn's zipline
    // movement and tags from ZiplineState).
    inline void (*AFortPlayerPawn_OnRep_ZiplineState)(UObject* This) = nullptr;
    // 7.20 (CL-4727874 0x1397820) adds bForceExecution, which it passes to ServerActivateSlotInternal ([rsp+30h]); builds
    // before it take five and ignore it.
    inline void (*AFortPlayerController_ActivateSlot)(AFortPlayerController* This, uint8_t InQuickBar, int32_t Slot, float ActivateDelay, bool bUpdatePreviousFocusedSlot, bool bForceExecution) = nullptr;
    inline void* (*UStatManager_FindStat)(UObject* This, FName StatName, uint8_t Type) = nullptr;
    inline void (*FStat_Increment)(void* Stat, int32_t Amount, int32_t Flags) = nullptr;
    // 1.10's stat change (0x904520) takes its amount as a double, in xmm1 (Finder::ResolveDBNOReviveLive sees the movsd
    // that loads it); 1.8's takes an int32.
    inline bool FStat_bDoubleAmount = false;
    // UStatManager::GetStatValue (1.10 0x9006E0): a stat's value in a recording period, rounded; Finder::ResolveMatchStatsLive.
    inline int32_t (*UStatManager_GetStatValue)(UObject* This, FName StatName, uint8_t Period) = nullptr;
    inline int32_t AFortPlayerControllerAthena_ServerDBNOReviveInterruptedIndex = -1;
    // What 1.9's AFortPlayerControllerAthena pawn-death handler (OnPawnDied, 0x42DB20) calls, for the builds that strip
    // it to a jump to AFortPlayerControllerZone's (1.9.1): Finder::StrippedAthenaPawnDiedIndex and
    // Finder::ResolveAthenaPawnDiedLive. The outlived count's pieces are 1.9.1's own (its wins').
    inline void (*AFortPlayerControllerZone_OnPawnDied)(AFortPlayerControllerAthena* This, float Damage, const FGameplayTagContainer& DamageTags, const FVector& Momentum, AController* Instigator, AActor* DamageCauser, AController* Downer) = nullptr;
    // What 3.5's stripped handler (3.5.1 0xA27A00) keeps after Zone's, on the server: the player's map marker removed
    // (3.5.1 0xA1B160: ServerRemoveMapCursor, then the player state's MapIndicatorPos zeroed). Null where the slot is a
    // jump to Zone's.
    inline void (*AFortPlayerControllerAthena_RemoveMapCursor)(AFortPlayerControllerAthena* This) = nullptr;
    // 7.00 (CL-4629139) makes the same two steps in the stripped handler itself (0xC5C980): the ServerRemoveMapCursor RPC's
    // thunk (0x1618840), then, for an AFortPlayerStateAthena, its MapIndicatorPos set to FVector2D::ZeroVector (0xC99610,
    // the vector by value in rdx). Null elsewhere.
    inline void (*AFortPlayerControllerAthena_ServerRemoveMapCursor)(AFortPlayerControllerAthena* This) = nullptr;
    inline void (*AFortPlayerStateAthena_SetMapIndicatorPos)(AFortPlayerStateAthena* This, FVector2D InMapIndicatorPos) = nullptr;
    // 8.00 (CL-5203069) moves the map marker to the controller's MarkerComponent: the stripped handler (0xDBDEF0) keeps,
    // on the server, one call of it with the component (0xE2FB30: the owner's map marker in MarkerStream goes through
    // ServerRemoveMapMarker). 21.40's UAthenaMarkerComponent::LocalRemoveMapMarker. Null elsewhere.
    inline void (*UAthenaMarkerComponent_LocalRemoveMapMarker)(UAthenaMarkerComponent* This) = nullptr;
    // 8.40+: the end of AFortPlayerControllerAthena's pawn-death handler (0xF88F12): AFortGameStateZone::
    // IsRespawningAllowed (slot 0x124), then the controller's respawn invalidation timer (0xF97C10). -1 / null before.
    inline int32_t AFortGameStateZone_IsRespawningAllowedIndex = -1;
    inline void (*AFortPlayerControllerAthena_StartRespawnInvalidationTimer)(AFortPlayerControllerAthena* This) = nullptr;
    // 9.10+: the unreflected flag (after bLeaveDisconnectedPawnsInGame) of a controller that stands in for a disconnected
    // player; the pawn-death handler destroys such a controller last.
    inline ptrdiff_t AFortPlayerControllerAthena_DestroyOnPawnDiedOffset = -1;
    // 9.00 (CL-6337466): the handler takes the dead pawn first (21.40's OnPawnDied(AFortPlayerPawn*, float, ...); the
    // pawn's calls, 0x1771477 and 0x10A8DF3, pass it in rdx and Damage in xmm2), and Zone's the same. Its stripped body
    // (0x1085440) first clears a timer of the pawn's (an unreflected FTimerHandle, +0xC40 in 9.00, that 0x176CEC0 sets
    // for the next tick). Null / -1 before 9.00.
    inline void (*AFortPlayerControllerZone_OnPawnDiedWithPawn)(AFortPlayerControllerAthena* This, AFortPlayerPawn* DiedPawn, float Damage, const FGameplayTagContainer& DamageTags, const FVector& Momentum, AController* Instigator, AActor* DamageCauser, AController* Downer) = nullptr;
    inline ptrdiff_t AFortPlayerPawn_PawnDiedTimerHandleOffset = -1;
    // AFortPlayerControllerZone's death report (1.10 0x8DB450), which AFortPlayerControllerAthena's override calls first
    // where its Athena part is stripped (1.9.1, 1.10): Finder::StrippedAthenaPrepareDeathReportIndex.
    inline void (*AFortPlayerControllerZone_PrepareDeathReport)(AFortPlayerControllerAthena* This, float LethalDamage, const FGameplayTagContainer& DamageTags, const FVector& Momentum, AController* KillerController, AActor* DamageCauser, bool bDroppedBackpack) = nullptr;
    // From 4.4 it also takes the finisher's pawn, weapon and the death cause, which it hands to the win checks and on to
    // ClientNotifyWon (4.5 0xA7B630; Logout's call, 0xA747C1, passes null, null, Unspecified). Earlier builds ignore them.
    // 6.00, 6.01, 6.02 and 6.10 (6.00 0xC307B0, 6.02 0xBDAD80; earlier builds not looked at) take one more, true only
    // from the game mode's PreTeamChange (a Playground team switch, 6.00 0xC2C980, death cause TeamSwitchSuicide): it
    // skips the win check at the end (the mutators' or CheckWinConditionLastManStanding, 0xC155A0). Logout (0xC27408)
    // and PawnPendingDestroy (0xC6596B) pass false. Left out, the callee read whatever the caller's stack held there, so
    // an elimination could skip the game's win check; a build without it ignores it.
    inline void (*AFortGameModeAthena_RemoveFromAlivePlayers)(AFortGameModeAthena* This, AFortPlayerControllerAthena* Player, APlayerState* KillerPlayerState, APawn* FinisherPawn, const UFortWeaponItemDefinition* FinishingWeapon, uint8_t DeathCause, bool bTeamChange) = nullptr;
    // AFortGameModeAthena::AddToAlivePlayers(AFortPlayerControllerAthena*) (8.30 0xF00870): the player into AlivePlayers,
    // their team's alive count, PlayersLeft and TeamsLeft, and bMarkedAlive. Found on first use (the Reboot Van's).
    inline void (*AFortGameModeAthena_AddToAlivePlayers)(AFortGameModeAthena* This, AFortPlayerControllerAthena* Player) = nullptr;
    // FGameMemberInfo::PostReplicatedAdd(const FGameMemberInfoArray&) with AFortGameStateAthena::HandleGameMemberAdded
    // inlined (8.20 0xEAE8D0, 8.30 0xF536C0): the item's player state into the game state's native team and squad maps.
    inline void (*FGameMemberInfo_PostReplicatedAdd)(void* Item, void* InArraySerializer) = nullptr;
    // FGameMemberInfo::PreReplicatedRemove(const FGameMemberInfoArray&) (11.00 CL-9562734 0x1337690, CL-9603448
    // 0x1337D50): the item's player state out of the team and squad maps, unless it is bIsDisconnected.
    inline void (*FGameMemberInfo_PreReplicatedRemove)(void* Item, void* InArraySerializer) = nullptr;
    // 16.00 (CL-15685441 0x4D567A0, 0x4D567F4: mov rcx, [rdx+8]; mov rcx, [rcx+118h]): both are handed the delta serialization's
    // parameters, which hold the array's address at +0x8, not the array.
    inline bool bGameMemberInfoTakesDeltaParams = false;
    // From 11.00 (Finder::ResolveSetDoorOpenLive): the wall's door open/close (CL-9603448 0x1534D90), which its
    // IFortInteractInterface::ServerOnAttemptInteract calls with the toggled state and the interacting pawn: on the
    // authority with a DoorComponent it sets bDoorOpen and bLocalDoorOpen, swings the door away from DoorOpener (none:
    // the default side), sets the door's collision, nav link and close timers. 21.40's PDB exports no name for it.
    // From 11.20 the state is the EDoorOpenStyle (Open 0, SlamOpen 1, SmashOpen 2, Close 3; 12.00 CL-11556442 0x1A633D0
    // stores it in DoorOpenStyle and opens for anything but Close), where 11.00 took bOpen.
    inline void (*ABuildingWall_SetDoorOpen)(void* This, uint8_t DoorState, AActor* DoorOpener) = nullptr;
    inline void (*AFortPlayerControllerAthena_SetTeamPlace)(AFortPlayerControllerAthena* This, int32_t Place) = nullptr;
    inline int32_t (*AFortPlayerStateAthena_GetSecondsAlive)(AFortPlayerStateAthena* This) = nullptr;
    // From 8.40: the calls of it that store what it returns in SecondsAlive, the solo win's and the team placement's
    // (11.10 CL-9901083 0x1320011, 0x1320623). None where it still counts the time itself.
    inline uint8_t* AFortPlayerStateAthena_StrippedGetSecondsAliveCalls[4] = {};
    // 16.00 (CL-15685441) inlines what was left of it, so SecondsAlive isn't stored any more: the calls to the team's place
    // setter right before those stores (the solo win's 0x42C1296 and the team placement's 0x42C18FE).
    inline uint8_t* AFortPlayerStateAthena_SecondsAliveStoreCalls[2] = {};
    // The death cause up to 3.3 (1.9.1 0x43AE20), on the pawn.
    inline uint8_t (*AFortPlayerPawn_GetDeathCause)(AFortPawn* This, const FGameplayTagContainer& DamageTags, bool bWasDBNO) = nullptr;
    // From 3.5 it is 21.40's static AFortPlayerStateAthena::ToDeathCause (3.5.1 0xA754E0, 3.6 0xA835B0, 4.0 0xAA41A0,
    // 4.1 0xAB04B0): the damage tags and whether the pawn was DBNO, no pawn. Only one of the two is set.
    inline uint8_t (*AFortPlayerStateAthena_ToDeathCause)(const FGameplayTagContainer& InTags, bool bWasDBNO) = nullptr;
    // From 5.41 (Finder::ResolveSetDeathInfoLive): the player state's own store of a death (6.02 CL-4461277 0xC4A090,
    // 6.01 CL-4424678 0xC478B0, 6.00 0xFFFF80091AE9A900, 5.41 0xC57200; the 21.40 exports don't name it, the name is Core's). It copies
    // the FDeathInfo it is given over the player state's DeathInfo, sets bInitialized, writes the kill feed line of a
    // recorded replay and of the spectator broadcast when one is on, and nothing else. The pawn's DBNO handling is its
    // one caller left (6.02 0xC5BF7C); the controller's pawn-death handler, which was the other, is stripped. Null where
    // it isn't found.
    inline void (*AFortPlayerStateAthena_SetDeathInfo)(AFortPlayerStateAthena* This, const FDeathInfo& InDeathInfo) = nullptr;
    // 10.00 (CL-7704164) inlines the store into the DBNO handling (0x12614D0): set where Finder::ResolveSetDeathInfoLive
    // found that copy instead (its bInitialized store at 0x1261D60, then ForceNetUpdate's slot), with the two calls it
    // ends with: UDemoNetDriver::IsRecording (0x2FB19F0, on the world's DemoNetDriver) and the replay's record of the
    // death (0x1245550; the name is Core's: it hands the game state's replay its death event, with the death's place
    // and tags). AFortPlayerStateAthena::SetDeathInfo then does what that copy does.
    inline bool AFortPlayerStateAthena_SetDeathInfoInlined = false;
    inline bool (*UDemoNetDriver_IsRecording)(const UObject* This) = nullptr;
    inline void (*AFortPlayerStateAthena_RecordDeathForReplay)(AFortPlayerStateAthena* This) = nullptr;
    // From 6.01, found with it: what FDeathInfo::DeathCircumstance holds for a pawn (6.02 0xC5F320, 6.01 0xC5CAB0; not
    // named in the 21.40 exports either), a static that takes the pawn and may be given none. Bit 0 is a tag of the
    // pawn's own, bits 1 and 2 tags of the vehicle it was last in (VehicleStateLastTick): OnRep_DeathInfo's kill feed
    // reads bit 1 for a fall ("needs a cleanup in aisle 3", a shopping cart's). Null where it isn't found.
    inline int32_t (*AFortPlayerPawnAthena_GetDeathCircumstance)(const AFortPlayerPawnAthena* Pawn) = nullptr;
    // Score Royale's scoring of a tagged event, on the player state (5.30 0xC4B5A0, 5.40 0xC5A4F0): Finder::
    // ResolveScoringEventLive, AFortPlayerStateAthena::HandleScoringEvent.
    inline void (*AFortPlayerStateAthena_HandleScoringEvent)(AFortPlayerStateAthena* This, const FGameplayTagContainer& EventTags) = nullptr;
    inline int32_t AFortPlayerControllerAthena_UpdateTeamMembersIndex = -1;
    inline int32_t (*AFortPlayerControllerAthena_CountTeammatesOut)(AFortPlayerControllerAthena* This) = nullptr;
    inline ptrdiff_t AFortGameStateAthena_StartingPlayers = -1;
    inline ptrdiff_t AFortPlayerStateAthena_PlayersOutlived = -1;
    // From 5.21, where the game counts no teammates out: the player's team size as the aircraft starts (15.21 +0x12F0).
    inline ptrdiff_t AFortPlayerStateAthena_StartingTeamSize = -1;
    // AFortPlayerStateAthena::WeakSpotCount (21.40's name; unreflected, 11.00 CL-9562734 +0xE1C): the player's run of
    // consecutive weak spot hits, which ABuildingSMActor::OnDamageServer copies from the controller's FBuildingWeakSpotData
    // and the quest condition context reads as Athena.WeakSpotCount (Finder::ResolvePlayerStateWeakSpotCount).
    inline ptrdiff_t AFortPlayerStateAthena_WeakSpotCount = -1;
    // AFortPlayerStateAthena::KillStreak (21.40's name; unreflected, 11.00 CL-9562734 +0xE04, its FTimerHandle
    // KillStreakHandle right after): the player's eliminations within AFortGameModeAthena::KillStreakTime of each other,
    // which the quest condition context reads as Athena.KillStreak (Finder::ResolvePlayerStateKillStreak).
    inline ptrdiff_t AFortPlayerStateAthena_KillStreak = -1;
    // AFortPlayerStateAthena::LastKillDistance (21.40's name; unreflected, 11.00 CL-9562734 +0xDFC): the distance in
    // metres of the player's last elimination, which the dead pawn's death handling (CL-9562734 0x1393700, intact) sets
    // on the killer's player state and the condition context reads as Athena.KillDistance.
    inline ptrdiff_t AFortPlayerStateAthena_LastKillDistance = -1;
    // AFortGameModeAthena::StartEndGamePhase (3.0 0x9C52C0, 21.40's name): the solo win, RemoveFromAlivePlayers' last call
    // ("%s won the match!", place 1 for the winner, then the end game); with no winner it only ends the match. Battle
    // Royale's player bots end a match with it (FCoreAthenaBotManager::CheckWinConditionLastManStanding).
    // From 4.4 ClientNotifyWon has parameters and the win passes its own on to it (4.5 0xA82160 -> 0x125B8E0): called with
    // the winner alone, they were whatever r8, r9 and the stack held, and the RPC's FinisherPawn faulted (AV reading 0xD).
    // Earlier builds ignore them.
    inline void (*AFortGameModeAthena_StartEndGamePhase)(AFortGameModeAthena* This, AFortPlayerControllerAthena* Winner, APawn* FinisherPawn, const UFortWeaponItemDefinition* FinishingWeapon, uint8_t DeathCause) = nullptr;
    // AFortGameModeAthena::StartEndGamePhaseTeam (read alike on 12.50 to 14.20; 14.20 0x201E6C0): gives a team its place, and each of
    // its players still here the place, their time alive and the won or lost notice. It doesn't end the match: the build's
    // modes call it for each winner, then for the teams left (GrantLossToAllRemainingTeams). Always returns true.
    inline bool (*AFortGameModeAthena_StartEndGamePhaseTeam)(AFortGameModeAthena* This, int32_t TeamNum, APlayerState* WinningPS, int32_t Placement, APawn* FinisherPawn, const UFortWeaponItemDefinition* FinishingWeapon, uint8_t DeathCause) = nullptr;
    // AFortGameModeAthena::RemoveFromAliveBots (15.10 0x20E01B0; bIsTeamSwitching only skips its win check) and the win
    // check it ends with, CheckWinConditionOnPlayerRemoval (15.10 0x20B5BA0: the mutators', then the last man standing's):
    // Finder::ResolveRemoveFromAliveBotsLive, only on the builds whose bots' removal drops the finisher (12.00 to 15.30).
    inline void (*AFortGameModeAthena_RemoveFromAliveBots)(AFortGameModeAthena* This, AFortAthenaAIBotController* BotController, bool bIsTeamSwitching) = nullptr;
    inline void (*AFortGameModeAthena_CheckWinConditionOnPlayerRemoval)(AFortGameModeAthena* This, AFortPlayerControllerAthena* RemovedPC, APlayerState* RemovalInstigator, int32_t PreviousPlayersLeft, int32_t PreviousTeamsLeft, APawn* FinisherPawn, const UFortWeaponItemDefinition* FinishingWeapon, uint8_t DeathCause) = nullptr;
    // AFortGameModeAthena::StartAircraftPhase (3.0 0x9C4A60): Finder::AircraftPhasePlayerCleanupCall's function. Only
    // the bots-only test match (-CoreBotMatch) calls it, the warmup's countdown having nobody to start the bus for.
    // 7.20's (CL-4727874, 0xD1BEC0) takes a bool: set, the phase starts without spawning the aircraft (its warmup-skip
    // caller 0xD0C3E0 passes true, then starts the safe zones; the warmup's own 0xD09DD3 and the STARTAIRCRAFT command
    // 0xD03255 pass false). Called with This alone it took whatever dl held, and on Playlist_Deimos_Solo_Winter the bus
    // never spawned ("PlacePlayersInAircraft early out. Aircrafts TArray is empty", CoreV2 #490). Builds whose
    // StartAircraftPhase has no such parameter ignore it.
    inline bool (*AFortGameModeAthena_StartAircraftPhase)(AFortGameModeAthena* This, bool bSkipAircraft) = nullptr;
    // AFortPlayerPawnAthena::BeginSkydiving(bool bFromBus) (3.0 0x9D7F70), which AFortPlayerControllerAthena's ExitAircraft
    // calls on the new pawn: Finder::ResolveBotSkydiveLive. A player bot leaving the aircraft takes the same path. 1.7.2's
    // and 1.8's (1.8 0x41DD60) take no bFromBus yet; the extra argument in rdx goes unread there.
    inline void (*AFortPlayerPawnAthena_BeginSkydiving)(AFortPlayerPawnAthena* This, bool bFromBus) = nullptr;
    // 1.7.2 to 1.8.2 (CoreV2 #449): BeginSkydiving's server part (Role == ROLE_Authority) takes the pawn's controller
    // as an AFortPlayerControllerAthena with no null check, so an AI controller's pawn crashes it (1.8.2 0x4152FC:
    // "xor ebx, ebx; mov rcx, rbx; call" into the world context lookup 0x420260, which reads [rcx]). 1.9 (0x4171E8) only
    // runs that part from the bus and for a player controller. The offset of the flag the part sets first (1.8.2
    // +0x848), which 1.9 still sets for any controller; -1 where the build's BeginSkydiving has the guard.
    inline ptrdiff_t AFortPlayerPawnAthena_BeginSkydiving_UnguardedServerFlagOffset = -1;
    // AFortPawn::SetCurrentMovementStyle(const TEnumAsByte<EFortMovementStyle>&)'s slot (21.40's name; 5.10 0x1107A30,
    // slot 0x8C8): it sets CurrentMovementStyle and then the character movement's speeds for that style (MaxWalkSpeed and
    // the rest, from GetMovementSpeed). A bot's sprint goes through it: Finder::ResolveMovementStyleLive.
    inline int32_t AFortPawn_SetCurrentMovementStyleIndex = -1;
    // 8.30 (CL-5793395, 0x15CD970) takes the style by value (mov [rcx+6E0h], dl), earlier builds by reference.
    inline bool bAFortPawn_SetCurrentMovementStyleByValue = false;
    // From 6.x, the AI pawns that animate through the animation sharing system (Finder::ResolveSharedAnimLive): what the
    // build keeps of UFortAbilitySystemComponent::PlaySharedAnim (6.20 CL-4497486 0xA70D50: RepSharedAnimInfo = SharedAnim,
    // return 0; the ability and its activation info go unused), its calls in the abilities' animation tasks, and
    // AFortPawn::TriggerAbilityFromAnimation's slot (6.20 0x1241770, slot 0x171).
    inline float (*UFortAbilitySystemComponent_PlaySharedAnim)(UFortAbilitySystemComponent* This, UGameplayAbility* AnimatingAbility, const FGameplayAbilityActivationInfo* ActivationInfo, const FGameplayAbilityRepSharedAnim* SharedAnim) = nullptr;
    inline std::vector<uint8_t*> UFortAbilitySystemComponent_PlaySharedAnimCalls;
    // 16.00 (CL-15685441) inlines it into the two tasks' Activate: the task's own call (rcx) right after each store.
    inline std::vector<uint8_t*> UFortAbilitySystemComponent_PlaySharedAnimInlinedCalls;
    inline int32_t AFortPawn_TriggerAbilityFromAnimationIndex = -1;
    // UFortGameplayAbility's virtual a montage's trigger notify ends in, (UAbilitySystemComponent*, FGameplayTag ApplicationTag): it
    // confirms the target data UFortAbilityTask_PlayMontageWaitTarget waits for (16.00 CL-15685441 0x3FE8C94, slot 0x9E):
    // Finder::ResolveAbilityAnimationTriggerLive.
    inline int32_t UFortGameplayAbility_AnimationTriggerIndex = -1;
    // From 6.x: UAthenaAIPerceptionManager::OnAISettingsUpdated (21.40's name; 6.20 CL-4497486 0xA9DEA0), the footstep
    // hearing settings from a UAthenaAISettings, which UAthenaAISystem::StartPlay (0xAABEA0) hands it:
    // Finder::ResolveAthenaAIPerceptionLive.
    inline void (*UAthenaAIPerceptionManager_OnAISettingsUpdated)(UAthenaAIPerceptionManager* This, const UObject* Settings) = nullptr;
    // 13.00 (CL-13649278 0x1A2FFD0), where OnAISettingsUpdated is inlined: the piece of UAthenaAISystem::StartPlay it
    // tail-jumps to with its PerceptionManager, which takes the world's AFortGameModeAthena's AISettings and clamps them
    // into the manager. Set only when UAthenaAIPerceptionManager_OnAISettingsUpdated isn't found.
    inline void (*UAthenaAISystem_StartPlayPerceptionSettings)(UAthenaAIPerceptionManager* PerceptionManager) = nullptr;
    // From 6.x: UAthenaAISystem::UnregisterManagedController (21.40's name), as AAthenaAIController's UnPossess calls it
    // (6.21 CL-4526925 0xAA6D80, 6.20 CL-4497486 0xAADC60, 6.22 0xAA8920): the controller only, whose world's AI system
    // it takes the controller (and its behavior tree and path following components) out of, each where its index isn't
    // -1. Finder::ResolveAthenaAIControllerUnregisterLive.
    inline void (*UAthenaAISystem_UnregisterManagedController)(AAthenaAIController* Controller) = nullptr;
    // From 6.x: AAthenaAIController::ManagedTickIndex (21.40's name), the controller's place in its AI system's
    // AIControllers, -1 while it is out: the unregister's first `mov dword ptr [reg+X], -1` (6.21 CL-4526925 +0x558 at
    // 0xAA6E0B, 7.20 CL-4727874 +0x570 at 0xB1C79C). The same finder.
    inline ptrdiff_t AAthenaAIController_ManagedTickIndex = -1;
    // FCoreUObjectDelegates::GetPreGarbageCollectDelegate()'s static FSimpleMulticastDelegate, which CollectGarbageInternal
    // broadcasts before it marks what is reachable (6.21 CL-4526925 0x51DE780 from the getter 0x196A2A0 called at
    // 0x18EB920; 7.20 CL-4727874 0x55FCCF0 from 0x1AE9CD0 at 0x1A73F5A; 7.30 CL-4834550 0x565A430; 7.40 CL-5046157
    // 0x56D0320): Finder::ResolvePreGarbageCollectLive.
    inline void* FCoreUObjectDelegates_PreGarbageCollect = nullptr;
    // The storm circle's static TMulticastDelegate<void(uint8)>, the new state its one parameter (15.50 CL-15526472 0x8FA59F8,
    // 15.30 CL-15341163 0x8C880E8): Finder::ResolveSafeZoneStateChangedDelegateLive.
    inline void* AFortSafeZoneIndicator_OnSafeZoneStateChanged = nullptr;
    // FCoreUObjectDelegates::PreLoadMap (TMulticastDelegate<void(const FString&)>) and PostLoadMapWithWorld
    // (TMulticastDelegate<void(UWorld*)>), the statics UEngine::LoadMap broadcasts (14.10 CL-14312695 0x89B8580, 0x89B8598;
    // 12.61 CL-13498980 0x7C3F5B0, 0x7C3F5C8): Finder::ResolveLoadMapDelegatesLive.
    inline void* FCoreUObjectDelegates_PreLoadMap = nullptr;
    inline void* FCoreUObjectDelegates_PostLoadMapWithWorld = nullptr;
    // FCoreDelegates::OnFEngineLoopInitComplete, the static FSimpleMulticastDelegate FEngineLoop::Init broadcasts last
    // (8.30 CL-5793395 0x54B2FD8, broadcast at 0x30ECE5; 8.40 CL-6005771 0x54F6058 at 0x311630):
    // Finder::ResolveEngineLoopInitComplete.
    inline void* FCoreDelegates_OnFEngineLoopInitComplete = nullptr;
    // FCoreDelegates::ConfigReadyForUse, the static FSimpleMulticastDelegate FConfigCacheIni::InitializeConfigSystem broadcasts
    // last, and FConfigCacheIni::bIsReadyForUse, which it sets just before (14.20 CL-14354056 0x8A68940 and +0x59):
    // Finder::ResolveConfigReadyForUse.
    inline void* FCoreDelegates_ConfigReadyForUse = nullptr;
    inline ptrdiff_t FConfigCacheIni_bIsReadyForUse = -1;
    // Finder::ResolvePakSigningKeysDelegate: FCoreDelegates::GetPakSigningKeysDelegate (14.40 0x34F10B0).
    inline void* (*FCoreDelegates_GetPakSigningKeysDelegate)() = nullptr;
    // FCoreDelegates::OnExit, the static FSimpleMulticastDelegate FEngineLoop::AppPreExit broadcasts after OnPreExit
    // (12.61 CL-13498980 0x7C231F8, 13.00 CL-13649278 0x836E668): Finder::ResolveCoreDelegatesOnExit.
    inline void* FCoreDelegates_OnExit = nullptr;
    // AFortGameMode::AttemptChangeTeamInfoForController(uint8 Team, AFortPlayerController* Controller)'s slot (3.2 0xA88,
    // 0xB526C0; 21.40's name and signature): PlacePlayerOnTeam's change of a joining player's team, which puts the
    // controller in the team's AFortTeamInfo and its player state on the team. It takes any controller whose player
    // state is an AFortPlayerState, so Battle Royale's player bots join their team with it: Finder::ResolveTeamChangeLive.
    inline int32_t AFortGameMode_AttemptChangeTeamInfoForControllerIndex = -1;
    // AFortGameMode::AttemptChangeTeam(AFortPlayerController* Controller, uint8 Team)'s slot (9.30 to 11.11, four before the
    // last; CL-9380822 0x160, 0x11B5940; 21.40's name): a player's change of teams in a match, as
    // AFortPlayerControllerAthena::ServerSetTeam_Implementation asks for it: Finder::ResolveAttemptChangeTeamLive.
    inline int32_t AFortGameMode_AttemptChangeTeamIndex = -1;
    // AFortTeamInfo::RemoveFromTeam(AController* Controller) (4.2 0xCEDDC0, 21.40's name): takes the controller out of
    // TeamMembers, clears its player state's team (SetPlayerTeam(nullptr)) and has the team's AFortTeamPrivateInfo drop
    // the player's entries (4.2 0xFB3750), which the squad bar and the teammate markers read. A controller that isn't in
    // TeamMembers changes nothing. A player bot leaving the match leaves its team with it: Finder::ResolveTeamRemoveLive.
    inline void (*AFortTeamInfo_RemoveFromTeam)(AFortTeamInfo* This, AController* Controller) = nullptr;
    // UOnlineEngineInterface::CreateUniquePlayerId(const FString& Str) (3.1 UOnlineEngineInterfaceImpl's 0x316930, slot
    // 0x268; 2.5 and 3.0 the same slot): the identity interface's CreateUniquePlayerId, as a connection's id is made when
    // it replicates. UE 4.20 (3.3 0x328DE0, slot 0x278) adds FName Type: NAME_None is the default online subsystem's.
    // 6.20 (0x432F00, the same slot) calls the identity's CreateUniquePlayerId at +0x100 instead of +0xD0.
    // Battle Royale's player bots get their account-like ids from it: Finder::ResolveCreateUniquePlayerIdLive.
    inline int32_t UOnlineEngineInterface_CreateUniquePlayerIdIndex = -1;
    // AGameSession::GetNextPlayerID's static NextPlayerID (UE 4.20: "static int32 NextPlayerID = 256; return
    // NextPlayerID++;"), inlined into AGameSession::RegisterPlayer (3.1 0x2056E60, slot 0x608; 3.3 0x20DC8E0 and 3.5.1
    // 0x217C620, slot 0x610), which gives a joining player's state its PlayerId from it. Battle Royale's player bots
    // take theirs from it too: Finder::ResolveNextPlayerIDLive.
    inline int32_t* AGameSession_NextPlayerID = nullptr;
    // AGameSession::KickPlayer(APlayerController* KickedPlayer, const FText& KickReason)'s slot, as the game mode's kick of
    // a player who didn't load calls it (7.20 0xD0D76B, slot 0xCD): Finder::ResolveGameSessionKickLive.
    inline int32_t AGameSession_KickPlayerIndex = -1;
    // UFortRegisteredPlayerInfo::KickedFromSessionReason's offset (not reflected), as AFortGameSession::NotifyLogout reads it
    // right after bDidAbandonedSession (15.10 0x29CCA13, +0x1E9): Finder::ResolveMarkKicked.
    inline ptrdiff_t UFortRegisteredPlayerInfo_KickedFromSessionReasonOffset = -1;
    // Finder::ResolveSessionJoinabilityLive, for Creative's friends' joins (Core-Backend #411):
    // AGameSession::GetSessionJoinability(FName, FJoinabilitySettings&) and UpdateSessionJoinability(FName, bool x4), the
    // slots after it (8.20 0x6A8/0x6B0, 0x29D5600 and AFortGameSession's 0x13B5A00); Online::GetSessionInterface(const
    // UWorld*, FName) (8.20 0x645130) and IOnlineSession::GetSessionSettings(FName)'s slot (0x2D8), as
    // UOnlineEngineInterfaceImpl::UpdateSessionJoinability (0x6665B0) calls them.
    inline int32_t AGameSession_GetSessionJoinabilityIndex = -1;
    inline int32_t AGameSession_UpdateSessionJoinabilityIndex = -1;
    inline TSharedPtr<IOnlineSession, ESPMode::ThreadSafe>* (*Online_GetSessionInterface)(TSharedPtr<IOnlineSession, ESPMode::ThreadSafe>* Result, const UWorld* World, FName SubsystemName) = nullptr;
    inline int32_t IOnlineSession_GetSessionSettingsIndex = -1;
    // Finder::ResolveBeaconPauseLive, for joins through a Creative server's reservation beacon (Core-Backend #490):
    // AOnlineBeacon::PauseBeaconRequests(bool) (9.10 CL-6573057 0x16637A0, 11.20 0x1A3A310), the only function logging
    // "All Beacon Requests Resumed.".
    inline void (*AOnlineBeacon_PauseBeaconRequests)(AOnlineBeaconHost* This, bool bPause) = nullptr;
    // AFortTeamPrivateInfo::SetHealthAndShield (3.5.1 0xF83CB0, 21.40's name): the player state's CurrentHealth, MaxHealth,
    // CurrentShield and MaxShield into its team's replicated RepData (marking the changed items dirty), which squadmates'
    // squad bars read. The game mode's ReplicateHealthAndShield calls it for every player state each tick; Battle
    // Royale's player bots call it after correcting their values: Finder::ResolveTeamPrivateHealthAndShieldLive.
    inline void (*AFortTeamPrivateInfo_SetHealthAndShield)(AFortTeamPrivateInfo* This, AFortPlayerStateZone* PlayerState) = nullptr;
    // The team private info's add and remove of a player state's RepData entries (8.50 CL-6058028 0x177D900 and
    // 0x177D990; not in the 21.40 exports), which AFortTeamInfo::AddToTeam and RemoveFromTeam call. From 8.30 (CL-5793395
    // to 8.51 CL-6165369 checked) both calls skip a player state with bIsABot ("test byte ptr [rbx+26Eh], 8; jnz"), so a
    // bot has no entry and SetHealthAndShield finds nothing to set: Finder::ResolveTeamPrivatePlayerStateLive, only where
    // that gate is.
    inline void (*AFortTeamPrivateInfo_AddPlayerState)(AFortTeamPrivateInfo* This, AFortPlayerStateZone* PlayerState) = nullptr;
    inline void (*AFortTeamPrivateInfo_RemovePlayerState)(AFortTeamPrivateInfo* This, AFortPlayerStateZone* PlayerState) = nullptr;
    // The game state's step at the end of AFortGameModeAthena::RestartPlayer (7.30 CL-4834550 0xD5A9F0, 7.40 0xD85AF0,
    // 8.00 0xDA5070, 8.20 0xE9E060, 21.40 0x14900BDC0): the controller's pawn's MaxHealth, health, MaxShield and shield as
    // the mutators answer FortGameStateAthena_EvaluateMaxHealth to _EvaluateStartingShield (an island's
    // AFortAthenaMutator_HealthAndShield up to 8.00, its AFortAthenaMutator_TeamSettings in 8.20), set on the pawn when one
    // answers; true then. Finder::ResolveRestartHealthAndShieldLive.
    inline bool (*AFortGameStateAthena_EvaluateHealthAndShieldMutators)(AFortGameStateAthena* This, AController* Controller) = nullptr;
    // The game state's gravity for a pawn (no 21.40 name; 10.40 0x1200A40, 12.00 0x17EE600, 12.61 0x1978990, 13.00 0x1D7EA60):
    // the mutators around the pawn (its island's, then the game state's) asked in turn for FGravityMovementData's five
    // values; true when one answers. Finder::ResolveGravityDataForPawnLive.
    inline bool (*AFortGameStateAthena_GetGravityDataForPawn)(const AFortGameStateAthena* This, const APawn* Pawn, float* GravityZScale, float* VehicleGravityZScale,
        float* JumpZVelocityOverride, float* JumpHorizontalAccelerationOverride, float* JumpHorizontalVelocityOverride) = nullptr;
    // The virtual the weapon binds as its equip montage's end (UAnimMontage*, bool bInterrupted; no 21.40 name; 13.20 slot
    // 0x13B, 0x2B7FC90, 13.30 0x13C, 0x2BF8430): the pawn's ChangeEquipment action ends there. Finder::ResolveWeaponEquipEndLive.
    inline int32_t AFortWeapon_EquipMontageEndedIndex = -1;
    inline int32_t AFortWeapon_ModAmmoIndex = -1;
    inline int32_t AFortWeapon_TryReloadAmmoIndex = -1;
    inline int32_t AFortWeapon_DestroyedDueToDurabilityIndex = -1;
    // 7.40 (CL-5046157, 0x15A3FF0; no 21.40 name): what takes a weapon whose item has left the inventory out of its pawn's
    // hands. On the server, for a weapon marked bPendingDestroyDueToDurabilityOrStackCount, it queues a Replace of the
    // weapon's item for the owner's client-side quickbars (DelayedQuickBarActions) and destroys the weapon; true when it
    // did. AFortPawn's ability-ended handler (0x13D35F0) calls it: Finder::ResolveWeaponPendingDestroyLive.
    inline bool (*AFortWeapon_HandlePendingDestroy)(AFortWeapon* This) = nullptr;
    inline int32_t IFortInventoryOwnerInterface_GetWorldInventoryIndex = -1;
    inline int32_t IFortInventoryOwnerInterface_RemoveInventoryItemIndex = -1;
    inline int32_t IFortInventoryOwnerInterface_ModDurabilityIndex = -1;
    // 8.50 (CL-6058028): the player controller's (0x16F8F60, 0x16F8ED0) pass the pickup to the game state's
    // OnPickupPreGivenToPlayer / OnPickupPostGivenToPlayer (slots 0x11E, 0x11F), which ask its mutators. Finder::ResolvePickupGivenLive.
    inline int32_t IFortInventoryOwnerInterface_OnPickupPreGivenIndex = -1;
    inline int32_t IFortInventoryOwnerInterface_OnPickupPostGivenIndex = -1;
    // The game state's two slots those call (8.50: 0x11E, 0x11F), found with them.
    inline int32_t AFortGameStateAthena_OnPickupPreGivenToPlayerIndex = -1;
    inline int32_t AFortGameStateAthena_OnPickupPostGivenToPlayerIndex = -1;
    // AFortAthenaMutator's FortGameStateAthena_OnPickupPostGivenToPlayer (15.20 slot 0x13D), which the second asks. Found with them.
    inline int32_t AFortAthenaMutator_OnPickupPostGivenToPlayerIndex = -1;
    // 8.50: AFortGameModeAthena's (0xFA3A20, slot 0x190): StartingItems, then each mutator's
    // FortGameModeAthena_GetInventoryOverride. Finder::ResolveGetStartingItemsLive.
    inline int32_t AFortGameModeZone_GetStartingItemsIndex = -1;
    // The game mode's UpdateVoiceChatChannel (Core's name; 11.01 slot 0x184, 0x16FB0D0). Finder::ResolveVoiceChatChannelLive.
    inline int32_t AFortGameModeZone_UpdateVoiceChatChannelIndex = -1;
    // 9.01: Wick's Bounty's FortGameStateAthena_OnClientPawnLoaded (slot 0x116, 0x110ABF0). Finder::ResolveWaxOnClientPawnLoadedLive.
    inline int32_t AFortAthenaMutator_Wax_OnClientPawnLoadedIndex = -1;
    // AFortAthenaVehicle::ForceSeatSinglePawn (9.30 CL-7095426 slot 0x10B, 0x10CF850). Finder::VehicleForceSeatSinglePawnSlot.
    inline int32_t AFortAthenaVehicle_ForceSeatSinglePawnIndex = -1;
    // 13.00+ (CL-13649278, 13.20), found by Finder::ResolveVehicleDamageableParts:
    // AFortAthenaVehicle::OnRep_DamageableParts(const TArray<FVehicleDamageablePart>& Prev) (0x1D0F1A0, 0x1D895A0). It reads
    // Prev at every index of DamageableParts.
    inline void (*AFortAthenaVehicle_OnRep_DamageableParts)(AFortAthenaVehicle* This, const FScriptArray& Prev) = nullptr;
    // AFortAthenaVehicle::SetupToggleableShapeCollision (slot 0x17C, 0x1D138E0), from BeginPlay.
    inline int32_t AFortAthenaVehicle_SetupToggleableShapeCollisionIndex = -1;
    // The bool(const FHitResult&) HandleDamaged asks before it starts a fuel leak (slot 0x1C9, returns false).
    inline int32_t AFortAthenaVehicle_FuelLeakCheckIndex = -1;
    // IFortVehicleInterface::GetVehicleConfigs's slot (3), and the interface's offset in the vehicle (+0x3B0).
    inline int32_t IFortVehicleInterface_GetVehicleConfigsIndex = -1;
    inline int32_t AFortAthenaVehicle_VehicleInterfaceOffset = 0;
    inline int32_t UObject_NeedsLoadForServerIndex = -1;
    inline int32_t UNetDriver_IsLevelInitializedForActorIndex = -1;
    inline int32_t UNetConnection_TickIndex = -1;
    inline int32_t UNetConnection_IsNetReadyIndex = -1;
    inline int32_t UNetConnection_ClientHasInitializedLevelForIndex = -1;
    inline int32_t UNetConnection_FlushDormancyIndex = -1;
    inline int32_t UChannel_CloseIndex = -1;
    inline int32_t UChannel_SendBunchIndex = -1;
    inline int32_t UChannel_StartBecomingDormantIndex = -1;
    inline int32_t UPackageMap_WriteObjectIndex = -1;
    inline int32_t AActor_GetVelocityIndex = -1;
    inline int32_t AActor_GetNetPriorityIndex = -1;
    inline int32_t AActor_GetNetDormancyIndex = -1;
    inline int32_t AActor_IsNetRelevantForIndex = -1;
    inline int32_t AActor_IsRelevancyOwnerForIndex = -1;
    inline int32_t AActor_GetNetOwnerIndex = -1;
    inline int32_t AActor_ForceNetUpdateIndex = -1;
    inline int32_t AController_GetViewTargetIndex = -1;
    inline int32_t APlayerController_SendClientAdjustmentIndex = -1;
    inline int32_t AGameNetworkManager_IsInLowBandwidthModeIndex = -1;
    inline int32_t UEngine_GetMaxTickRateIndex = -1;
    inline int32_t UEngine_InitIndex = -1;
    inline int32_t UConsole_ConsoleCommandIndex = -1;
    inline int32_t UConsole_InputKeyIndex = -1;
    inline int32_t APlayerController_ConsoleKeyIndex = -1;
    inline int32_t APlayerController_SendToConsoleIndex = -1;
    inline int32_t APlayerController_AddCheatsIndex = -1;
    // APlayerController::AddCheats itself (the engine's, from PlayerController's own vtable), for the Super::AddCheats call
    // of AFortPlayerController::AddCheats, which 4.2 compiles out (Finder::ResolvePlayerControllerCheats).
    inline void (*APlayerController_AddCheats)(APlayerController* This, bool bForce) = nullptr;
    // UCheatManager::InitCheatManager's slot: the virtual APlayerController::AddCheats calls on the cheat manager it made
    // (10.40 0x79, 12.00 and 12.61 0x7E, 21.40 0x88; Finder::ResolveInitCheatManager).
    inline int32_t UCheatManager_InitCheatManagerIndex = -1;
    inline int32_t UAssetManager_GetPrimaryAssetDataListIndex = -1;
    inline int32_t AFortPlayerController_PushToTalkPressedIndex = -1;
    inline int32_t AFortPlayerController_PushToTalkReleasedIndex = -1;
    // Client, the building edit's input (Finder::ResolveEditActions). A method pointer of a class without virtual bases:
    // the function and the adjustment of this. UInputComponent::BindAction<AFortPlayerController> takes it by reference.
    struct FInputActionMethod
    {
        void* Function = nullptr;
        int64_t ThisAdjustment = 0;
    };
    inline void* (*UInputComponent_BindAction)(void* This, FName ActionName, int32_t KeyEvent, void* Object, const FInputActionMethod* Method) = nullptr;
    inline void (*AFortPlayerController_SetupInputComponent)(void* This) = nullptr;
    inline int32_t AFortPlayerController_SetupInputComponentIndex = -1;
    inline void* AFortPlayerController_OnExitEditModeKeyPressed = nullptr;
    // AFortPlayerController::EditModeInputComponent (unreflected).
    inline ptrdiff_t AFortPlayerController_EditModeInputComponentOffset = -1;
    // The edit mode component's select action: "EditSelect", "Fire" on the oldest builds.
    inline const wchar_t* AFortPlayerController_EditSelectAction = nullptr;
    // LocalOnEditActionEnd has the game's own Confirm Edit on Release: it may have left edit mode already.
    inline bool AFortPlayerController_bEditActionEndConfirms = false;
    inline int32_t APlayerController_ConsoleCommandIndex = -1;
    inline int32_t IConsoleManager_ForEachConsoleObjectThatStartsWithIndex = -1;
    inline int32_t IConsoleManager_FindConsoleVariableIndex = -1;
    inline int32_t UProperty_GetCPPTypeIndex = -1;
    inline int32_t UStruct_InitializeStructIndex = -1;
    inline int32_t UStruct_DestroyStructIndex = -1;
    inline int32_t UMcpProfile_PrepareRequestIndex = -1;
    inline bool UMcpProfile_PrepareRequestTakesObject = false; // 1.8.1/1.8.2: PrepareRequest(IHttpRequest&, uint32)
    inline int32_t FUniqueNetId_IsValidIndex = -1;
    inline int32_t FUniqueNetId_ToStringIndex = -1;
    inline int32_t AGameModeBase_LoginIndex = -1;

    inline ptrdiff_t UEngine_WorldList = -1;
    inline ptrdiff_t UEngine_NetworkFailureEvent = -1;
    inline ptrdiff_t UWorld_NextSwitchCountdown = -1;
    inline ptrdiff_t FWorldContext_ThisCurrentWorld = -1;
    inline ptrdiff_t UGameInstance_WorldContext = -1;
    inline ptrdiff_t FMcpServiceConfig_ServicePermissions = -1;
    // The size of one of them; -1 where it isn't read.
    inline int32_t FMcpServiceConfig_ServicePermissionSize = -1;
    inline ptrdiff_t FGameServiceMcp_ServiceConfig = -1;
    inline ptrdiff_t FOnlineSubsystemMcp_McpGameService = -1;
    inline ptrdiff_t UMcpProfileGroup_McpSubsystem = -1;
    // 8.40+: UMcpProfileGroup::Mcp (FMcpProfileOSSAccess*), which holds the subsystem; -1 before.
    inline ptrdiff_t UMcpProfileGroup_Mcp = -1;
    inline ptrdiff_t UMcpProfileGroup_CredentialsAccountId = -1;
    inline ptrdiff_t FProfileHttpRequest_Profile = -1;
    inline ptrdiff_t FProfileHttpRequest_HttpRequest = -1;
    inline ptrdiff_t FProfileHttpRequest_ContextCredentials = -1;
    inline ptrdiff_t FProfileHttpRequest_ResponseType = -1;
    inline ptrdiff_t FWorldContext_RunAsDedicated = -1;
    inline ptrdiff_t FOnlineSubsystemImpl_bForceDedicated = -1;
    inline ptrdiff_t UNetDriver_GuidCache = -1;
    inline ptrdiff_t UNetDriver_bIsPeer = -1;
    inline ptrdiff_t UNetDriver_NetTag = -1;
    inline ptrdiff_t UNetDriver_DebugRelevantActors = -1;
    inline ptrdiff_t UNetDriver_LastPrioritizedActors = -1;
    inline ptrdiff_t UNetDriver_LastRelevantActors = -1;
    inline ptrdiff_t UNetDriver_LastSentActors = -1;
    inline ptrdiff_t UNetDriver_LastNonRelevantActors = -1;
    inline ptrdiff_t UNetDriver_DestroyedStartupOrDormantActors = -1;
    // The map's values are the FActorDestructionInfos themselves up to 3.2, TUniquePtr<FActorDestructionInfo> from 3.3.
    inline bool UNetDriver_DestroyedStartupOrDormantActorsIsUnique = false;
    inline ptrdiff_t UNetDriver_ReplicationFrame = -1;
    inline ptrdiff_t UNetDriver_NetworkObjects = -1;
    inline ptrdiff_t UNetConnection_State = -1;
    inline ptrdiff_t UNetConnection_QueuedBits = -1;
    inline ptrdiff_t UNetConnection_TickCount = -1;
    inline ptrdiff_t UNetConnection_TimeSensitive = -1;
    inline ptrdiff_t UNetConnection_Channels = -1;
    // Channels is UChannel* [MAX_CHANNELS] up to 2.4 and a TArray<UChannel*> (sized by MaxChannelSize) from 2.4.2.
    inline bool UNetConnection_ChannelsIsArray = false;
    inline ptrdiff_t UNetConnection_ActorChannels = -1;
    inline ptrdiff_t UNetConnection_DormantReplicatorMap = -1;
    inline ptrdiff_t UNetConnection_DestroyedStartupOrDormantActors = -1;
    inline ptrdiff_t UNetConnection_ClientWorldPackageName = -1;
    inline ptrdiff_t UNetConnection_ClientVisibleLevelNames = -1;
    inline bool UNetConnection_ClientVisibleLevelNamesIsSet = false;
    inline ptrdiff_t UChannel_Bits = -1;
    inline ptrdiff_t FArchive_ArIsError = -1;
    inline uint32_t FArchive_ArIsErrorMask = 0;
    inline ptrdiff_t FBitWriter_Num = -1;
    inline ptrdiff_t FOutBunch_Size = -1;
    inline ptrdiff_t FOutBunch_bClose = -1;
    inline ptrdiff_t FOutBunch_bDormant = -1;
    inline ptrdiff_t FOutBunch_bReliable = -1;
    // The flags' bits: 1 where they are bool bytes (1.1, 1.2), their bits in the shared flag byte on 1.7.2.
    inline uint32_t FOutBunch_bCloseMask = 0;
    inline uint32_t FOutBunch_bDormantMask = 0;
    inline uint32_t FOutBunch_bReliableMask = 0;
    // 4.22's networking (7.20): EChannelCloseReason CloseReason, after the flag bytes. -1 before it.
    inline ptrdiff_t FOutBunch_CloseReason = -1;
    inline ptrdiff_t UChannel_ChIndex = -1;
    inline ptrdiff_t FFrame_Object = -1;
    inline ptrdiff_t FFastArraySerializer_IDCounter = -1;
    // 5.0: CachedNumItems, then CachedNumItemsToConsiderForWriting (int32 each), for the inlined MarkArrayDirty.
    inline ptrdiff_t FFastArraySerializer_CachedNumItems = -1;
    inline ptrdiff_t AFortPlayerController_InventoryOwnerInterface = -1;
    // AFortPlayerController::InventoryChangedEvents (unreflected): the World inventory's, the first of the array.
    inline ptrdiff_t AFortPlayerController_InventoryChangedEvents = -1;
    inline ptrdiff_t UAbilitySystemComponent_GameplayTagAssetInterface = -1;
    inline int32_t IGameplayTagAssetInterface_HasAllMatchingGameplayTagsIndex = -1;
    inline int32_t IGameplayTagAssetInterface_GetOwnedGameplayTagsIndex = -1;
    inline int32_t (*UFortLootLevel_GetItemLevel)(const void* LootLevelData, int32_t WorldLevel) = nullptr;
    inline uintptr_t ABuildingSMActor_PostUpdate = 0;
    inline int32_t ABuildingSMActor_PostUpdateIndex = -1;
    inline bool ABuildingSMActor_bPostUpdateStripped = false;
    inline void (*ABuildingSMActor_SelectMeshSet)(void* This, int32_t LootTier) = nullptr;
    inline int32_t ABuildingSMActor_SetMeshSetIndex = -1;
    inline int32_t ABuildingContainer_IsAlreadySearchedIndex = -1;
    inline int32_t ABuildingContainer_SpawnLootIndex = -1;
    // Whether the game's SpawnLoot call (the container's ServerOnAttemptInteract) passes an EFortPickupSourceTypeFlag
    // after the searcher (7.10 on: "mov r8b, 4", Container), and then an EFortPickupSpawnSource (7.20 on: "xor r9d,
    // r9d", Unset).
    inline bool ABuildingContainer_bSpawnLootTakesSourceTypeFlag = false;
    inline bool ABuildingContainer_bSpawnLootTakesSpawnSource = false;
    // ModifyLootDrops, OnPickupSpawn the slot after it: SpawnLoot's next slot up to 7.20, the one after that from 7.30
    // (AllowsContainerItemCacheLootDrops comes between).
    inline int32_t ABuildingContainer_ModifyLootDropsIndex = -1;
    inline int32_t ABuildingContainer_HideContainerIndex = -1;
    // ABuildingContainer::OnCeaseRelevant, the stub SetContainerSearched ends on (HideContainer's index + 5); -1 where
    // the build has no such call.
    inline int32_t ABuildingContainer_OnCeaseRelevantIndex = -1;
    inline int32_t ABuildingContainer_InitializeTierGroupDataIndex = -1;
    // From 11.00: rolls PotentialRandomUpgrades and puts the one that hits in SearchLootTierGroup (bRoll false: marks the
    // container rolled without one).
    inline bool (*ABuildingContainer_ApplyRandomUpgrade)(void* This, bool bRoll) = nullptr;
    inline uintptr_t ABuildingContainer_PostLoad = 0;
    inline int32_t ABuildingContainer_PostLoadIndex = -1;
    inline bool ABuildingContainer_bPostLoadStripped = false;
    inline void (*AFortWorldManager_UpdateActorRecord)(void* This, void* Building, uint8_t State, bool bForce) = nullptr;
    inline int32_t AFortPlayerStateZone_ModifyStatIndex = -1;
    inline int32_t ABuildingSMActor_AttemptSpawnResourcesIndex = -1;
    inline int32_t ABuildingSMActor_DetermineMaxResourcesToSpawnIndex = -1;
    inline int32_t ABuildingSMActor_GetMaximumQuotaLevelBoundIndex = -1;
    inline int32_t ABuildingSMActor_ClearAnimatingMIDsIndex = -1;
    inline uintptr_t ABuildingSMActor_ClearAnimatingMIDs = 0;
    inline void* (*AFortWorldManager_GetTileRecord)(AFortWorldManager* This, void* TileInfo, int32_t TileIndex, void* OutLevelIndices) = nullptr;
    inline ptrdiff_t AFortWorldManager_LootRandomList = -1;
    inline int32_t AFortAIPawn_HandleDeathIndex = -1;
    inline void (*UFortAIEncounterInfo_TryUpgradeSpawnGroup)(void* This, const void* GroupGuid, bool bForEnemySpawner) = nullptr;
    inline int32_t (*UFortAISpawnGroup_GetSpawnGroupCost)(void* SpawnGroup, const void* Upgrade, float DifficultyLevel, int32_t NumPlayers) = nullptr;
    inline void (*FFortAISpawnGroupUpgrade_PickPawnUpgrade)(const void* Upgrade, const void* EnemyTags, int32_t NumPlayers, void* OutPawnUpgrade) = nullptr;
    inline ptrdiff_t FFrame_Code = -1;
    // FFrame::Locals, right after Code (Epic's FFrame: Node, Object, Code, Locals): the frame ProcessEvent copied a native's
    // parameters into.
    inline ptrdiff_t FFrame_Locals = -1;
    // FFrame::MostRecentPropertyAddress, after Locals and MostRecentProperty (+0x38 in 11.31 and 13.20).
    inline ptrdiff_t FFrame_MostRecentPropertyAddress = -1;
    inline ptrdiff_t FFrame_PropertyChainForCompiledIn = -1;
    inline ptrdiff_t UChannel_NumOutRec = -1;
    inline ptrdiff_t UActorChannel_RelevantTime = -1;
    inline ptrdiff_t UActorChannel_LastUpdateTime = -1;
    // 3.0: UActorChannel::LastUpdateTime is a TMap<TWeakObjectPtr<AActor>, double> on the connection instead.
    inline ptrdiff_t UNetConnection_LastUpdateTimes = -1;
    inline ptrdiff_t UActorChannel_Bits = -1;
    inline ptrdiff_t FObjectReplicator_OwningChannel = -1;
    inline ptrdiff_t AActor_NetDormancy = -1;
    inline ptrdiff_t AActor_bActorInitialized = -1;
    inline uint32_t AActor_bActorInitializedMask = 0;
    inline ptrdiff_t ULevel_bIsAssociatingLevel = -1;
    inline ptrdiff_t AFortPlayerStateOutpost_bIsOutpostOwner = -1;
    inline uint32_t AFortPlayerStateOutpost_bIsOutpostOwnerMask = 0;
    inline uint32_t ULevel_bIsAssociatingLevelMask = 0;
    inline ptrdiff_t UWorld_TimeSeconds = -1;
    inline ptrdiff_t UConsole_AutoCompleteList = -1;
    inline ptrdiff_t UConsole_bIsRuntimeAutoCompleteUpToDate = -1;
    inline ptrdiff_t UConsole_AutoCompleteTree = -1;
    inline ptrdiff_t UConsole_ConsoleSettings = -1;

    // FTimerManager::ResolveNatives, from UKismetSystemLibrary::K2_SetTimerDelegate: the timer manager pointers
    // UWorld::GetTimerManager reads (the owning game instance's, else the world's own) and FTimerManager::
    // InternalSetTimer(InOutHandle, FTimerUnifiedDelegate&&, InRate, InbLoop, InFirstDelay).
    inline ptrdiff_t UGameInstance_TimerManager = -1;
    inline ptrdiff_t UWorld_TimerManager = -1;
    inline void (*FTimerManager_InternalSetTimer)(void* TimerManager, void* InOutHandle, void* InDelegate, float InRate, bool InbLoop, float InFirstDelay) = nullptr;
    // Finder::ResolveInternalClearAllTimersLive.
    inline void (*FTimerManager_InternalClearAllTimers)(void* TimerManager, const void* Object) = nullptr;

    // FTickFunction::ResolveNatives, from FTickTaskManager::Get (the "dumpticks" command its constructor registers):
    // FTickFunction's RegisterTickFunction(ULevel*), UnRegisterTickFunction() and SetTickFunctionEnable(bool), and its
    // bRegistered (a byte from 3.x, Mask 0; a bit of +0xC's bitfield before, 1.8.1's 0x40).
    inline void (*FTickFunction_RegisterTickFunction)(void* This, void* Level) = nullptr;
    inline void (*FTickFunction_UnRegisterTickFunction)(void* This) = nullptr;
    inline void (*FTickFunction_SetTickFunctionEnable)(void* This, bool bInEnabled) = nullptr;
    inline ptrdiff_t FTickFunction_bRegistered = -1;
    inline uint8_t FTickFunction_bRegisteredMask = 0;
    // 10.20 (CL-8456527, UE 4.24's FTickFunction): the TUniquePtr<FInternalData> holding bRegistered (+0x20); -1 before.
    inline ptrdiff_t FTickFunction_InternalData = -1;

    // UAbilitySystemComponent::ResolveNatives: the ability system's unreflected OnActiveGameplayEffectAddedDelegateToSelf
    // (FActiveGameplayEffectsContainer::AddActiveGameplayEffectGrantedTagsAndModifiers broadcasts it last: 1.8.1 +0x2C0,
    // 3.2 +0x2D0, 4.4 +0x220, 5.0 +0x220, 5.21-5.40 +0x210) and FActiveGameplayEffectsContainer::
    // RegisterGameplayAttributeEvent(FGameplayAttribute Attribute), the FindOrAdd on AttributeChangeDelegates that
    // InternalUpdateNumericalAttribute broadcasts (the attribute goes by pointer to a copy the callee destroys).
    inline ptrdiff_t UAbilitySystemComponent_OnActiveGameplayEffectAddedDelegateToSelf = -1;
    // UAbilitySystemComponent::OnGameplayEffectAppliedDelegateToSelf, two delegates before OnActiveGameplayEffectAdded
    // DelegateToSelf (...ToTarget between them): ApplyGameplayEffectSpecToSelf broadcasts it for every effect applied,
    // instant ones too (10.40 0x32DA650: lea rcx, [r12+1A0h]; call Broadcast; then the instigator's +1B8h).
    inline ptrdiff_t UAbilitySystemComponent_OnGameplayEffectAppliedDelegateToSelf = -1;
    // The delegate right after it: the instigator's, for every effect it applies to anyone.
    inline ptrdiff_t UAbilitySystemComponent_OnGameplayEffectAppliedDelegateToTarget = -1;
    // AFortMission::LastTier, LastWaveComplete right after it (unreflected; 21.40's names): the last wave OnWaveCompleted was called for.
    inline ptrdiff_t AFortMission_LastTier = -1;
    // Unreflected, Finder::ResolveAbilityCommittedCallbacksLive: UAbilitySystemComponent::AbilityCommittedCallbacks, which its
    // virtual NotifyAbilityCommit broadcasts (6.21 +0x2B8, 8.30 +0x2A0, 11.11 +0x278). Finder::ResolveReplicatedTargetDataLive
    // (8.30 on): AbilityTargetDataMap (8.30 +0x560, 11.11
    // +0x538); and FAbilityReplicatedDataCache's TargetData (+8, after its vtable) and TargetSetDelegate (8.51 to 15.50 +0x40,
    // 7.40 +0x38), -1 where ServerSetReplicatedTargetData doesn't broadcast it there.
    inline ptrdiff_t UAbilitySystemComponent_AbilityCommittedCallbacks = -1;
    inline ptrdiff_t UAbilitySystemComponent_AbilityTargetDataMap = -1;
    inline ptrdiff_t FAbilityReplicatedDataCache_TargetData = -1;
    inline ptrdiff_t FAbilityReplicatedDataCache_TargetSetDelegate = -1;
    // Where a FGameplayAbilityTargetDataHandle has its Data: behind UniqueId from 8.30, at the start before it (7.40).
    inline ptrdiff_t FGameplayAbilityTargetDataHandle_Data = 8;
    inline void* (*FActiveGameplayEffectsContainer_RegisterGameplayAttributeEvent)(void* This, void* Attribute) = nullptr;
    // Where the container is in the object that function takes: 0, or the container's offset in the ability system, whose own
    // RegisterGameplayAttributeEvent 16.00 has instead.
    inline ptrdiff_t FActiveGameplayEffectsContainer_RegisterGameplayAttributeEventOwner = 0;
    // UWorld::AddOnActorSpawnedHandler: the world's unreflected OnActorSpawned, which UWorld::SpawnActor broadcasts last
    // (1.8.1 +0x390, 3.2, 4.4 and 5.0-5.40 +0x3E0).
    inline ptrdiff_t UWorld_OnActorSpawned = -1;
    // AFortGameplayEffectDeliveryActor::OnExplodedDelegate (21.40's name), unreflected (4.10 +0x4F0, 5.41 and 6.00 +0x4A8, 7.40 +0x4D0, 8.51 and 9.41 +0x3F0, 10.40 +0x3C8).
    inline ptrdiff_t AFortGameplayEffectDeliveryActor_OnExplodedDelegate = -1;

    // From 5.40 (The Getaway), Finder::ResolveSpecialActorReplicationLive: the game state's special actor list, which
    // every client's map and compass draw (AFortSpecialActorReplicationInfo::AddActorToReplicationList and
    // RemoveActorFromReplicationList(FName UniqueID)), and the constructor and destructor of what Add takes.
    inline int32_t (*AFortSpecialActorReplicationInfo_AddActorToReplicationList)(AFortSpecialActorReplicationInfo* This, const FSpecialActorInitData* InitData) = nullptr;
    inline void (*AFortSpecialActorReplicationInfo_RemoveActorFromReplicationList)(AFortSpecialActorReplicationInfo* This, FName UniqueID) = nullptr;
    inline FSpecialActorInitData* (*FSpecialActorInitData_FSpecialActorInitData)(FSpecialActorInitData* This) = nullptr;
    inline void (*FSpecialActorInitData_Destructor)(FSpecialActorInitData* This) = nullptr;
    // AFortAthenaExitCraftSpawner's unreflected OnExitCraftSpawned, its first member (5.40 and 5.41 +0x328, after AActor).
    inline ptrdiff_t AFortAthenaExitCraftSpawner_OnExitCraftSpawned = -1;
    // Its unreflected DestroyBuildingActorHandle (5.40 +0x370): the handle its BeginPlay sets DestroyBlockingActors'
    // timer with, Finder::DestroyBlockingActorsBinds.
    inline ptrdiff_t AFortAthenaExitCraftSpawner_DestroyBuildingActorHandle = -1;

    // From 6.00 (dynamic foundations, the floating island's), Finder::ResolveBuildingFoundationLive, off
    // ABuildingFoundation::PostUpdate (6.00 0xD11960): SelectAndSetupMyBuildingLevel(RandomList) (0xD142E0, which picks
    // the plot's level and streams it in), and the unreflected bTransformSet and bPostUpdateCalled bits (21.40's names;
    // 6.00 +0xBB1 masks 8 and 4). The bits' byte, as DefineNativeBitfield reads a uint32 from it.
    inline bool (*ABuildingFoundation_SelectAndSetupMyBuildingLevel)(ABuildingFoundation* This, FFortBuildingRandomList* RandomList) = nullptr;
    inline ptrdiff_t ABuildingFoundation_bTransformSet = -1;
    inline uint32_t ABuildingFoundation_bTransformSetMask = 0;
    inline ptrdiff_t ABuildingFoundation_bPostUpdateCalled = -1;
    inline uint32_t ABuildingFoundation_bPostUpdateCalledMask = 0;
    // From 9.30 (not 9.00): ABuildingFoundation::PostUpdate returns at once when bPostUpdateCalled is already set.
    inline bool ABuildingFoundation_bPostUpdateReturnsIfCalled = false;

    // From 6.20 (the Playground's leaderboards), off UFortPlaysetItemDefinition::SpawnOrGetMinigameScoreRegistry's native
    // (6.21 0xDE8E40): the registry's record of a score by name (6.21 0x1092680, 6.20's in the same place), which seeds the
    // playset's HighScorePresets rows. On the authority it adds the entry (the name, the score, the time, bHasScore),
    // marks it dirty and puts it in the high scores; true when it ranks there.
    inline bool (*AFortMinigameScoreRegistry_RecordScore)(UObject* This, const FString& PlayerName, float Score) = nullptr;

    // From 7.40 (Creative's creature spawner), Finder::ResolveEncounterOverrideCategoryLive: the build's own helper that
    // adds an encounter difficulty option's category option to an FFortEncounterSettings' InjectedOverrideCategories
    // (8.20 0x11CD310, 8.00 0x10B6EA0; not named in 21.40's PDB): the option class's default object makes the category
    // option (an instance of its CategoryClass), which goes on the end of the array. UFortKismetLibrary::
    // ApplyEncounterOptionOverridesFromWaveDataToEncounterSettings calls it for each override its wave data has.
    inline void (*FFortEncounterSettings_InjectOverrideCategory)(UClass* OptionClass, void* EncounterSettings) = nullptr;

    // From 8.40 (Food Fight: Deep Fried), Finder::ResolveFillFloorSetCapHeightLive: ABuildingFillFloor::SetCapHeight
    // (8.40 0xEA91B0), the one callee of the Fill mutator's OnPlaylistLoaded native (0xFE9F00) that starts by writing its
    // float argument to CapHeight ("movss dword ptr [rcx+708h], xmm1").
    inline void (*ABuildingFillFloor_SetCapHeight)(void* This, float NewCapHeight, bool bUpdateSpeedToPreserveTime) = nullptr;
    // 16.00 on, where SetCapHeight is inlined: what it does after writing CapHeight (0x449B45C).
    inline void (*ABuildingFillFloor_UpdateForCapHeight)(void* This) = nullptr;

    // From 3.5 (vending machines), Finder::ResolveItemCollectorSelectionSetupLive, off the collector's BeginPlay (6.21
    // slot 0x5F, 0xD52510): FinishItemSelectionSetup (6.21 0xD5B380), the client half the builds keep: it unbinds the
    // playlist-tables delegate, sets bHasFinishedSelectionSetup and picks the first active input. BeginPlay calls it at
    // once when the playlist's tables are applied (the call Core redirects), else binds it to their delegate.
    inline void (*ABuildingItemCollectorActor_FinishItemSelectionSetup)(UObject* This) = nullptr;
    // 11.00+: FinishItemSelectionSetup is virtual (slot 0x145); BeginPlay jumps to the slot.
    inline int32_t ABuildingItemCollectorActor_FinishItemSelectionSetupIndex = -1;

    // From 7.00 (Creative), Finder::ResolveCreativeLive. The island's level record and its cloud save:
    // ULevelSaveRecord::ReadFromBuffer (7.00 0x1089B60, ReadFromDisk's 0x1069320 call with the file's bytes; it reads
    // them through ReadFromArchive 0x10898F0), and UFortLevelSaveComponent's cloud save (0xF5ADB0, the function that logs
    // "Unable to start cloud save. Authority=%s, Busy=%s"): the plot, its owner and bCheckin (false: the sidecar's upload,
    // true: its checkin). USidecarSys's meta setter (0x2DF5C40, called by the save for "serialized-at" and the actor
    // counts) adds the file to the sidecar's FileInfoMap as it sets the key.
    inline bool (*ULevelSaveRecord_ReadFromBuffer)(UObject* This, const TArray<uint8_t>& Buffer) = nullptr;
    inline void (*UFortLevelSaveComponent_CloudSave)(UObject* This, UObject* Plot, const FUniqueNetIdRepl& UserId, bool bCheckin) = nullptr;
    // 7.10 (CL-4667333): the cloud save reads the plot and its owner from the component and takes only bCheckin:
    // bool (UObject* This, bool bCheckin).
    inline bool UFortLevelSaveComponent_CloudSaveTakesCheckinOnly = false;
    // 7.30 (CL-4834550, 0x1096430): bool (UObject* This, ESaveOperation Operation), the plot and its owner the
    // component's (mov r13d, edx). 7.40 (CL-5046157, 0x10BE800) to 9.00 take the record already written out:
    // bool (UObject* This, TArray<uint8>* Data, ESaveOperation Operation) (mov r12d, r8d; 8.20 0x11EEC30, 8.50 0x135B850,
    // 9.00 0x13FD4A0), the buffer from ULevelSaveBaseComponent_SaveLevelRecordToBuffer (8.20 0x133EC80: false without a
    // valid record), as the periodic save (8.20 0x11EDB60) and EndPlay (0x11D4F40) call them. 12.21 (0x1DD15D0) to 13.20
    // (0x23E8C10) take the same, from another prologue.
    namespace ESaveOperation
    {
        inline constexpr uint32_t Save = 0;
        inline constexpr uint32_t SaveAndCheckIn = 1;
        // EndPlay's for a volume in a game (ReadOnly): the file checked in unsaved ("Unlocking level record"). Gone by 11.21,
        // where the save only asks whether it is 1 and EndPlay (0x1834B80; 13.00 0x2347C30) passes 1 in a game too.
        inline constexpr uint32_t CheckIn = 2;
    }
    inline bool UFortLevelSaveComponent_CloudSaveTakesOperation = false;
    inline bool UFortLevelSaveComponent_CloudSaveTakesData = false;
    inline bool UFortLevelSaveComponent_CloudSaveKnowsCheckIn = false;
    inline bool (*ULevelSaveBaseComponent_SaveLevelRecordToBuffer)(UObject* This, TArray<uint8_t>& Data) = nullptr;
    inline void (*USidecarSys_SetMeta)(UObject* This, const FString& AppName, const FString& FilePath, const FString& Key, const FString& Value) = nullptr;
    // From 7.00: AFortPlayerControllerAthena::ServerLoadPlotForPortal_Implementation (0xC65E80, slot 0x3E6), the game's
    // own load of a plot into a rift: the call Core redirects to AFortAthenaCreativePortal::LoadPlotForUser is in it.
    // And the plot item's id getter it uses (UMcpItem's virtual, slot 0x83 on 7.00), which names the island's file.
    inline void (*AFortPlayerControllerAthena_ServerLoadPlotForPortal)(UObject* This, UObject* Portal, const FString& PlotItemId) = nullptr;
    inline int32_t UMcpItem_GetItemIdIndex = -1;
    // From 7.00 (Creative), AFortPlayerControllerAthena::HookCreativeVTables. The player's island link
    // (CreativePlotLinkedVolume) setter, the function that binds the controller's OnMinigameVolumeStateChanged to the
    // island (7.00 0xC67A90, 7.10 0xC866B0, 7.20 0xD63370): every build keeps only its EndPlay call with null, the
    // server's calls with an island are stripped. And the rift refresh it ends with for the old island's rifts (7.00
    // 0xBCBBB0, 7.10 0xBE3800: VolumeDisplayName, bPortalOpen and CurrentPopulation, the controllers linked to the rift's
    // island); its name isn't in the 21.40 exports.
    inline void (*AFortPlayerControllerAthena_SetCreativePlotLinkedVolume)(UObject* This, UObject* Volume) = nullptr;
    inline void (*AFortAthenaCreativePortal_RefreshPortal)(UObject* This) = nullptr;
    // From 7.00 (Creative), AFortPlayerControllerAthena::HookCreativeVTables. UMcpProfile::GetStat (0x9530D0: the profile
    // state's stat by name, a TSharedPtr<FJsonValue> returned through OutValue), the call the creative profile's plot
    // permissions getter (0x1132C70) makes with "creative_plot_permissions"; and the offset of UMcpProfile's
    // ItemsUpdatedDelegate (+0xF8), the delegate UMcpProfile::HandleProfileUpdate (0x955BE0) broadcasts last.
    inline void* (*UMcpProfile_GetStat)(const UMcpProfile* This, void* OutValue, const FString& StatName) = nullptr;
    inline ptrdiff_t UMcpProfile_ItemsUpdatedDelegate = -1;
    // 8.20 (CL-5625478) keeps ItemsUpdatedDelegate in an unreflected object the profile points to: HandleProfileUpdate
    // (0xBBFEC0) passes [profile+0xE8] to 0xBB3030, which broadcasts +0x108 of it last (add rcx, 108h; jmp 0x3135A0).
    // UMcpProfile_ItemsUpdatedDelegate is then the offset inside that object. -1 where the delegate is the profile's own.
    inline ptrdiff_t UMcpProfile_ItemsUpdatedDelegateHolder = -1;
    // From 8.20 the holder's delegate is the changed stats' (10.10: HandleProfileUpdate 0xBDDE90 broadcasts it only when
    // its context's stat set, filled by statModified, isn't empty). Changed items go to the profile's own virtual
    // (10.10 slot 0x55, 0xBD0E10: lea rsi, [rcx+0F8h], then the broadcast), which broadcasts the profile's multicast
    // delegate at this offset with (changed items, profile id). -1 where it wasn't decoded.
    inline ptrdiff_t UMcpProfile_ItemsChangedDelegate = -1;
    // From 7.00 (Creative), AFortPlayerControllerAthena::HookCreativeVTables: what an island's load runs on and with, the
    // way the game's own loads and resets do (UFortLevelSaveComponent::BeginRestrictedPlotLoad 0xF363B0,
    // AFortVolumeManager::ResetVolumeAndLevelRecord 0xDA0E70). AFortVolume::GetTaskQueue (0xD8F7A0; 7.10 0xDB2400), the
    // reset's first call; UAsyncTaskQueue::Add (0xBA90E0; 7.10 0xBBED60: the owner's weak pointer and the step's
    // delegate, both by reference), the call the reset makes once per step, the one of them that makes an object;
    // UAsyncTaskQueue's start (0xBADE10; 7.10 0xBC3E90: cmp qword ptr [rcx+CurrentTask], 0; je ExecuteNextTask), the
    // queue's ExecuteNextTask being the function that binds "&UAsyncTaskQueue::OnAsyncTaskFinished" (0xBADFD0).
    inline UObject* (*AFortVolume_GetTaskQueue)(UObject* This) = nullptr;
    // 10.00 (CL-7704164) rewrites the queue as 21.40 has it: no UAsyncTask and no CurrentTask, the steps' delegates in a
    // TQueue (tail +0x30, head +0x38) and bIsExecuting (+0x28). Add (0x10FC210) takes the step's delegate alone, by
    // reference (the reset 0x14112A0 destroys its own after each call), and copies it into a new node; the start
    // (0x1100690: cmp byte ptr [rcx+28h], 0; jnz; mov byte ptr [rcx+28h], 1; jmp ExecuteNextTask 0x1100D40).
    // UAsyncTaskQueue_AddTakesOwner tells the two Adds apart.
    inline void (*UAsyncTaskQueue_Add)(UObject* This, const FWeakObjectPtr& Owner, const void* Task) = nullptr;
    inline bool UAsyncTaskQueue_AddTakesOwner = true;
    inline void (*UAsyncTaskQueue_Start)(UObject* This) = nullptr;
    // 16.00 (CL 15685441) inlines the start above and IsEmpty into their callers, so UAsyncTaskQueue has them on the queue's
    // own members: bIsExecuting (+0x28), the tail of its TQueue (+0x38, the node whose next is null when no step waits) and
    // ExecuteNextTask (0x41D830C). Only set there.
    inline void (*UAsyncTaskQueue_ExecuteNextTask)(UObject* This) = nullptr;
    inline int32_t UAsyncTaskQueue_ExecutingOffset = -1;
    inline int32_t UAsyncTaskQueue_TailOffset = -1;
    // 10.00+'s other start, the one BeginRestrictedPlotLoad calls last (10.40 0x110C4A0, 11.00 CL-9562734 0x123A500,
    // CL-9603448 0x123ABC0): OnComplete (TDelegate<void(const FAsyncTaskResult&)>, by rvalue reference; it unbinds the
    // caller's) is added to the queue's completion list (+0x40), which ExecuteNextTask runs once the queue is empty, then
    // the start as above. Found as the call of BeginRestrictedPlotLoad's that calls ExecuteNextTask itself.
    inline void (*UAsyncTaskQueue_StartWithCompletion)(UObject* This, void* OnComplete) = nullptr;
    // The game's own queue steps (each returns the dynamic delegate its end broadcasts, or null when it is done at once):
    // the volume's clear (0xD83860; 7.10 0xDA5ED0), the reset's step that returns OnFinishVolumeClear;
    // UFortLevelSaveComponent::LoadPlaysetAsync (0xF54660; 7.10 0xF7EA90, "Start playset async load for user %s,
    // cloudsave=%s."): the plot's playset loaded, then OnAsyncLoadingOfPlaysetComplete; UPlaysetLevelStreamComponent's
    // LoadPlaysetAsyncNoCallback (0x1325850; 7.10 0x1364750) and UnloadPlaysetAsyncNoCallback (0x1338210; 7.10
    // 0x13775D0), the callers of LoadPlayset ("UPlaysetLevelStreamComponent::LoadPlayset Error: no owner for %s") and
    // UnloadPlayset ("UPlaysetLevelStreamComponent::UnloadPlayset %s") that return lea rax, [rbx+disp32] after the call;
    // on 7.20 both are tail calls (0x144B740: jmp LoadPlayset; 0x145B140: mov dl, 1; jmp UnloadPlayset).
    inline void* (*AFortVolume_ClearVolumeOnServer)(UObject* This) = nullptr;
    // 7.10+ (0xF7EA90; 7.20 0x10646C0) take the playset to load, a TSoftObjectPtr<UFortPlaysetItemDefinition> by value
    // (the plot's, the payload BeginRestrictedPlotLoad binds the step with; 7.20 0x1068AF0), where 7.00 reads the plot's
    // itself: LoadPlaysetAsyncTakesPlayset, from the function keeping rdx before its first call (mov rdi, rdx).
    inline void* (*UFortLevelSaveComponent_LoadPlaysetAsync)(UObject* This, void* PlaysetToLoad) = nullptr;
    inline bool UFortLevelSaveComponent_LoadPlaysetAsyncTakesPlayset = false;
    inline void* (*UPlaysetLevelStreamComponent_LoadPlaysetAsyncNoCallback)(UObject* This) = nullptr;
    inline void* (*UPlaysetLevelStreamComponent_UnloadPlaysetAsyncNoCallback)(UObject* This) = nullptr;
    // 7.30 (CL-4834550) has no NoCallback steps: the island's own steps bind UPlaysetLevelStreamComponent::LoadPlayset
    // (0x148A5A0) as the load step, which LoadPlaysetAsyncNoCallback then holds, and UnloadPlayset (0x149A330) with a
    // true payload as the unload step (BeginRestrictedPlotLoad 0x106A880: mov byte ptr [rbx+20h], 1 at 0x106ACEC). The
    // bool's name isn't in 21.40.
    inline void* (*UPlaysetLevelStreamComponent_UnloadPlayset)(UObject* This, bool bForce) = nullptr;
    // UFortLevelSaveComponent::ResetLevelRecord (0xF5AAC0; 7.10 0xF88310, the function that sets the island file's
    // "last-reset" meta): the base's reset (0x108BBA0: the volume's playset's own record, else a new one; bValidRecord)
    // and the file's reset time. The reset's step of the same name calls it.
    inline void (*UFortLevelSaveComponent_ResetLevelRecord)(UObject* This) = nullptr;
    // ULevelSaveRecord::AddActorToSave(AActor*, const FVector&) (21.40 PDB; 13.00 0x24B9070): the actor's template and
    // instance into the record, a settings machine into its VolumeInfoActorRecords.
    inline bool (*ULevelSaveRecord_AddActorToSave)(UObject* This, AActor* Actor, const FVector& Offset) = nullptr;
    // ULevelSaveRecord's end of a read (0x1073950; 7.10 0x10A37A0; Core's name, after the reflected NotifyFinishedSpawning):
    // the records tidied after the read, the read flag cleared and OnFinishedRead broadcast (bSucceeded, else
    // "read_failed"). The other function that logs "read_failed" is ReadFromDisk.
    inline void (*ULevelSaveRecord_NotifyFinishedRead)(UObject* This, bool bSucceeded) = nullptr;
    // 10.40+ (10.40 0x171F760, 11.00 CL-9562734 0x187B9F0, CL-9603448 0x187C480): ULevelSaveBaseComponent::
    // ApplySaveToWorldAsync(bComplexShouldSpawn), the island load's last step, which BeginRestrictedPlotLoad queues after
    // the cloud load (false): ApplySaveToWorld's body (the volume manager's ApplyLevelSaveToWorld), returning the record's
    // spawn end (+0x1B8), or null with no record or once applied. The function logging "ULevelSaveBaseComponent--Ignoring
    // ApplySaveToWorld" whose address BeginRestrictedPlotLoad takes (the other is the UFunction's ApplySaveToWorld).
    inline void* (*ULevelSaveBaseComponent_ApplySaveToWorldAsync)(UObject* This, bool bComplexShouldSpawn) = nullptr;
    // UFortLevelSaveComponent::OnPlotLoadComplete (10.40 0x1623070, 11.00 CL-9562734 0x1752430, CL-9603448 0x1752C50;
    // "OnPlotLoadComplete with status: %s. ..."): the load's end (bIsLoaded, the volume's state, OnPlotLoadComplete
    // broadcast). CloudLoadFinished calls it when the volume's queue is empty; BeginRestrictedPlotLoad binds it as the
    // queue's completion for when the apply step is still queued.
    inline void (*UFortLevelSaveComponent_OnPlotLoadComplete)(UObject* This, const void* Result) = nullptr;
    // The component's flag for a load counted on AFortVolumeManager (IncrementUserIslandLoading): the intact
    // LoadPlotFromMnemonic sets it and increments (10.40 CL-9380822 +0x3C0); OnPlotLoadComplete decrements and clears it
    // (11.40 CL-11039906 0x1A7D990, +0x430). From Finder::UserIslandLoadingFlagOffset; -1 where not found.
    inline ptrdiff_t UFortLevelSaveComponent_UserIslandLoadingOffset = -1;
    // AFortVolumeManager's queue of records to spawn, TQueue<(TWeakObjectPtr<ULevelSaveRecord>, bool bComplexShouldSpawn)>:
    // the offset of its Tail (the consumer side; Head is 8 before). ApplyLevelSaveToWorld (11.00 CL-9562734 0x1548730)
    // only enqueues while Tail->NextNode is set and starts the spawn otherwise; FinishedSpawningCurrentLevelRecord
    // (0x15573F0) dequeues and starts the next. Both open with mov rax, [rcx+408h] on 11.00. -1 where not found.
    inline int32_t AFortVolumeManager_LevelRecordQueueTail = -1;
    // From 7.10 (CL-4667333; PongooDev/CoreV2#488), AFortPlayerControllerAthena::HookCreativeIslandTools: the component's
    // load of a published island by its code (0xF7EF90, the function that logs "Attempting to load plot from mnemonic
    // %s"; its BeginPlay, 0xF5E610, calls it for the featured rifts' CuratedLinkCodes): (this, the user's id, the code).
    inline void (*UFortLevelSaveComponent_LoadPlotFromMnemonic)(UObject* This, const FUniqueNetIdRepl& UserId, const FString& Mnemonic) = nullptr;
    // 11.10 (CL-9901083) keeps only its client answer (0x1773A10: "not_authorized" broadcast on OnStartPlotLoadForUser) and
    // strips the rest (11.01 0x174FD90); see UFortLevelSaveComponent::HookLoadPlotFromMnemonic. What the restored load
    // takes from the build: UFortLevelSaveComponent::ClearLevelRecordAsync (11.10 0x175F020, "Clearing level record
    // async."), AFortVolume::SetVolumeStateAsync (0x1579D00, what BeginRestrictedPlotLoad 0x175D600 queues first) and
    // UAsyncTaskQueue::IsEmpty (0x125BCB0, CloudLoadFinished's check).
    inline bool UFortLevelSaveComponent_LoadPlotFromMnemonicStripped = false;
    // 12.10 (CL-11883027): where UFortLevelSaveComponent::BeginPlay's mnemonic (an FString in its frame) sits from the
    // result it broadcasts at the inlined, stripped LoadPlotFromMnemonic (rbp-39h and rbp-29h: -0x10).
    inline ptrdiff_t UFortLevelSaveComponent_BeginPlayMnemonicFromResult = 0;
    inline void* (*UFortLevelSaveComponent_ClearLevelRecordAsync)(UObject* This) = nullptr;
    inline void* (*AFortVolume_SetVolumeStateAsync)(UObject* This, uint8_t NewState) = nullptr;
    // AFortVolume::AddActor (10.40 0x1410BC0, 12.00 0x1A73DC0, 13.00 0x2063900), from AFortVolume::FindAddActor. Null on
    // 9.41, whose AFortVolumeManager::HandleActorEnteredVolume (0x1377390) calls it.
    inline void (*AFortVolume_AddActor)(UObject* This, UObject* Actor) = nullptr;
    inline bool (*UAsyncTaskQueue_IsEmpty)(const UObject* This) = nullptr;
    // From 7.30 (CL-4834550), UFortLevelSaveComponent::HookPermissions: the end of an island's permissions change, the
    // game's own (21.40's UPlayspaceComponent_CreativeToolsPermission::OnModifyCreativePlotPermissionsComplete; 7.30
    // 0x108EE70, 7.40 0x10B6800, the function that logs "Error changing perms %s"): the MCP command's result and the new
    // permissions, which the completion delegate carries as its payload by value (the function destroys them).
    inline void (*UFortLevelSaveComponent_OnModifyCreativePlotPermissionsComplete)(UObject* This, const void* Result, void* NewPermissions) = nullptr;
}

namespace Sites
{
    struct FInlinedNetMode
    {
        uint8_t* Branch = nullptr;
        uint8_t* DemoNetDriverDisplacement = nullptr;
        uint8_t NetDriverDisplacement = 0;
    };

    inline uint8_t* PreInitRegularClient = nullptr;
    inline std::vector<uint8_t*> PreInitDedicatedServerChecks;
    inline std::vector<uint8_t*> EngineInitDedicatedServerChecks;
    inline std::vector<uint8_t*> GameEngineTickDedicatedServerChecks;
    inline std::vector<void**> ConsoleVTables;
    inline std::vector<void**> NetDriverVTables;
    inline uint8_t* ActorTickReceiveTick = nullptr;
    // From 16.00, where ReceiveTick is inlined: the arguments and the call of GetWorldSettings before it.
    inline uint8_t* ActorTickWorldSettings = nullptr;
    // From 16.10, where GetWorldSettings is inlined too: the 23 bytes that leave the world's settings in rcx.
    inline std::vector<uint8_t*> ActorTickInlinedWorldSettings;
    inline uint8_t* ShouldUseThreadingForPerformanceDedicatedCheck = nullptr;
    // 16.00 (CL-15685441): the function is inlined twice and "ONETHREAD" is part of a longer string; the branches past
    // FPlatformProcess::SupportsMultithreading that set OnlyOneThread (0xC68A59, 0x2D088DF).
    inline std::vector<uint8_t*> ShouldUseThreadingForPerformanceInlinedChecks;
    inline uint8_t* LinkerFilterClientButNotServer = nullptr;
    // 5.0 (UE 4.21): the store is mov [base+disp32], r8b-r15b (REX 88) rather than mov byte ptr [...], 1.
    inline bool LinkerFilterRegisterStore = false;
    inline std::vector<uint8_t*> ChoosePlayerStartGoalManagerCalls;
    inline std::vector<uint8_t*> AIDirectorGetCurrentCalls;
    inline uint8_t* ShouldUseIdleModeCheck = nullptr;
    inline uint8_t* ShouldUseIdleModeFalse = nullptr;
    // 5.0 (UE 4.21): ShouldUseIdleMode is inlined into FEngineLoop::Tick; the jz past bIdleMode = true (not patched:
    // its presence makes Core set t.IdleWhenNotForeground to 0).
    inline uint8_t* ShouldUseIdleModeInlinedBranch = nullptr;
    // 16.00 (CL-15685441) inlines UObject::CanCreateInCurrentContext into UWorld::SpawnActor, its only caller: the
    // client's call [rax+NeedsLoadForClient] on the template (0xDE50F8).
    inline uint8_t* SpawnActorCanCreateInCurrentContextCall = nullptr;
    inline uint8_t* TeamMemberInfoAthenaMenuHeroRand = nullptr;

    struct FMaxTickRateWait
    {
        uint8_t* SleepThreshold = nullptr;
        uint8_t* SleepSlack = nullptr;
        uint8_t* SpinLoop = nullptr;
    };
    inline FMaxTickRateWait MaxTickRateWait;
    inline std::vector<uint8_t*> FlushActorDormancyCalls;
    inline uint8_t* FortGameInstanceStartDedicatedCheck = nullptr;
    inline uint8_t* FortGameInstanceStartDedicatedTarget = nullptr;
    // UFortHotfixManager's after-hotfix handler (8.00 0x12BB020): its call that hashes the keychain it built from
    // [HotfixedEncryptionKeys], right before it gets the encryption manager and calls MergeInKeyChain.
    inline uint8_t* FortHotfixManagerKeyChainHashCall = nullptr;

    struct FShowFlag
    {
        uint32_t Index = 0;
        const wchar_t* Name = nullptr;
    };

    inline std::vector<FShowFlag> ShowFlags;
    inline uint8_t* LoadMapListenCall = nullptr;
    // From 16.00, where LoadMap's Listen is inlined: the instructions that load its arguments, and where LoadMap goes on.
    inline uint8_t* LoadMapListenArguments = nullptr;
    inline uint8_t* LoadMapListenReturn = nullptr;
    inline FInlinedNetMode InlinedNetMode[4] = {};
}
