#include "pch.h"
#include "Player/FortCheatManager.h"
#include "Abilities/FortAbilityKit.h"
#include "Abilities/FortAbilitySet.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Components/SceneComponent.h"
#include "Engine/ActorChannel.h"
#include "Engine/AssetManager.h"
#include "Engine/Engine.h"
#include "Engine/EngineTypes.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "FortKismetLibrary.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "GameThread.h"
#include "HAL/PlatformTime.h"
#include "Heroes/FortHero.h"
#include "Heroes/FortHeroType.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CString.h"
#include "Misc/Char.h"
#include "Misc/Optional.h"
#include "Natives.h"
#include "Pawns/FortAIPawn.h"
#include "Pawns/FortPawn.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortPlayerController.h"
#include "Player/FortPlayerControllerZone.h"
#include "Player/FortPlayerState.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "Templates/UnrealTemplate.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/ScriptInterface.h"
#include "UObject/StructOnScope.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/WeakObjectPtr.h"
#include "Weapons/FortWeapon.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortDisguise, Log, All);

// "cheat skin" ("cheat hero") and "cheat disguise" / "cheat undisguise" (#134, #136). Everything here goes through the
// game's and the engine's own functions (UFunctions through reflection, and Core's existing SetHeroType, Possess and
// ApplyHeroAbilityKitItems); nothing is hooked.

// ------------------------------------------------------------------------------------------------------------------
// Shared helpers
// ------------------------------------------------------------------------------------------------------------------

// Lower case without spaces, underscores or quotes.
static FString Simplified(const FString& Text)
{
    FString Result;
    for (int32_t Index = 0; Index < Text.Len(); ++Index)
    {
        const wchar_t Char = Text[Index];
        if (Char != L' ' && Char != L'_' && Char != L'"' && Char != L'\'')
        {
            Result.AppendChar(FChar::ToLower(Char));
        }
    }
    return Result;
}

// The line's words, split at whitespace, without their quotes.
static TArray<FString> SplitWords(const FString& Line)
{
    TArray<FString> Words;
    for (int32_t Start = 0; Start < Line.Len();)
    {
        while (Start < Line.Len() && FChar::IsWhitespace(Line[Start]))
        {
            ++Start;
        }
        int32_t End = Start;
        while (End < Line.Len() && !FChar::IsWhitespace(Line[End]))
        {
            ++End;
        }
        if (End > Start)
        {
            FString Word;
            for (int32_t Index = Start; Index < End; ++Index)
            {
                if (Line[Index] != L'"' && Line[Index] != L'\'')
                {
                    Word.AppendChar(Line[Index]);
                }
            }
            if (!Word.IsEmpty())
            {
                Words.Add(MoveTemp(Word));
            }
        }
        Start = End;
    }
    return Words;
}

// A package path names the asset of the same name: /Game/Athena/Heroes/HID_X is /Game/Athena/Heroes/HID_X.HID_X.
static FString ObjectPathOf(const FString& Path)
{
    int32_t Slash = INDEX_NONE;
    if (Path.FindLastChar(L'/', Slash) && Path.Find(TEXT("."), ESearchCase::CaseSensitive, ESearchDir::FromStart, Slash) == INDEX_NONE)
    {
        return Path + TEXT(".") + Path.Mid(Slash + 1);
    }
    return Path;
}

template <typename T>
static T* LoadQuietly(const FString& Path)
{
    return T::StaticClass() ? LoadObject<T>(nullptr, *ObjectPathOf(Path), nullptr, static_cast<uint32_t>(LOAD_NoWarn | LOAD_Quiet)) : nullptr;
}

static FVector ActorLocation(const AActor* Actor)
{
    return Actor->GetTransform().GetLocation();
}

// The lowest point of the actor's colliding bounds (its feet, for a pawn), and its half height.
static float FeetOf(const AActor* Actor, float* OutHalfHeight = nullptr)
{
    FVector Origin;
    FVector Extent;
    Actor->GetActorBounds(true, Origin, Extent);
    if (Extent.Z <= 0.0f)
    {
        Origin = ActorLocation(Actor);
    }
    if (OutHalfHeight)
    {
        *OutHalfHeight = Extent.Z;
    }
    return Origin.Z - Extent.Z;
}

static bool IsDeadPawn(APawn* Pawn)
{
    AFortPawn* FortPawn = Pawn ? Cast<AFortPawn>(reinterpret_cast<UObject*>(Pawn)) : nullptr;
    return FortPawn && FortPawn->IsDead();
}

static bool IsInAircraftPhase(const UObject* WorldContextObject)
{
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    AFortGameStateAthena* GameState = World && AFortGameStateAthena::StaticClass() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    return GameState && GameState->GamePhase == EAthenaGamePhase::GetAircraft();
}

static AFortPlayerState* FortPlayerStateOf(AController* Controller)
{
    APlayerState* PlayerState = Controller ? static_cast<APlayerState*>(Controller->PlayerState) : nullptr;
    return PlayerState ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(PlayerState)) : nullptr;
}

// ------------------------------------------------------------------------------------------------------------------
// Hero: the hero type a name means, a hero of it, and its perks' and abilities' kits
// ------------------------------------------------------------------------------------------------------------------

static UFortHeroType* AsHeroType(UObject* Object)
{
    if (!Object)
    {
        return nullptr;
    }
    if (UFortHeroType::StaticClass() && Object->IsA(UFortHeroType::StaticClass()))
    {
        return static_cast<UFortHeroType*>(Object);
    }
    // A Battle Royale outfit (1.8 on): its hero.
    if (UAthenaCharacterItemDefinition::StaticClass() && Object->IsA(UAthenaCharacterItemDefinition::StaticClass()))
    {
        return static_cast<UFortHeroType*>(static_cast<UAthenaCharacterItemDefinition*>(Object)->HeroDefinition);
    }
    return nullptr;
}

// The heroes and outfits the asset manager lists (the primary asset types "Hero" and "AthenaCharacter"), loaded or not.
static TArray<TPair<FString, FString>> ListHeroAssets()
{
    TArray<TPair<FString, FString>> Assets;
    UAssetManager* Manager = GEngine ? static_cast<UAssetManager*>(GEngine->AssetManager) : nullptr;
    for (const wchar_t* Type : { L"Hero", L"AthenaCharacter" })
    {
        TArray<FAssetData> AssetDataList;
        if (!Manager || !Manager->GetPrimaryAssetDataList(FName(Type), AssetDataList))
        {
            continue;
        }
        for (int32_t Index = 0; Index < AssetDataList.Num(); ++Index)
        {
            Assets.Add({ AssetDataList[Index].AssetName.ToString(), AssetDataList[Index].ObjectPath.ToString() });
        }
    }
    return Assets;
}

// Where the game keeps a hero or an outfit of this name: Battle Royale's outfits and heroes, and Save the World's
// heroes by class (HID_Ninja_007_R_T01 under /Game/Heroes/Ninja/ItemDefinition).
static TArray<FString> GuessHeroPaths(const FString& Name)
{
    const FString Wanted = Name.ToLower();
    TArray<FString> Paths;
    if (Wanted.StartsWith(TEXT("cid_"), ESearchCase::CaseSensitive))
    {
        Paths.Add(TEXT("/Game/Athena/Items/Cosmetics/Characters/") + Name);
    }
    if (Wanted.StartsWith(TEXT("hid_"), ESearchCase::CaseSensitive))
    {
        Paths.Add(TEXT("/Game/Athena/Heroes/") + Name);
        const int32_t ClassEnd = Name.Find(TEXT("_"), ESearchCase::CaseSensitive, ESearchDir::FromStart, 4);
        if (ClassEnd != INDEX_NONE)
        {
            Paths.Add(TEXT("/Game/Heroes/") + Name.Mid(4, ClassEnd - 4) + TEXT("/ItemDefinition/") + Name);
        }
        for (const wchar_t* HeroClass : { L"Commando", L"Constructor", L"Ninja", L"Outlander" })
        {
            Paths.Add(FString(TEXT("/Game/Heroes/")) + HeroClass + TEXT("/ItemDefinition/") + Name);
        }
    }
    return Paths;
}

// The hero type a "cheat hero" argument means: a path, an HID_* or CID_* name, or part of one.
static UFortHeroType* FindHeroType(const FString& Query, FString& OutFound)
{
    if (Query.IsEmpty())
    {
        return nullptr;
    }
    if (Query[0] == L'/')
    {
        UObject* Object = LoadQuietly<UFortItemDefinition>(Query);
        OutFound = Object ? Object->GetName() : FString();
        return AsHeroType(Object);
    }

    // Loaded already, by its exact name.
    if (UFortItemDefinition* Loaded = FindObject<UFortItemDefinition>(ANY_PACKAGE, *Query))
    {
        if (UFortHeroType* HeroType = AsHeroType(Loaded))
        {
            OutFound = Loaded->GetName();
            return HeroType;
        }
    }

    // The asset manager's heroes and outfits, by name or (shortest first) part of it.
    const FString Wanted = Query.ToLower();
    const FString WantedSimplified = Simplified(Query);
    const TArray<TPair<FString, FString>> Assets = ListHeroAssets();
    const TPair<FString, FString>* Partial = nullptr;
    for (const TPair<FString, FString>& Asset : Assets)
    {
        if (Asset.Key.ToLower().Equals(Wanted))
        {
            if (UFortHeroType* HeroType = AsHeroType(LoadQuietly<UFortItemDefinition>(Asset.Value)))
            {
                OutFound = Asset.Key;
                return HeroType;
            }
        }
        else if (!WantedSimplified.IsEmpty() && Simplified(Asset.Key).Contains(WantedSimplified, ESearchCase::CaseSensitive) && (!Partial || Asset.Key.Len() < Partial->Key.Len()))
        {
            Partial = &Asset;
        }
    }

    // Where the game keeps them, for a whole name.
    for (const FString& Path : GuessHeroPaths(Query))
    {
        if (UObject* Object = LoadQuietly<UFortItemDefinition>(Path))
        {
            if (UFortHeroType* HeroType = AsHeroType(Object))
            {
                OutFound = Object->GetName();
                return HeroType;
            }
        }
    }

    if (Partial)
    {
        if (UFortHeroType* HeroType = AsHeroType(LoadQuietly<UFortItemDefinition>(Partial->Value)))
        {
            OutFound = Partial->Key;
            return HeroType;
        }
    }

    // Part of the name of a hero already loaded.
    UFortHeroType* Best = nullptr;
    if (!UFortHeroType::StaticClass() || WantedSimplified.IsEmpty())
    {
        return nullptr;
    }
    for (TObjectIterator<UFortHeroType> It(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)); It; ++It)
    {
        const FString Name = It->GetName();
        if (!WantedSimplified.IsEmpty() && Simplified(Name).Contains(WantedSimplified, ESearchCase::CaseSensitive) && (!Best || Name.Len() < Best->GetName().Len()))
        {
            Best = *It;
        }
    }
    OutFound = Best ? Best->GetName() : FString();
    return Best;
}

// The kits of every slot of the hero's specializations (its perks, abilities and their upgrades), as at its highest
// level: a slot's kit replaces the one it names as removed.
static TArray<UFortAbilityKit*> SpecializationKits(const TArray<UFortHeroSpecialization*>& Specializations)
{
    TArray<UFortAbilityKit*> Granted;
    TArray<UFortAbilityKit*> Removed;
    for (UFortHeroSpecialization* Specialization : Specializations)
    {
        if (!Specialization)
        {
            continue;
        }
        TArray<TStructArray<FFortSpecializationSlot>*> SlotArrays{ &static_cast<TStructArray<FFortSpecializationSlot>&>(Specialization->SpecializationSlots) };
        // 8.00 dropped UFortHeroSpecialization::TacticalAbilitySlots (the hero loadout's tactical slots replace it).
        if (UFortHeroSpecialization::HasTacticalAbilitySlots())
        {
            SlotArrays.Add(&static_cast<TStructArray<FFortSpecializationSlot>&>(Specialization->TacticalAbilitySlots));
        }
        for (TStructArray<FFortSpecializationSlot>* Slots : SlotArrays)
        {
            for (int32_t Index = 0; Index < Slots->Num(); ++Index)
            {
                FFortSpecializationSlot& Slot = (*Slots)[Index];
                const TAssetPtr<UFortAbilityKit>& GrantedKit = Slot.GrantedAbilityKit;
                const TAssetPtr<UFortAbilityKit>& RemovedKit = Slot.RemovedAbilityKit;
                if (UFortAbilityKit* Kit = GrantedKit.LoadSynchronous(); Kit && !Granted.Contains(Kit))
                {
                    Granted.Add(Kit);
                }
                if (UFortAbilityKit* Kit = RemovedKit.LoadSynchronous())
                {
                    Removed.Add(Kit);
                }
            }
        }
    }
    Granted.RemoveAll([&Removed](UFortAbilityKit* Kit) { return Removed.Contains(Kit); });
    return Granted;
}

// A hero of the type, as GetOrInitializeHero makes the loadout's (1.8 0x4347F0): its gender and specializations from
// the type, which SetHeroType takes the character parts from, at the type's highest level, with every perk.
static UFortHero* CreateHero(UFortHeroType* HeroType)
{
    const int32_t Level = UFortHeroType::HasMaxLevel() ? FMath::Max(static_cast<int32_t>(HeroType->MaxLevel), 1) : 1;
    UFortItem* Item = HeroType->CreateTemporaryItemInstanceBP(1, Level);
    UFortHero* Hero = Item && UFortHero::StaticClass() ? Cast<UFortHero>(reinterpret_cast<UObject*>(Item)) : nullptr;
    if (!Hero)
    {
        UE_LOG(LogFortDisguise, Error, TEXT("CreateHero: %s made %s, not a hero"), *HeroType->GetName(), *GetNameSafe(Item));
        return nullptr;
    }

    if (UFortHero::HasGender() && UFortHeroType::HasGender() && HeroType->Gender != 0)
    {
        Hero->Gender = HeroType->Gender;
    }
    TArray<UFortHeroSpecialization*>& Specializations = Hero->Specializations;
    if (Specializations.Num() == 0)
    {
        const TArray<TAssetPtr<UFortHeroSpecialization>>& TypeSpecializations = HeroType->Specializations;
        for (int32_t Index = 0; Index < TypeSpecializations.Num(); ++Index)
        {
            if (UFortHeroSpecialization* Loaded = SoftElementAt(TypeSpecializations, Index).LoadSynchronous())
            {
                Specializations.Add(Loaded);
            }
        }
    }
    TArray<UFortAbilityKit*>& Kits = Hero->SpecializationAbilityKits;
    if (Kits.Num() == 0)
    {
        for (UFortAbilityKit* Kit : SpecializationKits(Specializations))
        {
            Kits.Add(Kit);
        }
    }
    return Hero;
}

static UClass* AbilitySystemInterfaceClass()
{
    static UClass* Class = FindObject<UClass>(nullptr, L"/Script/GameplayAbilities.AbilitySystemInterface");
    return Class;
}

// UFortKismetLibrary::EquipFortAbilitySet on the player state's ability system, keeping the handle to take it off.
static bool EquipKit(AFortPlayerState* PlayerState, UFortAbilitySet* Kit, TArray<uint8_t>& OutHandle)
{
    UFunction* Equip = UFortKismetLibrary::FindStaticFunction_EquipFortAbilitySet();
    UScriptStruct* HandleStruct = FFortAbilitySetHandle::StaticStruct();
    UClass* InterfaceClass = AbilitySystemInterfaceClass();
    void* Interface = InterfaceClass && Natives::UObject_GetInterfaceAddress ? Natives::UObject_GetInterfaceAddress(PlayerState, InterfaceClass) : nullptr;
    if (!Equip || !HandleStruct || !Interface || !Kit)
    {
        return false;
    }

    Reflection::FParams Params(Equip, true);
    Params.Set(L"AbilitySystemInterfaceActor", FScriptInterface(PlayerState, Interface));
    Params.Set(L"AbilitySet", Kit);
    Params.Set(L"OverrideSourceObject", static_cast<UObject*>(nullptr));
    if (!Params.Call(UFortKismetLibrary::StaticClass()->GetDefaultObject()))
    {
        return false;
    }
    OutHandle.Reset();
    OutHandle.AddZeroed(HandleStruct->GetStructureSize());
    HandleStruct->InitializeStruct(OutHandle.GetData());
    if (const void* Returned = Params.GetAddress(L"ReturnValue"))
    {
        HandleStruct->CopyScriptStruct(OutHandle.GetData(), Returned);
    }
    return true;
}

static void UnequipKit(TArray<uint8_t>& Handle)
{
    UScriptStruct* HandleStruct = FFortAbilitySetHandle::StaticStruct();
    if (Handle.Num() == 0 || !HandleStruct)
    {
        return;
    }
    if (UFunction* Unequip = UFortKismetLibrary::FindStaticFunction_UnequipFortAbilitySet())
    {
        Reflection::FParams Params(Unequip, true);
        if (Params.CopyStruct(L"AbilitySetHandle", Handle.GetData()))
        {
            Params.Call(UFortKismetLibrary::StaticClass()->GetDefaultObject());
        }
    }
    HandleStruct->DestroyStruct(Handle.GetData());
    Handle.Reset();
}

// Every kit a hero brings (its specializations' perks and abilities, and its class's own): what "cheat disguise" gives
// a player pawn's disguise.
static TArray<UFortAbilityKit*> HeroKits(UFortHeroType* HeroType, UFortHero* Hero)
{
    TArray<UFortAbilityKit*> Kits = SpecializationKits(Hero->Specializations);
    // 8.00 dropped UFortHeroType::AbilityKits: the hero loadout system grants the class's kits there.
    if (UFortHeroType::HasAbilityKits())
    {
        const TStructArray<FHeroAbilityKit>& ClassKits = HeroType->AbilityKits;
        for (int32_t Index = 0; Index < ClassKits.Num(); ++Index)
        {
            const TAssetPtr<UFortAbilityKit>& InherentKit = ClassKits[Index].InherentAbilityKit;
            if (UFortAbilityKit* Kit = InherentKit.LoadSynchronous(); Kit && !Kits.Contains(Kit))
            {
                Kits.Add(Kit);
            }
        }
    }
    return Kits;
}
namespace
{

    // The skin a player chose, worn again after each respawn.
    struct FSkin
    {
        TWeakObjectPtr<AFortPlayerController> Controller;
        FString HeroTypePath;
        // #1071: the back bling "cheat skin BID_..." chose, whose part goes back on after the outfit's (SetHeroType fills
        // the backpack slot with the default one).
        FString BackpackPath;
        // The loadout slots a cosmetic replaced (property name, what the controller's loadout had), for "skin reset".
        TArray<TPair<FString, FString>> OriginalSlots;
    };
}

static TArray<FSkin> Skins;

static FSkin* FindSkin(const AFortPlayerController* PlayerController)
{
    Skins.RemoveAll([](const FSkin& Skin) { return !Skin.Controller.IsValid(); });
    auto Found = Skins.FindByPredicate([PlayerController](const FSkin& Skin) { return Skin.Controller.Get() == PlayerController; });
    return Found;
}

// ------------------------------------------------------------------------------------------------------------------
// Disguise
// ------------------------------------------------------------------------------------------------------------------

// The engine's EMovementMode values Core sets.
static constexpr uint8_t MOVE_None = 0;
static constexpr uint8_t MOVE_Walking = 1;
static constexpr uint8_t MOVE_Falling = 3;
namespace
{

    // A static mesh (for a prop made of any mesh) and the components that show one.
    class UStaticMeshType : public UObject
    {
        DefineUnrealClass(UStaticMesh, Engine)
    };

    class UStaticMeshComponentFunctions : public UObject
    {
        DefineUnrealClass(UStaticMeshComponent, Engine)
        DefineUFunction(SetStaticMesh)

    public:
        DefineUProperty(UObject*, StaticMesh)

        bool SetStaticMesh(UObject* NewMesh)
        {
            Reflection::FParams Params(FindStaticFunction_SetStaticMesh());
            Params.Set(L"NewMesh", NewMesh);
            return Params.Call(this) && Params.Take<bool>(L"ReturnValue");
        }
    };

    class USceneComponentFunctions : public UObject
    {
        DefineUnrealClass(USceneComponent, Engine)
        DefineUFunction(SetRelativeScale3D)
        DefineUFunction(K2_SetRelativeLocationAndRotation)

    public:
        void SetRelativeScale3D(const FVector& NewScale3D)
        {
            Reflection::FParams Params(FindStaticFunction_SetRelativeScale3D());
            Params.Set(L"NewScale3D", NewScale3D);
            Params.Call(this);
        }

        // Teleports, without a sweep: where the component sits on its parent.
        bool SetRelativeLocationAndRotation(const FVector& NewLocation, const FRotator& NewRotation)
        {
            UFunction* Function = FindStaticFunction_K2_SetRelativeLocationAndRotation();
            if (!Function)
            {
                return false;
            }
            Reflection::FParams Params(Function, true);
            Params.Set(L"NewLocation", NewLocation);
            Params.Set(L"NewRotation", NewRotation);
            Params.Set(L"bSweep", false);
            Params.Set(L"bTeleport", true);
            return Params.Call(this);
        }
    };

    class UActorComponentFunctions : public UObject
    {
        DefineUnrealClass(UActorComponent, Engine)
        DefineUFunction(SetIsReplicated)
        DefineUFunction(SetComponentTickEnabled)

    public:
        DefineBitfieldUProperty(bReplicates)
        static bool HasReplicatesFlag() { return Member_bReplicates.IsAvailable(); }

        void SetIsReplicated(bool ShouldReplicate)
        {
            Reflection::FParams Params(FindStaticFunction_SetIsReplicated());
            Params.Set(L"ShouldReplicate", ShouldReplicate);
            Params.Call(this);
        }

        bool SetComponentTickEnabled(bool bEnabled)
        {
            UFunction* Function = FindStaticFunction_SetComponentTickEnabled();
            if (!Function)
            {
                return false;
            }
            Reflection::FParams Params(Function);
            Params.Set(L"bEnabled", bEnabled);
            return Params.Call(this);
        }
    };

    // UPrimitiveComponent::SetOwnerNoSee: the default pawn's mesh, which carries a prop, is hidden from its owner's view
    // (bOwnerNoSee, ADefaultPawn's constructor), and the carrier's owner is the player's pawn (#154).
    class UPrimitiveComponentFunctions : public UObject
    {
        DefineUnrealClass(UPrimitiveComponent, Engine)
        DefineUFunction(SetOwnerNoSee)

