#pragma once

#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Engine/NetSerialization.h"
#include "Pawns/FortPawn.h"
#include "Templates/SubclassOf.h"
#include "UObject/Stack.h"
#include "UObject/WeakObjectPtr.h"

class AController;
class AFortPickup;
class AFortPlayerPetRepState;
class UFortHero;
class UFortItem;
class UFortPersonalVehicleItem;
class UFortWorldItemDefinition;
class UFortMontageItemDefinitionBase;
class UAthenaGliderItemDefinition;

// From 6.00: what AFortPlayerPawn::SetInVortex gives a pawn in a vortex (FVortexParams, the same 16 bytes on 6.00 to
// 6.20). In a vortex the skydive's and the glider's gravity (UFortMovementComp_Character, 6.10 0x10431D0) is the vortex's
// own control params' (a glider climbs), and below GravityFloorAltitude + GravityFloorWidth it blends towards
// GravityFloorGravityScalar.
struct FVortexParams
{
    float GravityFloorAltitude;
    float GravityFloorWidth;
    float GravityFloorGravityScalar;
    float GravityFloorTerminalVelocity;
};

// The pawn's zipline ride (AFortPlayerPawn::ZiplineState), as 7.20 (CL-4727874) has it (0x28 bytes): the zipline, whether
// the pawn rides it and whether it jumped off, the counter the owning client raises with each change it sends
// (ServerSendZiplineState), where on the line it hangs, and two times the client keeps for itself (RepSkip, so the RPC
// doesn't carry them): when the ride began and when a jump ended it.
struct FZiplinePawnState
{
    DefineUnrealStruct(FZiplinePawnState, FortniteGame)

public:
    DefineUProperty(AActor*, Zipline)
    DefineUProperty(bool, bIsZiplining)
    DefineUProperty(bool, bJumped)
    DefineUProperty(int32_t, AuthoritativeValue)
    DefineUProperty(float, TimeZipliningBegan)
    DefineUProperty(float, TimeZipliningEndedFromJump)
    static bool HasZipline() { return Member_Zipline.IsAvailable(); }
    static bool HasRideTimes() { return Member_TimeZipliningBegan.IsAvailable() && Member_TimeZipliningEndedFromJump.IsAvailable(); }
};

// How hard ServerOnExitVehicle tries (10.40+; before, it takes nothing).
class ETryExitVehicleBehavior
{
    DefineUnrealEnum(ETryExitVehicleBehavior, FortniteGame)
    DefineUEnumValue(ForceAlways)
};

// The pawn's vehicle seat (AFortPlayerPawn::VehicleStateRep / VehicleStateLocal, 3.5+; 11.00 CL-9603448: 0x20 bytes, the
// vehicle at +0x0, SeatIndex at +0xC). Only the vehicle is declared.
struct FVehiclePawnState
{
    DefineUnrealStruct(FVehiclePawnState, FortniteGame)

public:
    DefineUProperty(AActor*, Vehicle)
    static bool HasVehicle() { return Member_Vehicle.IsAvailable(); }
};

// 13.20 (CL-13777676): what the client asks for with a pickup, the one parameter struct that took the place of
// ServerHandlePickup's, ServerHandlePickupWithSwap's and ServerHandlePickupWithRequestedSwap's own parameters (0x24 bytes).
struct FFortPickupRequestInfo
{
    DefineUnrealStruct(FFortPickupRequestInfo, FortniteGame)

public:
    DefineUProperty(FGuid, SwapWithItem)
    DefineUProperty(float, FlyTime)
    DefineUProperty(FVector, Direction)
    DefineBitfieldUProperty(bPlayPickupSound)
    DefineBitfieldUProperty(bUseRequestedSwap)
};

