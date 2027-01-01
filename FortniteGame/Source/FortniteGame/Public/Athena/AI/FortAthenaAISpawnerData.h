#pragma once

#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "UObject/Object.h"

// The components one spawn is made from, which SpawnAI runs.
class UFortAthenaAISpawnerDataComponentList : public UObject
{
    DefineUnrealClass(UFortAthenaAISpawnerDataComponentList, FortniteGame)
    DefineUFunction(OverrideComponentClass)

public:
    static bool HasOverrideComponentClass() { return StaticClass() && FindStaticFunction_OverrideComponentClass(); }
    // Puts a component of the class in the place of the list's one of the same kind. Returns the new one.
    UObject* OverrideComponentClass(UClass* NewComponentSubClass);
};

// What a bot is spawned from (12.60 on): the classes of the components SpawnAI runs. DescriptorTag names it to the
// asset manager's "AISpawnerData" (13.00's Loot Shark: AISpawnerData.Category.Water).
class UFortAthenaAISpawnerData : public UObject
{
    DefineUnrealClass(UFortAthenaAISpawnerData, FortniteGame)
    DefineUFunction(CreateComponentListFromClass)

public:
    DefineUProperty(FGameplayTagContainer, DescriptorTag)
    static bool HasDescriptorTag() { return StaticClass() && Member_DescriptorTag.IsAvailable(); }

    static bool HasCreateComponentListFromClass() { return StaticClass() && FindStaticFunction_CreateComponentListFromClass(); }
    // The component list SpawnAI takes, made from the class's components.
    static UObject* CreateComponentListFromClass(UClass* AISpawnerDataClass, UObject* OuterObject);
    // One of a spawner data class's component classes ("SpawnParamsComponent"), null without it.
    static UClass* GetComponentClass(const UClass* AISpawnerDataClass, const wchar_t* ComponentName);
    // The pawn its SpawnParamsComponent names, null for one that only others derive from.
    static UClass* GetPawnClass(const UClass* AISpawnerDataClass);
    // Whether it spawns a boss (Core's name): see the .cpp.
    static bool IsBoss(const UClass* AISpawnerDataClass);
};
