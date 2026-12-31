#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Engine/NetSerialization.h"
#include "GameplayTagContainer.h"
#include "Math/Vector.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/NameTypes.h"
#include "UObject/Stack.h"

class AActor;
class UClass;

// Who else sees what a player is shown. 13.00 CL-13649278's table (0x6A00B70): None 0, SquadOnTeam 1, AllTeam 2.
struct EShareActorWith
{
    DefineUnrealEnum(EShareActorWith, FortniteGame)
};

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
    // Where the icon sits from the actor's location; the reveals pass 90 up (15.21).
    DefineOptionalUProperty(FVector, IndicatorOffset)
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

// 12.20+ (12.21 CL-12353830): the outline half of a reveal, split out of FIndicatedActorData (whose IndicatedType chose
// outline or icon up to 12.10). The owning client applies FriendlyStencilIndex / EnemyStencilIndex to the actor's custom
// depth stencil as the entry replicates (12.21 0x1BD6820 reads the two bytes as they are); MakeStenciledActorData
// (0x1DC8980) leaves both 0, so the server's add turns the names into indices.
struct FStenciledActorData
{
    DefineUnrealStruct(FStenciledActorData, FortniteGame)
    DefineUProperty(FString, GroupIdentifier)
    DefineUProperty(float, Duration)
    DefineUProperty(float, StepTime)
    DefineUProperty(uint8_t, ShareActorWith)
    DefineUProperty(FName, FriendlyStencilName)
    DefineUProperty(FName, EnemyStencilName)
    DefineUProperty(uint8_t, FriendlyStencilIndex)
    DefineUProperty(uint8_t, EnemyStencilIndex)
};

struct FStenciledActorInfoEntry : public FFastArraySerializerItem
{
    DefineUnrealStruct(FStenciledActorInfoEntry, FortniteGame)
    DefineUProperty(AActor*, Actor)
    DefineUProperty(float, StartTime)
    DefineUProperty(float, EndTime)
    DefineUStructProperty(FStenciledActorData, Data)
};

struct FStenciledActorInfoArray : public FFastArraySerializer
{
    DefineUnrealStruct(FStenciledActorInfoArray, FortniteGame)
    DefineUStructArrayProperty(FStenciledActorInfoEntry, Entries)
};

// The interrogation's reveal (12.00, Chapter 2 Season 2): the actors a player is shown through walls. The owning client
// draws IndicatedActorList as it replicates. The component's tick (12.00 CL-11556442 0x1B0BC20, intact) drops entries whose
// EndTime has passed or whose actor is gone, and moves DeferredIndicatedActorList's entries whose StartTime has passed into
// IndicatedActorList (MarkItemDirty); its bIncludeSquad branch is stripped to a GroupIdentifier copy. The three natives
// are stripped: AddActorsToIndicatedList's exec (0x25CD970) only frees its array copy (0x1AE11D0), the two Removes' execs
// (0x25CE3F0, 0x25CE500) call the shared empty function. Core restores them (HookNatives).
// 14.40 (CL-14550713) lost the move too: its tick (0x24390C0) takes a started deferred entry out and shows it nowhere, so
// nothing revealed with a StepTime was seen. TickComponent restores it.
class UFortControllerComponent_IndicatedActorManagement : public UFortControllerComponent
{
    DefineUnrealClass(UFortControllerComponent_IndicatedActorManagement, FortniteGame)
    DefineUStructProperty(FIndicatedActorInfoArray, IndicatedActorList)
    DefineUFunction(AddActorsToIndicatedList)
    DefineUFunction(RemoveActorFromIndicatedList)
    DefineUFunction(RemoveGroupFromIndicatedList)
    // 12.20+: the stenciled list and its three natives, stripped like the indicated ones (12.21: AddActorsToStenciledList's
    // exec 0x2730980 calls a body 0x1BC1DF0 that only frees its data copy; RemoveActorFromStenciledList shares
    // RemoveActorFromIndicatedList's stub exec 0x2670C80). The intact tick (slot 103, 0x1BEFE90) expires both lists'
    // entries and moves started deferred entries in, as for the indicated ones.
    DefineUStructProperty(FStenciledActorInfoArray, StenciledActorList)
    static bool HasStenciledActorList() { return Member_StenciledActorList.IsAvailable(); }
    DefineUFunction(AddActorsToStenciledList)
    DefineUFunction(RemoveActorFromStenciledList)
    DefineUFunction(RemoveGroupFromStenciledList)

public:
    void AddActorsToIndicatedList(TArray<AActor*>& IndicatedActors, const FIndicatedActorData& IndicatedActorData, bool bAllowOwningPlayer = true);
    void RemoveActorFromIndicatedList(AActor* IndicatedActor, uint8_t IndicatedType, bool bIncludeSquad);
    void RemoveGroupFromIndicatedList(const FString& GroupIdentifier, uint8_t IndicatedType, bool bIncludeSquad);
    void AddActorsToStenciledList(TArray<AActor*>& StenciledActors, const FStenciledActorData& Data);
    void RemoveActorFromStenciledList(AActor* StenciledActor, bool bIncludeSquad);
    void RemoveGroupFromStenciledList(const FString& GroupIdentifier, bool bIncludeSquad);

    static void HookNatives();
    // Not reflected: a second FIndicatedActorInfoArray right after IndicatedActorList (12.00 +0x1C8; the tick reads its
    // Entries at +0x2D0). Null where the class has no room for it.
    FIndicatedActorInfoArray* GetDeferredIndicatedActorList() const;
    // Not reflected: DeferredStenciledActorList, right after StenciledActorList (12.21 +0x410; the tick reads its Entries
    // at +0x518).
    FStenciledActorInfoArray* GetDeferredStenciledActorList() const;

private:
    static void HookStenciledNatives();
    static void HookTickComponent();
    void TickComponent();
    static void TickComponentHK(UFortControllerComponent_IndicatedActorManagement* This, float DeltaTime, int32_t TickType, void* ThisTickFunction);
    static inline void (*TickComponentOG)(UFortControllerComponent_IndicatedActorManagement* This, float DeltaTime, int32_t TickType, void* ThisTickFunction) = nullptr;

    DECLARE_FUNCTION(execAddActorsToIndicatedList);
    DECLARE_FUNCTION(execRemoveActorFromIndicatedList);
    DECLARE_FUNCTION(execRemoveGroupFromIndicatedList);
    DECLARE_FUNCTION(execAddActorsToStenciledList);
    DECLARE_FUNCTION(execRemoveActorFromStenciledList);
    DECLARE_FUNCTION(execRemoveGroupFromStenciledList);
};
