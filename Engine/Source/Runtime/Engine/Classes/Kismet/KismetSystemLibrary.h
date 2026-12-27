#pragma once

#include "Containers/Array.h"
#include "Math/Vector.h"
#include "UObject/Object.h"
#include "UObject/PrimaryAssetId.h"

class AActor;
class USceneComponent;

// Epic's FLatentActionInfo (Engine/LatentActionManager.h): where a latent action resumes once it is done. The world's
// latent action manager calls CallbackTarget's ExecutionFunction with Linkage as its one int32 parameter (as a Blueprint's
// ExecuteUbergraph is called with its entry point); a Linkage of -1 (INDEX_NONE) resumes nothing.
struct FLatentActionInfo
{
    int32_t Linkage = -1;
    int32_t UUID = 0;
    FName ExecutionFunction;
    UObject* CallbackTarget = nullptr;
};
static_assert(sizeof(FLatentActionInfo) == 0x18);

class UKismetSystemLibrary : public UObject
{
    DefineUnrealClass(UKismetSystemLibrary, Engine)
    DefineUFunction(GetComponentBounds)
    DefineUFunction(LineTraceSingle)
    DefineUFunction(LineTraceSingleByProfile)
    DefineUFunction(K2_SetTimer)
    DefineUFunction(K2_ClearTimer)
    DefineUFunction(K2_SetTimerDelegate)
    DefineUFunction(K2_PauseTimerHandle)
    DefineUFunction(DoesImplementInterface)
    DefineUFunction(LoadAsset)
    DefineUFunction(CapsuleOverlapActors)
    DefineUFunction(SphereOverlapActors)
    DefineUFunction(BoxOverlapActors)
    DefineUFunction(GetSoftObjectReferenceFromPrimaryAssetId)
    DefineUFunction(GetPrimaryAssetIdFromObject)

public:
    // The actors of ActorClassFilter (any when null) with a component of one of ObjectTypes (EObjectTypeQuery values:
    // the collision profile's object type channels, in its order) inside an upright capsule, but those in
    // ActorsToIgnore: the world's overlap query (UWorld::OverlapMultiByObjectType) with the capsule's shape. Empty when
    // nothing is there or the build has no such function.
    static TArray<AActor*> CapsuleOverlapActors(UObject* WorldContextObject, const FVector& CapsulePos, float Radius, float HalfHeight, const TArray<uint8_t>& ObjectTypes, UClass* ActorClassFilter, const TArray<AActor*>& ActorsToIgnore);
    // The same in a sphere.
    static TArray<AActor*> SphereOverlapActors(UObject* WorldContextObject, const FVector& SpherePos, float SphereRadius, const TArray<uint8_t>& ObjectTypes, UClass* ActorClassFilter, const TArray<AActor*>& ActorsToIgnore);
    // The same in an axis aligned box (BoxExtent: half its size).
    static TArray<AActor*> BoxOverlapActors(UObject* WorldContextObject, const FVector& BoxPos, const FVector& BoxExtent, const TArray<uint8_t>& ObjectTypes, UClass* ActorClassFilter, const TArray<AActor*>& ActorsToIgnore);
    // The Blueprint "Async Load Asset" (UKismetSystemLibrary::LoadAsset, 3.0's to 6.21's): AssetPath ("/Game/Package.Asset")
    // loads on the asset manager's FStreamableManager (RequestAsyncLoad, off the game thread, its objects' post-load spread
    // over frames), and once it has (or failed to), the world's latent action manager resumes LatentInfo. False where the
    // build has no such function, or it couldn't be called.
    static bool HasLoadAsset() { return FindStaticFunction_LoadAsset() != nullptr; }
    static bool LoadAsset(UObject* WorldContextObject, const FString& AssetPath, const FLatentActionInfo& LatentInfo);
    // TestObject's class implements Interface, natively or in a blueprint (UClass::ImplementsInterface).
    static bool DoesImplementInterface(UObject* TestObject, UClass* Interface);
    static void GetComponentBounds(const USceneComponent* Component, FVector& Origin, FVector& BoxExtent, float& SphereRadius);
    // The first blocking hit's impact point from Start to End on a trace channel (ETraceTypeQuery: 0 is Visibility), no
    // actors ignored but ActorsToIgnore, and the world context object when bIgnoreSelf. False when nothing blocks.
    static bool LineTraceSingle(UObject* WorldContextObject, const FVector& Start, const FVector& End, uint8_t TraceChannel, bool bTraceComplex, bool bIgnoreSelf, FVector& OutImpactPoint, const TArray<AActor*>& ActorsToIgnore = {});
    // The same, with the hit's actor and component (FHitResult's weak Actor and Component; null when the hit has none),
    // and its ImpactNormal when OutImpactNormal is given.
    static bool LineTraceSingle(UObject* WorldContextObject, const FVector& Start, const FVector& End, uint8_t TraceChannel, bool bTraceComplex, bool bIgnoreSelf, FVector& OutImpactPoint, UObject*& OutActor, UObject*& OutComponent, FVector* OutImpactNormal = nullptr, const TArray<AActor*>& ActorsToIgnore = {});
    // The first hit's impact point from Start to End of what blocks a collision profile. False when nothing does, and where
    // the build has no such function.
    static bool LineTraceSingleByProfile(UObject* WorldContextObject, const FVector& Start, const FVector& End, FName ProfileName, bool bTraceComplex, FVector& OutImpactPoint);
    // Runs Object's UFunction FunctionName (no parameters) every Time seconds when bLooping, else once after Time, on
    // Object's world's timer manager. K2_ClearTimer clears the timers set for it so.
    static bool K2_SetTimer(UObject* Object, const wchar_t* FunctionName, float Time, bool bLooping);
    static void K2_ClearTimer(UObject* Object, const wchar_t* FunctionName);
    // The object path ("/Game/Package.Asset") the asset manager has for a primary asset, empty when it has none or the
    // build has no such function (UE 4.17 on; the result's soft path read in 4.19's layout).
    static FString GetSoftObjectReferenceFromPrimaryAssetId(const FPrimaryAssetId& PrimaryAssetId);
    // Object's own id (UObject::GetPrimaryAssetId), none for null or where the build has no such function.
    static FPrimaryAssetId GetPrimaryAssetIdFromObject(UObject* Object);
};
