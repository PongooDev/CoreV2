#include "pch.h"
#include "Reflection.h"
#include "Kismet/KismetNodeHelperLibrary.h"
#include "ObjectLayout.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "Log.h"

#include <algorithm>
#include <mutex>
#include <vector>

static std::vector<Reflection::FTypeInfo*>& Types()
{
    static std::vector<Reflection::FTypeInfo*> Registered;
    return Registered;
}

static std::vector<Reflection::FMemberInfo*>& Members()
{
    static std::vector<Reflection::FMemberInfo*> Registered;
    return Registered;
}

static std::vector<Reflection::FFunctionInfo*>& Functions()
{
    static std::vector<Reflection::FFunctionInfo*> Registered;
    return Registered;
}

static std::vector<Reflection::FEnumValueInfo*>& EnumValues()
{
    static std::vector<Reflection::FEnumValueInfo*> Registered;
    return Registered;
}

static std::wstring OwnerName(Reflection::FOwnerGetter Owner)
{
    const UStruct* Struct = Owner();
    return Struct ? Struct->GetName().ToStdString() : L"<missing type>";
}

void Reflection::ReportEarlyLookup(const wchar_t* Kind, const wchar_t* Name)
{
    // Not TSet<FString>: the engine's allocator may not exist yet either.
    static std::mutex Mutex;
    static std::vector<std::wstring> Reported;

    std::wstring Lookup = std::format(L"{} {}", Kind, Name ? Name : L"(null)");
    std::scoped_lock Lock(Mutex);
    if (std::find(Reported.begin(), Reported.end(), Lookup) == Reported.end())
    {
        Log::Error(L"Early lookup: {} was asked for before the engine has it, answered as not found; look it up later (first use or the game thread's first frame)", Lookup);
        Reported.push_back(std::move(Lookup));
    }
}

Reflection::FTypeInfo::FTypeInfo(const wchar_t* InPackage, const wchar_t* InNativeName, ETypeKind InKind, const wchar_t* InFormerName, const wchar_t* InFormerPackage)
    : Package(InPackage), NativeName(InNativeName), Kind(InKind), FormerName(InFormerName), FormerPackage(InFormerPackage)
{
    Types().push_back(this);
}

UStruct* Reflection::FTypeInfo::Get()
{
    const EClassCastFlags Expected = Kind == ETypeKind::Class ? CASTCLASS_UClass : CASTCLASS_UScriptStruct;
    // The current name first, then the one older builds had (3.5 renamed UFortMcpProfileAccount to
    // UFortMcpProfileCampaign and UFortMcpProfileQuest to UFortMcpProfileSubgame), in the package they had it in (4.2
    // moved the navigation classes from Engine to NavigationSystem).
    const size_t CandidateCount = FormerName || FormerPackage ? 2 : 1;
    const std::pair<const wchar_t*, const wchar_t*> Candidates[] = { { Package, NativeName }, { FormerPackage ? FormerPackage : Package, FormerName ? FormerName : NativeName } };
    for (size_t Index = 0; Index < CandidateCount && !Struct; ++Index)
    {
        const auto& [CandidatePackage, Name] = Candidates[Index];
        const std::wstring Path = std::format(L"/Script/{}.{}", CandidatePackage, Name + 1);
        UObject* Found = StaticFindObject(nullptr, nullptr, Path.c_str(), false);
        if (Found && Found->GetClass()->HasAnyCastFlag(Expected))
        {
            Struct = static_cast<UStruct*>(Found);
        }
    }

    return Struct;
}

UClass* Reflection::FTypeInfo::GetClass()
{
    return Kind == ETypeKind::Class ? static_cast<UClass*>(Get()) : nullptr;
}

UScriptStruct* Reflection::FTypeInfo::GetScriptStruct()
{
    return Kind == ETypeKind::ScriptStruct ? static_cast<UScriptStruct*>(Get()) : nullptr;
}

Reflection::FMemberInfo::FMemberInfo(FOwnerGetter InOwner, const wchar_t* InName, size_t InSize, EMemberKind InKind, FOwnerGetter InStruct, size_t InSoftPathGrowth, const wchar_t* InFormerName)
    : Owner(InOwner), Name(InName), FormerName(InFormerName), Size(InSize), Kind(InKind), StructType(InStruct), SoftPathGrowth(InSoftPathGrowth)
{
    Members().push_back(this);
}

