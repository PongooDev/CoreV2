#pragma once

#include "GameFramework/Actor.h"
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

class ANavigationData : public AActor
{
    DefineMovedUnrealClass(ANavigationData, NavigationSystem, Engine)

public:
    DefineUStructProperty(FNavDataConfig, NavDataConfig)
    // ERuntimeGenerationType: 0 Static (no generator in a game world), 1 DynamicModifiersOnly, 2 Dynamic. Read when the
    // navigation system registers the data and makes its generator.
    DefineUProperty(uint8_t, RuntimeGeneration)
    static bool HasRuntimeGeneration() { return Member_RuntimeGeneration.IsAvailable(); }
};
