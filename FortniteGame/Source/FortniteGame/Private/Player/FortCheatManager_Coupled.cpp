#include "pch.h"
#include "Player/FortCheatManager_Coupled.h"
#include "Finder.h"
#include "HAL/UnrealMemory.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCheatCoupled, Log, All);

static bool (*ProcessConsoleExecSuper)(UObject* This, const wchar_t* Cmd, FOutputDevice& Ar, UObject* Executor) = nullptr;

bool UFortCheatManager_Coupled::ProcessConsoleExecHK(UFortCheatManager_Coupled* This, const wchar_t* Cmd, FOutputDevice& Ar, UObject* Executor)
{
    return ProcessConsoleExecSuper(This, Cmd, Ar, Executor);
}

// UObject::ProcessConsoleExec: return CallFunctionByNameWithArguments(Cmd, Ar, Executor, false)
// (14.40 0x9D2730: sub rsp, 38h; mov byte ptr [rsp+20h], 0; call; add rsp, 38h; ret).
static bool IsObjectProcessConsoleExec(uintptr_t Function)
{
    if (Function < Finder::TextBegin() || Function + 0x13 > Finder::TextEnd())
    {
        return false;
    }
    static constexpr uint8_t Begin[] = { 0x48, 0x83, 0xEC, 0x38, 0xC6, 0x44, 0x24, 0x20, 0x00, 0xE8 };
    static constexpr uint8_t End[] = { 0x48, 0x83, 0xC4, 0x38, 0xC3 };
    const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Function);
    return FMemory::Memcmp(Code, Begin, sizeof(Begin)) == 0 && FMemory::Memcmp(Code + 14, End, sizeof(End)) == 0;
}

void UFortCheatManager_Coupled::HookVTables()
{
#if WITH_SERVER_CODE
    UClass* const CoupledClass = StaticClass();
    UObject* const Default = CoupledClass ? CoupledClass->GetDefaultObject(false) : nullptr;
    UObject* const ParentDefault = Default && UChildCheatManager::StaticClass() ? UChildCheatManager::StaticClass()->GetDefaultObject(false) : nullptr;
    if (!ParentDefault)
    {
        return;
    }
    // Neither class adds a virtual, so UObject's 0x4D (14.40) are all they have.
    static constexpr int32_t NumSlots = 0x4D;
    void** const VTable = *reinterpret_cast<void***>(Default);
    void** const ParentVTable = *reinterpret_cast<void***>(ParentDefault);
    int32_t Index = 1;
    while (Index < NumSlots && !(IsObjectProcessConsoleExec(reinterpret_cast<uintptr_t>(ParentVTable[Index])) && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index]))))
    {
        ++Index;
    }
    if (Index == NumSlots)
    {
        UE_LOG(LogFortCheatCoupled, Log, TEXT("Finder: UFortCheatManager_Coupled::ProcessConsoleExec isn't a stripped slot in this build"));
        return;
    }
    ProcessConsoleExecSuper = reinterpret_cast<decltype(ProcessConsoleExecSuper)>(ParentVTable[Index]);
    void* const Stripped = VTable[Index];
    // The classes with nothing of their own share one table (14.40 0x6767590), the rest have a copy.
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UObject* const ClassDefault = It->IsChildOf(CoupledClass) ? It->GetDefaultObject(false) : nullptr;
        void** const ClassVTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (ClassVTable && ClassVTable[Index] == Stripped)
        {
            Hooks::SwapVTable(L"UFortCheatManager_Coupled::ProcessConsoleExec", ClassVTable, Index, reinterpret_cast<void*>(&ProcessConsoleExecHK));
        }
    }
#endif
}