bool Reflection::FMemberInfo::Resolve()
{
    const UStruct* Struct = Owner();
    if (!Struct)
    {
        if (!UObjectInitialized())
        {
            ReportEarlyLookup(L"member", Name);
        }
        return false;
    }

    const UProperty* Property = Struct->FindPropertyByName(FName(Name, FNAME_Find));
    if (!Property && FormerName)
    {
        Property = Struct->FindPropertyByName(FName(FormerName, FNAME_Find));
    }
    if (!Property)
    {
        Offset = MissingOffset;
        return false;
    }

    if (Kind == EMemberKind::Bool)
    {
        if (!Property->GetClass()->HasAnyCastFlag(CASTCLASS_UBoolProperty))
        {
            Offset = MissingOffset;
            return false;
        }

        const UBoolProperty* BoolProperty = static_cast<const UBoolProperty*>(Property);
        Offset = Property->GetOffset_ForInternal() + BoolProperty->ByteOffset;
        FieldMask = BoolProperty->FieldMask;
        ByteMask = BoolProperty->ByteMask;
        return true;
    }

    if (Kind == EMemberKind::StructArray)
    {
        const UProperty* Inner = Property->GetClass()->HasAnyCastFlag(CASTCLASS_UArrayProperty) ? static_cast<const UArrayProperty*>(Property)->Inner : nullptr;
        const bool bStructInner = Inner && Inner->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty);
        if (!bStructInner || !StructType || reinterpret_cast<const UStruct*>(static_cast<const UStructProperty*>(Inner)->Struct) != StructType())
        {
            Offset = MissingOffset;
            return false;
        }

        Offset = Property->GetOffset_ForInternal();
        return true;
    }

    if (Kind == EMemberKind::Struct)
    {
        const bool bStructProperty = Property->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty);
        if (!bStructProperty || !StructType || reinterpret_cast<const UStruct*>(static_cast<const UStructProperty*>(Property)->Struct) != StructType())
        {
            Offset = MissingOffset;
            return false;
        }

        Offset = Property->GetOffset_ForInternal();
        return true;
    }

    const size_t Expected = Size + (ObjectLayout::Current.bSoftObjectPaths ? SoftPathGrowth : 0);
    if (static_cast<size_t>(Property->ElementSize) != Expected)
    {
        Offset = MissingOffset;
        return false;
    }

    Offset = Property->GetOffset_ForInternal();
    return true;
}

bool Reflection::FMemberInfo::IsAvailable()
{
    if (Offset == UnresolvedOffset)
    {
        Resolve();
    }
    return Offset >= 0;
}

int32_t Reflection::FMemberInfo::GetOffsetChecked()
{
    if (Offset == UnresolvedOffset)
    {
        Resolve();
    }

    if (Offset < 0)
    {
        Log::Fatal(L"Member {}::{} is not available", OwnerName(Owner), Name);
    }

    return Offset;
}

Reflection::FFunctionInfo::FFunctionInfo(FOwnerGetter InOwner, const wchar_t* InName)
    : Owner(InOwner), Name(InName)
{
    Functions().push_back(this);
}

UFunction* Reflection::FFunctionInfo::Get()
{
    if (!Find() && UObjectInitialized())
    {
        Log::Fatal(L"Function {}::{} is not available", OwnerName(Owner), Name);
    }
    return Function;
}

UFunction* Reflection::FFunctionInfo::Find()
{
    if (!Function)
    {
        if (const UStruct* Struct = Owner(); Struct && Struct->GetClass()->HasAnyCastFlag(CASTCLASS_UClass))
        {
            Function = static_cast<const UClass*>(Struct)->FindFunctionByName(FName(Name, FNAME_Find));
        }
        else if (!UObjectInitialized())
        {
            ReportEarlyLookup(L"function", Name);
        }
    }
    return Function;
}

Reflection::FEnumInfo::FEnumInfo(const wchar_t* InPackage, const wchar_t* InName, const wchar_t* InFormerPackage)
    : Package(InPackage), Name(InName), FormerPackage(InFormerPackage)
{
}

