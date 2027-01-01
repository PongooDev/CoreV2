#include "pch.h"
#include "AI/FortAIGoalManager.h"
#include "Containers/Array.h"
#include "HAL/UnrealMemory.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"

#include <cfloat>

bool FFortAIAssignmentIdentifier::operator==(const FFortAIAssignmentIdentifier& Other) const
{
    const EAssignmentType Type = AssignmentType;
    const FGameplayTagContainer& Tags = AssignmentGameplayTags;
    const FGameplayTagContainer& OtherTags = Other.AssignmentGameplayTags;
    bool bSameTags = Tags.Num() == OtherTags.Num();
    for (int32_t Index = 0; bSameTags && Index < Tags.GameplayTags.Num(); ++Index)
    {
        bSameTags = OtherTags.GameplayTags.Contains(Tags.GameplayTags[Index]);
    }
    return bSameTags && static_cast<EAssignmentType>(Other.AssignmentType) == Type
        && (Type == EAssignmentType::GetEncounter() || static_cast<EFortTeam>(Other.AssignmentTeam) == static_cast<EFortTeam>(AssignmentTeam));
}

bool FFortAIGoalInfo::IsValid() const
{
    if (static_cast<const FWeakObjectPtr&>(Actor).IsValid())
    {
        return true;
    }
    // FAISystem::InvalidLocation.
    const FVector& GoalLocation = Location;
    return GoalLocation.X != FLT_MAX || GoalLocation.Y != FLT_MAX || GoalLocation.Z != FLT_MAX;
}

bool FFortAIGoalInfo::operator==(const FFortAIGoalInfo& Other) const
{
    const FVector& A = Location;
    const FVector& B = Other.Location;
    return static_cast<const FWeakObjectPtr&>(Actor) == static_cast<const FWeakObjectPtr&>(Other.Actor) && A.X == B.X && A.Y == B.Y && A.Z == B.Z;
}

bool FAIHotSpotUseInfo::IsUsingHotSpot() const
{
    if (!HotSpot)
    {
        return false;
    }
    const TArray<UObject*>& Slots = HotSpot->Slots;
    return HotSpot->bAllowSlotlessAssignment || (SlotIndex >= 0 && SlotIndex < Slots.Num() && Slots[SlotIndex]);
}

static int32_t IndexOfGoal(TStructArray<FFortAIGoal>& Goals, const FFortAIGoalInfo& GoalInfo)
{
    for (int32_t Index = 0; Index < Goals.Num(); ++Index)
    {
        if (Goals[Index].GetGoalInfo() == GoalInfo)
        {
            return Index;
        }
    }
    return -1;
}

bool UFortAIAssignment::AddGoal(const FFortAIGoalInfo& GoalInfo)
{
#if WITH_SERVER_CODE
    if (!GoalInfo.IsValid() || IndexOfGoal(Goals, GoalInfo) >= 0)
    {
        return false;
    }
    FFortAIGoalInfo::StaticStruct()->CopyScriptStruct(&Goals.AddDefaulted(), &GoalInfo);
    return true;
#else
    return false;
#endif
}

void UFortAIAssignment::RemoveGoal(const FFortAIGoalInfo& GoalInfo)
{
#if WITH_SERVER_CODE
    const int32_t Index = GoalInfo.IsValid() ? IndexOfGoal(Goals, GoalInfo) : -1;
    if (Index >= 0)
    {
        Goals.RemoveAt(Index);
    }
#endif
}

void UFortAIAssignment::GetGoalLocations(TArray<FVector>& OutGoalLocations)
{
    OutGoalLocations.Empty();
#if WITH_SERVER_CODE
    for (int32_t Index = 0; Index < Goals.Num(); ++Index)
    {
        FFortAIGoalInfo& GoalInfo = Goals[Index].GetGoalInfo();
        AActor* const Actor = reinterpret_cast<AActor*>(static_cast<const FWeakObjectPtr&>(GoalInfo.Actor).Get());
        if (!Actor)
        {
            continue;
        }
        const FVector& Location = GoalInfo.Location;
        const bool bHasLocation = Location.X != FLT_MAX || Location.Y != FLT_MAX || Location.Z != FLT_MAX;
        OutGoalLocations.Add(bHasLocation ? Location : Actor->GetTransform().GetLocation());
    }
#endif
}

bool UFortAIGoalProvider::InitializeGoalProvider(UWorld* ContextWorld, UFortAIAssignment* Assignment)
{
    Reflection::FParams Params(StaticFunction_InitializeGoalProvider(), true);
    Params.Set(L"ContextWorld", ContextWorld);
    Params.Set(L"Assignment", Assignment);
    return Params.Call(this) && Params.Take<bool>(L"ReturnValue");
}

void UFortAIAssignment::GetGoalActors(TArray<AActor*>& OutGoalActors)
{
    for (int32_t Index = 0; Index < Goals.Num(); ++Index)
    {
        if (UObject* const Actor = static_cast<const FWeakObjectPtr&>(Goals[Index].GetGoalInfo().Actor).Get())
        {
            OutGoalActors.Add(reinterpret_cast<AActor*>(Actor));
        }
    }
}
