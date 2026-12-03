#pragma once

#include "Components/ActorComponent.h"
#include "Containers/Array.h"
#include "Misc/Guid.h"

class APawn;

enum class ECreativeKeyLockState : uint8_t
{
    LOCKED,
    UNLOCKED,
    INVALID,
};

// The lock of Creative's Conditional Button (BP_LockDevice, its BP_KeyLockComponent): the key item, how many it takes and
// whether they are used up. The Blueprint sets it from the device's options, asks Unlock when a player presses the button,
// and once it is unlocked sends the device's channel and locks it again (Reset).
class UFortCreativeKeyLockComponent : public UActorComponent
{
    DefineUnrealClass(UFortCreativeKeyLockComponent, FortniteGame)
    DefineUProperty(ECreativeKeyLockState, CurrentState)
    DefineUProperty(int32_t, RequiredKeysToUnlockAmount)
    DefineUProperty(int32_t, RemainingKeysToUnlockAmount)
    DefineUProperty(bool, bRequireAllKeysAtOnce)
    DefineUFunction(BlueprintHasKeysToInteract)
    DefineUFunction(SetShouldConsumeKey)
    DefineUFunction(Unlock)

public:
    // Whether the lock is open after Pawn's press.
    bool Unlock(APawn* Pawn);

    static void HookNatives();

private:
    // Core's name for the unnamed native BlueprintHasKeysToInteract counts with (intact): how many keys Pawn's inventory
    // holds and their stacks. bOutUnlimited: the game gives it that item without end (infinite resources or ammo).
    int32_t GetHeldKeys(APawn* Pawn, TArray<FGuid>& OutKeyItems, bool& bOutUnlimited);
    // Unreflected; SetShouldConsumeKey writes it.
    bool ShouldConsumeKeys() const { return *(reinterpret_cast<const bool*>(this) + ShouldConsumeKeysOffset); }

    static bool UnlockCall(UFortCreativeKeyLockComponent* This, APawn* Pawn);

    static inline int32_t (*GetHeldKeysOG)(UFortCreativeKeyLockComponent* This, APawn* Pawn, TArray<FGuid>* OutKeyItems, bool* bOutUnlimited) = nullptr;
    static inline ptrdiff_t ShouldConsumeKeysOffset = -1;
};
