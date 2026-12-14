#pragma once

#include "Containers/Map.h"
#include "Engine/EngineBaseTypes.h"
#include "Math/Vector.h"
#include "Misc/NetworkGuid.h"
#include "ObjectLayout.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtr.h"


enum class EChannelCloseReason : uint8_t;

class AActor;
class FNetGUIDCache;
class FNetworkNotify;
class FNetworkObjectList;
class UActorChannel;
class UNetConnection;
class UReplicationDriver;
class UWorld;
struct FNetViewer;
struct FNetworkObjectInfo;

// Up to 1.9.1 (UE 4.16) 0x30 bytes from ObjOuter on; 1.10 (UE 4.19) puts a TWeakObjectPtr<ULevel> before it, 0x38
// bytes. Core only reads the engine's, at the offsets the finder takes from NotifyActorDestroyed.
struct FActorDestructionInfo
{
    DefineNativeMember(TWeakObjectPtr<UObject>, ObjOuter, FActorDestructionInfo_ObjOuter)
    DefineNativeMember(FVector, DestroyedPosition, FActorDestructionInfo_DestroyedPosition)
    DefineNativeMember(FNetworkGUID, NetGUID, FActorDestructionInfo_NetGUID)
    DefineNativeObject(FString, PathName, FActorDestructionInfo_PathName)
    DefineNativeMember(FName, StreamingLevelName, FActorDestructionInfo_StreamingLevelName)
    // 4.22's networking (7.20) only: check Natives::FActorDestructionInfo_Reason first.
    DefineNativeMember(EChannelCloseReason, Reason, FActorDestructionInfo_Reason)

    FActorDestructionInfo() = delete;
};

// The engine's map values, FActorDestructionInfo held in place: its TSet's element stride follows the value's size.
template <size_t Size>
struct alignas(8) TActorDestructionInfoStorage
{
    uint8_t Bytes[Size];
};

struct FActorPriority
{
    int32_t Priority = 0;
    FNetworkObjectInfo* ActorInfo = nullptr;
    UActorChannel* Channel = nullptr;
    FActorDestructionInfo* DestructionInfo = nullptr;

    FActorPriority() = default;
    FActorPriority(UNetConnection* InConnection, UActorChannel* InChannel, FNetworkObjectInfo* InActorInfo, const TArray<FNetViewer>& Viewers, bool bLowBandwidth);
    FActorPriority(UNetConnection* InConnection, FActorDestructionInfo* DestructInfo, const TArray<FNetViewer>& Viewers);
};

struct FCompareFActorPriority
{
    bool operator()(const FActorPriority& A, const FActorPriority& B) const
    {
        return B.Priority < A.Priority;
    }
};

class UNetDriver : public UObject
{
    DefineUnrealClass(UNetDriver, Engine)

public:
    DefineUProperty(int32_t, MaxInternetClientRate)
    DefineUProperty(int32_t, MaxClientRate)
    DefineUProperty(float, ServerTravelPause)
    DefineUProperty(float, SpawnPrioritySeconds)
    DefineUProperty(float, RelevantTimeout)
    DefineUProperty(UNetConnection*, ServerConnection)
    DefineUProperty(TArray<UNetConnection*>, ClientConnections)
    DefineUProperty(UWorld*, World)
    DefineUProperty(FName, NetDriverName)
    DefineUProperty(float, Time)
    // UE 4.20 (3.3 on); older builds have none.
    DefineUProperty(UReplicationDriver*, ReplicationDriver)
    bool HasReplicationDriver() const { return Member_ReplicationDriver.IsAvailable(); }
    DefineNativeMember(bool, bIsPeer, UNetDriver_bIsPeer)
    DefineNativeMember(TSharedPtr<FNetGUIDCache>, GuidCache, UNetDriver_GuidCache)
    DefineNativeMember(int32_t, NetTag, UNetDriver_NetTag)
    DefineNativeMember(bool, DebugRelevantActors, UNetDriver_DebugRelevantActors)
    DefineNativeMember(TArray<TWeakObjectPtr<AActor>>, LastPrioritizedActors, UNetDriver_LastPrioritizedActors)
    DefineNativeMember(TArray<TWeakObjectPtr<AActor>>, LastRelevantActors, UNetDriver_LastRelevantActors)
    DefineNativeMember(TArray<TWeakObjectPtr<AActor>>, LastSentActors, UNetDriver_LastSentActors)
    DefineNativeMember(TArray<TWeakObjectPtr<AActor>>, LastNonRelevantActors, UNetDriver_LastNonRelevantActors)
    // TMap<FNetworkGUID, FActorDestructionInfo> up to 3.2, TMap<FNetworkGUID, TUniquePtr<FActorDestructionInfo>> from
    // 3.3, typed with 4.16's value size: Num works on every build, lookups go through FindDestructionInfo.
    using FDestroyedActorMap = TMap<FNetworkGUID, TActorDestructionInfoStorage<0x30>>;
    DefineNativeObject(FDestroyedActorMap, DestroyedStartupOrDormantActors, UNetDriver_DestroyedStartupOrDormantActors)
    DefineNativeMember(uint32_t, ReplicationFrame, UNetDriver_ReplicationFrame)
    DefineNativeMember(TSharedPtr<FNetworkObjectList>, NetworkObjects, UNetDriver_NetworkObjects)

