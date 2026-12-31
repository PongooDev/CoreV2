#include "pch.h"
#include "Minigame/FortMinigameItemContainerComponent.h"
#include "Finder.h"
#include "Minigame/FortMinigameItemListComponent.h"
#include "UObject/Class.h"

int32_t UFortMinigameItemContainerComponent::ClearAllItemsIndex()
{
#if WITH_SERVER_CODE
    UFunction* const Clear = UFortMinigameItemListComponent::StaticClass() ? UFortMinigameItemListComponent::FindStaticFunction_ClearItems() : nullptr;
    const uintptr_t Exec = Clear ? reinterpret_cast<uintptr_t>(Clear->GetNativeFunc()) : 0;
    uintptr_t Thunk = 0;
    for (uintptr_t Site = Exec; Exec && Site < Exec + 0x20 && !Thunk; ++Site)
    {
        Thunk = *reinterpret_cast<const uint8_t*>(Site) == 0xE9 ? Finder::RelativeTarget(Site, 1, 5) : 0;
    }
    // 16.00 (CL-15685441 0x221C438) has the thunk in the exec, after P_FINISH.
    for (uintptr_t Site = Exec; Exec && Finder::HasColdPieces() && Site < Exec + 0x18; ++Site)
    {
        Thunk = Finder::BodyIs(Site, { 0x48, 0x8B, 0x01, 0x48, 0xFF, 0xA0 }) ? Site : Thunk;
    }
    const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Thunk);
    if (!Thunk || !Finder::IsReadable(Code, 10) || Code[0] != 0x48 || Code[1] != 0x8B || Code[2] != 0x01 || Code[3] != 0x48 || Code[4] != 0xFF || Code[5] != 0xA0)
    {
        return -1;
    }
    const int32_t Displacement = *reinterpret_cast<const int32_t*>(Code + 6);
    return Displacement > 0 && Displacement % 8 == 0 ? Displacement / 8 : -1;
#else
    return -1;
#endif
}
