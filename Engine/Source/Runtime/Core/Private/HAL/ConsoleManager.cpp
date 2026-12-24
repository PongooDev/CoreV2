#include "pch.h"
#include "HAL/IConsoleManager.h"
#include "Finder.h"
#include "Logging/LogMacros.h"
#include "Misc/CString.h"
#include "Natives.h"
#include "ObjectLayout.h"

#include <algorithm>
#include <initializer_list>

DEFINE_LOG_CATEGORY_STATIC(LogConsoleManager, Log, All);

IConsoleManager& IConsoleManager::Get()
{
    if (!*Natives::IConsoleManager_Singleton)
    {
        Natives::IConsoleManager_SetupSingleton();
    }
    return **Natives::IConsoleManager_Singleton;
}

IConsoleVariable* IConsoleManager::FindConsoleVariable(const wchar_t* Name) const
{
    if (Natives::IConsoleManager_FindConsoleVariableIndex < 0)
    {
        Finder::ResolveConsoleManager();
    }

    return CallVirtual<IConsoleVariable*>(this, Natives::IConsoleManager_FindConsoleVariableIndex, Name);
}

static void OnConsoleObject(const wchar_t* Name, IConsoleObject* Object, const wchar_t* Wanted, IConsoleObject** Found)
{
    if (FCString::Strcmp(Name, Wanted) == 0)
    {
        *Found = Object;
    }
}

IConsoleObject* IConsoleManager::FindConsoleObject(const wchar_t* Name) const
{
    IConsoleObject* Found = nullptr;
    ForEachConsoleObjectThatStartsWith(FConsoleObjectVisitor::CreateStatic<const wchar_t*, IConsoleObject**>(&OnConsoleObject, Name, &Found), Name);
    return Found;
}

void IConsoleManager::ForEachConsoleObjectThatStartsWith(const FConsoleObjectVisitor& Visitor, const wchar_t* ThatStartsWith) const
{
    if (Natives::IConsoleManager_ForEachConsoleObjectThatStartsWithIndex < 0)
    {
        Finder::ResolveConsoleManager();
    }

    CallVirtual<void>(this, Natives::IConsoleManager_ForEachConsoleObjectThatStartsWithIndex, &Visitor, ThatStartsWith);
}

int32_t IConsoleObject::Slot(int32_t Index)
{
    // An int variable's AsVariableInt returns the address of its value (lea rax, [rcx+disp]; ret). 1.1-1.9.1 have it
    // right after AsVariable at slot 6 (1.9.1's net.UseAdaptiveNetUpdateFrequency initializer, 0x1A5900, calls [rdx+30h]);
    // UE 4.19's IsVariableInt takes slot 6 on 1.10 and AsVariableInt is slot 7 (call [rdx+38h] at 0x1A46D9).
    static int32_t Shift = -1;
    static int32_t GetterShift = 0;
    if (Shift < 0)
    {
        IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(L"net.UseAdaptiveNetUpdateFrequency");
        void* const* VTable = Variable ? *reinterpret_cast<void* const* const*>(Variable) : nullptr;
        const auto Contains = [](const void* Function, std::initializer_list<uint8_t> Bytes)
        {
            const uintptr_t Start = reinterpret_cast<uintptr_t>(Function);
            const uintptr_t End = Start && Finder::FunctionStart(Start) == Start ? Finder::FunctionEnd(Start) : 0;
            const uint8_t* Code = reinterpret_cast<const uint8_t*>(Start);
            for (uintptr_t Offset = 0; End > Start && Offset + Bytes.size() <= End - Start; ++Offset)
            {
                if (std::equal(Bytes.begin(), Bytes.end(), Code + Offset))
                {
                    return true;
                }
            }
            return false;
        };
        const auto IsMemberAddress = [](const void* Function)
        {
            const uint8_t* Code = static_cast<const uint8_t*>(Function);
            return Code && Code[0] == 0x48 && Code[1] == 0x8D && ((Code[2] == 0x41 && Code[4] == 0xC3) || (Code[2] == 0x81 && Code[7] == 0xC3));
        };
        if (VTable && IsMemberAddress(VTable[6]))
        {
            Shift = 0;
        }
        else if (VTable && IsMemberAddress(VTable[7]))
        {
            Shift = 1;
        }
        // 10.30 CL-8569414 has IsVariableBool, IsVariableInt, IsVariableFloat, IsVariableString and AsVariableBool at 6-10,
        // so AsVariableInt is slot 11 (FConsoleVariable<int32> vtable 0x4E72D98: 0x4BABB0 "lea rax, [rcx+38h]; ret"; the
        // net.UseAdaptiveNetUpdateFrequency initializer 0x286ED0 calls [rdx+58h], t.MaxFPS's AsVariableFloat [rdx+60h]).
        else if (VTable && IsMemberAddress(VTable[11]))
        {
            Shift = 5;
        }
        else
        {
            UE_LOG(LogConsoleManager, Error, TEXT("IConsoleObject::AsVariableInt not found, using slot 6"));
            return Index;
        }
        // 10.40 CL-9380822 (and any build like it) has IConsoleVariable::GetBool between Set and GetInt: FConsoleVariable<int32>
        // (vtable 0x4E066B8) has Set, GetBool, GetInt, GetFloat at 16-19, so GetInt and every later getter is one slot on.
        // GetBool of an int is "cmp [rbx+rdx*4+38h], 0; setnz al" (0x20494D0), GetFloat converts it (cvtdq2ps, 0x204A0F0);
        // without GetBool those slots are GetInt (no setnz al) and GetString. Core's GetFloat called GetInt there, so the
        // phone's scale clamp read garbage limits and set ScaleModifier to 0 (#800, #816).
        const int32_t GetIntSlot = 12 + Shift;
        if (Contains(VTable[GetIntSlot], { 0x0F, 0x95, 0xC0 }) && !Contains(VTable[GetIntSlot + 1], { 0x0F, 0x95, 0xC0 })
            && Contains(VTable[GetIntSlot + 2], { 0x0F, 0x5B }))
        {
            GetterShift = 1;
        }
        CORE_UE_LOG_WITHOUT_EVENT_TAG(LogConsoleManager, Log, TEXT("Finder: IConsoleVariable::AsVariableInt is slot 0x%X, GetInt slot 0x%X%s"), 6 + Shift, GetIntSlot + GetterShift,
            GetterShift ? TEXT(" (after GetBool)") : TEXT(""));
    }
    return Index < 6 ? Index : Index + Shift + (Index >= 12 ? GetterShift : 0);
}

IConsoleVariable* FAutoConsoleObject::AsVariable() const
{
    if (!bSearched)
    {
        bSearched = true;
        Target = IConsoleManager::Get().FindConsoleVariable(Name);
        UE_CLOG(!Target, LogConsoleManager, Warning, TEXT("Console variable '%s' is not registered, using its default"), Name);
    }
    return Target;
}
