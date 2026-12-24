#pragma once

#include "Reflection.h"

class UAbilitySystemComponent;

// The tags an ability system's effects grant, with their counts (TMap<FGameplayTag, int32> TagMap, the first member), as
// the clients that don't get the effects themselves receive them. NetSerialize writes the tags on the server, and on a
// client gives them to Owner's ability system.
struct FMinimalReplicationTagCountMap
{
    DefineUnrealStruct(FMinimalReplicationTagCountMap, GameplayAbilities)
    DefineUProperty(UAbilitySystemComponent*, Owner)

public:
    // Goes up with each tag added or removed, and is all the struct's Identical compares (21.40 0x142474120), so all that
    // makes the property replicate again. Unreflected: Epic's member right after Owner.
    int32_t GetMapID() const { return *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(this) + Member_Owner.GetOffsetChecked() + sizeof(UAbilitySystemComponent*)); }
    static bool HasOwner() { return StaticStruct() && Member_Owner.IsAvailable(); }
};
