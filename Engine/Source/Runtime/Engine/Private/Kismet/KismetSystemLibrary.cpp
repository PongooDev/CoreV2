#include "pch.h"
#include "Kismet/KismetSystemLibrary.h"
#include "ObjectLayout.h"
#include "ReflectionParams.h"
#include "UObject/AssetPtr.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

#include <cstring>

void UKismetSystemLibrary::GetComponentBounds(const USceneComponent* Component, FVector& Origin, FVector& BoxExtent, float& SphereRadius)
{
    Reflection::FParams Params(StaticFunction_GetComponentBounds());
    Params.Set(L"Component", Component);
    Origin = FVector();
    BoxExtent = FVector();
    SphereRadius = 0.0f;
    if (Component && Params.Call(StaticClass()->GetDefaultObject()))
    {
        Origin = Params.Take<FVector>(L"Origin");
        BoxExtent = Params.Take<FVector>(L"BoxExtent");
        SphereRadius = Params.Take<float>(L"SphereRadius");
    }
}

FString UKismetSystemLibrary::GetSoftObjectReferenceFromPrimaryAssetId(const FPrimaryAssetId& PrimaryAssetId)
{
    UFunction* Function = FindStaticFunction_GetSoftObjectReferenceFromPrimaryAssetId();
    if (!Function || !ObjectLayout::Current.bSoftObjectPaths || !PrimaryAssetId.IsValid())
    {
        return FString();
    }
    Reflection::FParams Params(Function, true);
    const FSoftObjectPtr* Result = Params.Set(L"PrimaryAssetId", PrimaryAssetId) && Params.Call(StaticClass()->GetDefaultObject())
        ? static_cast<const FSoftObjectPtr*>(Params.GetAddress(L"ReturnValue")) : nullptr;
    return Result && !Result->ObjectID.AssetPathName.IsNone() ? Result->ObjectID.AssetPathName.ToString() : FString();
}

FPrimaryAssetId UKismetSystemLibrary::GetPrimaryAssetIdFromObject(UObject* Object)
{
    UFunction* Function = Object ? FindStaticFunction_GetPrimaryAssetIdFromObject() : nullptr;
    Reflection::FParams Params(Function);
    return Function && Params.Set(L"Object", Object) && Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<FPrimaryAssetId>(L"ReturnValue") : FPrimaryAssetId();
}

bool UKismetSystemLibrary::DoesImplementInterface(UObject* TestObject, UClass* Interface)
{
    Reflection::FParams Params(StaticFunction_DoesImplementInterface());
    return TestObject && Interface && Params.Set(L"TestObject", TestObject) && Params.Set(L"Interface", Interface)
        && Params.Call(StaticClass()->GetDefaultObject()) && Params.Take<bool>(L"ReturnValue");
}

bool UKismetSystemLibrary::LineTraceSingle(UObject* WorldContextObject, const FVector& Start, const FVector& End, uint8_t TraceChannel, bool bTraceComplex, bool bIgnoreSelf, FVector& OutImpactPoint, const TArray<AActor*>& ActorsToIgnore)
{
    UObject* Actor = nullptr;
    UObject* Component = nullptr;
    return LineTraceSingle(WorldContextObject, Start, End, TraceChannel, bTraceComplex, bIgnoreSelf, OutImpactPoint, Actor, Component, nullptr, ActorsToIgnore);
}