    public:
        bool SetOwnerNoSee(bool bNewOwnerNoSee)
        {
            UFunction* Function = FindStaticFunction_SetOwnerNoSee();
            if (!Function)
            {
                return false;
            }
            Reflection::FParams Params(Function);
            Params.Set(L"bNewOwnerNoSee", bNewOwnerNoSee);
            return Params.Call(this);
        }
    };

    // A character's capsule: its half height puts a puppet's feet where the player's are.
    class UCapsuleComponentFunctions : public UObject
    {
        DefineUnrealClass(UCapsuleComponent, Engine)
        DefineUFunction(GetScaledCapsuleHalfHeight)

    public:
        float GetScaledCapsuleHalfHeight()
        {
            Reflection::FParams Params(FindStaticFunction_GetScaledCapsuleHalfHeight());
            return Params.Call(this) ? Params.Take<float>(L"ReturnValue") : 0.0f;
        }
    };

    class ACharacterCapsule : public UObject
    {
        DefineUnrealClass(ACharacter, Engine)

    public:
        DefineUProperty(UObject*, CapsuleComponent)

        static bool HasCapsuleComponent() { return Member_CapsuleComponent.IsAvailable(); }
    };

    class AControllerFunctions : public UObject
    {
        DefineUnrealClass(AController, Engine)
        DefineUFunction(GetControlRotation)
        DefineUFunction(SetControlRotation)
        DefineUFunction(ClientSetRotation)

    public:
        FRotator GetControlRotation()
        {
            Reflection::FParams Params(FindStaticFunction_GetControlRotation());
            return Params.Call(this) ? Params.Take<FRotator>(L"ReturnValue") : FRotator();
        }

        // The server's control rotation, and (a client function) the client's: the way its camera looks.
        bool SetViewRotation(const FRotator& Rotation)
        {
            UFunction* SetControl = FindStaticFunction_SetControlRotation();
            UFunction* ClientSet = FindStaticFunction_ClientSetRotation();
            if (!SetControl || !ClientSet)
            {
                return false;
            }
            Reflection::FParams ControlParams(SetControl);
            ControlParams.Set(L"NewRotation", Rotation);
            ControlParams.Call(this);
            Reflection::FParams ClientParams(ClientSet, true);
            ClientParams.Set(L"NewRotation", Rotation);
            ClientParams.Set(L"bResetCamera", false);
            return ClientParams.Call(this);
        }
    };
}

// The half height of the actor's capsule (a character's), else of its colliding bounds.
static float HalfHeightOf(const AActor* Actor)
{
    UObject* AsObject = reinterpret_cast<UObject*>(const_cast<AActor*>(Actor));
    if (ACharacterCapsule::StaticClass() && ACharacterCapsule::HasCapsuleComponent() && AsObject->IsA(ACharacterCapsule::StaticClass()))
    {
        if (UObject* Capsule = static_cast<ACharacterCapsule*>(AsObject)->CapsuleComponent; Capsule && UCapsuleComponentFunctions::FindStaticFunction_GetScaledCapsuleHalfHeight())
        {
            return static_cast<UCapsuleComponentFunctions*>(Capsule)->GetScaledCapsuleHalfHeight();
        }
    }
    float HalfHeight = 0.0f;
    FeetOf(Actor, &HalfHeight);
    if (HalfHeight <= 0.0f)
    {
        // Nothing of it collides (a client turned its collision off): all of it.
        FVector Origin;
        FVector Extent;
        Actor->GetActorBounds(false, Origin, Extent);
        HalfHeight = Extent.Z;
    }
    return HalfHeight;
}

// The way the player looks (their camera's yaw), else the way their pawn faces.
static float FacingYaw(AController* Controller, const AActor* Pawn)
{
    if (Controller && AControllerFunctions::FindStaticFunction_GetControlRotation())
    {
        return reinterpret_cast<AControllerFunctions*>(Controller)->GetControlRotation().Yaw;
    }
    return Pawn->GetActorRotation().Yaw;
}
namespace
{

    // A building (a world prop: a toilet, a barrel, a tree...): its mesh is its StaticMesh. Its StaticMeshComponent is
    // static (ABuildingSMActor's constructor, 1.7.2 0x45A620, sets the component's Mobility to Static), so it can't be
    // attached to anything that moves: a client refuses (USceneComponent::AttachToComponent, 1.7.2 0x2058350,
    // "NoStaticToDynamicWarning"), and SetStaticMesh refuses a static component after play has begun.
    class ABuildingSMActorMesh : public AActor
    {
        DefineUnrealClass(ABuildingSMActor, FortniteGame)

    public:
        DefineUProperty(UObject*, StaticMesh)
    };

    // The engine's default pawn: a movable sphere root and a movable mesh component, replicated. It carries a prop's mesh
    // on the player's back: its mesh component replicates the mesh (StaticMesh) and its scale, its root the attachment.
    class ADefaultPawnType : public APawn
    {
        DefineUnrealClass(ADefaultPawn, Engine)

    public:
        DefineUProperty(UObject*, MeshComponent)

        static bool HasMeshComponent() { return Member_MeshComponent.IsAvailable(); }
    };

    enum class EDisguiseKind : uint8_t
    {
        // A prop riding on the hidden pawn: the actor itself, or a carrier with its mesh.
        Prop,
        // A pawn (a husk) that walks where the hidden pawn walks, with its own animations; the player keeps their pawn.
        Puppet,
        // A player pawn class the player possesses, with its hero's abilities; their own pawn waits hidden.
        Possessed,
    };

    struct FDisguise
    {
        TWeakObjectPtr<AFortPlayerController> Controller;
        EDisguiseKind Kind = EDisguiseKind::Prop;
        // The player's own pawn: hidden (with its weapon) meanwhile. While possessing, also out of the way, invulnerable
        // and following the disguise.
        TWeakObjectPtr<APawn> Original;
        // The prop, the carrier, the puppet or the possessed pawn.
        TWeakObjectPtr<AActor> Actor;
        FString Name;
        TArray<TWeakObjectPtr<AActor>> HiddenWeapons;
        // Possessed: where the disguise last stood, and the player's own pawn as it was.
        FVector LastLocation;
        float LastFeet = 0.0f;
        float OriginalHalfHeight = 0.0f;
        uint8_t OriginalMovementMode = MOVE_Walking;
        uint8_t OriginalCustomMovementMode = 0;
        bool bOriginalCanBeDamaged = true;
        // Possessed: the player's own pawn's role on their client (theirs: autonomous), simulated while it is parked.
        ENetRole OriginalRemoteRole = ROLE_AutonomousProxy;
        // Possessed: the hero kits equipped on the player state, and in Save the World the player's own hero, whose
        // gadgets come back at the end.
        TArray<TArray<uint8_t>> KitHandles;
        bool bGaveGadgets = false;
        TWeakObjectPtr<UFortHero> OwnHero;
        // Puppet: its half height (its capsule centre over the player's feet) and the movement mode it shows.
        float PuppetHalfHeight = 0.0f;
        uint8_t PuppetMovementMode = MOVE_Walking;
        // The actors whose OnDestroyed (and a pawn's OnDied and OnWeaponEquippedDelegate) tell the player's cheat manager
        // (BindDisguise): the controller, the player's own pawn and the disguise.
        TWeakObjectPtr<UFortCheatManager> CheatManager;
        TArray<TWeakObjectPtr<AActor>> BoundActors;
    };
}

static TArray<FDisguise> Disguises;
static bool bWatchingDisguises = false;

static FDisguise* FindDisguise(const AFortPlayerController* PlayerController)
{
    auto Found = Disguises.FindByPredicate([PlayerController](const FDisguise& Disguise) { return Disguise.Controller.Get() == PlayerController; });
    return Found;
}

static void Tell(AFortPlayerController* PlayerController, const FString& Message)
{
    UE_LOG(LogFortDisguise, Log, TEXT("%s: %s"), *GetNameSafe(PlayerController), *Message);
    if (PlayerController)
    {
        PlayerController->ClientMessage(Message);
    }
}

// The weapon the hidden pawn holds is an actor of its own, which hiding the pawn leaves in the air.
static void HideWeapon(FDisguise& Disguise, APawn* Pawn)
{
    AFortPawn* FortPawn = Pawn ? Cast<AFortPawn>(reinterpret_cast<UObject*>(Pawn)) : nullptr;
    AActor* Weapon = FortPawn ? static_cast<AActor*>(static_cast<AFortWeapon*>(FortPawn->CurrentWeapon)) : nullptr;
    if (Weapon && !Weapon->bHidden)
    {
        Weapon->SetActorHiddenInGame(true);
        Disguise.HiddenWeapons.Emplace(Weapon);
    }
}

static void ShowWeapons(FDisguise& Disguise)
{
    for (const TWeakObjectPtr<AActor>& Weapon : Disguise.HiddenWeapons)
    {
        if (AActor* Hidden = Weapon.Get())
        {
            Hidden->SetActorHiddenInGame(false);
        }
    }
    Disguise.HiddenWeapons.Reset();
}

static UCharacterMovementComponent* MovementOf(APawn* Pawn)
{
    ACharacter* Character = Pawn ? Cast<ACharacter>(reinterpret_cast<UObject*>(Pawn)) : nullptr;
    return Character ? static_cast<UCharacterMovementComponent*>(Character->CharacterMovement) : nullptr;
}

// The player's own pawn while they possess a disguise: hidden, without collision or movement (it follows the
// disguise instead of falling through the floor) and out of harm's way.
static void ParkOriginal(FDisguise& Disguise, APawn* Original)
{
    Disguise.bOriginalCanBeDamaged = Original->bCanBeDamaged;
    Original->bCanBeDamaged = false;
    FeetOf(Original, &Disguise.OriginalHalfHeight);
    HideWeapon(Disguise, Original);
    Original->SetActorHiddenInGame(true);
    Original->SetActorEnableCollision(false);
    if (UCharacterMovementComponent* Movement = MovementOf(Original))
    {
        Disguise.OriginalMovementMode = Movement->MovementMode;
        Disguise.OriginalCustomMovementMode = Movement->CustomMovementMode;
        Movement->SetMovementMode(MOVE_None);
    }
    Original->ForceNetUpdate();
}

static void UnparkOriginal(FDisguise& Disguise, APawn* Original)
{
    Original->SetActorEnableCollision(true);
    Original->SetActorHiddenInGame(false);
    Original->bCanBeDamaged = Disguise.bOriginalCanBeDamaged;
    if (UCharacterMovementComponent* Movement = MovementOf(Original))
    {
        // A pawn that walked falls onto whatever is under it now; one flying (cheat fly) flies on.
        const bool bWalked = Disguise.OriginalMovementMode == MOVE_Walking || Disguise.OriginalMovementMode == MOVE_None;
        Movement->SetMovementMode(bWalked ? MOVE_Falling : Disguise.OriginalMovementMode, bWalked ? 0 : Disguise.OriginalCustomMovementMode);
    }
    ShowWeapons(Disguise);
    Original->ForceNetUpdate();
}
namespace
{

    // A player who possessed a disguise (or their own pawn again), and the way they looked before (#154).
    struct FKeptView
    {
        TWeakObjectPtr<AFortPlayerController> Controller;
        TWeakObjectPtr<APawn> Pawn;
        FRotator Rotation;
        ULONGLONG GiveUpAt = 0;
    };
}

static TArray<FKeptView> KeptViews;
static bool bWatchingKeptViews = false;
static constexpr ULONGLONG KeepViewMs = 5000;

// Once the client has taken the pawn (its ServerAcknowledgePossession, from ClientRestart, set AcknowledgedPawn), it
// looks the way it did again: whatever its restart did to its rotation is behind it by then. Where Core has the
// acknowledgement (AFortPlayerControllerZone::ServerAcknowledgePossession_Implementation, restored on 5.0+), that is
// where it happens (UFortCheatManager::RestoreKeptView). Before 5.0 the RPC's body is the engine's own
// APlayerController one, intact, so this frame task watches AcknowledgedPawn for up to KeepViewMs instead.
static void WatchKeptViews()
{
    const ULONGLONG Now = GetTickCount64();
    KeptViews.RemoveAll([Now](const FKeptView& Kept)
    {
        AFortPlayerController* PlayerController = Kept.Controller.Get();
        APawn* Pawn = Kept.Pawn.Get();
        if (!PlayerController || !Pawn || PlayerController->GetPawn() != Pawn)
        {
            return true;
        }
        if (static_cast<APawn*>(PlayerController->AcknowledgedPawn) != Pawn)
        {
            return Now >= Kept.GiveUpAt;
        }
        reinterpret_cast<AControllerFunctions*>(PlayerController)->SetViewRotation(Kept.Rotation);
        return true;
    });
    bWatchingKeptViews = KeptViews.Num() > 0 && GameThread::Enqueue(&WatchKeptViews);
}

// Possesses the pawn the way a disguise does: AFortPlayerController::Possess then keeps the player's hero,
// attributes and items as they are. The camera keeps looking where it looked (#154): APlayerController::Possess
// turns the control rotation to the pawn's facing (pitch level) and the client's restart of a player pawn turned its
// camera too, so the rotation goes back to the client now and again once it has taken the pawn.
static void PossessForDisguise(AFortPlayerController* PlayerController, APawn* Pawn)
{
    const bool bCanKeepView = AControllerFunctions::FindStaticFunction_GetControlRotation() && AControllerFunctions::FindStaticFunction_SetControlRotation() && AControllerFunctions::FindStaticFunction_ClientSetRotation();
    const FRotator View = bCanKeepView ? reinterpret_cast<AControllerFunctions*>(PlayerController)->GetControlRotation() : FRotator();
    UFortCheatManager::bDisguisePossess = true;
    PlayerController->Possess(Pawn);
    UFortCheatManager::bDisguisePossess = false;
    if (!bCanKeepView || PlayerController->GetPawn() != Pawn)
    {
        return;
    }
    reinterpret_cast<AControllerFunctions*>(PlayerController)->SetViewRotation(View);
    KeptViews.RemoveAll([PlayerController](const FKeptView& Kept) { return Kept.Controller.Get() == PlayerController; });
    FKeptView& Kept = KeptViews[KeptViews.Emplace()];
    Kept.Controller = TWeakObjectPtr<AFortPlayerController>(PlayerController);
    Kept.Pawn = TWeakObjectPtr<APawn>(Pawn);
    Kept.Rotation = View;
    Kept.GiveUpAt = GetTickCount64() + KeepViewMs;
    if (!AFortPlayerControllerZone::HasServerAcknowledgePossession() && !bWatchingKeptViews)
    {
        bWatchingKeptViews = GameThread::Enqueue(&WatchKeptViews);
    }
}

// Takes a possessed disguise's hero kits off, and in Save the World gives the player's own hero's gadgets back.
static void TakeHeroKitsOff(FDisguise& Disguise)
{
    for (TArray<uint8_t>& Handle : Disguise.KitHandles)
    {
        UnequipKit(Handle);
    }
    Disguise.KitHandles.Reset();
    AFortPlayerController* PlayerController = Disguise.Controller.Get();
    UFortHero* OwnHero = Disguise.OwnHero.Get();
    if (PlayerController && Disguise.bGaveGadgets && OwnHero)
    {
        PlayerController->ApplyHeroAbilityKitItems(OwnHero);
    }
    Disguise.bGaveGadgets = false;
}

// Ends a prop or puppet disguise: the actor goes, the player's pawn shows again.
static void EndShownDisguise(FDisguise& Disguise)
{
    if (AActor* Actor = Disguise.Actor.Get())
    {
        Actor->K2_DestroyActor();
    }
    if (APawn* Original = Disguise.Original.Get())
    {
        Original->SetActorHiddenInGame(false);
        ShowWeapons(Disguise);
        Original->ForceNetUpdate();
    }
}

// Ends a possessed disguise: the player's own pawn comes back where the disguise stands and is possessed again, the
// disguise pawn and its hero's kits go. Returns false when the player's own pawn is gone (they stay in the disguise).
static bool EndPossessedDisguise(FDisguise& Disguise)
{
    TakeHeroKitsOff(Disguise);
    AFortPlayerController* PlayerController = Disguise.Controller.Get();
    APawn* Original = Disguise.Original.Get();
    AActor* DisguisePawn = Disguise.Actor.Get();
    if (!Original || !PlayerController)
    {
        return false;
    }

    if (DisguisePawn)
    {
        Disguise.LastLocation = ActorLocation(DisguisePawn);
        Disguise.LastFeet = FeetOf(DisguisePawn);
    }
    const FVector Back(Disguise.LastLocation.X, Disguise.LastLocation.Y, Disguise.LastFeet + Disguise.OriginalHalfHeight + 2.0f);
    Original->SetActorLocation(Back, false, true);
    Original->RemoteRole = TEnumAsByte<ENetRole>(Disguise.OriginalRemoteRole);
    PossessForDisguise(PlayerController, Original);
    if (DisguisePawn)
    {
        DisguisePawn->K2_DestroyActor();
    }
    UnparkOriginal(Disguise, Original);
    return true;
}

// A puppet rides on the player's hidden pawn (#154): attached to it, its feet on the pawn's, facing the way the pawn
// faces (the camera's way: the pawn turns to it). It used to be placed where the pawn stood every server tick and
// sent to the other clients as a simulated character, which those clients moved on their own between the updates
// with no collision (every client takes a disguise's off), so it went in steps and, falling after a jump, fell
// through the floor until the next update. Attached, the server sends its attachment instead of its movement, so
// every client carries it on the pawn, which they move smoothly with its own collision; their TickDisguiseView keeps
// it there and gives it the pawn's velocity and movement mode, which its animation Blueprint plays.
static void MovePuppet(FDisguise& Disguise, APawn* Original, AActor* Puppet)
{
    USceneComponent* Root = Puppet->GetRootComponent();
    if (!Root)
    {
        return;
    }
    if (static_cast<USceneComponent*>(Root->AttachParent) != Original->GetRootComponent())
    {
        Puppet->AttachToActor(Original, EAttachmentRule::SnapToTarget, EAttachmentRule::SnapToTarget, EAttachmentRule::KeepWorld);
    }
    // The pawn's half height changes when it crouches.
    const FVector Relative(0.0f, 0.0f, Disguise.PuppetHalfHeight - HalfHeightOf(Original));
    if (FVector::DistSquared(static_cast<FVector>(Root->RelativeLocation), Relative) > 0.25f)
    {
        reinterpret_cast<USceneComponentFunctions*>(Root)->SetRelativeLocationAndRotation(Relative, FRotator());
    }

    UCharacterMovementComponent* PuppetMovement = MovementOf(static_cast<APawn*>(Puppet));
    if (!PuppetMovement)
    {
        return;
    }
    PuppetMovement->Velocity = Original->GetVelocity();
    UCharacterMovementComponent* OwnMovement = MovementOf(Original);
    const uint8_t Mode = OwnMovement && static_cast<uint8_t>(OwnMovement->MovementMode) == MOVE_Falling ? MOVE_Falling : MOVE_Walking;
    if (Mode != Disguise.PuppetMovementMode)
    {
        PuppetMovement->SetMovementMode(Mode);
        Disguise.PuppetMovementMode = Mode;
    }
}

// What a disguise does every frame, what an actor's Tick would do: a puppet plays the hidden pawn's velocity and
// movement mode (MovePuppet), and the parked pawn of a possessed disguise follows it. Nothing while the disguise
// isn't played as it was (CheckDisguise ends it on the next tick).
static void FollowDisguise(FDisguise& Disguise)
{
    AFortPlayerController* PlayerController = Disguise.Controller.Get();
    APawn* Original = Disguise.Original.Get();
    AActor* Actor = Disguise.Actor.Get();
    APawn* Current = PlayerController ? PlayerController->GetPawn() : nullptr;
    if (!Original || !Actor)
    {
        return;
    }
    if (Disguise.Kind == EDisguiseKind::Puppet)
    {
        if (Current == Original && !IsDeadPawn(Original) && !IsDeadPawn(static_cast<APawn*>(Actor)))
        {
            MovePuppet(Disguise, Original, Actor);
        }
        return;
    }
    APawn* DisguisePawn = static_cast<APawn*>(Actor);
    if (Disguise.Kind == EDisguiseKind::Possessed && Current == DisguisePawn && !IsDeadPawn(DisguisePawn))
    {
        Disguise.LastLocation = ActorLocation(DisguisePawn);
        Disguise.LastFeet = FeetOf(DisguisePawn);
        if (FVector::DistSquared(ActorLocation(Original), Disguise.LastLocation) > 1.0f)
        {
            Original->SetActorLocation(Disguise.LastLocation, false, true);
        }
    }
}

// The hidden pawn stays hidden (its weapon too), and a disguise that died, lost its player or was replaced (a
// respawn) ends without leaving anything behind. Returns false when it ended.
static bool CheckDisguise(FDisguise& Disguise)
{
    AFortPlayerController* PlayerController = Disguise.Controller.Get();
    APawn* Original = Disguise.Original.Get();
    AActor* Actor = Disguise.Actor.Get();
    if (!PlayerController)
    {
        // The player left: the game took their pawn with them, and what Core spawned goes too.
        TakeHeroKitsOff(Disguise);
        if (Actor && (Disguise.Kind != EDisguiseKind::Possessed || !static_cast<APawn*>(Actor)->Controller))
        {
            Actor->K2_DestroyActor();
        }
        if (Disguise.Kind == EDisguiseKind::Possessed && Original && !Original->Controller)
        {
            Original->K2_DestroyActor();
        }
        return false;
    }
    APawn* Current = PlayerController->GetPawn();

    if (Disguise.Kind != EDisguiseKind::Possessed)
    {
        if (!Original || Current != Original || IsDeadPawn(Original))
        {
            EndShownDisguise(Disguise);
            Tell(PlayerController, FString::Printf(TEXT("You are no longer disguised as %s"), *Disguise.Name));
            return false;
        }
        if (!Actor || (Disguise.Kind == EDisguiseKind::Puppet && IsDeadPawn(static_cast<APawn*>(Actor))))
        {
            EndShownDisguise(Disguise);
            Tell(PlayerController, FString::Printf(TEXT("Your %s is gone: you can be seen again"), *Disguise.Name));
            return false;
        }
        if (!Original->bHidden)
        {
            Original->SetActorHiddenInGame(true);
        }
        HideWeapon(Disguise, Original);
        return true;
    }

    APawn* DisguisePawn = static_cast<APawn*>(Actor);
    const bool bDisguiseDied = DisguisePawn && IsDeadPawn(DisguisePawn);
    if (DisguisePawn && !bDisguiseDied && Current == DisguisePawn)
    {
        return true;
    }

    // A player pawn's death is the player's own (the game eliminates them, or downs and respawns them), and a respawn
    // possesses a new pawn: their hidden pawn isn't coming back.
    if (bDisguiseDied || (Current && Current != DisguisePawn && Current != Original))
    {
        TakeHeroKitsOff(Disguise);
        if (Original && !Original->Controller)
        {
            Original->K2_DestroyActor();
        }
        Tell(PlayerController, FString::Printf(TEXT("Your %s died, and you with it"), *Disguise.Name));
        return false;
    }

    // The aircraft took the player from the warmup island: it destroyed their pawn (the disguise) and they jump with
    // a new one, so the hidden one goes too.
    if (!DisguisePawn && !Current && IsInAircraftPhase(PlayerController))
    {
        TakeHeroKitsOff(Disguise);
        if (Original && !Original->Controller)
        {
            Original->K2_DestroyActor();
        }
        Tell(PlayerController, FString::Printf(TEXT("Your %s stayed on the island: you board the aircraft as yourself"), *Disguise.Name));
        return false;
    }

    if (EndPossessedDisguise(Disguise))
    {
        Tell(PlayerController, FString::Printf(TEXT("Your %s is gone: you are yourself again"), *Disguise.Name));
    }
    return false;
}

