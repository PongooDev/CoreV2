#include "pch.h"
#include "Creative/FortCreativeKeyLockComponent.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "GameFramework/Pawn.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Packed.h"
#include "Player/FortPlayerController.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/Stack.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortKeyLockComponent, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortKeyLockComponent)

DEFINE_LOG_CATEGORY_STATIC(LogFortCreativeKeyLock, Log, All);

// 11.01 CL-9728272 keeps only the first and the last line of Unlock (0x1634910, 12.41's is the same): the authority check
// and "return CurrentState == UNLOCKED". Nothing took the keys or opened the lock, so the Conditional Button never worked.
// Lock (0x16290A0) is gutted the same way, but nothing calls it: the Blueprint locks with Reset (0x16308A0), which is
// intact, as are the options' setters.
// Best guess, from the device's option texts: with "Consume Key Items" the keys are taken, in batches unless "All Key Items
// Required at Once" (which "only has an effect" then); without it the whole quantity has to be held. The Blueprint's
// RemainingKeysChanged animates each batch, so one press delivers all the player has.
bool UFortCreativeKeyLockComponent::Unlock(APawn* Pawn)
{
#if WITH_SERVER_CODE
    AActor* const Owner = GetOwner();
    if (!Owner || Owner->Role != ROLE_Authority || !Pawn)
    {
        return false;
    }
    if (CurrentState == ECreativeKeyLockState::LOCKED)
    {
        TArray<FGuid> KeyItems;
        bool bUnlimited = false;
        const int32_t Held = GetKeyAmountOnPossessionOfThePlayer(Pawn, KeyItems, bUnlimited);
        const bool bConsume = ShouldConsumeKeys();
        const bool bInBatches = bConsume && !bRequireAllKeysAtOnce;
        const int32_t Wanted = bInBatches ? RemainingKeysToUnlockAmount : RequiredKeysToUnlockAmount;
        if (!bUnlimited && Held < (bInBatches ? 1 : Wanted))
        {
            UE_LOG(LogFortCreativeKeyLock, Log, TEXT("UFortCreativeKeyLockComponent::Unlock: %s stays locked, %s has %d of %d key(s)"), *Owner->GetName(), *Pawn->GetName(), Held, Wanted);
            return false;
        }

        int32_t Delivered = bUnlimited ? Wanted : FMath::Min(Held, Wanted);
        if (bConsume && !bUnlimited)
        {
            AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(static_cast<AController*>(Pawn->Controller));
            int32_t Taken = 0;
            for (int32_t Index = 0; Index < KeyItems.Num() && Taken < Delivered; ++Index)
            {
                Taken += UFortKismetLibrary::K2_RemoveItemFromPlayerByGuid(PlayerController, KeyItems[Index], Delivered - Taken, true);
            }
            Delivered = Taken;
        }
        RemainingKeysToUnlockAmount = FMath::Max(Wanted - Delivered, 0);
        if (RemainingKeysToUnlockAmount == 0)
        {
            CurrentState = ECreativeKeyLockState::UNLOCKED;
        }
        // As Reset does; the clients' OnReps broadcast the events. Core's: the update is forced, as the Blueprint's Reset
        // locks it again soon after.
        Owner->FlushNetDormancy();
        Owner->ForceNetUpdate();
        UE_LOG(LogFortCreativeKeyLock, Log, TEXT("UFortCreativeKeyLockComponent::Unlock: %s gives %s %d of %d key(s)%s, %d left"), *Pawn->GetName(), *Owner->GetName(), Delivered, Wanted,
            bUnlimited ? TEXT(" (unlimited)") : bConsume ? TEXT("") : TEXT(" (kept)"), static_cast<int32_t>(RemainingKeysToUnlockAmount));
    }
    return CurrentState == ECreativeKeyLockState::UNLOCKED;
#else
    return false;
#endif
}

int32_t UFortCreativeKeyLockComponent::GetKeyAmountOnPossessionOfThePlayer(APawn* Pawn, TArray<FGuid>& OutKeyItems, bool& bOutUnlimited)
{
    return GetKeyAmountOnPossessionOfThePlayerOG(this, Pawn, &OutKeyItems, &bOutUnlimited);
}

bool UFortCreativeKeyLockComponent::UnlockCall(UFortCreativeKeyLockComponent* This, APawn* Pawn)
{
    return This->Unlock(Pawn);
}

