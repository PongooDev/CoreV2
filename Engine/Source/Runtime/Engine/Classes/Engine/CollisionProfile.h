#pragma once

#include "Reflection.h"
#include "StructArray.h"
#include "UObject/Object.h"

struct FCustomChannelSetup
{
    DefineUnrealStruct(FCustomChannelSetup, Engine)

public:
    DefineUProperty(uint8_t, Channel)
    DefineBitfieldUProperty(bTraceType)

    static bool IsReadable() { return StaticStruct() && Member_Channel.IsAvailable() && Member_bTraceType.IsAvailable(); }
};

class UCollisionProfile : public UObject
{
    DefineUnrealClass(UCollisionProfile, Engine)

public:
    static UCollisionProfile* Get();
    // The trace type (ETraceTypeQuery) of a collision channel, TraceTypeQuery_MAX when it has none.
    uint8_t ConvertToTraceType(uint8_t CollisionChannel) const;

    // ETraceTypeQuery's.
    static constexpr uint8_t TraceTypeQuery_MAX = 0xFF;

private:
    DefineUStructArrayProperty(FCustomChannelSetup, DefaultChannelResponses)
};
