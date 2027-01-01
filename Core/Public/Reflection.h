#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

class FString;
class UClass;
class UEnum;
class UFunction;
class UScriptStruct;
class UStruct;

namespace Reflection
{
    inline constexpr int32_t UnresolvedOffset = -2;
    inline constexpr int32_t MissingOffset = -1;
    inline constexpr uint8_t InvalidEnumValue = 0xFF;

    enum class ETypeKind : uint8_t
    {
        Class,
        ScriptStruct,
    };

    enum class EMemberKind : uint8_t
    {
        Value,
        Bool,
        Struct,
        StructArray,
    };

    using FOwnerGetter = UStruct* (*)();

    // How many bytes a member type grows by on builds with UE 4.18's soft object paths (ObjectLayout's bSoftObjectPaths):
    // FSoftObjectPath puts an FName before the path string, 8 bytes on top of 4.16's FStringAssetReference.
    template <typename T>
    inline constexpr size_t SoftPathGrowth = 0;

    class FTypeInfo
    {
    public:
        // InFormerName: the name older builds give the type, for a type Epic renamed (nullptr when it never was).
        // InFormerPackage: the package older builds have it in, for a type Epic moved to another module (nullptr when
        // it never moved).
        FTypeInfo(const wchar_t* InPackage, const wchar_t* InNativeName, ETypeKind InKind, const wchar_t* InFormerName = nullptr, const wchar_t* InFormerPackage = nullptr);

        UStruct* Get();
        UClass* GetClass();
        UScriptStruct* GetScriptStruct();
        const wchar_t* GetNativeName() const { return NativeName; }
        const wchar_t* GetPackage() const { return Package; }

    private:
        const wchar_t* Package;
        const wchar_t* NativeName;
        ETypeKind Kind;
        const wchar_t* FormerName;
        const wchar_t* FormerPackage;
        UStruct* Struct = nullptr;
    };

    class FMemberInfo
    {
    public:
        // InFormerName: the name older builds reflect the member by, for a member Epic renamed (nullptr when it never was).
        FMemberInfo(FOwnerGetter InOwner, const wchar_t* InName, size_t InSize, EMemberKind InKind, FOwnerGetter InStruct = nullptr, size_t InSoftPathGrowth = 0, const wchar_t* InFormerName = nullptr);

        int32_t GetOffsetChecked();
        // Whether the build reflects this member, for members a build may not have (no error once checked).
        bool IsAvailable();
        uint8_t GetFieldMask() const { return FieldMask; }
        uint8_t GetByteMask() const { return ByteMask; }
        bool Resolve();
        const wchar_t* GetName() const { return Name; }

    private:
        friend bool ResolveAll();

        FOwnerGetter Owner;
        const wchar_t* Name;
        const wchar_t* FormerName;
        size_t Size;
        EMemberKind Kind;
        FOwnerGetter StructType;
        size_t SoftPathGrowth;
        int32_t Offset = UnresolvedOffset;
        uint8_t FieldMask = 0;
        uint8_t ByteMask = 0;
    };

    class FFunctionInfo
    {
    public:
        FFunctionInfo(FOwnerGetter InOwner, const wchar_t* InName);

        UFunction* Get();
        // The function, or null when the build doesn't reflect it (no error), for functions a build may not have.
        UFunction* Find();

    private:
        friend bool ResolveAll();

        FOwnerGetter Owner;
        const wchar_t* Name;
        UFunction* Function = nullptr;
    };

    class FEnumInfo
    {
    public:
        FEnumInfo(const wchar_t* InPackage, const wchar_t* InName, const wchar_t* InFormerPackage = nullptr);

        UEnum* Get();
        uint8_t FindValue(const wchar_t* EnumeratorName);
        // UEnum::GetNameStringByValue's answer: empty until the enum is found, so an early call allocates nothing.
        FString GetValueName(uint8_t Value);
        const wchar_t* GetName() const { return Name; }
        const wchar_t* GetPackage() const { return Package; }

    private:
        const wchar_t* Package;
        const wchar_t* Name;
        const wchar_t* FormerPackage;
        UEnum* Enum = nullptr;
        bool bReportedMissing = false;
        std::vector<std::wstring> ValueNames;
    };

    using FEnumGetter = FEnumInfo& (*)();

    class FEnumValueInfo
    {
    public:
        FEnumValueInfo(FEnumGetter InOwner, const wchar_t* InName);

        uint8_t Get();
        bool Resolve();

    private:
        FEnumGetter Owner;
        const wchar_t* Name;
        uint8_t Value = InvalidEnumValue;
        bool bResolved = false;
    };

    bool ResolveAll();

    // One error line per name for a lookup made before the engine can answer it (UObjectInitialized,
    // FName::GetIsInitialized). The caller gets "not found", which nothing here keeps: the same lookup works later. A
    // caller that keeps the answer itself (static const bool) stays wrong, so the line is always a mistake to move.
    void ReportEarlyLookup(const wchar_t* Kind, const wchar_t* Name);

