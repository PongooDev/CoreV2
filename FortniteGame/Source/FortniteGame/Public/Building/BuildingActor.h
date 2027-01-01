#pragma once

#include "FortTeamInfo.h"
#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "UObject/ScriptDelegates.h"


class AController;
class AFortPlayerController;
class ABuildingSMActor;
class UWorld;
struct FActorSpawnParameters;
class AFortPlayerState;
class UAbilitySystemComponent;
struct FGameplayEffectContextHandle;
class UFortBuildingActorSet;

class EFortBuildingPersistentState
{
    DefineUnrealEnum(EFortBuildingPersistentState, FortniteGame)
    DefineUEnumValue(Default)
    DefineUEnumValue(New)
    DefineUEnumValue(Searched)
};

// Why a building actor is initialized: InitializeBuildingActor and PostInitializeSpawnedBuildingActor take it. A UENUM in a
// namespace, so its native type is an int: 4.2's InitializeBuildingActor (0xAEB110) compares all of edx (mov r14d, edx;
// lea eax, [r14-1]; cmp eax, 1), and a bool passed there leaves edx's upper bytes to chance. When they aren't zero the
// piece skips the Spawned path: no Gameplay.Effect.Building.Create event, no ability system or BuildingAttributeSet, no
// build-up, so it stands at full health (#300). The values are the 3.0 to 4.2 SDKs' (Spawned was already 1 before).
namespace EFortBuildingInitializationReason
{
    enum Type : int32_t
    {
        StaticallyPlaced = 0,
        Spawned = 1,
        Replaced = 2,
        LoadedFromSave = 3,
        DynamicBuilderPlaced = 4,
        PlacementTool = 5,
        TrapTool = 6,
        None = 7,
    };
}

class ABuildingActor : public AActor
{
    DefineUnrealClass(ABuildingActor, FortniteGame)
    DefineUFunction(GetHealth)
    DefineUFunction(GetHealthPercent)
    DefineUFunction(GetMaxHealth)
    DefineUFunction(GetCentroid)
    DefineUFunction(GetOwningPlayerState)
    DefineUFunction(SetTeam)

public:
    // The builder's WorldPlayerId, narrowed with it: an int16 in 12.60 (CL-13315662 FPropertyParams 0x7FF61D29DCF8, +0x350).
    DefineNarrowedUProperty(int32_t, int16_t, OwnerPersistentID)
    // Spectator (the constructor's, 1.7.2 0x40B548) until the building gets one. A piece's team decides who may edit it:
    // ABuildingSMActor's CanBePlayerEdited (1.7.2 0x461EF0, 1.8 0x4646F0) lets only the editor's own team edit it, anyone
    // when it is Spectator. A trap's targets are filtered by it: a pawn on its team is friendly (AFortGameState 0x583360),
    // any other an enemy; no team is friendly to everyone (see FFortTargetFilter). 7.40 (CL-5046157) adds the replicated
    // TeamIndex next to it, which is what the building's team interface reads: give a building its team with SetTeam.
    DefineUProperty(EFortTeam, Team)
    // 7.40+ (CL-5046157): the replicated team the building's team interface reads.
    DefineOptionalUProperty(uint8_t, TeamIndex)
    static bool HasTeamIndex() { return Member_TeamIndex.IsAvailable(); }
    // UFortAbilitySystemComponent: a trap's holds the abilities its AbilitySet grants.
    DefineUProperty(UAbilitySystemComponent*, AbilitySystemComponent)
    // 2.5 (CL-3889387) dropped DefaultTags, leaving ConstTags and StaticGameplayTags.
    DefineUProperty(FGameplayTagContainer, DefaultTags)
    DefineUProperty(FGameplayTagContainer, StaticGameplayTags)
    bool HasDefaultTags() const { return Member_DefaultTags.IsAvailable(); }
    bool HasDefaultTag(const FGameplayTag& Tag) { return HasDefaultTags() && static_cast<FGameplayTagContainer&>(DefaultTags).HasTag(Tag); }
    DefineBitfieldUProperty(bDestroyed)
    DefineBitfieldUProperty(bPersistToWorld)
    DefineUProperty(int32_t, CurrentBuildingLevel)
    // Set on props and trees a player's new piece replaces: the piece kills them as it is placed.
    DefineBitfieldUProperty(bDestroyOnPlayerBuildingPlacement)
    DefineUProperty(float, CullDistance)
    DefineUProperty(float, BaselineScale)
    DefineUProperty(FMulticastScriptDelegate, OnDied)
    // Broadcast for each hit, with AFortPawn::OnDidDamage's parameters.
    DefineUProperty(FMulticastScriptDelegate, OnDamaged)
    static bool HasOnDamaged() { return Member_OnDamaged.IsAvailable(); }
    DefineBitfieldUProperty(bPlayerPlaced)
    static bool HasPlayerPlaced() { return Member_bPlayerPlaced.IsAvailable(); }
    DefineBitfieldUProperty(bFireBuiltAndDestroyedEvents)
    // The piece's UFortBuildingActorSet (its BuildTime and RepairTime), made with its ability system.
    DefineUProperty(UFortBuildingActorSet*, BuildingAttributeSet)
    static bool HasBuildingAttributeSet() { return Member_BuildingAttributeSet.IsAvailable(); }
    // Replicated. TakeDamage (4.2 0xABF040) does nothing to an invulnerable building; MakeBuildingActorsGod flips it.
    DefineBitfieldUProperty(bIsInvulnerable)
    // Off, none of its components goes into the navmesh (IsComponentRelevantForNavigation, 14.20 0x226AD30).
    DefineBitfieldUProperty(bIsNavigationRelevant)
    static bool HasNavigationRelevance() { return Member_bIsNavigationRelevant.IsAvailable(); }
    static bool HasInvulnerable() { return Member_bIsInvulnerable.IsAvailable(); }

