#include "pch.h"
#include "Engine/CollisionProfile.h"

UCollisionProfile* UCollisionProfile::Get()
{
    return StaticClass() ? reinterpret_cast<UCollisionProfile*>(StaticClass()->GetDefaultObject()) : nullptr;
}

uint8_t UCollisionProfile::ConvertToTraceType(uint8_t CollisionChannel) const
{
    // The engine looks the channel up in TraceTypeMapping, which isn't reflected. LoadProfileConfig fills that in channel
    // order: Visibility and Camera (ECC 3 and 4), then the custom channels that are trace types.
    constexpr uint8_t ECC_Visibility = 3;
    constexpr uint8_t ECC_Camera = 4;
    if (CollisionChannel == ECC_Visibility || CollisionChannel == ECC_Camera)
    {
        return CollisionChannel - ECC_Visibility;
    }
    if (!Member_DefaultChannelResponses.IsAvailable() || !FCustomChannelSetup::IsReadable())
    {
        return TraceTypeQuery_MAX;
    }
    const TStructArray<FCustomChannelSetup>& Setups = DefaultChannelResponses;
    uint8_t TraceType = 2;
    bool bFound = false;
    for (int32_t Index = 0; Index < Setups.Num(); ++Index)
    {
        const FCustomChannelSetup& Setup = Setups[Index];
        if (Setup.bTraceType)
        {
            const uint8_t Channel = Setup.Channel;
            TraceType += Channel < CollisionChannel ? 1 : 0;
            bFound |= Channel == CollisionChannel;
        }
    }
    return bFound ? TraceType : TraceTypeQuery_MAX;
}
