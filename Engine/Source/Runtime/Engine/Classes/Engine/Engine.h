#pragma once

#include "ObjectLayout.h"
#include "Engine/EngineBaseTypes.h"
#include "UObject/Object.h"

class UAssetManager;
class UGameViewportClient;
class UNetDriver;
class UWorld;

class FOnNetworkFailure
{
public:
    void Broadcast(UWorld* World, UNetDriver* NetDriver, ENetworkFailure::Type FailureType, const FString& ErrorString) const;
};

struct FWorldContext
{
    DefineNativeMember(bool, RunAsDedicated, FWorldContext_RunAsDedicated)
};

class UEngine : public UObject
{
    DefineUnrealClass(UEngine, Engine)
    DefineUProperty(UClass*, ConsoleClass)
    DefineUProperty(UGameViewportClient*, GameViewport)
    DefineUProperty(float, NetClientTicksPerSecond)
    DefineUProperty(UAssetManager*, AssetManager)
    DefineUProperty(UClass*, NavigationSystemClass)
    // The game's singleton (Fortnite's UFortGlobals, which UFortGlobals::Get returns).
    DefineUProperty(UObject*, GameSingleton)
    DefineNativeMember(FOnNetworkFailure, NetworkFailureEvent, UEngine_NetworkFailureEvent)

public:
    FOnNetworkFailure& OnNetworkFailure() { return NetworkFailureEvent; }

    void BroadcastNetworkFailure(UWorld* World, UNetDriver* NetDriver, ENetworkFailure::Type FailureType, const FString& ErrorString = FString());

    bool CreateNamedNetDriver(UWorld* InWorld, FName NetDriverName, FName NetDriverDefinition);
    UNetDriver* FindNamedNetDriver(const UWorld* InWorld, FName NetDriverName);

    float GetMaxTickRate(float DeltaTime, bool bAllowFrameRateSmoothing = true) const;

    static void Hook();
};

class FEngineGlobal
{
public:
    UEngine* operator->() const { return *Natives::GEngine; }
    operator UEngine*() const { return *Natives::GEngine; }
};

inline constexpr FEngineGlobal GEngine;