    float GetHealth() const;
    float GetHealthPercent() const;
    // Whether the zone's structure count includes this piece: one alive, player built (IsPlayerBuilt, 1.8 0x47F850: an
    // OwnerPersistentID or bPlayerPlaced) and with bFireBuiltAndDestroyedEvents, which every ABuildingActor has by default
    // (1.8 0x458440), traps included. InitializeBuildingActor counts such a piece (1.8 0x47BED0) and OnDeathServer takes it
    // off (1.8 0x47AA10).
    bool CountsTowardStructureLimit() const;
    float GetMaxHealth() const;
    FVector GetCentroid() const;
    // UWorld::SpawnActor, on a Creative island into the level of the volume the building stands in (from 10.30).
    static ABuildingActor* SpawnBuildingActor(UWorld* World, UClass* Class, const FTransform& Transform, const FActorSpawnParameters& SpawnParameters);
    // Core's: whether a piece of Piece's class (its default object or an actor) placed at PieceTransform destroys this
    // actor, which the grid's query listed as in its way.
    bool IsDestroyedByPlacementOf(const ABuildingSMActor* Piece, const FTransform& PieceTransform) const;
    // Epic's virtual (21.40 slot 343, Natives::ABuildingActor_GetStructuralGridWorldLocationIndex): where the piece with
    // its pivot at Location and Rotation sits on the structural grid; a null argument takes the actor's own.
    FVector GetStructuralGridWorldLocation(const FVector* Location = nullptr, const FRotator* Rotation = nullptr) const;
    // Finds the slot once (from 3.0, where both of the function's properties are). False when it isn't found.
    static bool ResolveGetStructuralGridWorldLocation();
    // The player whose building this is: the match's player state whose WorldPlayerId is the building's
    // OwnerPersistentID (a player who left: the game mode's inactive ones, by their CachedPreviousWorldPlayerId). A
    // reflected native (7.10 0xD11970, 7.20 0xDED150); null without an owner, or on a build without the function.
    AFortPlayerState* GetOwningPlayerState() const;
    // Gives the building its team, on the server. 7.40 (CL-5046157) splits a building's team in two: Team (0x531, no
    // longer replicated) and the replicated uint8 TeamIndex (0x532). The building's team interface (GetTeam, 0xE38B80:
    // movzx eax, byte ptr [rcx+1F2h] off the interface at +0x340) reads TeamIndex, and so do CanBePlayerEdited
    // (0xE8EF90, which compares it with the editor's team only when it isn't 0) and InitializeBuildingActor (0xE3BD20).
    // Epic's virtual SetTeam (slot 0x126, 0xE4C820) writes both on the authority, and 7.40 reflects it (execSetTeam,
    // 0x16027B0), so it is called there. Before 7.40 Team is the replicated one and is written as it was.
    void SetTeam(uint8_t InTeam);
    // TEMPORARY (#701): "Team T, TeamIndex I, interface team G" for the bot-build and edit diagnostics; remove with them.
    FString DescribeTeamsForEditDiagnostic() const;
    // The virtual Die (Natives::ABuildingActor_DieIndex, found from SilentDie's call). 9.00 (CL-6337466) adds Epic's fifth
    // parameter, const FGameplayEffectContextHandle* (21.40 slot 297): 9.00's Die (0x1133040) copies the handle's shared
    // data from it when it isn't null (0x113310E), and SilentDie (0x115A890) passes null. 8.51's Die takes four
    // (SilentDie 0x10D5650 calls slot 0x820 with r9 last), so the fifth slot is never read there. Passing it only
    // through the four-argument call left the slot to the stack, and placing a piece over a prop crashed 9.00 (#663).
    void Die(FGameplayTag DeathReason, AController* EventInstigator, AActor* DamageCauser, const FGameplayEffectContextHandle* EffectContext = nullptr);

    // The actor's IFortInteractInterface::ServerOnAttemptInteract(const FInteractionType&) by a pawn, as a player's
    // AFortPlayerController::ServerAttemptInteract calls it. 11.20's implementation (0x1583200, interface slot 7) runs
    // CanInteract (0x155DD20: an IT_Simple on an actor whose interaction time is above 0 is refused) and then
    // BlueprintOnInteract(Pawn). Both read the pawn from the unreflected weak pointer just before InteractComponent (+0x14
    // on 11.20, after RequestingPlayerController; +0xC on 3.1), so it goes there too. RequestingPlayerController is null
    // unless given: a bot has no player controller.
    bool ServerOnAttemptInteract(AFortPawn* InteractingPawn, bool bLongPress, UObject* InteractComponent = nullptr, const FVector* InteractPoint = nullptr, AFortPlayerController* RequestingPlayerController = nullptr);

    void PostInitializeComponents();
    static void HookVTables();

private:
    static inline void (*PostInitializeComponentsOG)(ABuildingActor* This) = nullptr;
    static void PostInitializeComponentsHK(ABuildingActor* This);
};

class AFortPlacementActor : public ABuildingActor
{
    DefineUnrealClass(AFortPlacementActor, FortniteGame)

public:
    // What was spawned on it.
    DefineUProperty(FWeakObjectPtr, OccupyingActor)
    static bool HasOccupyingActor() { return Member_OccupyingActor.IsAvailable(); }
};
