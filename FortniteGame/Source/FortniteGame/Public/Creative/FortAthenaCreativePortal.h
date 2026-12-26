#pragma once

#include "Building/BuildingActor.h"
#include "GameFramework/Info.h"
#include "GameFramework/OnlineReplStructs.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Reflection.h"
#include "UObject/Stack.h"

#include <cstdint>

class AFortPlayerControllerAthena;
class APlayerState;
class AFortPlayerPawn;
class AFortPlayerState;
class AFortVolume;
class UFortCreativeRealEstatePlotItem;
class UFortLevelSaveComponent;

// A rift of Creative's hub (from 7.00; BGA_IslandPortal): the hub has one for each player of the match, which takes
// them to the island its LinkedVolume holds, the island its owner picked ("Set Rift Destination", which calls
// ServerLoadPlotForPortal). An island's own rift back to the hub has bReturnToCreativeHub.
class AFortAthenaCreativePortal : public ABuildingActor
{
    DefineUnrealClass(AFortAthenaCreativePortal, FortniteGame)
    DefineUFunction(TeleportPlayer)
    DefineUFunction(TeleportPlayerToLinkedVolume)
    DefineUFunction(NotifyTeleportedPlayerPawn)
    // 7.20: TeleportingPawns.Remove, then NotifyTeleportedPlayerPawn (intact, 0xCAA200).
    DefineUFunction(OnPlayerPawnTeleported)
    DefineUFunction(OnRep_OwningPlayerState)
    DefineUFunction(OnRep_OwningPlayer)
    DefineUFunction(OnRep_PortalOpen)
    DefineUFunction(OnRep_PublishedPortal)
    // From 7.40: the rift's end of its island's unload, bound to the island's UFortLevelSaveComponent::OnPlotUnloaded in
    // the rift's BeginPlay (11.21 CL-10481509 0x13338E0). It clears the owner (0x1347C50).
    DefineUFunction(OnUnloadPlotComplete)
    // 12.21 on: the Blueprint event a player's interaction reaches (BGA_IslandPortal: StartTeleportByInteractionOnServer,
    // which teleports a pawn standing in the rift when PortalTeleportsByInteraction).
    DefineUFunction(ServerOnInteractWithIslandPortal)

public:
    DefineUProperty(int32_t, PortalIndex)
    DefineUProperty(AActor*, DestinationActor)
    DefineUProperty(bool, bReturnToCreativeHub)
    // A rift showing a published island nobody owns, a featured one (replicated, OnRep_PublishedPortal). 12.21's
    // BGA_IslandPortal shows its base and code entry screen on such a rift (PortalUsesCodeScreen: IsPortalInteractable
    // && GetIsPublishedPortal), and its portal manager's free-rift check skips it.
    DefineOptionalUProperty(bool, bIsPublishedPortal)
    DefineUProperty(AFortVolume*, LinkedVolume)
    DefineUProperty(AFortPlayerState*, OwningPlayerState)
    static bool HasOwningPlayerState() { return Member_OwningPlayerState.IsAvailable(); }
    // 7.10 (CL-4667333) keeps the owner's id instead (replicated, OnRep_OwningPlayer), with the player state only as a
    // private cache the rift fills itself (CachedOwningPlayerState, GetPlayerState).
    DefineUStructProperty(FUniqueNetIdRepl, OwningPlayer)
    static bool HasOwningPlayer() { return Member_OwningPlayer.IsAvailable(); }
    DefineUProperty(bool, bPortalOpen)
    DefineUProperty(FVector, TeleportLocation)
    // How far a pawn may be from where a rift sends it and still go at once (Config); further, the trip goes through the
    // travel screen (#497), as TeleportVehicle compares it (7.20 0xCB26E0, in 2D).
    DefineUProperty(float, MaxInstantTeleportDistance)
    // The players on the rift's island (the controllers whose CreativePlotLinkedVolume is LinkedVolume), which the
    // rift shows as its "x/y" (OnRep_PopulationChanged).
    DefineUProperty(uint8_t, CurrentPopulation)
    static int32_t CurrentPopulationOffset() { return Member_CurrentPopulation.IsAvailable() ? static_cast<int32_t>(Member_CurrentPopulation.GetOffsetChecked()) : -1; }

