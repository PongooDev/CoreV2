#include "pch.h"
#include "Engine/World.h"
#include "Engine/DemoNetDriver.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LevelStreaming.h"
#include "Engine/NetDriver.h"
#include "Engine/Player.h"
#include "Engine/ReplicationDriver.h"
#include "Finder.h"
#include "GameFramework/PlayerController.h"
#include "Hooks.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Natives.h"
#include "ReplicationGraph.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/UObjectIterator.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogWorld, Log, All);

#if WITH_SERVER_CODE
// The world this server last listened with (InternalGetNetMode). Core's data: the dedicated server's GetNetMode is a constant.
static TWeakObjectPtr<UWorld> ListeningWorld;

namespace
{
    // What Listen gives the net driver in place of the world (UWorld::bCanHoldConnections): the world's own notify, which is asked
    // whether a connection may begin only while bHoldConnections is off. It goes with the world's driver, before the next world listens.
    class FWorldNetworkNotify final : public FNetworkNotify
    {
    public:
        FNetworkNotify* World = nullptr;

        virtual EAcceptConnection::Type NotifyAcceptingConnection() override { return UWorld::bHoldConnections ? EAcceptConnection::Ignore : World->NotifyAcceptingConnection(); }
        virtual void NotifyAcceptedConnection(UNetConnection* Connection) override { World->NotifyAcceptedConnection(Connection); }
        virtual bool NotifyAcceptingChannel(UChannel* Channel) override { return World->NotifyAcceptingChannel(Channel); }
        virtual void NotifyControlMessage(UNetConnection* Connection, uint8_t MessageType, FInBunch& Bunch) override { World->NotifyControlMessage(Connection, MessageType, Bunch); }
    };
}
static FWorldNetworkNotify WorldNetworkNotify;
#endif

