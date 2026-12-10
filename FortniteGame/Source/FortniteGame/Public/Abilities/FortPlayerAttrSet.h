#pragma once

#include "AttributeSet.h"
#include "Containers/Array.h"

struct FFortGameplayAttributeData : public FGameplayAttributeData
{
    DefineUnrealStruct(FFortGameplayAttributeData, FortniteGame)

public:
    // The range the attribute set's PreAttributeChange clamps the value to (1.9 0x476AF0). Health's Maximum follows
    // MaxHealth only when MaxHealth's aggregator changes it (AdjustAttributeForMaxChange, 1.9 0x44DD70).
    DefineUProperty(float, Maximum)
    static bool HasMaximum() { return Member_Maximum.IsAvailable(); }
};

class UFortPlayerAttrSet : public UAttributeSet
{
    DefineUnrealClass(UFortPlayerAttrSet, FortniteGame)

public:
    DefineUStructProperty(FFortGameplayAttributeData, HarvestingTool)
};

// A player's building speed (on the player state's ability system). GE_DefaultPlayer_BuildTime, which
// GA_DefaultPlayer_BuildingCreated applies to each piece the player places, divides the piece's BuildTime by it.
class UFortConstructionSet : public UAttributeSet
{
    DefineUnrealClass(UFortConstructionSet, FortniteGame)

public:
    DefineUStructProperty(FFortGameplayAttributeData, BuildSpeed)
    static bool HasBuildSpeed() { return StaticClass() && Member_BuildSpeed.IsAvailable(); }
};

// A building piece's own attributes (ABuildingActor::BuildingAttributeSet). BuildTime is the time a placed piece takes to
// build up (ABuildingSMActor::GetBuildTime reads it, 4.1 0xAF5560): its base value is the curve table's, its current one
// after the placer's GE_DefaultPlayer_BuildTime.
class UFortBuildingActorSet : public UAttributeSet
{
    DefineUnrealClass(UFortBuildingActorSet, FortniteGame)

public:
    DefineUStructProperty(FFortGameplayAttributeData, BuildTime)
    static bool HasBuildTime() { return StaticClass() && Member_BuildTime.IsAvailable(); }
};

class UFortHealthSet : public UAttributeSet
{
    DefineUnrealClass(UFortHealthSet, FortniteGame)

public:
    DefineUStructProperty(FFortGameplayAttributeData, Health)
    DefineUStructProperty(FFortGameplayAttributeData, MaxHealth)
    // The shield the pawn has, and its maximum (AFortPawn::GetShield reads CurrentShield, GetMaxShield Shield: 1.9
    // 0x7C53D0, 0x7C3030). CurrentShield's Maximum follows Shield the way Health's follows MaxHealth.
    DefineUStructProperty(FFortGameplayAttributeData, CurrentShield)
    DefineUStructProperty(FFortGameplayAttributeData, Shield)
    static bool HasShield() { return Member_CurrentShield.IsAvailable() && Member_Shield.IsAvailable(); }
};

// A pawn's walk, run and sprint speeds (replicated). AFortPawn::GetMovementSpeed reads them when the pawn has the set
// (1.7.2 0x786CB0, 1.8 0x7DD410, 1.8.1 0x7AC910); Battle Royale's pawn reads its PawnStatHandle row instead up to
// 1.8.x, and from 1.9 its movement set when it has one, crouched speeds included (1.9 0x4219D0).
class UFortMovementSet : public UAttributeSet
{
    DefineUnrealClass(UFortMovementSet, FortniteGame)

public:
    DefineUStructProperty(FFortGameplayAttributeData, WalkSpeed)
    DefineUStructProperty(FFortGameplayAttributeData, RunSpeed)
    DefineUStructProperty(FFortGameplayAttributeData, SprintSpeed)

    // The pawn's gravity scale, which AFortPawn::SetGravityMultiplier and the mutators' gravity (12.00 0x20D8C40, after
    // FortGameStateAthena_ShouldAdjustGravityMultiplier) set.
    DefineUStructProperty(FFortGameplayAttributeData, GravityZScale)
    static bool HasGravityZScale() { return Member_GravityZScale.IsAvailable(); }

    // Every speed but RunSpeed: walking, sprinting, and the crouched run and sprint where the build has them.
    TArray<FFortGameplayAttributeData*> SpeedsBesidesRun();

private:
    DefineUStructProperty(FFortGameplayAttributeData, CrouchedRunSpeed)
    DefineUStructProperty(FFortGameplayAttributeData, CrouchedSprintSpeed)
};