// Disguises are Core's own (Epic's cheat manager has none). Their ends come from the game's notices: the controller,
// the player's own pawn and the disguise each tell the player's cheat manager when they are destroyed
// (AActor::OnDestroyed: the player left, the aircraft took the disguise) or a pawn dies (AFortPawn::OnDied), the
// hidden pawn when it equips a weapon (AFortPawn::OnWeaponEquippedDelegate, which shows up in its hand), and
// AFortPlayerController::Possess when the player takes another pawn (a respawn: UFortCheatManager::
// OnPossessedForDisguises). Each of them has CheckDisguise run on the next tick. What is per-frame by nature, a
// puppet's and a possessed disguise's following (FollowDisguise), runs from a looping timer on the world's timer
// manager at the server's 30 Hz (UGameEngine::SetServerTickRate), while there is one.
static UFunction* DisguiseActorDestroyed = nullptr;
static UFunction* DisguisePawnDied = nullptr;
static UFunction* DisguiseWeaponEquipped = nullptr;
static bool bCheckingDisguises = false;
static FTimerHandle FollowDisguisesHandle;
static TWeakObjectPtr<UWorld> FollowDisguisesWorld;
static constexpr float FollowInterval = 1.0f / 30.0f;

static UFortCheatManager* CheatManagerOf(AFortPlayerController* PlayerController)
{
    return PlayerController ? Cast<UFortCheatManager>(static_cast<UObject*>(static_cast<UCheatManager*>(PlayerController->CheatManager))) : nullptr;
}

static bool CanBindDisguises()
{
    return DisguiseActorDestroyed && DisguisePawnDied && DisguiseWeaponEquipped && AActor::HasOnDestroyed() && AFortPawn::HasOnDied() && AFortPawn::HasOnWeaponEquippedDelegate();
}

// Actor's OnDestroyed (a pawn's OnDied and, with bWeapons, OnWeaponEquippedDelegate too) calls the cheat manager's
// Destroyed, Died and WeaponEquipped natives.
static void BindActorEnds(UFortCheatManager* CheatManager, AActor* Actor, UFunction* Destroyed, UFunction* Died, UFunction* WeaponEquipped, TArray<TWeakObjectPtr<AActor>>& BoundActors)
{
    if (!CheatManager || !Actor)
    {
        return;
    }
    Actor->OnDestroyed.AddUniqueDynamic(CheatManager, Destroyed->GetFName());
    if (AFortPawn* Pawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(Actor)))
    {
        FMulticastScriptDelegate& OnDied = Pawn->OnDied;
        OnDied.AddUniqueDynamic(CheatManager, Died->GetFName());
        if (WeaponEquipped)
        {
            FMulticastScriptDelegate& OnWeaponEquipped = Pawn->OnWeaponEquippedDelegate;
            OnWeaponEquipped.AddUniqueDynamic(CheatManager, WeaponEquipped->GetFName());
        }
    }
    BoundActors.Emplace(Actor);
}

static void UnbindActorEnds(UFortCheatManager* CheatManager, UFunction* Destroyed, UFunction* Died, UFunction* WeaponEquipped, TArray<TWeakObjectPtr<AActor>>& BoundActors)
{
    TArray<TWeakObjectPtr<AActor>> PendingBoundActors;
    Swap(PendingBoundActors, BoundActors);
    for (const TWeakObjectPtr<AActor>& Known : PendingBoundActors)
    {
        AActor* Actor = Known.Get();
        if (!Actor || !CheatManager)
        {
            continue;
        }
        Actor->OnDestroyed.RemoveDynamic(CheatManager, Destroyed->GetFName());
        if (AFortPawn* Pawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(Actor)))
        {
            FMulticastScriptDelegate& OnDied = Pawn->OnDied;
            OnDied.RemoveDynamic(CheatManager, Died->GetFName());
            if (WeaponEquipped)
            {
                FMulticastScriptDelegate& OnWeaponEquipped = Pawn->OnWeaponEquippedDelegate;
                OnWeaponEquipped.RemoveDynamic(CheatManager, WeaponEquipped->GetFName());
            }
        }
    }
}

static void BindDisguise(FDisguise& Disguise)
{
    AFortPlayerController* PlayerController = Disguise.Controller.Get();
    UFortCheatManager* CheatManager = CheatManagerOf(PlayerController);
    Disguise.CheatManager = CheatManager;
    BindActorEnds(CheatManager, PlayerController, DisguiseActorDestroyed, DisguisePawnDied, nullptr, Disguise.BoundActors);
    BindActorEnds(CheatManager, Disguise.Original.Get(), DisguiseActorDestroyed, DisguisePawnDied, Disguise.Kind != EDisguiseKind::Possessed ? DisguiseWeaponEquipped : nullptr, Disguise.BoundActors);
    BindActorEnds(CheatManager, Disguise.Actor.Get(), DisguiseActorDestroyed, DisguisePawnDied, nullptr, Disguise.BoundActors);
}

static void UnbindDisguise(FDisguise& Disguise)
{
    UnbindActorEnds(Disguise.CheatManager.Get(), DisguiseActorDestroyed, DisguisePawnDied, DisguiseWeaponEquipped, Disguise.BoundActors);
}

// The fallback, where CanBindDisguises fails: the game's notices for a disguise's end are AActor::OnDestroyed,
// AFortPawn::OnDied and AFortPawn::OnWeaponEquippedDelegate, and a build without one of them (or where Core's natives
// for them couldn't be added to the cheat manager) has nothing to call. Then every frame each disguise is checked and
// followed.
static void WatchDisguises()
{
    for (int32_t Index = 0; Index < Disguises.Num();)
    {
        if (CheckDisguise(Disguises[Index]))
        {
            FollowDisguise(Disguises[Index]);
            ++Index;
        }
        else
        {
            Disguises.RemoveAt(static_cast<int32_t>(Index));
        }
    }
    bWatchingDisguises = Disguises.Num() > 0 && GameThread::Enqueue(&WatchDisguises);
}

static void FollowDisguises();

// On the next tick after one of the game's notices: the disguises it may have ended end.
static void CheckDisguises()
{
    for (int32_t Index = 0; Index < Disguises.Num();)
    {
        if (CheckDisguise(Disguises[Index]))
        {
            ++Index;
        }
        else
        {
            UnbindDisguise(Disguises[Index]);
            Disguises.RemoveAt(static_cast<int32_t>(Index));
        }
    }
    FollowDisguises();
}

static void QueueDisguiseCheck(const UObject* WorldContextObject)
{
    if (Disguises.Num() > 0)
    {
        UFortCheatManager::QueueForNextTick(WorldContextObject, bCheckingDisguises, &CheckDisguises);
    }
}

// The looping timer runs while a disguise needs following, and stops (its rate 0 clears it) once none does.
static void FollowDisguises()
{
    const auto NeedsFollowing = [](const FDisguise& Disguise) { return Disguise.Kind != EDisguiseKind::Prop && Disguise.Controller.Get(); };
    auto Followed = Disguises.FindByPredicate(NeedsFollowing);
    AFortPlayerController* PlayerController = Followed ? Followed->Controller.Get() : nullptr;
    UWorld* World = PlayerController ? PlayerController->GetWorld() : nullptr;
    UWorld* TimerWorld = FollowDisguisesWorld.Get();
    if (World == TimerWorld && (World != nullptr) == FollowDisguisesHandle.IsValid())
    {
        return;
    }
    if (TimerWorld && FollowDisguisesHandle.IsValid())
    {
        TimerWorld->GetTimerManager().ClearTimer(FollowDisguisesHandle);
    }
    FollowDisguisesHandle.Invalidate();
    FollowDisguisesWorld = World;
    if (World)
    {
        World->GetTimerManager().SetTimer(FollowDisguisesHandle, FTimerDelegate::CreateWeakLambda(World, []()
        {
            for (FDisguise& Disguise : Disguises)
            {
                FollowDisguise(Disguise);
            }
        }), FollowInterval, true);
    }
}

// The disguise just added (Disguises.Last()) ends by the game's notices, or the fallback watches it.
static void StartWatchingDisguises()
{
    if (!CanBindDisguises())
    {
        if (!bWatchingDisguises)
        {
            bWatchingDisguises = GameThread::Enqueue(&WatchDisguises);
        }
        return;
    }
    BindDisguise(Disguises.Last());
    FollowDisguises();
}

static void EndDisguiseAt(int32_t Index)
{
    UnbindDisguise(Disguises[Index]);
    Disguises.RemoveAt(static_cast<int32_t>(Index));
    FollowDisguises();
}

// Where the game keeps the classes a disguise usually is: husks and other monsters, the player pawn classes (the
// Ninja's...), world props and containers.
static constexpr const wchar_t* DisguiseDirectories[] = {
    L"/Game/Characters/Enemies/Husk/Blueprints/",
    L"/Game/Characters/Enemies/Smasher/Blueprints/",
    L"/Game/Characters/Enemies/Taker/Blueprints/",
    L"/Game/Characters/Enemies/Flinger/Blueprints/",
    L"/Game/Characters/Enemies/Shielder/Blueprints/",
    L"/Game/Abilities/Player/Pawns/",
    L"/Game/Athena/",
    L"/Game/Building/ActorBlueprints/Prop/",
    L"/Game/Building/ActorBlueprints/Containers/",
};

static FString WithoutClassSuffix(FString Name)
{
    if (Name.ToLower().EndsWith(TEXT("_c"), ESearchCase::CaseSensitive))
    {
        Name = Name.LeftChop(2);
    }
    return Name;
}

// The actor class a disguise names: SpawnActor's lookup, a class of the usual directories before a loaded class
// that only has the name in it.
static UClass* FindDisguiseClass(const FString& Query)
{
    UClass* Found = UFortCheatManager::FindActorClass(Query);
    if (Query[0] == L'/' || (Found && WithoutClassSuffix(Found->GetName()).ToLower().Equals(WithoutClassSuffix(Query).ToLower())))
    {
        return Found;
    }
    for (const wchar_t* Directory : DisguiseDirectories)
    {
        if (UClass* Class = UFortCheatManager::FindActorClass(Directory + WithoutClassSuffix(Query)))
        {
            return Class;
        }
    }
    return Found;
}

static UObject* FindStaticMesh(const FString& Query)
{
    if (!UStaticMeshType::StaticClass())
    {
        return nullptr;
    }
    return Query[0] == L'/' ? LoadQuietly<UStaticMeshType>(Query) : FindObject<UStaticMeshType>(ANY_PACKAGE, *Query);
}

// The mesh an actor class shows, from its class default: a building's StaticMesh, else its root's when that is a
// static mesh component.
static UObject* MeshOfClass(UClass* Class)
{
    AActor* Default = static_cast<AActor*>(Class->GetDefaultObject());
    if (!Default)
    {
        return nullptr;
    }
    if (ABuildingSMActorMesh::StaticClass() && reinterpret_cast<UObject*>(Default)->IsA(ABuildingSMActorMesh::StaticClass()))
    {
        if (UObject* Mesh = static_cast<ABuildingSMActorMesh*>(Default)->StaticMesh)
        {
            return Mesh;
        }
    }
    UObject* Root = reinterpret_cast<UObject*>(Default->GetRootComponent());
    if (Root && UStaticMeshComponentFunctions::StaticClass() && Root->IsA(UStaticMeshComponentFunctions::StaticClass()))
    {
        return static_cast<UStaticMeshComponentFunctions*>(Root)->StaticMesh;
    }
    return nullptr;
}

// The hero whose abilities a player pawn class's disguise brings: the one the player named, else the class's usual
// one (PlayerPawn_Ninja: a Ninja, ...).
static UFortHeroType* HeroForPawnClass(UClass* Class, const FString& Named, FString& OutFound)
{
    if (!Named.IsEmpty())
    {
        return FindHeroType(Named, OutFound);
    }
    const FString ClassName = Class->GetName().ToLower();
    constexpr TPair<const wchar_t*, const wchar_t*> ClassHeroes[] = {
        { L"ninja", L"HID_Ninja_SlashTail_UC_T01" },
        { L"constructor", L"HID_Constructor_HammerTank_UC_T01" },
        { L"outlander", L"HID_Outlander_PunchPhase_UC_T01" },
        { L"commando", L"HID_Commando_GrenadeGun_UC_T01" },
        { L"soldier", L"HID_Commando_GrenadeGun_UC_T01" },
    };
    for (const auto& [Token, Hero] : ClassHeroes)
    {
        if (ClassName.Contains(Token, ESearchCase::CaseSensitive))
        {
            return FindHeroType(Hero, OutFound);
        }
    }
    return nullptr;
}
namespace
{

    class AActorFunctions : public UObject
    {
        DefineUnrealClass(AActor, Engine)
        DefineUFunction(SetOwner)

    public:
        void SetOwner(AActor* NewOwner)
        {
            Reflection::FParams Params(FindStaticFunction_SetOwner());
            Params.Set(L"NewOwner", NewOwner);
            Params.Call(this);
        }
    };
}

// The spawn gives the owner already; AActor::SetOwner when it didn't.
static void OwnByPawn(AActor* Actor, APawn* Original)
{
    if (Actor->GetOwner() != Original && AActorFunctions::FindStaticFunction_SetOwner())
    {
        reinterpret_cast<AActorFunctions*>(Actor)->SetOwner(Original);
    }
}

// A puppet or a prop is owned by the player's hidden pawn (bOwnedByPawn): Owner replicates, so every client can tell
// a disguise and whose it is (ScanDisguises, below), and the owner's connection is the player's.
static AActor* SpawnDisguiseActor(APawn* Original, UClass* Class, const FVector& Location, float Yaw, float Scale, ESpawnActorCollisionHandlingMethod Collision, bool bWithoutAI, bool bOwnedByPawn = false)
{
    FTransform SpawnTransform;
    SpawnTransform.Rotation = FRotator(0.0f, Yaw, 0.0f).Quaternion();
    SpawnTransform.Translation = Location;
    SpawnTransform.Scale3D = FVector(Scale, Scale, Scale);
    AActor* Spawned = UGameplayStatics::BeginDeferredActorSpawnFromClass(Original, Class, SpawnTransform, Collision, bOwnedByPawn ? static_cast<AActor*>(Original) : nullptr);
    // A puppet gets no AI controller: FinishSpawning gives a pawn one when AutoPossessAI says so.
    if (Spawned && bWithoutAI && reinterpret_cast<UObject*>(Spawned)->IsA(APawn::StaticClass()))
    {
        static_cast<APawn*>(Spawned)->AutoPossessAI = 0;
    }
    Spawned = Spawned ? UGameplayStatics::FinishSpawningActor(Spawned, SpawnTransform) : nullptr;
    if (Spawned && Spawned->GetRootComponent() && Scale != 1.0f)
    {
        Spawned->SetActorScale3D(SpawnTransform.Scale3D);
    }
    return Spawned;
}

// A carrier for a mesh: the engine's default pawn, without collision, its mesh component showing the mesh at the
// scale and replicating both.
static AActor* SpawnMeshCarrier(APawn* Owner, UObject* Mesh, const FVector& Location, float Yaw, float Scale)
{
    UClass* CarrierClass = ADefaultPawnType::StaticClass();
    if (!CarrierClass || !ADefaultPawnType::HasMeshComponent() || !UStaticMeshComponentFunctions::FindStaticFunction_SetStaticMesh())
    {
        return nullptr;
    }
    AActor* Carrier = SpawnDisguiseActor(Owner, CarrierClass, Location, Yaw, 1.0f, ESpawnActorCollisionHandlingMethod::AlwaysSpawn, true, true);
    UObject* MeshComponent = Carrier ? static_cast<UObject*>(static_cast<ADefaultPawnType*>(Carrier)->MeshComponent) : nullptr;
    if (!MeshComponent || !static_cast<UStaticMeshComponentFunctions*>(MeshComponent)->SetStaticMesh(Mesh))
    {
        if (Carrier)
        {
            Carrier->K2_DestroyActor();
        }
        return nullptr;
    }
    // The default pawn shows its sphere at 35/160 of its size.
    static_cast<USceneComponentFunctions*>(MeshComponent)->SetRelativeScale3D(FVector(Scale, Scale, Scale));
    static_cast<UActorComponentFunctions*>(MeshComponent)->SetIsReplicated(true);
    return Carrier;
}

// ------------------------------------------------------------------------------------------------------------------
// Skin: cosmetics of the Battle Royale loadout (#1071)
// ------------------------------------------------------------------------------------------------------------------

// The slot of FFortAthenaLoadout a cosmetic goes in: the object property whose class it is (Glider, Pickaxe,
// SkyDiveContrail, Backpack and, where the build has them, MusicPack, ItemWrapOverride, PetSkin...). The outfit
// (Character) goes through the hero instead.
static UObjectProperty* LoadoutSlotFor(UObject* Cosmetic)
{
    UScriptStruct* const Loadout = AFortPlayerControllerAthena::HasCosmeticLoadout() ? FFortAthenaLoadout::StaticStruct() : nullptr;
    UClass* const ItemDefinitionClass = UFortItemDefinition::StaticClass();
    UClass* const CharacterClass = UAthenaCharacterItemDefinition::StaticClass();
    if (!Loadout || !Cosmetic || !ItemDefinitionClass || (CharacterClass && Cosmetic->IsA(CharacterClass)))
    {
        return nullptr;
    }
    for (TFieldIterator<UObjectProperty> It(Loadout); It; ++It)
    {
        UClass* const SlotClass = It->PropertyClass;
        // A slot typed UObject (older builds' contrail and back bling) or UFortItemDefinition takes anything: not one to
        // pick by.
        if (SlotClass && !ItemDefinitionClass->IsChildOf(SlotClass) && Cosmetic->IsA(SlotClass))
        {
            return *It;
        }
    }
    return nullptr;
}

// The primary asset types of the loadout's cosmetics, as the asset manager lists them: each slot class's name without
// "ItemDefinition" or "Definition" (AthenaBackpack, AthenaPickaxe, AthenaGlider, AthenaSkyDiveContrail, AthenaItemWrap).
static TArray<FString> LoadoutCosmeticTypes()
{
    TArray<FString> Types;
    UScriptStruct* const Loadout = AFortPlayerControllerAthena::HasCosmeticLoadout() ? FFortAthenaLoadout::StaticStruct() : nullptr;
    if (!Loadout)
    {
        return Types;
    }
    for (TFieldIterator<UObjectProperty> It(Loadout); It; ++It)
    {
        UClass* const SlotClass = It->PropertyClass;
        FString Type = SlotClass ? SlotClass->GetName() : FString();
        for (const wchar_t* Suffix : { L"ItemDefinition", L"Definition" })
        {
            if (Type.EndsWith(Suffix, ESearchCase::CaseSensitive))
            {
                Type = Type.LeftChop(static_cast<int32_t>(FCString::Strlen(Suffix)));
                break;
            }
        }
        if (Type.StartsWith(TEXT("Athena"), ESearchCase::CaseSensitive) && !Type.Equals(TEXT("AthenaCharacter")) && !Types.Contains(Type))
        {
            Types.Add(Type);
        }
    }
    return Types;
}

// The loadout cosmetic a name means, by the locker's ids (BID_*, Pickaxe_ID_*, Glider_ID_*, Trails_ID_*...) or a path:
// loaded already, else the asset manager's by its exact name, and with bPartial the shortest that has it in its name.
static UObject* FindLoadoutCosmetic(const FString& Query, bool bPartial, FString& OutFound)
{
    if (Query.IsEmpty())
    {
        return nullptr;
    }
    const auto Fits = [](UObject* Object) { return LoadoutSlotFor(Object) ? Object : nullptr; };
    if (Query[0] == L'/')
    {
        UObject* const Object = Fits(LoadQuietly<UFortItemDefinition>(Query));
        OutFound = Object ? Object->GetName() : FString();
        return Object;
    }
    if (UObject* const Loaded = Fits(FindObject<UFortItemDefinition>(ANY_PACKAGE, *Query)))
    {
        OutFound = Loaded->GetName();
        return Loaded;
    }
    UAssetManager* const Manager = GEngine ? static_cast<UAssetManager*>(GEngine->AssetManager) : nullptr;
    if (!Manager)
    {
        return nullptr;
    }
    const FString Wanted = Query.ToLower();
    const FString WantedSimplified = Simplified(Query);
    FString PartialName;
    FString PartialPath;
    for (const FString& Type : LoadoutCosmeticTypes())
    {
        TArray<FAssetData> AssetDataList;
        if (!Manager->GetPrimaryAssetDataList(FName(*Type), AssetDataList))
        {
            continue;
        }
        for (int32_t Index = 0; Index < AssetDataList.Num(); ++Index)
        {
            const FString Name = AssetDataList[Index].AssetName.ToString();
            if (Name.ToLower().Equals(Wanted))
            {
                if (UObject* const Object = Fits(LoadQuietly<UFortItemDefinition>(AssetDataList[Index].ObjectPath.ToString())))
                {
                    OutFound = Name;
                    return Object;
                }
            }
            else if (bPartial && !WantedSimplified.IsEmpty() && Simplified(Name).Contains(WantedSimplified, ESearchCase::CaseSensitive)
                && (PartialName.IsEmpty() || Name.Len() < PartialName.Len()))
            {
                PartialName = Name;
                PartialPath = AssetDataList[Index].ObjectPath.ToString();
            }
        }
    }
    UObject* const Partial = PartialPath.IsEmpty() ? nullptr : Fits(LoadQuietly<UFortItemDefinition>(PartialPath));
    OutFound = Partial ? PartialName : FString();
    return Partial;
}

