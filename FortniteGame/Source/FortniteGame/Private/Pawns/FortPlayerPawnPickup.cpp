#include "pch.h"
#include "Pawns/FortPlayerPawn.h"
#include "Athena/AI/CoreAthenaBotController.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/Mutators/FortAthenaMutator_Ashton.h"
#include "Finder.h"
#include "FortRuntimeOptions.h"
#include "GameFramework/Character.h"
#include "GameFramework/Controller.h"
#include "GameplayTagContainer.h"
#include "ObjectLayout.h"
#include "Player/FortPlayerController.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/IConsoleManager.h"
#include "Hooks.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Engine/World.h"
#if WITH_SERVER_CODE
#include "FortControllerComponent_ConsumePickups.h"
#endif
#include "Items/FortItemDefinition.h"
#include "Items/FortPickup.h"
#include "Log.h"
#include "Natives.h"
#include "Player/FortPlayerState.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"
#include "Weapons/FortWeapon.h"

#include <cmath>
// Finder's results (std::vector of call pairs), kept by rule.
#include <utility>
#include <vector>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortPickup, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPickup)

// 1.8.2 (CL-3741772) strips both halves of picking an item up on the server (1.8.1 CL-3729133 has them):
//
// - AFortPlayerPawn::ServerHandlePickup_Implementation (slot 0x17A, the pickup RPC) is the shared empty function in
//   AFortPlayerPawn's vtable and AFortPlayerPawnAthena's, which in 1.8.1 hold 0x80A2C0 and Athena's override 0x4349E0.
//   The client still sends the RPC when the player presses interact on a pickup (the pickup's
//   IFortInteractInterface::LocalOnAttemptInteract, 1.8.2 0x6AF630), but nothing set the pickup flying to the pawn, so
//   Core's give (AFortPickup::GivePickupTo, the arrival's, stripped in every build) never ran: no pickup worked.
// - AFortPlayerPawnAthena::OnCapsuleBeginOverlap (1.8.1 0x42A570) is the shared empty function: its exec (1.8.2
//   0xB27D10) calls 1.8.2 0x1691180, "ret 0". The pawn's BeginPlay still binds it to the capsule's
//   OnComponentBeginOverlap on the server (1.8.2 0x4316A0), and 1.8.2 still registers the console variable it reads
//   (Athena.AutoResourceGathering, "Automatically pick up ammo and other resources."), which nothing reads any more.
//   Walking over ammo, a trap or a resource no longer picked it up.
//
// These follow 1.8.1's bodies. 1.1 to 1.8.1 keep their own and are left alone. The RPC is swapped in the vtables; the
// overlap's exec is replaced in its UFunction (CoreV2 #135: the first restoration redirected the call inside the
// build's exec, and walking over ammo still picked nothing up on 1.8.2).

// 1.8.2 moved PickupSpeedMultiplier from AFortPlayerPawnAthena (1.8.1 +0x18BC) to AFortPlayerPawn (+0x1390), so the
// property is looked up on the pawn's own class.
static float PickupSpeedMultiplierOf(AFortPlayerPawn* Pawn)
{
    UClass* Class = Pawn->GetClass();
    UProperty* Property = Class ? Class->FindPropertyByName(FName(L"PickupSpeedMultiplier", FNAME_Find)) : nullptr;
    if (!Property || Property->ElementSize != static_cast<int32_t>(sizeof(float)))
    {
        return 1.0f;
    }
    return *reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(Pawn) + Property->GetOffset_ForInternal());
}

// Whether the pawn may interact: CanPerformAction(Gameplay.Action.Player.InteractUse), the question 4.1 asks before
// any pickup (#297). The walk-over pickup (AFortPlayerPawnAthena::OnCapsuleBeginOverlap, 4.1 0xA9A0E0) asks the pawn's
// (slot 0x168: its ability system's blocked tags) after its DBNO check, and the interact press asks the controller's
// (0xF9E7A0, slot 0x27C: the same, and the pawn not in stasis) before the pickup's LocalOnAttemptInteract sends
// ServerHandlePickup. Thanos (the Infinity Gauntlet) has it blocked: he can't pick anything up. The controller's is
// asked here for both (Core resolves its slot; a pawn in stasis doesn't walk over anything). Where the slot isn't
// known, or the pawn has no player controller, nothing is refused.
// 8.50's interaction component asks the game state's mutators (FortGameStateAthena_CanInteractWithGameObject, 0xFF04F0)
// before the blocked actions (0x11D8F40), and skips them on a yes: Endgame says yes to a villain on a stone, so Thanos
// (InteractUse blocked by the gauntlet) still takes the later stones. Core asked only CanPerformAction, and refused
// every stone after the first (CoreV2 #649).
static bool CanInteractUse(AFortPlayerPawn* Pawn, AFortPickup* Pickup = nullptr)
{
    AFortPlayerController* PlayerController = Pawn ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(Pawn->Controller))) : nullptr;
    if (!PlayerController || Natives::AFortPlayerController_CanPerformActionIndex < 0)
    {
        return true;
    }
    const AFortAthenaMutator_Ashton* Endgame = Pickup ? AFortAthenaMutator_Ashton::GetCurrent(Pawn->GetWorld()) : nullptr;
    if (Endgame && Endgame->CanInteractWithGameObject(Pickup, PlayerController))
    {
        return true;
    }
    const FGameplayTag InteractUse{ FName(L"Gameplay.Action.Player.InteractUse") };
    return CallVirtual<bool>(PlayerController, Natives::AFortPlayerController_CanPerformActionIndex, &InteractUse);
}