// 12.00+: the stats a pawn's cosmetics show (a progressive outfit's level), replicated to every client. The pawn registers the
// names its cosmetics watch (13.00 0x2798030 -> 0x21EBAA0, values 0) and possession by a player hands the array that
// player's StatManager, which fills the values (0x21EC130). A bot's controller has no StatManager.
struct FFortClientObservedStat : public FFastArraySerializerItem
{
    DefineUnrealStruct(FFortClientObservedStat, FortniteGame)
    DefineUProperty(FName, StatName)
    DefineUProperty(int32_t, StatValue)
    static bool IsWritable() { return Member_StatName.IsAvailable() && Member_StatValue.IsAvailable(); }
};

struct FFortClientObservedStatArray : public FFastArraySerializer
{
    DefineUnrealStruct(FFortClientObservedStatArray, FortniteGame)
    DefineUStructArrayProperty(FFortClientObservedStat, ObservedStats)
    static bool IsWritable() { return Member_ObservedStats.IsAvailable() && FFortClientObservedStat::IsWritable(); }
};

class AFortPlayerPawn : public AFortPawn
{
    DefineUnrealClass(AFortPlayerPawn, FortniteGame)
    DefineUFunction(ServerReviveFromDBNO)
    DefineUFunction(ManualReviveFromDBNO)
    DefineUFunction(ServerSendZiplineState)
    DefineUFunction(OnRep_ZiplineState)
    DefineUFunction(ServerHandlePickup)
    DefineUFunction(ServerHandlePickupWithSwap)
    // 8.50 (CL-6058028).
    DefineUFunction(ServerHandlePickupWithRequestedSwap)
    // 13.20 (CL-13777676): the only pickup RPC. ServerHandlePickup stays as a plain native that sends it.
    DefineUFunction(ServerHandlePickupInfo)
    DefineUFunction(IsUsingPersonalVehicle)
    // 9.10 on.
    DefineUFunction(GetVehicleActor)
    DefineUFunction(GetVehicle)
    DefineUFunction(ServerOnExitVehicle)
    // 13.00 on.
    DefineUFunction(GetTetherPawn)
    DefineUFunction(PushAnimBPOverride)
    DefineUFunction(PopAnimBPOverride)
    DefineUFunction(PushFootstepBankOverride)
    DefineUFunction(PopFootstepBankOverride)
    DefineUFunction(OnRep_AnimBPOverride)
    DefineUFunction(OnRep_FootstepBankOverride)
    DefineUFunction(SetClientObservedStatsFromAnotherPawn)
    // 8.20 on.
    DefineUFunction(UpdateGameStateModifiedGravity)
    // 11.00 on (synced emotes).
    DefineUFunction(PlayGroupEmote)
    // 10.30 on.
    DefineUFunction(ForceOpenParachuteAndOverrideGlider)
    // 12.00 on: carrying a downed player.
    DefineUFunction(ServerThrowCarriedPlayer)
    DefineUFunction(LocalThrowCarriedPlayer)
    // 12.61 on, with the replicated bHasStartedFloating (12.60 has StartFloating and EndFloating alone).
    DefineUFunction(StartFloating)
    DefineUFunction(EndFloating)
    DefineUFunction(HasStartedFloating)
    DefineUFunction(IsInFloatingMovement)

public:
    DefineUProperty(FGuid, LastEquippedWeaponGUID)
    // 7.10's name for it (CL-4667333 +0x14F8): gadgets count as the last equipped item too.
    DefineUProperty(FGuid, LastEquippedWeaponOrGadgetGUID)
    // Only its offset: 8.40's unreflected LastEquippedWeaponOrGadgetGUID sits 0x20 bytes before it.
    DefineUProperty(UObject*, VehicleInputComponent)
    // A DBNO revive applies one of these, healing to SetByCallerReviveHealth, then sends EventReviveTag, which plays the
    // getting-up ability (Battle Royale: GAB_AthenaDBNORevive on Event.RevivedAthena).
    DefineUProperty(UClass*, SelfReviveGameplayEffect)
    DefineUProperty(UClass*, TeammateReviveGameplayEffect)
    DefineUStructProperty(FScalableFloat, SetByCallerReviveHealth)
    // How long a pawn doesn't pick its own drop up again by walking over it (Default.AutoPickup.DropRepickupDelay, 10s in
    // 15.10): AFortPickup::CheckForRePickup.
    DefineUStructProperty(FScalableFloat, AutoPickupDropRepickupDelay)
    static bool HasAutoPickupDropRepickupDelay() { return Member_AutoPickupDropRepickupDelay.IsAvailable(); }
    DefineUProperty(FGameplayTag, EventReviveTag)
    // The hero the pawn plays (set with the controller's hero; not replicated).
    DefineUProperty(TWeakObjectPtr<UFortHero>, Hero)
    // 11.10 (CL-9901083, +0x18B8) keeps it as a plain object pointer, of the same size.
    UFortHero* GetHero() const;
    // 11.10+: ServerPlayEmoteItem's number.
    DefineUProperty(float, EmoteRandomNum)
    static bool HasEmoteRandomNum() { return Member_EmoteRandomNum.IsAvailable(); }
    // EFortPawnStasisMode: the pawn may not act while it is anything but None.
    DefineUProperty(uint8_t, StasisMode)
    // From 3.5: set while the player's controller takes this pawn back from the remote-controlled pawn they flew (the
    // Guided Missile's; AFortRemoteControlledPawnAthena, 5.41 0x1234EA0 around its Possess). The pawn isn't new to the
    // player then: AFortPlayerPawnAthena::PossessedBy (5.41 0xC63200) skips the game mode's effects while it is set. A
    // single bit from 7.40 (CL-5046157), as is bIsInVortex.
    DefineBitfieldUProperty(bBeingRepossessed)
    // From 6.00: whether the pawn is in a vortex (the cube's, under the floating island: BGA_DudeBro_Area_Effect's funnel
    // gives an entering pawn GE_DudeBro_Area_Effect, whose GA_DudeBro_Vortex calls SetInVortex, 6.10 0x11FE900, the
    // pawn's virtual), and the gravity floor its movement has there. The funnel's end overlap removes the effect, which
    // cancels the ability, and its end calls SetInVortex(false).
    DefineBitfieldUProperty(bIsInVortex)
    DefineUProperty(FVortexParams, VortexParams)
    // From 6.00: the anim Blueprint and footstep bank a held gadget gives the pawn (replicated; their OnReps swap the
    // mesh's anim class, keeping OriginalAnimBP, and the footsteps' bank, on the server and each client).
    DefineUProperty(UClass*, AnimBPOverride)
    DefineUProperty(UObject*, FootstepBankOverride)
    DefineUStructProperty(FFortClientObservedStatArray, ClientObservedStats)
    // 11.00 on: the synced emote's partner (GAB_GroupEmoteRequest sets it on both pawns).
    DefineUProperty(AFortPlayerPawn*, GroupEmoteLookTarget)
    // The gliders that take the place of the loadout's, the last on top (replicated; OnRep_GliderOverride), and whether
    // the landing pops the top one (10.31 0x198C3B0 does it and clears the flag).
    DefineUProperty(TArray<UAthenaGliderItemDefinition*>, GliderOverrideStack)
    DefineUProperty(bool, bResetGliderOverrideOnLanding)
    // 12.00 on: the downed player this pawn carries (null on builds without carrying).
    DefineOptionalUProperty(AFortPlayerPawn*, DBNOHoistee)