    template <typename T>
    T& AccessMember(const void* Object, FMemberInfo& Member)
    {
        return *reinterpret_cast<T*>(reinterpret_cast<uintptr_t>(Object) + Member.GetOffsetChecked());
    }

    // Whether a type is named as Epic's code names it: UObject, AActor, FVector.
    constexpr bool HasNativePrefix(const wchar_t* Name, ETypeKind Kind)
    {
        const bool bPrefix = Kind == ETypeKind::Class ? Name[0] == L'U' || Name[0] == L'A' : Name[0] == L'F';
        return bPrefix && ((Name[1] >= L'A' && Name[1] <= L'Z') || (Name[1] >= L'0' && Name[1] <= L'9'));
    }

    inline bool GetBoolMember(const void* Object, FMemberInfo& Member)
    {
        // The mask is only set once the member resolves: read the byte first.
        const uint8_t Byte = AccessMember<uint8_t>(Object, Member);
        return (Byte & Member.GetFieldMask()) != 0;
    }

    inline void SetBoolMember(void* Object, FMemberInfo& Member, bool bValue)
    {
        uint8_t& Byte = AccessMember<uint8_t>(Object, Member);
        Byte = static_cast<uint8_t>((Byte & ~Member.GetFieldMask()) | (bValue ? Member.GetByteMask() : 0));
    }
}