// The pickups on their way to a player who held interact on them (ServerHandlePickupWithRequestedSwap). The build
// reflects nowhere to keep it, so Core does; GivePickupToPlayer takes each off when it arrives.
static TArray<TWeakObjectPtr<AFortPickup>> RequestedSwapPickups;

void AFortPlayerPawn::ServerHandlePickup(AFortPickup* Pickup, float InFlyTime, const FVector& InStartDirection, bool bPlayPickupSound)
{
    Reflection::FParams Params(StaticFunction_ServerHandlePickup());
    Params.Set(L"Pickup", Pickup);
    Params.Set(L"InFlyTime", InFlyTime);
    Params.Set(L"InStartDirection", InStartDirection);
    Params.Set(L"bPlayPickupSound", bPlayPickupSound);
    Params.Call(this);
}

// Core's guess: the longest fly time taken as sent.
static constexpr float MaxPickupFlyTime = 10.0f;

void AFortPlayerPawn::ServerHandlePickup_Implementation(AFortPickup* Pickup, float InFlyTime, const FVector& InStartDirection, bool bPlayPickupSound)
{
#if WITH_SERVER_CODE
    // An unusable fly time (NaN fails the comparisons too) is replaced by the pickup's own.
    if (Pickup && !Pickup->IsPendingKill() && !(InFlyTime >= 0.0f && InFlyTime <= MaxPickupFlyTime))
    {
        InFlyTime = Pickup->GetFlyTime();
    }
    // AFortPlayerPawnAthena's override (1.8.1 0x4349E0) divides the fly time by the pawn's PickupSpeedMultiplier, then
    // calls AFortPlayerPawn's (0x80A2C0), which sets a pickup that isn't pending kill flying to the pawn. On its arrival
    // the pickup gives itself to the pawn's inventory owner (AFortPickup::GivePickupTo).
    const float SpeedMultiplier = PickupSpeedMultiplierOf(this);
    if (SpeedMultiplier > 0.0f)
    {
        InFlyTime /= SpeedMultiplier;
    }
    if (!Pickup || Pickup->IsPendingKill())
    {
        UE_LOG(LogFortPickup, Warning, TEXT("Pickup: %s asked for %s"), *GetName(), Pickup ? L"a pickup that is pending kill" : L"no pickup");
        return;
    }
    // Midas' Revenge's Shadows (14.40) feed on it instead. Before the blocked actions: the client's interaction (0x2448720)
    // goes on past them when the component's IFortInterface_OverrideCanInteract (0x13BA270) says yes, and the feeding ability
    // the player holds the button for blocks InteractUse itself, still active here as its request arrives (#1234).
    if (UFortControllerComponent_ConsumePickups::TryConsumePickup(this, Pickup))
    {
        return;
    }
    // The client asks it before it sends the RPC; asked again so a pawn that can't interact takes nothing.
    if (!CanInteractUse(this, Pickup))
    {
        UE_LOG(LogFortPickup, Log, TEXT("Pickup: %s can't interact (Gameplay.Action.Player.InteractUse is blocked), so doesn't take %s"), *GetName(), *Pickup->GetName());
        return;
    }
    FFortItemEntry& Entry = Pickup->PrimaryPickupItemEntry;
    const UFortItemDefinition* ItemDefinition = Entry.ItemDefinition;
    UE_LOG(LogFortPickup, Log, TEXT("Pickup: %s picks up %d %s (%.2fs, %s)"), *GetName(), static_cast<int32_t>(Entry.Count), ItemDefinition ? *ItemDefinition->GetName() : L"None", InFlyTime,
        *Pickup->GetName());
    Pickup->SetPickupTarget(this, InFlyTime, InStartDirection, bPlayPickupSound);
#endif
}

void AFortPlayerPawn::ServerHandlePickupWithSwap_Implementation(AFortPickup* Pickup, const FGuid& Swap, float InFlyTime, const FVector& InStartDirection, bool bPlayPickupSound)
{
#if WITH_SERVER_CODE
    // The pickup keeps the item it takes the place of (PickupLocationData.PickupGuid), and flies in as any other; on
    // its arrival that item is dropped first (AFortPickup::GivePickupToPlayer). A pickup already on its way or gone is
    // left alone, as ServerHandlePickup leaves it.
    if (!Pickup || Pickup->IsPendingKill() || !FFortPickupLocationData::HasPickupGuid())
    {
        ServerHandlePickup_Implementation(Pickup, InFlyTime, InStartDirection, bPlayPickupSound);
        return;
    }
    FFortPickupLocationData& LocationData = Pickup->PickupLocationData;
    if (!static_cast<AFortPawn*>(LocationData.PickupTarget))
    {
        LocationData.PickupGuid = Swap;
        UE_LOG(LogFortPickup, Log, TEXT("Pickup: %s takes %s in place of item %s"), *GetName(), *Pickup->GetName(), *FString::Printf(L"%08X%08X%08X%08X", Swap.A, Swap.B, Swap.C, Swap.D));
    }
    ServerHandlePickup_Implementation(Pickup, InFlyTime, InStartDirection, bPlayPickupSound);
#endif
}

void AFortPlayerPawn::ServerHandlePickupWithRequestedSwap_Implementation(AFortPickup* Pickup, const FGuid& Swap, float InFlyTime, const FVector& InStartDirection, bool bPlayPickupSound)
{
#if WITH_SERVER_CODE
    if (Pickup && !Pickup->IsPendingKill() && FFortPickupLocationData::HasPickupGuid() && !static_cast<AFortPawn*>(static_cast<FFortPickupLocationData&>(Pickup->PickupLocationData).PickupTarget))
    {
        RequestedSwapPickups.Add(TWeakObjectPtr<AFortPickup>(Pickup));
    }
    ServerHandlePickupWithSwap_Implementation(Pickup, Swap, InFlyTime, InStartDirection, bPlayPickupSound);
#endif
}