    // From 6.00: the equipped pet's server side (null without a pet).
    DefineUProperty(AFortPlayerPetRepState*, PetState)
    static bool HasPetState() { return Member_PetState.IsAvailable(); }

    // Epic's getter (5.41 0x11820E0). False where the build has no remote-controlled pawns.
    bool IsBeingRepossessed() const { return Member_bBeingRepossessed.IsAvailable() && bBeingRepossessed; }
    // Epic's getter (AFortPlayerPawn::IsInVortex, 6.10 0x158E8C0's native). False before 6.00, which has no vortex.
    bool IsInVortex() const { return Member_bIsInVortex.IsAvailable() && bIsInVortex; }
    static bool HasVortexParams() { return Member_VortexParams.IsAvailable(); }

    // bIgnoreStatClamp (reflected from 9.00): without it Save the World's stat clamp applies (CombatStatClampsPerTheater).
    void ResetGameplayAttributes(const bool bIgnoreStatClamp = false);
    bool EquipLastWeapon();
    // 3.0 and later: whether the pawn rides its personal vehicle (movement style PersonalVehicle, which the pawn sets while
    // it has Gameplay.Action.Player.PersonalVehicle). False where the build has no such function.
    bool IsUsingPersonalVehicle() const;
    // 3.0 and later (21.40's name; stripped with TogglePersonalVehicle_Implementation, which calls it): mounts or
    // dismounts the personal vehicle VehicleItem, through its PersonalVehicleAbility.
    void TogglePersonalVehicle(bool bOn, UFortPersonalVehicleItem* VehicleItem);
    AActor* GetVehicleActor() const;
    // The build's own (14.10 0x2A361B0; a native, not an RPC): out of the vehicle, whatever is in the way, and next to it.
    void ServerOnExitVehicle();
    // 13.00 and later: the pawn this one is tethered to (the Loot Shark it rides), null where the build has no such function.
    AActor* GetTetherPawn() const;
    // The build's own (12.61, CL-13498980): swimming in the water storm, the custom movement mode Floating. StartFloating
    // (0x23420B0) sets bHasStartedFloating, whose OnRep (0x232D6B0) starts it on the clients; until EndFloating (0x23028B0)
    // UFortMovementComp_Character::SetMovementMode (0x20DD2E0) turns every other mode into it (Fort.ForceFloatingMode).
    static bool HasFloating();
    void StartFloating();
    void EndFloating();
    bool HasStartedFloating() const;
    bool IsInFloatingMovement() const;
    // A long interaction's animation (holding interact on a container or a downed teammate), which the controller's
    // long-interaction start asks of its pawn after OnStartLongInteract unless that skips it: the pawn's virtual (5.30
    // AFortPlayerPawnAthena slot 0x1B8, 0x117EAE0; 5.40 slot 0x1C4, 0x118B8E0) activates the abilities tagged
    // Gameplay.Action.Player.InteractSearch, which GAS_DefaultPlayer's GA_DefaultPlayer_InteractSearch is: its Search
    // montage (an intro, then a loop), played through the ability system and so replicated to every client. 21.40 calls
    // the pair StartItemInteractionAbility and StopItemInteractionAbility and picks the tag by an EItemInteractionType
    // (GetItemInteractAbilityTag); these builds have only the search. False when nothing activated.
    bool StartItemInteractionAbility();
    // Its end (the next slot: 5.30 0x117ECE0, 5.40 0x118B9E0), when the interaction completes or is let go:
    // CancelAbilities with that tag, which stops the montage.
    void StopItemInteractionAbility();
    // 1.8's revive (0x7FF160), restored where the build strips ServerReviveFromDBNO_Implementation (1.8.1). 21.40's
    // signature; 11.00's ManualReviveFromDBNO with an effect override runs its two parts itself.
    void ServerReviveFromDBNO_Implementation(AController* EventInstigator);
    // 9.10+ (21.40's signature): the weapon or gadget EquipLastWeapon goes back to. A definition's ServerExecute calls it
    // when one is equipped; 9.10 strips it.
    void SetLastEquippedWeaponOrGadget(const UFortItem* Item, const UFortWorldItemDefinition* ItemDefinition);
    // The pickup RPC, called as the game calls it (through ProcessEvent, which runs it in place on the server).
    void ServerHandlePickup(AFortPickup* Pickup, float InFlyTime, const FVector& InStartDirection, bool bPlayPickupSound);
    // 1.8.1's pickup RPC (0x80A2C0, with AFortPlayerPawnAthena's 0x4349E0), restored where the build strips
    // ServerHandlePickup_Implementation (1.8.2).
    void ServerHandlePickup_Implementation(AFortPickup* Pickup, float InFlyTime, const FVector& InStartDirection, bool bPlayPickupSound);
    // The pickup that takes the place of one of the player's items (Swap, the item's guid), where the build strips
    // ServerHandlePickupWithSwap_Implementation (7.30 and 7.40: the shared empty function). 7.40's client sends it when the
    // player holds interact on a pickup ("swap the item in the currently selected slot"), the only way the server learns
    // which item to give up there, as 7.40 keeps the quickbars on the client.
    void ServerHandlePickupWithSwap_Implementation(AFortPickup* Pickup, const FGuid& Swap, float InFlyTime, const FVector& InStartDirection, bool bPlayPickupSound);
    // 8.50's hold to swap (CL-6058028: the shared empty function, slot 0x1B8). The pickup's interact (0x1462D10) sends it
    // in place of ServerHandlePickup while the controller's bTryPickupSwap is set (interact held), Swap being the held
    // weapon's ItemEntryGuid: the held item goes even when the backpack has room.
    void ServerHandlePickupWithRequestedSwap_Implementation(AFortPickup* Pickup, const FGuid& Swap, float InFlyTime, const FVector& InStartDirection, bool bPlayPickupSound);
    // 13.20's pickup RPC (CL-13777676: the shared empty function, slot 0x1ED), which carries what the three above did.
    void ServerHandlePickupInfo_Implementation(AFortPickup* Pickup, const FFortPickupRequestInfo& Params);
    // Whether Pickup was taken with ServerHandlePickupWithRequestedSwap; asked once, when it arrives
    // (AFortPickup::GivePickupToPlayer).
    static bool ConsumeRequestedSwap(const AFortPickup* Pickup);

