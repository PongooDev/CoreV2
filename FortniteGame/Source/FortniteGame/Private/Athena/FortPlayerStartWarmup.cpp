#include "pch.h"
#include "Athena/FortPlayerStartWarmup.h"
#include "UObject/Class.h"

int32_t AFortPlayerStartWarmup::GetPlayerClaimedCount() const
{
    return *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(this) + APlayerStart::StaticClass()->GetPropertiesSize());
}
