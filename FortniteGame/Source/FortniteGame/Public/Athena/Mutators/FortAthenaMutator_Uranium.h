#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "UObject/Stack.h"
#include "UObject/WeakObjectPtr.h"

class AFortPlayerPushableCart;
class URegisterWithMutatorComponent;

// 12.50's Operation: Payload mutator (Mutator_Uranium_P_C, Playlist_Uranium_P's Uranium_P_Modifier). An
// AFortAthenaMutator_GameModeBase in the game; Core declares neither, so this derives from its AFortAthenaMutator.
//
// What the build keeps: RegisterComponentWithMutator (0x1B03830, its IRegisterWithMutatorComponentManager at +0x328), which
// fills RegisteredPOIs from the route splines' and cameras' components; OnRep_PushCart (0x1B00BE0), which binds the mutator to
// the cart's OnCheckPointReached and PlayerPushableCartOnTeamsRolesChanged; their handlers; the client's half of BeginPlay.
// What it doesn't: BeginPlay's authority half (slot 0x65, 0x1AEBC20: the base's, then OnRep_PushCart only off the authority)
// and OnPlaylistDataLoaded's body (exec 0x27E2970 calls the shared empty function). The round machine (HandleRoundPhase,
// exec 0x279C9C0) is stripped too and isn't restored here.
class AFortAthenaMutator_Uranium : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_Uranium, FortniteGame)
    DefineUFunction(OnPlaylistDataLoaded)
    DefineUFunction(OnRep_PushCart)

public:
    DefineUProperty(UClass*, PushCartClass)
    DefineUProperty(TWeakObjectPtr<AFortPlayerPushableCart>, PushCart)

    static bool IsAvailable() { return StaticClass() && Member_PushCartClass.IsAvailable() && Member_PushCart.IsAvailable(); }

    void BeginPlay();
    void OnPlaylistDataLoaded(FName PlaylistName, const FGameplayTagContainer& PlaylistContainerTags);
    void OnRep_PushCart();

    static void HookVTables();

private:
    DECLARE_FUNCTION(execOnPlaylistDataLoaded);
    static void BeginPlayHK(AFortAthenaMutator_Uranium* This);
    void SpawnPushCart();
};
