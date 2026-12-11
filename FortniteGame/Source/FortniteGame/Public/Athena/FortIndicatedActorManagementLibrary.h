#pragma once

#include "Athena/FortControllerComponent_IndicatedActorManagement.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "UObject/Object.h"
#include "UObject/Stack.h"

class AActor;
class AFortPlayerControllerAthena;
class UClass;

// One kind of actor to reveal around the player: those of ActorClassFilter with a component of one of ObjectTypes
// (EObjectTypeQuery) within OverlapRadius whose own gameplay tags match any of IndicatedActorTags.
struct FIndicatedActorDataWithFilter
{
    DefineUnrealStruct(FIndicatedActorDataWithFilter, FortniteGame)
    DefineUProperty(FGameplayTagContainer, IndicatedActorTags)
    DefineUProperty(TArray<uint8_t>, ObjectTypes)
    DefineUProperty(UClass*, ActorClassFilter)
    // IndicatedActorData up to 12.10.
    DefineRenamedUStructProperty(FIndicatedActorData, IndicatedData, IndicatedActorData)
    DefineUProperty(float, OverlapRadius)
};

// 12.00 (Chapter 2 Season 2): the Blueprint side of the indicated actors. GAB_InterrogatePlayer_Reveal (the shakedown's
// Ability.Interrogation.Reveal.Trigger event) calls AddActorsInRadiusToIndicatedList for a henchman (its NPCs, treasure
// chests and gameplay items around the interrogator) and AddActorsToIndicatedList for a knocked player (their squad's
// pawns or vehicle drivers). Every authority-only native here is stripped in 12.00 CL-11556442: AddActorsInRadius' exec
// (0x2671060) and AddActors' (0x26711A0) only free their parameters' copies, the Removes' (0x2674A10, 0x2674B50) call the
// shared empty function, so a shakedown revealed nothing (CoreV2 #999). Core restores them (HookNatives).
class UFortIndicatedActorManagementLibrary : public UObject
{
    DefineUnrealClass(UFortIndicatedActorManagementLibrary, FortniteGame)
    DefineUFunction(AddActorsInRadiusToIndicatedList)
    DefineUFunction(AddActorsToIndicatedList)
    DefineUFunction(RemoveActorFromIndicatedList)
    DefineUFunction(RemoveGroupFromIndicatedList)

public:
    static void AddActorsInRadiusToIndicatedList(AFortPlayerControllerAthena* InstigatingController, const TStructArray<FIndicatedActorDataWithFilter>& IndicatedActorFilterDatas);
    static void AddActorsToIndicatedList(AFortPlayerControllerAthena* InstigatingController, const TArray<AActor*>& IndicatedActors, const FIndicatedActorData& IndicatedActorData);
    static void RemoveActorFromIndicatedList(AFortPlayerControllerAthena* InstigatingController, AActor* IndicatedActor, uint8_t IndicatedType, bool bIncludeSquad);
    static void RemoveGroupFromIndicatedList(AFortPlayerControllerAthena* InstigatingController, const FString& GroupIdentifier, uint8_t IndicatedType, bool bIncludeSquad);

    static void HookNatives();

private:
    DECLARE_FUNCTION(execAddActorsInRadiusToIndicatedList);
    DECLARE_FUNCTION(execAddActorsToIndicatedList);
    DECLARE_FUNCTION(execRemoveActorFromIndicatedList);
    DECLARE_FUNCTION(execRemoveGroupFromIndicatedList);
};