void AFortPlayerPawn::ServerHandlePickupInfo_Implementation(AFortPickup* Pickup, const FFortPickupRequestInfo& Params)
{
#if WITH_SERVER_CODE
    // 13.20's three senders fill Params from the same places 13.00 sent its three RPCs from: a plain interact (0x2526550)
    // names no item, a held one (0x2526600) sets bUseRequestedSwap and names the held weapon, and an auto pickup that
    // upgrades a weapon (TryToAutoPickupWeapon, 0x282A260) names the item it replaces. All set bTrySwapWithWeapon.
    const FGuid SwapWithItem = Params.SwapWithItem;
    if (Params.bUseRequestedSwap)
    {
        ServerHandlePickupWithRequestedSwap_Implementation(Pickup, SwapWithItem, Params.FlyTime, Params.Direction, Params.bPlayPickupSound);
    }
    else if (SwapWithItem.IsValid())
    {
        ServerHandlePickupWithSwap_Implementation(Pickup, SwapWithItem, Params.FlyTime, Params.Direction, Params.bPlayPickupSound);
    }
    else
    {
        ServerHandlePickup_Implementation(Pickup, Params.FlyTime, Params.Direction, Params.bPlayPickupSound);
    }
#endif
}

bool AFortPlayerPawn::ConsumeRequestedSwap(const AFortPickup* Pickup)
{
    bool bRequested = false;
    for (int32_t Index = RequestedSwapPickups.Num() - 1; Index >= 0; --Index)
    {
        AFortPickup* Requested = RequestedSwapPickups[Index].Get(true);
        if (!Requested || Requested == Pickup)
        {
            bRequested = bRequested || Requested == Pickup;
            RequestedSwapPickups.RemoveAtSwap(Index);
        }
    }
    return bRequested;
}

void AFortPlayerPawn::HookPickupVTables()
{
    // 13.20 (CL-13777676): ServerHandlePickup is no RPC any more, it packs its parameters (0x281C670) and sends
    // ServerHandlePickupInfo, whose _Implementation is the one that is stripped.
    UFunction* PickupInfo = FindStaticFunction_ServerHandlePickupInfo();
    const int32_t Index = Finder::ImplementationIndex(PickupInfo ? PickupInfo : StaticFunction_ServerHandlePickup());
    const TCHAR* ImplementationName = PickupInfo ? TEXT("AFortPlayerPawn::ServerHandlePickupInfo_Implementation") : TEXT("AFortPlayerPawn::ServerHandlePickup_Implementation");
    void* Replacement = PickupInfo ? reinterpret_cast<void*>(&ServerHandlePickupInfo_ImplementationHK) : reinterpret_cast<void*>(&ServerHandlePickup_ImplementationHK);
    UObject* PawnDefault = StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    void** PawnVTable = PawnDefault ? *reinterpret_cast<void***>(PawnDefault) : nullptr;
    if (Index < 0 || !PawnVTable)
    {
        UE_LOG(LogFortPickup, Error, TEXT("Finder: %s slot not found"), ImplementationName);
        return;
    }
    if (!Finder::IsStubFunction(reinterpret_cast<uintptr_t>(PawnVTable[Index])))
    {
        UE_LOG(LogFortPickup, Log, TEXT("Finder: %s (slot 0x%X) is native in this build"), ImplementationName, Index);
        return;
    }
    if (!Natives::AFortPickup_SetPickupTarget && !Finder::ResolvePickupGiveLive())
    {
        UE_LOG(LogFortPickup, Error, TEXT("Pickup: %s is stripped and AFortPickup::SetPickupTarget wasn't found, nobody can pick anything up"), ImplementationName);
        return;
    }

    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])))
        {
            Hooks::SwapVTable(ImplementationName, VTable, Index, Replacement);
        }
    }

    // ServerHandlePickupWithSwap: stripped wherever ServerHandlePickup is from 7.30 on (7.30 slot 0x1B1, 7.40 slot 0x1B2, the
    // shared empty function). Only where the build gives it a place to keep the item swapped (PickupGuid).
    UFunction* WithSwap = FindStaticFunction_ServerHandlePickupWithSwap();
    const int32_t SwapIndex = WithSwap && FFortPickupLocationData::HasPickupGuid() ? Finder::ImplementationIndex(WithSwap) : -1;
    for (TObjectIterator<UClass> It; SwapIndex >= 0 && It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[SwapIndex])))
        {
            Hooks::SwapVTable(L"AFortPlayerPawn::ServerHandlePickupWithSwap_Implementation", VTable, SwapIndex, reinterpret_cast<void*>(&ServerHandlePickupWithSwap_ImplementationHK));
        }
    }

    // ServerHandlePickupWithRequestedSwap: 8.50 on, stripped as ServerHandlePickupWithSwap is.
    UFunction* WithRequestedSwap = SwapIndex >= 0 ? FindStaticFunction_ServerHandlePickupWithRequestedSwap() : nullptr;
    const int32_t RequestedSwapIndex = WithRequestedSwap ? Finder::ImplementationIndex(WithRequestedSwap) : -1;
    for (TObjectIterator<UClass> It; RequestedSwapIndex >= 0 && It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[RequestedSwapIndex])))
        {
            Hooks::SwapVTable(L"AFortPlayerPawn::ServerHandlePickupWithRequestedSwap_Implementation", VTable, RequestedSwapIndex, reinterpret_cast<void*>(&ServerHandlePickupWithRequestedSwap_ImplementationHK));
        }
    }
}

