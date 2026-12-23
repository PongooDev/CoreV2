#pragma once

#include "Building/BuildingSMActor.h"
#include "GameplayTagContainer.h"
#include "StructArray.h"
#include "UObject/Stack.h"

#include <cstdint>

class ABuildingTrap;
class UFunction;

struct FBASEGameplayEffect
{
    DefineUnrealStruct(FBASEGameplayEffect, FortniteGame)

public:
    DefineUProperty(UClass*, Effect)
    // INDEX_NONE: the B.A.S.E.'s own level.
    DefineUProperty(int32_t, LevelOverride)
    static bool IsAvailable() { return Member_Effect.IsAvailable() && Member_LevelOverride.IsAvailable(); }
};

// The Constructor's B.A.S.E. The build itself finds the buildings in its area (UpdateAffectedNeighbors) and puts
// BASEBuildingApplicationEffects on them; the traps attached to them are UpdateAffectedTraps' work, which is stripped with
// AddTrapToBase and RemoveTrapFromBase. What fills BASEFriendlyApplicationTrapEffects: B_Perk_C_Constructor_BASE's
// SetupTrapEffects for the team perk Supercharged Traps (GE_Perk_L_SuperchargedTraps_TrapDamag_Mult, once per Constructor,
// so the list may hold the same effect several times).
class AFortConstructorBASE : public ABuildingSMActor
{
    DefineUnrealClass(AFortConstructorBASE, FortniteGame)

public:
    DefineUStructArrayProperty(FBASEGameplayEffect, BASEFriendlyApplicationTrapEffects)
    // On every effect the B.A.S.E. applies; the build takes a building's effects off by it.
    DefineUProperty(FGameplayTag, InBASETag)
    DefineUProperty(int32_t, BASELevel)

    static void HookTimers();

private:
    void UpdateAffectedTraps();
    void AddTrapToBase(ABuildingTrap* Trap);
    void RemoveTrapFromBase(ABuildingTrap* Trap);
    void HandleDestroyed(AActor* DestroyedActor);
    DECLARE_FUNCTION(execHandleDestroyed);

    static UFunction* HandleDestroyedFunction;
};
