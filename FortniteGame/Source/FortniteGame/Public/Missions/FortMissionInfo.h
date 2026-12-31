#pragma once

#include "GameplayTagContainer.h"
#include "StructArray.h"
#include "UObject/Object.h"

class AGameModeBase;
class UFortBadgeItemDefinition;
class UObject;

class EFortMissionType
{
    DefineUnrealEnum(EFortMissionType, FortniteGame)
    DefineUEnumValue(Primary)
    DefineUEnumValue(Secondary)
    DefineUEnumValue(Max_None)
};

struct FFortGeneratedEncounterProfile
{
    DefineUnrealStruct(FFortGeneratedEncounterProfile, FortniteGame)

public:
    DefineUProperty(float, EncounterDifficultyLevel)
    DefineUProperty(bool, bShouldReselectOptionsPerInstance)
};

struct FFortGeneratedEncounterSequence
{
    DefineUnrealStruct(FFortGeneratedEncounterSequence, FortniteGame)

public:
    DefineUProperty(int32_t, StartingGeneratedEncounterProfileIndex)
    DefineUProperty(int32_t, NumEncountersInSequence)
    DefineUProperty(FGameplayTagContainer, EncounterSequenceTags)
};

struct FFortGeneratedDifficultyOptions
{
    DefineUnrealStruct(FFortGeneratedDifficultyOptions, FortniteGame)

public:
    DefineUStructArrayProperty(FFortGeneratedEncounterProfile, GeneratedEncounterProfiles)
    DefineUStructArrayProperty(FFortGeneratedEncounterSequence, GeneratedEncounterSequences)

    static bool HasGeneratedEncounters() { return Member_GeneratedEncounterProfiles.IsAvailable() && Member_GeneratedEncounterSequences.IsAvailable(); }
};

class UFortMissionInfo : public UObject
{
    DefineUnrealClass(UFortMissionInfo, FortniteGame)

public:
    DefineUProperty(EFortMissionType, MissionType)
    DefineUProperty(FGameplayTagContainer, MissionTags)
    DefineUProperty(int32_t, MaxMissionPoints)
    DefineUProperty(UFortBadgeItemDefinition*, MissionRewardBadge)
    DefineUProperty(int32_t, ParTime)
    DefineUProperty(UFortBadgeItemDefinition*, UnderParBadge)

    void GenerateMissionDifficultyOptions(FFortGeneratedDifficultyOptions& OutOptions, void* RandomStream, float GameDifficulty, AGameModeBase* GameMode, UObject* GenerationData);
};
