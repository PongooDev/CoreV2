#pragma once

#include "Components/ActorComponent.h"
#include "Containers/Array.h"
#include "Creative/PropertyOverrideData.h"
#include "Reflection.h"
#include "UObject/WeakObjectPtr.h"

// 10.40+ (CL-9380822): a Creative island's own list of shared override values, on every FortVolumeActor_C of the island
// maps. With PropertyOverrideRepl.EnablePerVolumeUsage (default 1, 10.40 0x5D3EE50) the providers' GetPropertyOverrideRepl
// (10.40 0x16527F0: the object's island, then 0x16528E0) returns its island's list instead of the game state's:
// ReplOverrideData's ReplOverrides, else PendingReplOverrides on the server, else nothing (a client whose holder hasn't
// arrived). A client links a holder to its owner's component itself (AFortPropertyOverrideReplShared slot 0x60,
// 0x1645920, when not the authority).
class APlayerController;

class UFortPropertyOverrideReplComponent : public UActorComponent
{
    DefineUnrealClass(UFortPropertyOverrideReplComponent, FortniteGame)

public:
    DefineUStructProperty(FPropertyOverrideDataRepl, PendingReplOverrides)
    DefineUProperty(AFortPropertyOverrideReplShared*, ReplOverrideData)

    void BeginPlay();
    void EndPlay(EEndPlayReason::Type EndPlayReason);

    // The island holder whose list is Repl, or nullptr (a pending list, or the game state's).
    static AFortPropertyOverrideReplShared* FindReplOverrideData(const FPropertyOverrideDataRepl* Repl);

    // Core's: sends Controller's client the holder of a volume spawned in the match once more, after the volume. See the .cpp.
    static void ResendHoldersAfterVolumes(const APlayerController* Controller);

    // See the .cpp. True once BeginPlay and EndPlay are restored.
    static bool HookVTables();

private:
    static inline void (*BeginPlayOG)(UFortPropertyOverrideReplComponent* This) = nullptr;
    static inline void (*EndPlayOG)(UFortPropertyOverrideReplComponent* This, EEndPlayReason::Type EndPlayReason) = nullptr;
    static void BeginPlayHK(UFortPropertyOverrideReplComponent* This);
    static void EndPlayHK(UFortPropertyOverrideReplComponent* This, EEndPlayReason::Type EndPlayReason);

    // The holders the islands' components spawned (one per island volume).
    static inline TArray<TWeakObjectPtr<AFortPropertyOverrideReplShared>> IslandHolders;
};
