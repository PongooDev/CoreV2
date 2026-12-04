#pragma once

#include "Engine/DataTable.h"
#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "Items/FortItemDefinition.h"

// A stat event a pet reacts to (a row of PetResponseObjectiveStatTable), and the response it has for that long.
struct FPetResponseFromQuestSystem
{
    DefineUnrealStruct(FPetResponseFromQuestSystem, FortniteGame)

public:
    DefineUStructProperty(FDataTableRowHandle, ObjectiveStatHandle)
    DefineUProperty(FGameplayTag, ResponseTag)
    DefineUProperty(float, ResponseDuration)
    static bool IsAvailable() { return StaticStruct() && Member_ObjectiveStatHandle.IsAvailable() && Member_ResponseTag.IsAvailable() && Member_ResponseDuration.IsAvailable(); }
};

// SharedPetStimuli (eliminations, chests, supply drops, llamas, revives, the win) and ChameleonPetStimuli (rarities).
class UFortPetStimuliBank : public UObject
{
    DefineUnrealClass(UFortPetStimuliBank, FortniteGame)

public:
    DefineUStructArrayProperty(FPetResponseFromQuestSystem, QuestTriggers)
    static bool IsAvailable()
    {
        return StaticClass() && Member_QuestTriggers.IsAvailable() && FPetResponseFromQuestSystem::IsAvailable();
    }
};

class UAthenaPetItemDefinition : public UFortItemDefinition
{
    DefineUnrealClass(UAthenaPetItemDefinition, FortniteGame)

public:
    DefineUProperty(TArray<UFortPetStimuliBank*>, StimuliBanks)
    static bool HasStimuliBanks() { return StaticClass() && Member_StimuliBanks.IsAvailable(); }
};

// The response a pet has and the server world time it ends at.
struct FPetStimuliRepData
{
    DefineUnrealStruct(FPetStimuliRepData, FortniteGame)

public:
    DefineUProperty(FGameplayTag, Stimuli)
    DefineUProperty(float, GameTimeEnd)
    static bool IsAvailable() { return StaticStruct() && Member_Stimuli.IsAvailable() && Member_GameTimeEnd.IsAvailable(); }
};

// From 6.00: what the server replicates of a player's pet (AFortPlayerPawn::PetState). The pet itself (AFortPlayerPet) is
// each client's own actor, whose animation reads this one. The build's server code still spawns it when the controller
// gives its pawn the loadout (6.00 0xC9B350 -> 0x11DC110, 11.01 0x1ADE370), and UFortPetManager, which the game mode
// creates and ticks, keeps its LookAtTarget (6.00 0xDEF700, 11.01 0x1658E10).
class AFortPlayerPetRepState : public AActor
{
    DefineUnrealClass(AFortPlayerPetRepState, FortniteGame)

public:
    DefineUProperty(UAthenaPetItemDefinition*, PetItemDef)
    DefineUStructProperty(FPetStimuliRepData, StimuliTag)

    static bool IsAvailable()
    {
        return StaticClass() && Member_PetItemDef.IsAvailable() && Member_StimuliTag.IsAvailable() && FPetStimuliRepData::IsAvailable() && UAthenaPetItemDefinition::HasStimuliBanks()
            && UFortPetStimuliBank::IsAvailable();
    }

    void ServerTriggerResponse(const FPetResponseFromQuestSystem& Response);
};
