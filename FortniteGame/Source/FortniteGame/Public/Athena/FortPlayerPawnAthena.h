#pragma once

#include "Athena/FortPlayerControllerAthena.h"
#include "GameplayCueInterface.h"
#include "GameplayEffectTypes.h"
#include "Pawns/FortPlayerPawn.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"

class AActor;
class IRepChangedPropertyTracker;
class UPrimitiveComponent;
struct FGameplayTagContainer;

// Battle Royale's player pawn (from 1.7.2; PlayerPawn_Athena_C).
class AFortPlayerPawnAthena : public AFortPlayerPawn
{
    DefineUnrealClass(AFortPlayerPawnAthena, FortniteGame)
    DefineUFunction(OnCapsuleBeginOverlap)
    DefineUFunction(ForceReviveFromDBNO)

public:
    // Broadcast with the pawn as it dies on the server (8.40: AFortPlayerPawnAthena slot 0x13D, 0xFAD7FD, after the
    // controller hears of the death). 8.40's Air Royale mutator binds its OnPawnDied to it on each pawn it seats.
    DefineUProperty(FMulticastScriptDelegate, OnFortPlayerDied)
    static bool HasOnFortPlayerDied() { return StaticClass() && Member_OnFortPlayerDied.IsAvailable(); }
    // From leaving the aircraft (0x415D90) until landing (0x41AB80).
    DefineUProperty(bool, bIsSkydiving)
    DefineUProperty(bool, bIsParachuteOpen)
    // Low enough in the skydive for AFortPlayerPawnAthena::Tick to look for the ground and open the parachute over it.
    DefineBitfieldUProperty(bIsBelowAutoDeployTestHeight)
    // A single bit from 7.40 (CL-5046157), a bool before.
    DefineBitfieldUProperty(bIsSkydivingFromBus)
    static ptrdiff_t IsSkydivingFromBusOffset() { return Member_bIsSkydivingFromBus.IsAvailable() ? Member_bIsSkydivingFromBus.GetOffsetChecked() : 0; }
    // AFortPlayerPawn's (a single bit from 7.40, beside bIsSkydivingFromBus).
    DefineBitfieldUProperty(bLocalIsSkydiving)
    static bool HasLocalIsSkydiving() { return Member_bLocalIsSkydiving.IsAvailable() && Member_bIsSkydivingFromBus.IsAvailable(); }
    static ptrdiff_t IsSkydivingOffset() { return Member_bIsSkydiving.GetOffsetChecked(); }
    static bool HasIsSkydiving() { return Member_bIsSkydiving.IsAvailable(); }
    // 1.8: the controller's loadout, copied by its Possess (0x444480). Every client sets up the glider of every pawn's
    // (OnRep_CustomizationLoadout, 0x43D4A0), and an empty one crashes them all.
    DefineUStructProperty(FFortAthenaLoadout, CustomizationLoadout)
    // 8.20 (CL-5625478): AFortPlayerPawn::CosmeticLoadout (OnRep_CosmeticLoadout), the same loadout; found through the
    // class chain.
    DefineUStructProperty(FFortAthenaLoadout, CosmeticLoadout)
    // 14.00: the loadout that replicates (OnRep_BaseCosmeticLoadout). CosmeticLoadout no longer does: every side builds its
    // own from this one and the item swaps in AppliedSwaps (0x29A1A30, which the OnRep and the build's setter 0x2992C70
    // call), so a direct write to it on the server needs CallCosmeticLoadoutOnRep.
    DefineUStructProperty(FFortAthenaLoadout, BaseCosmeticLoadout)
    static bool HasBaseCosmeticLoadout() { return Member_BaseCosmeticLoadout.IsAvailable(); }
    // How many teammates are reviving the pawn (AFortPlayerControllerAthena::ServerDBNOReviveStarted and Interrupted).
    DefineUProperty(uint8_t, DBNORevivalStacking)
    static bool HasDBNORevivalStacking() { return Member_DBNORevivalStacking.IsAvailable(); }
    // The pawn the death camera turns to (the eliminator's), set by the controller's pawn-death handler, and who a player
    // spectating this pawn watches next (AFortGameModeAthena::HandlePawnDied sets a bot's).
    DefineUProperty(APawn*, KillerForSpectatorRotation)
    static bool HasKillerForSpectatorRotation() { return Member_KillerForSpectatorRotation.IsAvailable(); }
    // The pawn is relevant to its whole team, not only its squad (IsNetRelevantFor, 3.2 0x9EEEA0), so its
    // teammates see it on the map wherever it is. AFortGameModeAthena::FinishRestartPlayer (0x9B6310) sets it on a player's
    // new pawn in a large team game, but not in 50v50.
    DefineUProperty(bool, bTeamMembersAlwaysRelevant)
    static bool HasTeamMembersAlwaysRelevant() { return Member_bTeamMembersAlwaysRelevant.IsAvailable(); }
    // How far the pawn fell when it last landed hard enough to be hurt (from 4.0). The falling-damage handler (5.10
    // 0xBEE1D0) sets it on the server as it applies the damage tagged Gameplay.Damage.Environment.Falling, and the death
    // report's Distance is this for a fall (the DBNO handling, 5.10 0xC11510).
    DefineUProperty(float, LastFallDistance)
    static bool HasLastFallDistance() { return Member_LastFallDistance.IsAvailable(); }
    // From 5.40: what the pawn's StartDBNO broadcasts as it goes down (5.40 0xC688B2, after it sets bIsDBNO and before
    // the DBNO ability's gameplay event). A Blueprint delegate without parameters.
    DefineUProperty(FMulticastScriptDelegate, OnPlayerStartDBNO)
    static bool HasOnPlayerStartDBNO() { return Member_OnPlayerStartDBNO.IsAvailable(); }

