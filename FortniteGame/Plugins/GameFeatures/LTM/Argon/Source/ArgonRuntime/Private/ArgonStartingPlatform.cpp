#include "pch.h"
#include "ArgonStartingPlatform.h"

void AArgonStartingPlatform::SetIsEnabled(bool bEnabled)
{
#if WITH_SERVER_CODE
    bIsEnabled = bEnabled;
    // Its collision, on the server too (14.30 0x13282B0).
    ProcessEvent(FindStaticFunction_OnRep_IsEnabled(), nullptr);
    ForceNetUpdate();
#endif
}