    // Restored natives (7.00 strips both: their execs call the shared empty function). The rift's Blueprint
    // (BGA_IslandPortal) sends a pawn that steps into an open rift through TeleportPlayerToLinkedVolume when it has an
    // island, else through TeleportPlayer to its destination.
    void TeleportPlayer(AFortPlayerPawn* PlayerPawn, const FRotator& TeleportRotation);
    void TeleportPlayerToLinkedVolume(AFortPlayerPawn* PlayerPawn, bool bUseSpawnTags);

    // Restored (the call ServerLoadPlotForPortal_Implementation, 7.00 0xC65E80, makes once it has checked the rift is
    // the player's and found the plot item in their creative profile; 7.00 calls the shared empty function there): the
    // rift becomes UserId's and its island loads PlotItem.
    void LoadPlotForUser(const FUniqueNetIdRepl& UserId, UFortCreativeRealEstatePlotItem* PlotItem);

    // Restored (7.10's ServerLoadPlotForPortalFromMnemonic_Implementation, 0xC84E10, calls the shared empty function
    // there, once it has checked the rift and has the player's id): the island of the code Mnemonic, a published island,
    // loads into the rift's island space for UserId (UFortLevelSaveComponent::LoadPlotFromMnemonic).
    void LoadPlotFromMnemonicForUser(const FUniqueNetIdRepl& UserId, const FString& Mnemonic);
    // Core's: whether the rift's owner last picked a published island by its code.
    bool HasIslandFromMnemonic() const;
    static void LoadPlotFromMnemonicForUserHK(AFortAthenaCreativePortal* This, const FUniqueNetIdRepl& UserId, const FString& Mnemonic);

    // Restored (the call AFortCreativePortalManager::ReleasePortal makes on the rift it gives back; from 7.40 it calls
    // the shared empty function there, 11.21 0x13B2F09): the rift's island empties and unloads, which frees the rift.
    void ReleasePortal();
    // Where Core's redirect of that stripped call lands (the rift in rcx, as the call passes it).
    static void ReleasePortalHK(AFortAthenaCreativePortal* This);

    // The game's rift refresh (Natives::AFortAthenaCreativePortal_RefreshPortal): its island's name, open state and
    // CurrentPopulation counted again.
    void RefreshPortal();
    // 21.40's AFortAthenaCreativePortal::SetIsPublishedPortal. 12.21 has no native writer of bIsPublishedPortal
    // (+0xA00: only the constructor zeroes it), so the server code that set it is compiled out.
    void SetIsPublishedPortal(bool bInIsPublishedPortal);
    // The generated caller of the Blueprint event above (12.21 has no native caller left: its server callers are compiled
    // out). False where the build has no such event.
    bool ServerOnInteractWithIslandPortal(const AFortPlayerPawn* InteractingPawn);
    // Whether the rift has an owner, and whether it is PlayerState's, by the player state (7.00) or its id (7.10).
    bool HasOwner() const;
    bool IsOwnedBy(const AFortPlayerState* PlayerState) const;

    DECLARE_FUNCTION(execTeleportPlayer);
    DECLARE_FUNCTION(execTeleportPlayerToLinkedVolume);

    // Core's: the rift counts its island again (RefreshPortal) when the volume manager adds a player to its island or
    // takes one off (OnClientEnterVolume, OnClientExitVolume). Bound as a player takes the rift (ClaimPortal).
    void HandleClientVolumeChanged(APlayerState* Client, AFortVolume* Volume);
    DECLARE_FUNCTION(execHandleClientVolumeChanged);

    // From 7.00: the two natives, where the build's execs call the stub, and the redirect of ServerLoadPlotForPortal's
    // stripped call. Nothing on older builds (no such class).
    static void HookNatives();
    // Where Core's redirect of ServerLoadPlotForPortal's stripped call lands (the rift in rcx, as the call passes it).
    static void LoadPlotForUserHK(AFortAthenaCreativePortal* This, const FUniqueNetIdRepl& UserId, UFortCreativeRealEstatePlotItem* PlotItem);

    // The build's OnPlayerPawnTeleported where it has one (7.20+), else the Blueprint's NotifyTeleportedPlayerPawn.
    void OnPlayerPawnTeleported(AFortPlayerPawn* PlayerPawn);

private:
    void NotifyTeleportedPlayerPawn(AFortPlayerPawn* PlayerPawn);
};
