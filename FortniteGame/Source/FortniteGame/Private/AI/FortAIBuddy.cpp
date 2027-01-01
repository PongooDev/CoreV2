#include "pch.h"
#include "AI/FortAIBuddy.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortPlayerController.h"
#include "Templates/Casts.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortAIBuddy, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortAIBuddy)

// Both functions that take a player's items call UFortKismetLibrary::K2_RemoveItemFromPlayer(Controller, Item, Count, true) and hand what
// it returns to the Blueprint; the call went to the shared "return 0", so Bud was never fed enough (OnItemsConsumed(Pawn, 0) is his
// "not enough resources"). Same code in 12.00, 12.61 and 13.00 to 14.10; addresses are 14.00's (CL-14211474).
static void (*OnItemsConsumedNative)(AFortAIBuddy* This, AFortPlayerPawn* PlayerPawn, int32_t NumConsumed) = nullptr;
static void (*OnItemsDrainedNative)(AFortAIBuddy* This, AFortPlayerPawn* PlayerPawn, int32_t NumDrained) = nullptr;

// 16.00 (CL-15685441): the one call of Function that gets 0 for the items taken: xor r8d, r8d; [mov rdx, rdi;] mov rcx, reg; call. The
// removal and its count test are gone from in front of it.
static uint8_t* EventCallWithNone(uintptr_t Function)
{
    uintptr_t Found = 0;
    for (const auto& [Site, Target] : Finder::DecodedDirectCalls(Function))
    {
        const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Site);
        const bool bMovesThis = (Code[-3] == 0x48 || Code[-3] == 0x49) && Code[-2] == 0x8B && (Code[-1] & 0xF8) == 0xC8;
        const uint8_t* const Zero = Code[-6] == 0x48 && Code[-5] == 0x8B && Code[-4] == 0xD7 ? Code - 9 : Code - 6;
        if (bMovesThis && Zero[0] == 0x45 && Zero[1] == 0x33 && Zero[2] == 0xC0)
        {
            Found = Found ? UINTPTR_MAX : Site;
        }
    }
    return Found == UINTPTR_MAX ? nullptr : reinterpret_cast<uint8_t*>(Found);
}

void AFortAIBuddy::OnItemsConsumedCall(AFortAIBuddy* This, AFortPlayerPawn* PlayerPawn, int32_t NumConsumed)
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = PlayerPawn ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(PlayerPawn->Controller))) : nullptr;
    const int32_t Count = static_cast<int32_t>(This->ConsumableItemCount.GetValueAtLevel(0.0f));
    if (PlayerController && Count > 0 && PlayerController->GetItemQuantity(This->ConsumableItem) >= Count)
    {
        NumConsumed = UFortKismetLibrary::K2_RemoveItemFromPlayer(PlayerController, This->ConsumableItem, Count, true);
    }
#endif
    OnItemsConsumedNative(This, PlayerPawn, NumConsumed);
}

void AFortAIBuddy::OnItemsDrainedCall(AFortAIBuddy* This, AFortPlayerPawn* PlayerPawn, int32_t NumDrained)
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = PlayerPawn ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(PlayerPawn->Controller))) : nullptr;
    const int32_t Count = static_cast<int32_t>(This->DrainItemCount.GetValueAtLevel(0.0f));
    if (PlayerController && Count > 0)
    {
        NumDrained = UFortKismetLibrary::K2_RemoveItemFromPlayer(PlayerController, This->DrainItem, Count, true);
    }
#endif
    OnItemsDrainedNative(This, PlayerPawn, NumDrained);
}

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
    uint8_t* ConsumedEvent = nullptr;
    for (const uintptr_t Ref : Finder::StringRefs(L"FortAIBuddy [%s] doesn't have a valid InteractItem [%s]"))
    {
        const uintptr_t Function = Finder::FunctionStart(Ref);
        ConsumeCall = Function && !ConsumeCall ? Finder::StrippedCallIn(Function, &Finder::IsStubFunction) : ConsumeCall;
        // 16.00 0x49487A8: 0x49488F8.
        ConsumedEvent = Function && !ConsumedEvent && Finder::HasColdPieces() ? EventCallWithNone(Function) : ConsumedEvent;
    }
    // StartItemDrain (0x2930800) logs this and binds the drain's timer callback (0x2936BD0), which takes DrainItemCount of DrainItem
    // every DrainItemTick (0x2936C99). Bud doesn't use it.
    uint8_t* DrainCall = nullptr;
    uint8_t* DrainedEvent = nullptr;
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
                // 16.00 0x4964DEC: 0x4964E97.
                DrainedEvent = !DrainCall && !DrainedEvent && Finder::HasColdPieces() ? EventCallWithNone(Target) : DrainedEvent;
            }
        }
    }
    if (!ConsumeCall && ConsumedEvent && Member_ConsumableItem.IsAvailable() && Member_ConsumableItemCount.IsAvailable())
    {
        OnItemsConsumedNative = reinterpret_cast<decltype(OnItemsConsumedNative)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(ConsumedEvent), 1, 5));
        ConsumeCall = Hooks::RedirectCall(L"AFortAIBuddy::ServerOnAttemptInteract -> OnItemsConsumed", ConsumedEvent, reinterpret_cast<void*>(&OnItemsConsumedCall)) ? ConsumedEvent : nullptr;
    }
    if (!DrainCall && DrainedEvent && Member_DrainItem.IsAvailable() && Member_DrainItemCount.IsAvailable())
    {
        OnItemsDrainedNative = reinterpret_cast<decltype(OnItemsDrainedNative)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(DrainedEvent), 1, 5));
        DrainCall = Hooks::RedirectCall(L"AFortAIBuddy::StartItemDrain's timer -> OnItemsDrained", DrainedEvent, reinterpret_cast<void*>(&OnItemsDrainedCall)) ? DrainedEvent : nullptr;
    }
    if (!ConsumeCall || !DrainCall)
    {
        UE_LOG(LogFortAIBuddy, Warning, TEXT("Finder: AFortAIBuddy's stripped K2_RemoveItemFromPlayer calls: interaction %s, drain %s; what isn't found takes nothing"),
            ConsumeCall ? TEXT("found") : TEXT("not found"), DrainCall ? TEXT("found") : TEXT("not found"));
    }
    if (ConsumeCall && ConsumeCall != ConsumedEvent)
    {
        Hooks::RedirectCall(L"AFortAIBuddy::ServerOnAttemptInteract -> UFortKismetLibrary::K2_RemoveItemFromPlayer", ConsumeCall, reinterpret_cast<void*>(&UFortKismetLibrary::K2_RemoveItemFromPlayer));
    }
    if (DrainCall && DrainCall != DrainedEvent)
    {
        Hooks::RedirectCall(L"AFortAIBuddy::StartItemDrain's timer -> UFortKismetLibrary::K2_RemoveItemFromPlayer", DrainCall, reinterpret_cast<void*>(&UFortKismetLibrary::K2_RemoveItemFromPlayer));
    }
#endif
}