UEnum* Reflection::FEnumInfo::Get()
{
    if (!Enum)
    {
        const std::wstring Path = std::format(L"/Script/{}.{}", Package, Name);
        if (!UObjectInitialized())
        {
            ReportEarlyLookup(L"enum", Path.c_str());
            return nullptr;
        }
        UEnum* Found = FindObject<UEnum>(nullptr, Path.c_str());
        if (!Found && FormerPackage)
        {
            Found = FindObject<UEnum>(nullptr, std::format(L"/Script/{}.{}", FormerPackage, Name).c_str());
        }
        if (!Found)
        {
            if (!bReportedMissing)
            {
                Log::Error(L"Enum {} was not found", Path);
                bReportedMissing = true;
            }
            return nullptr;
        }

        ValueNames.assign(InvalidEnumValue + 1, std::wstring());
        for (int32_t EnumValue = 0; EnumValue <= InvalidEnumValue; ++EnumValue)
        {
            const FName EnumeratorName = UKismetNodeHelperLibrary::GetEnumeratorName(Found, static_cast<uint8_t>(EnumValue));
            if (!EnumeratorName.IsNone())
            {
                const std::wstring FullName = EnumeratorName.ToStdString();
                const size_t Scope = FullName.find(L"::");
                ValueNames[EnumValue] = Scope == std::wstring::npos ? FullName : FullName.substr(Scope + 2);
            }
        }
        Enum = Found;
    }

    return Enum;
}

uint8_t Reflection::FEnumInfo::FindValue(const wchar_t* EnumeratorName)
{
    if (!Get())
    {
        return InvalidEnumValue;
    }

    for (size_t EnumValue = 0; EnumValue < ValueNames.size(); ++EnumValue)
    {
        if (ValueNames[EnumValue] == EnumeratorName)
        {
            return static_cast<uint8_t>(EnumValue);
        }
    }
    return InvalidEnumValue;
}

FString Reflection::FEnumInfo::GetValueName(uint8_t Value)
{
    return Get() ? FString(ValueNames[Value]) : FString();
}

Reflection::FEnumValueInfo::FEnumValueInfo(FEnumGetter InOwner, const wchar_t* InName)
    : Owner(InOwner), Name(InName)
{
    EnumValues().push_back(this);
}

bool Reflection::FEnumValueInfo::Resolve()
{
    FEnumInfo& EnumInfo = Owner();
    if (!EnumInfo.Get())
    {
        return false;
    }

    bResolved = true;
    Value = EnumInfo.FindValue(Name);
    if (Value == InvalidEnumValue)
    {
        Log::Error(L"Enum value {}::{} was not found", EnumInfo.GetName(), Name);
        return false;
    }
    return true;
}

uint8_t Reflection::FEnumValueInfo::Get()
{
    if (!bResolved)
    {
        Resolve();
    }
    return Value;
}

bool Reflection::ResolveAll()
{
    int32_t Missing = 0;

    for (FTypeInfo* Type : Types())
    {
        if (!Type->Get())
        {
            Log::Error(L"Type /Script/{}.{} was not found", Type->GetPackage(), Type->GetNativeName() + 1);
            ++Missing;
        }
    }

    for (FMemberInfo* Member : Members())
    {
        if (Member->Owner() && !Member->Resolve())
        {
            Log::Error(L"Member {}::{} was not found or has a different type", OwnerName(Member->Owner), Member->Name);
            ++Missing;
        }
    }

    for (FFunctionInfo* Function : Functions())
    {
        const UStruct* Struct = Function->Owner();
        if (Struct && Struct->GetClass()->HasAnyCastFlag(CASTCLASS_UClass))
        {
            Function->Function = static_cast<const UClass*>(Struct)->FindFunctionByName(FName(Function->Name, FNAME_Find));
        }

        if (Struct && !Function->Function)
        {
            Log::Error(L"Function {}::{} was not found", OwnerName(Function->Owner), Function->Name);
            ++Missing;
        }
    }

    for (FEnumValueInfo* EnumValue : EnumValues())
    {
        if (EnumValue->Get() == InvalidEnumValue)
        {
            ++Missing;
        }
    }

    Log::Info(L"Reflection: {} types, {} members, {} functions, {} enum values, {} missing", Types().size(), Members().size(), Functions().size(), EnumValues().size(), Missing);
    return Missing == 0;
}