bool UKismetSystemLibrary::LineTraceSingle(UObject* WorldContextObject, const FVector& Start, const FVector& End, uint8_t TraceChannel, bool bTraceComplex, bool bIgnoreSelf, FVector& OutImpactPoint, UObject*& OutActor, UObject*& OutComponent, FVector* OutImpactNormal, const TArray<AActor*>& ActorsToIgnore)
{
    OutActor = nullptr;
    OutComponent = nullptr;
    // OutHit is an FHitResult, read through its own reflection (ImpactPoint is an FVector_NetQuantize, an FVector).
    UFunction* Function = StaticFunction_LineTraceSingle();
    const UStructProperty* OutHitProperty = Function ? static_cast<const UStructProperty*>(Function->FindPropertyByName(FName(L"OutHit", FNAME_Find))) : nullptr;
    UScriptStruct* HitStruct = OutHitProperty ? OutHitProperty->Struct : nullptr;
    const UProperty* ImpactPointProperty = HitStruct ? HitStruct->FindPropertyByName(FName(L"ImpactPoint", FNAME_Find)) : nullptr;
    if (!WorldContextObject || !ImpactPointProperty || ImpactPointProperty->ElementSize != sizeof(FVector))
    {
        return false;
    }

    Reflection::FParams Params(Function, true);
    Params.Set(L"WorldContextObject", WorldContextObject);
    Params.Set(L"Start", Start);
    Params.Set(L"End", End);
    Params.Set(L"TraceChannel", TraceChannel);
    Params.Set(L"bTraceComplex", bTraceComplex);
    Params.Set(L"bIgnoreSelf", bIgnoreSelf);
    if (ActorsToIgnore.Num() > 0)
    {
        Params.Set(L"ActorsToIgnore", ActorsToIgnore);
    }
    TArray<uint8_t> Hit;
    Hit.AddZeroed(OutHitProperty->ElementSize);
    if (!Params.Call(StaticClass()->GetDefaultObject()) || !Params.Take<bool>(L"ReturnValue") || !Params.Relocate(L"OutHit", Hit.GetData(), static_cast<size_t>(Hit.Num())))
    {
        return false;
    }
    OutImpactPoint = *reinterpret_cast<const FVector*>(Hit.GetData() + ImpactPointProperty->GetOffset_ForInternal());
    if (OutImpactNormal)
    {
        // ImpactNormal is an FVector_NetQuantizeNormal, an FVector.
        const UProperty* ImpactNormalProperty = HitStruct->FindPropertyByName(FName(L"ImpactNormal", FNAME_Find));
        *OutImpactNormal = ImpactNormalProperty && ImpactNormalProperty->ElementSize == sizeof(FVector)
            ? *reinterpret_cast<const FVector*>(Hit.GetData() + ImpactNormalProperty->GetOffset_ForInternal()) : FVector(0.0f, 0.0f, 1.0f);
    }
    // Actor and Component are weak pointers (8 bytes), not always 8-aligned in the hit (Actor is at 0x64 in 4.16).
    const auto ReadWeak = [&Hit, HitStruct](const wchar_t* Name) -> UObject*
    {
        const UProperty* Property = HitStruct->FindPropertyByName(FName(Name, FNAME_Find));
        if (!Property || Property->ElementSize != sizeof(FWeakObjectPtr))
        {
            return nullptr;
        }
        FWeakObjectPtr Weak;
        FMemory::Memcpy(&Weak, Hit.GetData() + Property->GetOffset_ForInternal(), sizeof(Weak));
        return Weak.Get();
    };
    OutActor = ReadWeak(L"Actor");
    OutComponent = ReadWeak(L"Component");
    return true;
}

bool UKismetSystemLibrary::LineTraceSingleByProfile(UObject* WorldContextObject, const FVector& Start, const FVector& End, FName ProfileName, bool bTraceComplex, FVector& OutImpactPoint)
{
    UFunction* const Function = FindStaticFunction_LineTraceSingleByProfile();
    const UStructProperty* const OutHitProperty = Function ? static_cast<const UStructProperty*>(Function->FindPropertyByName(FName(L"OutHit", FNAME_Find))) : nullptr;
    const UProperty* const ImpactPointProperty = OutHitProperty && OutHitProperty->Struct ? OutHitProperty->Struct->FindPropertyByName(FName(L"ImpactPoint", FNAME_Find)) : nullptr;
    if (!WorldContextObject || !ImpactPointProperty || ImpactPointProperty->ElementSize != sizeof(FVector))
    {
        return false;
    }
    Reflection::FParams Params(Function, true);
    Params.Set(L"WorldContextObject", WorldContextObject);
    Params.Set(L"Start", Start);
    Params.Set(L"End", End);
    Params.Set(L"ProfileName", ProfileName);
    Params.Set(L"bTraceComplex", bTraceComplex);
    TArray<uint8_t> Hit;
    Hit.AddZeroed(OutHitProperty->ElementSize);
    if (!Params.Call(StaticClass()->GetDefaultObject()) || !Params.Take<bool>(L"ReturnValue") || !Params.Relocate(L"OutHit", Hit.GetData(), static_cast<size_t>(Hit.Num())))
    {
        return false;
    }
    OutImpactPoint = *reinterpret_cast<const FVector*>(Hit.GetData() + ImpactPointProperty->GetOffset_ForInternal());
    return true;
}

TArray<AActor*> UKismetSystemLibrary::CapsuleOverlapActors(UObject* WorldContextObject, const FVector& CapsulePos, float Radius, float HalfHeight, const TArray<uint8_t>& ObjectTypes, UClass* ActorClassFilter, const TArray<AActor*>& ActorsToIgnore)
{
    // ObjectTypes is a TArray<TEnumAsByte<EObjectTypeQuery>>, a byte each.
    UFunction* Function = FindStaticFunction_CapsuleOverlapActors();
    Reflection::FParams Params(Function, true);
    if (!Function || !WorldContextObject || !Params.Set(L"WorldContextObject", WorldContextObject) || !Params.Set(L"CapsulePos", CapsulePos) || !Params.Set(L"Radius", Radius)
        || !Params.Set(L"HalfHeight", HalfHeight) || !Params.Set(L"ObjectTypes", ObjectTypes) || !Params.Set(L"ActorClassFilter", ActorClassFilter)
        || !Params.Set(L"ActorsToIgnore", ActorsToIgnore) || !Params.Call(StaticClass()->GetDefaultObject()))
    {
        return TArray<AActor*>();
    }
    return Params.Take<TArray<AActor*>>(L"OutActors");
}

