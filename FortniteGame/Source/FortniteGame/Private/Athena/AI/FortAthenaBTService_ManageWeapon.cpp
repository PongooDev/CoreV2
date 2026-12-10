#include "pch.h"
#include "Athena/AI/FortAthenaBTService_ManageWeapon.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Finder.h"
#include "HAL/UnrealMemory.h"
#include "Hooks.h"
#include "Log.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogAthenaAI, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogAthenaAI)

#if WITH_SERVER_CODE
// UBTAuxiliaryNode's OnBecomeRelevant and OnCeaseRelevant in 11.00's UBTService vtable (UFortAthenaBTService_JumpOffBus
// and _ManageWeapon override the same two).
static constexpr int32_t OnBecomeRelevantSlot = 82;
static constexpr int32_t OnCeaseRelevantSlot = 83;

namespace
{
    // TMulticastDelegate's invocation list entry (FDelegateBase: the instance's allocation and its size in 16-byte units).
    struct FDelegateEntry
    {
        void* Instance;
        int32_t Size;
        int32_t Pad;
    };
}

// IDelegateInstance (4.24): GetHandle is slot 6 (returned through a hidden pointer), the destructor slot 7.
static uint64_t HandleOf(void* Instance)
{
    uint64_t Handle = 0;
    using FGetHandle = uint64_t* (*)(void*, uint64_t*);
    FGetHandle const GetHandle = reinterpret_cast<FGetHandle>((*reinterpret_cast<void***>(Instance))[6]);
    uint64_t* const Result = GetHandle(Instance, &Handle);
    return Result ? *Result : Handle;
}
#endif

void UFortAthenaBTService_ManageWeapon::OnCeaseRelevant(UObject* OwnerComp, uint8_t* NodeMemory)
{
#if WITH_SERVER_CODE
    // The node memory as OnBecomeRelevant left it: the owner component's FWeakObjectPtr, then the handler's handle.
    const uint64_t Handle = NodeMemory ? *reinterpret_cast<const uint64_t*>(NodeMemory + 8) : 0;
    const UProperty* const OwnerProperty = Handle && OwnerComp ? OwnerComp->GetClass()->FindPropertyByName(FName(L"AIOwner", FNAME_Find)) : nullptr;
    UObject* const Owner = OwnerProperty ? *reinterpret_cast<UObject* const*>(reinterpret_cast<const uint8_t*>(OwnerComp) + OwnerProperty->GetOffset_ForInternal()) : nullptr;
    AFortAthenaAIBotController* const Bot = Owner && AFortAthenaAIBotController::StaticClass() && Owner->IsA(AFortAthenaAIBotController::StaticClass())
        ? reinterpret_cast<AFortAthenaAIBotController*>(Owner) : nullptr;
    UObject* const Pawn = Bot ? reinterpret_cast<UObject*>(Bot->GetMember_PlayerBotPawn()) : nullptr;
    if (Pawn && PawnDelegateOffset > 0)
    {
        // TMulticastDelegateBase::RemoveDelegateInstance: the entry is unbound in place (FDelegateBase::Unbind), as during
        // a broadcast; the list compacts itself on its next add or broadcast.
        uint8_t* const Delegate = reinterpret_cast<uint8_t*>(Pawn) + PawnDelegateOffset;
        FDelegateEntry* const Entries = *reinterpret_cast<FDelegateEntry**>(Delegate);
        const int32_t Num = *reinterpret_cast<const int32_t*>(Delegate + 8);
        for (int32_t Index = 0; Entries && Index < Num; ++Index)
        {
            FDelegateEntry& Entry = Entries[Index];
            if (Entry.Size == 0 || !Entry.Instance || HandleOf(Entry.Instance) != Handle)
            {
                continue;
            }
            using FDestroy = void (*)(void*, uint32_t);
            reinterpret_cast<FDestroy>((*reinterpret_cast<void***>(Entry.Instance))[7])(Entry.Instance, 0);
            FMemory::Free(Entry.Instance);
            Entry.Instance = nullptr;
            Entry.Size = 0;
            break;
        }
    }
#endif
    OnCeaseRelevantOG(this, OwnerComp, NodeMemory);
}

void UFortAthenaBTService_ManageWeapon::OnCeaseRelevantHK(UFortAthenaBTService_ManageWeapon* This, UObject* OwnerComp, uint8_t* NodeMemory)
{
    This->OnCeaseRelevant(OwnerComp, NodeMemory);
}

