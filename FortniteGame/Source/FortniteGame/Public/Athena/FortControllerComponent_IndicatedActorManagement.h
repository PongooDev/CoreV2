#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Engine/NetSerialization.h"
#include "GameplayTagContainer.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/Stack.h"

class AActor;
class UClass;

// What the player is shown about an indicated actor for Duration seconds (forever at 0 or less), the actors of one call
// revealed StepTime apart. 12.00/12.10 have IndicatedType (an outline or icon) and bIncludeSquad; 12.21 (CL-12353830)
// drops both for ShareActorWith (EShareActorWith: None, SquadOnTeam, AllTeam), as 21.40 has it (CoreV2 #1058).
struct FIndicatedActorData
{
    DefineUnrealStruct(FIndicatedActorData, FortniteGame)
    DefineUProperty(FString, GroupIdentifier)
    DefineUProperty(float, Duration)
    DefineUProperty(float, StepTime)
    // EFortIndicatedActorManagementType; reads 0 where the build has none.
    DefineOptionalUProperty(uint8_t, IndicatedType)
    DefineOptionalUProperty(bool, bIncludeSquad)
    DefineOptionalUProperty(uint8_t, ShareActorWith)
};

struct FIndicatedActorInfoEntry : public FFastArraySerializerItem
{
    DefineUnrealStruct(FIndicatedActorInfoEntry, FortniteGame)
    DefineUProperty(AActor*, Actor)
    // Server world times: the entry joins the replicated list at StartTime and leaves it at EndTime (0: never).
    DefineUProperty(float, StartTime)
    DefineUProperty(float, EndTime)
    // IndicatedActorData up to 12.10.
    DefineRenamedUStructProperty(FIndicatedActorData, Data, IndicatedActorData)
};

struct FIndicatedActorInfoArray : public FFastArraySerializer
{
    DefineUnrealStruct(FIndicatedActorInfoArray, FortniteGame)
    DefineUStructArrayProperty(FIndicatedActorInfoEntry, Entries)
};

// The interrogation's reveal (12.00, Chapter 2 Season 2): the actors a player is shown through walls. The owning client
// draws IndicatedActorList as it replicates. The component's tick (12.00 CL-11556442 0x1B0BC20, intact) drops entries whose
// EndTime has passed or whose actor is gone, and moves DeferredIndicatedActorList's entries whose StartTime has passed into
// IndicatedActorList (MarkItemDirty); its bIncludeSquad branch is stripped to a GroupIdentifier copy. The three natives
// are stripped: AddActorsToIndicatedList's exec (0x25CD970) only frees its array copy (0x1AE11D0), the two Removes' execs
// (0x25CE3F0, 0x25CE500) call the shared empty function. Core restores them (HookNatives).
class UFortControllerComponent_IndicatedActorManagement : public UFortControllerComponent
{
    DefineUnrealClass(UFortControllerComponent_IndicatedActorManagement, FortniteGame)
    DefineUStructProperty(FIndicatedActorInfoArray, IndicatedActorList)
    DefineUFunction(AddActorsToIndicatedList)
    DefineUFunction(RemoveActorFromIndicatedList)
    DefineUFunction(RemoveGroupFromIndicatedList)

public:
    void AddActorsToIndicatedList(TArray<AActor*>& IndicatedActors, const FIndicatedActorData& IndicatedActorData);
    void RemoveActorFromIndicatedList(AActor* IndicatedActor, uint8_t IndicatedType, bool bIncludeSquad);
    void RemoveGroupFromIndicatedList(const FString& GroupIdentifier, uint8_t IndicatedType, bool bIncludeSquad);

    static void HookNatives();

private:
    // Not reflected: a second FIndicatedActorInfoArray right after IndicatedActorList (12.00 +0x1C8; the tick reads its
    // Entries at +0x2D0). Null where the class has no room for it.
    FIndicatedActorInfoArray* GetDeferredIndicatedActorList() const;
    // The squadmates' components (the owning player's GetSquadMemberPlayerStates, without the player).
    TArray<UFortControllerComponent_IndicatedActorManagement*> GetSquadComponents() const;
    void AddIndicatedActors(const TArray<AActor*>& SortedActors, const FIndicatedActorData& IndicatedActorData, float Now);
    template <class PredicateType>
    void RemoveIndicatedActors(const PredicateType& Predicate);

    DECLARE_FUNCTION(execAddActorsToIndicatedList);
    DECLARE_FUNCTION(execRemoveActorFromIndicatedList);
    DECLARE_FUNCTION(execRemoveGroupFromIndicatedList);
};