// The back bling's backpack part on the player state, the one for the player's gender where it has one per gender, as
// AFortPlayerState::ApplyCharacterCustomization puts the favorite back bling's on; it replicates (OnRep_CharacterParts).
static bool WearBackpackParts(AFortPlayerState* PlayerState, UObject* Backpack)
{
    const EFortCustomPartType BackpackType = EFortCustomPartType::GetBackpack();
    UProperty* const PartsProperty = Backpack ? Backpack->GetClass()->FindPropertyByName(FName(L"CharacterParts", FNAME_Find)) : nullptr;
    if (!PlayerState || !PartsProperty || !PlayerState->HasCharacterParts() || !(BackpackType < EFortCustomPartType::GetNumTypes()))
    {
        return false;
    }
    const TArray<UCustomCharacterPart*>& Parts = *reinterpret_cast<const TArray<UCustomCharacterPart*>*>(reinterpret_cast<const uint8_t*>(Backpack) + PartsProperty->GetOffset_ForInternal());
    UCustomCharacterPart* Chosen = nullptr;
    for (UCustomCharacterPart* Part : Parts)
    {
        if (!Part || static_cast<EFortCustomPartType>(Part->CharacterPartType) != BackpackType)
        {
            continue;
        }
        if (!Chosen || (Part->GenderPermitted & PlayerState->CharacterGender) != 0)
        {
            Chosen = Part;
        }
    }
    if (!Chosen)
    {
        return false;
    }
    PlayerState->GetCharacterPart(BackpackType) = Chosen;
    PlayerState->OnRep_CharacterParts();
    PlayerState->ForceNetUpdate();
    return true;
}

// Puts the cosmetic in Slot of the controller's loadout (the one each new pawn copies, so it stays through respawns) and
// of the pawn's, which replicates (OnRep_CustomizationLoadout sets the glider and contrail up on every client). The
// inventory's pickaxe and the back bling's part follow it. Skin remembers what the controller's slot had, for "skin reset".
static void WearLoadoutCosmetic(AFortPlayerControllerAthena* Controller, FSkin* Skin, UObjectProperty* Slot, UObject* Cosmetic)
{
    const int32_t Offset = Slot->GetOffset_ForInternal();
    UObject*& ControllerValue = *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(Controller->GetCosmeticLoadout()) + Offset);
    const FString SlotName = Slot->GetName();
    if (Skin && !Skin->OriginalSlots.ContainsByPredicate([&SlotName](const TPair<FString, FString>& Original) { return Original.Key == SlotName; }))
    {
        Skin->OriginalSlots.Add({ SlotName, ControllerValue ? ControllerValue->GetPathName() : FString() });
    }
    ControllerValue = Cosmetic;

    AFortPlayerPawnAthena* const Pawn = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(Controller->GetPawn()));
    if (Pawn && Pawn->HasCustomizationLoadout())
    {
        *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(Pawn->GetCosmeticLoadout()) + Offset) = Cosmetic;
        Pawn->CallCosmeticLoadoutOnRep();
        Pawn->ForceNetUpdate();
    }

    if (Slot->GetFName() == FName(L"Pickaxe", FNAME_Find))
    {
        Controller->SwapLoadoutPickaxe();
    }
    if (Slot->GetFName() == FName(L"Backpack", FNAME_Find))
    {
        WearBackpackParts(FortPlayerStateOf(Controller), Cosmetic);
        if (Skin)
        {
            Skin->BackpackPath = Cosmetic ? Cosmetic->GetPathName() : FString();
        }
    }
    Controller->ForceNetUpdate();
}

// "skin reset": the loadout slots the cosmetics replaced get back what they had.
static void RestoreLoadoutCosmetics(AFortPlayerControllerAthena* Controller, FSkin& Skin)
{
    UScriptStruct* const Loadout = Controller && AFortPlayerControllerAthena::HasCosmeticLoadout() ? FFortAthenaLoadout::StaticStruct() : nullptr;
    for (const TPair<FString, FString>& Original : Skin.OriginalSlots)
    {
        UProperty* const Property = Loadout ? Loadout->FindPropertyByName(FName(*Original.Key, FNAME_Find)) : nullptr;
        if (Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UObjectProperty))
        {
            WearLoadoutCosmetic(Controller, nullptr, static_cast<UObjectProperty*>(Property), Original.Value.IsEmpty() ? nullptr : LoadQuietly<UFortItemDefinition>(Original.Value));
        }
    }
    Skin.OriginalSlots.Reset();
    Skin.BackpackPath.Reset();
}

void UFortCheatManager::Skin(const FString& Arguments)
{
#if WITH_SERVER_CODE
    const TArray<FString> Words = SplitWords(Arguments);
    if (Words.Num() != 1)
    {
        Reply(TEXT("Usage: skin <HID, CID or cosmetic | reset> (\"skin HID_Ninja_007_R_T01\", \"skin CID_005_Athena_Commando_M_Default\"; in Battle Royale also a back bling, pickaxe, glider, contrail or other locker cosmetic: \"skin BID_004_BlackKnight\", \"skin Pickaxe_ID_011_Medieval\", \"skin Glider_ID_001\", \"skin Trails_ID_001_Disco\"; or its path)"));
        return;
    }
    AFortPlayerController* PlayerController = GetPlayerController();
    AFortPlayerState* PlayerState = FortPlayerStateOf(PlayerController);
    if (!PlayerController || !PlayerState)
    {
        Reply(TEXT("Skin needs a player with a player state"));
        return;
    }
    if (!AFortPlayerState::CanSetHeroType())
    {
        Reply(TEXT("This server can't set a look (AFortPlayerState::SetHeroType wasn't found)"));
        return;
    }
    const FString Query = Words[0];

    if (Query.ToLower().Equals(TEXT("reset")) || Query.ToLower().Equals(TEXT("default")) || Query.ToLower().Equals(TEXT("off")))
    {
        // The player's own look: Battle Royale's hero (SetupHero sets it again), else the hero their pawn plays.
        AFortPlayerControllerAthena* AthenaController = AFortGameModeAthena::GetCurrent(PlayerController) ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(PlayerController)) : nullptr;
        if (FSkin* Chosen = FindSkin(PlayerController); Chosen && AthenaController && AFortPlayerControllerAthena::HasCosmeticLoadout())
        {
            RestoreLoadoutCosmetics(AthenaController, *Chosen);
        }
        Skins.RemoveAll([PlayerController](const FSkin& Skin) { return Skin.Controller.Get() == PlayerController; });
        const UFortHero* Hero = nullptr;
        if (AthenaController && AthenaController->PlaysBattleRoyaleHeroes())
        {
            Hero = AthenaController->SetupHero();
        }
        else if (AFortPlayerPawn* PlayerPawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(PlayerController->GetPawn())))
        {
            UFortHero* PawnHero = PlayerPawn->GetHero();
            if (PawnHero)
            {
                PlayerState->SetHeroType(PawnHero);
            }
            Hero = PawnHero;
        }
        PlayerState->ForceNetUpdate();
        Reply(Hero ? FString::Printf(TEXT("You wear %s again"), *GetNameSafe(Hero->GetHeroTypeBP())) : FString(TEXT("Your own look comes back when you respawn")));
        return;
    }

    // #1071: a cosmetic of Battle Royale's loadout (back bling, pickaxe, glider, contrail...) by its whole name or path,
    // else a hero or outfit, else a cosmetic by part of its name.
    FString Found;
    UFortHeroType* HeroType = nullptr;
    UObject* Cosmetic = FindLoadoutCosmetic(Query, false, Found);
    if (!Cosmetic)
    {
        HeroType = FindHeroType(Query, Found);
    }
    if (!Cosmetic && !HeroType)
    {
        Cosmetic = FindLoadoutCosmetic(Query, true, Found);
    }
    if (Cosmetic)
    {
        AFortPlayerControllerAthena* const AthenaController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(PlayerController));
        UObjectProperty* const Slot = LoadoutSlotFor(Cosmetic);
        if (!AthenaController || !Slot)
        {
            Reply(FString::Printf(TEXT("%s is a Battle Royale cosmetic: only a Battle Royale player can wear it"), *Cosmetic->GetName()));
            return;
        }
        FSkin* Skin = FindSkin(PlayerController);
        if (!Skin)
        {
            Skin = &Skins[Skins.Emplace()];
            Skin->Controller = TWeakObjectPtr<AFortPlayerController>(PlayerController);
        }
        WearLoadoutCosmetic(AthenaController, Skin, Slot, Cosmetic);
        UE_LOG(LogFortDisguise, Log, TEXT("Skin: %s's loadout %s is %s"), *GetNameSafe(PlayerController), *Slot->GetName(), *Cosmetic->GetPathName());
        Reply(FString::Printf(TEXT("Your %s is %s. \"cheat skin reset\" goes back"), *Slot->GetName(), *Cosmetic->GetName()));
        return;
    }
    if (!HeroType)
    {
        Reply(FString::Printf(TEXT("No hero, outfit or cosmetic called '%s' (an HID_*, CID_*, BID_*, Pickaxe_ID_*, Glider_ID_* or Trails_ID_* name, or its path: /Game/Heroes/Ninja/ItemDefinition/HID_Ninja_007_R_T01)"), *Query));
        return;
    }
    UFortHero* Hero = CreateHero(HeroType);
    if (!Hero)
    {
        Reply(FString::Printf(TEXT("Couldn't make a hero of %s"), *HeroType->GetName()));
        return;
    }

    // Only the look (#136): SetHeroType gives the player state the hero's character parts and gender, which replicate to
    // every client (OnRep_CharacterParts puts them on the pawn). The player keeps playing their own hero: its health,
    // shield, perks and abilities.
    PlayerState->SetHeroType(Hero);
    PlayerState->ForceNetUpdate();
    FSkin* Skin = FindSkin(PlayerController);
    if (!Skin)
    {
        Skin = &Skins[Skins.Emplace()];
        Skin->Controller = TWeakObjectPtr<AFortPlayerController>(PlayerController);
    }
    Skin->HeroTypePath = HeroType->GetPathName();
    if (!Skin->BackpackPath.IsEmpty())
    {
        WearBackpackParts(PlayerState, LoadQuietly<UFortItemDefinition>(Skin->BackpackPath));
    }

    const FString Shown = Found.IsEmpty() || Found.ToLower().Equals(HeroType->GetName().ToLower()) ? HeroType->GetName() : FString::Printf(TEXT("%s (%s)"), *Found, *HeroType->GetName());
    UE_LOG(LogFortDisguise, Log, TEXT("Skin: %s wears %s (%s)"), *GetNameSafe(PlayerController), *Shown, *HeroType->GetPathName());
    Reply(FString::Printf(TEXT("You wear %s. \"cheat skin reset\" goes back"), *Shown));
#endif
}

UFortHero* UFortCheatManager::CreateLookHero(UFortHeroType* HeroType)
{
    return HeroType ? CreateHero(HeroType) : nullptr;
}

void UFortCheatManager::ReapplySkin(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    FSkin* Skin = PlayerController ? FindSkin(PlayerController) : nullptr;
    AFortPlayerState* PlayerState = Skin ? FortPlayerStateOf(PlayerController) : nullptr;
    UFortHeroType* HeroType = PlayerState && !Skin->HeroTypePath.IsEmpty() ? LoadQuietly<UFortHeroType>(Skin->HeroTypePath) : nullptr;
    UFortHero* Hero = HeroType && AFortPlayerState::CanSetHeroType() ? CreateHero(HeroType) : nullptr;
    if (Hero)
    {
        PlayerState->SetHeroType(Hero);
        PlayerState->ForceNetUpdate();
        UE_LOG(LogFortDisguise, Log, TEXT("ReapplySkin: %s wears %s again"), *GetNameSafe(PlayerController), *HeroType->GetName());
    }
    // #1071: the chosen back bling over the outfit's (the respawn's ApplyCharacterCustomization put the favorite one on).
    // The other cosmetics are in the controller's loadout, which the new pawn copies.
    if (PlayerState && !Skin->BackpackPath.IsEmpty())
    {
        WearBackpackParts(PlayerState, LoadQuietly<UFortItemDefinition>(Skin->BackpackPath));
    }
#endif
}

void UFortCheatManager::RestoreKeptView(AFortPlayerController* PlayerController, APawn* AcknowledgedPawn)
{
#if WITH_SERVER_CODE
    // The acknowledgement has just set AcknowledgedPawn: the client's restart is behind it, so the view it had before the
    // disguise or possession goes back (PossessForDisguise). An acknowledgement of another pawn ends the wait as well.
    KeptViews.RemoveAll([PlayerController, AcknowledgedPawn](const FKeptView& Kept)
    {
        AFortPlayerController* const Controller = Kept.Controller.Get();
        APawn* const Pawn = Kept.Pawn.Get();
        if (!Controller || !Pawn)
        {
            return true;
        }
        if (Controller != PlayerController)
        {
            return false;
        }
        if (Pawn == AcknowledgedPawn && Controller->GetPawn() == Pawn && static_cast<APawn*>(Controller->AcknowledgedPawn) == Pawn)
        {
            reinterpret_cast<AControllerFunctions*>(Controller)->SetViewRotation(Kept.Rotation);
        }
        return true;
    });
#endif
}

void UFortCheatManager::Disguise(const FString& Arguments)
{
#if WITH_SERVER_CODE
    constexpr float MinScale = 0.05f;
    constexpr float MaxScale = 20.0f;
    const FString Usage = TEXT("Usage: disguise <class, path or static mesh> [scale], a scale from 0.05 to 20 (\"disguise Bathroom_ToiletBowl01\", \"disguise HuskPawn\", \"disguise PlayerPawn_Ninja [HID]\"); \"undisguise\" ends it");
    const TArray<FString> Words = SplitWords(Arguments);
    if (Words.Num() == 0 || Words.Num() > 2)
    {
        Reply(Usage);
        return;
    }
    if (Words[0].ToLower().Equals(TEXT("off")))
    {
        Undisguise(FString());
        return;
    }
    // The second word is a scale, or (a player pawn class) the hero whose abilities it brings.
    float Scale = 1.0f;
    FString NamedHero;
    if (Words.Num() == 2)
    {
        wchar_t* End = nullptr;
        const float Number = static_cast<float>(FCString::Strtod(*Words[1], &End));
        if (End && *End == L'\0')
        {
            if (!FMath::IsFinite(Number) || Number < MinScale || Number > MaxScale)
            {
                Reply(Usage);
                return;
            }
            Scale = Number;
        }
        else
        {
            NamedHero = Words[1];
        }
    }

    AFortPlayerController* PlayerController = GetPlayerController();
    if (!PlayerController || !PlayerController->GetPawn())
    {
        Reply(TEXT("Disguise needs a pawn to disguise"));
        return;
    }
    // #155: the pawn played now is another player's, or this one's own is.
    if (IsInPossession(PlayerController))
    {
        Reply(TEXT("You can't disguise while you control another player's pawn or they control yours (unpossess first)"));
        return;
    }

    // Find what to become first, so a name nothing matches leaves a disguise as it is.
    UClass* Class = FindDisguiseClass(Words[0]);
    UObject* Mesh = Class ? nullptr : FindStaticMesh(Words[0]);
    if (!Class && !Mesh)
    {
        Reply(FString::Printf(TEXT("No class or static mesh called '%s' (give its path, /Game/.../X, to load one that isn't yet)"), *Words[0]));
        return;
    }
    if (Class && !Class->IsChildOf(AActor::StaticClass()))
    {
        Reply(FString::Printf(TEXT("%s isn't an actor class"), *Class->GetPathName()));
        return;
    }
    const bool bPawnClass = Class && Class->IsChildOf(APawn::StaticClass());
    const bool bPlayerPawnClass = bPawnClass && AFortPlayerPawn::StaticClass() && Class->IsChildOf(AFortPlayerPawn::StaticClass());
    if (!NamedHero.IsEmpty() && !bPlayerPawnClass)
    {
        Reply(Usage);
        return;
    }
    if (bPlayerPawnClass && !AFortPlayerController::CanPossess())
    {
        Reply(TEXT("This server can't possess another pawn (AFortPlayerController::Possess wasn't found)"));
        return;
    }
    FString HeroFound;
    UFortHeroType* HeroType = bPlayerPawnClass ? HeroForPawnClass(Class, NamedHero, HeroFound) : nullptr;
    if (!NamedHero.IsEmpty() && !HeroType)
    {
        Reply(FString::Printf(TEXT("No hero called '%s' to bring the abilities of"), *NamedHero));
        return;
    }

    // One disguise at a time: the last one ends first.
    if (FindDisguise(PlayerController))
    {
        Undisguise(FString());
    }
    APawn* Original = PlayerController->GetPawn();
    if (!Original || IsDeadPawn(Original))
    {
        Reply(TEXT("Disguise needs a pawn that is alive"));
        return;
    }
    const FVector Location = ActorLocation(Original);
    const float Yaw = Original->GetActorRotation().Yaw;
    const float Feet = FeetOf(Original);
    const FString Name = Mesh ? Mesh->GetName() : WithoutClassSuffix(Class->GetName());

    FDisguise Disguise;
    Disguise.Controller = TWeakObjectPtr<AFortPlayerController>(PlayerController);
    Disguise.Original = TWeakObjectPtr<APawn>(Original);
    Disguise.Name = Name;
    Disguise.LastLocation = Location;

    if (bPlayerPawnClass)
    {
        // A player pawn class (the Ninja's...) is played: the player possesses it, with its own input, camera and
        // animations, and its hero's perks and abilities go on the player state while it lasts. The player's own pawn
        // waits hidden and follows it, so "undisguise" puts them back where it stands.
        Disguise.Kind = EDisguiseKind::Possessed;
        ParkOriginal(Disguise, Original);
        Disguise.LastFeet = Feet;
        // Facing the way the player looks, which Possess turns the control rotation to.
        AActor* Spawned = SpawnDisguiseActor(Original, Class, Location, FacingYaw(PlayerController, Original), Scale, ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn, false);
        APawn* DisguisePawn = Spawned ? static_cast<APawn*>(Spawned) : nullptr;
        if (!DisguisePawn)
        {
            UnparkOriginal(Disguise, Original);
            Reply(FString::Printf(TEXT("Couldn't spawn %s (an abstract class, or one that can't be spawned here)"), *Class->GetPathName()));
            return;
        }
        AController* PreviousController = DisguisePawn->Controller;
        PossessForDisguise(PlayerController, DisguisePawn);
        if (PlayerController->GetPawn() != DisguisePawn)
        {
            PossessForDisguise(PlayerController, Original);
            DisguisePawn->K2_DestroyActor();
            UnparkOriginal(Disguise, Original);
            Reply(FString::Printf(TEXT("Couldn't take over %s"), *DisguisePawn->GetName()));
            return;
        }
        if (PreviousController && reinterpret_cast<UObject*>(PreviousController) != reinterpret_cast<UObject*>(PlayerController))
        {
            PreviousController->K2_DestroyActor();
        }
        // The player's own pawn, parked, is owned by the disguise (#137): every client can tell it (ScanDisguises) and
        // turn its collision off there too, where the disguise the server drags it along with bumped into it. It is
        // simulated on every client, the player's too, until Possess makes it theirs again.
        OwnByPawn(Original, DisguisePawn);
        Disguise.OriginalRemoteRole = Original->RemoteRole;
        Original->RemoteRole = TEnumAsByte<ENetRole>(ROLE_SimulatedProxy);
        Original->ForceNetUpdate();
        Disguise.Actor = TWeakObjectPtr<AActor>(DisguisePawn);

        // The hero's kits: its perks and abilities (Mantis Leap's double jump, ...) on the player state's ability system.
        // Save the World also gets its gadgets (Crescent Kick, Dragon Slash...) on the quickbar, and the player's own
        // hero's back at the end; Battle Royale's quickbars have no gadget slots.
        int32_t Equipped = 0;
        bool bGadgets = false;
        AFortPlayerState* PlayerState = FortPlayerStateOf(PlayerController);
        UFortHero* Hero = HeroType ? CreateHero(HeroType) : nullptr;
        if (Hero && PlayerState)
        {
            for (UFortAbilityKit* Kit : HeroKits(HeroType, Hero))
            {
                TArray<uint8_t> Handle;
                if (EquipKit(PlayerState, Kit, Handle))
                {
                    Disguise.KitHandles.Add(MoveTemp(Handle));
                    ++Equipped;
                }
            }
            AFortPlayerPawn* OwnPawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Original));
            const TWeakObjectPtr<UFortHero> OwnHero = OwnPawn ? TWeakObjectPtr<UFortHero>(OwnPawn->GetHero()) : TWeakObjectPtr<UFortHero>();
            if (!AFortGameModeAthena::GetCurrent(PlayerController) && OwnHero.IsValid())
            {
                PlayerController->ApplyHeroAbilityKitItems(Hero);
                Disguise.bGaveGadgets = true;
                Disguise.OwnHero = OwnHero;
                bGadgets = true;
            }
        }
        Disguises.Add(MoveTemp(Disguise));
        StartWatchingDisguises();

        UE_LOG(LogFortDisguise, Log, TEXT("Disguise: %s plays %s (%s) with %s's %d kits%s"), *GetNameSafe(PlayerController), *DisguisePawn->GetName(), *Class->GetPathName(),
            HeroType ? *HeroType->GetName() : TEXT("no hero"), Equipped, bGadgets ? TEXT(" and gadgets") : TEXT(""));
        Reply(FString::Printf(TEXT("You are %s%s. Dying as it is a real death. \"cheat undisguise\" to be yourself again"), *Name,
            HeroType ? *FString::Printf(TEXT(", with %s's perks and abilities (%d kits%s)"), *HeroType->GetName(), Equipped, bGadgets ? TEXT(", and its gadgets") : TEXT("; its gadgets need Save the World's gadget slots")) : TEXT("")));
        return;
    }

    if (bPawnClass)
    {
        // Any other pawn (a husk, a Smasher...) is a puppet. A player playing it through Possess can't move it: a pawn's
        // input (MoveForward, MoveRight, the look and the actions) is bound by its own SetupPlayerInputComponent, which
        // only player pawns have (AFortPlayerPawn's, 1.7.2 0x7E74D0), so a possessed husk took no input and the camera
        // turned on its own (#136). The player keeps their own pawn (hidden, still theirs: input, camera, weapons and
        // health), and the puppet, with no AI controller and no collision, stands where it stands and moves at its
        // velocity: every client sees it walk, run and fall with its own animations. It can't attack.
        //
        // The player's own client doesn't take the puppet's position from the server (#137): it arrived a round trip
        // behind the pawn the client predicts, so the puppet trailed and jumped after it, and its capsule, which the
        // client still collided with, pushed the player's pawn about. Owned by the hidden pawn, the puppet is the
        // player's autonomous proxy: the engine sends its movement (ReplicatedMovement, ReplicatedMovementMode:
        // COND_SimulatedOrPhysics and COND_SimulatedOnly, 1.7.2 0x1EC7050) only to the clients it is simulated on, and the
        // player's client sets it on their pawn every frame (FollowPawn). The server attaches it to the pawn too, so the
        // other clients carry it on the pawn as well (MovePuppet, #154).
        Disguise.Kind = EDisguiseKind::Puppet;
        AActor* Puppet = SpawnDisguiseActor(Original, Class, Location, Yaw, Scale, ESpawnActorCollisionHandlingMethod::AlwaysSpawn, true, true);
        if (!Puppet)
        {
            Reply(FString::Printf(TEXT("Couldn't spawn %s (an abstract class, or one that can't be spawned here)"), *Class->GetPathName()));
            return;
        }
        APawn* PuppetPawn = static_cast<APawn*>(Puppet);
        if (AController* AIController = PuppetPawn->Controller)
        {
            AIController->UnPossess();
            AIController->K2_DestroyActor();
        }
        OwnByPawn(Puppet, Original);
        Disguise.PuppetHalfHeight = HalfHeightOf(Puppet);
        Puppet->SetActorEnableCollision(false);
        Puppet->bCanBeDamaged = false;
        if (UCharacterMovementComponent* Movement = MovementOf(PuppetPawn))
        {
            Movement->bRunPhysicsWithNoController = false;
            Movement->SetMovementMode(MOVE_Walking);
        }
        if (Puppet->NetUpdateFrequency < 30.0f)
        {
            Puppet->NetUpdateFrequency = 30.0f;
        }
        Puppet->RemoteRole = TEnumAsByte<ENetRole>(ROLE_AutonomousProxy);
        Original->SetActorHiddenInGame(true);
        HideWeapon(Disguise, Original);
        Original->ForceNetUpdate();
        Disguise.Actor = TWeakObjectPtr<AActor>(Puppet);
        MovePuppet(Disguise, Original, Puppet);
        Disguises.Add(MoveTemp(Disguise));
        StartWatchingDisguises();

        UE_LOG(LogFortDisguise, Log, TEXT("Disguise: %s walks as the puppet %s (%s)"), *GetNameSafe(PlayerController), *Puppet->GetName(), *Class->GetPathName());
        Reply(FString::Printf(TEXT("You are %s: it walks where you walk, with its animations (it can't attack). \"cheat undisguise\" to be seen again"), *Name));
        return;
    }

    // A prop rides on the player's pawn, hidden with its weapon. A class whose root can move (and so follow the player on
    // every client) is spawned as it is; a building prop (a toilet, a tree...) and a plain mesh can't (their roots are
    // static), so their mesh goes on a carrier whose root can. Without collision, so shots go through to the player.
    const FVector AtFeet(Location.X, Location.Y, Feet);
    UObject* ClassMesh = Class ? MeshOfClass(Class) : nullptr;
    AActor* Prop = nullptr;
    bool bCarried = false;
    if (Class && !ClassMesh)
    {
        Prop = SpawnDisguiseActor(Original, Class, AtFeet, Yaw, Scale, ESpawnActorCollisionHandlingMethod::AlwaysSpawn, true, true);
        USceneComponent* Root = Prop ? Prop->GetRootComponent() : nullptr;
        if (Prop && (!Root || Root->Mobility == EComponentMobility::Static))
        {
            Prop->K2_DestroyActor();
            Reply(FString::Printf(TEXT("%s can't move (%s) and shows no mesh Core can carry; pick another (\"disguise Bathroom_ToiletBowl01\")"), *Name, Root ? TEXT("its root is static") : TEXT("it has no root")));
            return;
        }
    }
    else
    {
        Prop = SpawnMeshCarrier(Original, Mesh ? Mesh : ClassMesh, AtFeet, Yaw, Scale);
        bCarried = Prop != nullptr;
    }
    if (!Prop)
    {
        Reply(FString::Printf(TEXT("Couldn't spawn %s (%s)"), *Name, Class && !ClassMesh ? TEXT("an abstract class, or one that can't be spawned here") : TEXT("no carrier for its mesh")));
        return;
    }
    OwnByPawn(Prop, Original);
    Prop->SetActorEnableCollision(false);
    if (!Prop->bReplicates)
    {
        Prop->SetReplicates(true);
    }
    Prop->bReplicateMovement = true;
    Prop->AttachToActor(Original, EAttachmentRule::KeepWorld, EAttachmentRule::KeepWorld, EAttachmentRule::KeepWorld);
    Prop->ForceNetUpdate();

    Original->SetActorHiddenInGame(true);
    HideWeapon(Disguise, Original);
    Original->ForceNetUpdate();
    Disguise.Kind = EDisguiseKind::Prop;
    Disguise.Actor = TWeakObjectPtr<AActor>(Prop);
    Disguises.Add(MoveTemp(Disguise));
    StartWatchingDisguises();

    UE_LOG(LogFortDisguise, Log, TEXT("Disguise: %s is the prop %s (%s%s), attached to %s"), *GetNameSafe(PlayerController), *Prop->GetName(),
        Mesh ? *Mesh->GetPathName() : *Class->GetPathName(), bCarried ? *FString::Printf(TEXT(", its mesh %s on a carrier"), *GetNameSafe(Mesh ? Mesh : ClassMesh)) : TEXT(""), *Original->GetName());
    Reply(FString::Printf(TEXT("You are a %s: you are hidden and it follows you. \"cheat undisguise\" to be seen again"), *Name));