    static ptrdiff_t LastEquippedWeaponGUIDOffset();
    static ptrdiff_t StasisModeOffset() { return Member_StasisMode.GetOffsetChecked(); }
    // The game's own (Natives::AFortPlayerPawn_SetStasisMode, where read): StasisMode and the pawn's reaction to it
    // (EFortPawnStasisMode; 2 holds the pawn where it is). False where the build's isn't read.
    bool SetStasisMode(uint8_t NewStasisMode);
    // From 6.00 (the gadgets' anim and footstep overrides: Shadow Stones, 6.21's Butterfly ghost): the pawn's priority
    // stacks of overrides, the highest on top (FortPlayerPawn.cpp). UFortGadgetItemDefinition::ApplyGadgetData pushes a
    // held gadget's, RemoveGadgetData pops them. The client builds strip all four.
    void PushAnimBPOverride(int32_t Priority, UClass* InAnimBPOverride);
    void PopAnimBPOverride(int32_t Priority, UClass* InAnimBPOverride);
    void PushFootstepBankOverride(int32_t Priority, UObject* InFootstepBankOverride);
    void PopFootstepBankOverride(int32_t Priority, UObject* InFootstepBankOverride);
    void SetClientObservedStatsFromAnotherPawn(AFortPlayerPawn* OtherPawn);