bool UWorld::Listen(FURL& InURL)
{
#if WITH_SERVER_CODE
    if (NetDriver)
    {
        GEngine->BroadcastNetworkFailure(this, NetDriver, ENetworkFailure::NetDriverAlreadyExists);
        return false;
    }

    if (GEngine->CreateNamedNetDriver(this, NAME_GameNetDriver, NAME_GameNetDriver))
    {
        NetDriver = GEngine->FindNamedNetDriver(this, NAME_GameNetDriver);
        NetDriver->SetWorld(this);
        FLevelCollection* const SourceCollection = FindCollectionByType(ELevelCollectionType::DynamicSourceLevels);
        if (SourceCollection)
        {
            SourceCollection->SetNetDriver(NetDriver);
        }
        FLevelCollection* const StaticCollection = FindCollectionByType(ELevelCollectionType::StaticLevels);
        if (StaticCollection)
        {
            StaticCollection->SetNetDriver(NetDriver);
        }
    }

    if (NetDriver == nullptr)
    {
        GEngine->BroadcastNetworkFailure(this, nullptr, ENetworkFailure::NetDriverCreateFailure);
        return false;
    }

    FNetworkNotify* Notify = this;
    if (bCanHoldConnections)
    {
        WorldNetworkNotify.World = this;
        Notify = &WorldNetworkNotify;
    }
    FString Error;
    if (!NetDriver->InitListen(Notify, InURL, false, Error))
    {
        GEngine->BroadcastNetworkFailure(this, NetDriver, ENetworkFailure::NetDriverListenFailure, Error);
        UE_LOG(LogWorld, Log, TEXT("Failed to listen: %s"), *Error);
        NetDriver->SetWorld(nullptr);
        NetDriver = nullptr;
        FLevelCollection* SourceCollection = FindCollectionByType(ELevelCollectionType::DynamicSourceLevels);
        if (SourceCollection)
        {
            SourceCollection->SetNetDriver(nullptr);
        }
        FLevelCollection* StaticCollection = FindCollectionByType(ELevelCollectionType::StaticLevels);
        if (StaticCollection)
        {
            StaticCollection->SetNetDriver(nullptr);
        }
        return false;
    }
    static bool LanPlay = FParse::Param(FCommandLine::Get(), L"lanplay");
    if (!LanPlay && (NetDriver->MaxInternetClientRate < NetDriver->MaxClientRate) && (NetDriver->MaxInternetClientRate > 2500))
    {
        NetDriver->MaxClientRate = NetDriver->MaxInternetClientRate;
    }
    // Core (CoreV2 #377): a dedicated server sends each client at least UNetDriver::CoreMinClientRate; the client build's
    // ini, which the server runs on, has 20000 (5.10), the clients ask for 30000, and RaiseClientNetSpeeds lifts their
    // connections to it.
    const int32_t IniClientRate = NetDriver->MaxClientRate;
    if (NetDriver->MaxClientRate < UNetDriver::CoreMinClientRate)
    {
        NetDriver->MaxClientRate = UNetDriver::CoreMinClientRate;
    }
    if (NetDriver->MaxInternetClientRate < UNetDriver::CoreMinClientRate)
    {
        NetDriver->MaxInternetClientRate = UNetDriver::CoreMinClientRate;
    }
    const UPlayer* PlayerDefault = UPlayer::StaticClass() ? static_cast<const UPlayer*>(UPlayer::StaticClass()->GetDefaultObject()) : nullptr;
    UE_LOG(LogWorld, Log, TEXT("Listen: clients are sent up to %d bytes a second (the game's MaxClientRate %d), clients ask for %d"), NetDriver->MaxClientRate,
        IniClientRate, PlayerDefault ? static_cast<int32_t>(PlayerDefault->ConfiguredInternetSpeed) : -1);

    // Core (CoreV2 #412, #477): the replication graph's connections forget whatever they still hold at the address of
    // each actor this world spawns (UReplicationGraph::HandleActorSpawned), on the builds whose graph leaves a destroyed
    // actor's info with them and whose code for it the finder knows (3.5.1 to 5.0, 5.10 to 5.41, 6.00 to 6.31). The handler goes with the
    // world; a net driver without a replication graph, and a graph of another build, get none.
    if (UReplicationGraph* Graph = NetDriver->HasReplicationDriver() ? Cast<UReplicationGraph>(reinterpret_cast<UObject*>(static_cast<UReplicationDriver*>(NetDriver->ReplicationDriver))) : nullptr;
        Graph && UReplicationGraph::HasConnections() && Finder::ResolveReplicationGraphActorInfoLive(*reinterpret_cast<void***>(Graph)))
    {
        const FDelegateHandle Handle = AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateLambda([](AActor* Actor) { UReplicationGraph::HandleActorSpawned(Actor); }));
        UE_LOG(LogWorld, Log, TEXT("Listen: the replication graph's connections %s (UWorld::OnActorSpawned)"),
            Handle.IsValid() ? TEXT("forget a destroyed actor's info when a new actor is spawned at its address") : TEXT("keep a destroyed actor's info: the world's OnActorSpawned wasn't found"));
    }
    // CoreV2 #671: where the connections' always relevant nodes keep their LastPawns (9.00), found once the graph is up
    // so the server log says it before any pawn is destroyed (UFortReplicationGraphNode_AlwaysRelevant_ForConnection::
    // ForgetDestroyedPawn uses it).
    if (NetDriver->HasReplicationDriver() && Cast<UReplicationGraph>(reinterpret_cast<UObject*>(static_cast<UReplicationDriver*>(NetDriver->ReplicationDriver))))
    {
        Finder::ResolveAlwaysRelevantPastActorsLive();
    }

    NextSwitchCountdown = NetDriver->ServerTravelPause;
    ListeningWorld = TWeakObjectPtr<UWorld>(this);
    return true;
#else
    return false;
#endif
}