void AFortPlayerPawn::ServerHandlePickup_ImplementationHK(AFortPlayerPawn* This, AFortPickup* Pickup, float InFlyTime, const FVector& InStartDirection, bool bPlayPickupSound)
{
    // 7.40 to 8.40 have no RPC that names the item of a held interact: the client only says it is held
    // (ServerSetShouldSwapPickup sets bTryPickupSwap) and sends a plain pickup. 8.50's client reads the flag as it asks
    // for the pickup (0x1462D10) and names the held weapon then, so it is read and named here too. By the time the item
    // has flown in, the player may have let go, which clears the flag (8.00 0xDC6690), or hold another item.
    AFortPlayerControllerAthena* AthenaController = !AFortPlayerController::HasQuickBars() && AFortPlayerControllerAthena::HasTryPickupSwap() && !FindStaticFunction_ServerHandlePickupWithRequestedSwap()
        ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(static_cast<AController*>(This->Controller))) : nullptr;
    const AFortWeapon* HeldWeapon = AthenaController && AthenaController->bTryPickupSwap ? static_cast<AFortWeapon*>(This->CurrentWeapon) : nullptr;
    if (HeldWeapon)
    {
        This->ServerHandlePickupWithRequestedSwap_Implementation(Pickup, HeldWeapon->ItemEntryGuid, InFlyTime, InStartDirection, bPlayPickupSound);
        return;
    }
    This->ServerHandlePickup_Implementation(Pickup, InFlyTime, InStartDirection, bPlayPickupSound);
}

void AFortPlayerPawn::ServerHandlePickupInfo_ImplementationHK(AFortPlayerPawn* This, AFortPickup* Pickup, const FFortPickupRequestInfo* Params)
{
    This->ServerHandlePickupInfo_Implementation(Pickup, *Params);
}

void AFortPlayerPawn::ServerHandlePickupWithSwap_ImplementationHK(AFortPlayerPawn* This, AFortPickup* Pickup, const FGuid& Swap, float InFlyTime, const FVector& InStartDirection, bool bPlayPickupSound)
{
    This->ServerHandlePickupWithSwap_Implementation(Pickup, Swap, InFlyTime, InStartDirection, bPlayPickupSound);
}

void AFortPlayerPawn::ServerHandlePickupWithRequestedSwap_ImplementationHK(AFortPlayerPawn* This, AFortPickup* Pickup, const FGuid& Swap, float InFlyTime, const FVector& InStartDirection, bool bPlayPickupSound)
{
    This->ServerHandlePickupWithRequestedSwap_Implementation(Pickup, Swap, InFlyTime, InStartDirection, bPlayPickupSound);
}

namespace
{
    // Why an overlap didn't pick anything up. Each reason is said once per pickup, at most MaxRefusalLines times in all
    // (an overlap fires for every actor the capsule touches); "not a pickup" is said once in all.
    enum class EAutoPickupRefusal : uint8_t
    {
        Disabled,
        NotAuthority,
        DBNO,
        CannotInteractUse,
        NotPickup,
        OwnDrop,
        NoMovement,
        Standing,
        NoItem,
        ItemType,
        CannotInteract,
        TooYoung,
        AutoPickupDisabled,
        Count,
    };
}

static constexpr int32_t MaxRefusalLines = 200;

// The least age TryToAutoPickupWeapon wants of a pickup (12.30: 0.3s), read with AFortPickup::SpawnedTime's offset
// (Finder::PickupSpawnedTimeOffset). A literal in Epic's function, so it has no member to live in.
static float AutoPickupMinPickupAge = 0.0f;

static void LogRefusal(EAutoPickupRefusal Refusal, AFortPlayerPawnAthena* Pawn, AActor* OtherActor, const FString& Why)
{
    static TSet<uint64_t> Logged;
    static int32_t Lines = 0;
    const uint64_t Actor = Refusal == EAutoPickupRefusal::NotPickup ? 0 : static_cast<uint64_t>(reinterpret_cast<uintptr_t>(OtherActor));
    if (Lines >= MaxRefusalLines)
    {
        return;
    }
    bool bAlreadyLogged = false;
    Logged.Add((Actor << 8) | static_cast<uint64_t>(Refusal), &bAlreadyLogged);
    if (bAlreadyLogged)
    {
        return;
    }
    if (++Lines == MaxRefusalLines)
    {
        UE_LOG(LogFortPickup, Log, TEXT("Pickup: auto pickup: %d refusals said, no more will be"), MaxRefusalLines);
    }
    UE_LOG(LogFortPickup, Log, TEXT("Pickup: auto pickup: %s overlapped %s and didn't pick it up: %s"), *Pawn->GetName(), OtherActor ? *OtherActor->GetName() : L"None", *Why);
}

// Where the exec steps the SweepResult (a const FHitResult&, 0x88 bytes in 4.16) when it isn't passed by address.
static constexpr size_t SweepResultStorageSize = 0x200;