    // The death report's distance (FDeathInfo::Distance) as the DBNO handling (5.10 0xC11510) works it out: the eliminator's
    // pawn's distance (AActor::GetDistanceTo), or the fall's when the damage tags hold the falling damage tag.
    static float GetDeathInfoDistance(AFortPawn* Victim, APawn* FinisherPawn, const FGameplayTagContainer& DamageTags);

    bool HasCustomizationLoadout() { return Member_CustomizationLoadout.IsAvailable() || Member_BaseCosmeticLoadout.IsAvailable() || Member_CosmeticLoadout.IsAvailable(); }
    // The pawn's loadout that replicates, whichever the build has; null where it has none.
    FFortAthenaLoadout* GetCosmeticLoadout() const
    {
        return Member_CustomizationLoadout.IsAvailable() ? &static_cast<FFortAthenaLoadout&>(CustomizationLoadout)
            : Member_BaseCosmeticLoadout.IsAvailable() ? &static_cast<FFortAthenaLoadout&>(BaseCosmeticLoadout)
            : Member_CosmeticLoadout.IsAvailable() ? &static_cast<FFortAthenaLoadout&>(CosmeticLoadout) : nullptr;
    }
    // The loadout's OnRep, by the build's name, run on the server too after GetCosmeticLoadout()'s loadout was written.
    void CallCosmeticLoadoutOnRep();

    // The build's BeginSkydiving (Natives::AFortPlayerPawnAthena_BeginSkydiving, 21.40's AFortPlayerPawn::BeginSkydiving),
    // which ExitAircraft calls on a player's new pawn; Core's player bots skydive through it. FortPlayerPawnAthena.cpp:
    // on 1.7.2 to 1.8.2 it runs as 1.9's does for a pawn whose controller isn't a player's.
    void BeginSkydiving(bool bFromBus);
    // Core's, for a skydiving pawn without a player controller on 1.7.2 to 1.9.1 (CoreV2 #877): sets
    // bIsBelowAutoDeployTestHeight, which the build's Tick only does for a player's there. Nothing from 1.10 on.
    void UpdateBelowAutoDeployTestHeight();

    // 1.8.1's auto pickup (0x42A570), restored where the build strips it (1.8.2): the capsule's overlap with ammo, a
    // trap or a resource picks it up.
    void OnCapsuleBeginOverlap(UPrimitiveComponent* OverlappedComp, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32_t OtherBodyIndex, bool bFromSweep, const void* SweepResult);

    // FortPlayerPawnAthena.cpp: the server part of AFortPlayerPawn::StartDBNO (the pawn going down), which the build cuts
    // out: the items whose definition has bDropOnDBNO (5.40's The Getaway jewel) leave the downed pawn. It runs when the
    // build's StartDBNO broadcasts the pawn's OnPlayerStartDBNO (HandlePlayerStartDBNO); Core's knock for a bot
    // (FCoreAthenaBotController::EnterDBNO) calls it too.
    void StartDBNO();

    // Binds the pawn's OnPlayerStartDBNO to Core's HandlePlayerStartDBNO, once (AFortPlayerController::Possess: the pawn
    // a player plays). Nothing where HookVTables added no HandlePlayerStartDBNO.
    void BindPlayerStartDBNO();

    // Core's (CoreV2 #788, the owner's call): from 10.00 GA_Athena_MedConsumable_Parent's Triggered branch executes its
    // GC_PotionConsumed (GameplayCue.Shield.PotionConsumed) itself, server side, when the item HealsShields or
    // HealthIsEffective: K2_ExecuteGameplayCue under the drinker's target-data prediction key, so the multicast skips the
    // drinker's own client (IsLocalClientKey) and no client predicts it (its branch returns at IsServer). The GE it
    // applies (GE_Athena_MedConsumable_Parent) has no cue list, where an item's own GE with the cue in it
    // (GE_Athena_ShieldSmall, unused from 10.00) went out to every client. Core binds the player's ability system's
    // OnGameplayEffectAppliedDelegateToSelf, once per ability system (AFortPlayerController::Possess), and when that GE
    // is applied for such an ability executes the same cue again with no prediction key, so the drinker sees it too.
    // Nothing where the delegate or the ability class isn't found, or where the effect's own cue list has the cue.
    void BindMedConsumableCueForDrinker();