#endif
}

void UFortCheatManager::Undisguise(const FString& Arguments)
{
#if WITH_SERVER_CODE
    AFortPlayerController* PlayerController = GetPlayerController();
    FDisguise* Disguise = PlayerController ? FindDisguise(PlayerController) : nullptr;
    if (!Disguise)
    {
        Reply(TEXT("You aren't disguised"));
        return;
    }

    const FString Name = Disguise->Name;
    bool bEnded = true;
    if (Disguise->Kind == EDisguiseKind::Possessed)
    {
        bEnded = EndPossessedDisguise(*Disguise);
    }
    else
    {
        EndShownDisguise(*Disguise);
    }
    EndDisguiseAt(static_cast<int32_t>(Disguise - Disguises.GetData()));
    Reply(bEnded ? FString::Printf(TEXT("You are no longer disguised as %s"), *Name)
                 : FString::Printf(TEXT("Your own pawn is gone, so you stay %s"), *Name));
#endif
}

// ----------------------------------------------------------------------------------------------------------------------
// "cheat setscale" (#155)
// ----------------------------------------------------------------------------------------------------------------------

#if WITH_SERVER_CODE
namespace
{
    // An actor's scale is its root component's RelativeScale3D (USceneComponent's GetLifetimeReplicatedProps has it,
    // OnRep_Transform; 1.10 0x18F91B0, 2.1 0x1916260; no PreReplication turns it off), which reaches a client only in
    // the actor's first bunch (UPackageMapClient::SerializeNewActor, 1.7.2 0x223ABE0) or while the component replicates:
    // UActorComponent::SetIsReplicated (1.10 0x18927A0, 2.1 0x18AF830) puts it in the actor's ReplicatedComponents
    // (AActor::UpdateReplicatedComponent), and AActor::ReplicateSubobjects (1.10 0x17618C0) sends it with the actor
    // from then on. A pawn's capsule doesn't replicate, so its root replicates after a change and stops again; a client
    // that gets the pawn later spawns it at its scale. Replicating for good would send the owner's own position back to
    // it all the time (RelativeLocation goes along).
    //
    // #185: other players kept the old size until the pawn left and came back into view, while its owner got it. The
    // root stopped replicating after a fixed 3 seconds, whether or not every client's channel for the pawn had sent it
    // by then: a player's own pawn goes first on their connection (APawn::GetNetPriority), another player's waits
    // behind everything else when the connection is saturated, and an update that was lost is sent again
    // (FObjectReplicator::ReceivedNak) only while the component still replicates. Now the root replicates until every
    // connection that has the pawn has sent it at least a second after the change (UActorChannel::LastUpdateTime) and
    // has nothing reliable left unacknowledged (UChannel::NumOutRec: the component's first bunch on a channel is
    // reliable), with the pawn's update forced (ForceNetUpdate) every frame until then.
    struct FScaleReplication
    {
        TWeakObjectPtr<AActor> Actor;
        TWeakObjectPtr<USceneComponent> Root;
        bool bStopReplicating = false;
        double ChangedAt = 0.0;
        double Started = 0.0;
    };
}

static TArray<FScaleReplication> ScaleReplications;
static constexpr double ScaleReplicationMinTime = 3.0;
static constexpr double ScaleReplicationMaxTime = 10.0;
static constexpr double ScaleResendTime = 1.0;

static UNetDriver* GetGameNetDriver(const AActor* Actor)
{
    UWorld* World = Actor ? Actor->GetWorld() : nullptr;
    UNetDriver* NetDriver = World ? World->GetNetDriver() : nullptr;
    return NetDriver && NetDriver->IsServer() ? NetDriver : nullptr;
}

// Whether every client connection that has the actor has sent it since the change, with time for a lost update to
// be sent again, and has had its reliable bunches acknowledged. Viewers and Sent count the connections that have
// the actor and those that are done (#200: the log says which players got the change).
static bool HasEveryConnectionSentScale(AActor* Actor, double ChangedAt, int32_t* Viewers = nullptr, int32_t* Sent = nullptr)
{
    UNetDriver* NetDriver = GetGameNetDriver(Actor);
    if (!NetDriver || Natives::UNetConnection_ActorChannels < 0 || !UActorChannel::HasLastUpdateTime() || Natives::UChannel_NumOutRec < 0)
    {
        return true;
    }
    bool bEvery = true;
    for (UNetConnection* Connection : NetDriver->ClientConnections)
    {
        UActorChannel* Channel = Connection && Connection->State == USOCK_Open ? Connection->ActorChannels.FindRef(Actor) : nullptr;
        if (!Channel || Channel->Closing)
        {
            continue;
        }
        const bool bSent = Channel->LastUpdateTime >= ChangedAt + ScaleResendTime && Channel->NumOutRec <= 0;
        if (Viewers)
        {
            ++*Viewers;
        }
        if (bSent && Sent)
        {
            ++*Sent;
        }
        bEvery &= bSent;
    }
    return bEvery;
}

// Kept as a per-frame check: it waits on the net driver's own state (each connection's channel for the actor, its
// LastUpdateTime and unacknowledged reliable bunches), which the engine keeps without a notice of its own: no engine
// delegate says a connection sent an actor or had a bunch acknowledged (UActorChannel::ReplicateActor and
// UNetConnection::ReceivedAck broadcast nothing, and AActor::PreReplication runs once a frame for every connection
// at once). It forces the actor's net update every frame until every connection has it, from a looping timer on the
// world's timer manager at the server's 30 Hz (UGameEngine::SetServerTickRate), as long as there is a scale to send.
static FTimerHandle ScaleReplicationsHandle;
static TWeakObjectPtr<UWorld> ScaleReplicationsWorld;
static constexpr float ScaleReplicationInterval = 1.0f / 30.0f;

static void StopScaleReplicationTimer()
{
    if (UWorld* World = ScaleReplicationsWorld.Get(); World && ScaleReplicationsHandle.IsValid())
    {
        World->GetTimerManager().ClearTimer(ScaleReplicationsHandle);
    }
    ScaleReplicationsHandle.Invalidate();
    ScaleReplicationsWorld = TWeakObjectPtr<UWorld>();
}

static void TickScaleReplications()
{
    const double Now = FPlatformTime::Seconds();
    ScaleReplications.RemoveAll([Now](const FScaleReplication& Entry)
    {
        AActor* Actor = Entry.Actor.Get();
        USceneComponent* Root = Entry.Root.Get();
        if (!Actor || !Root || Actor->GetRootComponent() != Root)
        {
            return true;
        }
        const double Elapsed = Now - Entry.Started;
        if (Elapsed < ScaleReplicationMinTime || (Elapsed < ScaleReplicationMaxTime && !HasEveryConnectionSentScale(Actor, Entry.ChangedAt)))
        {
            Actor->ForceNetUpdate();
            return false;
        }
        int32_t Viewers = 0;
        int32_t Sent = 0;
        HasEveryConnectionSentScale(Actor, Entry.ChangedAt, &Viewers, &Sent);
        if (Entry.bStopReplicating)
        {
            reinterpret_cast<UActorComponentFunctions*>(Root)->SetIsReplicated(false);
        }
        const FVector Scale = Actor->GetActorScale3D();
        UE_LOG(LogFortDisguise, Log, TEXT("SetScale: %s's root %s replicated its scale (%g x %g x %g) for %lld ms; %d of the %d players who have it were sent it"),
            *GetNameSafe(Actor), *GetNameSafe(Root), Scale.X, Scale.Y, Scale.Z,
            static_cast<long long>(Elapsed * 1000.0), Sent, Viewers);
        return true;
    });
    if (ScaleReplications.Num() == 0)
    {
        StopScaleReplicationTimer();
    }
}

// The timer on the actor's world, unless it runs there already.
static void StartScaleReplicationTimer(AActor* Actor)
{
    UWorld* World = Actor ? Actor->GetWorld() : nullptr;
    if (!World || (ScaleReplicationsWorld.Get() == World && ScaleReplicationsHandle.IsValid()))
    {
        return;
    }
    StopScaleReplicationTimer();
    ScaleReplicationsWorld = World;
    World->GetTimerManager().SetTimer(ScaleReplicationsHandle, FTimerDelegate::CreateWeakLambda(World, []() { TickScaleReplications(); }), ScaleReplicationInterval, true);
}

static void ReplicateScale(AActor* Actor)
{
    USceneComponent* Root = Actor->GetRootComponent();
    UActorComponentFunctions* Component = reinterpret_cast<UActorComponentFunctions*>(Root);
    UNetDriver* NetDriver = GetGameNetDriver(Actor);
    const double ChangedAt = NetDriver ? NetDriver->Time : 0.0;
    const auto Known = ScaleReplications.FindByPredicate([Root](const FScaleReplication& Entry) { return Entry.Root.Get() == Root; });
    if (Known)
    {
        Known->ChangedAt = ChangedAt;
        Known->Started = FPlatformTime::Seconds();
    }
    else if (Root && UActorComponentFunctions::FindStaticFunction_SetIsReplicated() && UActorComponentFunctions::HasReplicatesFlag())
    {
        // A root that replicates already keeps doing so; the entry still forces the pawn's updates until every
        // client has the change.
        const bool bStopReplicating = !Component->bReplicates;
        if (bStopReplicating)
        {
            Component->SetIsReplicated(true);
        }
        ScaleReplications.Add({ TWeakObjectPtr<AActor>(Actor), TWeakObjectPtr<USceneComponent>(Root), bStopReplicating, ChangedAt, FPlatformTime::Seconds() });
        StartScaleReplicationTimer(Actor);
    }
    else if (!Known)
    {
        UE_LOG(LogFortDisguise, Warning, TEXT("SetScale: %s's root %s can't replicate here (SetIsReplicated %s, bReplicates %s): only a client that gets the pawn anew sees its scale"),
            *GetNameSafe(Actor), *GetNameSafe(Root), UActorComponentFunctions::FindStaticFunction_SetIsReplicated() ? TEXT("found") : TEXT("missing"),
            UActorComponentFunctions::HasReplicatesFlag() ? TEXT("found") : TEXT("missing"));
    }
    Actor->ForceNetUpdate();
}
#endif

void UFortCheatManager::SetScale(const FString& Arguments)
{
#if WITH_SERVER_CODE
    // PongooDev/Core's SetScale (#155), per axis too: the pawn's root (its capsule, which the mesh and everything else on
    // the pawn hang from) takes the scale, so its collision and movement scale with it on the server and, once the root
    // has replicated (ReplicateScale), on every client; the pawn moves up or down by what its capsule grew or shrank,
    // so its feet stay on the floor. Until it respawns.
    constexpr float MinScale = 0.1f;
    constexpr float MaxScale = 10.0f;
    const TArray<FString> Words = SplitWords(Arguments);
    const bool bReset = Words.Num() == 1 && (Words[0].ToLower().Equals(TEXT("reset")) || Words[0].ToLower().Equals(TEXT("off")));
    float Scale[3] = { 1.0f, 1.0f, 1.0f };
    bool bValid = bReset || Words.Num() == 1 || Words.Num() == 3;
    for (int32_t Index = 0; bValid && !bReset && Index < Words.Num(); ++Index)
    {
        wchar_t* End = nullptr;
        const float Value = static_cast<float>(FCString::Strtod(*Words[Index], &End));
        bValid = End && End != *Words[Index] && *End == L'\0' && FMath::IsFinite(Value) && Value >= MinScale && Value <= MaxScale;
        Scale[Index] = Value;
    }
    if (bValid && !bReset && Words.Num() == 1)
    {
        Scale[1] = Scale[0];
        Scale[2] = Scale[0];
    }
    AFortPlayerController* PlayerController = GetPlayerController();
    APawn* Pawn = PlayerController ? PlayerController->GetPawn() : nullptr;
    if (!bValid)
    {
        const FVector Current = Pawn ? Pawn->GetActorScale3D() : FVector(1.0f, 1.0f, 1.0f);
        Reply(FString::Printf(TEXT("Your scale is %g x %g x %g. Usage: setscale <x> [y z] | reset, 0.1 to 10 (\"setscale 2\" doubles your size, \"setscale 1 1 3\" makes you tall)"),
            Current.X, Current.Y, Current.Z));
        return;
    }
    if (!Pawn || !Pawn->GetRootComponent())
    {
        Reply(TEXT("You have no pawn to scale"));
        return;
    }

    const float OldHalfHeight = HalfHeightOf(Pawn);
    Pawn->SetActorScale3D(FVector(Scale[0], Scale[1], Scale[2]));
    const float NewHalfHeight = HalfHeightOf(Pawn);
    // TeleportTo moves it out of anything a bigger capsule now stands in, or leaves it where it is when nothing fits.
    if (FMath::Abs(NewHalfHeight - OldHalfHeight) > 0.5f)
    {
        FVector Location = Pawn->GetTransform().GetLocation();
        Location.Z += NewHalfHeight - OldHalfHeight;
        Pawn->TeleportTo(Location, Pawn->GetActorRotation());
    }
    ReplicateScale(Pawn);
    UE_LOG(LogFortDisguise, Log, TEXT("SetScale: %s's %s at %g x %g x %g"), *GetNameSafe(PlayerController), *GetNameSafe(Pawn), Scale[0], Scale[1], Scale[2]);
    Reply(bReset ? FString(TEXT("Your size is your own again"))
                 : Words.Num() == 1 ? FString::Printf(TEXT("Scale set to %g (setscale reset: your own size; a respawn resets it too)"), Scale[0])
                                     : FString::Printf(TEXT("Scale set to %g x %g x %g (setscale reset: your own size; a respawn resets it too)"), Scale[0], Scale[1], Scale[2]));
#endif
}

// ----------------------------------------------------------------------------------------------------------------------
// "cheat possessplayer" and "cheat unpossess" (#155)
// ----------------------------------------------------------------------------------------------------------------------

#if WITH_SERVER_CODE
namespace
{
    // The look a player state gives the pawn it plays (SetHeroType's): its character parts and gender.
    struct FLook
    {
        TArray<UCustomCharacterPart*> Parts;
        uint8_t Gender = 0;
    };

    // One player (the possessor) playing another's (the owner's) pawn. The possessor's own pawn is parked the way a
    // player pawn disguise parks it (hidden, without collision or movement, invulnerable, simulated on its client), but
    // where it stood: "unpossess" puts them back there. The owner's controller lets go of its pawn and spectates it the
    // way the game spectates a teammate, so they watch what the possessor does with it. The possessed pawn can't be
    // damaged meanwhile: its death would be the possessor's (the game ends whoever controls a dying pawn), not its
    // owner's.
    struct FPossession
    {
        TWeakObjectPtr<AFortPlayerController> Possessor;
        TWeakObjectPtr<AFortPlayerController> Owner;
        TWeakObjectPtr<APawn> OwnPawn;
        TWeakObjectPtr<APawn> Possessed;
        // How the possessor's own pawn was before it was parked (ParkOriginal's and UnparkOriginal's).
        FDisguise Parking;
        ENetRole OwnRemoteRole = ROLE_AutonomousProxy;
        bool bPossessedCanBeDamaged = true;
        FString OwnerName;
        FString PossessorName;
        ULONGLONG NextViewCheck = 0;
        // The actors whose OnDestroyed (and a pawn's OnDied) tell the possessor's cheat manager (BindPossession): both
        // controllers, the possessed pawn and the possessor's parked one.
        TWeakObjectPtr<UFortCheatManager> CheatManager;
        TArray<TWeakObjectPtr<AActor>> BoundActors;
        // The possessor's own look, given back when the possession ends: meanwhile their player state (which the pawn
        // takes) wears the owner's.
        TOptional<FLook> PossessorLook;
        bool bOwnerSpectating = false;
    };
}

static TArray<FPossession> Possessions;
static bool bWatchingPossessions = false;
static constexpr ULONGLONG PossessionViewCheckMs = 1000;

static FLook LookOf(AFortPlayerState* PlayerState)
{
    FLook Look;
    const EFortCustomPartType NumTypes = EFortCustomPartType::GetNumTypes();
    for (uint8_t PartType = 0; NumTypes != Reflection::InvalidEnumValue && PartType < NumTypes; ++PartType)
    {
        Look.Parts.Add(PlayerState->GetCharacterPart(EFortCustomPartType{ PartType }));
    }
    Look.Gender = PlayerState->CharacterGender;
    return Look;
}

// The player state's parts replicate to every client, whose OnRep_CharacterParts dresses the pawn it plays; the
// server dresses its own copy of the pawn the same way (its mesh and anim class).
static void Wear(AFortPlayerState* PlayerState, const FLook& Look)
{
    for (int32_t PartType = 0; PartType < Look.Parts.Num(); ++PartType)
    {
        PlayerState->GetCharacterPart(EFortCustomPartType{ static_cast<uint8_t>(PartType) }) = Look.Parts[PartType];
    }
    PlayerState->CharacterGender = Look.Gender;
    PlayerState->OnRep_CharacterParts();
    PlayerState->ForceNetUpdate();
}