FActorSpawnParameters FActorSpawnParameters::ForBuild() const
{
    FActorSpawnParameters Parameters = *this;
    if (!Natives::bSpawnParametersFlagsAt29)
    {
        return Parameters;
    }
    // UE 4.24's layout (Natives::bSpawnParametersFlagsAt29): the flags are a byte at +0x29, which is padding in Core's
    // struct, and NameMode (Required_Fatal) is at +0x2A. Left unset, the stack's byte there made 11.00 spawn the bus
    // jump's pawn as remotely owned: PostSpawnInitialize swapped its roles, so the server's pawn was a simulated proxy
    // and every move and ability the client sent was refused (CoreV2 #846).
    uint8_t* const Raw = reinterpret_cast<uint8_t*>(&Parameters);
    Raw[0x29] = static_cast<uint8_t>((IsRemoteOwned() ? 1 : 0) | (bNoFail ? 2 : 0) | (bDeferConstruction ? 4 : 0) | (bAllowDuringConstructionScript ? 8 : 0));
    Raw[0x2A] = 0;
    Raw[0x2B] = 0;
    return Parameters;
}

AActor* UWorld::SpawnActor(UClass* InClass, FTransform const* UserTransformPtr, const FActorSpawnParameters& SpawnParameters)
{
    return Natives::UWorld_SpawnActor(this, InClass, UserTransformPtr, SpawnParameters.ForBuild());
}

AWorldSettings* UWorld::GetWorldSettings(bool bCheckStreamingPersistent, bool bChecked) const
{
    return Natives::UWorld_GetWorldSettings(this, bCheckStreamingPersistent, bChecked);
}

// Epic's is PlayerControllerList[0].Get() (11.21 RVA 0x38DA040: Num() > 0, then the weak pointer), an unreflected member whose
// offset moves per build; GetPlayerController(this, 0) walks that list from its start through the build's own code.
APlayerController* UWorld::GetFirstPlayerController() const
{
    return UGameplayStatics::GetPlayerController(this, 0);
}

FConstPlayerControllerIterator UWorld::GetPlayerControllerIterator() const
{
    TArray<TWeakObjectPtr<APlayerController>> PlayerControllers;
    if (UGameplayStatics::FindStaticFunction_GetPlayerController())
    {
        // It returns PlayerControllerList's PlayerIndex-th entry, null past the end (1.7.2 0x7FF7507D5F30, 6.00 0xffff80091c7774b0,
        // 7.40 0xffff8009e2ca4fd0, 10.40 0xffff800895a6b700, 13.00 0xffff8008cce1bfb0, 13.30 0xffff80094c118a50). No entry before
        // the end is null: AController::Destroyed takes its controller out (UWorld::RemoveController: 13.00 0xFFFF8008CD26B110
        // from 0xFFFF8008CCD67830, 21.40 0x15249ea10 from 0x1513b3ad0). UE5's GetPlayerController (21.40 0x15158d6f0) counts
        // the game state's PlayerArray first, which leaves out a controller without a player state.
        while (APlayerController* const PlayerController = UGameplayStatics::GetPlayerController(this, PlayerControllers.Num()))
        {
            PlayerControllers.Add(TWeakObjectPtr<APlayerController>(PlayerController));
        }
        return FConstPlayerControllerIterator(MoveTemp(PlayerControllers));
    }
    // A build without the function: every object there is, so only here.
    for (TObjectIterator<APlayerController> It(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)); It; ++It)
    {
        if (It->GetWorld() == this)
        {
            PlayerControllers.Add(TWeakObjectPtr<APlayerController>(*It));
        }
    }
    return FConstPlayerControllerIterator(MoveTemp(PlayerControllers));
}

FTimerManager& UWorld::GetTimerManager() const
{
    FTimerManager* Manager = nullptr;
    if (FTimerManager::ResolveNatives())
    {
        UGameInstance* GameInstance = OwningGameInstance;
        Manager = GameInstance ? GameInstance->TimerManager : TimerManager;
    }
    return Manager ? *Manager : FTimerManager::Fallback();
}

void UWorld::AddNetworkActor(AActor* Actor)
{
    Natives::UWorld_AddNetworkActor(this, Actor);
}

FDelegateHandle UWorld::AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate&& InHandler)
{
    return ResolveOnActorSpawned() ? OnActorSpawned.Add(MoveTemp(InHandler)) : FDelegateHandle();
}