    // From 7.00 (ziplines): the ride's state, replicated (OnRep_ZiplineState sets the zipline movement), and the jump off
    // it, which the server launches as the client does. The jump's two are curve table rows (7.10 +0x1268, 7.20 +0x1270),
    // not scalable floats; 7.00 has neither.
    DefineUStructProperty(FZiplinePawnState, ZiplineState)
    static bool HasZiplineState() { return Member_ZiplineState.IsAvailable(); }
    DefineUStructProperty(FCurveTableRowHandle, ZiplineJumpDampening)
    DefineUStructProperty(FCurveTableRowHandle, ZiplineJumpStrength)
    static bool HasZiplineJump() { return Member_ZiplineJumpDampening.IsAvailable() && Member_ZiplineJumpStrength.IsAvailable(); }
    // The server's own record of the seat the pawn sits in; AFortPlayerPawn::ServerOnExitVehicle (11.00 0x1ADA310) clears
    // it only after the vehicle's OnExitVehicle has run.
    DefineUStructProperty(FVehiclePawnState, VehicleStateLocal)
    static bool HasVehicleStateLocal() { return Member_VehicleStateLocal.IsAvailable() && FVehiclePawnState::HasVehicle(); }
    // Restored (7.20 strips it, 7.10 0x129AAB0): the owning client's ride state, taken when newer than the server's.
    void ServerSendZiplineState_Implementation(const FZiplinePawnState& InZiplineState);