TArray<AActor*> UKismetSystemLibrary::SphereOverlapActors(UObject* WorldContextObject, const FVector& SpherePos, float SphereRadius, const TArray<uint8_t>& ObjectTypes, UClass* ActorClassFilter, const TArray<AActor*>& ActorsToIgnore)
{
    UFunction* Function = FindStaticFunction_SphereOverlapActors();
    Reflection::FParams Params(Function, true);
    if (!Function || !WorldContextObject || !Params.Set(L"WorldContextObject", WorldContextObject) || !Params.Set(L"SpherePos", SpherePos) || !Params.Set(L"SphereRadius", SphereRadius)
        || !Params.Set(L"ObjectTypes", ObjectTypes) || !Params.Set(L"ActorClassFilter", ActorClassFilter) || !Params.Set(L"ActorsToIgnore", ActorsToIgnore) || !Params.Call(StaticClass()->GetDefaultObject()))
    {
        return TArray<AActor*>();
    }
    return Params.Take<TArray<AActor*>>(L"OutActors");
}

TArray<AActor*> UKismetSystemLibrary::BoxOverlapActors(UObject* WorldContextObject, const FVector& BoxPos, const FVector& BoxExtent, const TArray<uint8_t>& ObjectTypes, UClass* ActorClassFilter, const TArray<AActor*>& ActorsToIgnore)
{
    UFunction* Function = FindStaticFunction_BoxOverlapActors();
    Reflection::FParams Params(Function, true);
    if (!Function || !WorldContextObject || !Params.Set(L"WorldContextObject", WorldContextObject) || !Params.Set(L"BoxPos", BoxPos) || !Params.Set(L"BoxExtent", BoxExtent)
        || !Params.Set(L"ObjectTypes", ObjectTypes) || !Params.Set(L"ActorClassFilter", ActorClassFilter) || !Params.Set(L"ActorsToIgnore", ActorsToIgnore) || !Params.Call(StaticClass()->GetDefaultObject()))
    {
        return TArray<AActor*>();
    }
    return Params.Take<TArray<AActor*>>(L"OutActors");
}

bool UKismetSystemLibrary::K2_SetTimer(UObject* Object, const wchar_t* FunctionName, float Time, bool bLooping)
{
    UFunction* Function = FindStaticFunction_K2_SetTimer();
    Reflection::FParams Params(Function, true);
    if (!Function || !Object || !Params.Set(L"Object", Object) || !Params.Set(L"FunctionName", FString(FunctionName)) || !Params.Set(L"Time", Time) || !Params.Set(L"bLooping", bLooping))
    {
        return false;
    }
    return Params.Call(StaticClass()->GetDefaultObject());
}

bool UKismetSystemLibrary::LoadAsset(UObject* WorldContextObject, const FString& AssetPath, const FLatentActionInfo& LatentInfo)
{
    // KismetSystemLibrary.cpp's LoadAsset: a FLoadAssetActionBase (its constructor's RequestAsyncLoad) added to the world's
    // latent action manager under LatentInfo's CallbackTarget and UUID; each frame's ProcessLatentActions asks its handle
    // whether the load is done, then runs OnLoaded (the OnLoaded delegate, left unbound here) and resumes LatentInfo.
    UFunction* Function = FindStaticFunction_LoadAsset();
    if (!Function || !WorldContextObject || AssetPath.Len() == 0)
    {
        return false;
    }
    Reflection::FParams Params(Function, true);
    // TSoftObjectPtr<UObject> (FSoftObjectPtr, 0x28 bytes from 1.10; TAssetPtr's 0x20 before): the path goes into its
    // FSoftObjectPath in the build's layout.
    UProperty* AssetProperty = Function->FindPropertyByName(FName(L"Asset", FNAME_Find));
    const size_t AssetSize = sizeof(TAssetPtr<UObject>) + (ObjectLayout::Current.bSoftObjectPaths ? Reflection::SoftPathGrowth<TAssetPtr<UObject>> : 0);
    TAssetPtr<UObject>* Asset = AssetProperty && static_cast<size_t>(AssetProperty->ElementSize) == AssetSize ? static_cast<TAssetPtr<UObject>*>(Params.GetAddress(L"Asset")) : nullptr;
    FLatentActionInfo* Info = Params.Get<FLatentActionInfo>(L"LatentInfo");
    if (!Asset || !Info || !Params.Set(L"WorldContextObject", WorldContextObject))
    {
        return false;
    }
    Asset->SetPath(AssetPath);
    *Info = LatentInfo;
    return Params.Call(StaticClass()->GetDefaultObject());
}

void UKismetSystemLibrary::K2_ClearTimer(UObject* Object, const wchar_t* FunctionName)
{
    UFunction* Function = FindStaticFunction_K2_ClearTimer();
    Reflection::FParams Params(Function, true);
    if (Function && Object && Params.Set(L"Object", Object) && Params.Set(L"FunctionName", FString(FunctionName)))
    {
        Params.Call(StaticClass()->GetDefaultObject());
    }
}