// AController::StateName (NAME_Playing, NAME_Spectating, ...), which APlayerController's ChangeState sets.
static FName* StateNameOf(AController* Controller)
{
    static const int32_t Offset = []
    {
        const UProperty* Property = AController::StaticClass() ? AController::StaticClass()->FindPropertyByName(FName(L"StateName", FNAME_Find)) : nullptr;
        return Property ? Property->GetOffset_ForInternal() : -1;
    }();
    return Controller && Offset >= 0 ? reinterpret_cast<FName*>(reinterpret_cast<uint8_t*>(Controller) + Offset) : nullptr;
}

// The client's controller goes to that state (APlayerController::ClientGotoState).
static void ClientGotoState(AFortPlayerController* PlayerController, const wchar_t* State)
{
    Reflection::FParams Params(FindObject<UFunction>(nullptr, L"/Script/Engine.PlayerController:ClientGotoState"), true);
    if (Params.Set(L"NewState", FName(State)))
    {
        Params.Call(PlayerController);
    }
}

static FString PlayerNameOf(AController* Controller)
{
    APlayerState* PlayerState = Controller ? static_cast<APlayerState*>(Controller->PlayerState) : nullptr;
    return PlayerState ? PlayerState->GetPlayerName() : GetNameSafe(Controller);
}

static FPossession* FindPossession(const AFortPlayerController* PlayerController, bool bAsPossessor)
{
    auto Found = Possessions.FindByPredicate([PlayerController, bAsPossessor](const FPossession& Possession)
    {
        return (bAsPossessor ? Possession.Possessor.Get() : Possession.Owner.Get()) == PlayerController;
    });
    return Found;
}

// The controller's view (its camera manager's view target, sent to its client), through
// APlayerController::SetViewTargetWithBlend.
static void SetViewTarget(AFortPlayerController* PlayerController, AActor* Target)
{
    Reflection::FParams Params(FindObject<UFunction>(nullptr, L"/Script/Engine.PlayerController:SetViewTargetWithBlend"), true);
    if (Params.Set(L"NewViewTarget", Target))
    {
        Params.Call(PlayerController);
    }
}

static AActor* ViewTargetOf(AFortPlayerController* PlayerController)
{
    Reflection::FParams Params(FindObject<UFunction>(nullptr, L"/Script/Engine.Controller:GetViewTarget"), true);
    return Params.Call(PlayerController) ? Params.Take<AActor*>(L"ReturnValue") : nullptr;
}

// The client's camera views the actor (APlayerController::ClientSetViewTarget). The server's camera manager sends it
// only when its own view target changes; the same target again changes nothing on the client.
static void ClientSetViewTarget(AFortPlayerController* PlayerController, AActor* Target)
{
    Reflection::FParams Params(FindObject<UFunction>(nullptr, L"/Script/Engine.PlayerController:ClientSetViewTarget"), true);
    if (Params.Set(L"A", Target))
    {
        Params.Call(PlayerController);
    }
}

// #155: the owner watched their pawn from where they stood. They spectate it now the way Battle Royale spectates a
// teammate (AFortPlayerControllerAthena::SpectateOnDeath, 1.9 0x438550): the controller goes to the Spectating
// state on the server and its client, then views the pawn (SetViewTarget and ClientSetViewTarget). A client still
// "Playing" without a pawn kept its camera where it was. The server's state is the controller's StateName (what
// ChangeState sets; a remote controller's BeginSpectatingState spawns nothing on the server), so the spectator
// location its client sends is taken and the client isn't sent back to Playing; Possess puts both back to Playing.
static void SpectatePawn(AFortPlayerController* PlayerController, APawn* Pawn)
{
    if (FName* StateName = StateNameOf(PlayerController))
    {
        *StateName = FName(L"Spectating");
    }
    ClientGotoState(PlayerController, L"Spectating");
    SetViewTarget(PlayerController, Pawn);
    ClientSetViewTarget(PlayerController, Pawn);
}

// A spectating owner left without a pawn (none to give back, none restarted) plays again.
static void StopSpectating(AFortPlayerController* PlayerController)
{
    FName* StateName = StateNameOf(PlayerController);
    if (!PlayerController || PlayerController->GetPawn() || !StateName || *StateName != FName(L"Spectating"))
    {
        return;
    }
    *StateName = FName(L"Playing");
    ClientGotoState(PlayerController, L"Playing");
    SetViewTarget(PlayerController, PlayerController);
}

// A player left without a pawn by a possession that couldn't give theirs back gets a new one, the way the game mode
// starts every player (not while the aircraft takes everyone: it gives them their pawn when they jump).
static void RestartWithoutPawn(AFortPlayerController* PlayerController)
{
    UWorld* World = PlayerController && !PlayerController->GetPawn() && !IsInAircraftPhase(PlayerController) ? PlayerController->GetWorld() : nullptr;
    AGameModeBase* GameMode = World ? World->GetAuthGameMode() : nullptr;
    if (GameMode)
    {
        GameMode->RestartPlayer(PlayerController);
    }
}

// Ends the possession: the possessor plays their own pawn again where it waited, and the owner theirs (as it is
// now, where the possessor left it). What is gone is dealt with: the possessed pawn without an owner goes, an owner
// left without their pawn gets a new one, a parked pawn whose player left goes.
static void EndPossession(FPossession& Possession)
{
    AFortPlayerController* Possessor = Possession.Possessor.Get();
    AFortPlayerController* Owner = Possession.Owner.Get();
    APawn* OwnPawn = Possession.OwnPawn.Get();
    APawn* Possessed = Possession.Possessed.Get();
    const bool bPossessedAlive = Possessed && !IsDeadPawn(Possessed);
    if (Possessed)
    {
        Possessed->bCanBeDamaged = Possession.bPossessedCanBeDamaged;
    }

    // A possessor who has a pawn of another kind now (a respawn) keeps it; their parked one goes.
    APawn* const PossessorPawn = Possessor ? Possessor->GetPawn() : nullptr;
    const bool bPossessorElsewhere = PossessorPawn && PossessorPawn != Possessed && PossessorPawn != OwnPawn;
    if (OwnPawn && Possessor && !IsDeadPawn(OwnPawn) && !bPossessorElsewhere)
    {
        OwnPawn->RemoteRole = TEnumAsByte<ENetRole>(Possession.OwnRemoteRole);
        if (PossessorPawn != OwnPawn)
        {
            PossessForDisguise(Possessor, OwnPawn);
        }
        UnparkOriginal(Possession.Parking, OwnPawn);
    }
    else
    {
        if (Possessor && Possessed && Possessor->GetPawn() == Possessed)
        {
            Possessor->UnPossess();
        }
        if (OwnPawn && (!OwnPawn->Controller || static_cast<AController*>(OwnPawn->Controller) == static_cast<AController*>(Possessor)) && PossessorPawn != OwnPawn)
        {
            OwnPawn->K2_DestroyActor();
        }
        RestartWithoutPawn(Possessor);
    }

    if (Owner && bPossessedAlive && !Owner->GetPawn())
    {
        if (AController* Holder = Possessed->Controller)
        {
            Holder->UnPossess();
        }
        PossessForDisguise(Owner, Possessed);
    }
    else
    {
        if (Possessed && !Possessed->Controller && (!Owner || Owner->GetPawn()))
        {
            Possessed->K2_DestroyActor();
        }
        RestartWithoutPawn(Owner);
    }
    // Possess put the owner back to Playing; one left without a pawn stops spectating here.
    if (Possession.bOwnerSpectating)
    {
        StopSpectating(Owner);
    }

    // The possessor's player state wears their own look again (their pawn, and any they get later, takes it).
    AFortPlayerState* PossessorState = Possession.PossessorLook ? FortPlayerStateOf(Possessor) : nullptr;
    if (PossessorState)
    {
        Wear(PossessorState, Possession.PossessorLook.GetValue());
    }
    UE_LOG(LogFortDisguise, Log, TEXT("PossessPlayer: %s gave %s's pawn %s back (own pawn %s)"), *Possession.PossessorName, *Possession.OwnerName,
        *GetNameSafe(Possessed), *GetNameSafe(OwnPawn));
}

static bool IsPlayingPossession(const FPossession& Possession)
{
    AFortPlayerController* Possessor = Possession.Possessor.Get();
    AFortPlayerController* Owner = Possession.Owner.Get();
    APawn* Possessed = Possession.Possessed.Get();
    return Possessor && Owner && Possessed && !IsDeadPawn(Possessed) && Possessor->GetPawn() == Possessed && !Owner->GetPawn();
}

// The owner keeps watching their pawn: the server's view target back on the pawn if anything moved it, and the
// client's told again (a client that already views the pawn ignores it, one that lost it views it again: it took the
// pawn before the pawn's new state reached it, or a spectator input moved it).
static void KeepPossessionView(FPossession& Possession)
{
    if (!IsPlayingPossession(Possession))
    {
        return;
    }
    AFortPlayerController* Owner = Possession.Owner.Get();
    APawn* Possessed = Possession.Possessed.Get();
    Possession.Parking.LastLocation = ActorLocation(Possessed);
    if (ViewTargetOf(Owner) != static_cast<AActor*>(Possessed))
    {
        SetViewTarget(Owner, Possessed);
    }
    ClientSetViewTarget(Owner, Possessed);
}

// A possession whose possessor, owner or pawn went (left the game, died, respawned, the aircraft) ends. Returns false
// when it ended.
static bool CheckPossession(FPossession& Possession)
{
    AFortPlayerController* Possessor = Possession.Possessor.Get();
    AFortPlayerController* Owner = Possession.Owner.Get();
    APawn* Possessed = Possession.Possessed.Get();
    if (IsPlayingPossession(Possession))
    {
        return true;
    }

    const FString Why = !Possessor ? FString::Printf(TEXT("%s left"), *Possession.PossessorName)
        : !Owner ? FString::Printf(TEXT("%s left"), *Possession.OwnerName)
        : !Possessed ? FString::Printf(TEXT("%s's pawn is gone"), *Possession.OwnerName)
        : IsDeadPawn(Possessed) ? FString::Printf(TEXT("%s's pawn died"), *Possession.OwnerName)
        : FString(TEXT("one of you has another pawn now"));
    EndPossession(Possession);
    if (Possessor)
    {
        Tell(Possessor, FString::Printf(TEXT("You no longer control %s's pawn: %s"), *Possession.OwnerName, *Why));
    }
    if (Owner)
    {
        Tell(Owner, FString::Printf(TEXT("%s no longer controls your pawn: %s"), *Possession.PossessorName, *Why));
    }
    return false;
}

// possessplayer is Core's own, as disguises are. Its ends come from the game's notices, as a disguise's do: both
// controllers, the possessed pawn and the possessor's parked one tell the possessor's cheat manager when they are
// destroyed (someone left, the aircraft) or a pawn dies (AActor::OnDestroyed, AFortPawn::OnDied), and
// AFortPlayerController::Possess when either player takes another pawn (a respawn). Each has CheckPossession run on
// the next tick. The owner's view is checked again every second, from a looping timer on the world's timer manager.
static UFunction* PossessionActorDestroyed = nullptr;
static UFunction* PossessionPawnDied = nullptr;
static bool bCheckingPossessions = false;
static FTimerHandle PossessionViewHandle;
static TWeakObjectPtr<UWorld> PossessionViewWorld;
static constexpr float PossessionViewCheckInterval = static_cast<float>(PossessionViewCheckMs) / 1000.0f;

static bool CanBindPossessions()
{
    return PossessionActorDestroyed && PossessionPawnDied && AActor::HasOnDestroyed() && AFortPawn::HasOnDied();
}

static void BindPossession(FPossession& Possession)
{
    UFortCheatManager* CheatManager = CheatManagerOf(Possession.Possessor.Get());
    Possession.CheatManager = CheatManager;
    for (AActor* Actor : { static_cast<AActor*>(Possession.Possessor.Get()), static_cast<AActor*>(Possession.Owner.Get()), static_cast<AActor*>(Possession.Possessed.Get()),
             static_cast<AActor*>(Possession.OwnPawn.Get()) })
    {
        BindActorEnds(CheatManager, Actor, PossessionActorDestroyed, PossessionPawnDied, nullptr, Possession.BoundActors);
    }
}

static void UnbindPossession(FPossession& Possession)
{
    UnbindActorEnds(Possession.CheatManager.Get(), PossessionActorDestroyed, PossessionPawnDied, nullptr, Possession.BoundActors);
}

// The fallback, where CanBindPossessions fails: the game's notices for a possession's end are AActor::OnDestroyed and
// AFortPawn::OnDied, and a build without one of them (or where Core's natives for them couldn't be added to the cheat
// manager) has nothing to call. Then every frame each possession is checked, and its owner's view every
// PossessionViewCheckMs.
static void WatchPossessions()
{
    const ULONGLONG Now = GetTickCount64();
    for (int32_t Index = 0; Index < Possessions.Num();)
    {
        FPossession& Possession = Possessions[Index];
        if (!CheckPossession(Possession))
        {
            Possessions.RemoveAt(static_cast<int32_t>(Index));
            continue;
        }
        Possession.Parking.LastLocation = ActorLocation(Possession.Possessed.Get());
        if (Now >= Possession.NextViewCheck)
        {
            Possession.NextViewCheck = Now + PossessionViewCheckMs;
            KeepPossessionView(Possession);
        }
        ++Index;
    }
    bWatchingPossessions = Possessions.Num() > 0 && GameThread::Enqueue(&WatchPossessions);
}

// The view timer runs while there is a possession, and stops (its rate 0 clears it) once there is none.
static void KeepPossessionViews()
{
    AFortPlayerController* Possessor = Possessions.Num() == 0 ? nullptr : Possessions[0].Possessor.Get();
    UWorld* World = Possessor ? Possessor->GetWorld() : nullptr;
    UWorld* TimerWorld = PossessionViewWorld.Get();
    if (World == TimerWorld && (World != nullptr) == PossessionViewHandle.IsValid())
    {
        return;
    }
    if (TimerWorld && PossessionViewHandle.IsValid())
    {
        TimerWorld->GetTimerManager().ClearTimer(PossessionViewHandle);
    }
    PossessionViewHandle.Invalidate();
    PossessionViewWorld = World;
    if (World)
    {
        World->GetTimerManager().SetTimer(PossessionViewHandle, FTimerDelegate::CreateWeakLambda(World, []()
        {
            for (FPossession& Possession : Possessions)
            {
                KeepPossessionView(Possession);
            }
        }), PossessionViewCheckInterval, true);
    }
}

// On the next tick after one of the game's notices: the possessions it may have ended end.
static void CheckPossessions()
{
    for (int32_t Index = 0; Index < Possessions.Num();)
    {
        if (CheckPossession(Possessions[Index]))
        {
            ++Index;
        }
        else
        {
            UnbindPossession(Possessions[Index]);
            Possessions.RemoveAt(static_cast<int32_t>(Index));
        }
    }
    KeepPossessionViews();
}

static void QueuePossessionCheck(const UObject* WorldContextObject)
{
    if (Possessions.Num() > 0)
    {
        UFortCheatManager::QueueForNextTick(WorldContextObject, bCheckingPossessions, &CheckPossessions);
    }
}

// The possession just added (Possessions.Last()) ends by the game's notices, or the fallback watches it.
static void StartWatchingPossessions()
{
    if (!CanBindPossessions())
    {
        if (!bWatchingPossessions)
        {
            bWatchingPossessions = GameThread::Enqueue(&WatchPossessions);
        }
        return;
    }
    BindPossession(Possessions.Last());
    KeepPossessionViews();
}

static void EndPossessionAt(int32_t Index)
{
    UnbindPossession(Possessions[Index]);
    Possessions.RemoveAt(static_cast<int32_t>(Index));
    KeepPossessionViews();
}
#endif

// Context, for each of these: the cheat manager of the player whose disguise or possession the actor is part of. The game
// is still in the middle of what it broadcast for (the actor's destruction, the pawn's death, the weapon's equip), so the
// check runs on the next tick.
DEFINE_FUNCTION(UFortCheatManager::execHandleDisguiseActorDestroyed)
{
    P_FINISH;
    P_NATIVE_BEGIN;
#if WITH_SERVER_CODE
    QueueDisguiseCheck(Context);
#endif
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execHandleDisguisePawnDied)
{
    P_FINISH;
    P_NATIVE_BEGIN;
#if WITH_SERVER_CODE
    QueueDisguiseCheck(Context);
#endif
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execHandleDisguiseWeaponEquipped)
{
    P_FINISH;
    P_NATIVE_BEGIN;
#if WITH_SERVER_CODE
    // The hidden pawn's new weapon is hidden too (CheckDisguise's HideWeapon).
    QueueDisguiseCheck(Context);
#endif
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execHandlePossessionActorDestroyed)
{
    P_FINISH;
    P_NATIVE_BEGIN;
#if WITH_SERVER_CODE
    QueuePossessionCheck(Context);
#endif
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager::execHandlePossessionPawnDied)
{
    P_FINISH;
    P_NATIVE_BEGIN;
#if WITH_SERVER_CODE
    QueuePossessionCheck(Context);
#endif
    P_NATIVE_END;
}

void UFortCheatManager::HookDisguiseNatives()
{
#if WITH_SERVER_CODE
    DisguiseActorDestroyed = AddDelegateNative(StaticClass(), L"HandleDisguiseActorDestroyed", &execHandleDisguiseActorDestroyed, AActor::StaticClass(), L"OnDestroyed");
    DisguisePawnDied = AddDelegateNative(StaticClass(), L"HandleDisguisePawnDied", &execHandleDisguisePawnDied, AFortPawn::StaticClass(), L"OnDied");
    DisguiseWeaponEquipped = AddDelegateNative(StaticClass(), L"HandleDisguiseWeaponEquipped", &execHandleDisguiseWeaponEquipped, AFortPawn::StaticClass(), L"OnWeaponEquippedDelegate");
    PossessionActorDestroyed = AddDelegateNative(StaticClass(), L"HandlePossessionActorDestroyed", &execHandlePossessionActorDestroyed, AActor::StaticClass(), L"OnDestroyed");
    PossessionPawnDied = AddDelegateNative(StaticClass(), L"HandlePossessionPawnDied", &execHandlePossessionPawnDied, AFortPawn::StaticClass(), L"OnDied");
#endif
}

void UFortCheatManager::OnPossessedForDisguises(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    if (!PlayerController)
    {
        return;
    }
    if (FindDisguise(PlayerController) && CanBindDisguises())
    {
        QueueDisguiseCheck(PlayerController);
    }
    if ((FindPossession(PlayerController, true) || FindPossession(PlayerController, false)) && CanBindPossessions())
    {
        QueuePossessionCheck(PlayerController);
    }
#endif
}

bool UFortCheatManager::IsInPossession(const AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    return PlayerController && (FindPossession(PlayerController, true) || FindPossession(PlayerController, false));
#else
    return false;
#endif
}