bool UWorld::ResolveOnActorSpawned()
{
    // UWorld::SpawnActor (5.30 0x2583120, 5.40 0x25BBF60, 4.4 0x22005B0, 3.2 0x2136730, 1.8.1 0x225B5F0) ends with
    // OnActorSpawned.Broadcast(Actor): inlined from UE 4.21 (5.0-5.40 +0x3E0), a call before (4.4 and 3.2 +0x3E0, 1.8.1
    // +0x390). Its offset is the world's, inside UWorld.
    static const bool bFound = []
    {
        // 1.9.1's moved code starts with a jump to the body.
        const uintptr_t SpawnActor = Natives::UWorld_SpawnActor ? Finder::Unthunk(reinterpret_cast<uintptr_t>(Natives::UWorld_SpawnActor)) : 0;
        ptrdiff_t Offset = SpawnActor ? Finder::LastBroadcastDelegateOffset(SpawnActor) : -1;
        if (SpawnActor && Finder::HasColdPieces())
        {
            // 16.00 (CL-15685441, 0xDE4F80) has the broadcast out of line again, then adds the actor to the network:
            // lea rcx, [r15+358h]; mov rdx, rbx; call 0xDE5418; mov rdx, rbx; mov rcx, r15; call 0xE85374.
            static constexpr int32_t BroadcastThenNetwork[] = { 0x49, 0x8D, -1, -1, -1, -1, -1, 0x48, 0x8B, -1, 0xE8, -1, -1, -1, -1, 0x48, 0x8B, -1, 0x49, 0x8B, -1, 0xE8 };
            const uintptr_t Broadcast = Finder::FindBytes(SpawnActor, Finder::FunctionEnd(SpawnActor), BroadcastThenNetwork, std::size(BroadcastThenNetwork));
            Offset = Broadcast ? *reinterpret_cast<const int32_t*>(Broadcast + 3) : Offset;
        }
        const int32_t WorldSize = StaticClass() ? StaticClass()->GetPropertiesSize() : 0;
        // The world's default object has it as Epic's constructor left it.
        UObject* WorldDefault = StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
        const bool bLooksLikeDelegate = WorldDefault && Offset > 0x28 && Offset < WorldSize
            && FMulticastDelegateBase::IsDefaultConstructedAt(reinterpret_cast<const uint8_t*>(WorldDefault) + Offset);
        if (!bLooksLikeDelegate)
        {
            UE_LOG(LogWorld, Error, TEXT("Finder: UWorld::OnActorSpawned not found (SpawnActor 0x%llX, broadcast +0x%llX, UWorld 0x%X bytes)"),
                static_cast<unsigned long long>(SpawnActor ? SpawnActor - Finder::ImageBase() : 0), static_cast<long long>(Offset), WorldSize);
            return false;
        }
        Natives::UWorld_OnActorSpawned = Offset;
        UE_LOG(LogWorld, Log, TEXT("Finder: UWorld::OnActorSpawned +0x%llX (UWorld::SpawnActor 0x%llX)"), static_cast<long long>(Offset),
            static_cast<unsigned long long>(SpawnActor - Finder::ImageBase()));
        return true;
    }();
    return bFound;
}

void UWorld::RemoveOnActorSpawnedHandler(FDelegateHandle InHandle)
{
    if (Natives::UWorld_OnActorSpawned > 0)
    {
        OnActorSpawned.Remove(InHandle);
    }
}

ULevelStreaming* UWorld::GetLevelStreamingForPackageName(FName InPackageName)
{
    for (ULevelStreaming* LevelStreaming : StreamingLevels)
    {
        if (LevelStreaming && LevelStreaming->GetWorldAssetPackageFName() == InPackageName)
        {
            return LevelStreaming;
        }
    }
    return nullptr;
}