// A stripped bool function as 3.5's packed image has it: one or more jumps (jmp short / jmp near) to xor al, al and a
// return written as lea rsp, [rsp+8]; jmp [rsp-8] (3.5.1 0x657BE0 -> 0x657BD3 -> 0x2C6E85), or a plain stub.
static bool IsFalseStub(uintptr_t Function)
{
    for (int32_t Jumps = 0; Function && Jumps <= 4; ++Jumps)
    {
        if (Finder::IsStubFunction(Function) || Finder::BodyIs(Function, { 0x32, 0xC0, 0x48, 0x8D, 0x64, 0x24, 0x08, 0xFF, 0x64, 0x24, 0xF8 }))
        {
            return true;
        }
        if (Finder::BodyIs(Function, { 0xEB }))
        {
            Function = Function + 2 + *reinterpret_cast<const int8_t*>(Function + 1);
        }
        else if (Finder::BodyIs(Function, { 0xE9 }))
        {
            Function = Finder::RelativeTarget(Function, 1, 5);
        }
        else
        {
            return false;
        }
    }
    return false;
}

// The same check where the build keeps its body (15.30 0x27A1E60, a jump to 0xF0F210): whether this is the mobile game, by
// -FortniteMobile or fort.forcefortnitemobile. Never on a server, so what follows it is refused as with the stub.
static bool IsFortniteMobileCheck(uintptr_t Function)
{
    static constexpr wchar_t Name[] = L"fort.forcefortnitemobile";
    if (Finder::BodyIs(Function, { 0xE9 }))
    {
        Function = Finder::RelativeTarget(Function, 1, 5);
    }
    if (Function < Finder::TextBegin() || Function >= Finder::TextEnd() || Finder::FunctionStart(Function) != Function)
    {
        return false;
    }
    for (const auto& [Site, Address] : Finder::DecodedAddressesTaken(Function))
    {
        if (Finder::IsReadable(reinterpret_cast<const void*>(Address), sizeof(Name)) && FMemory::Memcmp(reinterpret_cast<const void*>(Address), Name, sizeof(Name)) == 0)
        {
            return true;
        }
    }
    return false;
}