void UFortCheatManager::PossessPlayer(const FString& Arguments)
{
#if WITH_SERVER_CODE
    FString Name;
    for (const FString& Word : SplitWords(Arguments))
    {
        Name += (Name.IsEmpty() ? TEXT("") : TEXT(" ")) + Word;
    }
    if (Name.Len() > 2 && Name[0] == L'/' && Name[Name.Len() - 1] == L'/')
    {
        Name = Name.Mid(1, Name.Len() - 2);
    }
    if (Name.IsEmpty())
    {
        Reply(TEXT("Usage: possessplayer <player>, their name or its start (\"possessplayer Bob\"): you control their pawn while they watch; \"unpossess\" gives it back"));
        return;
    }
    AFortPlayerController* PlayerController = GetPlayerController();
    if (!PlayerController)
    {
        return;
    }
    if (!AFortPlayerController::CanPossess())
    {
        Reply(TEXT("This server can't possess another pawn (AFortPlayerController::Possess wasn't found)"));
        return;
    }
    if (FPossession* Possessed = FindPossession(PlayerController, false))
    {
        Reply(FString::Printf(TEXT("%s controls your pawn: you can't take another until they give it back"), *Possessed->PossessorName));
        return;
    }
    if (FindDisguise(PlayerController))
    {
        Reply(TEXT("You're disguised: undisguise first"));
        return;
    }
    FString Error;
    AFortPlayerController* Owner = FindCheatTarget(PlayerController, FString(*Name), Error);
    if (!Owner)
    {
        Reply(Error);
        return;
    }
    const FString OwnerName = PlayerNameOf(Owner);
    if (Owner == PlayerController)
    {
        Reply(TEXT("That's you"));
        return;
    }
    if (FPossession* Current = FindPossession(Owner, true); Current || FindPossession(Owner, false))
    {
        Reply(FString::Printf(TEXT("%s is in a possession already (%s); try again once it ends"), *OwnerName,
            Current ? *FString::Printf(TEXT("they control %s's pawn"), *Current->OwnerName) : TEXT("someone controls their pawn")));
        return;
    }
    if (FindDisguise(Owner))
    {
        Reply(FString::Printf(TEXT("%s is disguised: they (or \"undisguise /%s/\") have to undisguise first"), *OwnerName, *OwnerName));
        return;
    }

    // Possessing someone else first gives the last one back.
    if (FPossession* Previous = FindPossession(PlayerController, true))
    {
        const FString PreviousName = Previous->OwnerName;
        AFortPlayerController* PreviousOwner = Previous->Owner.Get();
        EndPossession(*Previous);
        EndPossessionAt(static_cast<int32_t>(Previous - Possessions.GetData()));
        if (PreviousOwner)
        {
            Tell(PreviousOwner, FString::Printf(TEXT("%s gave your pawn back"), *PlayerNameOf(PlayerController)));
        }
        Reply(FString::Printf(TEXT("You gave %s's pawn back"), *PreviousName));
    }

    APawn* OwnPawn = PlayerController->GetPawn();
    APawn* Target = Owner->GetPawn();
    if (!OwnPawn || IsDeadPawn(OwnPawn))
    {
        Reply(TEXT("You need a pawn that is alive to leave while you control another"));
        return;
    }
    if (!Target || IsDeadPawn(Target))
    {
        Reply(FString::Printf(TEXT("%s has no pawn that is alive to control (dead, or in the aircraft)"), *OwnerName));
        return;
    }

    FPossession Possession;
    Possession.Possessor = TWeakObjectPtr<AFortPlayerController>(PlayerController);
    Possession.Owner = TWeakObjectPtr<AFortPlayerController>(Owner);
    Possession.OwnPawn = TWeakObjectPtr<APawn>(OwnPawn);
    Possession.Possessed = TWeakObjectPtr<APawn>(Target);
    Possession.OwnerName = OwnerName;
    Possession.PossessorName = PlayerNameOf(PlayerController);
    Possession.Parking.Controller = TWeakObjectPtr<AFortPlayerController>(PlayerController);
    Possession.Parking.LastLocation = ActorLocation(Target);
    Possession.bPossessedCanBeDamaged = Target->bCanBeDamaged;

    // #155: the pawn keeps its owner's look. It takes the possessor's player state, whose character parts dress it
    // (Save the World's hero and Battle Royale's outfit alike), so that player state wears the owner's parts meanwhile;
    // Battle Royale's Possess also copies the possessor's cosmetic loadout (glider, pickaxe, contrail...) onto the pawn,
    // which gets the owner's back. The items and quickbars stay the possessor's: they belong to their controller.
    AFortPlayerState* const OwnerState = FortPlayerStateOf(Owner);
    AFortPlayerState* const PossessorState = FortPlayerStateOf(PlayerController);
    const TOptional<FLook> OwnerLook = OwnerState && PossessorState ? TOptional<FLook>(LookOf(OwnerState)) : TOptional<FLook>();
    AFortPlayerPawnAthena* const AthenaTarget = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(Target));
    // A copy of the owner's loadout, its FStrings and arrays copied and destroyed by the struct's own functions.
    FStructOnScope OwnerLoadout(AthenaTarget && AthenaTarget->HasCustomizationLoadout() ? FFortAthenaLoadout::StaticStruct() : nullptr);
    if (OwnerLoadout.IsValid())
    {
        FFortAthenaLoadout::StaticStruct()->CopyScriptStruct(OwnerLoadout.GetStructMemory(), AthenaTarget->GetCosmeticLoadout());
    }

    ParkOriginal(Possession.Parking, OwnPawn);
    Owner->UnPossess();
    PossessForDisguise(PlayerController, Target);
    if (PlayerController->GetPawn() != Target)
    {
        // Undo: the owner takes their pawn again, the possessor theirs.
        if (!Target->Controller)
        {
            PossessForDisguise(Owner, Target);
        }
        if (PlayerController->GetPawn() != OwnPawn)
        {
            PossessForDisguise(PlayerController, OwnPawn);
        }
        UnparkOriginal(Possession.Parking, OwnPawn);
        Reply(FString::Printf(TEXT("Couldn't take over %s's pawn"), *OwnerName));
        return;
    }
    Target->bCanBeDamaged = false;
    // Parked under the possessed pawn, every client turns its collision off (ScanDisguises), and it is simulated on its
    // own client too until Possess makes it its player's again.
    OwnByPawn(OwnPawn, Target);
    Possession.OwnRemoteRole = OwnPawn->RemoteRole;
    OwnPawn->RemoteRole = TEnumAsByte<ENetRole>(ROLE_SimulatedProxy);
    OwnPawn->ForceNetUpdate();

    if (OwnerLook)
    {
        Possession.PossessorLook = LookOf(PossessorState);
        Wear(PossessorState, OwnerLook.GetValue());
    }
    if (OwnerLoadout.IsValid())
    {
        FFortAthenaLoadout::StaticStruct()->CopyScriptStruct(AthenaTarget->GetCosmeticLoadout(), OwnerLoadout.GetStructMemory());
        AthenaTarget->CallCosmeticLoadoutOnRep();
    }
    Target->ForceNetUpdate();

    SpectatePawn(Owner, Target);
    Possession.bOwnerSpectating = true;
    Possessions.Add(MoveTemp(Possession));
    StartWatchingPossessions();

    UE_LOG(LogFortDisguise, Log, TEXT("PossessPlayer: %s controls %s's pawn %s (own pawn %s parked)"), *GetNameSafe(PlayerController), *OwnerName, *GetNameSafe(Target), *GetNameSafe(OwnPawn));
    Tell(Owner, FString::Printf(TEXT("%s controls your pawn for now: you watch it until they give it back"), *Possessions.Last().PossessorName));
    Reply(FString::Printf(TEXT("You control %s's pawn while they watch; it can't be hurt meanwhile. \"unpossess\" gives it back and you're yourself again where you stood"), *OwnerName));
#endif
}

void UFortCheatManager::Unpossess(const FString& Arguments)
{
#if WITH_SERVER_CODE
    AFortPlayerController* PlayerController = GetPlayerController();
    FPossession* Possession = PlayerController ? FindPossession(PlayerController, true) : nullptr;
    if (!Possession)
    {
        FPossession* Possessed = PlayerController ? FindPossession(PlayerController, false) : nullptr;
        Reply(Possessed ? FString::Printf(TEXT("%s controls your pawn; they give it back with \"unpossess\""), *Possessed->PossessorName)
                        : FString(TEXT("You don't control anyone's pawn")));
        return;
    }
    const FString OwnerName = Possession->OwnerName;
    const FString PossessorName = Possession->PossessorName;
    AFortPlayerController* Owner = Possession->Owner.Get();
    EndPossession(*Possession);
    EndPossessionAt(static_cast<int32_t>(Possession - Possessions.GetData()));
    if (Owner)
    {
        Tell(Owner, FString::Printf(TEXT("%s gave your pawn back"), *PossessorName));
    }
    Reply(FString::Printf(TEXT("You gave %s's pawn back and are yourself again"), *OwnerName));
#endif
}

// ----------------------------------------------------------------------------------------------------------------------
// The disguise as the clients show it (#137)
// ----------------------------------------------------------------------------------------------------------------------

#if !UE_SERVER
namespace
{
    class AActorAttachments : public UObject
    {
        DefineUnrealClass(AActor, Engine)
        DefineUFunction(GetAttachedActors)

    public:
        TArray<AActor*> GetAttachedActors()
        {
            UFunction* Function = FindStaticFunction_GetAttachedActors();
            if (!Function)
            {
                return TArray<AActor*>();
            }
            Reflection::FParams Params(Function);
            return Params.Call(this) ? Params.Take<TArray<AActor*>>(L"OutActors") : TArray<AActor*>();
        }
    };

    // The Fortnite camera: the camera modes it blends (Athena_PlayerCameraModeBase and the other third person modes,
    // Default3PCamera and the older ones), each an object of its own that keeps its offsets.
    struct FActiveFortCamera
    {
        DefineUnrealStruct(FActiveFortCamera, FortniteGame)
        DefineUProperty(UObject*, Camera)
    };

    class AFortPlayerCameraBaseStack : public UObject
    {
        DefineUnrealClass(AFortPlayerCameraBase, FortniteGame)

    public:
        DefineUStructArrayProperty(FActiveFortCamera, CameraBlendStack)

        static bool HasCameraBlendStack() { return Member_CameraBlendStack.IsAvailable(); }
    };

    struct FInterpOffsetData
    {
        DefineUnrealStruct(FInterpOffsetData, FortniteGame)
        DefineUProperty(FVector, ViewOffset)
    };

    struct FInterpOffset
    {
        DefineUnrealStruct(FInterpOffset, FortniteGame)
        DefineUStructArrayProperty(FInterpOffsetData, SamplePoints)
    };

    // 15.00's sand tunnelling mound (B_SurfaceChange_Sand_BurrowedMound's native parent). An older build has no such class.
    class ABuildingGameplayActorSandMoundType : public UObject
    {
        DefineUnrealClass(ABuildingGameplayActorSandMound, FortniteGame)
    };

    // A gameplay cue's actor (AGameplayCueNotify_Actor::OwnerActor's effect), attached to the pawn it plays on and owned by it.
    class AGameplayCueNotify_ActorType : public UObject
    {
        DefineUnrealClass(AGameplayCueNotify_Actor, GameplayAbilities)
    };

    // UFortCameraMode_ThirdPerson: the camera sits CameraSpaceForwardDistance along the view (-280 in
    // Athena_PlayerCameraModeBase and v3_PlayerCameraModeBase: behind) and CameraSpaceViewOffset off its origin, and
    // ViewTargetSpaceViewOffset (45 to the right, 75 up) off the pawn. Its UpdateCamera (1.10 0x530C00, 2.1 0x5359C0):
    // the origin is the pawn's location, its capsule's centre (or a bone's, CameraOrigin BoneTransform); the view target
    // space offset goes through the pawn's transform as a vector (1.10 0x518DB0, 2.1 0x51A4F0: times its Scale3D, then
    // its rotation), so it grows with the pawn by itself; the camera space ones are rotated with the view only.
    class UFortCameraModeThirdPerson : public UObject
    {
        DefineUnrealClass(UFortCameraMode_ThirdPerson, FortniteGame)

    public:
        DefineUProperty(float, CameraSpaceForwardDistance)
        DefineUStructProperty(FInterpOffset, ViewTargetSpaceViewOffset)
        DefineUStructProperty(FInterpOffset, ViewTargetSpaceViewOffset_Crouch)
        DefineUStructProperty(FInterpOffset, CameraSpaceViewOffset)

        static bool HasOffsets() { return Member_CameraSpaceForwardDistance.IsAvailable() && Member_ViewTargetSpaceViewOffset.IsAvailable() && FInterpOffsetData::StaticStruct(); }
        // 1.1 and 1.2 have no crouching offset.
        static bool HasCrouchOffset() { return Member_ViewTargetSpaceViewOffset_Crouch.IsAvailable(); }
        static bool HasCameraSpaceOffset() { return Member_CameraSpaceViewOffset.IsAvailable(); }
    };

    struct FViewOffsetData
    {
        DefineUnrealStruct(FViewOffsetData, FortniteGame)
        DefineUProperty(FVector, OffsetHigh)
        DefineUProperty(FVector, OffsetMid)
        DefineUProperty(FVector, OffsetLow)
    };

    // UFort3PCameraMode (Default3PCamera...): the camera sits ViewOffsets off its pivot, by the view's pitch (X -200 to
    // -300: behind).
    class UFort3PCameraModeOffsets : public UObject
    {
        DefineUnrealClass(UFort3PCameraMode, FortniteGame)

    public:
        DefineUStructProperty(FViewOffsetData, ViewOffsets)

        static bool HasOffsets() { return Member_ViewOffsets.IsAvailable(); }
    };

    // "cheat disguiseview": how the player sees their own disguise.
    enum class EDisguiseView : uint8_t
    {
        // The camera pulls back (and up) for a disguise bigger than the player.
        Back,
        // The disguise is hidden from its own player (everyone else still sees it).
        Hide,
        // As it is, at the usual camera distance.
        Normal,
    };
}

static EDisguiseView DisguiseView = EDisguiseView::Back;
// "cheat disguiseview back <distance> [up]" (#142): how far back and up the camera pulls, in place of the distance
// measured from the disguise's size. "cheat disguiseview back" measures it again.
static TOptional<float> ChosenBack;
static TOptional<float> ChosenUp;
static constexpr float MaxChosenBack = 5000.0f;
static constexpr float MaxChosenUp = 2000.0f;

static const wchar_t* DisguiseViewName(EDisguiseView View)
{
    return View == EDisguiseView::Back ? L"back" : View == EDisguiseView::Hide ? L"hide" : L"normal";
}
namespace
{

    // The local player's own disguise.
    struct FOwnDisguise
    {
        TWeakObjectPtr<AActor> Actor;
        TWeakObjectPtr<APawn> Pawn;
        // A puppet (the pawn the server makes this player's autonomous proxy) follows the pawn here; a prop is attached
        // by the server.
        bool bPuppet = false;
        bool bAttached = false;
        bool bHiddenHere = false;
        float PuppetHalfHeight = 0.0f;
        // How far the camera pulls back and up for it.
        float Back = 0.0f;
        float Up = 0.0f;
    };
}

static FOwnDisguise Own;

// Every disguise this client turned the collision of off.
static TArray<TWeakObjectPtr<AActor>> Quieted;
// The parked pawns of players playing a player pawn disguise, whose collision comes back when they do.
static TArray<TWeakObjectPtr<AActor>> Parked;
namespace
{

    // Other players' puppets (simulated here), carried on their hidden pawns (#154).
    struct FOtherPuppet
    {
        TWeakObjectPtr<AActor> Puppet;
        TWeakObjectPtr<APawn> Pawn;
        float HalfHeight = 0.0f;
        bool bMovementStopped = false;
    };
}

static TArray<FOtherPuppet> OtherPuppets;
namespace
{

    // A camera mode Core moved back, as it was.
    struct FCameraAdjustment
    {
        TWeakObjectPtr<UObject> Mode;
        bool bThirdPerson = false;
        bool bAdjusted = false;
        float ForwardDistance = 0.0f;
        TArray<FVector> Offsets;
        FVector High;
        FVector Mid;
        FVector Low;
    };
}

static TArray<FCameraAdjustment> CameraAdjustments;
static float AppliedBack = 0.0f;
static float AppliedUp = 0.0f;
static FVector AppliedScale(1.0f, 1.0f, 1.0f);

// The player's own pawn's scale ("cheat setscale", #185): its root's RelativeScale3D, which the server replicates to
// this client with it. Read at every scan.
static FVector OwnScale(1.0f, 1.0f, 1.0f);

static bool IsUnscaled(const FVector& Scale)
{
    return FMath::Abs(Scale.X - 1.0f) <= 0.01f && FMath::Abs(Scale.Y - 1.0f) <= 0.01f && FMath::Abs(Scale.Z - 1.0f) <= 0.01f;
}

static ULONGLONG NextScan = 0;
static constexpr ULONGLONG ScanMs = 250;

static bool IsA(const void* Object, UClass* Class)
{
    return Object && Class && reinterpret_cast<const UObject*>(Object)->IsA(Class);
}

template <typename FVisit>
static void ForEachSample(FInterpOffset& Offset, FVisit&& Visit)
{
    TStructArray<FInterpOffsetData>& Samples = Offset.SamplePoints;
    for (int32_t Index = 0; Index < Samples.Num(); ++Index)
    {
        Visit(Samples[Index]);
    }
}

static void RestoreCamera()
{
    for (FCameraAdjustment& Adjustment : CameraAdjustments)
    {
        UObject* Mode = Adjustment.Mode.Get();
        if (!Mode || !Adjustment.bAdjusted)
        {
            continue;
        }
        if (Adjustment.bThirdPerson)
        {
            UFortCameraModeThirdPerson* ThirdPerson = static_cast<UFortCameraModeThirdPerson*>(Mode);
            ThirdPerson->CameraSpaceForwardDistance = Adjustment.ForwardDistance;
            int32_t Next = 0;
            const auto Restore = [&Adjustment, &Next](FInterpOffsetData& Sample)
            {
                if (Next < Adjustment.Offsets.Num())
                {
                    Sample.ViewOffset = Adjustment.Offsets[Next++];
                }
            };
            ForEachSample(ThirdPerson->ViewTargetSpaceViewOffset, Restore);
            if (UFortCameraModeThirdPerson::HasCrouchOffset())
            {
                ForEachSample(ThirdPerson->ViewTargetSpaceViewOffset_Crouch, Restore);
            }
            if (UFortCameraModeThirdPerson::HasCameraSpaceOffset())
            {
                ForEachSample(ThirdPerson->CameraSpaceViewOffset, Restore);
            }
        }
        else
        {
            FViewOffsetData& Offsets = static_cast<UFort3PCameraModeOffsets*>(Mode)->ViewOffsets;
            Offsets.OffsetHigh = Adjustment.High;
            Offsets.OffsetMid = Adjustment.Mid;
            Offsets.OffsetLow = Adjustment.Low;
        }
    }
    CameraAdjustments.Reset();
    AppliedBack = 0.0f;
    AppliedUp = 0.0f;
    AppliedScale = FVector(1.0f, 1.0f, 1.0f);
}

// Moves a camera mode to the pawn's scale, then Back further behind the player and Up higher, keeping it as it was.
// At any scale the camera frames the pawn as it frames one at 1 (#185), closer for a smaller one: the origin it
// looks from is the pawn's centre, which rises with its capsule, and every offset from it grows with the pawn, the
// ones along the view by its largest scale. The third person mode's view target space offset is scaled by the game
// itself (the pawn's transform), so Core scales only its camera space ones, and its Up goes in divided by the
// pawn's height scale, so the game's scaling makes it Up again. At scale 3 that puts the camera 225 over the
// pawn's centre (75 x 3) and 840 behind (280 x 3); scaling the offset too put it 675 up (75 x 3 x 3). The older 3P
// mode adds its offsets to the pawn's view location unscaled, so Core scales all of them.
static void AdjustCameraMode(UObject* Mode, float Back, float Up, const FVector& Scale)
{
    const float Far = FMath::Max3(Scale.X, Scale.Y, Scale.Z);
    FCameraAdjustment Adjustment;
    Adjustment.Mode = TWeakObjectPtr<UObject>(Mode);
    if (IsA(Mode, UFortCameraModeThirdPerson::StaticClass()) && UFortCameraModeThirdPerson::HasOffsets())
    {
        UFortCameraModeThirdPerson* ThirdPerson = static_cast<UFortCameraModeThirdPerson*>(Mode);
        Adjustment.bThirdPerson = true;
        Adjustment.bAdjusted = true;
        Adjustment.ForwardDistance = ThirdPerson->CameraSpaceForwardDistance;
        ThirdPerson->CameraSpaceForwardDistance = Adjustment.ForwardDistance * Far - Back;
        const float PawnUp = Up / FMath::Max(Scale.Z, 0.01f);
        const auto Raise = [&Adjustment, PawnUp](FInterpOffsetData& Sample)
        {
            const FVector Offset = Sample.ViewOffset;
            Adjustment.Offsets.Add(Offset);
            Sample.ViewOffset = FVector(Offset.X, Offset.Y, Offset.Z + PawnUp);
        };
        ForEachSample(ThirdPerson->ViewTargetSpaceViewOffset, Raise);
        if (UFortCameraModeThirdPerson::HasCrouchOffset())
        {
            ForEachSample(ThirdPerson->ViewTargetSpaceViewOffset_Crouch, Raise);
        }
        if (UFortCameraModeThirdPerson::HasCameraSpaceOffset())
        {
            ForEachSample(ThirdPerson->CameraSpaceViewOffset, [&Adjustment, Far](FInterpOffsetData& Sample)
            {
                const FVector Offset = Sample.ViewOffset;
                Adjustment.Offsets.Add(Offset);
                Sample.ViewOffset = FVector(Offset.X * Far, Offset.Y * Far, Offset.Z * Far);
            });
        }
    }
    else if (IsA(Mode, UFort3PCameraModeOffsets::StaticClass()) && UFort3PCameraModeOffsets::HasOffsets() && FViewOffsetData::StaticStruct())
    {
        FViewOffsetData& Offsets = static_cast<UFort3PCameraModeOffsets*>(Mode)->ViewOffsets;
        Adjustment.bAdjusted = true;
        Adjustment.High = Offsets.OffsetHigh;
        Adjustment.Mid = Offsets.OffsetMid;
        Adjustment.Low = Offsets.OffsetLow;
        Offsets.OffsetHigh = FVector(Adjustment.High.X * Far - Back, Adjustment.High.Y * Far, Adjustment.High.Z * Scale.Z + Up);
        Offsets.OffsetMid = FVector(Adjustment.Mid.X * Far - Back, Adjustment.Mid.Y * Far, Adjustment.Mid.Z * Scale.Z + Up);
        Offsets.OffsetLow = FVector(Adjustment.Low.X * Far - Back, Adjustment.Low.Y * Far, Adjustment.Low.Z * Scale.Z + Up);
    }
    // A mode with neither (the death camera...) is kept as it is, and remembered so it isn't looked at again.
    CameraAdjustments.Add(MoveTemp(Adjustment));
}

// Every camera mode the player's camera blends is moved to the pawn's scale and back and up, the ones it starts
// blending later (aiming, building...) as they come; a different distance or scale puts them back first.
static void ApplyCamera(APlayerController* PlayerController, float Back, float Up, const FVector& Scale)
{
    if (FMath::Abs(Back - AppliedBack) > 1.0f || FMath::Abs(Up - AppliedUp) > 1.0f || FMath::Abs(Scale.X - AppliedScale.X) > 0.01f
        || FMath::Abs(Scale.Y - AppliedScale.Y) > 0.01f || FMath::Abs(Scale.Z - AppliedScale.Z) > 0.01f)
    {
        RestoreCamera();
        AppliedBack = Back;
        AppliedUp = Up;
        AppliedScale = Scale;
    }
    UObject* CameraManager = reinterpret_cast<UObject*>(static_cast<APlayerCameraManager*>(PlayerController->PlayerCameraManager));
    if ((Back <= 0.0f && Up <= 0.0f && IsUnscaled(Scale)) || !IsA(CameraManager, AFortPlayerCameraBaseStack::StaticClass()) || !AFortPlayerCameraBaseStack::HasCameraBlendStack() || !FActiveFortCamera::StaticStruct())
    {
        return;
    }
    TStructArray<FActiveFortCamera>& Stack = static_cast<AFortPlayerCameraBaseStack*>(CameraManager)->CameraBlendStack;
    for (int32_t Index = 0; Index < Stack.Num(); ++Index)
    {
        UObject* Mode = Stack[Index].Camera;
        const bool bSeen = CameraAdjustments.ContainsByPredicate([Mode](const FCameraAdjustment& Adjustment) { return Adjustment.Mode.Get() == Mode; });
        if (Mode && !bSeen)
        {
            AdjustCameraMode(Mode, Back, Up, Scale);
        }
    }
}

// The camera pulls back by twice what the disguise is bigger than the player (its largest half size over the
// player's half height) and up by one and a half times what it is taller, so a Smasher or a toilet at scale 5 fits
// in the view and its top doesn't fill it. Measured again at every scan (#154): a disguise that arrives before its
// mesh or its scale has (a character's parts come later) measured as small as its capsule, and stayed so.
static void MeasureOwnDisguise(bool bFirst)
{
    AActor* Actor = Own.Actor.Get();
    APawn* Pawn = Own.Pawn.Get();
    if (!Actor || !Pawn)
    {
        return;
    }
    FVector Origin;
    FVector Extent;
    Actor->GetActorBounds(false, Origin, Extent);
    const float Height = FMath::Max(Extent.Z, Own.PuppetHalfHeight);
    const float PlayerHalfHeight = FMath::Max(HalfHeightOf(Pawn), 1.0f);
    const float Size = FMath::Max3(Extent.X, Extent.Y, Height);
    const float Back = FMath::Clamp(2.0f * (Size - PlayerHalfHeight), 0.0f, 3000.0f);
    const float Up = FMath::Clamp(1.5f * (Height - PlayerHalfHeight), 0.0f, 1000.0f);
    if (!bFirst && FMath::Abs(Back - Own.Back) <= 10.0f && FMath::Abs(Up - Own.Up) <= 10.0f)
    {
        return;
    }
    Own.Back = Back;
    Own.Up = Up;
    UE_LOG(LogFortDisguise, Log, TEXT("DisguiseView: you are %s (%s, half size %.0f x %.0f x %.0f): the camera pulls back %.0f and up %.0f (\"cheat disguiseview %s\")"),
        *Actor->GetName(), Own.bPuppet ? TEXT("a puppet that follows your pawn here") : TEXT("a prop on your pawn"), Extent.X, Extent.Y, Height, Own.Back, Own.Up, DisguiseViewName(DisguiseView));
}

