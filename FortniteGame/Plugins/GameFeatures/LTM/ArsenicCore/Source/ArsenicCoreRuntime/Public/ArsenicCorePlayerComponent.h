#pragma once

#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/Stack.h"

class AController;
class AFortAthenaMutator_ArsenicCore;
class AFortPlayerStateAthena;

// 14.40's order (/Script/ArsenicCoreRuntime.EArsenicCorePlayerStatus). Ghost is what the game calls a Shadow.
enum class EArsenicCorePlayerStatus : uint8_t
{
    None,
    Human,
    Transforming_HumanToGhost,
    Ghost,
    EliminatedGhost
};

struct FArsenicCoreSquadMemberPlayerStatus
{
    DefineUnrealStruct(FArsenicCoreSquadMemberPlayerStatus, ArsenicCoreRuntime)
    DefineUProperty(AFortPlayerStateAthena*, SquadMemberPlayerState)
    DefineUProperty(uint8_t, SquadMemberPlayerStatus)

    static bool IsAvailable() { return Member_SquadMemberPlayerState.IsAvailable() && Member_SquadMemberPlayerStatus.IsAvailable(); }
};

// Midas' Revenge's part of a player's controller (14.40, ArsenicCorePlayerComponent_C). The client's halves (the OnReps) and
// the mutator's readers are intact; whatever made it and wrote it isn't in the build.
class UArsenicCorePlayerComponent : public UFortControllerComponent
{
    DefineUnrealClass(UArsenicCorePlayerComponent, ArsenicCoreRuntime)
    DefineUFunction(ServerClientIsReadyToSpawnAsGhost)
    DefineUFunction(SetSquadMemberArsenicCorePlayerStatus)
    DefineUFunction(GhostScreamFoundNoSurvivors)

public:
    // All replicated.
    DefineUProperty(AFortAthenaMutator_ArsenicCore*, ManagingMutator)
    DefineUProperty(uint8_t, CurrentPlayerStatus)
    DefineUProperty(uint8_t, ScreamFoundNoSurvivors)
    DefineUStructArrayProperty(FArsenicCoreSquadMemberPlayerStatus, SquadMemberPlayerStatuses)

    static bool IsAvailable()
    {
        return StaticClass() && Member_ManagingMutator.IsAvailable() && Member_CurrentPlayerStatus.IsAvailable() && Member_SquadMemberPlayerStatuses.IsAvailable()
            && FArsenicCoreSquadMemberPlayerStatus::IsAvailable();
    }

    // Core's: the controller's component, null where it has none.
    static UArsenicCorePlayerComponent* FindFor(AController* Controller);
    EArsenicCorePlayerStatus GetStatus() const { return static_cast<EArsenicCorePlayerStatus>(static_cast<uint8_t>(CurrentPlayerStatus)); }

    // The dead player's client has seen the drone's way to the Shadow's place.
    void ServerClientIsReadyToSpawnAsGhost_Implementation();
    void SetSquadMemberArsenicCorePlayerStatus(AFortPlayerStateAthena* PlayerState, EArsenicCorePlayerStatus NewPlayerStatus);
    void GhostScreamFoundNoSurvivors();

    static void HookVTables();

private:
    DECLARE_FUNCTION(execSetSquadMemberArsenicCorePlayerStatus);
    DECLARE_FUNCTION(execGhostScreamFoundNoSurvivors);
    static void ServerClientIsReadyToSpawnAsGhost_ImplementationHK(UArsenicCorePlayerComponent* This);
};