    // From 6.21 (CL-4526925; Final, BlueprintAuthorityOnly, no parameters; 21.40 gives it an AController*
    // EventInstigator): gets a downed pawn up without a reviver. The Butterfly's mutator
    // (AFortAthenaMutator_ButterflyEvent) calls it for every downed player it gathers before the event takes them to
    // the In-Between. The build strips it (FortPlayerPawnAthena.cpp); Core's body is inferred.
    void ForceReviveFromDBNO(AController* EventInstigator = nullptr);

    // 11.10+ (edited per pawn class).
    DefineUProperty(bool, bShouldDropItemsOnDeath)
    static bool HasShouldDropItemsOnDeath() { return Member_bShouldDropItemsOnDeath.IsAvailable(); }
    // 11.20+ (edited per pawn class; 12.00's MANG henchmen and bosses turn both off). The death's kill feed line and the
    // killer's elimination credit; 12.00 has no reader left of either (the server's death code is stripped), only the
    // knock's bShouldPawnDBNODisplayOnKillFeed check (CL-11556442 0xffff800890421730).
    DefineUProperty(bool, bShouldPawnDeathDisplayOnKillFeed)
    static bool HasShouldPawnDeathDisplayOnKillFeed() { return Member_bShouldPawnDeathDisplayOnKillFeed.IsAvailable(); }
    DefineUProperty(bool, bShouldPawnAwardPoints)
    static bool HasShouldPawnAwardPoints() { return Member_bShouldPawnAwardPoints.IsAvailable(); }

    // The pawn's copy of its ability system's MinimalReplicationTags, for every client but its own (COND_SkipOwner). The
    // ability system itself doesn't reach them: AFortPlayerStateAthena::ReplicateSubobjects (14.00 0x2017DF0) leaves it out
    // for a connection that neither owns nor spectates the player where its ReplicationProxyEnabled is set.
    DefineUStructProperty(FMinimalReplicationTagCountMap, FastReplicationMinimalReplicationTags)
    // Likewise its ability system's ActiveGameplayCues and MinimalReplicationGameplayCues (from 14.00; 13.40 has
    // SimulatedProxyGameplayCues for the latter, and fills it itself).
    DefineUStructProperty(FMinimalGameplayCueReplicationProxy, SimulatedProxyActiveGameplayCues)
    DefineUStructProperty(FMinimalGameplayCueReplicationProxy, SimulatedProxyMinimalReplicationGameplayCues)

    // FortPlayerPawnAthena.cpp: the server part 14.00 cuts out of the build's PreReplication, run right after it.
    void PreReplication(IRepChangedPropertyTracker& ChangedPropertyTracker);

    // FortPlayerPawnAthena.cpp: ForceReviveFromDBNO's exec and its stripped call, then the pickup natives
    // (HookPickupNatives).
    static void HookNatives();
    // From 5.40 (UFortWorldItemDefinition's bDropOnDBNO): Core's HandlePlayerStartDBNO, the native OnPlayerStartDBNO
    // calls. Where it can't be added, StartDBNO's slot instead, so the server part runs after the build's.
    static void HookVTables();

private:
    DECLARE_FUNCTION(execOnCapsuleBeginOverlap);
    DECLARE_FUNCTION(execHandlePlayerStartDBNO);
    DECLARE_FUNCTION(execForceReviveFromDBNO);

    // FortPlayerPawnPickup.cpp: the stripped auto pickup (OnCapsuleBeginOverlap), restored.
    static void HookPickupNatives();
    static void ForceReviveFromDBNOHK(AFortPlayerPawnAthena* This);
    // InternalConvertPawn's SetHealth on a knocked pawn, on a build that inlined its ForceReviveFromDBNO away.
    static void ConvertedFromDBNOSetHealthHK(AFortPlayerPawnAthena* This, float Health);
    static inline void (*ConvertedFromDBNOSetHealthOG)(AFortPlayerPawnAthena* This, float Health) = nullptr;

    static inline UFunction* HandlePlayerStartDBNOFunction = nullptr;

    // Swaps PreReplication's slot where the build's own doesn't copy the tags or the cues.
    // 21.40's name; stripped in every client. AFortPlayerPawn has the virtual, the Athena pawn an override.
    void PerformSupplementalKillVolumeSweep();
    static void PerformSupplementalKillVolumeSweepHK(AFortPlayerPawnAthena* This);
    static void HookSupplementalKillVolumeSweep();

    static void HookPreReplication();
    static void PreReplicationHK(AFortPlayerPawnAthena* This, IRepChangedPropertyTracker& ChangedPropertyTracker);
    static inline bool bCopyReplicationTags = false;
    static inline bool bCopyReplicationCues = false;
    static inline void (*PreReplicationOG)(AFortPlayerPawnAthena* This, IRepChangedPropertyTracker& ChangedPropertyTracker) = nullptr;

    static void StartDBNOHK(AFortPlayerPawnAthena* This);
    static inline void (*StartDBNOOG)(AFortPlayerPawnAthena* This) = nullptr;
};
