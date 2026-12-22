#pragma once

#include "GameFramework/Actor.h"
#include "Math/Box.h"
#include "UObject/AssetPtr.h"

class UClass;

struct FNavDataConfig
{
    DefineUnrealStruct(FNavDataConfig, Engine)
    DefineUProperty(UClass*, NavigationDataClass)
    // FNavAgentProperties': the agent's capsule.
    DefineUProperty(float, AgentRadius)
    DefineUProperty(float, AgentHeight)
    DefineUProperty(FName, Name)
    // The extent a query given INVALID_NAVEXTENT uses (ANavigationData::GetDefaultQueryExtent). From the agent's
    // SupportedAgents entry in the build's DefaultEngine.ini, else the engine's 50 x 50 x 250.
    DefineOptionalUProperty(FVector, DefaultQueryExtent)
    static bool HasDefaultQueryExtent() { return Member_DefaultQueryExtent.IsAvailable(); }

private:
    // UE 4.23 (10.10 CL-7955722 on) keeps the agent's class in the config property NavDataClass, a TSoftClassPtr, and
    // leaves NavigationDataClass a transient that stays null on a server (10.40's SupportedAgents all read null there).
    static inline Reflection::FMemberInfo Member_NavDataClass{ &StaticReflectionOwner, TEXT("NavDataClass"), sizeof(TAssetSubclassOf<UObject>), Reflection::EMemberKind::Value, nullptr,
        Reflection::SoftPathGrowth<TAssetSubclassOf<UObject>> };

public:
    // FNavDataConfig::GetNavDataClass: NavDataClass where the build has it, NavigationDataClass before.
    UClass* GetNavDataClass() const
    {
        if (Member_NavDataClass.IsAvailable())
        {
            if (UClass* Loaded = Reflection::AccessMember<TAssetSubclassOf<UObject>>(this, Member_NavDataClass).LoadSynchronous())
            {
                return Loaded;
            }
        }
        return NavigationDataClass;
    }
};

// ENavigationDirtyFlag (NavigationTypes.h).
namespace ENavigationDirtyFlag
{
    enum Type
    {
        Geometry = 1 << 0,
        DynamicModifier = 1 << 1,
        All = Geometry | DynamicModifier,
    };
}

// FNavigationDirtyArea (NavigationTypes.h), 32 bytes, not reflected: 13.00's MarkDirtyTiles (0x1B28060) steps 32 and reads
// Flags at +28.
struct FNavigationDirtyArea
{
    FBox Bounds;
    int32_t Flags = 0;

    FNavigationDirtyArea() = default;
    FNavigationDirtyArea(const FBox& InBounds, int32_t InFlags) : Bounds(InBounds), Flags(InFlags) {}
};
static_assert(sizeof(FNavigationDirtyArea) == 32);

class ANavigationData : public AActor
{
    DefineMovedUnrealClass(ANavigationData, NavigationSystem, Engine)

public:
    DefineUStructProperty(FNavDataConfig, NavDataConfig)
    // Epic's ANavigationData::GetDefaultQueryExtent (NavDataConfig.DefaultQueryExtent): the extent of every query given
    // INVALID_NAVEXTENT, the engine's own path search's start and end projections among them. Zero where the build
    // doesn't reflect it.
    FVector GetDefaultQueryExtent() const
    {
        return Member_NavDataConfig.IsAvailable() ? static_cast<FNavDataConfig&>(NavDataConfig).DefaultQueryExtent : FVector(0.0f, 0.0f, 0.0f);
    }
    // ERuntimeGenerationType: 0 Static (no generator in a game world), 1 DynamicModifiersOnly, 2 Dynamic. Read when the
    // navigation system registers the data and makes its generator.
    DefineUProperty(uint8_t, RuntimeGeneration)
    static bool HasRuntimeGeneration() { return Member_RuntimeGeneration.IsAvailable(); }
    // Drops the generator's pending and running tiles. False where the build's isn't found: nothing is dropped.
    bool CancelBuild();
    // Has the generator build the areas' tiles again. False where the build's isn't found.
    bool RebuildDirtyAreas(const TArray<FNavigationDirtyArea>& DirtyAreas);
};