ENetMode UWorld::InternalGetNetMode() const
{
    if (NetDriver != nullptr)
    {
        const bool bIsClientOnly = IsRunningClientOnly();
        return bIsClientOnly ? NM_Client : NetDriver->GetNetMode();
    }

    if (DemoNetDriver)
    {
        return DemoNetDriver->GetNetMode();
    }

#if WITH_SERVER_CODE
    // LoadMap shuts the net driver down before the old world's actors end play. A dedicated server's GetNetMode is
    // NM_DedicatedServer whatever the driver; here each destroyed building's Blueprint IsDedicatedServer got standalone, from
    // a FURL made of NextURL, whose short map name (the session's restart gives "Apollo_Terrain") is searched for in the
    // asset registry every time: 22 of the 26 s 14.10 took to take the island apart.
    if (this == ListeningWorld.Get(true))
    {
        return NM_DedicatedServer;
    }
#endif

    return AttemptDeriveFromURL();
}

ENetMode UWorld::AttemptDeriveFromURL() const
{
    return static_cast<ENetMode>(Natives::UWorld_AttemptDeriveFromURL(this));
}

FLevelCollection* UWorld::FindCollectionByType(const ELevelCollectionType InType)
{
    return Natives::UWorld_FindCollectionByType(this, InType);
}

bool UWorld::ListenHK(UWorld* World, FURL& InURL)
{
    // LoadMap listens before the new world begins play: what the server's boot sets here runs before the map's actors
    // call into the game from their BeginPlay.
    if (OnBeforeBeginPlay)
    {
        OnBeforeBeginPlay(World);
    }
    return World->Listen(InURL);
}

ENetMode UWorld::InternalGetNetModeHK(const UWorld* World)
{
    return World->InternalGetNetMode();
}

void UWorld::Hook()
{
    // 5.0's InternalGetNetMode derives the URL's mode itself: its original, reached only with both net drivers null
    // (InternalGetNetMode above), stands in for AttemptDeriveFromURL.
    void** const DeriveFromURL = Natives::bInternalGetNetModeDerivesFromURL ? reinterpret_cast<void**>(&Natives::UWorld_AttemptDeriveFromURL) : nullptr;
    Hooks::Detour(L"UWorld::InternalGetNetMode", reinterpret_cast<void*>(Natives::UWorld_InternalGetNetMode), reinterpret_cast<void*>(&InternalGetNetModeHK), DeriveFromURL);

    for (const Sites::FInlinedNetMode& NetMode : Sites::InlinedNetMode)
    {
        if (!NetMode.Branch || !NetMode.DemoNetDriverDisplacement)
        {
            continue;
        }

        const uint8_t Branch[] = { NetMode.Branch[0] == 0x74 ? static_cast<uint8_t>(0xEB) : static_cast<uint8_t>(0x90), NetMode.Branch[0] == 0x74 ? NetMode.Branch[1] : static_cast<uint8_t>(0x90) };
        // The whole disp32: DemoNetDriver's is +0x108 on 2.2, so its second byte isn't 0 there.
        const uint8_t Displacement[] = { NetMode.NetDriverDisplacement, 0x00, 0x00, 0x00 };
        Hooks::WriteBytes(L"UWorld::InternalGetNetMode inlined branch", NetMode.Branch, Branch);
        Hooks::WriteBytes(L"UWorld::InternalGetNetMode inlined driver", NetMode.DemoNetDriverDisplacement, Displacement);
    }

    if (Sites::LoadMapListenArguments)
    {
        // 16.00 (CL 15685441) has no call left: `if (!WorldContext.World()->Listen(URL))` became the log alone. The call goes over
        // the log's verbosity test, with the World and URL AGameInstance's SetGameMode call gets just before (10 bytes);
        // UWorld::Listen reports its failures itself.
        Hooks::InsertCall(L"UWorld::Listen", Sites::LoadMapListenCall, Sites::LoadMapListenArguments, 10, reinterpret_cast<void*>(&ListenHK), Sites::LoadMapListenReturn);
    }
    else
    {
        Hooks::RedirectCall(L"UWorld::Listen", Sites::LoadMapListenCall, reinterpret_cast<void*>(&ListenHK));
    }
}
