#pragma once

#include "Log.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/Stack.h"
#include "UObject/UnrealType.h"

#include <cstdint>
#include <algorithm>
#include <cstring>
#include <functional>
#include <memory>
#include <new>
#include <vector>

namespace Reflection
{
    class FParams
    {
    public:
        explicit FParams(UFunction* InFunction, bool bInitializeParms = false)
            : Function(InFunction)
            , bInitialized(InFunction && bInitializeParms)
        {
            if (Function)
            {
                // The whole frame: InitializeStruct and DestroyStruct cover a function's local variables too
                // (UStruct::GetStructureSize, 1.8.1 0x13CAB70), and ProcessEvent reads only the first ParmsSize bytes.
                Buffer.assign(std::max<size_t>(Function->ParmsSize, static_cast<size_t>(Function->GetStructureSize())), 0);
            }
            if (bInitialized)
            {
                Function->InitializeStruct(Buffer.data());
            }
        }

        FParams(const FParams&) = delete;
        FParams& operator=(const FParams&) = delete;

        ~FParams()
        {
            for (const std::function<void()>& Destroy : Destructors)
            {
                Destroy();
            }
            if (bInitialized)
            {
                Function->DestroyStruct(Buffer.data());
            }
        }

        template <typename T>
        bool Set(const wchar_t* Name, const T& Value)
        {
            T* Slot = Find<T>(Name);
            if (!Slot)
            {
                return false;
            }
            if (bInitialized)
            {
                *Slot = Value;
                return true;
            }
            new (Slot) T(Value);
            Destructors.push_back([Slot] { std::destroy_at(Slot); });
            return true;
        }

        // Whether the function has a parameter by this name, for parameters a later engine renamed (4.19's
        // WorldContextObject, WorldContext before it); unlike Set it logs nothing.
        bool Has(const wchar_t* Name) const
        {
            return Function && Function->FindPropertyByName(FName(Name, FNAME_Find));
        }

        template <typename T>
        T* Get(const wchar_t* Name)
        {
            return Find<T>(Name);
        }

        template <typename T>
        T Take(const wchar_t* Name)
        {
            T* Slot = Find<T>(Name);
            return Slot ? T(std::move(*Slot)) : T();
        }

        // A parameter's storage, whatever its size: for struct values Core only passes between calls (refcounted
        // handles such as FGameplayEffectSpecHandle), which CopyStruct copies through their script struct.
        void* GetAddress(const wchar_t* Name)
        {
            UProperty* Property = FindProperty(Name);
            return Property ? Buffer.data() + Property->GetOffset_ForInternal() : nullptr;
        }

        // Copies Source into a struct parameter with the struct's own copy (the buffer must be initialized).
        bool CopyStruct(const wchar_t* Name, const void* Source)
        {
            UProperty* Property = FindProperty(Name);
            if (!Property || !bInitialized || !Source || !Property->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty))
            {
                Log::Error(L"Reflection: parameter {} of {} is not an initialized struct", Name, Function ? Function->GetName().ToStdString() : std::wstring(L"(none)"));
                return false;
            }
            UScriptStruct* Struct = static_cast<UStructProperty*>(Property)->Struct;
            Struct->CopyScriptStruct(Buffer.data() + Property->GetOffset_ForInternal(), Source);
            return true;
        }

        bool Relocate(const wchar_t* Name, void* Destination, size_t Size)
        {
            UProperty* Property = Function ? Function->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
            if (!Property || static_cast<size_t>(Property->ElementSize) != Size)
            {
                Log::Error(L"Reflection: parameter {} of {} was not found or has a different size", Name, Function ? Function->GetName().ToStdString() : std::wstring(L"(none)"));
                return false;
            }
            std::memcpy(Destination, Buffer.data() + Property->GetOffset_ForInternal(), Size);
            return true;
        }

        // For a native of the function: steps its parameters off the script stack into this (initialized) storage, as Epic's
        // P_GET macros and P_FINISH do. GetSteppedAddress then has each one.
        void Step(void* TheStack)
        {
            for (UProperty* Property = Function && bInitialized ? Function->GetChildProperties() : nullptr; Property; Property = Property->Next)
            {
                if ((Property->PropertyFlags & (CPF_Parm | CPF_ReturnParm)) == CPF_Parm)
                {
                    P_STACK.MostRecentPropertyAddress = nullptr;
                    P_STACK.StepCompiledIn<UProperty>(Buffer.data() + Property->GetOffset_ForInternal());
                    // A native caller's reference isn't copied into Buffer (FFrame::StepExplicitProperty), it is only named here.
                    if (Property->PropertyFlags & CPF_OutParm)
                    {
                        OutAddresses.emplace_back(Property, P_STACK.MostRecentPropertyAddress);
                    }
                }
            }
            P_FINISH;
        }

        // The caller's variable for a reference Step stepped (P_GET_..._REF); the storage here for a value or a constant.
        void* GetSteppedAddress(const wchar_t* Name)
        {
            UProperty* Property = FindProperty(Name);
            for (const auto& [Stepped, Address] : OutAddresses)
            {
                if (Stepped == Property && Address)
                {
                    return Address;
                }
            }
            return Property ? Buffer.data() + Property->GetOffset_ForInternal() : nullptr;
        }

        // The parameter struct, for a delegate whose signature is the function (ProcessMulticastDelegate).
        void* GetData()
        {
            return Function ? Buffer.data() : nullptr;
        }

        bool Call(UObject* Object)
        {
            if (!Function || !Object)
            {
                return false;
            }
            Object->ProcessEvent(Function, Buffer.data());
            return true;
        }

    private:
        UProperty* FindProperty(const wchar_t* Name)
        {
            UProperty* Property = Function ? Function->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
            if (!Property)
            {
                Log::Error(L"Reflection: parameter {} of {} was not found", Name, Function ? Function->GetName().ToStdString() : std::wstring(L"(none)"));
            }
            return Property;
        }

        template <typename T>
        T* Find(const wchar_t* Name)
        {
            UProperty* Property = Function ? Function->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
            if (!Property || static_cast<size_t>(Property->ElementSize) != sizeof(T))
            {
                Log::Error(L"Reflection: parameter {} of {} was not found or has a different size", Name, Function ? Function->GetName().ToStdString() : std::wstring(L"(none)"));
                return nullptr;
            }
            return reinterpret_cast<T*>(Buffer.data() + Property->GetOffset_ForInternal());
        }

        UFunction* Function;
        bool bInitialized = false;
        std::vector<uint8_t> Buffer;
        std::vector<std::function<void()>> Destructors;
        std::vector<std::pair<UProperty*, uint8_t*>> OutAddresses;
    };
}
