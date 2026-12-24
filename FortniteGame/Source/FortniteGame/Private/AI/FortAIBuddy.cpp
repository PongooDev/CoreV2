#include "pch.h"
#include "AI/FortAIBuddy.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortAIBuddy, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortAIBuddy)

// Both functions that take a player's items call UFortKismetLibrary::K2_RemoveItemFromPlayer(Controller, Item, Count, true) and hand what
// it returns to the Blueprint; the call went to the shared "return 0", so Bud was never fed enough (OnItemsConsumed(Pawn, 0) is his
// "not enough resources"). Same code in 12.00, 12.61 and 13.00 to 14.10; addresses are 14.00's (CL-14211474).
void AFortAIBuddy::HookCallSites()
{
#if WITH_SERVER_CODE
    if (!StaticClass())
    {
        return;
    }
    // His ServerOnAttemptInteract (0x292B270) ends in 0x28ED3E0, which checks the item against ConsumableItem, logs this when it is
    // another, and with ConsumableItemCount of it in the inventory takes them (0x28ED484).
    uint8_t* ConsumeCall = nullptr;
    for (const uintptr_t Ref : Finder::StringRefs(L"FortAIBuddy [%s] doesn't have a valid InteractItem [%s]"))
    {
        const uintptr_t Function = Finder::FunctionStart(Ref);
        ConsumeCall = Function && !ConsumeCall ? Finder::StrippedCallIn(Function, &Finder::IsStubFunction) : ConsumeCall;
    }
    // StartItemDrain (0x2930800) logs this and binds the drain's timer callback (0x2936BD0), which takes DrainItemCount of DrainItem
    // every DrainItemTick (0x2936C99). Bud doesn't use it.
    uint8_t* DrainCall = nullptr;
    for (const uintptr_t Ref : Finder::StringRefs(L"FortAIBuddy [%s] trying to drain an invalid player pawn."))
    {
        const uintptr_t Function = Finder::FunctionStart(Ref);
        if (!Function || DrainCall)
        {
            continue;
        }
        for (const auto& [Lea, Target] : Finder::DecodedAddressesTaken(Function))
        {
            if (Finder::FunctionStart(Target) == Target && !DrainCall)
            {
                DrainCall = Finder::StrippedCallIn(Target, &Finder::IsStubFunction);
            }
        }
    }
    if (!ConsumeCall || !DrainCall)
    {
        UE_LOG(LogFortAIBuddy, Warning, TEXT("Finder: AFortAIBuddy's stripped K2_RemoveItemFromPlayer calls: interaction %s, drain %s; what isn't found takes nothing"),
            ConsumeCall ? TEXT("found") : TEXT("not found"), DrainCall ? TEXT("found") : TEXT("not found"));
    }
    if (ConsumeCall)
    {
        Hooks::RedirectCall(L"AFortAIBuddy::ServerOnAttemptInteract -> UFortKismetLibrary::K2_RemoveItemFromPlayer", ConsumeCall, reinterpret_cast<void*>(&UFortKismetLibrary::K2_RemoveItemFromPlayer));
    }
    if (DrainCall)
    {
        Hooks::RedirectCall(L"AFortAIBuddy::StartItemDrain's timer -> UFortKismetLibrary::K2_RemoveItemFromPlayer", DrainCall, reinterpret_cast<void*>(&UFortKismetLibrary::K2_RemoveItemFromPlayer));
    }
#endif
}