void AFortPlayerPawnAthena::OnCapsuleBeginOverlap(UPrimitiveComponent* OverlappedComp, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32_t OtherBodyIndex, bool bFromSweep, const void* SweepResult)
{
#if WITH_SERVER_CODE
    static bool bReached = false;
    if (!bReached)
    {
        bReached = true;
        UE_LOG(LogFortPickup, Log, TEXT("Pickup: auto pickup: the first capsule overlap reached Core (%s overlapped %s)"), *GetName(), OtherActor ? *OtherActor->GetName() : L"None");
    }

    // 1.8.1's, step by step (0x42A570). Only on the server: the console variable must be on, and the pawn not down.
    static IConsoleVariable* AutoResourceGathering = IConsoleManager::Get().FindConsoleVariable(L"Athena.AutoResourceGathering");
    if (!AutoResourceGathering || AutoResourceGathering->GetInt() == 0)
    {
        LogRefusal(EAutoPickupRefusal::Disabled, this, OtherActor, AutoResourceGathering ? L"Athena.AutoResourceGathering is 0" : L"Athena.AutoResourceGathering isn't registered");
        return;
    }
    if (Role != ROLE_Authority)
    {
        LogRefusal(EAutoPickupRefusal::NotAuthority, this, OtherActor, L"the pawn isn't the authority");
        return;
    }
    if (bIsDBNO)
    {
        LogRefusal(EAutoPickupRefusal::DBNO, this, OtherActor, L"the pawn is down (DBNO)");
        return;
    }
    // 4.1's (0xA9A0E0) asks CanPerformAction(InteractUse) next (#297). 15.10's (0x2BDB4C0, all its checks intact) asks it of
    // no pawn in a vehicle or skydiving, nor whether the one in the vehicle moves (11.01 0x1AE64F0).
    // Only on the builds with the pickup's SpawnedTime (12.30 to 15.10 known); what older ones ask isn't checked.
    const bool bInVehicle = AFortPickup::HasSpawnedTime() && GetVehicleActor();
    const bool bSkydiving = AFortPickup::HasSpawnedTime() && HasLocalIsSkydiving() && bLocalIsSkydiving;
    if (!bInVehicle && !bSkydiving && !CanInteractUse(this))
    {
        LogRefusal(EAutoPickupRefusal::CannotInteractUse, this, OtherActor, L"the pawn can't interact (Gameplay.Action.Player.InteractUse is blocked)");
        return;
    }
    // A Shadow (14.40) only feeds on what it holds interact on.
    if (UFortControllerComponent_ConsumePickups::ConsumesPickups(this))
    {
        return;
    }

    // Not a pickup the pawn dropped itself (Core's give drops what didn't fit at the pawn's feet as the pawn's), until
    // the build's delay is over.
    AFortPickup* Pickup = Cast<AFortPickup>(OtherActor);
    if (!Pickup)
    {
        LogRefusal(EAutoPickupRefusal::NotPickup, this, OtherActor, L"not a pickup");
        return;
    }
    if (!Pickup->CheckForRePickup(this))
    {
        LogRefusal(EAutoPickupRefusal::OwnDrop, this, OtherActor, L"the pawn dropped it");
        return;
    }

    // Only while the pawn moves (1.8.1 compares each axis of the movement's velocity with KINDA_SMALL_NUMBER).
    ACharacter* Character = Cast<ACharacter>(static_cast<UObject*>(this));
    UCharacterMovementComponent* Movement = Character ? static_cast<UCharacterMovementComponent*>(Character->CharacterMovement) : nullptr;
    if (!Movement)
    {
        LogRefusal(EAutoPickupRefusal::NoMovement, this, OtherActor, L"the pawn has no CharacterMovement");
        return;
    }
    const FVector Velocity = Movement->Velocity;
    constexpr float KindaSmallNumber = 1.e-4f;
    if (!bInVehicle && FMath::Abs(Velocity.X) <= KindaSmallNumber && FMath::Abs(Velocity.Y) <= KindaSmallNumber && FMath::Abs(Velocity.Z) <= KindaSmallNumber)
    {
        LogRefusal(EAutoPickupRefusal::Standing, this, OtherActor, FString::Printf(L"the pawn isn't moving (velocity %.1f, %.1f, %.1f)", Velocity.X, Velocity.Y, Velocity.Z));
        return;
    }

    // Ammo, traps and resources, and from 9.40 consumables the player has a stack of that isn't full. The definitions'
    // constructors set ItemType (1.8.2: UFortAmmoItemDefinition 0x91E790 to 1, the resource definition's 0x6996A0 to
    // 0x14, the trap's 0x699AB0 to 0xF), and their GetItemType (slot 0x4C, which 1.8.1 calls) returns it.
    FFortItemEntry& Entry = Pickup->PrimaryPickupItemEntry;
    const UFortItemDefinition* ItemDefinition = Entry.ItemDefinition;
    if (!ItemDefinition)
    {
        LogRefusal(EAutoPickupRefusal::NoItem, this, OtherActor, L"the pickup has no item");
        return;
    }
    const AFortPlayerController* PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(Controller)));
    if (!Pickup->IsAllowedToAutoPickUpItemOnServer(PlayerController))
    {
        const EFortItemType ItemType = static_cast<EFortItemType>(ItemDefinition->ItemType);
        LogRefusal(EAutoPickupRefusal::ItemType, this, OtherActor, FString::Printf(L"its %s (item type %d) isn't ammo, a trap, a resource or a consumable it may stack", *ItemDefinition->GetName(), static_cast<int32_t>(static_cast<uint8_t>(ItemType))));
        return;
    }

    // As a press of interact would (IT_Simple), and on the pickup's own terms (its class's CanInteract).
    if (!Pickup->CanInteract(this))
    {
        // The Athena pickup's CanInteract (1.8.2 0x69DB90) wants IT_Simple, a pickup not picked up and not in its short
        // interaction lock, and its OptionalOwnerID equal to the requester's WorldPlayerId when it has one (6.21 0x104DAD0:
        // a pickup Core makes has none, -1, so anyone may take it; Battle Royale players have ids where the game mode's
        // Login reaches AFortGameModeZone::Login, CoreV2 #443).
        // 4.5's (0xDAAA00, AFortPickup's and AFortPickupAthena's) also wants the requesting pawn's controller to be an
        // AFortPlayerController (0xCFD350), and then room for the item in that controller's inventory: a bot's
        // AIController always fails it, so bots pick up through their own controller instead.
        AFortPlayerState* FortPlayerState = Cast<AFortPlayerState>(static_cast<APlayerState*>(PlayerState));
        const bool bPlayerController = PlayerController != nullptr;
        LogRefusal(EAutoPickupRefusal::CannotInteract, this, OtherActor, FString::Printf(L"the pickup's CanInteract refused (%d %s, picked up %s, OptionalOwnerID %d, the pawn's WorldPlayerId %d, player controller %s)",
            static_cast<int32_t>(Entry.Count), *ItemDefinition->GetName(), static_cast<bool>(Pickup->bPickedUp) ? L"true" : L"false", static_cast<int32_t>(Pickup->OptionalOwnerID),
            FortPlayerState ? static_cast<int32_t>(FortPlayerState->WorldPlayerId) : -2, bPlayerController ? L"true" : L"false"));
        return;
    }

    // TryToAutoPickupWeapon's age check (12.30 0x226C5E0, the handling's last call): no pickup younger than
    // AutoPickupMinPickupAge. Without it a player who dies moving takes back what ItemDropOnDeath drops at their feet as
    // it spawns, before the dead pawn's capsule goes (CoreV2 #1126). Epic's also refuses a pickup whose SpawnedTime is
    // 0; Core takes those, as before, since it isn't proven every pickup Core spawns gets stamped (0x1F6A5C0, a virtual).
    if (AFortPickup::HasSpawnedTime())
    {
        const float SpawnedTime = Pickup->SpawnedTime;
        const float Age = GetWorld()->GetTimeSeconds() - SpawnedTime;
        if (SpawnedTime != 0.0f && Age < AutoPickupMinPickupAge)
        {
            LogRefusal(EAutoPickupRefusal::TooYoung, this, OtherActor, FString::Printf(L"the pickup is %.2fs old, younger than %.2fs", Age, AutoPickupMinPickupAge));
            return;
        }
    }

    // Its next check: nothing for a pawn with Gameplay.Status.AutoPickupDisabled (12.61 0x2346840). Henchmen, robots and
    // bosses have it in their pawn's GameplayTags (12.00's BP_MangPlayerPawn_Parent, 14.00's BP_GasketPlayerPawn_Base), so
    // the floor loot they patrol over stays for the players. A build without the tag finds no name here.
    static const FName AutoPickupDisabled(L"Gameplay.Status.AutoPickupDisabled", FNAME_Find);
    if (FCoreAthenaBotController::HasMatchingGameplayTag(this, AutoPickupDisabled))
    {
        LogRefusal(EAutoPickupRefusal::AutoPickupDisabled, this, OtherActor, L"the pawn has Gameplay.Status.AutoPickupDisabled");
        return;
    }

    static bool bPickedUpOnce = false;
    if (!bPickedUpOnce)
    {
        bPickedUpOnce = true;
        UE_LOG(LogFortPickup, Log, TEXT("Pickup: auto pickup: the first one, %s walks over %d %s"), *GetName(), static_cast<int32_t>(Entry.Count), *ItemDefinition->GetName());
    }
    ServerHandlePickup(Pickup, Pickup->GetFlyTime(), FVector(0.0f, 0.0f, 1.0f), true);