    // Restored: AFortGameModeZone::LandscapeFailsafeKillTick's kill of a player who fell through the landscape.
    void LandscapeFailsafeKill(uint8_t UnderLandscapeFailsafe);
    static void HookCallSites();

    // Server, Save the World, 14.00+: as an emote ends, a harvesting tool whose weapon doesn't have the loadout's pickaxe look
    // (the emote swapped it) gets a new weapon.
    void RefreshHarvestingToolCosmetic();

    static void HookVTables();
    static void HookPickupVTables();
    // ServerSendZiplineState_Implementation where the build strips it (7.20).
    static void HookZiplineVTables();
    // 9.10+: SetLastEquippedWeaponOrGadget, where the build strips it.
    static void HookLastEquippedWeaponVTables();
    // The four override natives and the gadget data's calls to them, where the build strips them.
    static void HookNatives();

    // 8.30+: the server gets a downed player up (GenMission_TieredWaves' DoTeamRespawn at a wave's end, which 9.00's
    // Wargames turn on). Stripped from the build's server code.
    // 11.00 (CL-9603448) adds the parameter: the effect the revive applies instead of the pawn's own.
    void ManualReviveFromDBNO(TSubclassOf<UGameplayEffect> ReviveGameplayEffectsOverride = nullptr);
    DECLARE_FUNCTION(execManualReviveFromDBNO);
    static void HookManualReviveNative();

    // 8.20+: the pawn's gravity, the game state's gravity times GravityMultiplier. GAB_Melee_Tool_LeapAttack_Athena (the
    // Infinity Blade's leap) raises it with SetGravityMultiplier for its down slash and puts it back with this (1.0).
    // Stripped from the build's server code.
    void UpdateGameStateModifiedGravity(float GravityMultiplier);
    DECLARE_FUNCTION(execUpdateGameStateModifiedGravity);
    static void HookGameStateModifiedGravityNative();

    // 12.00 on: the client's request to throw the downed player it carries. The build's implementation is whole (it
    // starts GAB_ThrowPlayer); the native runs it and then makes the throw the ability's task waits on the client for
    // (see the .cpp). Core's stand-in for a trigger that doesn't arrive, not a restored function.
    DECLARE_FUNCTION(execServerThrowCarriedPlayer);
    static void HookServerThrowCarriedPlayerNative();

    // 11.00+: a synced emote's partner has joined. GAB_GroupEmoteRequest (the dance's CustomDanceAbility, waiting on the
    // pawn's OnEmoteInteracted) calls it on the leader and on the partner with the dance's GroupEmoteToStart* emote.
    // BlueprintAuthorityOnly and stripped from the build's server code.
    void PlayGroupEmote(const UFortMontageItemDefinitionBase* EmoteAsset);
    DECLARE_FUNCTION(execPlayGroupEmote);
    static void HookGroupEmoteNative();

    // 10.30+: opens the pawn's glider in the air with InGliderOverride in place of its own (B_Prj_BadgerGrape_Athena,
    // the Batman Grapnel Gun's projectile, opens the Bat Cape at the launch's apex). The build keeps the glider's opening
    // and the redeploy (10.31 0x1981A70); the server's push of the override is stripped.
    void ForceOpenParachuteAndOverrideGlider(const UAthenaGliderItemDefinition* InGliderOverride, bool bInResetGliderOverrideOnLanding, bool bForceIntoGliderRedeploy);
    DECLARE_FUNCTION(execForceOpenParachuteAndOverrideGlider);
    static void HookForceOpenParachuteNative();
    // Both DLLs, before the detours are enabled: TryToAutoPickupWeapon's guard where the tick reaches it (7.40, 8.00).
    static void Hook();

