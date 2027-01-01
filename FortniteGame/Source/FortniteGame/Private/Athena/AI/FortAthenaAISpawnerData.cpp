#include "pch.h"
#include "Athena/AI/FortAthenaAISpawnerData.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

UObject* UFortAthenaAISpawnerDataComponentList::OverrideComponentClass(UClass* NewComponentSubClass)
{
    UFunction* const Function = StaticClass() && NewComponentSubClass ? FindStaticFunction_OverrideComponentClass() : nullptr;
    Reflection::FParams Params(Function);
    return Function && Params.Set(L"NewComponentSubClass", NewComponentSubClass) && Params.Call(this) ? Params.Take<UObject*>(L"ReturnValue") : nullptr;
}

UObject* UFortAthenaAISpawnerData::CreateComponentListFromClass(UClass* AISpawnerDataClass, UObject* OuterObject)
{
    UFunction* const Function = StaticClass() && AISpawnerDataClass && OuterObject ? FindStaticFunction_CreateComponentListFromClass() : nullptr;
    Reflection::FParams Params(Function);
    return Function && Params.Set(L"AISpawnerDataClass", AISpawnerDataClass) && Params.Set(L"OuterObject", OuterObject)
        && Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<UObject*>(L"ReturnValue") : nullptr;
}

static UClass* ReadClassDefault(const UClass* Class, const wchar_t* PropertyName)
{
    UObject* const Default = Class ? const_cast<UClass*>(Class)->GetDefaultObject() : nullptr;
    const UProperty* const Property = Default ? Class->FindPropertyByName(FName(PropertyName, FNAME_Find)) : nullptr;
    return Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UClassProperty) ? *Property->ContainerPtrToValuePtr<UClass*>(Default) : nullptr;
}

UClass* UFortAthenaAISpawnerData::GetComponentClass(const UClass* AISpawnerDataClass, const wchar_t* ComponentName)
{
    return ReadClassDefault(AISpawnerDataClass, ComponentName);
}

UClass* UFortAthenaAISpawnerData::GetPawnClass(const UClass* AISpawnerDataClass)
{
    return ReadClassDefault(GetComponentClass(AISpawnerDataClass, L"SpawnParamsComponent"), L"PawnClass");
}

bool UFortAthenaAISpawnerData::IsBoss(const UClass* AISpawnerDataClass)
{
    if (!AISpawnerDataClass || !HasDescriptorTag())
    {
        return false;
    }
    // From 15.00 the tag says so (16.00: AISpawnerData.Type.Boss.Inner), and before 14.00 the pawn or the data's name
    // (12.00's BP_MangPlayerPawn_Boss_*; BeefBoss is a skin's name).
    const UFortAthenaAISpawnerData* const Default = static_cast<const UFortAthenaAISpawnerData*>(const_cast<UClass*>(AISpawnerDataClass)->GetDefaultObject());
    const FGameplayTagContainer& Tags = Default->DescriptorTag;
    bool bGasket = false;
    for (const FGameplayTag& Tag : Tags.GameplayTags)
    {
        const FString Name = Tag.TagName.ToString();
        if ((Name + TEXT(".")).Contains(TEXT(".Boss."), ESearchCase::IgnoreCase))
        {
            return true;
        }
        bGasket |= Name.Contains(TEXT(".Type.Gasket."), ESearchCase::IgnoreCase) && !Name.EndsWith(TEXT(".Generic"), ESearchCase::IgnoreCase);
    }
    const UClass* const PawnClass = GetPawnClass(AISpawnerDataClass);
    if (AISpawnerDataClass->GetName().Contains(TEXT("_Boss"), ESearchCase::IgnoreCase) || (PawnClass && PawnClass->GetName().Contains(TEXT("_Boss"), ESearchCase::IgnoreCase)))
    {
        return true;
    }
    // 14.x has no mark but the codename's "Alpha" (Doctor Doom, Iron Man, Shadow Midas) and a LODComponent of its own, where the
    // henchmen keep the base's (the same but Shadow Midas, and Wolverine).
    return bGasket && (AISpawnerDataClass->GetName().Contains(TEXT("Alpha"), ESearchCase::CaseSensitive)
        || GetComponentClass(AISpawnerDataClass, L"LODComponent") != GetComponentClass(static_cast<const UClass*>(AISpawnerDataClass->GetSuperStruct()), L"LODComponent"));
}