// The player's own disguise changed (or ended): the last one's view is undone, the new one's measured.
static void SetOwnDisguise(AActor* Actor, APawn* Pawn)
{
    RestoreCamera();
    if (AActor* Previous = Own.Actor.Get(); Previous && Own.bHiddenHere)
    {
        Previous->SetActorHiddenInGame(false);
    }
    Own = FOwnDisguise();
    if (!Actor || !Pawn)
    {
        return;
    }

    Own.Actor = TWeakObjectPtr<AActor>(Actor);
    Own.Pawn = TWeakObjectPtr<APawn>(Pawn);
    const ENetRole Role = Actor->Role;
    Own.bPuppet = IsA(Actor, APawn::StaticClass()) && Role == ROLE_AutonomousProxy;
    Own.PuppetHalfHeight = Own.bPuppet ? HalfHeightOf(Actor) : 0.0f;
    if (IsA(Actor, ACharacter::StaticClass()) && !Own.bPuppet)
    {
        // A server without #137 sends this client the puppet's movement: it is left to it, as before.
        UE_LOG(LogFortDisguise, Warning, TEXT("DisguiseView: %s is role %d here, not this player's autonomous proxy: it moves with the server's updates"), *Actor->GetName(), static_cast<int32_t>(Role));
    }

    // A prop's carrier (the engine's default pawn) shows its mesh to everyone but its owner, which is this player's
    // pawn (#154): this player saw no prop.
    if (IsA(Actor, ADefaultPawnType::StaticClass()) && ADefaultPawnType::HasMeshComponent())
    {
        if (UObject* MeshComponent = static_cast<ADefaultPawnType*>(Actor)->MeshComponent)
        {
            static_cast<UPrimitiveComponentFunctions*>(MeshComponent)->SetOwnerNoSee(false);
        }
    }
    MeasureOwnDisguise(true);
}

// A player pawn that is hidden: a disguised player's (the server hides it while the disguise shows).
static bool IsDisguisedPawn(const AActor* Actor)
{
    return Actor && AFortPlayerPawn::StaticClass() && IsA(Actor, AFortPlayerPawn::StaticClass()) && Actor->bHidden;
}

// A parked pawn: a hidden player pawn the player's player pawn disguise owns.
static bool IsParkedPawn(const AActor* Actor)
{
    AActor* Owner = Actor ? Actor->GetOwner() : nullptr;
    return IsDisguisedPawn(Actor) && Owner && Owner != Actor && IsA(Owner, APawn::StaticClass());
}

// A parked pawn played again (its player undisguised) collides again here.
static void UnparkCollision(AActor* LocalPawn)
{
    Parked.RemoveAll([LocalPawn](const TWeakObjectPtr<AActor>& Weak)
    {
        AActor* Pawn = Weak.Get();
        if (!Pawn)
        {
            return true;
        }
        if (Pawn != LocalPawn && IsParkedPawn(Pawn))
        {
            return false;
        }
        Pawn->SetActorEnableCollision(true);
        UE_LOG(LogFortDisguise, Log, TEXT("DisguiseView: %s is played again; it collides here again"), *Pawn->GetName());
        return true;
    });
}
namespace
{

    // A disguise is a puppet or a prop carrier (pawns the server spawns owned by the player's hidden pawn), or a prop
    // attached to that pawn (its weapon, hidden too, isn't one). On every client it loses its collision: the server's
    // copy has none, so the pawns walking into it here, the player's own first, were stopped and pushed back by the
    // server, and the camera, which keeps out of whatever collides, was pushed into a big one. The player's own one is
    // shown the way they chose.
    // Other players' pawns' scales as this client has them ("cheat setscale", #200): a change is logged, so a report
    // shows whether the server's update reached this client.
    struct FOtherScale
    {
        TWeakObjectPtr<AActor> Pawn;
        FVector Scale;
    };
}

static TArray<FOtherScale> OtherScales;

static void NoteOtherScale(AActor* Pawn)
{
    OtherScales.RemoveAll([](const FOtherScale& Known) { return !Known.Pawn.IsValid(); });
    const FVector Scale = Pawn->GetActorScale3D();
    auto Known = OtherScales.FindByPredicate([Pawn](const FOtherScale& Entry) { return Entry.Pawn.Get() == Pawn; });
    if (!Known)
    {
        OtherScales.Add({ TWeakObjectPtr<AActor>(Pawn), FVector(1.0f, 1.0f, 1.0f) });
        Known = &OtherScales.Last();
    }
    if (FMath::Abs(Scale.X - Known->Scale.X) > 0.01f || FMath::Abs(Scale.Y - Known->Scale.Y) > 0.01f || FMath::Abs(Scale.Z - Known->Scale.Z) > 0.01f)
    {
        Known->Scale = Scale;
        UE_LOG(LogFortDisguise, Log, TEXT("ScaleView: %s (role %d) is at scale %g x %g x %g here"), *Pawn->GetName(), static_cast<int32_t>(Pawn->Role), Scale.X, Scale.Y, Scale.Z);
    }
}

static void ScanDisguises(UWorld* World, APawn* LocalPawn)
{
    Quieted.RemoveAll([](const TWeakObjectPtr<AActor>& Actor) { return !Actor.IsValid(); });
    AActor* OwnFound = nullptr;
    const auto Consider = [&OwnFound, LocalPawn](AActor* Actor, AActor* Owner)
    {
        const bool bKnown = Quieted.ContainsByPredicate([Actor](const TWeakObjectPtr<AActor>& Known) { return Known.Get() == Actor; });
        if (!bKnown)
        {
            Actor->SetActorEnableCollision(false);
            Quieted.Emplace(Actor);
            UE_LOG(LogFortDisguise, Log, TEXT("DisguiseView: %s is %s's disguise; no collision here"), *Actor->GetName(), *Owner->GetName());
        }
        if (LocalPawn && Owner == static_cast<AActor*>(LocalPawn) && (!OwnFound || IsA(Actor, APawn::StaticClass())))
        {
            OwnFound = Actor;
        }
        // Another player's puppet: carried on their pawn here (FollowOtherPuppets).
        else if (Owner != static_cast<AActor*>(LocalPawn) && IsA(Actor, ACharacter::StaticClass()) && static_cast<ENetRole>(Actor->Role) == ROLE_SimulatedProxy
            && !OtherPuppets.ContainsByPredicate([Actor](const FOtherPuppet& Known) { return Known.Puppet.Get() == Actor; }))
        {
            FOtherPuppet& Other = OtherPuppets[OtherPuppets.Emplace()];
            Other.Puppet = TWeakObjectPtr<AActor>(Actor);
            Other.Pawn = TWeakObjectPtr<APawn>(static_cast<APawn*>(Owner));
            Other.HalfHeight = HalfHeightOf(Actor);
        }
    };

    const TArray<AActor*> Pawns = UGameplayStatics::GetAllActorsOfClass(World, APawn::StaticClass());
    for (int32_t Index = 0; Index < Pawns.Num(); ++Index)
    {
        AActor* Pawn = Pawns[Index];
        AActor* Owner = Pawn ? Pawn->GetOwner() : nullptr;
        if (Pawn && Pawn != static_cast<AActor*>(LocalPawn))
        {
            NoteOtherScale(Pawn);
        }
        // The pawn a player pawn disguise parks follows it on the server, without collision there; here it stood in
        // the disguise's way.
        if (Pawn && Pawn != static_cast<AActor*>(LocalPawn) && IsParkedPawn(Pawn))
        {
            if (!Parked.ContainsByPredicate([Pawn](const TWeakObjectPtr<AActor>& Known) { return Known.Get() == Pawn; }))
            {
                Pawn->SetActorEnableCollision(false);
                Parked.Emplace(Pawn);
                UE_LOG(LogFortDisguise, Log, TEXT("DisguiseView: %s waits parked under %s, its player's disguise; no collision here"), *Pawn->GetName(), *Owner->GetName());
            }
            continue;
        }
        if (Owner && Owner != Pawn && IsDisguisedPawn(Owner))
        {
            Consider(Pawn, Owner);
        }
        if (!IsDisguisedPawn(Pawn) || !AActorAttachments::StaticClass())
        {
            continue;
        }
        // The game's own hidden pawns aren't disguises (#1245): GA_SurfaceChange_Sand_Burrowed hides the pawn and attaches a
        // mound it owns, whose bounds take in its sand trail, so the camera pulled back while the player moved.
        // A hiding prop (15.10's dumpster) hides it too, and a cue's actor that stays on it, such as the snowfall's
        // GCN_Loop_SnowFlakes_CameraAttached_Niagara (half size 15991), pulled the camera back 3000.
        const TArray<AActor*> Attached = reinterpret_cast<AActorAttachments*>(Pawn)->GetAttachedActors();
        for (int32_t AttachedIndex = 0; AttachedIndex < Attached.Num(); ++AttachedIndex)
        {
            AActor* Child = Attached[AttachedIndex];
            if (Child && Child->GetOwner() == Pawn && !Child->bHidden && !IsA(Child, APawn::StaticClass()) && !IsA(Child, AFortWeapon::StaticClass())
                && !IsA(Child, ABuildingGameplayActorSandMoundType::StaticClass()) && !IsA(Child, AGameplayCueNotify_ActorType::StaticClass()))
            {
                Consider(Child, Pawn);
            }
        }
    }

    if (OwnFound != Own.Actor.Get())
    {
        SetOwnDisguise(OwnFound, OwnFound ? LocalPawn : nullptr);
    }
    else if (OwnFound)
    {
        MeasureOwnDisguise(false);
    }
}

// Another player's puppet rides on their hidden pawn, which this client moves smoothly, with collision, as it moves
// any other player's (#154). A server with #154 attaches it to the pawn and sends that instead of its movement; this
// client keeps it there: its character movement, which would move it on from the last update on its own (and,
// without collision, through the floor), stops, and it gets the pawn's velocity and movement mode for its animation
// Blueprint. A puppet the server doesn't attach is left to the server's updates, as before.
static void FollowOtherPuppets()
{
    OtherPuppets.RemoveAll([](const FOtherPuppet& Other) { return !Other.Puppet.IsValid() || !Other.Pawn.IsValid(); });
    for (FOtherPuppet& Other : OtherPuppets)
    {
        AActor* Puppet = Other.Puppet.Get();
        APawn* Pawn = Other.Pawn.Get();
        USceneComponent* Root = Puppet->GetRootComponent();
        if (!Root || !Pawn->GetRootComponent() || static_cast<USceneComponent*>(Root->AttachParent) != Pawn->GetRootComponent())
        {
            continue;
        }
        UCharacterMovementComponent* PuppetMovement = MovementOf(static_cast<APawn*>(Puppet));
        if (!Other.bMovementStopped && PuppetMovement)
        {
            Other.bMovementStopped = reinterpret_cast<UActorComponentFunctions*>(PuppetMovement)->SetComponentTickEnabled(false);
            UE_LOG(LogFortDisguise, Log, TEXT("DisguiseView: %s rides on %s here"), *Puppet->GetName(), *Pawn->GetName());
        }
        const FVector Relative(0.0f, 0.0f, Other.HalfHeight - HalfHeightOf(Pawn));
        if (FVector::DistSquared(static_cast<FVector>(Root->RelativeLocation), Relative) > 0.25f)
        {
            reinterpret_cast<USceneComponentFunctions*>(Root)->SetRelativeLocationAndRotation(Relative, FRotator());
        }
        UCharacterMovementComponent* PawnMovement = MovementOf(Pawn);
        if (PuppetMovement && PawnMovement)
        {
            PuppetMovement->Velocity = PawnMovement->Velocity;
            const uint8_t Mode = static_cast<uint8_t>(PawnMovement->MovementMode) == MOVE_Falling ? MOVE_Falling : MOVE_Walking;
            if (static_cast<uint8_t>(PuppetMovement->MovementMode) != Mode)
            {
                PuppetMovement->SetMovementMode(Mode);
            }
        }
    }
}

// The puppet sits on the player's pawn: attached to it here, so it moves in the same frame the pawn does, its feet
// on the pawn's, facing the way the player looks, at the pawn's velocity and falling when it falls (the puppet's
// animations play from those). The server sends this client none of the puppet's movement to fight it.
static void FollowPawn(APlayerController* PlayerController, APawn* Pawn, AActor* Puppet)
{
    UCharacterMovementComponent* PuppetMovement = MovementOf(static_cast<APawn*>(Puppet));
    if (!Own.bAttached)
    {
        if (PuppetMovement)
        {
            PuppetMovement->bRunPhysicsWithNoController = false;
        }
        Puppet->AttachToActor(Pawn, EAttachmentRule::SnapToTarget, EAttachmentRule::SnapToTarget, EAttachmentRule::KeepWorld);
        Own.bAttached = true;
    }

    const float RelativeZ = Own.PuppetHalfHeight - HalfHeightOf(Pawn);
    const float RelativeYaw = NormalizeRotatorAxis(FacingYaw(PlayerController, Pawn) - Pawn->GetActorRotation().Yaw);
    if (USceneComponent* Root = Puppet->GetRootComponent())
    {
        reinterpret_cast<USceneComponentFunctions*>(Root)->SetRelativeLocationAndRotation(FVector(0.0f, 0.0f, RelativeZ), FRotator(0.0f, RelativeYaw, 0.0f));
    }

    UCharacterMovementComponent* OwnMovement = MovementOf(Pawn);
    if (PuppetMovement && OwnMovement)
    {
        PuppetMovement->Velocity = OwnMovement->Velocity;
        const uint8_t Mode = static_cast<uint8_t>(OwnMovement->MovementMode) == MOVE_Falling ? MOVE_Falling : MOVE_Walking;
        if (static_cast<uint8_t>(PuppetMovement->MovementMode) != Mode)
        {
            PuppetMovement->SetMovementMode(Mode);
        }
    }
}

static void ShowOwnDisguise(AActor* Actor)
{
    const bool bHide = DisguiseView == EDisguiseView::Hide;
    if (bHide != Own.bHiddenHere)
    {
        Actor->SetActorHiddenInGame(bHide);
        Own.bHiddenHere = bHide;
    }
}

// The camera at the player's pawn's scale ("cheat setscale", #185), and pulled back and up for their disguise on top
// ("cheat disguiseview back"), measured from the scaled pawn, so both together fit in the view; neither puts it back.
static void UpdateCamera(APlayerController* PlayerController, AActor* Disguise)
{
    const bool bDisguiseBack = Disguise && DisguiseView == EDisguiseView::Back;
    const float Back = bDisguiseBack ? ChosenBack.Get(Own.Back) : 0.0f;
    const float Up = bDisguiseBack ? ChosenUp.Get(Own.Up) : 0.0f;
    if (PlayerController && (Back > 0.0f || Up > 0.0f || !IsUnscaled(OwnScale)))
    {
        ApplyCamera(PlayerController, Back, Up, OwnScale);
    }
    else if (CameraAdjustments.Num() > 0)
    {
        RestoreCamera();
    }
}

static APlayerController* LocalPlayerController(UWorld* World)
{
    UGameInstance* GameInstance = World ? static_cast<UGameInstance*>(World->OwningGameInstance) : nullptr;
    const TArray<ULocalPlayer*>* LocalPlayers = GameInstance ? &static_cast<TArray<ULocalPlayer*>&>(GameInstance->LocalPlayers) : nullptr;
    ULocalPlayer* Player = LocalPlayers && LocalPlayers->Num() > 0 ? (*LocalPlayers)[0] : nullptr;
    return Player ? static_cast<APlayerController*>(Player->PlayerController) : nullptr;
}

// Every frame on the game thread, before the world ticks: a scan for disguises four times a second, and the player's
// own one followed every frame.
static void TickDisguiseView()
{
    UWorld* World = Natives::GWorld ? static_cast<UWorld*>(GWorld) : nullptr;
    APlayerController* PlayerController = LocalPlayerController(World);
    APawn* LocalPawn = PlayerController ? PlayerController->GetPawn() : nullptr;
    // Only a client of a server: its own pawn is its autonomous proxy.
    if (LocalPawn && static_cast<ENetRole>(LocalPawn->Role) != ROLE_AutonomousProxy)
    {
        LocalPawn = nullptr;
    }

    // A parked pawn played again collides again, the player's own from its first frame.
    const ULONGLONG Now = GetTickCount64();
    AActor* Played = PlayerController ? static_cast<AActor*>(PlayerController->GetPawn()) : nullptr;
    const bool bOwnParked = Played && Parked.ContainsByPredicate([Played](const TWeakObjectPtr<AActor>& Known) { return Known.Get() == Played; });
    if (Parked.Num() > 0 && (bOwnParked || Now >= NextScan))
    {
        UnparkCollision(Played);
    }

    // Without a pawn of its own too (dead, spectating), for the other players' disguises.
    if (World && PlayerController && static_cast<ENetRole>(PlayerController->Role) == ROLE_AutonomousProxy && Now >= NextScan)
    {
        NextScan = Now + ScanMs;
        ScanDisguises(World, LocalPawn);
        const FVector Scale = LocalPawn ? LocalPawn->GetActorScale3D() : FVector(1.0f, 1.0f, 1.0f);
        if (FMath::Abs(Scale.X - OwnScale.X) > 0.01f || FMath::Abs(Scale.Y - OwnScale.Y) > 0.01f || FMath::Abs(Scale.Z - OwnScale.Z) > 0.01f)
        {
            OwnScale = Scale;
            UE_LOG(LogFortDisguise, Log, TEXT("ScaleView: your pawn is at scale %g x %g x %g: the camera %s"), Scale.X, Scale.Y, Scale.Z,
                IsUnscaled(Scale) ? TEXT("is where it was") : TEXT("moves with it"));
        }
    }
    else if (!LocalPawn)
    {
        OwnScale = FVector(1.0f, 1.0f, 1.0f);
    }
    if (OtherPuppets.Num() > 0)
    {
        FollowOtherPuppets();
    }

    AActor* Actor = Own.Actor.Get();
    if (Actor && (!LocalPawn || Own.Pawn.Get() != LocalPawn))
    {
        SetOwnDisguise(nullptr, nullptr);
        Actor = nullptr;
    }
    else if (!Actor && Own.Pawn.IsValid())
    {
        SetOwnDisguise(nullptr, nullptr);
    }
    if (Actor)
    {
        if (Own.bPuppet)
        {
            FollowPawn(PlayerController, LocalPawn, Actor);
        }
        ShowOwnDisguise(Actor);
    }
    UpdateCamera(PlayerController, Actor);
    GameThread::Enqueue(&TickDisguiseView);
}
#endif

void UFortCheatManager::StartDisguiseView()
{
#if !UE_SERVER
    static bool bStarted = false;
    if (!bStarted)
    {
        bStarted = GameThread::Enqueue(&TickDisguiseView);
    }
#endif
}

bool UFortCheatManager::RunDisguiseViewCommand(APlayerController* PlayerController, const FString& Msg)
{
#if !UE_SERVER
    const TArray<FString> Words = SplitWords(Msg);
    if (Words.Num() == 0 || !Words[0].ToLower().Equals(TEXT("disguiseview")))
    {
        return false;
    }

    const auto Number = [](const FString& Word, float Max) -> TOptional<float>
    {
        wchar_t* End = nullptr;
        const float Value = static_cast<float>(FCString::Strtod(*Word, &End));
        if (!End || *End != L'\0' || End == *Word || !FMath::IsFinite(Value) || Value < 0.0f || Value > Max)
        {
            return {};
        }
        return Value;
    };

    TOptional<EDisguiseView> Chosen;
    TOptional<float> Back;
    TOptional<float> Up;
    bool bValid = false;
    if (Words.Num() == 2)
    {
        const FString Wanted = Words[1].ToLower();
        if (Wanted.Equals(TEXT("back")))
        {
            Chosen = EDisguiseView::Back;
            bValid = true;
        }
        else if (Wanted.Equals(TEXT("hide")))
        {
            Chosen = EDisguiseView::Hide;
            bValid = true;
        }
        else if (Wanted.Equals(TEXT("normal")))
        {
            Chosen = EDisguiseView::Normal;
            bValid = true;
        }
    }
    else if ((Words.Num() == 3 || Words.Num() == 4) && Words[1].ToLower().Equals(TEXT("back")))
    {
        Chosen = EDisguiseView::Back;
        Back = Number(Words[2], MaxChosenBack);
        Up = Words.Num() == 4 ? Number(Words[3], MaxChosenUp) : ChosenUp;
        bValid = Back && (Words.Num() == 3 || Up);
    }
    FString Message;
    if (!bValid)
    {
        Message = FString::Printf(TEXT("Your disguise view is \"%s\". Usage: disguiseview <back [distance] [up] | hide | normal>: the camera pulls back for a disguise bigger than you (by distance 0-%.0f and up 0-%.0f if you give them, measured from its size if not), it is hidden from you (others still see it), or neither"),
            DisguiseViewName(DisguiseView), MaxChosenBack, MaxChosenUp);
    }
    else
    {
        DisguiseView = Chosen.GetValue();
        if (DisguiseView == EDisguiseView::Back)
        {
            ChosenBack = Back;
            ChosenUp = Back ? Up : TOptional<float>();
        }
        Message = DisguiseView == EDisguiseView::Back && ChosenBack ? FString::Printf(TEXT("Your camera pulls back %.0f and up %.0f%s"), ChosenBack.GetValue(), ChosenUp.Get(Own.Up), ChosenUp ? TEXT("") : TEXT(" (up measured from your disguise)"))
                : DisguiseView == EDisguiseView::Back ? FString(TEXT("Your camera pulls back for a disguise bigger than you"))
                : DisguiseView == EDisguiseView::Hide ? FString(TEXT("Your disguise is hidden from you; everyone else still sees it"))
                                                      : FString(TEXT("You see your disguise as it is, from the usual distance"));
    }
    UE_LOG(LogFortDisguise, Log, TEXT("DisguiseView: %s"), *Message);
    if (PlayerController)
    {
        // A client function called on its own client runs here.
        PlayerController->ClientMessage(Message);
    }
    return true;
#else
    (void)PlayerController;
    (void)Msg;
    return false;
#endif
}