#endif
}

DEFINE_FUNCTION(AFortPlayerPawnAthena::execOnCapsuleBeginOverlap)
{
    P_GET_OBJECT(UPrimitiveComponent, Z_Param_OverlappedComp);
    P_GET_OBJECT(AActor, Z_Param_OtherActor);
    P_GET_OBJECT(UPrimitiveComponent, Z_Param_OtherComp);
    P_GET_PROPERTY(UIntProperty, Z_Param_OtherBodyIndex);
    P_GET_UBOOL(Z_Param_bFromSweep);
    // The game's exec takes the hit by reference (P_GET_STRUCT_REF); 1.8.1's native never reads it.
    alignas(16) uint8_t SweepResult[SweepResultStorageSize] = {};
    P_STACK.StepCompiledIn<UStructProperty>(SweepResult);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerPawnAthena*>(Context)->OnCapsuleBeginOverlap(Z_Param_OverlappedComp, Z_Param_OtherActor, Z_Param_OtherComp, Z_Param_OtherBodyIndex, Z_Param_bFromSweep, SweepResult);
    P_NATIVE_END;
}

void AFortPlayerPawnAthena::HookPickupNatives()
{
    UFunction* OverlapFunction = FindStaticFunction_OnCapsuleBeginOverlap();
    if (!OverlapFunction || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }

    // The pawn's BeginPlay binds the UFunction to the capsule's OnComponentBeginOverlap by name, so the overlap reaches it
    // through ProcessEvent and the UFunction's Func, its exec (1.8.1 0xB28BF0, 1.8.2 0xB27D10). The exec calls the native
    // directly, as its last call: 1.8.1 0x42A570, 1.8.2 the shared empty function. Core's exec replaces the build's in
    // the UFunction, so the overlap runs Core's body whatever the exec looks like.
    const uintptr_t Exec = reinterpret_cast<uintptr_t>(OverlapFunction->GetNativeFunc());
    uintptr_t Native = 0;
    if (uint8_t* NativeCall = Finder::ImplementationCall(OverlapFunction))
    {
        Native = Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5);
    }
    else if (const uintptr_t ExecEnd = Exec >= Finder::TextBegin() && Exec < Finder::TextEnd() ? Finder::FunctionEnd(Exec) : 0; ExecEnd > Exec)
    {
        const std::vector<std::pair<uintptr_t, uintptr_t>> Calls = Finder::DirectCalls(Exec, ExecEnd);
        Native = Calls.empty() ? 0 : Calls.back().second;
    }
    if (!Native)
    {
        UE_LOG(LogFortPickup, Error, TEXT("Finder: AFortPlayerPawnAthena::OnCapsuleBeginOverlap native call not found (exec +0x%llX)"), Exec ? Exec - Finder::ImageBase() : 0);
        return;
    }
    // 3.5 keeps the body (3.5.1 0xA275F0: 1.8.1's checks, then the pawn's pickup handling, 0xA34490), but its first
    // call, a check everything after it waits on, is stripped to a false stub (0x657BE0): walking over ammo picked
    // nothing up (#266). The pickup handling starts with the same check.
    const uintptr_t NativeEnd = Native >= Finder::TextBegin() && Native < Finder::TextEnd() ? Finder::FunctionEnd(Native) : 0;
    const std::vector<std::pair<uintptr_t, uintptr_t>> NativeCalls = NativeEnd > Native ? Finder::DirectCalls(Native, NativeEnd) : std::vector<std::pair<uintptr_t, uintptr_t>>();
    uintptr_t StrippedCheck = !NativeCalls.empty() && IsFalseStub(NativeCalls.front().second) ? NativeCalls.front().second : 0;
    // 4.2 moved the check into the pickup handling (0xA9A9A0, the overlap's last call, 0xA857C0), which asks it third
    // (0x127E100, a false stub): stubbed, the handling wants the local player's settings, which a server has none of,
    // so nothing is picked up. 4.1's handling (0xAB0E10) asks it fifth, after the overlap had already been refused.
    uintptr_t Handling = !StrippedCheck && !NativeCalls.empty() ? NativeCalls.back().second : 0;
    const uintptr_t HandlingEnd = Handling >= Finder::TextBegin() && Handling < Finder::TextEnd() && Finder::FunctionStart(Handling) == Handling ? Finder::FunctionEnd(Handling) : 0;
    const std::vector<std::pair<uintptr_t, uintptr_t>> HandlingCalls = HandlingEnd > Handling ? Finder::DirectCalls(Handling, HandlingEnd) : std::vector<std::pair<uintptr_t, uintptr_t>>();
    for (size_t Index = 0; Index < HandlingCalls.size() && Index < 3 && !StrippedCheck; ++Index)
    {
        StrippedCheck = IsFalseStub(HandlingCalls[Index].second) ? HandlingCalls[Index].second : 0;
    }
    // 7.40 (CL-5046157) puts one more function between them: the overlap (0x13D2F40) hands a pickup to 0x13DF580, whose
    // last call is the handling 7.30 had (0x13DF6D0), which asks the false stub (0x2B6CD0) third, as 7.30's did.
    const uintptr_t InnerHandling = !StrippedCheck && !HandlingCalls.empty() ? HandlingCalls.back().second : 0;
    const uintptr_t InnerHandlingEnd = InnerHandling >= Finder::TextBegin() && InnerHandling < Finder::TextEnd() && Finder::FunctionStart(InnerHandling) == InnerHandling ? Finder::FunctionEnd(InnerHandling) : 0;
    const std::vector<std::pair<uintptr_t, uintptr_t>> InnerHandlingCalls = InnerHandlingEnd > InnerHandling ? Finder::DirectCalls(InnerHandling, InnerHandlingEnd) : std::vector<std::pair<uintptr_t, uintptr_t>>();
    for (size_t Index = 0; Index < InnerHandlingCalls.size() && Index < 3 && !StrippedCheck; ++Index)
    {
        // 15.30 (CL-15341163, 0x2C3AC90) asks the check with its body.
        StrippedCheck = IsFalseStub(InnerHandlingCalls[Index].second) || IsFortniteMobileCheck(InnerHandlingCalls[Index].second) ? InnerHandlingCalls[Index].second : 0;
    }
    // 16.00 (CL-15685441, exec 0x141A168) has the body inside the exec; one of its calls is the handling (0x4984BAC), which
    // asks the check (0xEAEA04) third. 16.30's (CL-16163563 0x4C518FC) asks it fourth (0x104C308), after a direct GetWorld.
    const auto ExecCalls = !StrippedCheck && Finder::HasColdPieces() ? Finder::DecodedDirectCalls(Exec) : std::vector<std::pair<uintptr_t, uintptr_t>>();
    for (size_t Call = 0; Call < ExecCalls.size() && !StrippedCheck; ++Call)
    {
        const uintptr_t Callee = ExecCalls[Call].second;
        const auto CalleeCalls = Finder::FunctionStart(Callee) == Callee ? Finder::DecodedDirectCalls(Callee) : std::vector<std::pair<uintptr_t, uintptr_t>>();
        for (size_t Index = 0; Index < CalleeCalls.size() && Index < 4 && !StrippedCheck; ++Index)
        {
            StrippedCheck = IsFortniteMobileCheck(CalleeCalls[Index].second) ? CalleeCalls[Index].second : 0;
        }
        if (StrippedCheck)
        {
            Native = Exec;
            Handling = Callee;
        }
    }
    const bool bGatedByStub = StrippedCheck != 0;
    if (!Finder::IsStubFunction(Native) && !bGatedByStub)
    {
        UE_LOG(LogFortPickup, Log, TEXT("Finder: AFortPlayerPawnAthena::OnCapsuleBeginOverlap is native in this build (+0x%llX)"), Native - Finder::ImageBase());
        return;
    }
    if (bGatedByStub)
    {
        UE_LOG(LogFortPickup, Log, TEXT("Finder: AFortPlayerPawnAthena::OnCapsuleBeginOverlap (+0x%llX) %s a stripped check (+0x%llX), so it never picks anything up"),
            Native - Finder::ImageBase(), *(Handling ? FString::Printf(L"hands the pickup to +0x%llX, which asks", static_cast<uint64_t>(Handling - Finder::ImageBase())) : FString(L"first calls")),
            StrippedCheck - Finder::ImageBase());
    }

    UProperty* SweepResultProperty = OverlapFunction->FindPropertyByName(FName(L"SweepResult", FNAME_Find));
    if (!SweepResultProperty || static_cast<size_t>(SweepResultProperty->ElementSize) > SweepResultStorageSize)
    {
        UE_LOG(LogFortPickup, Error, TEXT("Pickup: AFortPlayerPawnAthena::OnCapsuleBeginOverlap's SweepResult is %d bytes, more than Core's exec holds"), SweepResultProperty ? SweepResultProperty->ElementSize : -1);
        return;
    }
    if (!Finder::ResolvePickupCanInteractLive(AFortPickup::PickedUpOffset()))
    {
        UE_LOG(LogFortPickup, Error, TEXT("Pickup: AFortPlayerPawnAthena::OnCapsuleBeginOverlap is stripped and the pickup's CanInteract wasn't found, nothing is picked up by walking over it"));
        return;
    }
    Natives::AFortPickup_SpawnedTime = Finder::PickupSpawnedTimeOffset(AutoPickupMinPickupAge);
    OverlapFunction->SetNativeFunc(&execOnCapsuleBeginOverlap);
    UE_LOG(LogFortPickup, Log, TEXT("Hook AFortPlayerPawnAthena::OnCapsuleBeginOverlap: native (the build's exec +0x%llX called the stub +0x%llX)"), Exec - Finder::ImageBase(), Native - Finder::ImageBase());
    if (UFortRuntimeOptions::HasAutoPickupConsumables())
    {
        const UFortRuntimeOptions* RuntimeOptions = UFortRuntimeOptions::Get();
        UE_LOG(LogFortPickup, Log, TEXT("Pickup: auto pickup: UFortRuntimeOptions::bAutoPickupConsumables is %s (a hotfix may change it)"), (RuntimeOptions && RuntimeOptions->bAutoPickupConsumables) ? TEXT("true") : TEXT("false"));
    }
    else if (UFortRuntimeOptions::HasAthenaAutoPickupStackables())
    {
        const UFortRuntimeOptions* RuntimeOptions = UFortRuntimeOptions::Get();
        Finder::ResolvePickupIsAllowedToAutoPickUpLive(UFortRuntimeOptions::AthenaAutoPickupStackablesOffset());
        UE_LOG(LogFortPickup, Log, TEXT("Pickup: auto pickup: UFortRuntimeOptions::bAthenaAutoPickupStackables is %s (a hotfix may change it)"), (RuntimeOptions && RuntimeOptions->bAthenaAutoPickupStackables) ? TEXT("true") : TEXT("false"));
    }
}