    // The owning client's walk-over pickup (7.40 0x13DF6D0): picks the overlapped pickup up through the local player's
    // interact, which sends ServerHandlePickup. Core's guard returns where there's no local player controller.
    void TryToAutoPickupWeapon(AFortPickup* Pickup);

private:
    static void TryToAutoPickupWeaponHK(AFortPlayerPawn* This, AFortPickup* Pickup);
    static inline void (*TryToAutoPickupWeaponOG)(AFortPlayerPawn* This, AFortPickup* Pickup) = nullptr;
    // The build's ForceOpenParachuteAndOverrideGlider, the call its exec makes.
    static inline void (*ForceOpenParachuteAndOverrideGliderOG)(AFortPlayerPawn* This, const UAthenaGliderItemDefinition* InGliderOverride, bool bInResetGliderOverrideOnLanding,
        bool bForceIntoGliderRedeploy) = nullptr;

    // AFortPlayerPawn's part of the restored revive; ReviveGameplayEffectOverride is ManualReviveFromDBNO's (11.00+).
    void ReviveFromDBNO(AController* EventInstigator, UClass* ReviveGameplayEffectOverride);

    // Set once Core's ServerReviveFromDBNO_Implementation is in the build's vtables (HookVTables).
    static inline bool bServerReviveRestored = false;
    // 11.00+: ManualReviveFromDBNO's UFunction has its effect parameter, which the exec steps.
    static inline bool bManualReviveTakesEffect = false;

    static void ServerReviveFromDBNO_ImplementationHK(AFortPlayerPawn* This, AController* EventInstigator);
    static void SetLastEquippedWeaponOrGadgetHK(AFortPlayerPawn* This, const UFortItem* Item, const UFortWorldItemDefinition* ItemDefinition);
    static void ServerSendZiplineState_ImplementationHK(AFortPlayerPawn* This, const FZiplinePawnState& InZiplineState);
    DECLARE_FUNCTION(execPushAnimBPOverride);
    DECLARE_FUNCTION(execPopAnimBPOverride);
    DECLARE_FUNCTION(execPushFootstepBankOverride);
    DECLARE_FUNCTION(execPopFootstepBankOverride);
    DECLARE_FUNCTION(execSetClientObservedStatsFromAnotherPawn);
    static void PushAnimBPOverrideHK(AFortPlayerPawn* This, int32_t Priority, UClass* InAnimBPOverride);
    static void PopAnimBPOverrideHK(AFortPlayerPawn* This, int32_t Priority, UClass* InAnimBPOverride);
    static void PushFootstepBankOverrideHK(AFortPlayerPawn* This, int32_t Priority, UObject* InFootstepBankOverride);
    static void PopFootstepBankOverrideHK(AFortPlayerPawn* This, int32_t Priority, UObject* InFootstepBankOverride);
    static void ServerHandlePickup_ImplementationHK(AFortPlayerPawn* This, AFortPickup* Pickup, float InFlyTime, const FVector& InStartDirection, bool bPlayPickupSound);
    // Params is by value in the build (21.40's signature): 0x24 bytes, so the caller passes its copy's address.
    static void ServerHandlePickupInfo_ImplementationHK(AFortPlayerPawn* This, AFortPickup* Pickup, const FFortPickupRequestInfo* Params);
    static void ServerHandlePickupWithSwap_ImplementationHK(AFortPlayerPawn* This, AFortPickup* Pickup, const FGuid& Swap, float InFlyTime, const FVector& InStartDirection, bool bPlayPickupSound);
    static void ServerHandlePickupWithRequestedSwap_ImplementationHK(AFortPlayerPawn* This, AFortPickup* Pickup, const FGuid& Swap, float InFlyTime, const FVector& InStartDirection, bool bPlayPickupSound);
};