// The lookup drops a name's first letter, so a name written without its prefix would only never be found.
#define CheckNativeName(Kind, Name) \
    static_assert(Reflection::HasNativePrefix(TEXT(#Name), Reflection::ETypeKind::Kind), #Name " is written without its prefix (U or A for a class, F for a struct)");

#define DefineUnrealClass(ClassName, Package) \
private: \
    CheckNativeName(Class, ClassName) \
    static inline Reflection::FTypeInfo TypeInfo_##ClassName{ TEXT(#Package), TEXT(#ClassName), Reflection::ETypeKind::Class }; \
public: \
    static UClass* StaticClass() { return TypeInfo_##ClassName.GetClass(); } \
    static UStruct* StaticReflectionOwner() { return TypeInfo_##ClassName.Get(); }

// A class Epic renamed: ClassName is its current name (as 21.40 has it), FormerName the one older builds reflect it by.
#define DefineRenamedUnrealClass(ClassName, FormerName, Package) \
private: \
    CheckNativeName(Class, ClassName) \
    CheckNativeName(Class, FormerName) \
    static inline Reflection::FTypeInfo TypeInfo_##ClassName{ TEXT(#Package), TEXT(#ClassName), Reflection::ETypeKind::Class, TEXT(#FormerName) }; \
public: \
    static UClass* StaticClass() { return TypeInfo_##ClassName.GetClass(); } \
    static UStruct* StaticReflectionOwner() { return TypeInfo_##ClassName.Get(); }

// A class Epic moved to another module: Package is the one it is in from then on, FormerPackage the one older builds
// reflect it in (UE 4.20's NavigationSystem module, which Fortnite takes from 4.2, has the navigation classes Engine had).
#define DefineMovedUnrealClass(ClassName, Package, FormerPackage) \
private: \
    CheckNativeName(Class, ClassName) \
    static inline Reflection::FTypeInfo TypeInfo_##ClassName{ TEXT(#Package), TEXT(#ClassName), Reflection::ETypeKind::Class, nullptr, TEXT(#FormerPackage) }; \
public: \
    static UClass* StaticClass() { return TypeInfo_##ClassName.GetClass(); } \
    static UStruct* StaticReflectionOwner() { return TypeInfo_##ClassName.Get(); }

// A class Epic both moved to another module and renamed: ClassName is the name the builds before the move reflect it
// by, in FormerPackage, and NewName the one it has in Package from then on (UNavigationSystem, UNavigationSystemV1 from
// 4.2).
#define DefineMovedRenamedUnrealClass(ClassName, FormerPackage, NewName, Package) \
private: \
    CheckNativeName(Class, ClassName) \
    CheckNativeName(Class, NewName) \
    static inline Reflection::FTypeInfo TypeInfo_##ClassName{ TEXT(#Package), TEXT(#NewName), Reflection::ETypeKind::Class, TEXT(#ClassName), TEXT(#FormerPackage) }; \
public: \
    static UClass* StaticClass() { return TypeInfo_##ClassName.GetClass(); } \
    static UStruct* StaticReflectionOwner() { return TypeInfo_##ClassName.Get(); }

#define DefineUnrealStruct(StructName, Package) \
private: \
    CheckNativeName(ScriptStruct, StructName) \
    static inline Reflection::FTypeInfo TypeInfo_##StructName{ TEXT(#Package), TEXT(#StructName), Reflection::ETypeKind::ScriptStruct }; \
public: \
    static UScriptStruct* StaticStruct() { return TypeInfo_##StructName.GetScriptStruct(); } \
    static UStruct* StaticReflectionOwner() { return TypeInfo_##StructName.Get(); }

// A struct Epic moved to another module, as DefineMovedUnrealClass.
#define DefineMovedUnrealStruct(StructName, Package, FormerPackage) \
private: \
    CheckNativeName(ScriptStruct, StructName) \
    static inline Reflection::FTypeInfo TypeInfo_##StructName{ TEXT(#Package), TEXT(#StructName), Reflection::ETypeKind::ScriptStruct, nullptr, TEXT(#FormerPackage) }; \
public: \
    static UScriptStruct* StaticStruct() { return TypeInfo_##StructName.GetScriptStruct(); } \
    static UStruct* StaticReflectionOwner() { return TypeInfo_##StructName.Get(); }

// A struct Epic renamed: StructName is its current name (as 21.40 has it), FormerName the one older builds reflect it by.
#define DefineRenamedUnrealStruct(StructName, FormerName, Package) \
private: \
    CheckNativeName(ScriptStruct, StructName) \
    CheckNativeName(ScriptStruct, FormerName) \
    static inline Reflection::FTypeInfo TypeInfo_##StructName{ TEXT(#Package), TEXT(#StructName), Reflection::ETypeKind::ScriptStruct, TEXT(#FormerName) }; \
public: \
    static UScriptStruct* StaticStruct() { return TypeInfo_##StructName.GetScriptStruct(); } \
    static UStruct* StaticReflectionOwner() { return TypeInfo_##StructName.Get(); }

#define DefineUProperty(Type, Name) \
private: \
    static inline Reflection::FMemberInfo Member_##Name{ &StaticReflectionOwner, TEXT(#Name), sizeof(Type), Reflection::EMemberKind::Value, nullptr, Reflection::SoftPathGrowth<Type> }; \
public: \
    Type& GetMember_##Name() const { return Reflection::AccessMember<Type>(this, Member_##Name); } \
    void SetMember_##Name(Type const& Value) { GetMember_##Name() = Value; } \
    __declspec(property(get = GetMember_##Name, put = SetMember_##Name)) Type Name;

// A member Epic renamed: Name is its current name (as 21.40 has it), FormerName the one older builds reflect it by.
#define DefineRenamedUProperty(Type, Name, FormerName) \
private: \
    static inline Reflection::FMemberInfo Member_##Name{ &StaticReflectionOwner, TEXT(#Name), sizeof(Type), Reflection::EMemberKind::Value, nullptr, Reflection::SoftPathGrowth<Type>, TEXT(#FormerName) }; \
public: \
    Type& GetMember_##Name() const { return Reflection::AccessMember<Type>(this, Member_##Name); } \
    void SetMember_##Name(Type const& Value) { GetMember_##Name() = Value; } \
    __declspec(property(get = GetMember_##Name, put = SetMember_##Name)) Type Name;

// A member Epic narrowed (AFortPlayerState::WorldPlayerId, an int32 in 12.00 and an int16 in 12.60 and 21.40): Type is
// the width older builds reflect, NarrowedType the later one. Reads widen and writes narrow; a build with neither
// width fails as DefineUProperty does.
#define DefineNarrowedUProperty(Type, NarrowedType, Name) \
private: \
    static inline Reflection::FMemberInfo Member_##Name{ &StaticReflectionOwner, TEXT(#Name), sizeof(Type), Reflection::EMemberKind::Value }; \
    static inline Reflection::FMemberInfo Member_##Name##Narrowed{ &StaticReflectionOwner, TEXT(#Name), sizeof(NarrowedType), Reflection::EMemberKind::Value }; \
    static bool IsNarrowed_##Name() { return !Member_##Name.IsAvailable() && Member_##Name##Narrowed.IsAvailable(); } \
public: \
    Type GetMember_##Name() const { return IsNarrowed_##Name() ? static_cast<Type>(Reflection::AccessMember<NarrowedType>(this, Member_##Name##Narrowed)) : Reflection::AccessMember<Type>(this, Member_##Name); } \
    void SetMember_##Name(Type const& Value) { if (IsNarrowed_##Name()) { Reflection::AccessMember<NarrowedType>(this, Member_##Name##Narrowed) = static_cast<NarrowedType>(Value); } else { Reflection::AccessMember<Type>(this, Member_##Name) = Value; } } \
    __declspec(property(get = GetMember_##Name, put = SetMember_##Name)) Type Name;

// A member only some builds reflect (AFortPlayerController::QuickBars, which 7.40 drops): where the build has none it
// reads as Type{} and a write to it is dropped, so code that already handles the empty value needs no gate of its own.
#define DefineOptionalUProperty(Type, Name) \
private: \
    static inline Reflection::FMemberInfo Member_##Name{ &StaticReflectionOwner, TEXT(#Name), sizeof(Type), Reflection::EMemberKind::Value, nullptr, Reflection::SoftPathGrowth<Type> }; \
public: \
    Type GetMember_##Name() const { return Member_##Name.IsAvailable() ? Reflection::AccessMember<Type>(this, Member_##Name) : std::type_identity_t<Type>{}; } \
    void SetMember_##Name(Type const& Value) { if (Member_##Name.IsAvailable()) { Reflection::AccessMember<Type>(this, Member_##Name) = Value; } } \
    __declspec(property(get = GetMember_##Name, put = SetMember_##Name)) Type Name;

#define DefineUStructProperty(Type, Name) \
private: \
    static inline Reflection::FMemberInfo Member_##Name{ &StaticReflectionOwner, TEXT(#Name), 0, Reflection::EMemberKind::Struct, &Type::StaticReflectionOwner }; \
public: \
    Type& GetMember_##Name() const { return Reflection::AccessMember<Type>(this, Member_##Name); } \
    __declspec(property(get = GetMember_##Name)) Type Name;

// A struct member Epic renamed: Name as 21.40 has it, FormerName the one older builds reflect it by.
#define DefineRenamedUStructProperty(Type, Name, FormerName) \
private: \
    static inline Reflection::FMemberInfo Member_##Name{ &StaticReflectionOwner, TEXT(#Name), 0, Reflection::EMemberKind::Struct, &Type::StaticReflectionOwner, 0, TEXT(#FormerName) }; \
public: \
    Type& GetMember_##Name() const { return Reflection::AccessMember<Type>(this, Member_##Name); } \
    __declspec(property(get = GetMember_##Name)) Type Name;

#define DefineUStructArrayProperty(Type, Name) \
private: \
    static inline Reflection::FMemberInfo Member_##Name{ &StaticReflectionOwner, TEXT(#Name), 0, Reflection::EMemberKind::StructArray, &Type::StaticReflectionOwner }; \
public: \
    TStructArray<Type>& GetMember_##Name() const { return Reflection::AccessMember<TStructArray<Type>>(this, Member_##Name); } \
    __declspec(property(get = GetMember_##Name)) TStructArray<Type> Name;

#define DefineBitfieldUProperty(Name) \
private: \
    static inline Reflection::FMemberInfo Member_##Name{ &StaticReflectionOwner, TEXT(#Name), sizeof(uint8_t), Reflection::EMemberKind::Bool }; \
public: \
    bool GetMember_##Name() const { return Reflection::GetBoolMember(this, Member_##Name); } \
    void SetMember_##Name(bool bValue) { Reflection::SetBoolMember(this, Member_##Name, bValue); } \
    __declspec(property(get = GetMember_##Name, put = SetMember_##Name)) bool Name;

#define DefineUFunction(Name) \
private: \
    static inline Reflection::FFunctionInfo Function_##Name{ &StaticReflectionOwner, TEXT(#Name) }; \
public: \
    static UFunction* StaticFunction_##Name() { return Function_##Name.Get(); }     static UFunction* FindStaticFunction_##Name() { return Function_##Name.Find(); }

#define DefineUnrealEnum(EnumName, Package) private:     static inline Reflection::FEnumInfo EnumInfo_##EnumName{ TEXT(#Package), TEXT(#EnumName) }; public:     using FEnumType = EnumName;     uint8_t Value;     static UEnum* StaticEnum() { return EnumInfo_##EnumName.Get(); }     static Reflection::FEnumInfo& StaticEnumInfo() { return EnumInfo_##EnumName; }     constexpr operator uint8_t() const { return Value; }     FString ToString() const { return EnumInfo_##EnumName.GetValueName(Value); }

// An enum Epic moved to another module, as DefineMovedUnrealClass.
#define DefineMovedUnrealEnum(EnumName, Package, FormerPackage) private:     static inline Reflection::FEnumInfo EnumInfo_##EnumName{ TEXT(#Package), TEXT(#EnumName), TEXT(#FormerPackage) }; public:     using FEnumType = EnumName;     uint8_t Value;     static UEnum* StaticEnum() { return EnumInfo_##EnumName.Get(); }     static Reflection::FEnumInfo& StaticEnumInfo() { return EnumInfo_##EnumName; }     constexpr operator uint8_t() const { return Value; }     FString ToString() const { return EnumInfo_##EnumName.GetValueName(Value); }

#define DefineUEnumValue(Name) private:     static inline Reflection::FEnumValueInfo EnumValue_##Name{ &StaticEnumInfo, TEXT(#Name) }; public:     static FEnumType Get##Name() { return FEnumType{ EnumValue_##Name.Get() }; }