    bool InitListen(FNetworkNotify* InNotify, FURL& ListenURL, bool bReuseAddressAndPort, FString& Error);
    ENetMode GetNetMode() const;
    void SetWorld(UWorld* InWorld);

    FNetworkObjectList& GetNetworkObjectList() { return *NetworkObjects; }
    const FNetworkObjectList& GetNetworkObjectList() const { return *NetworkObjects; }

    FString GetDescription()
    {
        return FString::Printf(TEXT("%s %s%s"), *NetDriverName.ToString(), *GetName(), bIsPeer ? TEXT("(PEER)") : TEXT(""));
    }

    bool IsServer() const;
    bool IsLevelInitializedForActor(const AActor* InActor, const UNetConnection* InConnection) const;
    static bool IsAdaptiveNetUpdateFrequencyEnabled();
    void TickFlush(float DeltaSeconds);
    int32_t ServerReplicateActors(float DeltaSeconds);
    void FlushActorDormancy(AActor* Actor);
    void PrintDebugRelevantActors();
    FActorDestructionInfo* FindDestructionInfo(const FNetworkGUID& NetGUID);

    static void Hook();
    // Core: Callback runs on the server each frame in TickFlush, after the world's actors have ticked and before they
    // replicate (UE 4.20's FWorldDelegates::OnWorldPostActorTick moment), for a value the game's own tick sets that
    // Core corrects for that frame's replication.
    static void AddPreReplicationCallback(TFunction<void()> Callback);

    // Core: the rate a dedicated server sends each client at least, in bytes a second (CoreV2 #377). The game's ini, the
    // client's, caps it at 20000 (MaxClientRate, MaxInternetClientRate on 5.10), and each client asks for 30000
    // (ConfiguredInternetSpeed), far under what a match with up to 100 player bots in view sends: the replication graph
    // closes the channel of an actor it couldn't send for a few frames (ActorChannelFrameTimeout), so pawns and builds
    // went and came back on the clients.
    static constexpr int32_t CoreMinClientRate = 100000;
    // Core: each client connection's CurrentNetSpeed (its NMT_Netspeed request clamped to MaxClientRate) raised to
    // MaxClientRate, on the server, before the frame replicates.
    void RaiseClientNetSpeeds();
    // Core diagnostic (CoreV2 #567): for each player's connection, every 30 s of server time, how many frames ended
    // with it saturated (IsNetReady(false) false after replicating) and how many actor channels were opened, closed, and
    // closed then reopened within 5 s (by class, with one actor and its level's package), to tell channel churn (relevancy, cull distance, dormancy) from bandwidth.
    void LogConnectionReplication();

#if WITH_SERVER_CODE
private:
    int32_t ServerReplicateActors_PrepConnections(const float DeltaSeconds);
    void ServerReplicateActors_BuildConsiderList(TArray<FNetworkObjectInfo*>& OutConsiderList, const float ServerTickTime);
    int32_t ServerReplicateActors_PrioritizeActors(UNetConnection* Connection, const TArray<FNetViewer>& ConnectionViewers, const TArray<FNetworkObjectInfo*>& ConsiderList, const bool bCPUSaturated, FActorPriority*& OutPriorityList, FActorPriority**& OutPriorityActors);
    int32_t ServerReplicateActors_ProcessPrioritizedActors(UNetConnection* Connection, const TArray<FNetViewer>& ConnectionViewers, FActorPriority** PriorityActors, const int32_t FinalSortedCount, int32_t& OutUpdated);
#endif

    static inline void (*TickFlushOG)(UNetDriver* This, float DeltaSeconds) = nullptr;
    static void TickFlushHK(UNetDriver* This, float DeltaSeconds);
    static int32_t ServerReplicateActorsHK(UNetDriver* This, float DeltaSeconds);
    static void FlushActorDormancyHK(UNetDriver* This, AActor* Actor);
};