DEFINE_FUNCTION(UFortCreativeKeyLockComponent::execUnlock)
{
    P_GET_OBJECT(APawn, Z_Param_Pawn);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<bool*>(RESULT_PARAM) = static_cast<UFortCreativeKeyLockComponent*>(Context)->Unlock(Z_Param_Pawn);
    P_NATIVE_END;
}

void UFortCreativeKeyLockComponent::HookInlinedNatives()
{
#if WITH_SERVER_CODE
    // 16.00 (CL 15685441). BlueprintHasKeysToInteract's exec (0x4D22884): lea r9, [bOutUnlimited]; mov rcx, rsi; lea r8,
    // [OutKeyItems]; call the count (0x45B2E70); the array's free comes after. SetShouldConsumeKey's (0x4D26918) ends in
    // mov [rsi+150h], al.
    UFunction* const UnlockFunction = FindStaticFunction_Unlock();
    UFunction* const HasKeys = FindStaticFunction_BlueprintHasKeysToInteract();
    UFunction* const SetConsume = FindStaticFunction_SetShouldConsumeKey();
    uintptr_t HeldKeys = 0;
    for (const auto& [Site, Target] : HasKeys ? Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(HasKeys->GetNativeFunc())) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        for (uintptr_t At = Site - 0x10; At + 3 <= Site; ++At)
        {
            const uint8_t* const Code = reinterpret_cast<const uint8_t*>(At);
            HeldKeys = Code[0] == 0x4C && Code[1] == 0x8D && (Code[2] == 0x4D || Code[2] == 0x4C) ? Target : HeldKeys;
        }
    }
    const uintptr_t ConsumeExec = SetConsume ? reinterpret_cast<uintptr_t>(SetConsume->GetNativeFunc()) : 0;
    const uintptr_t ConsumeEnd = ConsumeExec ? Finder::FunctionEnd(ConsumeExec) : 0;
    ptrdiff_t ConsumeOffset = -1;
    for (uintptr_t At = ConsumeExec; At && At + 6 <= ConsumeEnd; ++At)
    {
        const uint8_t* const Code = reinterpret_cast<const uint8_t*>(At);
        const int32_t Offset = Code[0] == 0x88 && (Code[1] & 0xF8) == 0x80 && (Code[1] & 7) != 4 ? *reinterpret_cast<const int32_t*>(Code + 2) : 0;
        ConsumeOffset = Offset > 0 && Offset < StaticClass()->GetPropertiesSize() ? Offset : ConsumeOffset;
    }
    // A whole Unlock has to count the keys; the stripped one (0x4D27008) is the role check and CurrentState == UNLOCKED.
    bool bUnlockCountsKeys = false;
    for (const auto& [Site, Target] : UnlockFunction ? Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(UnlockFunction->GetNativeFunc())) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        bUnlockCountsKeys = bUnlockCountsKeys || Target == HeldKeys;
    }
    if (!UnlockFunction || !HeldKeys || ConsumeOffset < 0 || bUnlockCountsKeys || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()) || !Member_CurrentState.IsAvailable()
        || !Member_RequiredKeysToUnlockAmount.IsAvailable() || !Member_RemainingKeysToUnlockAmount.IsAvailable() || !Member_bRequireAllKeysAtOnce.IsAvailable())
    {
        UE_LOG(LogFortKeyLockComponent, Error, TEXT("Finder: UFortCreativeKeyLockComponent isn't as expected (key count 0x%llX, bShouldConsumeKeys +0x%llX, Unlock counts the keys %s), the Conditional Button isn't restored"),
            HeldKeys ? HeldKeys - Finder::ImageBase() : 0, ConsumeOffset, bUnlockCountsKeys ? TEXT("true") : TEXT("false"));
        return;
    }
    GetKeyAmountOnPossessionOfThePlayerOG = reinterpret_cast<decltype(GetKeyAmountOnPossessionOfThePlayerOG)>(HeldKeys);
    ShouldConsumeKeysOffset = ConsumeOffset;
    UnlockFunction->SetNativeFunc(&execUnlock);
    UE_LOG(LogFortKeyLockComponent, Log, TEXT("Finder: UFortCreativeKeyLockComponent::Unlock is stripped and inlined, its native restored (key count 0x%llX, bShouldConsumeKeys +0x%llX)"),
        HeldKeys - Finder::ImageBase(), ShouldConsumeKeysOffset);