void UFortAthenaBTService_ManageWeapon::HookVTables()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    UClass* const ServiceClass = StaticClass();
    UClass* const ParentClass = FindObject<UClass>(nullptr, L"/Script/AIModule.BTService");
    if (bHooked || !ServiceClass || !ParentClass || !FCoreAthenaBotManager::HasNativePlayerBots() || !AFortAthenaAIBotController::HasPlayerBotPawn())
    {
        return;
    }
    bHooked = true;
    UObject* const ServiceDefault = ServiceClass->GetDefaultObject(false);
    UObject* const ParentDefault = ParentClass->GetDefaultObject(false);
    void** const VTable = ServiceDefault ? *reinterpret_cast<void***>(ServiceDefault) : nullptr;
    void** const ParentVTable = ParentDefault ? *reinterpret_cast<void***>(ParentDefault) : nullptr;
    // Both slots are the class's own (not UBTService's), and the become-relevant one adds to the pawn's delegate.
    if (!VTable || !ParentVTable || VTable[OnBecomeRelevantSlot] == ParentVTable[OnBecomeRelevantSlot] || VTable[OnCeaseRelevantSlot] == ParentVTable[OnCeaseRelevantSlot])
    {
        UE_LOG(LogAthenaAI, Log, TEXT("Finder: UFortAthenaBTService_ManageWeapon's OnBecomeRelevant/OnCeaseRelevant aren't its own in slots %d/%d; left as they are"), OnBecomeRelevantSlot,
            OnCeaseRelevantSlot);
        return;
    }
    PawnDelegateOffset = Finder::BotPawnWeaponDelegateOffset(reinterpret_cast<uintptr_t>(VTable[OnBecomeRelevantSlot]), AFortAthenaAIBotController::PlayerBotPawnOffset());
    if (PawnDelegateOffset <= 0)
    {
        return;
    }
    void* const Cease = VTable[OnCeaseRelevantSlot];
    // 11.01 (CL-9728272) has the removal: OnCeaseRelevant (0x12459A0) ends by jumping to 0x12355B0, which takes the handler
    // off the delegate (lea rcx, [rax+1650h]) of the pawn the node memory now keeps (+0x10). 11.00's only clears the memory.
    const auto TakesPawnDelegate = [](uintptr_t Instruction)
    {
        const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Instruction);
        return Code[0] == 0x48 && Code[1] == 0x8D && (Code[2] & 0xF8) == 0x88 && Code[2] != 0x8C && *reinterpret_cast<const int32_t*>(Code + 3) == PawnDelegateOffset;
    };
    uintptr_t Removal = Finder::TraceFind(reinterpret_cast<uintptr_t>(Cease), 64, TakesPawnDelegate);
    // 11.20 (CL-10297577 0x1315870) calls the removal (0x1305000) where 11.01 to 11.11 jump to it. Finder's results stay std::vector by rule.
    for (const auto& [Site, Target] : Removal ? std::vector<std::pair<uintptr_t, uintptr_t>>() : Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(Cease)))
    {
        Removal = Removal ? Removal : Finder::TraceFind(Target, 64, TakesPawnDelegate);
    }
    if (Removal)
    {
        UE_LOG(LogAthenaAI, Log, TEXT("Finder: UFortAthenaBTService_ManageWeapon::OnCeaseRelevant (0x%llX) removes its pawn handler itself (0x%llX); left as it is"),
            reinterpret_cast<uintptr_t>(Cease) - Finder::ImageBase(), Removal - Finder::ImageBase());
        return;
    }
    OnCeaseRelevantOG = reinterpret_cast<decltype(OnCeaseRelevantOG)>(Cease);
    int32_t Restored = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* const Class = *It;
        UObject* const ClassDefault = Class->IsChildOf(ServiceClass) ? Class->GetDefaultObject(false) : nullptr;
        void** const ClassVTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (ClassVTable && ClassVTable[OnCeaseRelevantSlot] == Cease)
        {
            Restored += Hooks::SwapVTable(L"UFortAthenaBTService_ManageWeapon::OnCeaseRelevant", ClassVTable, OnCeaseRelevantSlot, reinterpret_cast<void*>(&OnCeaseRelevantHK)) ? 1 : 0;
        }
    }
    UE_LOG(LogAthenaAI, Log, TEXT("Finder: UFortAthenaBTService_ManageWeapon::OnCeaseRelevant (0x%llX) lacks the pawn handler's removal; restored in %d classes"), reinterpret_cast<uintptr_t>(Cease) - Finder::ImageBase(),
        Restored);
#endif
}