#endif
}

void UFortCreativeKeyLockComponent::HookNatives()
{
#if WITH_SERVER_CODE
    // 10.20 on (the class is new there; 10.31 Unlock 0x14F6AF0 is stripped the same way as 11.00's): the checks below decide.
    // 10.20's lock takes one KeyItemDefinition and has no BlueprintHasKeysToInteract (Unlock 0x1525A10 reads only the
    // state): a different device, left as the build's. 10.30 on have 11.00's key list.
    if (!StaticClass() || !FindStaticFunction_BlueprintHasKeysToInteract())
    {
        return;
    }
    if (Finder::HasColdPieces())
    {
        HookInlinedNatives();
        return;
    }
    // The native an exec calls last, and that call.
    const auto BodyCall = [](UFunction* Function)
    {
        const auto Calls = Function ? Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(Function->GetNativeFunc())) : std::vector<std::pair<uintptr_t, uintptr_t>>();
        return Calls.empty() ? std::pair<uintptr_t, uintptr_t>() : Calls.back();
    };
    const auto [UnlockSite, UnlockBody] = BodyCall(FindStaticFunction_Unlock());
    const uintptr_t HasKeysBody = BodyCall(FindStaticFunction_BlueprintHasKeysToInteract()).second;
    const uintptr_t SetConsumeBody = BodyCall(FindStaticFunction_SetShouldConsumeKey()).second;
    // BlueprintHasKeysToInteract (11.01 0x1618660) calls the count (0x16201E0), then frees the stacks' array;
    // SetShouldConsumeKey (0x16323C0) is "mov [rcx+128h], dl; ret".
    const auto HasKeysCalls = HasKeysBody ? Finder::DecodedDirectCalls(HasKeysBody) : std::vector<std::pair<uintptr_t, uintptr_t>>();
    const uintptr_t HeldKeys = HasKeysCalls.size() == 2 ? HasKeysCalls.front().second : 0;
    const uint8_t* const SetConsume = reinterpret_cast<const uint8_t*>(SetConsumeBody);
    if (!UnlockBody || !HeldKeys || !SetConsume || SetConsume[0] != 0x88 || SetConsume[1] != 0x91 || SetConsume[6] != 0xC3 || !Member_CurrentState.IsAvailable()
        || !Member_RequiredKeysToUnlockAmount.IsAvailable() || !Member_RemainingKeysToUnlockAmount.IsAvailable() || !Member_bRequireAllKeysAtOnce.IsAvailable())
    {
        UE_LOG(LogFortKeyLockComponent, Error, TEXT("Finder: UFortCreativeKeyLockComponent isn't as expected (Unlock %s, key count %s, SetShouldConsumeKey %s), the Conditional Button isn't restored"), (UnlockBody != 0) ? TEXT("true") : TEXT("false"), (HeldKeys != 0) ? TEXT("true") : TEXT("false"), (SetConsume != nullptr) ? TEXT("true") : TEXT("false"));
        return;
    }
    // A whole Unlock has to count the keys.
    for (const auto& [Site, Target] : Finder::DecodedDirectCalls(UnlockBody))
    {
        if (Target == HeldKeys)
        {
            UE_LOG(LogFortKeyLockComponent, Log, TEXT("Finder: UFortCreativeKeyLockComponent::Unlock (0x%llX) is native in this build"), UnlockBody - Finder::ImageBase());
            return;
        }
    }
    GetKeyAmountOnPossessionOfThePlayerOG = reinterpret_cast<decltype(GetKeyAmountOnPossessionOfThePlayerOG)>(HeldKeys);
    ShouldConsumeKeysOffset = *reinterpret_cast<const int32_t*>(SetConsume + 2);
    Hooks::RedirectCall(L"UFortCreativeKeyLockComponent::Unlock", reinterpret_cast<uint8_t*>(UnlockSite), reinterpret_cast<void*>(&UnlockCall));
    UE_LOG(LogFortKeyLockComponent, Log, TEXT("Finder: UFortCreativeKeyLockComponent::Unlock (0x%llX, call at 0x%llX) is stripped, restored (key count 0x%llX, bShouldConsumeKeys +0x%llX)"),
        UnlockBody - Finder::ImageBase(), UnlockSite - Finder::ImageBase(), HeldKeys - Finder::ImageBase(), ShouldConsumeKeysOffset);
#endif
}
