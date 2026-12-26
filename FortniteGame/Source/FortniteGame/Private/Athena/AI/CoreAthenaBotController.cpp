#include "pch.h"
#include "Athena/AI/CoreAthenaBotController.h"
#include "AIController.h"
#include "AI/Navigation/NavigationData.h"
#include "AI/Navigation/NavigationQueryFilter.h"
#include "AI/Navigation/NavigationSystem.h"
#include "Animation/AnimMontage.h"
#include "AbilitySystemComponent.h"
#include "Abilities/FortAbilitySet.h"
#include "Abilities/FortGameplayAbility.h"
#include "Abilities/FortPlayerAttrSet.h"
#include "Abilities/GameplayAbility.h"
#include "Athena/AI/AthenaNavSystem.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "Building/BuildingContainer.h"
#include "Building/BuildingGameplayActorSpawnMachine.h"
#include "Building/BuildingSMActor.h"
#include "Building/BuildingStructuralSupportSystem.h"
#include "Building/BuildingWall.h"
#include "Configuration.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "Athena/GameDataBR.h"
#include "Cosmetics/GameDataCosmetics.h"
#include "STW/GameDataSTW.h"
#include "FortGameState.h"
#include "FortKismetLibrary.h"
#include "Customization/CustomCharacterPart.h"
#include "Finder.h"
#include "GameplayCueInterface.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/CString.h"
#include "Athena/FortAthenaLowGravZone.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Athena/AthenaCapturePoint.h"
#include "Athena/FortAthenaSupplyDrop.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/Mutators/FortAthenaMutator.h"
#include "Athena/Mutators/FortAthenaMutator_Ashton.h"
#include "Athena/Mutators/FortAthenaMutator_Barrier.h"
#include "Athena/Mutators/FortAthenaMutator_LoadoutSwap.h"
#include "Athena/Mutators/FortAthenaMutator_SpecialEvent.h"
#include "Athena/Mutators/FortAthenaMutator_BasicLimitedLives.h"
#include "Athena/Mutators/FortAthenaMutator_Wax.h"
#include "Engine/AssetManager.h"
#include "Engine/DataTable.h"
#include "Engine/Engine.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "Components/CapsuleComponent.h"
#include "Components/PrimitiveComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/MovementComponent.h"
#include "GameFramework/GameMode.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "Heroes/FortHero.h"
#include "Heroes/FortHeroType.h"
#include "Kismet/GameplayStatics.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortLootPackage.h"
#include "Items/FortPickup.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Log.h"
#include "Math/Rotator.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Pawns/FortPawn.h"
#include "Weapons/FortProjectileAthena.h"
#include "Player/FortCheatManager.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "Templates/UnrealTemplate.h"
#include "TimerManager.h"
#include "UObject/AssetPtr.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "Templates/UniquePtr.h"
#include "Weapons/FortWeapon.h"
#include "Algo/AnyOf.h"
#include "Algo/Count.h"
#include "Algo/MaxElement.h"
#include "Algo/NoneOf.h"
#include "Algo/Sort.h"
#include "Algo/StableSort.h"

#include <cmath>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogAthenaBots, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogAthenaBots)

// The ability an emote plays through: UGameDataCosmetics' from 10.10 (CL-7955722), UFortGameData's before (from 1.8).
// Null on 1.7.2, which has none.
static TAssetSubclassOf<UGameplayAbility>* EmoteGameplayAbility()
{
    UFortAssetManager& AssetManager = UFortAssetManager::Get();
    if (UGameDataCosmetics* GameDataCosmetics = AssetManager.GetGameDataCosmetics())
    {
        return &GameDataCosmetics->GetMember_EmoteGameplayAbility();
    }
    UFortGameData* GameData = UFortGameData::HasEmoteGameplayAbility() ? AssetManager.GetGameData() : nullptr;
    return GameData ? &GameData->GetMember_EmoteGameplayAbility() : nullptr;
}

namespace
{
    // One step of a bot's update for its slow-update line (#427): the game's code run on what the bot does, timed with
    // the bytes the server read from the game's files meanwhile. A step inside another (an equip inside a pickup) counts
    // its own and is taken out of the outer one's. Steps are on the game thread, one at a time.
    class FBotUpdateStep
    {
    public:
        FBotUpdateStep(FCoreAthenaBotController& InBot, const wchar_t* InKind, const UObject* InSubject)
            : Bot(InBot), Kind(InKind), Subject(InSubject), Parent(Current), Start(FPlatformTime::Seconds()), IoStart(FCoreAthenaBotManager::ProcessIo())
        {
            Current = this;
        }
        ~FBotUpdateStep();
        FBotUpdateStep(const FBotUpdateStep&) = delete;
        FBotUpdateStep& operator=(const FBotUpdateStep&) = delete;

    private:
        static inline FBotUpdateStep* Current = nullptr;
        FCoreAthenaBotController& Bot;
        const wchar_t* Kind;
        const UObject* Subject;
        FBotUpdateStep* Parent;
        double Start;
        FCoreAthenaBotManager::FProcessIo IoStart;
        double ChildMs = 0.0;
        FCoreAthenaBotManager::FProcessIo ChildIo;
    };
}

// Runs Function as one update step of Bot's (FBotUpdateStep) and returns what it returns.
template <class TFunction>
static auto TimedStep(FCoreAthenaBotController& Bot, const wchar_t* Kind, const void* Subject, TFunction&& Function)
{
    FBotUpdateStep Step(Bot, Kind, static_cast<const UObject*>(Subject));
    return Function();
}

// An asset the bots keep a pointer to across garbage collections and matches (an outfit, emote, weapon or class):
// rooted, so the collector never frees it under Core's caches, the map reload after a match included. Every static
// pointer to a /Game/ asset or class needs it (#447: 9.10's MakeOutgoingSpec, 0x8A80E9, read a freed
// GE_Melee_GenericDamage_C in the second match). Never a world's object: a rooted one would keep its world alive.
template <class T>
static T* KeepLoaded(T* Asset)
{
    UObject* Object = reinterpret_cast<UObject*>(Asset);
    if (Object && !Object->IsRooted())
    {
        Object->AddToRoot();
    }
    return Asset;
}

// A soft reference's path, once in OutPaths, for loading ahead (FCoreAthenaBotManager's background loads).
static void AddSoftPath(const FStringAssetReference& Reference, TArray<FString>& OutPaths)
{
    if (!Reference.IsValid())
    {
        return;
    }
    OutPaths.AddUnique(Reference.ToString());
}

// The paths of Object's soft object or class member Name (TSoftObjectPtr, TSoftClassPtr, or an array of them), read
// through its property: nothing where the build's class has no such member.
static void AddSoftMemberPaths(UObject* Object, const wchar_t* Name, TArray<FString>& OutPaths)
{
    UProperty* Property = Object ? Object->GetClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    if (!Property)
    {
        return;
    }
    const size_t SoftSize = sizeof(TAssetPtr<UObject>) + (ObjectLayout::Current.bSoftObjectPaths ? Reflection::SoftPathGrowth<TAssetPtr<UObject>> : 0);
    const uint8_t* Value = reinterpret_cast<const uint8_t*>(Object) + Property->GetOffset_ForInternal();
    if (Property->GetClass()->HasAnyCastFlag(CASTCLASS_UArrayProperty))
    {
        UProperty* Inner = static_cast<UArrayProperty*>(Property)->Inner;
        if (!Inner || static_cast<size_t>(Inner->ElementSize) != SoftSize)
        {
            return;
        }
        const TArray<TAssetPtr<UObject>>& Elements = *reinterpret_cast<const TArray<TAssetPtr<UObject>>*>(Value);
        for (int32_t Index = 0; Index < Elements.Num(); ++Index)
        {
            AddSoftPath(SoftElementAt(Elements, Index).ToStringReference(), OutPaths);
        }
        return;
    }
    if (static_cast<size_t>(Property->ElementSize) == SoftSize)
    {
        AddSoftPath(reinterpret_cast<const TAssetPtr<UObject>*>(Value)->ToStringReference(), OutPaths);
    }
}

// The engine's online interface (UOnlineEngineInterface::Get(): its one OnlineEngineInterfaceImpl object).
static UObject* OnlineEngineInterface()
{
    static FWeakObjectPtr Cached;
    if (UObject* Interface = Cached.Get())
    {
        return Interface;
    }
    static UClass* InterfaceClass = FindObject<UClass>(nullptr, L"/Script/Engine.OnlineEngineInterface");
    for (TObjectIterator<UObject> It; It && InterfaceClass; ++It)
    {
        if ((*It)->IsA(InterfaceClass))
        {
            Cached = FWeakObjectPtr(*It);
            return *It;
        }
    }
    return nullptr;
}

// A player's id, which its connection brings and its login gives its player state (AGameModeBase::InitNewPlayer's
// SetUniqueId): made the way a connection's replicated id is, by the online interface's CreateUniquePlayerId. A
// client keeps the names of the other players by their ids (AFortPlayerState::SetPlayerName, 3.1 0xEAC480, files the
// name under UniqueId; GetPlayerNameCustom, 0xE974E0, reads it back from there), so bots without one all shared one
// name on clients. Id is never an account id (not hex), so match results and rewards pass bots by.
static bool AssignUniqueId(APlayerState* State, const FString& Id)
{
    FUniqueNetIdRepl& UniqueId = State->UniqueId;
    // FUniqueNetIdWrapper: its vtable, then the TSharedPtr<const FUniqueNetId> (object, reference controller).
    void** SharedPtr = reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(&UniqueId) + sizeof(void*));
    UObject* Interface = SharedPtr[0] ? nullptr : OnlineEngineInterface();
    if (!Interface || !Finder::ResolveCreateUniquePlayerIdLive(*reinterpret_cast<void* const* const*>(Interface)))
    {
        return false;
    }
    void* Made[2] = {};
    const FString& IdString = Id;
    // UE 4.20's Type (NAME_None: the default online subsystem, whose ids the players have); 4.19's takes Str alone and
    // leaves r9 be.
    const FName Type = NAME_None;
    CallVirtual<void**>(Interface, Natives::UOnlineEngineInterface_CreateUniquePlayerIdIndex, Made, &IdString, Type);
    if (!Made[0])
    {
        return false;
    }
    // The new id's one reference moves into the player state's.
    SharedPtr[0] = Made[0];
    SharedPtr[1] = Made[1];
    return UniqueId.IsValid();
}

// What a trap's trigger filter (FFortTargetFilter, 3.1 0x842D20) reads of a bot's pawn, once a match: its team
// through the game's own team lookup (UFortKismetLibrary::GetActorTeam; friends are passed by: AFortGameStateZone's
// 0xB880E0 compares the teams), and whether it can be damaged (the Damageable filter wants bCanBeDamaged).
static void LogTrapTargeting(AFortPlayerPawnAthena* Pawn)
{
    static int32_t Logged = 0;
    static UFunction* GetActorTeam = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortKismetLibrary:GetActorTeam");
    static UClass* Library = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortKismetLibrary");
    if (Logged >= 2 || !Pawn || !GetActorTeam || !Library)
    {
        return;
    }
    ++Logged;
    Reflection::FParams Params(GetActorTeam, true);
    uint8_t Team = 0xFF;
    if (Params.Set(L"Actor", reinterpret_cast<AActor*>(Pawn)) && Params.Call(Library->GetDefaultObject()))
    {
        Team = Params.Take<uint8_t>(L"ReturnValue");
    }
    APlayerState* State = static_cast<APlayerState*>(Pawn->PlayerState);
    AFortPlayerStateAthena* AthenaState = State ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(State)) : nullptr;
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's team for the game (traps' filter): %d, its player state's %d, can be damaged %s"), *reinterpret_cast<UObject*>(Pawn)->GetName(), static_cast<int32_t>(Team),
        AthenaState ? static_cast<int32_t>(static_cast<uint8_t>(AthenaState->TeamIndex)) : -1, (static_cast<bool>(Pawn->bCanBeDamaged)) ? TEXT("true") : TEXT("false"));
}

// -CoreBotHotDrop (testing): everyone lands around the first bot's spot, one per match.
static FVector HotDrop;
static bool bHasHotDrop = false;
// The fire cue each weapon ability sends (the abilities are the match's).
static TMap<const UObject*, FName> CueTags;
// The impact cue each weapon ability sends with a shot's hit (its EffectContainers' ImpactCues).
static TMap<const UObject*, FName> ImpactCueTags;

// The weapon's fire ability: the spec the bot's ability system has for its PrimaryAbilitySpecHandle, or, for a weapon
// whose ability the bot's ability system wasn't given (no spec for its handle), the weapon data's PrimaryFireAbility
// default, which sends the same cues (CoreV2 #252: the bots' guns made no sound when the spec lookup failed, as no cue
// went out at all).
static const UObject* WeaponFireAbilityOf(AFortPlayerPawnAthena* Pawn, AFortWeapon* Weapon)
{
    UAbilitySystemComponent* AbilitySystem = Pawn ? static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent) : nullptr;
    FGameplayAbilitySpec* Spec = AbilitySystem && Weapon && AFortWeapon::HasPrimaryAbilitySpecHandle() ? AbilitySystem->FindAbilitySpecFromHandle(Weapon->PrimaryAbilitySpecHandle) : nullptr;
    const UObject* Ability = Spec ? reinterpret_cast<const UObject*>(static_cast<UGameplayAbility*>(Spec->Ability)) : nullptr;
    if (!Ability && Weapon)
    {
        UObject* Definition = reinterpret_cast<UObject*>(static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData));
        UProperty* AbilityProperty = Definition ? Definition->GetClass()->FindPropertyByName(FName(L"PrimaryFireAbility", FNAME_Find)) : nullptr;
        UClass* AbilityClass = AbilityProperty ? reinterpret_cast<TAssetSubclassOf<UObject>*>(reinterpret_cast<uint8_t*>(Definition) + AbilityProperty->GetOffset_ForInternal())->LoadSynchronous() : nullptr;
        Ability = AbilityClass ? AbilityClass->GetDefaultObject() : nullptr;
    }
    return Ability;
}

// AFortWeaponRanged::bPersistentFireFX (its ShouldUsePersistentFireFX, 3.3 0xFE1490, reads it): the weapon's fire
// effects loop while its fire cue is active instead of playing once per executed cue.
static bool UsesPersistentFireFX(AFortWeapon* Weapon)
{
    static UClass* RangedClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortWeaponRanged");
    static UBoolProperty* PersistentProperty = RangedClass ? static_cast<UBoolProperty*>(RangedClass->FindPropertyByName(FName(L"bPersistentFireFX", FNAME_Find))) : nullptr;
    UObject* Object = reinterpret_cast<UObject*>(Weapon);
    return PersistentProperty && Object && Object->IsA(RangedClass) && PersistentProperty->GetPropertyValue_InContainer(Object);
}

// One of the pawn's gameplay cue multicasts (its IAbilitySystemReplicationProxyInterface), by name, from the pawn's
// class: AFortPlayerPawnAthena declares them up to 5.30 and 5.40 moved them to AFortPawn
// (FortPawn:NetMulticast_InvokeGameplayCueExecuted_WithParams, FortPawn:NetMulticast_Athena_BatchedDamageCues). The
// FortPlayerPawnAthena path found nothing on 5.40, so the bots' shots sent no cue there at all: no sound, no muzzle
// flash, no tracer (CoreV2 #392).
static UFunction* PawnCueMulticast(AFortPlayerPawnAthena* Pawn, const wchar_t* Name)
{
    const UObject* Object = reinterpret_cast<const UObject*>(Pawn);
    return Object ? Object->FindFunction(FName(Name, FNAME_Find)) : nullptr;
}

// A weapon fire cue's FGameplayCueParameters as the fire ability fills them: the pawn as instigator, the weapon as
// causer, its item definition as source, the shot's end as location.
static void FillWeaponCueParameters(uint8_t* CueParameters, AFortPlayerPawnAthena* Pawn, AFortWeapon* Weapon, const FVector& ImpactLocation)
{
    static UScriptStruct* CueParametersStruct = FindObject<UScriptStruct>(nullptr, L"/Script/GameplayAbilities.GameplayCueParameters");
    if (!CueParameters || !CueParametersStruct || !Weapon)
    {
        return;
    }
    const auto Field = [CueParameters](const wchar_t* Name) -> uint8_t*
    {
        UProperty* Property = CueParametersStruct->FindPropertyByName(FName(Name, FNAME_Find));
        return Property ? CueParameters + Property->GetOffset_ForInternal() : nullptr;
    };
    if (uint8_t* Instigator = Field(L"Instigator"))
    {
        *reinterpret_cast<TWeakObjectPtr<UObject>*>(Instigator) = reinterpret_cast<UObject*>(Pawn);
    }
    if (uint8_t* Causer = Field(L"EffectCauser"))
    {
        *reinterpret_cast<TWeakObjectPtr<UObject>*>(Causer) = reinterpret_cast<UObject*>(Weapon);
    }
    if (uint8_t* Source = Field(L"SourceObject"))
    {
        *reinterpret_cast<TWeakObjectPtr<UObject>*>(Source) = reinterpret_cast<UObject*>(static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData));
    }
    if (uint8_t* Location = Field(L"Location"))
    {
        *reinterpret_cast<FVector*>(Location) = ImpactLocation;
    }
}

// A weapon hit's effect context (FFortGameplayEffectContext, behind an FGameplayEffectContextHandle) as a player's shot
// has it: the weapon as the damage source, whose stats row the damage execution reads (UFortDamageFormulaExecution
// Calculation, 3.1 0xC49090: a context without one deals 0), the pawn as instigator and the weapon as causer. The bot's
// ability system is its player state's, so the ability system's own context names the player state, and the victim's
// damage cue (AFortPawn::GameplayCue_Damage, 3.1 0xDECD40) reads the instigator as a pawn: its controller and its
// location for the hit's direction.
static bool SetWeaponShotContext(void* ContextHandle, AFortPlayerPawnAthena* Pawn, AFortWeapon* Weapon)
{
    static UScriptStruct* FortContext = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.FortGameplayEffectContext");
    static UProperty* DamageSourceProperty = FortContext ? FortContext->FindPropertyByName(FName(L"DamageSourceObject", FNAME_Find)) : nullptr;
    static UProperty* InstigatorProperty = FortContext ? FortContext->FindPropertyByName(FName(L"Instigator", FNAME_Find)) : nullptr;
    static UProperty* CauserProperty = FortContext ? FortContext->FindPropertyByName(FName(L"EffectCauser", FNAME_Find)) : nullptr;
    // Its shared FGameplayEffectContext follows the handle's vtable. The ability system globals make Fortnite's
    // context (UFortAbilitySystemGlobals::AllocGameplayEffectContext, 0xC8 bytes on 3.1).
    uint8_t* ContextData = ContextHandle ? static_cast<uint8_t**>(ContextHandle)[1] : nullptr;
    if (!ContextData || !DamageSourceProperty || !Weapon)
    {
        return false;
    }
    *reinterpret_cast<FWeakObjectPtr*>(ContextData + DamageSourceProperty->GetOffset_ForInternal()) = reinterpret_cast<UObject*>(Weapon);
    if (InstigatorProperty && CauserProperty)
    {
        *reinterpret_cast<FWeakObjectPtr*>(ContextData + InstigatorProperty->GetOffset_ForInternal()) = reinterpret_cast<UObject*>(Pawn);
        *reinterpret_cast<FWeakObjectPtr*>(ContextData + CauserProperty->GetOffset_ForInternal()) = reinterpret_cast<UObject*>(Weapon);
    }
    return true;
}

namespace
{
    // A script struct's value Core holds between two of the game's calls (an effect container, a container spec), made
    // and torn down by the struct's own code.
    class FStructValue
    {
    public:
        explicit FStructValue(UScriptStruct* InStruct)
            : Struct(InStruct)
            , Storage()
        {
            if (Struct)
            {
                Storage.AddZeroed(Struct->GetStructureSize());
                Struct->InitializeStruct(Storage.GetData());
            }
        }
        ~FStructValue()
        {
            if (Struct)
            {
                Struct->DestroyStruct(Storage.GetData());
            }
        }
        FStructValue(const FStructValue&) = delete;
        FStructValue& operator=(const FStructValue&) = delete;

        void* Get() { return Struct ? Storage.GetData() : nullptr; }

    private:
        UScriptStruct* Struct;
        TArray<uint8_t> Storage;
    };
}

// EMovementMode: walking on the ground.
static constexpr uint8_t MoveWalking = 1;
// The time a heal on the way into the next circle leaves to spare (Core's; ShouldHeadForSafeZone).
static constexpr float SafeZoneHealSpareTime = 5.0f;
// EFortMovementStyle.
static constexpr uint8_t StyleRunning = 0;
static constexpr uint8_t StyleWalking = 1;
static constexpr uint8_t StyleSprinting = 3;
// EPathFollowingStatus::Idle.
static constexpr uint8_t PathIdle = 0;
// A goal farther than this is reached a leg at a time (Core's 🟡: legs end inside the 40 m of navmesh tiles built
// around each bot); the next leg is asked for once the bot is this close to its leg's end; a path ending this close
// to its goal (plus the goal's acceptance) leaves a last straight step.
static constexpr float LegGoalDistance = 5000.0f;
static constexpr float NextLegDistance = 1000.0f;
static constexpr float LastStepDistance = 250.0f;
// EscapeArmedEnemy (Core's guesses): how near an armed enemy sends an unarmed bot running, how far it runs for a gun, and
// how close the enemy is when, with neither gun nor cover to run to, it swings its pickaxe instead.
static constexpr float EscapeEnemyRange = 5000.0f;
static constexpr float EscapeGunRange = 4000.0f;
static constexpr float EscapePickaxeRange = 500.0f;

// Whether the game's own fire works for a weapon (1), doesn't (0), or isn't known yet (absent): learnt from the
// first shot with it, for every bot.
static TMap<UFortWeaponItemDefinition*, int32_t> WeaponFireWorks;

// UMovementComponent::GetMaxSpeed (BlueprintPure): what the pawn's movement walks at now (Fortnite's movement
// component reads the pawn's movement set for its movement style).
static float MaxSpeedOf(UCharacterMovementComponent* Movement)
{
    static UFunction* Function = FindObject<UFunction>(nullptr, L"/Script/Engine.MovementComponent:GetMaxSpeed");
    Reflection::FParams Params(Function, true);
    return Function && Movement && Params.Call(reinterpret_cast<UObject*>(Movement)) ? Params.Take<float>(L"ReturnValue") : -1.0f;
}

// A trace from Start to End hits something solid that isn't a pawn (the bot's own pawn is ignored).
static bool IsBlocked(AFortPlayerPawnAthena* Pawn, const FVector& Start, const FVector& End, UObject** OutHitActor = nullptr)
{
    FVector Hit;
    UObject* HitActor = nullptr;
    UObject* HitComponent = nullptr;
    if (!UKismetSystemLibrary::LineTraceSingle(Pawn, Start, End, 0, false, true, Hit, HitActor, HitComponent))
    {
        return false;
    }
    if (OutHitActor)
    {
        *OutHitActor = HitActor;
    }
    return !(HitActor && Cast<APawn>(HitActor));
}

namespace
{
    // What the pawn can step and jump over, from its own movement and capsule: its feet (the capsule's bottom), its
    // capsule's radius, the movement's MaxStepHeight, and the height a jump lifts it (JumpZVelocity^2 / 2|GravityZ|,
    // the gravity with the movement's GravityScale and the game state's jump overrides already in it). False where the
    // build lacks one of them (the caller then doesn't jump ahead).
    struct FCoreJumpReach
    {
        float Feet = 0.0f;
        float Radius = 0.0f;
        float StepHeight = 0.0f;
        float JumpHeight = 0.0f;
    };
}

static bool GetJumpReach(AFortPlayerPawnAthena* Pawn, const FVector& Location, FCoreJumpReach& OutReach)
{
    ACharacter* Character = static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn));
    UCharacterMovementComponent* Movement = Character ? static_cast<UCharacterMovementComponent*>(Character->CharacterMovement) : nullptr;
    UCapsuleComponent* Capsule = Character ? static_cast<UCapsuleComponent*>(Character->CapsuleComponent) : nullptr;
    if (!Movement || !Capsule)
    {
        return false;
    }
    const auto ReadFloat = [](UObject* Object, const wchar_t* Name, float& OutValue)
    {
        UProperty* Property = Object->GetClass()->FindPropertyByName(FName(Name, FNAME_Find));
        if (!Property)
        {
            return false;
        }
        OutValue = *reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(Object) + Property->GetOffset_ForInternal());
        return true;
    };
    float JumpZVelocity = 0.0f;
    if (!ReadFloat(reinterpret_cast<UObject*>(Movement), L"JumpZVelocity", JumpZVelocity) || !ReadFloat(reinterpret_cast<UObject*>(Movement), L"MaxStepHeight", OutReach.StepHeight))
    {
        return false;
    }
    static UFunction* RadiusFunction = FindObject<UFunction>(nullptr, L"/Script/Engine.CapsuleComponent:GetScaledCapsuleRadius");
    Reflection::FParams RadiusParams(RadiusFunction, true);
    OutReach.Radius = RadiusFunction && RadiusParams.Call(reinterpret_cast<UObject*>(Capsule)) ? RadiusParams.Take<float>(L"ReturnValue") : 0.0f;
    const float HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
    const float GravityZ = reinterpret_cast<UMovementComponent*>(Movement)->GetGravityZ();
    if (OutReach.Radius <= 0.0f || HalfHeight <= 0.0f || GravityZ > -1.0f || JumpZVelocity <= 0.0f)
    {
        return false;
    }
    OutReach.Feet = Location.Z - HalfHeight;
    OutReach.JumpHeight = JumpZVelocity * JumpZVelocity / (-2.0f * GravityZ);
    return true;
}

// Whether Distance ahead along Way there is nothing to land on within three levels (BreakDownFromRoof's limit).
static bool IsDropAhead(AFortPlayerPawnAthena* Pawn, const FVector& Location, const FCoreJumpReach& Reach, const FVector& Way, float Distance)
{
    // Something in the way (a wall, rising ground): it doesn't get there, and a trace down could start inside it.
    const FVector Knee(Location.X, Location.Y, Reach.Feet + Reach.StepHeight);
    const FVector There = Knee + Way * Distance;
    return !IsBlocked(Pawn, Knee, There) && !IsBlocked(Pawn, There, FVector(There.X, There.Y, Reach.Feet - 3.0f * 384.0f));
}

// A mountainside ahead along Direction: the ground 1 m ahead well above the ground under the bot, and 2.5 m ahead
// higher again by as much, too steep to walk up or to get onto with a jump (a ledge or a step levels off). The knee
// trace hits such a slope with the head trace clear, which read as something low to jump over: bots jumped into the
// side of mountains until they gave up (CoreV2 #373).
static bool IsSteepSlopeAhead(AFortPlayerPawnAthena* Pawn, const FVector& Location, const FVector& Direction)
{
    const auto GroundAt = [Pawn, &Location](const FVector& Where, float& OutZ)
    {
        FVector Hit;
        UObject* HitActor = nullptr;
        UObject* HitComponent = nullptr;
        const bool bHit = UKismetSystemLibrary::LineTraceSingle(Pawn, FVector(Where.X, Where.Y, Location.Z + 400.0f), FVector(Where.X, Where.Y, Location.Z - 300.0f), 0, false, true, Hit, HitActor, HitComponent)
            && !(HitActor && Cast<APawn>(HitActor));
        OutZ = Hit.Z;
        return bHit;
    };
    float Under = 0.0f;
    float Near = 0.0f;
    float Far = 0.0f;
    if (Direction.SizeSquared() < 0.01f || !GroundAt(Location, Under) || !GroundAt(Location + Direction * 100.0f, Near) || !GroundAt(Location + Direction * 250.0f, Far))
    {
        return false;
    }
    return Near - Under > 70.0f && Far - Near > 90.0f;
}

// The trace type (ETraceTypeQuery) of the game's weapon trace channel: the custom channel FCC_Trace_Weapon in
// UCollisionProfile's DefaultChannelResponses (DefaultEngine.ini). The engine maps trace types to channels in channel
// order, Visibility and Camera first (UCollisionProfile::LoadProfileConfig). Player-built pieces are what weapons hit
// on that channel; a Visibility trace alone let the bots' shots through walls (the "wallbang" report on #233).
// 0xFF when the build has no such channel.
static uint8_t WeaponTraceType()
{
    static int32_t Cached = -1;
    if (Cached >= 0)
    {
        return static_cast<uint8_t>(Cached);
    }
    Cached = 0xFF;
    UClass* ProfileClass = FindObject<UClass>(nullptr, L"/Script/Engine.CollisionProfile");
    UObject* Profile = ProfileClass ? ProfileClass->GetDefaultObject() : nullptr;
    UProperty* Responses = ProfileClass ? ProfileClass->FindPropertyByName(FName(L"DefaultChannelResponses", FNAME_Find)) : nullptr;
    UScriptStruct* SetupStruct = FindObject<UScriptStruct>(nullptr, L"/Script/Engine.CustomChannelSetup");
    UProperty* ChannelProperty = SetupStruct ? SetupStruct->FindPropertyByName(FName(L"Channel", FNAME_Find)) : nullptr;
    UProperty* NameProperty = SetupStruct ? SetupStruct->FindPropertyByName(FName(L"Name", FNAME_Find)) : nullptr;
    UBoolProperty* TraceProperty = SetupStruct ? static_cast<UBoolProperty*>(SetupStruct->FindPropertyByName(FName(L"bTraceType", FNAME_Find))) : nullptr;
    if (!Profile || !Responses || !ChannelProperty || !NameProperty || !TraceProperty)
    {
        UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: the collision profile's channels weren't found: bot shots trace the Visibility channel only"));
        return static_cast<uint8_t>(Cached);
    }
    struct FRawArray
    {
        uint8_t* Data;
        int32_t Num;
        int32_t Max;
    };
    const FRawArray& Array = *reinterpret_cast<const FRawArray*>(reinterpret_cast<uint8_t*>(Profile) + Responses->GetOffset_ForInternal());
    const int32_t Size = SetupStruct->GetStructureSize();
    TArray<TPair<uint8_t, FString>> TraceChannels;
    FString Listed;
    for (int32_t Index = 0; Index < Array.Num; ++Index)
    {
        const uint8_t* Entry = Array.Data + static_cast<ptrdiff_t>(Index) * Size;
        const uint8_t Channel = *(Entry + ChannelProperty->GetOffset_ForInternal());
        const FString Name = reinterpret_cast<const FName*>(Entry + NameProperty->GetOffset_ForInternal())->ToString();
        const bool bTrace = TraceProperty->GetPropertyValue_InContainer(Entry);
        Listed += FString::Printf(L"%s%d %s%s", Listed.IsEmpty() ? L"" : L", ", static_cast<int32_t>(Channel), *Name, bTrace ? L" (trace)" : L"");
        if (bTrace)
        {
            TraceChannels.Add(TPair<uint8_t, FString>{ Channel, Name });
        }
    }
    Algo::Sort(TraceChannels, [](const TPair<uint8_t, FString>& A, const TPair<uint8_t, FString>& B)
        { return A.Key != B.Key ? A.Key < B.Key : FCString::Strcmp(*A.Value, *B.Value) < 0; });
    for (int32_t Index = 0; Index < TraceChannels.Num(); ++Index)
    {
        const FString& Name = TraceChannels[Index].Value;
        // 3.1: FCC_Trace_Weapon (FCC_Trace_WeaponCapsule and FCC_Trace_WeaponMulti are the game's wider sweeps).
        if (Name.Equals(L"fcc_trace_weapon", ESearchCase::IgnoreCase) || Name.Equals(L"weapon", ESearchCase::IgnoreCase))
        {
            Cached = static_cast<int32_t>(2 + Index);
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: bot shots trace Visibility and %s (channel %u, trace type %d); the custom channels: %s"), *Name, TraceChannels[Index].Key, Cached, *Listed);
            return static_cast<uint8_t>(Cached);
        }
    }
    UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: no weapon trace channel among %s: bot shots trace the Visibility channel only"), *Listed);
    return static_cast<uint8_t>(Cached);
}

// Whether a shot (or a look) from Start reaches Target at End: the first blocking hit on the Visibility channel and on
// the weapon channel is Target, or nothing. OutBlocker is what stopped it.
static bool HasClearShot(AFortPlayerPawnAthena* Pawn, const FVector& Start, const FVector& End, const void* Target, UObject** OutBlocker = nullptr, FVector* OutImpact = nullptr)
{
    const uint8_t WeaponChannel = WeaponTraceType();
    for (const uint8_t Channel : { static_cast<uint8_t>(0), WeaponChannel })
    {
        if (Channel == 0xFF)
        {
            continue;
        }
        FVector Hit;
        UObject* HitActor = nullptr;
        UObject* HitComponent = nullptr;
        if (UKismetSystemLibrary::LineTraceSingle(Pawn, Start, End, Channel, false, true, Hit, HitActor, HitComponent) && HitActor != Target)
        {
            if (OutBlocker)
            {
                *OutBlocker = HitActor;
            }
            if (OutImpact)
            {
                *OutImpact = Hit;
            }
            return false;
        }
    }
    return true;
}

// A float of a struct (a data table row) by its property's name.
static float* FloatOf(UStruct* Struct, void* Data, const wchar_t* Name)
{
    UProperty* Property = Struct && Data ? Struct->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    return Property && Property->ElementSize == 4 && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UFloatProperty)
        ? reinterpret_cast<float*>(static_cast<uint8_t*>(Data) + Property->GetOffset_ForInternal()) : nullptr;
}

// An attribute of an attribute set by its name.
static FGameplayAttributeData* AttributeOf(UObject* Set, const wchar_t* Name)
{
    UProperty* Property = Set ? Set->GetClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    return Property ? reinterpret_cast<FGameplayAttributeData*>(reinterpret_cast<uint8_t*>(Set) + Property->GetOffset_ForInternal()) : nullptr;
}

// The pawn's movement attributes from its hero's stats row (FFortPlayerPawnStats: the hero's LegacyStatHandle,
// CharacterAttributesPlayer.PlayerLoadout_AthenaPlayer for Battle Royale's heroes), where they are still 0. A
// player's are initialised from it when their hero is applied; nothing does that for an AI controller's pawn, so its
// movement set's speeds stay 0, UFortMovementComp_Character::GetMaxSpeed (3.0 0xCAD090) returns 0 and the pawn
// creeps at the engine's analog minimum (~105 u/s: phase 1's speed).
static int32_t InitializeMovementAttributes(AFortPlayerPawnAthena* Pawn, UObject* Hero)
{
    UProperty* HandleProperty = Hero ? Hero->GetClass()->FindPropertyByName(FName(L"LegacyStatHandle", FNAME_Find)) : nullptr;
    FDataTableRowHandle* Handle = HandleProperty ? reinterpret_cast<FDataTableRowHandle*>(reinterpret_cast<uint8_t*>(Hero) + HandleProperty->GetOffset_ForInternal()) : nullptr;
    UDataTable* Table = Handle ? static_cast<UDataTable*>(Handle->DataTable) : nullptr;
    FName RowName = Handle ? static_cast<FName>(Handle->RowName) : FName();
    if (!Table)
    {
        static UDataTable* PlayerTable = KeepLoaded(LoadObject<UDataTable>(nullptr, L"/Game/Characters/Player/DataTables/CharacterAttributesPlayer.CharacterAttributesPlayer"));
        Table = PlayerTable;
        RowName = FName(L"PlayerLoadout_AthenaPlayer");
    }
    uint8_t* Row = Table ? Table->FindRowUnchecked(RowName) : nullptr;
    UScriptStruct* RowStruct = Row ? static_cast<UScriptStruct*>(Table->RowStruct) : nullptr;
    if (!Row || !RowStruct)
    {
        return 0;
    }
    int32_t Written = 0;
    const auto Init = [&](UObject* Set, const wchar_t* Attribute, const wchar_t* Stat)
    {
        FGameplayAttributeData* Data = AttributeOf(Set, Attribute);
        const float* Value = FloatOf(RowStruct, Row, Stat);
        if (Data && Value && *Value > 0.0f && Data->CurrentValue == 0.0f)
        {
            Data->BaseValue = *Value;
            Data->CurrentValue = *Value;
            ++Written;
        }
    };
    UObject* MovementSet = reinterpret_cast<UObject*>(static_cast<UFortMovementSet*>(Pawn->MovementSet));
    Init(MovementSet, L"WalkSpeed", L"SpeedWalk");
    Init(MovementSet, L"RunSpeed", L"SpeedRun");
    Init(MovementSet, L"SprintSpeed", L"SpeedSprint");
    Init(MovementSet, L"CrouchedRunSpeed", L"SpeedCrouchedRun");
    Init(MovementSet, L"CrouchedSprintSpeed", L"SpeedCrouchedSprint");
    Init(MovementSet, L"BackwardSpeedMultiplier", L"SpeedBackwardsMultiplier");
    if (FGameplayAttributeData* Multiplier = AttributeOf(MovementSet, L"SpeedMultiplier"); Multiplier && Multiplier->CurrentValue == 0.0f)
    {
        Multiplier->BaseValue = 1.0f;
        Multiplier->CurrentValue = 1.0f;
        ++Written;
    }
    UProperty* AdvancedProperty = reinterpret_cast<UObject*>(Pawn)->GetClass()->FindPropertyByName(FName(L"AdvancedMovementSet", FNAME_Find));
    UObject* Advanced = AdvancedProperty ? *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(Pawn) + AdvancedProperty->GetOffset_ForInternal()) : nullptr;
    for (const wchar_t* Name : { L"GroundFriction", L"BrakingDecelerationWalking", L"MaxAcceleration", L"BrakingFrictionFactor", L"JumpZVelocity", L"MinAnalogWalkSpeed" })
    {
        Init(Advanced, Name, Name);
    }
    return Written;
}

static FVector RotateYaw(const FVector& Direction, float Degrees)
{
    const float Radians = Degrees * (3.1415926535897932f / 180.0f);
    const float C = FMath::Cos(Radians);
    const float S = FMath::Sin(Radians);
    return FVector(Direction.X * C - Direction.Y * S, Direction.X * S + Direction.Y * C, 0.0f);
}

static FVector LocationOf(const AActor* Actor)
{
    return Actor ? Actor->GetTransform().GetLocation() : FVector();
}

static float Dist2D(const FVector& A, const FVector& B)
{
    return FMath::Sqrt((A.X - B.X) * (A.X - B.X) + (A.Y - B.Y) * (A.Y - B.Y));
}

// Adds a scope's time to the summary's moving (MoveTowards) or fighting (RangeAttack, less the moving in it).
class FBotTimeScope
{
public:
    FBotTimeScope(FCoreAthenaBotManager& InManager, bool bInFight)
        : BotManager(InManager), bFight(bInFight), MovementBefore(InManager.GetMovementSeconds()), Start(FPlatformTime::Seconds())
    {
    }
    ~FBotTimeScope()
    {
        const double Seconds = FPlatformTime::Seconds() - Start;
        if (bFight)
        {
            BotManager.AddFightTime(Seconds - (BotManager.GetMovementSeconds() - MovementBefore));
        }
        else
        {
            BotManager.AddMovementTime(Seconds);
        }
    }
    FBotTimeScope(const FBotTimeScope&) = delete;
    FBotTimeScope& operator=(const FBotTimeScope&) = delete;

private:
    FCoreAthenaBotManager& BotManager;
    bool bFight;
    double MovementBefore;
    double Start;
};

static FVector Direction2D(const FVector& From, const FVector& To)
{
    const float Length = Dist2D(From, To);
    return Length > 1.0f ? FVector((To.X - From.X) / Length, (To.Y - From.Y) / Length, 0.0f) : FVector();
}

static float RandomRange(float Min, float Max)
{
    return Min + (Max - Min) * FMath::FRand();
}

static FString NameOf(const UObject* Object)
{
    return Object ? Object->GetName() : FString(L"none");
}

FBotUpdateStep::~FBotUpdateStep()
{
    Current = Parent;
    const double Ms = (FPlatformTime::Seconds() - Start) * 1000.0;
    const FCoreAthenaBotManager::FProcessIo Io = FCoreAthenaBotManager::ProcessIo().Since(IoStart);
    if (Parent)
    {
        Parent->ChildMs += Ms;
        Parent->ChildIo.ReadBytes += Io.ReadBytes;
        Parent->ChildIo.PageFaults += Io.PageFaults;
    }
    // Only what could show in a slow update (the line lists the biggest): the subject is named while it is still
    // there (a broken piece goes at the next collection).
    const double OwnMs = FMath::Max(Ms - ChildMs, 0.0);
    const FCoreAthenaBotManager::FProcessIo OwnIo = Io.Since(ChildIo);
    if (OwnMs >= 5.0 || OwnIo.ReadBytes >= 64 * 1024)
    {
        Bot.AddUpdateStep(FString(Kind) + L" " + NameOf(Subject), OwnMs, OwnIo);
    }
}

// The outfits bots wear: Battle Royale's default characters (8.30 reads the bot's from its customization loadout).
static UAthenaCharacterItemDefinition* RandomCharacter()
{
    // The build's own outfits: what the asset manager lists as the primary asset type "AthenaCharacter" (the
    // locker's list), CID_*_Athena_Commando_*; loaded and kept when a bot is dressed in one. The default outfits
    // when the list is empty.
    static TArray<FString> OutfitPaths;
    static bool bListed = false;
    if (!bListed)
    {
        bListed = true;
        UAssetManager* AssetManager = GEngine ? static_cast<UAssetManager*>(GEngine->AssetManager) : nullptr;
        TArray<FAssetData> AssetDataList;
        if (AssetManager && AssetManager->GetPrimaryAssetDataList(FName(L"AthenaCharacter"), AssetDataList))
        {
            for (int32_t Index = 0; Index < AssetDataList.Num(); ++Index)
            {
                const FString Name = AssetDataList[Index].AssetName.ToString();
                if (Name.StartsWith(L"CID_", ESearchCase::CaseSensitive) && Name.Contains(L"_Athena_Commando_", ESearchCase::CaseSensitive))
                {
                    OutfitPaths.Add(AssetDataList[Index].ObjectPath.ToString());
                }
            }
        }
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %d outfits for the bots to wear"), OutfitPaths.Num());
    }
    for (int32_t Attempt = 0; Attempt < 3 && OutfitPaths.Num() > 0; ++Attempt)
    {
        const FString& Path = OutfitPaths[FMath::Rand() % OutfitPaths.Num()];
        if (UAthenaCharacterItemDefinition* Character = LoadObject<UAthenaCharacterItemDefinition>(nullptr, *Path); Character && static_cast<UFortHeroType*>(Character->HeroDefinition))
        {
            // Kept, as the bot keeps it for the whole match (LoadoutCharacter) and only its pawn's loadout refers to
            // it. Unkept, a collection after the warmup pawns went for the bus freed it, and the pawn the bot left
            // the bus with got the freed outfit as its CustomizationLoadout.Character: when that pawn's parts had
            // loaded, 5.41's variant pass (0xC45A30, the pawn's slot 0xEB8 from UpdateCharacterCustomization_PostLoad)
            // called the outfit's virtual through the freed block's header and the server crashed (CoreV2 #397).
            return KeepLoaded(Character);
        }
    }
    static TArray<UAthenaCharacterItemDefinition*> Characters;
    static bool bLoaded = false;
    if (!bLoaded)
    {
        bLoaded = true;
        for (const wchar_t* Path : { L"/Game/Athena/Items/Cosmetics/Characters/CID_001_Athena_Commando_F_Default.CID_001_Athena_Commando_F_Default",
                 L"/Game/Athena/Items/Cosmetics/Characters/CID_002_Athena_Commando_F_Default.CID_002_Athena_Commando_F_Default",
                 L"/Game/Athena/Items/Cosmetics/Characters/CID_003_Athena_Commando_F_Default.CID_003_Athena_Commando_F_Default",
                 L"/Game/Athena/Items/Cosmetics/Characters/CID_004_Athena_Commando_F_Default.CID_004_Athena_Commando_F_Default",
                 L"/Game/Athena/Items/Cosmetics/Characters/CID_005_Athena_Commando_M_Default.CID_005_Athena_Commando_M_Default",
                 L"/Game/Athena/Items/Cosmetics/Characters/CID_006_Athena_Commando_M_Default.CID_006_Athena_Commando_M_Default",
                 L"/Game/Athena/Items/Cosmetics/Characters/CID_007_Athena_Commando_M_Default.CID_007_Athena_Commando_M_Default",
                 L"/Game/Athena/Items/Cosmetics/Characters/CID_008_Athena_Commando_M_Default.CID_008_Athena_Commando_M_Default" })
        {
            if (UAthenaCharacterItemDefinition* Character = KeepLoaded(LoadObject<UAthenaCharacterItemDefinition>(nullptr, Path)))
            {
                Characters.Add(Character);
            }
        }
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %d default outfits for the bots"), Characters.Num());
    }
    return Characters.Num() == 0 ? nullptr : Characters[FMath::Rand() % Characters.Num()];
}

// A random cosmetic of the build's own: what the asset manager lists as the primary asset type AssetType (the
// locker's lists: AthenaPickaxe, AthenaGlider, AthenaBackpack, AthenaSkyDiveContrail), loaded and kept. Null when
// the build lists none.
static UObject* RandomCosmetic(const wchar_t* AssetType)
{
    static TMap<FString, TArray<FString>> Lists;
    const bool bNew = !Lists.Contains(AssetType);
    TArray<FString>& Paths = Lists.FindOrAdd(AssetType);
    if (bNew)
    {
        UAssetManager* AssetManager = GEngine ? static_cast<UAssetManager*>(GEngine->AssetManager) : nullptr;
        TArray<FAssetData> AssetDataList;
        if (AssetManager && AssetManager->GetPrimaryAssetDataList(FName(AssetType), AssetDataList))
        {
            for (int32_t Index = 0; Index < AssetDataList.Num(); ++Index)
            {
                // Not the winners' umbrellas: a player only has one after a Victory Royale.
                FString Path = AssetDataList[Index].ObjectPath.ToString();
                if (!Path.Contains(L"Umbrella", ESearchCase::CaseSensitive))
                {
                    Paths.Add(MoveTemp(Path));
                }
            }
        }
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %d %s for the bots"), Paths.Num(), AssetType);
    }
    for (int32_t Attempt = 0; Attempt < 3 && Paths.Num() > 0; ++Attempt)
    {
        if (UObject* Cosmetic = LoadObject<UObject>(nullptr, *Paths[FMath::Rand() % Paths.Num()]))
        {
            return KeepLoaded(Cosmetic);
        }
    }
    return nullptr;
}

static UAthenaGliderItemDefinition* DefaultGlider()
{
    static UAthenaGliderItemDefinition* Glider = KeepLoaded(LoadObject<UAthenaGliderItemDefinition>(nullptr, L"/Game/Athena/Items/Cosmetics/Gliders/DefaultGlider.DefaultGlider"));
    return Glider;
}

static UAthenaPickaxeItemDefinition* DefaultPickaxe()
{
    static UAthenaPickaxeItemDefinition* Pickaxe = KeepLoaded(LoadObject<UAthenaPickaxeItemDefinition>(nullptr, L"/Game/Athena/Items/Cosmetics/Pickaxes/DefaultPickaxe.DefaultPickaxe"));
    return Pickaxe;
}

// The harvesting tool among the game mode's StartingItems: 1.7.2's pickaxe (CoreV2 #877), which has no cosmetics
// (UAthenaPickaxeItemDefinition comes with 1.8). Null on 1.8 on, whose StartingItems have none.
static UFortWeaponItemDefinition* StartingPickaxeWeapon(const AFortGameModeAthena* GameMode)
{
    if (!GameMode)
    {
        return nullptr;
    }
    static UClass* const MeleeClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortWeaponMeleeItemDefinition");
    UFortWeaponItemDefinition* Melee = nullptr;
    const TStructArray<FItemAndCount>& StartingItems = GameMode->StartingItems;
    for (int32_t Index = 0; Index < StartingItems.Num(); ++Index)
    {
        UFortItemDefinition* Definition = StartingItems[Index].Item;
        UFortWeaponItemDefinition* Weapon = Definition ? Cast<UFortWeaponItemDefinition>(Definition) : nullptr;
        if (Weapon && Definition->ItemType == EFortItemType::GetWeaponHarvest())
        {
            return Weapon;
        }
        if (Weapon && !Melee && MeleeClass && reinterpret_cast<UObject*>(Weapon)->IsA(MeleeClass))
        {
            Melee = Weapon;
        }
    }
    return Melee;
}

// What a bot with this pickaxe (null: the default one) harvests and fights with.
static UFortWeaponItemDefinition* PickaxeWeaponOf(UAthenaPickaxeItemDefinition* LoadoutPickaxe, const AFortGameModeAthena* GameMode)
{
    UAthenaPickaxeItemDefinition* Pickaxe = LoadoutPickaxe ? LoadoutPickaxe : DefaultPickaxe();
    UFortWeaponItemDefinition* Weapon = Pickaxe ? static_cast<UFortWeaponItemDefinition*>(Pickaxe->WeaponDefinition) : nullptr;
    return Weapon ? Weapon : StartingPickaxeWeapon(GameMode);
}

// The pickaxe's damage effect.
static UClass* MeleeDamageEffect()
{
    static UClass* Effect = KeepLoaded(LoadObject<UClass>(nullptr, L"/Game/Abilities/Weapons/Melee/GE_Melee_GenericDamage.GE_Melee_GenericDamage_C"));
    return Effect;
}

// The players' pawn class (PlayerPawn_Athena_C, 8.30's UFortServerBotManagerAthena::BotPlayerPawnClass). The game
// mode gives an AI controller the engine's DefaultPawn (GetDefaultPawnClassForController only answers players).
static UClass* BotPawnClass(AFortGameModeAthena* GameMode, AAIController* AIController)
{
    static UClass* Cached = nullptr;
    if (Cached)
    {
        return Cached;
    }
    UClass* AthenaPawn = AFortPlayerPawnAthena::StaticClass();
    for (TObjectIterator<UClass> It; It && AthenaPawn; ++It)
    {
        UClass* Class = *It;
        if (Class->IsChildOf(AthenaPawn) && Class->GetName().Equals(TEXT("PlayerPawn_Athena_C"), ESearchCase::CaseSensitive))
        {
            Cached = Class;
            break;
        }
    }
    if (!Cached)
    {
        UClass* Fallback = GameMode->GetDefaultPawnClassForController(AIController);
        Cached = Fallback && AthenaPawn && Fallback->IsChildOf(AthenaPawn) ? Fallback : nullptr;
    }
    KeepLoaded(Cached);
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: the bots' pawn class is %s"), *NameOf(Cached));
    return Cached;
}

// A number from the weapon's stats row (FFortBaseWeaponStats / FFortRangedWeaponStats), by its property's name.
static bool ReadStat(UFortWeaponItemDefinition* Definition, const wchar_t* Name, float& OutValue)
{
    const FDataTableRowHandle& StatHandle = Definition->WeaponStatHandle;
    UDataTable* Table = StatHandle.DataTable;
    uint8_t* Row = Table ? Table->FindRowUnchecked(StatHandle.RowName) : nullptr;
    UScriptStruct* RowStruct = Row ? static_cast<UScriptStruct*>(Table->RowStruct) : nullptr;
    UProperty* Property = RowStruct ? RowStruct->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    if (!Property || Property->ElementSize != 4)
    {
        return false;
    }
    const uint8_t* Value = Row + Property->GetOffset_ForInternal();
    const bool bInt = Property->GetClass()->HasAnyCastFlag(CASTCLASS_UIntProperty);
    OutValue = bInt ? static_cast<float>(*reinterpret_cast<const int32_t*>(Value)) : *reinterpret_cast<const float*>(Value);
    return true;
}

// A one-byte value (an enum) of the weapon's stats row, or -1.
static int32_t ReadByteStat(UFortWeaponItemDefinition* Definition, const wchar_t* Name)
{
    const FDataTableRowHandle& StatHandle = Definition->WeaponStatHandle;
    UDataTable* Table = StatHandle.DataTable;
    uint8_t* Row = Table ? Table->FindRowUnchecked(StatHandle.RowName) : nullptr;
    UScriptStruct* RowStruct = Row ? static_cast<UScriptStruct*>(Table->RowStruct) : nullptr;
    UProperty* Property = RowStruct ? RowStruct->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    return Property && Property->ElementSize == 1 ? static_cast<int32_t>(Row[Property->GetOffset_ForInternal()]) : -1;
}

// EFortWeaponReloadType::ReloadIndividualBullets.
static constexpr int32_t ReloadIndividualBullets = 1;

static ECoreAthenaBotWeaponType WeaponTypeOf(UFortWeaponItemDefinition* Definition, int32_t Pellets)
{
    const FString Name = Definition ? Definition->GetName() : FString();
    const auto Has = [&Name](const wchar_t* Part) { return Name.Contains(Part, ESearchCase::CaseSensitive); };
    if (Has(L"Shotgun") || Pellets > 1)
    {
        return ECoreAthenaBotWeaponType::Shotgun;
    }
    if (Has(L"Sniper"))
    {
        return ECoreAthenaBotWeaponType::Sniper;
    }
    if (Has(L"Assault"))
    {
        return ECoreAthenaBotWeaponType::AssaultRifle;
    }
    if (Has(L"Pistol_AutoHeavy") || Has(L"Pistol_Scavenger") || Has(L"SMG"))
    {
        return ECoreAthenaBotWeaponType::SMG;
    }
    if (Has(L"Pistol"))
    {
        return ECoreAthenaBotWeaponType::Pistol;
    }
    if (Has(L"Launcher"))
    {
        return ECoreAthenaBotWeaponType::Launcher;
    }
    return ECoreAthenaBotWeaponType::Other;
}

// Whether a bot fights with this weapon. Phoebe only fights with what has a weapon type: 11.00's slot scoring takes
// EFortWeaponType from the definition's Weapon.Ranged.* / Weapon.Melee.* tags (FortAthenaAIBotController.cpp
// WeaponTypeOf, the build's own lookup at 11.11 0x1DF4490), and 21.40's
// UFortAthenaAIBotInventoryDigestedSkillSet::GetWeaponEffectiveness keys its range curves by those tags. A traversal or
// utility item has none (the Grappler, WID_Hook_Gun_VR_Ore_T03: Item.Consumable.HookGun, Weapon.Meta.MiscWrapped), so it
// is never a bot's weapon. The game's own kill feed (AFortPlayerStateAthena::ToDeathCause) reads the same tags from
// Season 1 on (Core's bots' kill feed reads them on every build); a definition without tags keeps Core's old behaviour.
static bool IsFightingWeapon(const UFortWeaponItemDefinition* Definition)
{
    if (!Definition)
    {
        return false;
    }
    const FGameplayTagContainer& Tags = Definition->GameplayTags;
    if (Tags.GameplayTags.Num() == 0)
    {
        return true;
    }
    for (const FGameplayTag& Tag : Tags.GameplayTags)
    {
        const FString TagName = Tag.TagName.ToString();
        if (TagName.StartsWith(L"Weapon.Ranged") || TagName.StartsWith(L"Weapon.Melee"))
        {
            return true;
        }
    }
    return false;
}

static const wchar_t* WeaponTypeName(ECoreAthenaBotWeaponType Type)
{
    switch (Type)
    {
    case ECoreAthenaBotWeaponType::Pistol: return L"pistol";
    case ECoreAthenaBotWeaponType::SMG: return L"SMG";
    case ECoreAthenaBotWeaponType::AssaultRifle: return L"assault rifle";
    case ECoreAthenaBotWeaponType::Shotgun: return L"shotgun";
    case ECoreAthenaBotWeaponType::Sniper: return L"sniper";
    case ECoreAthenaBotWeaponType::Launcher: return L"launcher";
    default: return L"gun";
    }
}

// How much a bot wants a kind of gun in its inventory at all (it carries one of each kind).
static float TypePriority(ECoreAthenaBotWeaponType Type)
{
    switch (Type)
    {
    case ECoreAthenaBotWeaponType::AssaultRifle:
    case ECoreAthenaBotWeaponType::Shotgun: return 5.0f;
    case ECoreAthenaBotWeaponType::SMG: return 4.0f;
    case ECoreAthenaBotWeaponType::Sniper: return 3.0f;
    case ECoreAthenaBotWeaponType::Pistol: return 2.0f;
    default: return 1.0f;
    }
}

static float DamagePerSecond(const FCoreAthenaBotWeapon& Weapon)
{
    return Weapon.Damage * static_cast<float>(Weapon.Pellets) * FMath::Max(Weapon.FiringRate, 0.1f);
}

// EFortRarity's Battle Royale names (Handmade, Ordinary, Sturdy, Quality, Fine: common to legendary).
static const wchar_t* RarityName(uint8_t Rarity)
{
    static const wchar_t* const Names[] = { L"common", L"uncommon", L"rare", L"epic", L"legendary", L"mythic" };
    return Rarity < 6 ? Names[Rarity] : L"exotic";
}

// Whether Found is better than Held, a gun of the same kind (the community list: bots swap for higher rarity): a
// rarer one unless it is clearly weaker, else one of the same rarity with a tenth more damage a second.
static bool IsBetterWeapon(const FCoreAthenaBotWeapon& Found, const FCoreAthenaBotWeapon& Held)
{
    if (Found.Rarity != Held.Rarity)
    {
        return Found.Rarity > Held.Rarity && DamagePerSecond(Found) > DamagePerSecond(Held) * 0.85f;
    }
    return DamagePerSecond(Found) > DamagePerSecond(Held) * 1.1f;
}

static const wchar_t* GoalName(ECoreAthenaBotGoal Goal)
{
    switch (Goal)
    {
    case ECoreAthenaBotGoal::Loot: return L"loot";
    case ECoreAthenaBotGoal::Search: return L"search";
    case ECoreAthenaBotGoal::Storm: return L"storm";
    case ECoreAthenaBotGoal::Regroup: return L"regroup";
    case ECoreAthenaBotGoal::Harvest: return L"harvest";
    case ECoreAthenaBotGoal::Hunt: return L"hunt";
    case ECoreAthenaBotGoal::TravelToPOI: return L"travel";
    case ECoreAthenaBotGoal::Wander: return L"wander";
    default: return L"idle";
    }
}

namespace
{
    // The bots' shots this match and how many hit, by the kind of gun and the range band (under 10 m, under 35 m,
    // farther), logged every 100 shots, so the aim's tuning can be checked against a player's hit rate.
    struct FBotShotStats
    {
        int32_t Shots[7][3] = {};
        int32_t Hits[7][3] = {};
        int32_t Total = 0;
    };
}

static FBotShotStats ShotStats;

static void RecordShot(ECoreAthenaBotWeaponType Type, float Distance, bool bHit)
{
    const size_t Kind = static_cast<size_t>(Type);
    const size_t Band = Distance < 1000.0f ? 0 : Distance < 3500.0f ? 1 : 2;
    ++ShotStats.Shots[Kind][Band];
    ShotStats.Hits[Kind][Band] += bHit ? 1 : 0;
    if (++ShotStats.Total % 100 != 0)
    {
        return;
    }
    FString Rates;
    static const wchar_t* const BandNames[] = { L"close", L"mid", L"far" };
    for (size_t KindIndex = 0; KindIndex < 7; ++KindIndex)
    {
        for (size_t BandIndex = 0; BandIndex < 3; ++BandIndex)
        {
            if (const int32_t Shots = ShotStats.Shots[KindIndex][BandIndex]; Shots > 0)
            {
                Rates += FString::Printf(L"%s%s %s %.0f%% (%d/%d)", Rates.IsEmpty() ? L"" : L", ", WeaponTypeName(static_cast<ECoreAthenaBotWeaponType>(KindIndex)), BandNames[BandIndex],
                    100.0f * static_cast<float>(ShotStats.Hits[KindIndex][BandIndex]) / static_cast<float>(Shots), ShotStats.Hits[KindIndex][BandIndex], Shots);
            }
        }
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: hit rates after %d shots: %s"), ShotStats.Total, *Rates);
}

// Battle Royale's epic rarity (EFortRarity::Quality): a bot with guns below it still searches chests for better ones.
static constexpr uint8_t EpicRarity = 3;

// How often a bot takes on another bot it sees and that isn't after it: the admin panel's "Bot vs bot fight chance"
// (30% by default), rolled again every 30 s per pair; doubled once the last few bots are left, so a match still ends.
static constexpr int32_t LateGameBotCount = 10;
static constexpr float BotEngageRollPeriod = 30.0f;
// With a teammate down, every enemy within this distance is taken on before the revive (CoreV2 #373, Core's 🟡: 50 m).
// Epic has no counterpart: 11.40's revive skill set (AI_skill_phoebe_bot_revive) has only
// ThresholdDistanceToSwitchReviveTarget and ReviveDelay, and Epic's bots don't roll whether to fight another bot, so every threat they perceive is fought before the revive.
static constexpr float ReviveEngageRange = 5000.0f;
// A bot helps against an enemy a squadmate marks within this distance (Core's: Epic's marks reach the whole squad, whose
// bots stay together).
static constexpr float MarkedEnemyHelpRange = 8000.0f;

// Giving a knocked (DBNO) enemy time before thirsting it (CoreV2 #233), so a teammate can revive: the base hold-off
// after the knock; the longer hold-off while a squadmate is right there (a revive could be underway); how close a
// standing squadmate counts as "right there"; and how far one can be and still be treated as a possible reviver
// (beyond this, or with none, the downed enemy is fair game). The downed enemy stays deprioritised behind standing
// ones the whole time, so the hold-off only matters when nothing else is worth shooting.
static constexpr float ThirstGrace = 8.0f;
static constexpr float ThirstReviveGrace = 20.0f;
static constexpr float ThirstReviveRange = 1500.0f;
static constexpr float ThirstNoReviverRange = 8000.0f;
// A curve table row at InXY (DataTableFunctionLibrary::EvaluateCurveTableRow), or Default when the table or row is missing.
static float CurveTableValue(UObject* Table, const wchar_t* Row, float Default, float InXY = 0.0f)
{
    static UFunction* Evaluate = FindObject<UFunction>(nullptr, L"/Script/Engine.DataTableFunctionLibrary:EvaluateCurveTableRow");
    static UClass* LibraryClass = FindObject<UClass>(nullptr, L"/Script/Engine.DataTableFunctionLibrary");
    UObject* Library = LibraryClass ? LibraryClass->GetDefaultObject() : nullptr;
    Reflection::FParams Params(Evaluate, true);
    if (!Table || !Library || !Params.Set(L"CurveTable", Table) || !Params.Set(L"RowName", FName(Row)) || !Params.Set(L"InXY", InXY) || !Params.Call(Library)
        || Params.Take<uint8_t>(L"OutResult") != 0)
    {
        return Default;
    }
    return Params.Take<float>(L"OutXY");
}

static float CurveTableValue(const wchar_t* TablePath, const wchar_t* Row, float Default, float InXY = 0.0f)
{
    return CurveTableValue(TablePath ? KeepLoaded(LoadObject<UObject>(nullptr, TablePath)) : nullptr, Row, Default, InXY);
}

// A Phoebe_SkillSets row at the bot's skill (FCoreAIBotSkills::SkillLevel, the curve's x), read from the build's table
// where it ships one; elsewhere 11.40's row (CL-11039906), its keys at x 0, 800, 1100, 1250, 1400, 1800, 2200, 2400
// and 3000, linear between them and constant past the ends as the table's RCIM_Linear rows are.
static float PhoebeSkillSetValue(const wchar_t* Row, float SkillLevel, const float (&Keys1140)[9])
{
    static const float KeyTimes[9] = { 0.0f, 800.0f, 1100.0f, 1250.0f, 1400.0f, 1800.0f, 2200.0f, 2400.0f, 3000.0f };
    float Fallback = Keys1140[8];
    for (int32_t Index = 1; Index < 9; ++Index)
    {
        if (SkillLevel <= KeyTimes[Index])
        {
            const float Alpha = FMath::Clamp((SkillLevel - KeyTimes[Index - 1]) / (KeyTimes[Index] - KeyTimes[Index - 1]), 0.0f, 1.0f);
            Fallback = FMath::Lerp(Keys1140[Index - 1], Keys1140[Index], Alpha);
            break;
        }
    }
    // Looked up once: builds without Phoebe's assets don't try to load it for every row of every bot.
    static UObject* const SkillSets = KeepLoaded(LoadObject<UObject>(nullptr, L"/Game/Athena/AI/Phoebe/PhoebeSkillSets/Phoebe_SkillSets.Phoebe_SkillSets"));
    return CurveTableValue(SkillSets, Row, Fallback, SkillLevel);
}

// AI_skill_phoebe_bot_healing's HealthItems and ShieldItems (UFortAthenaAIBotHealingSkillSet, TArray<FFortBotHealingItems>:
// UseItemResourceThreshold, ItemTags), read from 12.30's asset (CL-12624643); their Phoebe_SkillSets rows are flat at
// every skill and the same in 11.40 (CL-11039906) and 12.30. Constants because the backport bots run on builds without
// Phoebe's assets; PhoebeSkillSetValue still reads the build's own rows where it ships them.
struct FCoreAthenaBotHealingItems
{
    const wchar_t* ThresholdRow;
    float Threshold1140[9];
    const wchar_t* ItemTags[6];
};

static const FCoreAthenaBotHealingItems PhoebeHealthItems[3] = {
    { L"Phoebe.Skill.HealingItems.UseItemResourceThreshold1", { 40.0f, 40.0f, 40.0f, 40.0f, 40.0f, 40.0f, 40.0f, 40.0f, 40.0f },
        { L"Item.Consumable.MedKit", L"Item.Consumable.Bandage", L"Item.Consumable.ChugJug", L"phoebe.items.consumable.SmallFryFish", L"phoebe.items.consumable.FlopperFish", L"phoebe.items.consumable.SlurpFish" } },
    { L"Phoebe.Skill.HealingItems.UseItemResourceThreshold2", { 70.0f, 70.0f, 70.0f, 70.0f, 70.0f, 70.0f, 70.0f, 70.0f, 70.0f },
        { L"Item.Consumable.Bandage", L"phoebe.items.consumable.FlopperFish", L"phoebe.items.consumable.SlurpFish" } },
    { L"Phoebe.Skill.HealingItems.UseItemResourceThreshold3", { 85.0f, 85.0f, 85.0f, 85.0f, 85.0f, 85.0f, 85.0f, 85.0f, 85.0f },
        { L"Item.Consumable.MedKit", L"phoebe.items.consumable.SlurpFish" } },
};

static const FCoreAthenaBotHealingItems PhoebeShieldItems[2] = {
    { L"Phoebe.Skill.ShieldItems.UseItemResourceThreshold1", { 40.0f, 40.0f, 40.0f, 40.0f, 40.0f, 40.0f, 40.0f, 40.0f, 40.0f },
        { L"Item.Consumable.SmallShieldPotion", L"Item.Consumable.ShieldPotion", L"Item.Consumable.ChugJug", L"phoebe.items.consumable.SlurpFish" } },
    { L"Phoebe.Skill.ShieldItems.UseItemResourceThreshold2", { 80.0f, 80.0f, 80.0f, 80.0f, 80.0f, 80.0f, 80.0f, 80.0f, 80.0f },
        { L"Item.Consumable.ShieldPotion", L"phoebe.items.consumable.SlurpFish" } },
};

// Bit N set when entry N of Entries lists one of the definition's own GameplayTags.
template <int32_t Count>
static uint8_t HealingItemsEntriesOf(const UFortItemDefinition* Definition, const FCoreAthenaBotHealingItems (&Entries)[Count])
{
    uint8_t Mask = 0;
    for (const FGameplayTag& Tag : Definition->GameplayTags.GameplayTags)
    {
        const FString TagName = Tag.TagName.ToString();
        for (int32_t Entry = 0; Entry < Count; ++Entry)
        {
            for (const wchar_t* ItemTag : Entries[Entry].ItemTags)
            {
                if (ItemTag && TagName.Equals(ItemTag, ESearchCase::IgnoreCase))
                {
                    Mask |= 1 << Entry;
                }
            }
        }
    }
    return Mask;
}

// The highest threshold among the entries Mask names: the item is used while the resource is under it.
template <int32_t Count>
static float HealingItemsUseThreshold(uint8_t Mask, const float (&Thresholds)[Count])
{
    float Threshold = 0.0f;
    for (int32_t Entry = 0; Entry < Count; ++Entry)
    {
        if (Mask & (1 << Entry))
        {
            Threshold = FMath::Max(Threshold, Thresholds[Entry]);
        }
    }
    return Threshold;
}

// 21.40's UFortAthenaAIBotPerceptionSkillSet terms Core's perception uses, as AI_skill_phoebe_bot_perception points
// them at Phoebe_SkillSets' Phoebe.Skill.Perception rows, and its AlertLevelConfigs' sight configs (the rows
// AlertLevel.Unaware.* and AlertLevel.AlertedAndUp.*; BP_PhoebePlayerController's own AISenseConfig_Sight has the
// AlertedAndUp values, 40000 / 45000 / 45). Core's guesses before: 40-90 m sight by level, no reaction, no lose-sight
// delay, no alert levels, and the remembered enemy kept within the sight range.
static FCoreAthenaBotPerceptionSkills PerceptionSkillsAt(float SkillLevel)
{
    FCoreAthenaBotPerceptionSkills Perception;
    Perception.SightReactionTime = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.SightReactionTime", SkillLevel, { 0.25f, 0.25f, 0.2f, 0.15f, 0.1f, 0.1f, 0.1f, 0.1f, 0.01f });
    Perception.SightRandomDeviation = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.SightRandomDeviation", SkillLevel, { 0.1f, 0.1f, 0.1f, 0.05f, 0.05f, 0.05f, 0.05f, 0.05f, 0.0f });
    Perception.LoseSightTime = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.LoseSightTime", SkillLevel, { 0.8f, 0.8f, 0.8f, 0.8f, 1.0f, 1.2f, 1.2f, 1.2f, 3.0f });
    Perception.LoseSightRandomDeviation = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.LoseSightRandomDeviation", SkillLevel, { 0.2f, 0.2f, 0.2f, 0.2f, 0.2f, 0.2f, 0.2f, 0.2f, 0.2f });
    Perception.ThreatLKPForgetTime = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.ThreatLKPForgetTime", SkillLevel, { 16.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f, 20.0f });
    Perception.ThreatLKPForgetTimeDeviation = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.ThreatLKPForgetTimeDeviation", SkillLevel, { 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 0.0f });
    Perception.ThreatLKPForgetDistance = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.ThreatLKPForgetDistance", SkillLevel,
        { 12000.0f, 12000.0f, 12000.0f, 12000.0f, 12000.0f, 12000.0f, 12000.0f, 12000.0f, 15000.0f });
    Perception.ThreatLKPForgetDistanceDeviation = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.ThreatLKPForgetDistanceDeviation", SkillLevel,
        { 2000.0f, 2000.0f, 2000.0f, 2000.0f, 2000.0f, 2000.0f, 2000.0f, 2000.0f, 0.0f });
    Perception.ThreatAlertedForgetTime = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.ThreatAlertedForgetTime", SkillLevel, { 2.5f, 2.5f, 2.5f, 2.5f, 2.5f, 2.5f, 2.5f, 2.5f, 2.5f });
    Perception.ThreatAlertedForgetTimeDeviation = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.ThreatAlertedForgetTimeDeviation", SkillLevel, { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f });
    // The hearing's rows and the marks': fallback keys are 12.60's (CL-13315662).
    Perception.EnemyMarkedReactionTime = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.EnemyMarkedReactionTime", SkillLevel, { 3.0f, 2.5f, 2.5f, 2.0f, 1.0f, 1.0f, 1.0f, 0.6f, 0.1f });
    Perception.EnemyMarkedReactionDeviation = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.EnemyMarkedReactionDeviation", SkillLevel, { 0.2f, 0.2f, 0.2f, 0.2f, 0.2f, 0.2f, 0.2f, 0.2f, 0.0f });
    Perception.ChanceToHelpOnMarkedEnemy = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.ChanceToHelpOnMarkedEnemy", SkillLevel, { 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.75f, 1.0f, 1.0f, 1.0f });
    Perception.EnemyMarkingDelay = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.Marking.EnemyMarkingDelay", SkillLevel, { 10.0f, 8.0f, 8.0f, 6.0f, 5.0f, 5.0f, 4.0f, 3.0f, 1.0f });
    Perception.EnemyMarkingDelayDeviation = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.Marking.EnemyMarkingDelayDeviation", SkillLevel, { 3.0f, 3.0f, 3.0f, 3.0f, 2.0f, 2.0f, 2.0f, 1.0f, 0.0f });
    Perception.AdditionalMarkedEnemyLKPForgetTime = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.Marking.AdditionalMarkedEnemyLKPForgetTime", SkillLevel, { 5.0f, 5.0f, 5.0f, 5.0f, 5.0f, 5.0f, 5.0f, 5.0f, 5.0f });
    Perception.AdditionalMarkedEnemyLKPForgetDistance = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.Marking.AdditionalMarkedEnemyLKPForgetDistance", SkillLevel,
        { 5000.0f, 5000.0f, 5000.0f, 5000.0f, 5000.0f, 5000.0f, 5000.0f, 5000.0f, 5000.0f });
    Perception.HearingReactionTime = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.HearingReactionTime", SkillLevel, { 0.1f, 0.1f, 0.1f, 0.1f, 0.05f, 0.05f, 0.05f, 0.05f, 0.01f });
    Perception.HearingRandomDeviation = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.HearingRandomDeviation", SkillLevel, { 0.05f, 0.05f, 0.05f, 0.05f, 0.05f, 0.05f, 0.05f, 0.05f, 0.0f });
    Perception.MaxHearingLocationError = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.MaxHearingLocationError", SkillLevel, { 1200.0f, 1000.0f, 800.0f, 800.0f, 600.0f, 400.0f, 400.0f, 400.0f, 400.0f });
    Perception.WeaponFiringLoudness = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.WeaponFiringLoudness", SkillLevel, { 100.0f, 100.0f, 100.0f, 100.0f, 100.0f, 100.0f, 100.0f, 100.0f, 100.0f });
    Perception.WeaponFiringLoudnessIgnoreTime = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.WeaponFiringLoudnessIgnoreTime", SkillLevel, { 0.4f, 0.4f, 0.4f, 0.4f, 0.4f, 0.4f, 0.4f, 0.4f, 0.4f });
    Perception.ExplosionLoudness = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.ExplosionLoudness", SkillLevel, { 300.0f, 300.0f, 300.0f, 300.0f, 300.0f, 300.0f, 300.0f, 300.0f, 300.0f });
    Perception.DefaultLoudness = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.DefaultLoudness", SkillLevel, { 20.0f, 20.0f, 20.0f, 20.0f, 20.0f, 20.0f, 20.0f, 20.0f, 20.0f });
    Perception.AlertedAccumulatedLoudnessLimit = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.AlertedAccumulatedLoudnessLimit", SkillLevel, { 250.0f, 250.0f, 250.0f, 250.0f, 250.0f, 250.0f, 250.0f, 250.0f, 250.0f });
    Perception.LKPAccumulatedLoudnessLimit = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.LKPAccumulatedLoudnessLimit", SkillLevel, { 300.0f, 300.0f, 300.0f, 300.0f, 300.0f, 300.0f, 300.0f, 300.0f, 300.0f });
    Perception.UnawareSightRadius = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.AlertLevel.Unaware.SightRadius", SkillLevel,
        { 11000.0f, 11000.0f, 12500.0f, 15000.0f, 18000.0f, 40000.0f, 40000.0f, 40000.0f, 40000.0f });
    Perception.UnawareLoseSightRadius = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.AlertLevel.Unaware.LoseSightRadius", SkillLevel,
        { 15000.0f, 15000.0f, 15000.0f, 20000.0f, 23000.0f, 45000.0f, 45000.0f, 45000.0f, 45000.0f });
    Perception.UnawarePeripheralVisionHalfAngle = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.AlertLevel.Unaware.PeripheralVisionHalfAngle", SkillLevel,
        { 45.0f, 45.0f, 45.0f, 45.0f, 45.0f, 45.0f, 45.0f, 45.0f, 45.0f });
    Perception.AlertedSightRadius = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.AlertLevel.AlertedAndUp.SightRadius", SkillLevel,
        { 40000.0f, 40000.0f, 40000.0f, 40000.0f, 40000.0f, 40000.0f, 40000.0f, 40000.0f, 40000.0f });
    Perception.AlertedLoseSightRadius = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.AlertLevel.AlertedAndUp.LoseSightRadius", SkillLevel,
        { 45000.0f, 45000.0f, 45000.0f, 45000.0f, 45000.0f, 45000.0f, 45000.0f, 45000.0f, 45000.0f });
    Perception.AlertedPeripheralVisionHalfAngle = PhoebeSkillSetValue(L"Phoebe.Skill.Perception.AlertLevel.AlertedAndUp.PeripheralVisionHalfAngle", SkillLevel,
        { 45.0f, 45.0f, 45.0f, 45.0f, 45.0f, 45.0f, 45.0f, 45.0f, 45.0f });
    return Perception;
}

// 11.40's AI_skill_phoebe_bot_aiming terms on Phoebe_SkillSets' Phoebe.Skill.Aiming rows, and the TrackingOffsetModifiers
// bracket (Phoebe_AimingAccuracy) the bot's skill falls in, as UFortAthenaAIBotAimingDigestedSkillSet::Digest keeps them.
static FCoreAthenaBotAimingSkills AimingSkillsAt(float SkillLevel)
{
    FCoreAthenaBotAimingSkills Aiming;
    Aiming.TrackingReactionTime = PhoebeSkillSetValue(L"Phoebe.Skill.Aiming.TrackingReactionTime", SkillLevel, { 0.65f, 0.55f, 0.45f, 0.4f, 0.35f, 0.25f, 0.1f, 0.1f, 0.01f });
    Aiming.TrackingInterpTime = PhoebeSkillSetValue(L"Phoebe.Skill.Aiming.TrackingInterpTime", SkillLevel, { 0.25f, 0.25f, 0.25f, 0.25f, 0.2f, 0.15f, 0.1f, 0.1f, 0.01f });
    Aiming.MaxTrackingPredictionError = PhoebeSkillSetValue(L"Phoebe.Skill.Aiming.MaxTrackingPredictionError", SkillLevel, { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f });
    Aiming.MaxTrackingOffsetErrorMultiplier = PhoebeSkillSetValue(L"Phoebe.Skill.Aiming.MaxTrackingOffsetErrorMultiplier", SkillLevel, { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f });
    Aiming.AdjustedTrackingOffsetErrorMultiplierAgainstAIs = PhoebeSkillSetValue(L"Phoebe.Skill.Aiming.AdjustedTrackingOffsetAgainstAI", SkillLevel,
        { 0.75f, 0.75f, 0.75f, 0.75f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f });
    Aiming.TrackingErrorUpdateInterval = PhoebeSkillSetValue(L"Phoebe.Skill.Aiming.TrackingErrorUpdateInterval", SkillLevel, { 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f });
    Aiming.TargetAcquisitionRate = PhoebeSkillSetValue(L"Phoebe.Skill.Aiming.TargetAcquisitionRate", SkillLevel, { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f });
    Aiming.HeardSoundLookatDelay = PhoebeSkillSetValue(L"Phoebe.Skill.Aiming.HeardSound.LookatDelay", SkillLevel, { 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f });
    Aiming.HeardSoundLookatDuration = PhoebeSkillSetValue(L"Phoebe.Skill.Aiming.HeardSound.LookatDuration", SkillLevel, { 0.75f, 0.75f, 0.75f, 0.75f, 0.75f, 0.75f, 0.75f, 0.75f, 0.75f });
    Aiming.HeardSoundLookatDurationDeviation = PhoebeSkillSetValue(L"Phoebe.Skill.Aiming.HeardSound.LookatDurationDeviation", SkillLevel, { 0.3f, 0.3f, 0.3f, 0.3f, 0.3f, 0.3f, 0.3f, 0.3f, 0.3f });
    Aiming.TargetingUpdateInterval = PhoebeSkillSetValue(L"Phoebe.Skill.Aiming.TargetingUpdateInterval", SkillLevel, { 0.6f, 0.6f, 0.6f, 0.6f, 0.5f, 0.4f, 0.4f, 0.4f, 0.02f });
    Aiming.TargetingUpdateIntervalMaxDeviation = PhoebeSkillSetValue(L"Phoebe.Skill.Aiming.TargetingUpdateIntervalMaxDeviation", SkillLevel,
        { 0.4f, 0.4f, 0.4f, 0.35f, 0.3f, 0.2f, 0.2f, 0.2f, 0.01f });
    // 12.60's keys.
    Aiming.ThrowableChanceToAimAtTargetFeet = PhoebeSkillSetValue(L"Phoebe.Skill.Aiming.ChanceToAimAtTargetFeet.Throwable", SkillLevel, { 0.0f, 0.25f, 0.35f, 0.45f, 0.75f, 1.0f, 1.0f, 1.0f, 1.0f });

    // FTrackingOffsetModifierInfo brackets: MinSkill/MaxSkill, CombatStartDuration, TargetLowHealthThreshold and the
    // Default, CombatStart and TargetLowHealthThreshold curves' weights at x 0, 10, ... 90 (11.40, CL-11039906).
    struct FBracket1140
    {
        float MinSkill;
        float MaxSkill;
        float CombatStartDuration;
        float TargetLowHealthThreshold;
        float Weights[3][10];
    };
    static const FBracket1140 Brackets1140[6] = {
        { 1.0f, 999.0f, 8.0f, 0.6f, { { 2, 3, 3, 3, 8, 12, 14, 15, 18, 22 }, { 0, 0, 0, 0, 0, 6, 22, 28, 22, 22 }, { 2, 2, 2, 2, 6, 8, 15, 16, 25, 22 } } },
        { 1000.0f, 1249.0f, 6.0f, 0.6f, { { 3, 3, 4, 4, 8, 16, 20, 18, 14, 10 }, { 0, 0, 0, 0, 0, 6, 22, 28, 22, 22 }, { 2, 3, 3, 4, 6, 8, 14, 24, 20, 16 } } },
        { 1250.0f, 1399.0f, 5.0f, 0.4f, { { 4, 6, 6, 6, 7, 9, 16, 20, 14, 12 }, { 0, 0, 0, 0, 0, 6, 22, 28, 22, 22 }, { 2, 3, 3, 4, 6, 8, 16, 22, 20, 16 } } },
        { 1400.0f, 1799.0f, 4.0f, 0.35f, { { 5, 7, 8, 8, 9, 11, 16, 16, 10, 10 }, { 0, 0, 0, 0, 0, 6, 22, 28, 22, 22 }, { 3, 4, 4, 4, 6, 8, 12, 23, 20, 16 } } },
        { 1800.0f, 2199.0f, 2.0f, 0.25f, { { 10, 12, 12, 14, 12, 12, 10, 8, 6, 4 }, { 3, 4, 4, 4, 6, 8, 12, 16, 20, 23 }, { 5, 7, 8, 8, 9, 11, 12, 12, 14, 14 } } },
        { 2200.0f, 9999.0f, 0.5f, 0.15f, { { 20, 24, 20, 16, 8, 6, 4, 2, 0, 0 }, { 14, 18, 18, 14, 12, 10, 8, 6, 0, 0 }, { 10, 12, 12, 14, 12, 12, 10, 8, 6, 4 } } },
    };
    static UObject* const AimingAccuracy = KeepLoaded(LoadObject<UObject>(nullptr, L"/Game/Athena/AI/Phoebe/PhoebeSkillSets/Phoebe_AimingAccuracy.Phoebe_AimingAccuracy"));
    static const wchar_t* const CurveNames[3] = { L"DefaultCurve", L"CombatStartCurve", L"TargetLowHealthThresholdCurve" };
    for (int32_t Index = 0; Index < 6; ++Index)
    {
        const FBracket1140& Fallback = Brackets1140[Index];
        const FString Bracket = FString::Printf(L"Phoebe.AimingAccuracy.TrackingOffsetModifier.Bracket.SkillLevel%d.", Index + 1);
        const float MinSkill = CurveTableValue(AimingAccuracy, *(Bracket + L"MinElo"), Fallback.MinSkill);
        const float MaxSkill = CurveTableValue(AimingAccuracy, *(Bracket + L"MaxElo"), Fallback.MaxSkill);
        if (SkillLevel < MinSkill || SkillLevel > MaxSkill)
        {
            continue;
        }
        const FString Modifier = FString::Printf(L"Phoebe.AimingAccuracy.TrackingOffsetModifier.SkillLevel%d.", Index + 1);
        Aiming.CombatStartDuration = CurveTableValue(AimingAccuracy, *(Modifier + L"CombatStartDuration"), Fallback.CombatStartDuration);
        Aiming.TargetLowHealthThreshold = CurveTableValue(AimingAccuracy, *(Modifier + L"TargetLowHealthThreshold"), Fallback.TargetLowHealthThreshold);
        for (int32_t Curve = 0; Curve < 3; ++Curve)
        {
            int32_t Total = 0;
            for (int32_t Bucket = 0; Bucket < 10; ++Bucket)
            {
                Total += FMath::Max(static_cast<int32_t>(CurveTableValue(AimingAccuracy, *(Modifier + CurveNames[Curve]), Fallback.Weights[Curve][Bucket], Bucket * 10.0f)), 0);
                Aiming.TrackingOffsetModifiers[Curve][Bucket] = Total;
            }
        }
        break;
    }
    // The build's own tables (10.40 ships its Phoebe's) can make the same level aim far better or worse than 11.40's keys.
    static float LoggedSkillLevel = -1.0f;
    if (SkillLevel != LoggedSkillLevel)
    {
        LoggedSkillLevel = SkillLevel;
        FString Weights;
        for (int32_t Curve = 0; Curve < 3; ++Curve)
        {
            Weights += Curve == 0 ? L"" : L" /";
            for (int32_t Bucket = 0; Bucket < 10; ++Bucket)
            {
                Weights += FString::Printf(L" %d", Aiming.TrackingOffsetModifiers[Curve][Bucket] - (Bucket > 0 ? Aiming.TrackingOffsetModifiers[Curve][Bucket - 1] : 0));
            }
        }
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: aim at skill %.0f (accuracy from %s): reacts in %.2f s, offset x%.2f (x%.2f against bots) every %.2f s, combat start %.1f s, low health %.2f, weights%s"), SkillLevel,
            AimingAccuracy ? L"the build's table" : L"11.40's keys", Aiming.TrackingReactionTime, Aiming.MaxTrackingOffsetErrorMultiplier, Aiming.AdjustedTrackingOffsetErrorMultiplierAgainstAIs,
            Aiming.TrackingErrorUpdateInterval, Aiming.CombatStartDuration, Aiming.TargetLowHealthThreshold, *Weights);
    }
    // A skill in no bracket (Core's level 1 is skill 0, below the first bracket's 1) keeps no weights: its modifier is
    // drawn evenly from -1 to 1, as Epic's GetTrackingOffsetModifierInternal does without data.
    return Aiming;
}

// 11.40's UFortAthenaAIBotRangeAttackDigestedSkillSet::Digest: AI_skill_phoebe_bot_rangeAttack's RangedWeaponSkills
// (11.31 GetRandomFiringTimeDelay 0x7FF6B9F55D20, GetRandomTriggerHoldDuration 0x7FF6B9F55EB0, the category lookup
// 0x7FF6B9F55FD0, IDB base 0x7FF6B8AC0000) at the bot's skill, one entry per ECoreAthenaBotRangedWeaponCategory. The
// rows are the ones the skill set points each category at (11.40 and 11.50 alike); where the build has no
// Phoebe_SkillSets they are 11.40's keys. A category without a hold has TriggerHoldDuration 0 (a press is one shot).
static void RangedWeaponSkillsAt(float SkillLevel, FCoreAthenaBotRangedWeaponSkill (&Skills)[static_cast<int32_t>(ECoreAthenaBotRangedWeaponCategory::Count)])
{
    struct FRow
    {
        const wchar_t* Name;
        float Keys1140[9];
    };
    struct FCategoryRows
    {
        FRow DelayBetweenShots;
        FRow DelayDeviationTimeBetweenShots;
        FRow TriggerHoldDuration;
        FRow TriggerHoldDeviationTime;
        FRow DelayBeforeFirstShot;
        FRow ShotDelayAfterTargeting;
    };
    static const FRow NoHold = { nullptr, { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f } };
    static const FRow FirstShot = { nullptr, { 1.6f, 1.6f, 1.4f, 1.2f, 1.0f, 0.75f, 0.5f, 0.4f, 0.3f } };
    static const FRow Default = { L"DelayBetweenShots.Default", { 1.0f, 0.85f, 0.75f, 0.6f, 0.3f, 0.2f, 0.15f, 0.15f, 0.1f } };
    static const FRow DefaultDeviation = { L"DelayDeviationBetweenShots.Default", { 0.5f, 0.5f, 0.5f, 0.4f, 0.15f, 0.15f, 0.1f, 0.1f, 0.1f } };
    static const FRow Pistol = { L"DelayBetweenShots.Pistol", { 1.0f, 0.85f, 0.75f, 0.6f, 0.45f, 0.2f, 0.1f, 0.1f, 0.1f } };
    static const FRow PistolDeviation = { L"DelayDeviationBetweenShots.Pistol", { 0.5f, 0.5f, 0.5f, 0.4f, 0.15f, 0.15f, 0.05f, 0.05f, 0.0f } };
    static const FRow Shotgun = { L"DelayBetweenShots.Shotgun", { 2.5f, 2.25f, 1.5f, 1.4f, 1.25f, 0.6f, 0.2f, 0.2f, 0.2f } };
    static const FRow ShotgunDeviation = { L"DelayDeviationBetweenShots.Shotgun", { 0.75f, 0.5f, 0.75f, 0.55f, 0.45f, 0.2f, 0.15f, 0.15f, 0.0f } };
    static const FRow ShotgunHold = { L"TriggerHoldDuration.FullAutoShotgun", { 0.5f, 0.65f, 0.8f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f, 2.25f } };
    static const FRow ShotgunHoldDeviation = { L"TriggerHoldDeviationTime.FullAutoShotgun", { 0.25f, 0.15f, 0.25f, 0.25f, 0.5f, 0.75f, 0.75f, 0.75f, 0.0f } };
    static const FRow SMG = { L"DelayBetweenShots.SMG", { 4.0f, 3.0f, 2.5f, 2.25f, 1.0f, 0.3f, 0.15f, 0.15f, 0.1f } };
    static const FRow SMGDeviation = { L"DelayDeviationBetweenShots.SMG", { 1.0f, 0.5f, 0.75f, 0.5f, 0.25f, 0.15f, 0.1f, 0.1f, 0.0f } };
    static const FRow SMGHold = { L"TriggerHoldDuration.SMG", { 0.5f, 0.65f, 0.8f, 1.0f, 1.25f, 2.5f, 3.0f, 3.0f, 3.0f } };
    static const FRow SMGHoldDeviation = { L"TriggerHoldDeviationTime.SMG", { 0.25f, 0.15f, 0.25f, 0.25f, 0.5f, 1.0f, 1.0f, 1.0f, 0.0f } };
    static const FRow Rifle = { L"DelayBetweenShots.Rifles", { 2.5f, 2.25f, 1.75f, 1.6f, 1.25f, 0.5f, 0.2f, 0.2f, 0.182f } };
    static const FRow RifleDeviation = { L"DelayDeviationBetweenShots.Rifles", { 0.75f, 0.75f, 0.75f, 0.6f, 0.45f, 0.2f, 0.15f, 0.15f, 0.0f } };
    static const FRow RifleHold = { L"TriggerHoldDuration.FullAutoRifle", { 0.5f, 0.6f, 0.8f, 1.0f, 1.5f, 3.0f, 3.0f, 3.0f, 5.5f } };
    static const FRow RifleHoldDeviation = { L"TriggerHoldDeviationTime.FullAutoRifle", { 0.25f, 0.25f, 0.25f, 0.25f, 0.75f, 1.0f, 1.0f, 1.0f, 1.0f } };
    static const FRow Sniper = { L"DelayBetweenShots.Sniper.SingleShot", { 6.0f, 5.0f, 5.0f, 5.0f, 4.5f, 4.5f, 4.5f, 4.0f, 4.0f } };
    static const FRow SniperDeviation = { L"DelayDeviationBetweenShots.Sniper", { 0.25f, 0.25f, 0.25f, 0.25f, 0.25f, 0.2f, 0.1f, 0.1f, 0.0f } };
    static const FRow SniperFirstShot = { L"DelayBeforeFirstShot.Sniper", { 4.0f, 3.0f, 3.0f, 2.5f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f } };
    static const FRow SniperAfterTargeting = { L"ShotDelayAfterTargeting.Sniper", { 4.0f, 3.0f, 3.0f, 2.5f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f } };
    static const FRow Minigun = { L"DelayBetweenShots.Minigun", { 4.0f, 3.25f, 2.25f, 2.25f, 0.75f, 0.3f, 0.15f, 0.15f, 0.15f } };
    static const FRow MinigunDeviation = { L"DelayDeviationBetweenShots.Minigun", { 1.0f, 0.75f, 0.75f, 0.5f, 0.25f, 0.15f, 0.1f, 0.1f, 0.1f } };
    static const FRow MinigunHold = { L"TriggerHoldDuration.Minigun", { 5.0f, 5.0f, 5.0f, 5.0f, 5.0f, 5.0f, 5.0f, 5.0f, 5.0f } };
    static const FRow MinigunHoldDeviation = { L"TriggerHoldDeviationTime.Minigun", { 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f } };
    static const FRow Grenade = { L"DelayBetweenShots.GrenadeLauncher", { 5.0f, 5.0f, 4.0f, 3.5f, 3.0f, 3.0f, 2.0f, 2.0f, 2.0f } };
    static const FRow GrenadeDeviation = { L"DelayDeviationBetweenShots.GrenadeLauncher", { 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 1.0f, 1.0f, 1.0f } };
    // 12.60's keys.
    static const FRow Throwable = { L"DelayBetweenShots.Throwable", { 4.5f, 4.0f, 3.0f, 2.5f, 2.0f, 2.0f, 1.0f, 1.0f, 1.0f } };
    static const FRow ThrowableDeviation = { L"DelayDeviationBetweenShots.Throwable", { 2.0f, 2.0f, 1.5f, 1.5f, 1.0f, 1.0f, 0.5f, 0.5f, 0.5f } };
    static const FRow ThrowableHold = { L"TriggerHoldDuration.Throwable", { 0.5f, 0.5f, 0.5f, 0.5f, 0.4f, 0.35f, 0.3f, 0.3f, 0.3f } };
    static const FRow ThrowableHoldDeviation = { L"TriggerHoldDeviationTime.Throwable", { 0.25f, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f, 0.15f, 0.15f, 0.15f } };
    // The first-shot and after-targeting rows of every category but the sniper's have the same keys (1.6 to 0.3 s,
    // and 0); their names are the category's own.
    const auto Named = [](const FRow& Keys, const wchar_t* Name) { return FRow{ Name, { Keys.Keys1140[0], Keys.Keys1140[1], Keys.Keys1140[2], Keys.Keys1140[3], Keys.Keys1140[4],
        Keys.Keys1140[5], Keys.Keys1140[6], Keys.Keys1140[7], Keys.Keys1140[8] } }; };
    const FCategoryRows Categories[static_cast<int32_t>(ECoreAthenaBotRangedWeaponCategory::Count)] = {
        { Default, DefaultDeviation, NoHold, NoHold, Named(FirstShot, L"DelayBeforeFirstShot.Default"), Named(NoHold, L"ShotDelayAfterTargeting.Default") },
        { Pistol, PistolDeviation, NoHold, NoHold, Named(FirstShot, L"DelayBeforeFirstShot.Pistol"), Named(NoHold, L"ShotDelayAfterTargeting.Pistol") },
        { Shotgun, ShotgunDeviation, NoHold, NoHold, Named(FirstShot, L"DelayBeforeFirstShot.Shotgun"), Named(NoHold, L"ShotDelayAfterTargeting.Shotgun") },
        { Shotgun, ShotgunDeviation, ShotgunHold, ShotgunHoldDeviation, Named(FirstShot, L"DelayBeforeFirstShot.Shotgun"), Named(NoHold, L"ShotDelayAfterTargeting.Shotgun") },
        { SMG, SMGDeviation, NoHold, NoHold, Named(FirstShot, L"DelayBeforeFirstShot.SMG"), Named(NoHold, L"ShotDelayAfterTargeting.SMG") },
        { SMG, SMGDeviation, SMGHold, SMGHoldDeviation, Named(FirstShot, L"DelayBeforeFirstShot.SMG"), Named(NoHold, L"ShotDelayAfterTargeting.SMG") },
        { Rifle, RifleDeviation, NoHold, NoHold, Named(FirstShot, L"DelayBeforeFirstShot.Rifles"), Named(NoHold, L"ShotDelayAfterTargeting.Rifle") },
        { Rifle, RifleDeviation, RifleHold, RifleHoldDeviation, Named(FirstShot, L"DelayBeforeFirstShot.FullAutoRifle"), Named(NoHold, L"ShotDelayAfterTargeting.FullAutoRifle") },
        { Sniper, SniperDeviation, NoHold, NoHold, SniperFirstShot, SniperAfterTargeting },
        { Minigun, MinigunDeviation, MinigunHold, MinigunHoldDeviation, Named(FirstShot, L"DelayBeforeFirstShot.Minigun"), Named(NoHold, L"ShotDelayAfterTargeting.Minigun") },
        { Grenade, GrenadeDeviation, NoHold, NoHold, Named(FirstShot, L"DelayBeforeFirstShot.GrenadeLauncher"), Named(NoHold, L"ShotDelayAfterTargeting.GrenadeLauncher") },
        { Throwable, ThrowableDeviation, ThrowableHold, ThrowableHoldDeviation, Named(FirstShot, L"DelayBeforeFirstShot.Throwable"), Named(NoHold, L"ShotDelayAfterTargeting.Throwable") },
    };
    const auto Value = [SkillLevel](const FRow& Row)
    {
        return Row.Name ? PhoebeSkillSetValue(*(FString(L"Phoebe.Skill.RangeAttack.") + Row.Name), SkillLevel, Row.Keys1140) : 0.0f;
    };
    for (int32_t Index = 0; Index < static_cast<int32_t>(ECoreAthenaBotRangedWeaponCategory::Count); ++Index)
    {
        const FCategoryRows& Rows = Categories[Index];
        FCoreAthenaBotRangedWeaponSkill& Skill = Skills[Index];
        Skill.DelayBetweenShots = Value(Rows.DelayBetweenShots);
        Skill.DelayDeviationTimeBetweenShots = Value(Rows.DelayDeviationTimeBetweenShots);
        Skill.TriggerHoldDuration = Value(Rows.TriggerHoldDuration);
        Skill.TriggerHoldDeviationTime = Value(Rows.TriggerHoldDeviationTime);
        Skill.DelayBeforeFirstShot = Value(Rows.DelayBeforeFirstShot);
        Skill.ShotDelayAfterTargeting = Value(Rows.ShotDelayAfterTargeting);
    }
}

// The range attack category 11.40's lookup finds for a weapon (0x7FF6B9F55FD0: the first category one of whose tags
// the definition has, then its first specialization whose tags it has). Builds before 11.00 have no phoebe.weapon tags
// on their weapons, so Core reads them off what it knows: the kind of gun, and the definition's TriggerType Automatic
// for the fullauto trait. A rocket launcher has no category of its own (Weapon.Ranged: Default); 3.x's SMGs are
// WID_Pistol_AutoHeavy / WID_Pistol_Scavenger, full-auto by their TriggerType.
static ECoreAthenaBotRangedWeaponCategory RangedSkillCategoryOf(UFortWeaponItemDefinition* Definition, ECoreAthenaBotWeaponType Type)
{
    const FString Name = Definition ? Definition->GetName() : FString();
    // EFortWeaponTriggerType::Automatic (UFortWeaponItemDefinition::TriggerType, reflected in every SDK from 3.0).
    static UClass* const WeaponClass = UFortWeaponItemDefinition::StaticClass();
    static UProperty* const TriggerTypeProperty = WeaponClass ? WeaponClass->FindPropertyByName(FName(L"TriggerType", FNAME_Find)) : nullptr;
    const bool bFullAuto = Definition && TriggerTypeProperty && TriggerTypeProperty->ElementSize == 1
        && reinterpret_cast<const uint8_t*>(Definition)[TriggerTypeProperty->GetOffset_ForInternal()] == 1;
    if (Name.Contains(L"Minigun", ESearchCase::CaseSensitive))
    {
        return ECoreAthenaBotRangedWeaponCategory::Minigun;
    }
    switch (Type)
    {
    case ECoreAthenaBotWeaponType::Pistol: return ECoreAthenaBotRangedWeaponCategory::Pistol;
    case ECoreAthenaBotWeaponType::Shotgun: return bFullAuto ? ECoreAthenaBotRangedWeaponCategory::FullAutoShotgun : ECoreAthenaBotRangedWeaponCategory::Shotgun;
    case ECoreAthenaBotWeaponType::SMG: return bFullAuto ? ECoreAthenaBotRangedWeaponCategory::FullAutoSMG : ECoreAthenaBotRangedWeaponCategory::SMG;
    case ECoreAthenaBotWeaponType::AssaultRifle: return bFullAuto ? ECoreAthenaBotRangedWeaponCategory::FullAutoRifle : ECoreAthenaBotRangedWeaponCategory::Rifle;
    case ECoreAthenaBotWeaponType::Sniper: return ECoreAthenaBotRangedWeaponCategory::Sniper;
    case ECoreAthenaBotWeaponType::Launcher:
        return Name.Contains(L"Grenade", ESearchCase::CaseSensitive) ? ECoreAthenaBotRangedWeaponCategory::GrenadeLauncher : ECoreAthenaBotRangedWeaponCategory::Default;
    default: return ECoreAthenaBotRangedWeaponCategory::Default;
    }
}

// FWeaponAccuracy::MaxTrackingOffsetError / TargetingMaxTrackingOffsetError of the weapon (WeaponTypeInformation's
// Phoebe.WeaponInfo rows, as AI_skill_phoebe_bot_aiming's WeaponAccuracies point at them), at the distance to the
// target. The rows' x runs 0-12000 and 100000, so it is read as the distance in cm (Epic's GetMaxWeaponTrackingOffsetError
// evaluates the digested curve; its x isn't visible in the 11.50 code, a best guess). The pickaxe takes the Melee rows.
static float MaxWeaponTrackingOffsetError(ECoreAthenaBotWeaponType Type, bool bPickaxe, bool bTargeting, float Distance)
{
    static const wchar_t* const Categories[7] = { L"Default", L"Pistol", L"SMG", L"Rifle", L"Shotgun", L"Sniper", L"RocketLauncher" };
    // 11.40's rows (CL-11039906) at x 0: the hip fire rows stay there to 4 m and grow 10 per 4 m; the targeting rows
    // drop 10 per 4 m to their best at 8-16 m, then grow 10 per 4 m; both to 120 m, then 5 more by 1 km.
    static const float HipFire1140[7] = { 150.0f, 130.0f, 185.0f, 150.0f, 190.0f, 200.0f, 200.0f };
    static const float Targeting1140[7] = { 180.0f, 160.0f, 205.0f, 170.0f, 210.0f, 220.0f, 220.0f };
    const int32_t Index = FMath::Clamp(static_cast<int32_t>(Type), 0, 6);
    const float X = FMath::Clamp(Distance, 0.0f, 100000.0f);
    const float Far = X > 12000.0f ? 5.0f * (X - 12000.0f) / 88000.0f : 0.0f;
    const float Near = FMath::Min(X, 12000.0f);
    float Fallback;
    if (bPickaxe)
    {
        Fallback = bTargeting ? 125.0f : 275.0f;
    }
    else if (bTargeting)
    {
        Fallback = Targeting1140[Index] + (Near <= 800.0f ? -10.0f * Near / 400.0f : Near <= 1600.0f ? -20.0f : -20.0f + 10.0f * (Near - 1600.0f) / 400.0f) + Far;
    }
    else
    {
        Fallback = HipFire1140[Index] + 10.0f * FMath::Max(Near - 400.0f, 0.0f) / 400.0f + Far;
    }
    static UObject* const WeaponTypeInformation = KeepLoaded(LoadObject<UObject>(nullptr, L"/Game/Athena/AI/Phoebe/Weapon/WeaponTypeInformation.WeaponTypeInformation"));
    const FString Row = FString::Printf(L"Phoebe.WeaponInfo.%s.%s.MaxTrackingOffsetError", bTargeting ? L"Targeting" : L"HipFire", bPickaxe ? L"Melee" : Categories[Index]);
    return CurveTableValue(WeaponTypeInformation, *Row, Fallback, X);
}

namespace
{
    // A curve as linear keys (time, value), flat past the first and last.
    struct FCurveKey
    {
        float Time;
        float Value;
    };
}

template <int32_t Num>
static float EvaluateLinearKeys(const FCurveKey (&Keys)[Num], float X)
{
    if (X <= Keys[0].Time)
    {
        return Keys[0].Value;
    }
    for (int32_t Index = 1; Index < Num; ++Index)
    {
        if (X <= Keys[Index].Time)
        {
            const float Alpha = (X - Keys[Index - 1].Time) / FMath::Max(Keys[Index].Time - Keys[Index - 1].Time, 1.0f);
            return FMath::Lerp(Keys[Index - 1].Value, Keys[Index].Value, Alpha);
        }
    }
    return Keys[Num - 1].Value;
}

// A WeaponTypeInformation row at a distance, read from the build's table where it ships one, else from 11.40's keys
// (Fallback). Every row of 11.40's table has the same keys (0 to 12000 every 400, and 100000, linear), so a row is read
// once at those keys and kept: the evaluation goes through ProcessEvent, too slow for every bot's every tick.
template <int32_t Num>
static float WeaponInfoValue(const FString& Row, const FCurveKey (&Fallback)[Num], float X)
{
    constexpr int32_t KeyCount = 32;
    const auto KeyTime = [](int32_t Index) { return Index < KeyCount - 1 ? 400.0f * static_cast<float>(Index) : 100000.0f; };
    static UObject* const WeaponTypeInformation = KeepLoaded(LoadObject<UObject>(nullptr, L"/Game/Athena/AI/Phoebe/Weapon/WeaponTypeInformation.WeaponTypeInformation"));
    static TMap<FString, TArray<float>> Rows;
    const TArray<float>* Values = Rows.Find(Row);
    if (!Values)
    {
        TArray<float> Read;
        for (int32_t Index = 0; Index < KeyCount; ++Index)
        {
            Read.Add(CurveTableValue(WeaponTypeInformation, *Row, EvaluateLinearKeys(Fallback, KeyTime(Index)), KeyTime(Index)));
        }
        Values = &Rows.Add(Row, Read);
    }
    if (X <= 0.0f)
    {
        return (*Values)[0];
    }
    for (int32_t Index = 1; Index < KeyCount; ++Index)
    {
        if (X <= KeyTime(Index))
        {
            return FMath::Lerp((*Values)[Index - 1], (*Values)[Index], (X - KeyTime(Index - 1)) / (KeyTime(Index) - KeyTime(Index - 1)));
        }
    }
    return (*Values)[KeyCount - 1];
}

// The WeaponTypeInformation category AI_skill_phoebe_bot_aiming's WeaponAccuracies give a weapon (by its phoebe.weapon
// tag, which builds before 11.00 don't have: read off Core's kind and range attack category). A rocket launcher is
// RocketLauncher; a gun of no known kind takes the phoebe.weapon.ranged entry, Default.
static const wchar_t* WeaponInfoCategoryOf(ECoreAthenaBotWeaponType Type, ECoreAthenaBotRangedWeaponCategory Category)
{
    switch (Category)
    {
    case ECoreAthenaBotRangedWeaponCategory::Minigun: return L"Minigun";
    case ECoreAthenaBotRangedWeaponCategory::GrenadeLauncher: return L"GrenadeLauncher";
    default: break;
    }
    switch (Type)
    {
    case ECoreAthenaBotWeaponType::Pistol: return L"Pistol";
    case ECoreAthenaBotWeaponType::SMG: return L"SMG";
    case ECoreAthenaBotWeaponType::AssaultRifle: return L"Rifle";
    case ECoreAthenaBotWeaponType::Shotgun: return L"Shotgun";
    case ECoreAthenaBotWeaponType::Sniper: return L"Sniper";
    case ECoreAthenaBotWeaponType::Launcher: return L"RocketLauncher";
    default: return L"Default";
    }
}

// AI_skill_phoebe_bot_inventory's EquipWeaponInfo (11.40): pistol, shotgun and SMG on the ShortRange row; rifle, rocket
// and grenade launchers, bow, minigun and LMG on MidRange; sniper on LongRange (the with-threat and no-threat curves
// are the same row for every gun). A gun of no known kind matches no entry.
static const wchar_t* EffectiveDistanceRowOf(ECoreAthenaBotWeaponType Type, ECoreAthenaBotRangedWeaponCategory Category)
{
    if (Category == ECoreAthenaBotRangedWeaponCategory::Minigun || Category == ECoreAthenaBotRangedWeaponCategory::GrenadeLauncher)
    {
        return L"MidRange";
    }
    switch (Type)
    {
    case ECoreAthenaBotWeaponType::Pistol:
    case ECoreAthenaBotWeaponType::SMG:
    case ECoreAthenaBotWeaponType::Shotgun: return L"ShortRange";
    case ECoreAthenaBotWeaponType::AssaultRifle:
    case ECoreAthenaBotWeaponType::Launcher: return L"MidRange";
    case ECoreAthenaBotWeaponType::Sniper: return L"LongRange";
    default: return nullptr;
    }
}

// 11.40's WeaponTypeInformation rows the weapon choice and the aim down sights read, as fallback keys (CL-11039906).
static float EffectiveDistanceValue(const wchar_t* RowName, float Distance)
{
    static const FCurveKey ShortRange[] = { { 0.0f, 50.0f }, { 400.0f, 100.0f }, { 2800.0f, 100.0f }, { 3200.0f, 2.0f }, { 3600.0f, 2.0f }, { 4000.0f, 1.0f } };
    static const FCurveKey MidRange[] = { { 0.0f, 3.0f }, { 400.0f, 2.0f }, { 2800.0f, 2.0f }, { 3200.0f, 100.0f }, { 4800.0f, 100.0f }, { 5200.0f, 2.0f } };
    static const FCurveKey LongRange[] = { { 0.0f, 2.0f }, { 400.0f, 1.0f }, { 3600.0f, 1.0f }, { 4000.0f, 2.0f }, { 4800.0f, 2.0f }, { 5200.0f, 100.0f } };
    const FString Row = FString(L"Phoebe.WeaponInfo.EffectiveDistance.Default.") + RowName;
    if (wcscmp(RowName, L"ShortRange") == 0)
    {
        return WeaponInfoValue(Row, ShortRange, Distance);
    }
    return wcscmp(RowName, L"LongRange") == 0 ? WeaponInfoValue(Row, LongRange, Distance) : WeaponInfoValue(Row, MidRange, Distance);
}

static float TargetingActivationProbability(const wchar_t* Category, float Distance)
{
    static const FCurveKey Default[] = { { 0.0f, 0.0f }, { 400.0f, 0.1f }, { 800.0f, 0.2f }, { 1200.0f, 0.35f }, { 1600.0f, 0.55f }, { 2000.0f, 0.75f }, { 2400.0f, 1.0f } };
    static const FCurveKey Shotgun[] = { { 0.0f, 0.0f }, { 400.0f, 0.05f }, { 800.0f, 0.4f }, { 1200.0f, 0.6f }, { 1600.0f, 0.8f }, { 2000.0f, 1.0f } };
    static const FCurveKey Rifle[] = { { 0.0f, 0.0f }, { 400.0f, 0.1f }, { 800.0f, 0.25f }, { 1200.0f, 0.55f }, { 1600.0f, 0.85f }, { 2000.0f, 1.0f } };
    static const FCurveKey SMG[] = { { 0.0f, 0.0f }, { 400.0f, 0.1f }, { 800.0f, 0.45f }, { 1200.0f, 1.0f } };
    static const FCurveKey Sniper[] = { { 0.0f, 0.0f }, { 400.0f, 0.0f }, { 800.0f, 0.4f }, { 1200.0f, 0.8f }, { 1600.0f, 1.0f } };
    static const FCurveKey Heavy[] = { { 0.0f, 0.0f }, { 400.0f, 0.0f }, { 800.0f, 0.1f }, { 1200.0f, 0.35f }, { 1600.0f, 0.55f }, { 2000.0f, 0.75f }, { 2400.0f, 1.0f } };
    const FString Row = FString::Printf(L"Phoebe.WeaponInfo.Targeting.%s.ActivationProbability", Category);
    const auto Is = [Category](const wchar_t* Name) { return wcscmp(Category, Name) == 0; };
    if (Is(L"Shotgun"))
    {
        return WeaponInfoValue(Row, Shotgun, Distance);
    }
    if (Is(L"Rifle"))
    {
        return WeaponInfoValue(Row, Rifle, Distance);
    }
    if (Is(L"SMG"))
    {
        return WeaponInfoValue(Row, SMG, Distance);
    }
    if (Is(L"Sniper"))
    {
        return WeaponInfoValue(Row, Sniper, Distance);
    }
    if (Is(L"GrenadeLauncher") || Is(L"RocketLauncher") || Is(L"Minigun"))
    {
        return WeaponInfoValue(Row, Heavy, Distance);
    }
    return WeaponInfoValue(Row, Default, Distance);
}

// FiringRestrictedToTargetingActive at the distance (11.40: only the sniper's, from 16 m): the weapon fires only while
// aiming down sights (11.31 0x7FF6B9F238A8).
static bool FiringRestrictedToTargetingActive(const wchar_t* Category, float Distance)
{
    static const FCurveKey Sniper[] = { { 0.0f, 0.0f }, { 1200.0f, 0.0f }, { 1600.0f, 1.0f } };
    static const FCurveKey Never[] = { { 0.0f, 0.0f } };
    const FString Row = FString::Printf(L"Phoebe.WeaponInfo.Targeting.%s.FiringRestrictedToTargetingActive", Category);
    return (wcscmp(Category, L"Sniper") == 0 ? WeaponInfoValue(Row, Sniper, Distance) : WeaponInfoValue(Row, Never, Distance)) > 0.0f;
}

// The FDigestedWeaponAccuracy ranges (11.31 0x7FF6B9F1DA60): IdealAttackRange and TargetingIdealAttackRange at x 0, and
// MaxAttackRange = max(MaxAttackRangeFactor, 1) * the larger of the two. Fallbacks are 11.40's rows.
static void ReadWeaponAttackRanges(FCoreAthenaBotWeapon& Weapon)
{
    struct FRanges1140
    {
        const wchar_t* Category;
        float Ideal;
        float TargetingIdeal;
        float MaxAttackRangeFactor;
    };
    static const FRanges1140 Ranges1140[] = {
        { L"Default", 2500.0f, 4000.0f, 2.0f },
        { L"Pistol", 800.0f, 2400.0f, 1.8f },
        { L"Shotgun", 800.0f, 1250.0f, 1.8f },
        { L"Rifle", 2500.0f, 5000.0f, 3.0f },
        { L"SMG", 1000.0f, 2000.0f, 1.6f },
        { L"Sniper", 10000.0f, 10000.0f, 2.25f },
        { L"GrenadeLauncher", 3000.0f, 5000.0f, 1.5f },
        { L"RocketLauncher", 3000.0f, 5000.0f, 1.5f },
        { L"Minigun", 3000.0f, 5000.0f, 1.5f },
    };
    const FRanges1140* Fallback = &Ranges1140[0];
    for (const FRanges1140& Ranges : Ranges1140)
    {
        if (wcscmp(Ranges.Category, Weapon.WeaponInfoCategory) == 0)
        {
            Fallback = &Ranges;
        }
    }
    static UObject* const WeaponTypeInformation = KeepLoaded(LoadObject<UObject>(nullptr, L"/Game/Athena/AI/Phoebe/Weapon/WeaponTypeInformation.WeaponTypeInformation"));
    const auto Value = [&Weapon](const wchar_t* Format, float Default)
    {
        return CurveTableValue(WeaponTypeInformation, *FString::Printf(Format, Weapon.WeaponInfoCategory), Default);
    };
    Weapon.IdealAttackRange = Value(L"Phoebe.WeaponInfo.HipFire.%s.IdealAttackRange", Fallback->Ideal);
    Weapon.TargetingIdealAttackRange = Value(L"Phoebe.WeaponInfo.Targeting.%s.IdealAttackRange", Fallback->TargetingIdeal);
    Weapon.MaxAttackRange = FMath::Max(Value(L"Phoebe.WeaponInfo.%s.MaxAttackRangeFactor", Fallback->MaxAttackRangeFactor), 1.0f)
        * FMath::Max(Weapon.IdealAttackRange, Weapon.TargetingIdealAttackRange);
}

// A skill set's value give or take its deviation (Epic's FScalableFloat pairs), never below 0.
static float RollWithDeviation(float Value, float Deviation)
{
    return FMath::Max(Value + (FMath::FRand() * 2.0f - 1.0f) * Deviation, 0.0f);
}
// Closer than this an enemy is noticed whichever way the bot looks (Core's 🟡: 3 m, footsteps right behind it; Epic's
// bots hear them through the hearing sense: HandleNoise).
static constexpr float SightAutoSuccessRange = 300.0f;
// A hostile AI pawn (6.20-6.22's Cube Monsters) is fought within this distance, or from as far as the bot sees when it
// is the one hitting it (CoreV2 #446, Core's 🟡: 25 m, a fiend's dash). Sorted this much farther than a player or a
// bot, so one of those within the same distance stays the target.
static constexpr float MonsterThreatRange = 2500.0f;
// A bot heads for a player within this distance (Core's 🟡: 100 m), at most this many bots for one player. Epic has no
// counterpart: 11.40's Phoebe doesn't hunt players (its skill sets have no hunt or roam range; bots loot POIs and fight
// what they perceive).
static constexpr float HuntRange = 10000.0f;
static constexpr int32_t MaxHuntersPerPlayer = 3;

// A bot carries up to this many guns (a player's five quickbar slots, two kept for healing items).
static constexpr int32_t MaxWeapons = 3;
static constexpr int32_t MaxConsumableKinds = 2;

// A held count (ammo, healing items), added at 0 when new. The map stays in key order, the pointer order the bots'
// item choices and their death drop go through it in.
static int32_t& HeldCount(TMap<UFortItemDefinition*, int32_t>& Counts, UFortItemDefinition* Definition)
{
    if (int32_t* Count = Counts.Find(Definition))
    {
        return *Count;
    }
    Counts.Add(Definition, 0);
    Counts.KeySort([](const UFortItemDefinition* A, const UFortItemDefinition* B) { return A < B; });
    return *Counts.Find(Definition);
}

static int32_t FindHeldCount(const TMap<UFortItemDefinition*, int32_t>& Counts, UFortItemDefinition* Definition)
{
    const int32_t* Count = Counts.Find(Definition);
    return Count ? *Count : 0;
}

static void ReadWeaponStats(FCoreAthenaBotWeapon& Weapon)
{
    float Value = 0.0f;
    if (ReadStat(Weapon.WeaponDefinition, L"DmgPB", Value) && Value > 0.0f)
    {
        Weapon.Damage = Value;
    }
    if (ReadStat(Weapon.WeaponDefinition, L"BulletsPerCartridge", Value) && Value >= 1.0f)
    {
        Weapon.Pellets = static_cast<int32_t>(Value);
    }
    if (ReadStat(Weapon.WeaponDefinition, L"FiringRate", Value) && Value > 0.0f)
    {
        Weapon.FiringRate = Value;
    }
    if (ReadStat(Weapon.WeaponDefinition, L"ClipSize", Value) && Value >= 1.0f)
    {
        Weapon.ClipSize = static_cast<int32_t>(Value);
    }
    if (ReadStat(Weapon.WeaponDefinition, L"ReloadTime", Value) && Value > 0.0f)
    {
        Weapon.ReloadTime = Value;
    }
    Weapon.bReloadIndividualBullets = ReadByteStat(Weapon.WeaponDefinition, L"ReloadType") == ReloadIndividualBullets;
    Weapon.Type = WeaponTypeOf(Weapon.WeaponDefinition, Weapon.Pellets);
    Weapon.RangedSkillCategory = RangedSkillCategoryOf(Weapon.WeaponDefinition, Weapon.Type);
    // Epic's ranges for the weapon (11.40's Phoebe bots), not the stats row's MinPreferredRange/MaxPreferredRange/
    // MaxActualRange: those are 8.30's bots' (every sniper and scoped row has the same untuned 144/512/640 block).
    Weapon.WeaponInfoCategory = WeaponInfoCategoryOf(Weapon.Type, Weapon.RangedSkillCategory);
    Weapon.EffectiveDistanceRow = EffectiveDistanceRowOf(Weapon.Type, Weapon.RangedSkillCategory);
    ReadWeaponAttackRanges(Weapon);

    // The row's spread (FCoreAthenaBotWeaponSpread), CoreV2 #637: the bots' shots went straight down their aim.
    FCoreAthenaBotWeaponSpread& Spread = Weapon.Spread;
    static constexpr const wchar_t* HeatXNames[] = { L"HeatX1", L"HeatX2", L"HeatX3" };
    static constexpr const wchar_t* HeatYNames[] = { L"HeatY1", L"HeatY2", L"HeatY3" };
    static constexpr const wchar_t* CoolXNames[] = { L"CoolX1", L"CoolX2", L"CoolX3" };
    static constexpr const wchar_t* CoolYNames[] = { L"CoolY1", L"CoolY2", L"CoolY3" };
    bool bHasSpread = ReadStat(Weapon.WeaponDefinition, L"Spread", Spread.Spread) && ReadStat(Weapon.WeaponDefinition, L"SpreadDownsights", Spread.SpreadDownsights)
        && ReadStat(Weapon.WeaponDefinition, L"StandingStillSpreadMultiplier", Spread.StandingStillSpreadMultiplier)
        && ReadStat(Weapon.WeaponDefinition, L"MinSpeedForSpreadMultiplier", Spread.MinSpeedForSpreadMultiplier);
    for (int32_t Key = 0; bHasSpread && Key < 3; ++Key)
    {
        bHasSpread = ReadStat(Weapon.WeaponDefinition, HeatXNames[Key], Spread.HeatX[Key]) && ReadStat(Weapon.WeaponDefinition, HeatYNames[Key], Spread.HeatY[Key])
            && ReadStat(Weapon.WeaponDefinition, CoolXNames[Key], Spread.CoolX[Key]) && ReadStat(Weapon.WeaponDefinition, CoolYNames[Key], Spread.CoolY[Key]);
    }
    // Battle Royale's own multiplier, and the cooling's delay, where the row has them.
    if (!ReadStat(Weapon.WeaponDefinition, L"AthenaJumpingFallingSpreadMultiplier", Spread.AthenaJumpingFallingSpreadMultiplier))
    {
        Spread.AthenaJumpingFallingSpreadMultiplier = 1.0f;
    }
    if (!ReadStat(Weapon.WeaponDefinition, L"RecoilRecoveryDelay", Spread.RecoilRecoveryDelay))
    {
        Spread.RecoilRecoveryDelay = 0.0f;
    }
    Weapon.bHasSpread = bHasSpread;
}

// One of a stats row's three-key spread curves (an FRichCurve of linear keys, 1.9 0x946860): flat past its first and
// last key.
static float EvalSpreadCurve(const float (&KeyX)[3], const float (&KeyY)[3], float Time)
{
    int32_t Order[3] = { 0, 1, 2 };
    Algo::StableSort(Order, [&KeyX](int32_t A, int32_t B) { return KeyX[A] < KeyX[B]; });
    if (Time <= KeyX[Order[0]])
    {
        return KeyY[Order[0]];
    }
    for (int32_t Key = 1; Key < 3; ++Key)
    {
        const int32_t Previous = Order[Key - 1];
        const int32_t Next = Order[Key];
        if (Time <= KeyX[Next])
        {
            const float Span = KeyX[Next] - KeyX[Previous];
            return Span > 0.0f ? FMath::Lerp(KeyY[Previous], KeyY[Next], (Time - KeyX[Previous]) / Span) : KeyY[Next];
        }
    }
    return KeyY[Order[2]];
}

// The curve's first and last key's time: the range AFortWeaponRanged clamps the reticle spread to.
static void SpreadCurveRange(const float (&KeyX)[3], float& OutMin, float& OutMax)
{
    OutMin = FMath::Min(KeyX[0], FMath::Min(KeyX[1], KeyX[2]));
    OutMax = FMath::Max(KeyX[0], FMath::Max(KeyX[1], KeyX[2]));
}

// A number (an int or a float property) of an object, by its name, or Default.
static float NumberOf(const UObject* Object, const wchar_t* Name, float Default)
{
    UProperty* Property = Object ? Object->GetClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    if (!Property || Property->ElementSize != 4)
    {
        return Default;
    }
    const uint8_t* Value = reinterpret_cast<const uint8_t*>(Object) + Property->GetOffset_ForInternal();
    const FFieldClass* Type = Property->GetClass();
    return Type->HasAnyCastFlag(CASTCLASS_UIntProperty) ? static_cast<float>(*reinterpret_cast<const int32_t*>(Value)) : Type->HasAnyCastFlag(CASTCLASS_UFloatProperty) ? *reinterpret_cast<const float*>(Value) : Default;
}

// A bool of an object, by its name; false without it.
static bool BoolOf(const UObject* Object, const wchar_t* Name)
{
    UProperty* const Property = Object ? Object->GetClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    return Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UBoolProperty) && static_cast<UBoolProperty*>(Property)->GetPropertyValue_InContainer(Object);
}

// An FScalableFloat of an object (its curve table row's value), by its name, or Default.
static float ScalableFloatOf(const UObject* Object, const wchar_t* Name, float Default)
{
    UProperty* const Property = Object ? Object->GetClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    if (!Property || !FScalableFloat::StaticStruct() || !Property->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty)
        || static_cast<UScriptStruct*>(static_cast<UStructProperty*>(Property)->Struct) != FScalableFloat::StaticStruct())
    {
        return Default;
    }
    return Property->ContainerPtrToValuePtr<FScalableFloat>(Object)->GetValueAtLevel(0.0f);
}

// How long a player holds the interaction with a gameplay actor (its InteractionSpeed row), or Default.
static float InteractionTimeOf(const UObject* Object, float Default)
{
    UProperty* const Property = Object ? Object->GetClass()->FindPropertyByName(FName(L"InteractionSpeed", FNAME_Find)) : nullptr;
    if (!Property || !FCurveTableRowHandle::StaticStruct() || !Property->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty)
        || static_cast<UScriptStruct*>(static_cast<UStructProperty*>(Property)->Struct) != FCurveTableRowHandle::StaticStruct())
    {
        return Default;
    }
    float Time = 0.0f;
    return Property->ContainerPtrToValuePtr<FCurveTableRowHandle>(Object)->Eval(0.0f, &Time, TEXT("FCoreAthenaBotController::RebootTeammate")) && Time > 0.0f ? Time : Default;
}

// An object (a montage) of Object by its property's name, or of a struct property of it (Name.Inner), and a float
// beside it in that struct.
static UObject* ObjectOf(const UObject* Object, const wchar_t* Name, const wchar_t* Inner = nullptr, float* OutRate = nullptr, const wchar_t* RateName = nullptr)
{
    UProperty* Property = Object ? Object->GetClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    if (!Property)
    {
        return nullptr;
    }
    const uint8_t* Value = reinterpret_cast<const uint8_t*>(Object) + Property->GetOffset_ForInternal();
    if (Inner)
    {
        UScriptStruct* Struct = Property->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty) ? static_cast<UStructProperty*>(Property)->Struct : nullptr;
        UProperty* InnerProperty = Struct ? Struct->FindPropertyByName(FName(Inner, FNAME_Find)) : nullptr;
        UProperty* RateProperty = Struct && RateName ? Struct->FindPropertyByName(FName(RateName, FNAME_Find)) : nullptr;
        if (!InnerProperty)
        {
            return nullptr;
        }
        if (OutRate && RateProperty && RateProperty->ElementSize == 4)
        {
            *OutRate = *reinterpret_cast<const float*>(Value + RateProperty->GetOffset_ForInternal());
        }
        Value += InnerProperty->GetOffset_ForInternal();
    }
    return *reinterpret_cast<UObject* const*>(Value);
}

// How long a weapon just taken out stays unable to fire: AFortWeapon's equip (11.30 0x892AFD4B0) sets
// bIsEquippingWeapon and starts EquippingTimerHandle for what the pawn's PlayAnimMontage(EquipAnimation,
// EquipAnimRate) returns, and ACharacter::PlayAnimMontage takes Montage_Play's default MontageLength (11.30's
// callers all pass 0), so the timer is the montage's SequenceLength whatever the rate. 0.5 s, Core's old guess, for
// a weapon without an equip montage; past 5 s the montage isn't an equip (no Battle Royale weapon's is that long).
static float EquipTimeOf(AFortWeapon* Weapon)
{
    constexpr float DefaultEquipTime = 0.5f;
    UObject* Montage = ObjectOf(reinterpret_cast<UObject*>(Weapon), L"EquipAnimation");
    UAnimMontage* AnimMontage = Montage ? Cast<UAnimMontage>(Montage) : nullptr;
    const float Length = AnimMontage ? AnimMontage->GetMember_SequenceLength() : 0.0f;
    return Length > 0.0f && Length <= 5.0f ? Length : DefaultEquipTime;
}

// An individual-bullet reload of Shells shells: AFortWeapon's reload play rate (11.30 0x892AEEDC0) plays the
// ReloadAnimation's start, loop and end sections (0, 1, 2) with the loop once per bullet of a full magazine
// (GetBulletsPerClip) in ReloadTime, and the loop repeats only for the shells loaded. 0 when the montage hasn't
// the three sections.
static float IndividualReloadTimeOf(AFortWeapon* Weapon, float ReloadTime, int32_t ClipSize, int32_t Shells)
{
    UObject* Montage = ObjectOf(reinterpret_cast<UObject*>(Weapon), L"ReloadAnimation");
    UAnimMontage* AnimMontage = Montage ? Cast<UAnimMontage>(Montage) : nullptr;
    if (!AnimMontage || !AnimMontage->IsValidSectionIndex(2) || ClipSize <= 0)
    {
        return 0.0f;
    }
    const float Start = AnimMontage->GetSectionLength(0);
    const float Loop = AnimMontage->GetSectionLength(1);
    const float End = AnimMontage->GetSectionLength(2);
    const float FullMagazine = Start + Loop * static_cast<float>(ClipSize) + End;
    if (Start < 0.0f || Loop <= 0.0f || End < 0.0f || FullMagazine <= 0.0f)
    {
        return 0.0f;
    }
    return ReloadTime * (Start + Loop * static_cast<float>(Shells) + End) / FullMagazine;
}

static int32_t BulletsPerClip(AFortWeapon* Weapon)
{
    UFunction* Function = Weapon ? AFortWeapon::FindStaticFunction_GetBulletsPerClip() : nullptr;
    Reflection::FParams Params(Function, true);
    return Function && Params.Call(Weapon) ? Params.Take<int32_t>(L"ReturnValue") : 0;
}

// A player's abilities from the game data's GenericPlayerAbilitySet (GAS_DefaultPlayer), which their hero's abilities
// bring (UFortGlobals::ApplyHeroEffectsAndAbilities), that a bot needs too:
// - the boogie bomb's dance (GA_DanceGrenade_Stun): the grenade activates it by its tag
//   (Gameplay.Action.Player.DanceStunned, TryActivateAbilitiesByTag) on the pawns it hits;
// - Battle Royale's DBNO (GAB_AthenaDBNO, on Event.Damage.DiedAthena) and getting up (GAB_AthenaDBNORevive, on
//   Event.RevivedAthena): when a player's hit knocks a bot, the game downs it itself (AFortPlayerPawnAthena's DBNO
//   handling sets bIsDBNO) and sends the event, and without the ability the pawn sat at 0 health, with no DBNO
//   health and no bleed (#248);
// - a long interaction's animation (GA_DefaultPlayer_InteractSearch, the Search montage): the pawn's
//   StartItemInteractionAbility activates it by its tag (Gameplay.Action.Player.InteractSearch) as a teammate's
//   revive starts, and without it the reviving bot stood still (#393);
// - a rift's skydive (GA_Rift_Athena_Skydive and its _NoSound twin, 5.0+): BGA_RiftPortal_Athena takes the pawn up
//   and sends it Abilities.Generic.Rift.Trigger (SendGameplayEventToActor), which the ability triggers on. The
//   ability (ServerInitiated) holds the pawn a moment, then launches it with SetPendingSkydiveLaunch, and the
//   movement's pending launch begins the skydive (7.20 UFortMovementComp_Character 0x11D8BC0 -> AFortPlayerPawn::
//   BeginSkydiving 0x136F620), whose glider the game opens over the ground as it does after the bus. Without it the
//   rift's event found no ability and the bot fell from the rift's height with no skydive and no glider (#446).
// The others of the set (death, the other interactions) are Core's for a bot.
static const TArray<UClass*>& PlayerAbilityClasses()
{
    static TArray<UClass*> Found;
    static bool bSearched = false;
    if (bSearched)
    {
        return Found;
    }
    bSearched = true;
    UFortAssetManager& AssetManager = UFortAssetManager::Get();
    UFortGameData* GameData = AssetManager.GetGameData();
    UGameDataSTW* GameDataSTW = AssetManager.GetGameDataSTW();
    UGameDataBR* GameDataBR = AssetManager.GetGameDataBR();
    UFortAbilitySet* Set = GameDataSTW ? GameDataSTW->GenericPlayerAbilitySet.LoadSynchronous() : GameData ? GameData->GenericPlayerAbilitySet.LoadSynchronous() : nullptr;
    if (Set)
    {
        const TArray<UClass*>& Abilities = Set->GameplayAbilities;
        for (UClass* Ability : Abilities)
        {
            const FString Name = Ability ? Ability->GetName() : FString();
            if (Name.Contains(L"DanceGrenade_Stun", ESearchCase::CaseSensitive) || Name.Equals(L"GAB_AthenaDBNO_C") || Name.Equals(L"GAB_AthenaDBNORevive_C")
                || Name.Equals(L"GA_DefaultPlayer_InteractSearch_C") || Name.Equals(L"GA_Rift_Athena_Skydive_C") || Name.Equals(L"GA_Rift_Athena_Skydive_NoSound_C"))
            {
                Found.Add(KeepLoaded(Ability));
            }
        }
    }
    // 9.21: the pawn sends Event.SurfaceType.Changed from its floor hit (0x181BA40). Its lava damage
    // comes from GAB_SurfaceChange in GAS_AthenaPlayer. Check the generic set where the build has no Athena set.
    UFortAbilitySet* SurfaceSet = GameDataBR ? GameDataBR->PlayerAbilitySetBR.LoadSynchronous()
        : GameData && UFortGameData::HasAthenaPlayerAbilitySet() ? GameData->AthenaPlayerAbilitySet.LoadSynchronous() : nullptr;
    if (!SurfaceSet)
    {
        SurfaceSet = Set;
    }
    if (SurfaceSet)
    {
        const FName SurfaceChange(L"GAB_SurfaceChange_C", FNAME_Find);
        const TArray<UClass*>& Abilities = SurfaceSet->GameplayAbilities;
        for (UClass* Ability : Abilities)
        {
            if (Ability && Ability->GetFName() == SurfaceChange)
            {
                Found.Add(KeepLoaded(Ability));
                break;
            }
        }
    }
    // The DBNO abilities by their paths when the set hasn't them.
    for (const wchar_t* Path : { L"/Game/Abilities/NPC/Generic/GAB_AthenaDBNO.GAB_AthenaDBNO_C", L"/Game/Abilities/NPC/Generic/GAB_AthenaDBNORevive.GAB_AthenaDBNORevive_C" })
    {
        UClass* Ability = LoadObject<UClass>(nullptr, Path);
        if (Ability && Ability->IsChildOf(UGameplayAbility::StaticClass()) && !Found.Contains(Ability))
        {
            Found.Add(KeepLoaded(Ability));
        }
    }
    FString Names;
    for (UClass* Ability : Found)
    {
        if (!Names.IsEmpty())
        {
            Names += TEXT(", ");
        }
        Names += Ability->GetName();
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: a player's abilities the bots get: %s"), Names.IsEmpty() ? TEXT("none") : *Names);
    return Found;
}

// One of those, by a part of its name (DanceGrenade_Stun, GAB_AthenaDBNO_C).
static UClass* PlayerAbilityClass(const wchar_t* Name)
{
    for (UClass* Ability : PlayerAbilityClasses())
    {
        if (Ability->GetName().Contains(Name, ESearchCase::CaseSensitive))
        {
            return Ability;
        }
    }
    return nullptr;
}

static UClass* DanceStunAbilityClass()
{
    static UClass* Found = PlayerAbilityClass(L"DanceGrenade_Stun");
    return Found;
}

static void GiveAbility(UAbilitySystemComponent* AbilitySystem, UClass* AbilityClass)
{
    if (!AbilitySystem || !AbilityClass || AbilitySystem->FindAbilitySpecFromClass(AbilityClass))
    {
        return;
    }
    // A new handle from the engine's counter, as FGameplayAbilitySpec's constructor takes one. Without the counter
    // the bot goes without the ability rather than hold a handle the game may give out too.
    FGameplayAbilitySpecHandle NewHandle;
    NewHandle.GenerateNewHandle();
    if (!NewHandle.IsValid())
    {
        static bool bLogged = false;
        if (!bLogged)
        {
            bLogged = true;
            UE_LOG(LogAthenaBots, Error, TEXT("Battle Royale bots: FGameplayAbilitySpecHandle's counter wasn't found, so the bots go without a player's abilities (%s first)"), *NameOf(AbilityClass));
        }
        return;
    }
    UScriptStruct* SpecStruct = FGameplayAbilitySpec::StaticStruct();
    TArray<uint8_t> SpecStorage;
    SpecStorage.AddZeroed(SpecStruct->GetStructureSize());
    SpecStruct->InitializeStruct(SpecStorage.GetData());
    FGameplayAbilitySpec& Spec = *reinterpret_cast<FGameplayAbilitySpec*>(SpecStorage.GetData());
    Spec.Handle = NewHandle;
    Spec.Ability = static_cast<UGameplayAbility*>(AbilityClass->GetDefaultObject());
    Spec.Level = 1;
    Spec.InputID = INDEX_NONE;
    AbilitySystem->GiveAbility(Spec);
    SpecStruct->DestroyStruct(SpecStorage.GetData());
}

static void GivePlayerAbilities(UAbilitySystemComponent* AbilitySystem)
{
    for (UClass* AbilityClass : PlayerAbilityClasses())
    {
        GiveAbility(AbilitySystem, AbilityClass);
    }
}

// A shot's FHitResult from From to To (the hit's point; HitActor and HitComponent what it hit, or none for a shot
// that hit nothing, whose hit isn't blocking), written by the struct's own member names.
static void FillShotHit(UScriptStruct* HitStruct, uint8_t* Data, const FVector& From, const FVector& To, UObject* HitActor, UObject* HitComponent, bool bBlocking, const FName& BoneName = FName())
{
    FVector Normal = From - To;
    const float Length = Normal.Size();
    Normal = Length > 1.0f ? Normal * (1.0f / Length) : FVector(0.0f, 0.0f, 1.0f);
    const auto Member = [&](const wchar_t* Name) -> UProperty* { return HitStruct->FindPropertyByName(FName(Name, FNAME_Find)); };
    const auto SetVector = [&](const wchar_t* Name, const FVector& Value)
    {
        if (UProperty* Property = Member(Name))
        {
            *reinterpret_cast<FVector*>(Data + Property->GetOffset_ForInternal()) = Value;
        }
    };
    if (UBoolProperty* Blocking = static_cast<UBoolProperty*>(Member(L"bBlockingHit")))
    {
        Blocking->SetPropertyValue(Data + Blocking->GetOffset_ForInternal(), bBlocking);
    }
    SetVector(L"Location", To);
    SetVector(L"ImpactPoint", To);
    SetVector(L"Normal", Normal);
    SetVector(L"ImpactNormal", Normal);
    SetVector(L"TraceStart", From);
    SetVector(L"TraceEnd", To);
    if (UProperty* Distance = Member(L"Distance"))
    {
        *reinterpret_cast<float*>(Data + Distance->GetOffset_ForInternal()) = Length;
    }
    if (UProperty* Actor = Member(L"Actor"); Actor && HitActor)
    {
        *reinterpret_cast<FWeakObjectPtr*>(Data + Actor->GetOffset_ForInternal()) = HitActor;
    }
    if (UProperty* Component = Member(L"Component"); Component && HitComponent)
    {
        *reinterpret_cast<FWeakObjectPtr*>(Data + Component->GetOffset_ForInternal()) = HitComponent;
    }
    if (UProperty* Bone = Member(L"BoneName"); Bone && !BoneName.IsNone())
    {
        *reinterpret_cast<FName*>(Data + Bone->GetOffset_ForInternal()) = BoneName;
    }
}

// The hit in a damage effect's context, as a weapon ability's targeting adds it: a blocking FHitResult from the
// shooter to the target (UAbilitySystemBlueprintLibrary::EffectContextAddHitResult) and the context's origin
// (EffectContextSetOrigin). The victim's damage cue (AFortPawn::GameplayCue_Damage) gets its instigator and hit from
// the context; without them a player hit by a bot saw no hit direction (#233).
static bool AddShotHitToContext(void* ContextHandle, const FVector& From, const FVector& To, UObject* HitActor, bool bBlocking, UObject* HitComponent = nullptr, const FName& BoneName = FName())
{
    static UFunction* AddHitResult = FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary:EffectContextAddHitResult");
    static UFunction* SetOrigin = FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary:EffectContextSetOrigin");
    static UClass* Library = FindObject<UClass>(nullptr, L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary");
    UObject* LibraryDefault = Library ? Library->GetDefaultObject() : nullptr;
    UProperty* HitProperty = AddHitResult ? AddHitResult->FindPropertyByName(FName(L"HitResult", FNAME_Find)) : nullptr;
    if (!LibraryDefault || !HitProperty || !ContextHandle)
    {
        return false;
    }
    Reflection::FParams Hit(AddHitResult, true);
    bool bAdded = false;
    if (Hit.CopyStruct(L"EffectContext", ContextHandle))
    {
        FillShotHit(static_cast<UStructProperty*>(HitProperty)->Struct, static_cast<uint8_t*>(Hit.GetAddress(L"HitResult")), From, To, HitActor, HitComponent, bBlocking, BoneName);
        Hit.Set(L"bReset", true);
        bAdded = Hit.Call(LibraryDefault);
    }
    if (SetOrigin)
    {
        Reflection::FParams Origin(SetOrigin, true);
        if (Origin.CopyStruct(L"EffectContext", ContextHandle) && Origin.Set(L"Origin", From))
        {
            Origin.Call(LibraryDefault);
        }
    }
    return bAdded;
}

static void AddHitToContext(void* ContextHandle, UObject* TargetActor, const FVector& From)
{
    if (!TargetActor || !AddShotHitToContext(ContextHandle, From, LocationOf(reinterpret_cast<AActor*>(TargetActor)), TargetActor, true))
    {
        return;
    }
    static UClass* Library = FindObject<UClass>(nullptr, L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary");
    UObject* LibraryDefault = Library ? Library->GetDefaultObject() : nullptr;
    static int32_t Logged = 0;
    static UFunction* GetInstigator = FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary:EffectContextGetInstigatorActor");
    static UFunction* HasHitResult = FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary:EffectContextHasHitResult");
    if (Logged < 2 && GetInstigator && HasHitResult)
    {
        ++Logged;
        Reflection::FParams Instigator(GetInstigator, true);
        Reflection::FParams HasHit(HasHitResult, true);
        const bool bInstigator = Instigator.CopyStruct(L"EffectContext", ContextHandle) && Instigator.Call(LibraryDefault);
        const bool bHasHit = HasHit.CopyStruct(L"EffectContext", ContextHandle) && HasHit.Call(LibraryDefault) && HasHit.Take<bool>(L"ReturnValue");
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: a bot's hit carries instigator %s and %s hit result, from (%.0f, %.0f, %.0f)"), bInstigator ? *NameOf(reinterpret_cast<UObject*>(Instigator.Take<AActor*>(L"ReturnValue"))) : L"none",
            bHasHit ? L"a" : L"no", From.X, From.Y, From.Z);
    }
}

// Who killed the pawn: the last to hit it (AFortPawn::BindLastHitBy) if that is one of its damagers, else the newest of
// its damagers, through the weapon to its owner, as the death report names the
// killer (8.30's bots learn it from the pawn's death delegate, which Core can't bind). VictimState is the pawn's own
// player state where the pawn may have lost it: a dead pawn's is cleared (APawn::UnPossessed, as the death detaches
// the pawn from its controller), so its own controller's entry (the storm's damage names the victim's)
// would read as someone else's. Damagers holds one entry per causer in the order each first hit (1.10's add,
// 0x84F050, finds the causer's entry and adds to its damage), so an own entry that came after the knocker's stays
// last through the finishing hit: the bot was its own eliminator (CoreV2 #763, 1.10 50v50: "checked out early").
static AFortPlayerStateAthena* KillerOf(AFortPawn* Pawn, const AFortPlayerStateAthena* VictimState = nullptr)
{
    const UObject* const PawnState = reinterpret_cast<UObject*>(static_cast<APlayerState*>(Pawn->PlayerState));
    const auto IsVictim = [PawnState, VictimState](const AFortPlayerStateAthena* State)
    {
        return reinterpret_cast<const UObject*>(State) == PawnState || (VictimState && State == VictimState);
    };
    // The newest entry is the last to land a first hit: one who hit the pawn before that and finished it is further up.
    AController* const LastHitBy = reinterpret_cast<APawn*>(Pawn)->LastHitBy;
    const AFortPlayerStateAthena* const LastHitter = LastHitBy ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(LastHitBy->PlayerState))) : nullptr;
    AFortPlayerStateAthena* Newest = nullptr;
    bool bHasNewest = false;
    TStructArray<FDamagerInfo>& Damagers = Pawn->Damagers;
    for (int32_t Index = Damagers.Num() - 1; Index >= 0 && !(bHasNewest && (!LastHitter || Newest == LastHitter)); --Index)
    {
        AActor* Causer = Damagers[Index].DamageCauser;
        if (AController* CauserController = Causer ? Cast<AController>(reinterpret_cast<UObject*>(Causer)) : nullptr)
        {
            // Not its own controller (the storm's damage names the victim's).
            AFortPlayerStateAthena* State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(CauserController->PlayerState)));
            if (State && !IsVictim(State))
            {
                Newest = !bHasNewest || State == LastHitter ? State : Newest;
                bHasNewest = true;
            }
            continue;
        }
        AActor* Owner = Causer;
        for (int32_t Depth = 0; Owner && Depth < 3 && !Cast<APawn>(reinterpret_cast<UObject*>(Owner)); ++Depth)
        {
            Owner = Owner->GetOwner();
        }
        APawn* Killer = Owner ? Cast<APawn>(reinterpret_cast<UObject*>(Owner)) : nullptr;
        // A projectile that went off (a rocket) is destroyed soon after, and UWorld::DestroyActor takes its owner away;
        // it still names the pawn that fired it, its Instigator (the engine's "pawn responsible for damage caused by
        // this actor"), which UFortKismetLibrary::SpawnProjectile gives it (RequestedBy's, 1.11 0x63E6A0).
        if (!Killer && Causer)
        {
            Killer = static_cast<APawn*>(Causer->Instigator);
        }
        if (Killer && Killer != reinterpret_cast<APawn*>(Pawn))
        {
            AFortPlayerStateAthena* State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Killer->PlayerState)));
            if (!State || !IsVictim(State))
            {
                Newest = !bHasNewest || (State && State == LastHitter) ? State : Newest;
                bHasNewest = true;
            }
        }
    }
    return Newest;
}

// Whether Pawn's newest damager is Attacker (an AI pawn has no player state for KillerOf): the damage causer is the
// attacker, its controller, or something it owns.
static bool IsLastDamagedBy(AFortPawn* Pawn, const AFortPawn* Attacker)
{
    TStructArray<FDamagerInfo>& Damagers = Pawn->Damagers;
    AActor* Causer = Damagers.Num() > 0 ? static_cast<AActor*>(Damagers[Damagers.Num() - 1].DamageCauser) : nullptr;
    if (AController* CauserController = Causer ? Cast<AController>(reinterpret_cast<UObject*>(Causer)) : nullptr)
    {
        return reinterpret_cast<const UObject*>(CauserController->GetPawn()) == reinterpret_cast<const UObject*>(Attacker);
    }
    // A projectile's owner is gone once it went off; its Instigator stays (KillerOf).
    if (Causer && reinterpret_cast<const UObject*>(static_cast<APawn*>(Causer->Instigator)) == reinterpret_cast<const UObject*>(Attacker))
    {
        return true;
    }
    for (int32_t Depth = 0; Causer && Depth < 3; ++Depth)
    {
        if (reinterpret_cast<const UObject*>(Causer) == reinterpret_cast<const UObject*>(Attacker))
        {
            return true;
        }
        Causer = Causer->GetOwner();
    }
    return false;
}

FCoreAthenaBotController::FCoreAthenaBotController(FCoreAthenaBotManager* InManager, AAIController* InController, int32_t InBotIndex, uint8_t InTeam)
    : Manager(InManager)
    , Controller(InController)
    , BotIndex(InBotIndex)
    , Team(InTeam)
{
}

void FCoreAthenaBotController::ResetForNewMatch()
{
    HotDrop = FVector();
    bHasHotDrop = false;
    CueTags.Empty();
    ImpactCueTags.Empty();
    WeaponFireWorks.Empty();
    ShotStats = FBotShotStats();
}

AAIController* FCoreAthenaBotController::GetController() const
{
    return Controller.Get();
}

AFortPlayerPawnAthena* FCoreAthenaBotController::GetPawn() const
{
    return PlayerBotPawn.Get();
}

AFortPlayerStateAthena* FCoreAthenaBotController::GetPlayerState() const
{
    AAIController* AIController = Controller.Get();
    return AIController ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(AIController->PlayerState))) : nullptr;
}

bool FCoreAthenaBotController::MakeUniqueId(APlayerState* State, const FString& Id)
{
    return State && (State->UniqueId.IsValid() || AssignUniqueId(State, Id));
}

void FCoreAthenaBotController::AssignDisplayName(const FString& Name)
{
    // 21.40's AFortAthenaAIBotController::AssignDisplayName. The player state is the game's own: it's a bot
    // (APlayerState::bIsABot) on its team, and its name shows in the kill feed and above its head.
    BotName = Name;
    AFortPlayerStateAthena* State = GetPlayerState();
    if (!State)
    {
        return;
    }
    // The ids first, as AGameSession::RegisterPlayer gives a joining player's state its PlayerId (GetNextPlayerID) and
    // its UniqueId: a client files the name under the UniqueId, and lists a squadmate on its squad bar only with a
    // PlayerId (3.5.1's OnRep_SquadId, 0xA429D0: the bots on a player's team were missing there, CoreV2 #264).
    if (APlayerState::HasPlayerId() && State->PlayerId == 0
        && Finder::ResolveNextPlayerIDLive(reinterpret_cast<const uint8_t*>(&State->PlayerId) - reinterpret_cast<const uint8_t*>(State)))
    {
        State->PlayerId = (*Natives::AGameSession_NextPlayerID)++;
    }
    const bool bHasId = AssignUniqueId(State, FString::Printf(L"CoreBot%d%s", BotIndex, *Name));
    if (APlayerState::HasPlayerName())
    {
        State->PlayerName = Name;
    }
    if (APlayerState::HasPlayerNamePrivate())
    {
        // From 1.9 the game keeps the name obfuscated in PlayerNamePrivate (APlayerState::SetPlayerName) and
        // GetPlayerName (3.0 0x2259860, the player state's custom name) gives it back by shifting each character up by
        // ((Len % 4 * 3 % 8 + 1 + Index) * 3 % 8), so the stored name is shifted down by as much (a plain one comes back
        // garbled: phase 1's kill feed showed "Hlr|fv" for Clover). Checked against GetPlayerName, plain if that differs.
        State->PlayerNamePrivate = Name;
        if (!State->GetPlayerName().Equals(Name, ESearchCase::CaseSensitive))
        {
            FString Encoded = Name;
            const int32_t Length = Encoded.Len();
            for (int32_t Index = 0; Index < Length; ++Index)
            {
                Encoded[Index] = static_cast<wchar_t>(Encoded[Index] - (Length % 4 * 3 % 8 + 1 + Index) * 3 % 8);
            }
            State->PlayerNamePrivate = Encoded;
            if (!State->GetPlayerName().Equals(Name, ESearchCase::CaseSensitive))
            {
                UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: %s's name reads back as %s"), *Name, *State->GetPlayerName());
                State->PlayerNamePrivate = Name;
            }
        }
    }
    // What a client gets to show the name by: the replicated UniqueId it files the name under, and the replicated name
    // (PlayerNamePrivate as stored, PlayerName before 1.9).
    static int32_t LoggedIds = 0;
    if (LoggedIds++ < 2 || !bHasId)
    {
        const FString& Replicated = APlayerState::HasPlayerNamePrivate() ? State->GetMember_PlayerNamePrivate() : State->GetMember_PlayerName();
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's id: %s (PlayerId %d), replicated name \"%s\""), *Name, *State->UniqueId.ToString(),
            APlayerState::HasPlayerId() ? static_cast<int32_t>(State->PlayerId) : -1, *Replicated);
    }
    // Its team is the manager's to give, as the game mode gives a player theirs (FCoreAthenaBotManager::PlaceBotOnTeam).
    State->bIsABot = true;
    State->ForceNetUpdate();
}

void FCoreAthenaBotController::InitializeSkills(int32_t Level)
{
    // 21.40's AFortAthenaAIBotController::InitializeSkills.
    AIBotSkills = FCoreAthenaBotManager::SkillsForLevel(Level);
    AIBotSkills.Perception = PerceptionSkillsAt(AIBotSkills.SkillLevel);
    AIBotSkills.Aiming = AimingSkillsAt(AIBotSkills.SkillLevel);
    RangedWeaponSkillsAt(AIBotSkills.SkillLevel, AIBotSkills.RangedWeaponSkills);
    for (int32_t Entry = 0; Entry < static_cast<int32_t>(UE_ARRAY_COUNT(PhoebeHealthItems)); ++Entry)
    {
        AIBotSkills.HealthItemsUseThresholds[Entry] = PhoebeSkillSetValue(PhoebeHealthItems[Entry].ThresholdRow, AIBotSkills.SkillLevel, PhoebeHealthItems[Entry].Threshold1140);
    }
    for (int32_t Entry = 0; Entry < static_cast<int32_t>(UE_ARRAY_COUNT(PhoebeShieldItems)); ++Entry)
    {
        AIBotSkills.ShieldItemsUseThresholds[Entry] = PhoebeSkillSetValue(PhoebeShieldItems[Entry].ThresholdRow, AIBotSkills.SkillLevel, PhoebeShieldItems[Entry].Threshold1140);
    }
    // AI_skill_phoebe_bot_building's defensive terms. Fallback keys are 12.60's rows (CL-13315662; 11.40's dump isn't on
    // hand): DelayBetweenBuilds 15 up to x 1400, 10 at 1800, 8 at 2200-2400, 5 at 3000; deviation 3, 1 at 3000; template
    // weights flat 75 / 24 / 1.
    FCoreAthenaBotBuildingSkills& Building = AIBotSkills.Building;
    Building.DefensiveBuildingDelayBetweenBuilds = PhoebeSkillSetValue(L"Phoebe.Skill.Building.Defensive.DelayBetweenBuilds", AIBotSkills.SkillLevel, { 15.0f, 15.0f, 15.0f, 15.0f, 15.0f, 10.0f, 8.0f, 8.0f, 5.0f });
    Building.DefensiveBuildingDelayDeviationBetweenBuilds =
        PhoebeSkillSetValue(L"Phoebe.Skill.Building.Defensive.DelayDeviationBetweenBuilds", AIBotSkills.SkillLevel, { 3.0f, 3.0f, 3.0f, 3.0f, 3.0f, 3.0f, 3.0f, 3.0f, 1.0f });
    Building.SingleWallWeight = PhoebeSkillSetValue(L"Phoebe.Skill.Building.Defensive.SingleWallWeight", AIBotSkills.SkillLevel, { 75.0f, 75.0f, 75.0f, 75.0f, 75.0f, 75.0f, 75.0f, 75.0f, 75.0f });
    Building.SingleRampWeight = PhoebeSkillSetValue(L"Phoebe.Skill.Building.Defensive.SingleRampWeight", AIBotSkills.SkillLevel, { 24.0f, 24.0f, 24.0f, 24.0f, 24.0f, 24.0f, 24.0f, 24.0f, 24.0f });
    Building.SingleRoofWeight = PhoebeSkillSetValue(L"Phoebe.Skill.Building.Defensive.SingleRoofWeight", AIBotSkills.SkillLevel, { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f });
    // AI_skill_phoebe_bot_evasiveManeuvers' overlay terms. Fallback keys are 12.60's rows (CL-13315662).
    FCoreAthenaBotEvasiveManeuversSkills& Evasive = AIBotSkills.EvasiveManeuvers;
    Evasive.CrouchOverlayWeight = PhoebeSkillSetValue(L"Phoebe.Skill.EvasiveManeuvers.CrouchOverlayWeight", AIBotSkills.SkillLevel, { 0.1f, 0.1f, 0.1f, 0.1f, 0.15f, 0.15f, 0.2f, 0.2f, 0.3f });
    Evasive.JumpOverlayWeight = PhoebeSkillSetValue(L"Phoebe.Skill.EvasiveManeuvers.JumpOverlayWeight", AIBotSkills.SkillLevel, { 0.0f, 0.0f, 0.01f, 0.02f, 0.1f, 0.4f, 0.6f, 0.7f, 0.7f });
    Evasive.NoOverlayWeight = PhoebeSkillSetValue(L"Phoebe.Skill.EvasiveManeuvers.NoOverlayWeight", AIBotSkills.SkillLevel, { 0.1f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f });
    Evasive.JumpDelay = PhoebeSkillSetValue(L"Phoebe.Skill.EvasiveManeuvers.JumpDelay", AIBotSkills.SkillLevel, { 0.2f, 0.2f, 0.2f, 0.2f, 0.2f, 0.2f, 0.2f, 0.2f, 0.2f });
    Evasive.JumpRandomDeviationDelay = PhoebeSkillSetValue(L"Phoebe.Skill.EvasiveManeuvers.JumpRandomDeviationDelay", AIBotSkills.SkillLevel, { 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f });
    Evasive.CrouchDelay = PhoebeSkillSetValue(L"Phoebe.Skill.EvasiveManeuvers.CrouchDelay", AIBotSkills.SkillLevel, { 0.2f, 0.2f, 0.2f, 0.2f, 0.2f, 0.2f, 0.2f, 0.2f, 0.2f });
    Evasive.CrouchRandomDeviationDelay = PhoebeSkillSetValue(L"Phoebe.Skill.EvasiveManeuvers.CrouchRandomDeviationDelay", AIBotSkills.SkillLevel, { 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f });
    Evasive.CrouchTimeMin = PhoebeSkillSetValue(L"Phoebe.Skill.EvasiveManeuvers.CrouchTimeMin", AIBotSkills.SkillLevel, { 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.4f, 0.4f, 0.1f });
    Evasive.CrouchTimeMax = PhoebeSkillSetValue(L"Phoebe.Skill.EvasiveManeuvers.CrouchTimeMax", AIBotSkills.SkillLevel, { 4.0f, 4.0f, 4.0f, 4.0f, 4.0f, 4.0f, 4.0f, 4.0f, 2.0f });
    Evasive.CrouchMaxDistance = PhoebeSkillSetValue(L"Phoebe.Skill.EvasiveManeuvers.CrouchMaxDistance", AIBotSkills.SkillLevel,
        { 15000.0f, 15000.0f, 15000.0f, 15000.0f, 15000.0f, 15000.0f, 15000.0f, 15000.0f, 20000.0f });
    Evasive.JumpMaxDistance = PhoebeSkillSetValue(L"Phoebe.Skill.EvasiveManeuvers.JumpMaxDistance", AIBotSkills.SkillLevel,
        { 2000.0f, 2000.0f, 2000.0f, 2000.0f, 2400.0f, 3000.0f, 4000.0f, 5000.0f, 6000.0f });
    Evasive.AvoidProjectilesReactionDistanceMax = PhoebeSkillSetValue(L"Phoebe.Skill.EvasiveManeuvers.AvoidProjectilesReactionDistanceMax", AIBotSkills.SkillLevel,
        { 2000.0f, 2000.0f, 2000.0f, 2000.0f, 2000.0f, 2000.0f, 2000.0f, 2000.0f, 2000.0f });
    Evasive.AvoidProjectilesReactionTimeMin =
        PhoebeSkillSetValue(L"Phoebe.Skill.EvasiveManeuvers.AvoidProjectilesReactionTimeMin", AIBotSkills.SkillLevel, { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f });
    Evasive.AvoidProjectilesReactionTimeMax =
        PhoebeSkillSetValue(L"Phoebe.Skill.EvasiveManeuvers.AvoidProjectilesReactionTimeMax", AIBotSkills.SkillLevel, { 0.4f, 0.4f, 0.4f, 0.3f, 0.3f, 0.3f, 0.2f, 0.2f, 0.1f });
    Evasive.AvoidProjectilesEvasiveDistanceMin = PhoebeSkillSetValue(L"Phoebe.Skill.EvasiveManeuvers.AvoidProjectilesEvasiveDistanceMin", AIBotSkills.SkillLevel,
        { 500.0f, 500.0f, 500.0f, 500.0f, 500.0f, 500.0f, 500.0f, 500.0f, 500.0f });
    Evasive.AvoidProjectilesEvasiveDistanceMax = PhoebeSkillSetValue(L"Phoebe.Skill.EvasiveManeuvers.AvoidProjectilesEvasiveDistanceMax", AIBotSkills.SkillLevel,
        { 1000.0f, 1000.0f, 1000.0f, 1000.0f, 1000.0f, 1000.0f, 1000.0f, 1000.0f, 1000.0f });
    // AI_skill_phoebe_bot_emotes' DanceOnKill terms ("DanceOnKil" is the row's own spelling); fallback keys are 12.60's rows.
    FCoreAthenaBotEmoteSkills& EmoteSkills = AIBotSkills.Emotes;
    EmoteSkills.DanceOnKillMaxDistance = PhoebeSkillSetValue(L"Phoebe.Skill.emotes.DanceOnKillMaxDistance", AIBotSkills.SkillLevel,
        { 4000.0f, 4000.0f, 4000.0f, 4000.0f, 4000.0f, 4000.0f, 4000.0f, 4000.0f, 4000.0f });
    EmoteSkills.DanceOnKillMaxTime = PhoebeSkillSetValue(L"Phoebe.Skill.emotes.DanceOnKillMaxTime", AIBotSkills.SkillLevel, { 8.0f, 8.0f, 8.0f, 8.0f, 8.0f, 8.0f, 8.0f, 8.0f, 8.0f });
    EmoteSkills.DanceOnKillMinTime = PhoebeSkillSetValue(L"Phoebe.Skill.emotes.DanceOnKilMinTime", AIBotSkills.SkillLevel, { 20.0f, 20.0f, 20.0f, 20.0f, 20.0f, 20.0f, 20.0f, 20.0f, 20.0f });
    EmoteSkills.DanceOnKillChanceToDanceOnBots =
        PhoebeSkillSetValue(L"Phoebe.Skill.emotes.DanceOnKillChanceToDanceOnBots", AIBotSkills.SkillLevel, { 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f });
    EmoteSkills.DanceOnKillChanceToDanceOnPlayers =
        PhoebeSkillSetValue(L"Phoebe.Skill.emotes.DanceOnKillChanceToDanceOnPlayers", AIBotSkills.SkillLevel, { 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f });
    // max(DefaultWeaponSelectionDistance + U(-Deviation, Deviation), 0), as 11.31 0x7FF6B9D67346 rolls it.
    AIBotSkills.DefaultWeaponSelectionDistance = RollWithDeviation(
        PhoebeSkillSetValue(L"Phoebe.Skill.Inventory.DefaultWeaponSelectionDistance", AIBotSkills.SkillLevel, { 3000.0f, 3000.0f, 3000.0f, 3000.0f, 3000.0f, 3000.0f, 3000.0f, 3000.0f, 3000.0f }),
        PhoebeSkillSetValue(L"Phoebe.Skill.Inventory.DefaultWeaponSelectionDistanceDeviation", AIBotSkills.SkillLevel, { 2000.0f, 2000.0f, 2000.0f, 2000.0f, 2000.0f, 2000.0f, 2000.0f, 2000.0f, 2000.0f }));
    // AI_skill_phoebe_bot_lootSelection's pickup interaction; fallback keys are 12.60's rows (CL-13315662), flat at every skill.
    AIBotSkills.LootPickupInteractionTime = PhoebeSkillSetValue(L"Phoebe.Skill.LootSelection.LootPickupInteractionTime", AIBotSkills.SkillLevel, { 0.3f, 0.3f, 0.3f, 0.3f, 0.3f, 0.3f, 0.3f, 0.3f, 0.3f });
    AIBotSkills.LootPickupInteractionTimeDeviation =
        PhoebeSkillSetValue(L"Phoebe.Skill.LootSelection.LootPickupInteractionTimeDeviation", AIBotSkills.SkillLevel, { 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f });
    // AI_skill_phoebe_bot_harvest; fallback keys are 12.60's rows, the delays flat.
    AIBotSkills.DelayBetweenHarvest = PhoebeSkillSetValue(L"Phoebe.Skill.Harvest.DelayBetweenHarvest", AIBotSkills.SkillLevel, { 10.0f, 10.0f, 10.0f, 10.0f, 10.0f, 10.0f, 10.0f, 10.0f, 10.0f });
    AIBotSkills.DeviationTimeBetweenHarvest =
        PhoebeSkillSetValue(L"Phoebe.Skill.Harvest.DeviationTimeBetweenHarvest", AIBotSkills.SkillLevel, { 10.0f, 10.0f, 10.0f, 10.0f, 10.0f, 10.0f, 10.0f, 10.0f, 10.0f });
    AIBotSkills.WeakSpotHitProbability = PhoebeSkillSetValue(L"Phoebe.Skill.Harvest.WeakSpotHitProbability", AIBotSkills.SkillLevel, { 0.0f, 0.1f, 0.2f, 0.3f, 0.5f, 0.8f, 0.95f, 0.95f, 1.0f });
    // AI_skill_phoebe_bot_movement's storm pace estimates (ShouldHeadForSafeZone); fallback keys are 12.60's rows, flat.
    AIBotSkills.TraversalSpeedEstimation = PhoebeSkillSetValue(L"Phoebe.Skill.Movement.TraversalSpeedEstimation", AIBotSkills.SkillLevel, { 300.0f, 300.0f, 300.0f, 300.0f, 300.0f, 300.0f, 300.0f, 300.0f, 300.0f });
    AIBotSkills.TraversalSpeedEstimationWithThreat =
        PhoebeSkillSetValue(L"Phoebe.Skill.Movement.TraversalSpeedEstimationWithThreat", AIBotSkills.SkillLevel, { 200.0f, 200.0f, 200.0f, 200.0f, 200.0f, 200.0f, 200.0f, 200.0f, 200.0f });

    // Epic's InitializeSkills (10.10 0xffff8008b2f52580, IDB base 0xffff8008b1f40000) caches each digested skill set the
    // bot's BotSkillSets give it, or that digested class's default object when they give none. Core's bot on Epic's
    // AFortAthenaAIBotController has no skill sets and Epic's spawn (UFortServerBotManagerAthena::SpawnBot) never runs
    // for it, so the caches stayed null; Epic's code reads them unchecked, e.g. 10.10's OnMoveBlockedBy (0xffff8008b2f55a10,
    // from UFortAthenaAIBotPathFollowingComponent when the pawn walks into a prop) reads the perception set's
    // PerceptionStateSettings (CoreV2 #768). Members and classes are looked up, so builds without them are untouched.
    static const struct FSkillSetCache
    {
        const wchar_t* Member;
        const wchar_t* DigestedClass;
    } SkillSetCaches[] = {
        { L"CacheAimingDigestedSkillSet", L"/Script/FortniteGame.FortAthenaAIBotAimingDigestedSkillSet" },
        { L"CacheInventoryDigestedSkillSet", L"/Script/FortniteGame.FortAthenaAIBotInventoryDigestedSkillSet" },
        { L"CachePerceptionDigestedSkillSet", L"/Script/FortniteGame.FortAthenaAIBotPerceptionDigestedSkillSet" },
        { L"CacheHarvestDigestedSkillSet", L"/Script/FortniteGame.FortAthenaAIBotHarvestDigestedSkillSet" },
        { L"CacheMovementSkillSet", L"/Script/FortniteGame.FortAthenaAIBotMovementDigestedSkillSet" },
    };
    AAIController* AIController = Controller.Get();
    UClass* ControllerClass = AIController ? AIController->GetClass() : nullptr;
    for (const FSkillSetCache& Cache : SkillSetCaches)
    {
        UProperty* Property = ControllerClass ? ControllerClass->FindPropertyByName(FName(Cache.Member, FNAME_Find)) : nullptr;
        UClass* DigestedClass = Property ? FindObject<UClass>(nullptr, Cache.DigestedClass) : nullptr;
        if (!DigestedClass || Property->ElementSize != sizeof(UObject*))
        {
            continue;
        }
        UObject*& Cached = *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(AIController) + Property->GetOffset_ForInternal());
        if (!Cached)
        {
            Cached = DigestedClass->GetDefaultObject();
        }
    }
}

bool FCoreAthenaBotController::SpawnPawnAt(const FVector& Location, float Yaw, bool bSkydive)
{
#if WITH_SERVER_CODE
    AAIController* AIController = Controller.Get();
    AFortGameModeAthena* GameMode = Manager->GetGameMode();
    UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
    UClass* PawnClass = AIController && World ? BotPawnClass(GameMode, AIController) : nullptr;
    if (!PawnClass)
    {
        UE_LOG(LogAthenaBots, Error, TEXT("Battle Royale bots: no pawn class for %s"), *BotName);
        return false;
    }
    FTransform SpawnTransform;
    const float HalfYaw = Yaw * (3.1415926535897932f / 360.0f);
    SpawnTransform.Rotation.Z = FMath::Sin(HalfYaw);
    SpawnTransform.Rotation.W = FMath::Cos(HalfYaw);
    SpawnTransform.SetLocation(Location);
    FActorSpawnParameters SpawnInfo;
    SpawnInfo.ObjectFlags = SpawnInfo.ObjectFlags | RF_Transient;
    SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AFortPlayerPawnAthena* Pawn = Cast<AFortPlayerPawnAthena>(World->SpawnActor(PawnClass, &SpawnTransform, SpawnInfo));
    if (!Pawn)
    {
        UE_LOG(LogAthenaBots, Error, TEXT("Battle Royale bots: couldn't spawn %s's %s"), *BotName, *PawnClass->GetName());
        return false;
    }

    // The bot's look (8.30: its customization loadout): a default outfit, glider and pickaxe, on the pawn (its loadout
    // replicates: OnRep_CustomizationLoadout) and the player state (the outfit's hero gives it its character parts).
    UObject* HeroObject = nullptr;
    // The outfit's own parts, as SetHeroType gives them to the player state.
    TArray<UCustomCharacterPart*> HeroParts;
    UFortHeroType* HeroType = nullptr;
    if (Pawn->HasCustomizationLoadout())
    {
        FFortAthenaLoadout& Loadout = *Pawn->GetCosmeticLoadout();
        // Chosen once for the match: by the manager ahead of the bot's spawn, with its assets loaded in the background
        // (FCoreAthenaBotManager::PrepareBotLoadouts), else here.
        if (!bLoadoutChosen)
        {
            SetLoadout(ChooseLoadout());
        }
        UAthenaCharacterItemDefinition* Character = reinterpret_cast<UAthenaCharacterItemDefinition*>(LoadoutCharacter);
        HeroObject = Character ? reinterpret_cast<UObject*>(static_cast<UFortHeroType*>(Character->HeroDefinition)) : nullptr;
        Loadout.Character = Character;
        if (FFortAthenaLoadout::HasGlider())
        {
            Loadout.Glider = reinterpret_cast<UAthenaGliderItemDefinition*>(LoadoutGlider);
        }
        Loadout.Pickaxe = LoadoutPickaxe ? LoadoutPickaxe : DefaultPickaxe();
        if (FFortAthenaLoadout::HasSkyDiveContrail())
        {
            Loadout.SkyDiveContrail = LoadoutContrail;
        }
        if (FFortAthenaLoadout::HasBackpack())
        {
            Loadout.Backpack = BackpackDefinition;
        }
        if (AFortPlayerPawnAthena::HasBaseCosmeticLoadout())
        {
            Pawn->CallCosmeticLoadoutOnRep();
        }
        HeroType = Character ? static_cast<UFortHeroType*>(Character->HeroDefinition) : nullptr;
    }
    else if (UClass* ControllerClass = GameMode->PlayerControllerClass)
    {
        // 1.7.2 has no loadout: a player plays the next of Athena_PlayerController_C's DefaultHeroes
        // (HID_Commando_Athena_*), which GetOrInitializeHero (0x42E5E0) picks with a counter over every controller
        // ((Next + 1) % DefaultHeroes.Num()). Without one the bot's player state had no parts and its pawn no body.
        AFortPlayerControllerAthena* DefaultController = Cast<AFortPlayerControllerAthena>(ControllerClass->GetDefaultObject(false));
        if (DefaultController && DefaultController->HasDefaultHeroes())
        {
            const TArray<UFortHeroType*>& DefaultHeroes = DefaultController->DefaultHeroes;
            static int32_t NextDefaultHero = 0;
            NextDefaultHero = (NextDefaultHero + 1) % DefaultHeroes.Num();
            HeroType = DefaultHeroes[NextDefaultHero];
            HeroObject = reinterpret_cast<UObject*>(HeroType);
        }
    }
    if (AFortPlayerStateAthena* State = GetPlayerState(); State && HeroType && AFortPlayerState::CanSetHeroType())
    {
        if (UFortHero* Hero = UFortCheatManager::CreateLookHero(HeroType))
        {
            State->SetHeroType(Hero);
            const EFortCustomPartType NumTypes = EFortCustomPartType::GetNumTypes();
            for (uint8_t PartType = 0; NumTypes != Reflection::InvalidEnumValue && PartType < NumTypes; ++PartType)
            {
                HeroParts.Add(State->GetCharacterPart(EFortCustomPartType{ PartType }));
            }
        }
    }

    // The pawn has its player state's ability system before the possession, as a player's has it there. A player's comes
    // in AFortPlayerPawn::PossessedBy (6.10 0x11F9380, 6.20 0x1236390), which gives a player controller's pawn
    // its player state and ability system and then, the ability system there, the Gameplay.InsideSafeZone tag; then
    // AFortPlayerPawnAthena::PossessedBy (6.10 0xC91EA0, 6.20 0xCE2D70) puts the game mode's GE_OutsideSafeZone on a pawn
    // whose ability system is there and keeps its handle on the pawn (21.40's GE_OutsideSafeZone_Handle, 6.10 +0x1084),
    // which each new circle raises to its level (StartNewSafeZonePhase, 0xC327B0) and the pawn's EndPlay takes off
    // (AFortPlayerPawn's, 0x11D9E90). The storm's damage is that effect, held off by the tag, which SafeZoneInsideChecks
    // (0xC2DDC0, the game mode's timer) takes off every Athena player pawn outside the circle, an AI controller's too. An
    // AI controller's possession skips the first part (the controller isn't an AFortPlayerController), so a bot's pawn
    // had no ability system in either and the storm never hurt it: Core's stand-in (TakeStormDamage) did, only once it had
    // landed, and a bot left gliding over its landing spot stayed in the storm untouched until it won (CoreV2 #417). The
    // pawn takes it here, through OnRep_PlayerState as below, and the possession gives it the storm.
    if (!static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent) && static_cast<APlayerState*>(AIController->PlayerState))
    {
        Pawn->PlayerState = static_cast<APlayerState*>(AIController->PlayerState);
        Pawn->OnRep_PlayerState();
    }
    AIController->Possess(Pawn);
    PlayerBotPawn = Pawn;
    MovementStyle = 0xFF;
    bPathFollowing = false;
    bRegisteredInvoker = false;
    bLoggedMovement = false;
    bWeaponFireActive = false;
    HealingItem = nullptr;
    ThrowingItem = nullptr;
    bHealingInStorm = false;
    ReloadIndex = -1;
    ReloadUntil = 0.0f;
    LastHealthShield = -1.0f;
    LastHurtTime = -100.0f;
    // A player pawn takes its ability system (its player state's) in OnRep_PlayerState (AFortPlayerPawn's, 3.0
    // 0xDF4E10), which on the server only AFortPlayerController's possession runs: an AI controller's doesn't, and a
    // weapon equipped without one crashes giving its abilities. Given before the possession above; again here for a pawn
    // that didn't take it then.
    if (!static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent))
    {
        Pawn->OnRep_PlayerState();
    }
    if (!static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent))
    {
        UE_LOG(LogAthenaBots, Error, TEXT("Battle Royale bots: %s's pawn has no ability system, it can't hold weapons"), *BotName);
        AIController->UnPossess();
        Pawn->K2_DestroyActor();
        PlayerBotPawn = nullptr;
        return false;
    }
    // The storm, as the possession gave it: the game hurts the bot outside the circle as it does a player, whatever it is
    // doing (skydiving too), and Core's TakeStormDamage stands aside. A pawn that comes while the storm is up (a respawn)
    // has the effect at the circle's level, as AFortGameModeAthena::FinishRestartPlayer (6.10 0xC179A0) sets a restarted
    // player's (SafeZonePhase, while bSafeZoneActive); the circles after raise it as they do everyone's.
    {
        UAbilitySystemComponent* AbilitySystem = static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent);
        UClass* StormEffect = AFortGameModeAthena::HasOutsideSafeZoneEffect() ? static_cast<UClass*>(GameMode->GE_OutsideSafeZone) : nullptr;
        const int32_t StormEffects = StormEffect ? AbilitySystem->GetGameplayEffectCount(StormEffect, nullptr, false) : -1;
        bGameStormDamage = StormEffects > 0;
        const bool bStormUp = bGameStormDamage && AFortGameModeAthena::HasSafeZoneActive() && GameMode->bSafeZoneActive;
        if (bStormUp)
        {
            AbilitySystem->SetActiveGameplayEffectLevelUsingQuery(StormEffect, GameMode->SafeZonePhase);
        }
        static int32_t LoggedStorm = 0;
        if (LoggedStorm < 4 || StormEffects != 1)
        {
            ++LoggedStorm;
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's %s pawn %s%s"), *BotName, bSkydive ? L"skydiving" : L"new",
                *(StormEffects > 0 ? FString::Printf(L"has the storm's %s from its possession (%d of it)", *StormEffect->GetName(), StormEffects)
                    : FString::Printf(L"doesn't have the storm's effect (%s): Core's TakeStormDamage hurts it outside the circle", StormEffect ? *StormEffect->GetName() : L"the game mode has none")),
                *(bStormUp ? FString::Printf(L", at circle %d's level", static_cast<int32_t>(GameMode->SafeZonePhase)) : FString()));
        }
    }
    LastStormHealth = -1.0f;
    ApplyStartingHealth();
    ApplyGameStateModifiers(Pawn);
    // Endgame's team tag, which a player's client brings with its first pawn report (ServerClientPawnLoaded) once the
    // pawn's possession has given it the playlist's abilities: as for a player, the pawn after it (the one off the bus,
    // a respawn) is the first a hero's GA_Ashton_NotMilo_Health_Shield_Grant finds the tag on (CoreV2 #746).
    if (!bEndgameTeamTagged)
    {
        const AFortAthenaMutator_Ashton* Ashton = AFortAthenaMutator_Ashton::GetCurrent(Pawn->GetWorld());
        bEndgameTeamTagged = Ashton && Ashton->AddTeamTag(GetPlayerState());
    }
    // The warmup island hurts nobody: AFortGameModeAthena's restart of a player in the warmup turns the new pawn's
    // bCanBeDamaged off (3.1 0x9B3FD7, GamePhase == Warmup), so hits show their numbers and take nothing. The pawn the
    // bot leaves the bus with is a new one, which can be damaged.
    // 6.30's restart (FinishRestartPlayer, 0xC9F370) does it only while the game mode's bAllowDamageInWarmup is off, and
    // 6.30's DefaultGame.ini turns it on: players hurt each other on the island and come back there (#452), so a bot's
    // pawn is hurt as theirs is, and TickWarmup brings the bot back (RespawnInWarmup).
    const bool bWarmupDamage = AFortGameModeAthena::AllowsDamageInWarmup(GameMode);
    if (!bSkydive && State == ECoreAthenaBotState::Warmup)
    {
        Pawn->bCanBeDamaged = bWarmupDamage;
        // A player arriving on the island has no spawn animation here: the bot stands a moment instead, as if it were
        // loading in (TickWarmup).
        bWarmupArrivalHold = true;
    }
    const int32_t MovementAttributes = InitializeMovementAttributes(Pawn, HeroObject);
    static bool bLoggedAttributes = false;
    if (!bLoggedAttributes)
    {
        bLoggedAttributes = true;
        UFortMovementSet* Set = Pawn->MovementSet;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %d movement attributes from the hero's stats row (walk %.0f, run %.0f, sprint %.0f)"), MovementAttributes,
            Set ? static_cast<float>(Set->WalkSpeed.CurrentValue) : -1.0f, Set ? static_cast<float>(Set->RunSpeed.CurrentValue) : -1.0f, Set ? static_cast<float>(Set->SprintSpeed.CurrentValue) : -1.0f);
    }
    // The outfit's parts on the player state and the pawn, as a player's hero gets them (Core runs the stripped
    // AFortPlayerStateAthena override for players in TrySetHeroImplementation; a bot's controller isn't a player's):
    // without them clients drew the bots without their outfit.
    if (AFortPlayerStateAthena* State = GetPlayerState(); State && !Pawn->HasCustomizationLoadout() && HeroParts.Num() > 0)
    {
        // Core has no ApplyCharacterCustomization on 1.7.2 (the build's own, +0x844F60, logs no string to find it by):
        // a player's parts are Core's SetHeroType fill alone, set in Possess with the
        // pawn there (AFortPlayerControllerAthena::SetupHero). The bot's were set before its possession; the possessed
        // pawn takes them now.
        State->OnRep_CharacterParts();
        State->ForceNetUpdate();
    }
    else if (State && AFortPlayerState::CanApplyCharacterCustomization() && Pawn->HasCustomizationLoadout())
    {
        State->ApplyCharacterCustomization(Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Pawn)));
        // Its hero lookup is a player controller's (GetHero): for a bot's it fails ("Failed initialization, using
        // default parts") and every bot wore F_Med_Head1 and F_Med_Soldier_01. The outfit's parts go back on, and the
        // back bling's, then to the pawn and every client (OnRep_CharacterParts).
        bool bChanged = false;
        for (int32_t PartType = 0; PartType < HeroParts.Num(); ++PartType)
        {
            UCustomCharacterPart*& Part = State->GetCharacterPart(EFortCustomPartType{ static_cast<uint8_t>(PartType) });
            if (HeroParts[PartType] && Part != HeroParts[PartType])
            {
                Part = HeroParts[PartType];
                bChanged = true;
            }
        }
        static UProperty* BackpackPartsProperty = nullptr;
        if (BackpackDefinition && !BackpackPartsProperty)
        {
            BackpackPartsProperty = BackpackDefinition->GetClass()->FindPropertyByName(FName(L"CharacterParts", FNAME_Find));
        }
        if (BackpackDefinition && BackpackPartsProperty && EFortCustomPartType::GetBackpack() < EFortCustomPartType::GetNumTypes())
        {
            const TArray<UCustomCharacterPart*>& BackpackParts = *reinterpret_cast<const TArray<UCustomCharacterPart*>*>(reinterpret_cast<const uint8_t*>(BackpackDefinition) + BackpackPartsProperty->GetOffset_ForInternal());
            for (UCustomCharacterPart* Part : BackpackParts)
            {
                if (Part && static_cast<EFortCustomPartType>(Part->CharacterPartType) == EFortCustomPartType::GetBackpack())
                {
                    State->GetCharacterPart(EFortCustomPartType::GetBackpack()) = Part;
                    bChanged = true;
                    break;
                }
            }
        }
        // The playlist's mutators' parts over the outfit's, as a player's ApplyCharacterCustomization takes them from the
        // game state (its GatherCustomCharacterPartOverrides), which it asks only for a player controller's player
        // state: 6.30's Food Fight hats, the team's burger or tomato (CoreV2 #451), and 9.41's Wick's Bounty suits (#950).
        TArray<UCustomCharacterPart*> OverrideParts;
        AFortAthenaMutator_Barrier::GatherCustomCharacterPartOverrides(World, static_cast<uint8_t>(State->TeamIndex), OverrideParts);
        if (const AFortAthenaMutator_Wax* Wax = AFortAthenaMutator_Wax::GetCurrent(World))
        {
            Wax->FortGameStateAthena_GatherCustomCharacterPartOverrides(reinterpret_cast<UAthenaCharacterItemDefinition*>(LoadoutCharacter), OverrideParts);
        }
        for (UCustomCharacterPart* Part : OverrideParts)
        {
            const EFortCustomPartType PartType = static_cast<EFortCustomPartType>(Part->CharacterPartType);
            if (PartType < EFortCustomPartType::GetNumTypes() && State->GetCharacterPart(PartType) != Part)
            {
                State->GetCharacterPart(PartType) = Part;
                bChanged = true;
            }
        }
        if (bChanged)
        {
            State->OnRep_CharacterParts();
            State->ForceNetUpdate();
        }
        if (BotIndex < 2)
        {
            const auto PartName = [State](EFortCustomPartType Type) { UCustomCharacterPart* Part = Type < EFortCustomPartType::GetNumTypes() ? State->GetCharacterPart(Type) : nullptr; return Part ? reinterpret_cast<UObject*>(Part)->GetName() : FString(L"none"); };
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s wears %s, %s, back bling %s (pickaxe %s, glider %s)"), *BotName, *PartName(EFortCustomPartType::GetHead()), *PartName(EFortCustomPartType::GetBody()),
                *PartName(EFortCustomPartType::GetBackpack()), *NameOf(reinterpret_cast<UObject*>(LoadoutPickaxe ? LoadoutPickaxe : DefaultPickaxe())),
                Pawn->HasCustomizationLoadout() && FFortAthenaLoadout::HasGlider() ? *NameOf(reinterpret_cast<UObject*>(static_cast<UAthenaGliderItemDefinition*>(Pawn->GetCosmeticLoadout()->Glider))) : L"-");
        }
    }
    GivePlayerAbilities(static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent));
    LogTrapTargeting(Pawn);
    // A large team game's pawns are relevant to their whole team, as a player's new pawn is (AFortGameModeAthena's
    // FinishRestartPlayer, 3.2 0x9B6310: bIsLargeTeamGame and not 50v50): the bot shows on its teammates' map wherever
    // it is, not only near them. 3.5.1's (0x9E43D0) reads the game state's bIsLargeTeamGame and its playlist's
    // MaxTeamSize instead: "cmp [GameState + bIsLargeTeamGame], 0; ...; cmp [CurrentPlaylistData + MaxTeamSize], 20; jle".
    if (AFortPlayerPawnAthena::HasTeamMembersAlwaysRelevant() && AFortGameModeAthena::HasLargeTeamGame())
    {
        Pawn->bTeamMembersAlwaysRelevant = GameMode->bIsLargeTeamGame && !GameMode->bFiftyFiftySquadPlay;
    }
    else if (AFortPlayerPawnAthena::HasTeamMembersAlwaysRelevant() && AFortGameStateAthena::HasLargeTeamGame() && AFortGameStateAthena::HasCurrentPlaylist() && UFortPlaylist::HasMaxTeamSize())
    {
        AFortGameStateAthena* GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
        UFortPlaylistAthena* Playlist = GameState ? GameState->GetCurrentPlaylist() : nullptr;
        Pawn->bTeamMembersAlwaysRelevant = GameState && GameState->bIsLargeTeamGame && Playlist && Playlist->MaxTeamSize <= 20;
    }
    bTargeting = false;
    bWantsTargeting = false;
    NextTargetingUpdateTime = 0.0f;
    bWasMoving = false;
    bEmoting = false;
    bDanceStunned = false;
    // Path following moves the pawn with acceleration, as a player's input does (UNavMovementComponent::
    // bUseAccelerationForPaths, off by default: UPathFollowingComponent then calls RequestDirectMove, which sets the
    // velocity and leaves the movement's Acceleration at 0). Clients animate another player's pawn from the acceleration
    // the server packs for them (AFortPlayerPawn::AccelerationPack, 3.3 0xE71850, read back by OnRep_AccelerationPack,
    // 0xE6CAA0), so a bot on a path ran in its idle pose and slid across the ground (CoreV2 #252); a bot steering with
    // AddMovementInput animated.
    if (UCharacterMovementComponent* Movement = static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->CharacterMovement; Movement && UCharacterMovementComponent::HasUseAccelerationForPaths())
    {
        Movement->bUseAccelerationForPaths = true;
    }
    Pawn->ForceNetUpdate();

    // The playlist's items, as a player's new pawn comes with them (CoreV2 #638).
    GiveStartingItems(!bGivenFirstSpawnItems);
    bGivenFirstSpawnItems = true;
    // Who finishes the bot has its elimination, not the last to land a first hit (KillerOf).
    Pawn->BindLastHitBy();
    // 9.01's Wick's Bounty binds the token payout (CommonDeadPawn) to a new pawn when its client says the pawn has loaded
    // (ServerClientPawnLoaded, through the game state's FortGameStateAthena_OnClientPawnLoaded); a bot has no client.
    // Core's own listener first (AFortAthenaAIBotController::BindCoreBotFortPlayerDied), so CommonDeadPawn finds the
    // eliminator in the bot's death info, as it does a player's.
    if (AFortAthenaMutator_Wax* Wax = AFortAthenaMutator_Wax::GetCurrent(World))
    {
        AFortAthenaAIBotController::BindCoreBotFortPlayerDied(reinterpret_cast<AController*>(AIController), Pawn);
        Wax->FortGameStateAthena_OnClientPawnLoaded(reinterpret_cast<AController*>(AIController));
    }
    // Soaring 50s counts its respawns the same way: without it a bot was out at its first elimination.
    if (AFortAthenaMutator_BasicLimitedLives* LimitedLives = AFortAthenaMutator_BasicLimitedLives::GetCurrent(World))
    {
        LimitedLives->FortGameStateAthena_OnClientPawnLoaded(reinterpret_cast<AController*>(AIController));
    }

    // The harvesting tool first (Core-held, 8.30's weapon list keeps the bot's weapons on its controller).
    bPickaxeEquipped = false;
    EquippedIndex = -1;
    EquippedWeapon = nullptr;
    // A skydiving player holds nothing (the pickaxe's equip sound was heard as the bots left the bus): it comes out on
    // landing.
    if (!bSkydive)
    {
        if (UFortWeaponItemDefinition* PickaxeWeapon = GetPickaxeWeapon())
        {
            EquippedWeapon = TimedStep(*this, L"equip", PickaxeWeapon, [&] { return Pawn->EquipWeaponDefinition(PickaxeWeapon, PickaxeItemGuid()); });
            bPickaxeEquipped = EquippedWeapon.Get() != nullptr;
        }
        if (WeaponList.Num() > 0)
        {
            EquipWeapon(BestWeaponIndex());
        }
    }
    // The bot's inventory holds what it has from its first pawn on: a spectator of a bot that hasn't looted yet reads
    // its pickaxe here (#937).
    SyncSpectatorInventory();

    if (bSkydive && Natives::AFortPlayerPawnAthena_BeginSkydiving)
    {
        Pawn->BeginSkydiving(true);
    }
    return true;
#else
    return false;
#endif
}

void FCoreAthenaBotController::ApplyStartingHealth()
{
    // The admin panel's starting health and shield (8.30 has no bot health field: its bot pawn class's default).
    AFortPlayerPawnAthena* Pawn = GetPawn();
    const FCoreAthenaBotSettings& Settings = Manager->GetSettings();
    if (!Pawn)
    {
        return;
    }
    Pawn->SetMaxHealth(100.0f);
    Pawn->ForceMaxHealth(100.0f);
    Pawn->SetHealth(Settings.StartingHealth);
    Pawn->ForceMaxShield(100.0f);
    Pawn->SetShield(Settings.StartingShield);
}

void FCoreAthenaBotController::ApplyGameStateModifiers(AFortPlayerPawnAthena* Pawn)
{
#if WITH_SERVER_CODE
    // What a player's new pawn gets from the match's playlist and a bot's didn't (CoreV2 #534, 7.30 CL-4834550 One Shot,
    // Playlist_Low_Squads): a bot's pawn is spawned and possessed by Core, not restarted by the game mode, and its
    // controller is a stock AAIController.
    UWorld* const World = Pawn ? Pawn->GetWorld() : nullptr;
    UObject* const GameStateObject = World ? reinterpret_cast<UObject*>(World->GetGameState()) : nullptr;
    if (!GameStateObject)
    {
        return;
    }
    // The playlist's ModifierList: its persistent gameplay effects (One Shot's ModifierDefinition_Low:
    // GE_Low_SetHealth, MaxHealth -50 from AthenaCompositeGD_Low's Low.HealthReduction, and GE_Low_SetFallImmune; both
    // bApplyToPlayerPawns). A player's pawn has them from Core's call in AFortPlayerController::Possess (#399), the
    // stripped player pawn call of AFortGameStateZone::OnAbilitySystemInterfaceReadyForPersistentGameplayEffects; an
    // AI controller's possession runs none of it. After the admin panel's starting health, which they lower: MaxHealth's
    // base set again makes its aggregator count the effect's modifier (ForceMaxHealth above set only its current value),
    // and the health comes down to it.
    AFortGameStateZone* const GameStateZone = Cast<AFortGameStateZone>(GameStateObject);
    UAbilitySystemComponent* const AbilitySystem = static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent);
    static UClass* const AbilitySystemInterfaceClass = FindObject<UClass>(nullptr, L"/Script/GameplayAbilities.AbilitySystemInterface");
    if (GameStateZone && AbilitySystem && AbilitySystemInterfaceClass && Finder::ResolvePersistentGameplayEffectsLive())
    {
        void* const PawnInterface = Natives::UObject_GetInterfaceAddress(reinterpret_cast<UObject*>(Pawn), AbilitySystemInterfaceClass);
        if (PawnInterface && GameStateZone->OnAbilitySystemInterfaceReadyForPersistentGameplayEffects(static_cast<IAbilitySystemInterface*>(PawnInterface)))
        {
            Pawn->SetMaxHealth(100.0f);
            // A raised MaxHealth (Endgame's heroes, 300: CoreV2 #746) is the playlist's full health, which a player's pawn
            // starts with; the admin panel's starting health is out of 100.
            const float MaxHealth = Pawn->GetMaxHealth();
            const float StartingHealth = Manager->GetSettings().StartingHealth;
            Pawn->SetHealth(MaxHealth > 100.0f ? StartingHealth * MaxHealth / 100.0f : StartingHealth);
            static int32_t LoggedModifiers = 0;
            if (LoggedModifiers < 2)
            {
                ++LoggedModifiers;
                UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's pawn has the game state's gameplay modifiers (health %.0f of %.0f)"), *BotName, Pawn->GetHealth(), Pawn->GetMaxHealth());
            }
        }
    }
    // The playlist's health and shield mutator (9.30 CL-7095426 Team Splashdown, Playlist_Bison_Respawn:
    // BisonMutator_HealthAndShieldSet_Respawn_C, an AFortAthenaMutator_HealthAndShield with MaxHealth 30, ForceOverride),
    // which AFortGameModeAthena::RestartPlayer's last step gives a restarted player's pawn (the game state's
    // ApplyMutatorHealthAndShield, Finder::ResolveRestartHealthAndShieldLive). A bot isn't restarted (CoreV2 #751), so
    // the step runs here once its pawn is possessed, after the admin panel's health and the modifiers, as for a player.
    // Only with such a mutator active, so other playlists, and builds before 6.01 that lack the class, call nothing.
    AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(GameStateObject);
    AAIController* const AIController = GameState && GameState->HasActiveHealthAndShieldMutator() ? Controller.Get() : nullptr;
    if (AIController && GameState->ApplyMutatorHealthAndShield(AIController))
    {
        static int32_t LoggedHealthAndShield = 0;
        if (LoggedHealthAndShield < 2)
        {
            ++LoggedHealthAndShield;
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's pawn has the playlist's health and shield mutator's values (health %.0f of %.0f, shield %.0f of %.0f)"), *BotName,
                Pawn->GetHealth(), Pawn->GetMaxHealth(), Pawn->GetShield(), Pawn->GetMaxShield());
        }
    }
    // The playlist's gravity mutator (One Shot's Mutator_Low_C), as AFortGameModeAthena::FinishRestartPlayer (0xD1A0B0)
    // gives a restarted player's pawn: the game state's answer (0xD4D100) through the pawn's SetGravityJumpMultipliers
    // (0x139B190). Passed as 0xD1A2B3..0xD1A2E4 pass it: the gravity, the vehicle gravity, the jump's Z, then the data's
    // JumpHorizontalVelocityOverride and JumpHorizontalAccelerationOverride, in that order.
    FGravityMovementData Gravity;
    if (GameState && GameState->GetMutatorGravityData(Gravity) && AFortPawn::FindStaticFunction_SetGravityJumpMultipliers())
    {
        Pawn->SetGravityJumpMultipliers(Gravity.GravityZScale, Gravity.VehicleGravityZScale, Gravity.JumpZVelocityOverride, Gravity.JumpHorizontalVelocityOverride, Gravity.JumpHorizontalAccelerationOverride);
        static int32_t LoggedGravity = 0;
        if (LoggedGravity < 2)
        {
            ++LoggedGravity;
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's pawn has the playlist's gravity (x%.3f, vehicles x%.2f, jump %.0f, %.0f, %.0f)"), *BotName, Gravity.GravityZScale, Gravity.VehicleGravityZScale,
                Gravity.JumpZVelocityOverride, Gravity.JumpHorizontalVelocityOverride, Gravity.JumpHorizontalAccelerationOverride);
        }
    }
#endif
}

void FCoreAthenaBotController::FollowSpecialEventInvincibility(AFortPlayerPawnAthena* Pawn)
{
#if WITH_SERVER_CODE
    // 7.30's concert (BP_FestivusManager) makes everyone invincible for the show with ToggleAllPlayersInvincibility(true),
    // and at its end turns it off and rifts everyone out with TeleportAllPlayers. The mutator's check (0xDE6FA0, from its
    // Tick while GamePhase is Aircraft or SafeZones) walks only World's player controllers, so a bot's pawn, possessed by
    // an AAIController, stayed damageable: the bots killed each other during the show, and a body lying dead at its end
    // (APawn::UnPossessed cleared its PlayerState) went into TeleportingPawns, every AFortPlayerPawnAthena in the PawnList.
    // The mutator's teleport step (0xDE7790) leaves an entry without an AFortPlayerStateAthena at the front without
    // removing it, so the queue stopped there; Core's respawn destroyed the body, and once the GC freed it the step read
    // the freed pawn (0xDE7800, CoreV2 #942). The bot's pawn follows the flag here as a player's does from that check.
    // Asked once: the class (7.20+) and its member don't come and go, and a lookup that fails isn't cached.
    static const bool bHasInvincibility = AFortAthenaMutator_SpecialEvent::HasPlayersAreInvincible();
    if (!Pawn || !bHasInvincibility)
    {
        return;
    }
    UWorld* const World = Pawn->GetWorld();
    AFortAthenaMutator_SpecialEvent* const SpecialEvent = AFortAthenaMutator_SpecialEvent::GetCurrent(World);
    AFortGameStateAthena* const GameState = SpecialEvent ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (!GameState || (GameState->GamePhase != EAthenaGamePhase::GetAircraft() && GameState->GamePhase != EAthenaGamePhase::GetSafeZones()))
    {
        return;
    }
    const bool bCanBeDamaged = !SpecialEvent->bPlayersAreInvincible;
    if (static_cast<bool>(Pawn->bCanBeDamaged) != bCanBeDamaged)
    {
        Pawn->bCanBeDamaged = bCanBeDamaged;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s can %s be damaged, the special event's players are %s"), *BotName, bCanBeDamaged ? L"again" : L"no longer",
            bCanBeDamaged ? L"no longer invincible" : L"invincible");
    }
#endif
}

void FCoreAthenaBotController::EnterAircraft(AFortAthenaAircraft* InAircraft, float InJumpTime, float InLatestJumpTime)
{
    BoardedAircraft = FWeakObjectPtr(reinterpret_cast<UObject*>(InAircraft));
    // The bus has left: like a player's, the warmup pawn goes (StartAircraftPhase destroys theirs) and the bot rides it.
    StopFiring();
    if (AFortPlayerPawnAthena* Pawn = GetPawn())
    {
        if (AAIController* AIController = Controller.Get())
        {
            AIController->UnPossess();
        }
        Pawn->K2_DestroyActor();
    }
    PlayerBotPawn = nullptr;
    // The warmup's pickups don't come along (ResetToStartingItems takes a player's).
    ClearInventory();
    // The Swap playlist's first loadout, given as the phase changed, before this (CoreV2 #964).
    AFortAthenaMutator_LoadoutSwap::GiveCurrentLoadoutToBot(this);
    SetTargeting(false);
    CurrentTarget = nullptr;
    WarmupRespawnTime = -1.0f;
    bWarmupGliding = false;
    if (WarmupDeaths > 0 || WarmupGlides > 0 || WarmupBrawls > 0)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s leaves the warmup island (%d new pawns there, %d glides, %d fights)"), *BotName, WarmupDeaths, WarmupGlides, WarmupBrawls);
    }
    bHasLandingSpot = false;
    bFollowingDrop = false;
    State = ECoreAthenaBotState::InAircraft;
    JumpTime = InJumpTime;
    LatestJumpTime = InLatestJumpTime;
    ThankBusDriverTime = AFortPlayerStateAthena::HasThankedBusDriver() ? -2.0f : -1.0f;
}

void FCoreAthenaBotController::Destroy()
{
    OnEndSpectating();
    StopFiring();
    if (AFortPlayerPawnAthena* Pawn = GetPawn())
    {
        Pawn->K2_DestroyActor();
    }
    if (AAIController* AIController = Controller.Get())
    {
        // Out of its team's AFortTeamInfo first (PlaceBotOnTeam put it in TeamMembers, as a player's controller is),
        // which keeps no controller that's gone: the game's RemoveFromTeam, as a player changing teams leaves theirs
        // (AttemptChangeTeamInfoForController). It also has the team's AFortTeamPrivateInfo drop the bot's entries:
        // taking the controller out of TeamMembers by hand left them, and a bot sent away from a player's squad stayed
        // on the squad bar and as a teammate marker where it had stood (CoreV2 #330). By hand where it isn't found.
        AFortPlayerStateAthena* PlayerState = GetPlayerState();
        AFortTeamInfo* TeamInfo = PlayerState ? static_cast<AFortTeamInfo*>(PlayerState->PlayerTeam) : nullptr;
        // 8.30+: RemoveFromTeam skips a bot's private info entries, which PlaceBotOnTeam added (CoreV2 #641).
        if (AFortTeamPrivateInfo* TeamPrivate = PlayerState && AFortPlayerState::HasPlayerTeamPrivate() ? static_cast<AFortTeamPrivateInfo*>(PlayerState->PlayerTeamPrivate) : nullptr)
        {
            TeamPrivate->RemovePlayerState(PlayerState);
        }
        if (TeamInfo && Finder::ResolveTeamRemoveLive())
        {
            Natives::AFortTeamInfo_RemoveFromTeam(TeamInfo, reinterpret_cast<AController*>(AIController));
        }
        // Out of the game members (and the server's team and squad maps) PlaceBotOnTeam put it in, as a leaving player.
        AFortGameModeAthena* GameMode = PlayerState ? Manager->GetGameMode() : nullptr;
        UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
        if (AFortGameStateAthena* GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr)
        {
            GameState->RemovePlayerStateFromGameMemberInfo(PlayerState);
        }
        if (TeamInfo && AFortTeamInfo::HasTeamMembers())
        {
            TArray<AController*>& Members = TeamInfo->GetMember_TeamMembers();
            for (int32_t Index = Members.Num() - 1; Index >= 0; --Index)
            {
                if (Members[Index] == reinterpret_cast<AController*>(AIController))
                {
                    Members.RemoveAt(Index);
                }
            }
        }
        DestroyController(AIController);
    }
    PlayerBotPawn = nullptr;
    State = ECoreAthenaBotState::Dead;
}

void FCoreAthenaBotController::DestroyController(AAIController* AIController)
{
    // The controller goes as any actor does, through AActor::Destroy: AController's K2_DestroyActor is empty ("do nothing,
    // disallow destroying controller from Blueprints", Controller.cpp; the shared "retn 0" in its slot on 1.8.2 and 6.21),
    // so calling it left every bot that left the match in the world, its player state in the game state's PlayerArray.
    // Destroy runs AController::Destroyed (1.8.2 0x212D8D0, 6.21 0x2597E10): with a player state, the game mode's
    // Logout(Controller), then CleanupPlayerState (PlayerState->Destroy(), which takes it out of the PlayerArray, and
    // PlayerState = nullptr); then UnPossess and the world's RemoveController.
    if (!AIController)
    {
        return;
    }
    // AFortGameModeAthena::Logout (1.8.2 0x4295F0, 6.21 0xC82A60) restarts the session when GetNumPlayers() is 0 once the
    // match has started ("FortGameModeAthena: Logout called on final player.  Restarting session."), whoever logs out.
    // GetNumPlayers counts player controllers alone, so a bot leaving a server no player is on (-CoreBotMatch, or the
    // admin panel's bot count lowered before anyone joins) would restart it. Logout has nothing else for an AI
    // controller (its player-controller branches are behind casts; AGameModeBase's is the K2_OnLogout event), so with
    // no players (or no NumPlayers to read) the player state goes first, by CleanupPlayerState's own two steps, and
    // Destroyed has no Logout to run.
    UWorld* World = AIController->GetWorld();
    AGameMode* GameMode = World && AGameMode::HasNumPlayers() ? Cast<AGameMode>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
    APlayerState* BotState = AIController->PlayerState;
    const int32_t Players = GameMode ? GameMode->GetNumPlayers() : -1;
    if (BotState && Players <= 0)
    {
        reinterpret_cast<AActor*>(BotState)->Destroy();
        AIController->PlayerState = nullptr;
    }
    const bool bDestroyed = reinterpret_cast<AActor*>(AIController)->Destroy();
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s %s (%s; %d players in the game)"), *AIController->GetName(), bDestroyed ? L"is destroyed" : L"wasn't destroyed",
        !BotState ? L"no player state" : Players <= 0 ? L"its player state destroyed first" : L"the game mode's Logout takes its player state", Players);
}

AFortInventory* FCoreAthenaBotController::SpectatorInventory()
{
#if WITH_SERVER_CODE
    if (!bSpectatorInventoryLooked)
    {
        // 8.20+: Epic's bot controller, which owns the AFortInventory a spectating player's HUD reads for the bot (the
        // world inventory of the inventory owner its controller is). Older builds give a bot a plain AAIController, which
        // owns none, and the class has no Inventory member where it isn't reflected: there is never one to look for.
        if (!AFortAthenaAIBotController::HasInventory())
        {
            bSpectatorInventoryLooked = true;
        }
        else
        {
            AAIController* const BotController = Controller.Get();
            if (BotController && reinterpret_cast<UObject*>(BotController)->IsA(AFortAthenaAIBotController::StaticClass()))
            {
                AFortAthenaAIBotController* const EpicBot = reinterpret_cast<AFortAthenaAIBotController*>(BotController);
                if (!EpicBot->Inventory)
                {
                    EpicBot->CreateInventory();
                }
                SpectatorInventoryPtr = EpicBot->Inventory;
            }
            // Latched only once there is one: the first sync can come before the controller has its world or its
            // authority, where CreateInventory makes nothing, and the next one has to try again.
            bSpectatorInventoryLooked = SpectatorInventoryPtr.Get() != nullptr;
        }
    }
#endif
    return SpectatorInventoryPtr.Get();
}

FGuid FCoreAthenaBotController::PickaxeItemGuid()
{
    if (!SpectatorPickaxeGuid.IsValid())
    {
        SpectatorPickaxeGuid = FGuid::NewGuid();
    }
    return SpectatorPickaxeGuid;
}

void FCoreAthenaBotController::SyncSpectatorInventory()
{
#if WITH_SERVER_CODE
    AFortInventory* const BotInventory = SpectatorInventory();
    if (!BotInventory)
    {
        return;
    }
    // What the bot has now: its pickaxe, each weapon by the guid the brain gave it, each healing item and each material
    // kind. A player's resource item is in its inventory once it has any of it and stays at nothing once spent, so a
    // material's guid stays once made; the brain keys the healing items by definition, which is what their guids are
    // kept for here.
    TArray<FCoreAthenaBotSpectatorItem> Wanted;
    Wanted.Reserve(WeaponList.Num() + Consumables.Num() + Throwables.Num() + 4);
    if (UFortWeaponItemDefinition* const Pickaxe = GetPickaxeWeapon())
    {
        Wanted.Add({ static_cast<UFortItemDefinition*>(Pickaxe), PickaxeItemGuid(), 1, 0 });
    }
    for (const FCoreAthenaBotWeapon& Weapon : WeaponList)
    {
        if (!Weapon.WeaponDefinition || !Weapon.ItemGuid.IsValid())
        {
            continue;
        }
        Wanted.Add({ static_cast<UFortItemDefinition*>(Weapon.WeaponDefinition), Weapon.ItemGuid, 1, Weapon.LoadedAmmo });
    }
    for (const TMap<UFortItemDefinition*, int32_t>* Stacks : { &Consumables, &Throwables })
    {
        for (const TPair<UFortItemDefinition*, int32_t>& Stack : *Stacks)
        {
            if (!Stack.Key || Stack.Value <= 0)
            {
                continue;
            }
            FGuid* const Guid = &SpectatorConsumableGuids.FindOrAdd(Stack.Key);
            if (!Guid->IsValid())
            {
                *Guid = FGuid::NewGuid();
            }
            Wanted.Add({ Stack.Key, *Guid, Stack.Value, 0 });
        }
    }
    UFortGameData* const GameData = UFortAssetManager::Get().GetGameData();
    UFortItemDefinition* const ResourceItems[3] = { GameData ? static_cast<UFortItemDefinition*>(GameData->GetWoodItemDefinition()) : nullptr,
        GameData ? static_cast<UFortItemDefinition*>(GameData->GetStoneItemDefinition()) : nullptr,
        GameData ? static_cast<UFortItemDefinition*>(GameData->GetMetalItemDefinition()) : nullptr };
    for (int32_t Kind = 0; Kind < 3; ++Kind)
    {
        if (!ResourceItems[Kind] || (Materials[Kind] <= 0 && !SpectatorMaterialGuids[Kind].IsValid()))
        {
            continue;
        }
        if (!SpectatorMaterialGuids[Kind].IsValid())
        {
            SpectatorMaterialGuids[Kind] = FGuid::NewGuid();
        }
        Wanted.Add({ ResourceItems[Kind], SpectatorMaterialGuids[Kind], Materials[Kind] > 0 ? Materials[Kind] : 0, 0 });
    }

    // What left the bot's hands leaves its inventory, as the game's own list drops it.
    for (int32_t Index = 0; Index < SpectatorItems.Num();)
    {
        const FGuid Guid = SpectatorItems[Index].Guid;
        bool bKept = false;
        for (const FCoreAthenaBotSpectatorItem& Item : Wanted)
        {
            if (Item.Guid == Guid)
            {
                bKept = true;
                break;
            }
        }
        if (bKept)
        {
            ++Index;
            continue;
        }
        BotInventory->RemoveWorldItem(BotInventory->FindWorldItem(Guid));
        SpectatorItems.RemoveAt(Index);
    }

    // What it took on goes in, and the rest is brought up to what the brain has (a stack's count, a magazine), each as
    // the game's own inventory changes an item: SetNumInStack and SetLoadedAmmo, then the local update.
    for (const FCoreAthenaBotSpectatorItem& Item : Wanted)
    {
        FCoreAthenaBotSpectatorItem* Held = nullptr;
        for (FCoreAthenaBotSpectatorItem& Other : SpectatorItems)
        {
            if (Other.Guid == Item.Guid)
            {
                Held = &Other;
                break;
            }
        }
        UFortWorldItem* WorldItem = BotInventory->FindWorldItem(Item.Guid);
        if (!WorldItem)
        {
            // A temporary item instance, its entry the guid, count and magazine the bot has, added as the item list
            // holds it (the same way the bot's startup inventory is made).
            WorldItem = Cast<UFortWorldItem>(Item.Definition->CreateTemporaryItemInstanceBP(Item.Count, -1));
            if (!WorldItem)
            {
                continue;
            }
            FFortItemEntry& Entry = WorldItem->ItemEntry;
            Entry.ItemGuid = Item.Guid;
            Entry.Count = Item.Count;
            Entry.LoadedAmmo = Item.LoadedAmmo;
            BotInventory->AddWorldItem(WorldItem);
            // A refusing inventory (no AFortInventory_InitializeExistingItem on the build, or the game turning the entry
            // down) leaves the item out and says nothing: recording it anyway would add another row on every sync.
            if (BotInventory->FindWorldItem(Item.Guid))
            {
                SpectatorItems.Add(Item);
            }
            continue;
        }
        if (!Held)
        {
            // The inventory holds the item but the mirror lost track of it (a guid the brain reused): it takes the
            // brain's count and magazine back, so the next sync compares them.
            if (WorldItem->ItemEntry.Count != Item.Count)
            {
                BotInventory->UpdateWorldItemCount(WorldItem, Item.Count);
            }
            if (WorldItem->ItemEntry.LoadedAmmo != Item.LoadedAmmo)
            {
                BotInventory->UpdateWorldItemLoadedAmmo(WorldItem, Item.LoadedAmmo);
            }
            SpectatorItems.Add(Item);
            continue;
        }
        if (Held->Count != Item.Count)
        {
            BotInventory->UpdateWorldItemCount(WorldItem, Item.Count);
            Held->Count = Item.Count;
        }
        if (Held->LoadedAmmo != Item.LoadedAmmo)
        {
            BotInventory->UpdateWorldItemLoadedAmmo(WorldItem, Item.LoadedAmmo);
            Held->LoadedAmmo = Item.LoadedAmmo;
        }
    }
    // A line so the bot's items reaching that inventory can be checked from a server log (#937).
    static int32_t Logged = 0;
    if (Logged++ < 3)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s holds %d item(s) in its own inventory (%d wood, %d stone, %d metal)"), *BotName, SpectatorItems.Num(), Materials[0], Materials[1], Materials[2]);
    }
#endif
}

void FCoreAthenaBotController::ClearSpectatorInventory()
{
#if WITH_SERVER_CODE
    // Only one this bot already has: a bot that never held anything has none to clear, and none is made for it here.
    if (AFortInventory* const BotInventory = SpectatorInventoryPtr.Get())
    {
        for (const FCoreAthenaBotSpectatorItem& Item : SpectatorItems)
        {
            BotInventory->RemoveWorldItem(BotInventory->FindWorldItem(Item.Guid));
        }
    }
    SpectatorItems.Empty();
    SpectatorConsumableGuids.Empty();
    for (int32_t Kind = 0; Kind < 3; ++Kind)
    {
        SpectatorMaterialGuids[Kind] = FGuid();
    }
    SpectatorPickaxeGuid = FGuid();
#endif
}

void FCoreAthenaBotController::ClearInventory()
{
    WeaponList.Empty();
    Ammo.Empty();
    Consumables.Empty();
    Throwables.Empty();
    Materials[0] = Materials[1] = Materials[2] = 0;
    HarvestTarget = nullptr;
    HealingItem = nullptr;
    ThrowingItem = nullptr;
    LootTarget = nullptr;
    ContainerTarget = nullptr;
    SupplyDropTarget = nullptr;
    EquippedIndex = -1;
    EquippedWeapon = nullptr;
    bPickaxeEquipped = false;
    ClearSpectatorInventory();
}

void FCoreAthenaBotController::TickWarmup(float Now, float DeltaSeconds)
{
#if WITH_SERVER_CODE
    // From 6.30 the island hurts where the game mode's bAllowDamageInWarmup says so (#452): a bot killed there by a
    // player comes back the same way, as a player does, and is no elimination. The bots' own brawl there is for show:
    // FireShot leaves out its damage while the bot is in the warmup, so no bot takes health from another bot's hit.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || Pawn->IsPendingKill() || Pawn->bIsDying || WarmupRespawnTime >= 0.0f || (Pawn->IsDead() && !Pawn->bIsDBNO))
    {
        RespawnInWarmup(Now);
        return;
    }
    if (Pawn->bCanBeDamaged && !AFortGameModeAthena::AllowsDamageInWarmup(Manager->GetGameMode()))
    {
        Pawn->bCanBeDamaged = false;
    }
    LastKnownPosition = LocationOf(Pawn);

    // Falling from a height: the glider.
    if (WarmupGlide(Now))
    {
        return;
    }

    // Hurt by someone: the bot fights back. Its shots and swings there take no health (FireShot skips the damage in
    // the warmup), so the brawl stays a show (#452).
    const float HealthShield = Pawn->GetHealth() + Pawn->GetShield();
    if (LastHealthShield >= 0.0f && HealthShield < LastHealthShield - 0.5f)
    {
        LastHurtTime = Now;
        if (AFortPlayerStateAthena* Attacker = KillerOf(reinterpret_cast<AFortPawn*>(Pawn)); Attacker && Attacker != GetPlayerState())
        {
            LastAttacker = Attacker;
            LastAttackerTime = Now;
        }
    }
    LastHealthShield = HealthShield;
    if (IsDanceStunned())
    {
        StopFiring();
        StopMoving();
        return;
    }
    if (Now - LastHurtTime < 1.0f && WarmupActivity != EWarmupActivity::Brawl)
    {
        ChooseWarmupActivity(Now, true);
    }
    else if (bWarmupArrivalHold)
    {
        // Just arrived: standing still for a few seconds, looking about a little (the Idle activity: no walking, no
        // shooting, no building). Being hurt above still starts a fight.
        bWarmupArrivalHold = false;
        WarmupActivity = EWarmupActivity::Idle;
        WarmupActivityUntil = Now + RandomRange(3.0f, 8.0f);
        NextLookAroundTime = Now + RandomRange(0.8f, 2.0f);
    }
    else if (Now >= WarmupActivityUntil)
    {
        ChooseWarmupActivity(Now, false);
    }

    switch (WarmupActivity)
    {
    case EWarmupActivity::Idle:
        // Standing about, looking around now and then.
        StopMoving();
        if (Now >= NextLookAroundTime)
        {
            NextLookAroundTime = Now + RandomRange(1.5f, 4.5f);
            const float Angle = RandomRange(0.0f, 6.2831853f);
            FaceTowards(FVector(LastKnownPosition.X + FMath::Cos(Angle) * 1000.0f, LastKnownPosition.Y + FMath::Sin(Angle) * 1000.0f, LastKnownPosition.Z + RandomRange(-150.0f, 150.0f)), Now, 2.5f);
        }
        break;
    case EWarmupActivity::Wander:
        // A short walk, then standing again.
        Wander(Now);
        if (bHasWanderGoal && Dist2D(LastKnownPosition, WanderGoal) < 250.0f)
        {
            WarmupActivityUntil = Now;
        }
        break;
    case EWarmupActivity::Emote:
        if (Now >= EmoteUntil)
        {
            StopEmote();
            WarmupActivityUntil = Now;
        }
        return;
    case EWarmupActivity::Brawl:
    {
        // A fight: a weapon from the island's floor if one lies close, then the nearest enemy close by (a bot or a
        // player), the ground game's own fighting. Its hits take no health in the warmup (#452).
        if (Now >= NextPerceptionTime)
        {
            NextPerceptionTime = Now + 0.25f;
            UpdateCurrentTarget(Now);
            AFortPawn* Target = CurrentTarget.Get();
            if (Target && (Dist2D(LocationOf(Target), LastKnownPosition) > 3500.0f || FMath::Abs(LocationOf(Target).Z - LastKnownPosition.Z) > 800.0f))
            {
                CurrentTarget = nullptr;
            }
        }
        ManageWeapon(Now);
        CheckWeaponFireResult(Now);
        if (!RangeAttack(Now))
        {
            StopFiring();
            SetTargeting(false);
            if (!(!HasUsableWeapon() && Loot(Now, 2500.0f)))
            {
                AFortPawn* Target = CurrentTarget.Get();
                if (Target && HasUsableWeapon())
                {
                    MoveTowards(LocationOf(Target), Now, 600.0f);
                }
                else if (!Loot(Now, 1200.0f))
                {
                    Wander(Now);
                }
            }
        }
        break;
    }
    }
    TryToUnstuck(Now);
    UpdateFacing(Now, DeltaSeconds);
#endif
}

void FCoreAthenaBotController::ChooseWarmupActivity(float Now, bool bFightBack)
{
#if WITH_SERVER_CODE
    // What players did on the warmup island: mostly standing about and walking a little, a dance, and every so often a
    // fight with the island's weapons (more often a bot that was hit fights back). The brawl's hits take no health
    // (#452), so it stays a show.
    StopEmote();
    if (WarmupActivity == EWarmupActivity::Brawl)
    {
        StopFiring();
        SetTargeting(false);
        CurrentTarget = nullptr;
    }
    const EWarmupActivity Previous = WarmupActivity;
    const float Roll = FMath::FRand();
    EWarmupActivity Next = bFightBack ? EWarmupActivity::Brawl
        : Roll < 0.45f ? EWarmupActivity::Idle : Roll < 0.75f ? EWarmupActivity::Wander : Roll < 0.88f ? EWarmupActivity::Emote : EWarmupActivity::Brawl;
    // Never two walks or two dances in a row: a stand between them.
    if (!bFightBack && Next == Previous && Next != EWarmupActivity::Idle)
    {
        Next = EWarmupActivity::Idle;
    }
    float Duration = Next == EWarmupActivity::Idle ? RandomRange(4.0f, 12.0f) : Next == EWarmupActivity::Wander ? RandomRange(4.0f, 9.0f) : RandomRange(20.0f, 45.0f);
    if (Next == EWarmupActivity::Emote)
    {
        StopMoving();
        const float EmoteLength = RandomRange(4.0f, 8.0f);
        if (PlayEmote(Now, EmoteLength))
        {
            Duration = EmoteLength + 0.5f;
        }
        else
        {
            Next = EWarmupActivity::Idle;
            Duration = RandomRange(4.0f, 10.0f);
        }
    }
    if (Next == EWarmupActivity::Wander)
    {
        bHasWanderGoal = false;
    }
    if (Next == EWarmupActivity::Brawl)
    {
        ++WarmupBrawls;
        if (WarmupBrawls <= 3)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s %s on the warmup island"), *BotName, bFightBack ? L"fights back" : L"looks for a fight");
        }
    }
    WarmupActivity = Next;
    WarmupActivityUntil = Now + Duration;
    NextLookAroundTime = Now + RandomRange(0.5f, 2.0f);
#endif
}

bool FCoreAthenaBotController::WarmupGlide(float Now)
{
#if WITH_SERVER_CODE
    // A player falling off the island's cliffs (or launched) opens their glider: the skydive's movement begins
    // (AFortPlayerPawnAthena::BeginSkydiving, not from the bus) and opens the parachute below its forced-deploy height
    // (SkydivingForceDeployParachuteWorldZ). The glider is the bot's loadout's.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UCharacterMovementComponent* Movement = Pawn ? static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->CharacterMovement : nullptr;
    if (!Movement)
    {
        return false;
    }
    if (Pawn->bIsSkydiving || Pawn->bIsParachuteOpen)
    {
        if (!bWarmupGliding)
        {
            bWarmupGliding = true;
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s glides on the warmup island (%s, %.0f u/s down)"), *BotName, Pawn->bIsParachuteOpen ? L"glider open" : L"skydiving",
                -static_cast<float>(static_cast<FVector>(Movement->Velocity).Z));
        }
        Pawn->UpdateBelowAutoDeployTestHeight();
        StopFiring();
        StopEmote();
        return true;
    }
    if (bWarmupGliding)
    {
        bWarmupGliding = false;
        LastHealthShield = -1.0f;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s lands from its glide at (%.0f, %.0f, %.0f)"), *BotName, LastKnownPosition.X, LastKnownPosition.Y, LastKnownPosition.Z);
    }
    constexpr uint8_t MoveFalling = 3;
    if (Movement->MovementMode != MoveFalling || static_cast<FVector>(Movement->Velocity).Z > -400.0f || Now < NextGlideCheck || !Natives::AFortPlayerPawnAthena_BeginSkydiving)
    {
        return false;
    }
    NextGlideCheck = Now + 0.2f;
    // High enough: nothing below for 12 m (a jump off a step or a ramp lands first).
    const FVector Feet(LastKnownPosition.X, LastKnownPosition.Y, LastKnownPosition.Z - 90.0f);
    if (IsBlocked(Pawn, Feet, FVector(Feet.X, Feet.Y, Feet.Z - 1200.0f)))
    {
        return false;
    }
    StopEmote();
    StopFiring();
    StopMoving();
    Pawn->BeginSkydiving(false);
    Pawn->ForceNetUpdate();
    ++WarmupGlides;
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s falls off the warmup island's heights and opens its glider (skydiving %s, glider %s)"), *BotName,
        Pawn->bIsSkydiving ? L"yes" : L"no", Pawn->bIsParachuteOpen ? L"open" : L"closed");
    return true;
#else
    return false;
#endif
}

void FCoreAthenaBotController::RespawnInWarmup(float Now)
{
#if WITH_SERVER_CODE
    // The warmup pawn is gone (fell out of the world): a new one a few seconds later at a warmup spot, with nothing but
    // the pickaxe, as the game restarts a player there (a new pawn at a FortPlayerStartWarmup). How much later is the
    // build's console variable Athena.FortAthenaPawnWarmupRespawnTime (6.21 to 11.20 have it, 2 s in 11.20 at RVA
    // 0x6405730; its reader is server code no client build has, so Core's best guess is that it is this delay). 3 s,
    // Core's, where the build has no such variable.
    static IConsoleVariable* PawnWarmupRespawnTime = IConsoleManager::Get().FindConsoleVariable(L"Athena.FortAthenaPawnWarmupRespawnTime");
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (WarmupRespawnTime < 0.0f)
    {
        WarmupRespawnTime = Now + (PawnWarmupRespawnTime ? FMath::Max(PawnWarmupRespawnTime->GetFloat(), 0.0f) : 3.0f);
        ++WarmupDeaths;
        StopFiring();
        StopEmote();
        StopMoving();
        CurrentTarget = nullptr;
        LootTarget = nullptr;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's warmup pawn is gone, a new one in a few seconds"), *BotName);
        return;
    }
    if (Now < WarmupRespawnTime)
    {
        return;
    }
    FVector Around = LastKnownPosition;
    Manager->GetWarmupSpot(Around);
    FVector Spot;
    if (!Manager->FindGroundNear(Around, 600.0f, Spot))
    {
        WarmupRespawnTime = Now + 1.0f;
        return;
    }
    WarmupRespawnTime = -1.0f;
    if (Pawn)
    {
        if (AAIController* AIController = Controller.Get())
        {
            AIController->UnPossess();
        }
        if (!Pawn->IsPendingKill())
        {
            Pawn->K2_DestroyActor();
        }
    }
    PlayerBotPawn = nullptr;
    ClearInventory();
    bWarmupGliding = false;
    LastHealthShield = -1.0f;
    LastHurtTime = -100.0f;
    LastAttacker = nullptr;
    WarmupActivity = EWarmupActivity::Idle;
    WarmupActivityUntil = Now + RandomRange(2.0f, 5.0f);
    if (SpawnPawnAt(FVector(Spot.X, Spot.Y, Spot.Z + 100.0f), RandomRange(0.0f, 360.0f), false))
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is back on the warmup island at (%.0f, %.0f, %.0f)"), *BotName, Spot.X, Spot.Y, Spot.Z);
    }
#endif
}

void FCoreAthenaBotController::AddKill(bool bVictimIsBot)
{
    ++Kills;
    if (static int32_t Logged = 0; Kills == 1 && State == ECoreAthenaBotState::Landed && Logged++ < 100)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's first elimination, %.0f s after it landed: %.0f damage done to bots and %.0f taken till then, %d shots"), *BotName, LastTickTime - LandedTime, DamageDealt, DamageTaken, ShotsFired);
    }
    // The one it was shooting at a moment ago (a teammate's or an old knock's elimination comes without a place).
    if (State == ECoreAthenaBotState::Landed && LastTickTime - LastTargetInSightTime < 3.0f)
    {
        EliminationLocation = LastSeenTargetLocation;
        EliminationLootUntil = LastTickTime + 25.0f;
        // 21.40's AIEvaluator_Global_LastKill* blackboard keys; one without a place isn't danced on.
        bDanceOnKill = true;
        LastKillPosition = LastSeenTargetLocation;
        LastKillTime = LastTickTime;
        bLastKillWasABot = bVictimIsBot;
    }
    if (AFortPlayerStateAthena* PlayerState = GetPlayerState())
    {
        PlayerState->SetKillScore(Kills);
    }
}

static bool HasDBNOAbilityActive(AFortPlayerPawnAthena* Pawn);

void FCoreAthenaBotController::AddUpdateStep(FString What, double Ms, const FCoreProcessIo& Io)
{
    // The same step again this frame (a shotgun's pellets, two pieces of a box) adds up.
    for (FUpdateStep& Step : UpdateSteps)
    {
        if (Step.What.Equals(What, ESearchCase::CaseSensitive))
        {
            Step.Ms += Ms;
            Step.Io.ReadBytes += Io.ReadBytes;
            Step.Io.PageFaults += Io.PageFaults;
            return;
        }
    }
    if (UpdateSteps.Num() < 16)
    {
        UpdateSteps.Add({ MoveTemp(What), Ms, Io });
    }
}

void FCoreAthenaBotController::LogSlowUpdate(double UpdateMs, const FCoreProcessIo& Io) const
{
    // #427: the reporter's endgame hitches (6.20, the game on a hard drive) were single bots' updates of 0.25 to 1 s right
    // as one equipped a picked-up weapon, started a bandage, built or broke a piece; another PC took 40 to 78 ms for such
    // a piece. The line names the steps that took the time and what each read from the game's files (a synchronous load
    // reads them).
    TArray<FUpdateStep> Steps = UpdateSteps;
    Algo::StableSort(Steps, [](const FUpdateStep& A, const FUpdateStep& B) { return A.Ms > B.Ms; });
    FString Listed;
    double StepsMs = 0.0;
    for (int32_t Index = 0; Index < Steps.Num(); ++Index)
    {
        StepsMs += Steps[Index].Ms;
        if (Index < 4)
        {
            Listed += FString::Printf(L"%s%s %.0f ms (%.1f MB, %llu faults)", Listed.IsEmpty() ? L"" : L", ", *Steps[Index].What, Steps[Index].Ms,
                static_cast<double>(Steps[Index].Io.ReadBytes) / (1024.0 * 1024.0), Steps[Index].Io.PageFaults);
        }
    }
    static constexpr const wchar_t* StateNames[] = { L"warmup", L"in the aircraft", L"skydiving", L"landed", L"out" };
    const size_t StateIndex = static_cast<size_t>(State);
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's update took %.0f ms, its steps %.1f MB read from files and %llu page faults (%s, goal %s): %s%sthe rest %.0f ms"), *BotName, UpdateMs,
        static_cast<double>(Io.ReadBytes) / (1024.0 * 1024.0), Io.PageFaults, StateIndex < UE_ARRAY_COUNT(StateNames) ? StateNames[StateIndex] : L"?", GoalName(Goal), *Listed, Listed.IsEmpty() ? L"" : L"; ",
        FMath::Max(UpdateMs - StepsMs, 0.0));
}

void FCoreAthenaBotController::Tick(float Now, float DeltaSeconds)
{
#if WITH_SERVER_CODE
    LastTickTime = Now;
    TakeTeamScore();
    AFortPlayerPawnAthena* Pawn = GetPawn();
    // A held fire cue whose trigger time ran out, whatever the bot went on to do.
    if (!FireCueTag.IsNone() && Now >= FireCueUntil)
    {
        RemoveWeaponFireCue();
    }
    // An evasive crouch whose time ran out, or whose fight is over (EvasiveManeuvers didn't run last frame: no target in
    // sight, the storm, a build, down, dead), ends: Epic's evaluator ends it on its timer and in OnExit.
    if (bEvasiveCrouching && (Now >= EvasiveCrouchEndTime || Now - LastEvasiveManeuverTime > 0.25f))
    {
        StopCrouch(Now);
    }
    switch (State)
    {
    case ECoreAthenaBotState::Dead:
        if (IsRespawnPending())
        {
            RespawnPlayerAfterDeath(Now);
            return;
        }
        TickSpectating(Now);
        return;
    case ECoreAthenaBotState::InAircraft:
        JumpOffBus(Now);
        return;
    case ECoreAthenaBotState::Warmup:
        TickWarmup(Now, DeltaSeconds);
        return;
    default:
        break;
    }

    // Skydiving or on the ground: the pawn's death takes the bot out of the match.
    // A downed pawn isn't dead at 0 health (AFortPawn::IsDead counts it as dead): the knock leaves it there until its DBNO
    // ability heals it, and a bleed-out is Downed's to end.
    bool bDead = !Pawn || Pawn->IsPendingKill() || Pawn->bIsDying;
    if (!bDead && !Pawn->bIsDBNO && Now >= NextDeathCheck)
    {
        NextDeathCheck = Now + 0.5f;
        bDead = Pawn->IsDead();
    }
    if (bDead)
    {
        Manager->RemoveFromAliveBots(this, GetEliminator(Pawn, Now));
        return;
    }
    FollowSpecialEventInvincibility(Pawn);
    // Put in a skydive by the game from the ground: a rift's (GA_Rift_Athena_Skydive, PlayerAbilityClasses). 21.40's
    // UFortAthenaAIBotEvaluator_FreeFalling steers whenever the pawn skydives or glides, so the bot falls as it does
    // after the bus (FreeFalling), the game opening its glider, and lands near where the rift took it up.
    if (State == ECoreAthenaBotState::Landed && (Pawn->bIsSkydiving || Pawn->bIsParachuteOpen))
    {
        BeginFreeFalling(Now);
    }
    if (State == ECoreAthenaBotState::Skydiving)
    {
        FreeFalling(Now);
        // The storm hurts a skydiver as it does anyone outside the circle (only the distance across the map counts).
        TakeStormDamage(Now);
        return;
    }

    LastKnownPosition = LocationOf(Pawn);
    if (!bRegisteredInvoker && Manager->HasNavigation())
    {
        // 8.30's bots are their own navigation invokers: the navmesh is generated around them.
        bRegisteredInvoker = true;
        UAthenaNavSystem::RegisterNavigationInvoker(reinterpret_cast<AActor*>(Pawn));
    }
    TickHealOverTime(Now);
    // Hurt (by an enemy: the storm's damage outside the circle doesn't count) puts the bot in a fight for a while.
    {
        FVector Center;
        float Radius = 0.0f;
        const bool bOutside = Manager->GetCurrentSafeZone(Center, Radius) && Dist2D(LastKnownPosition, Center) > Radius;
        const float HealthShield = Pawn->GetHealth() + Pawn->GetShield();
        // One healing or out for a revive in the storm loses more than the storm takes when it is shot: that breaks it off as
        // elsewhere.
        const bool bShotInStorm = bOutside && ((HealingItem && bHealingInStorm) || RevivePlayer.Get()) && LastHealthShield - HealthShield > Manager->GetStormDamagePerSecond(Pawn) + 1.0f;
        if (LastHealthShield >= 0.0f && HealthShield < LastHealthShield - 0.5f && (!bOutside || bShotInStorm))
        {
            LastHurtTime = Now;
        }
        if (LastHealthShield >= 0.0f && HealthShield < LastHealthShield - 0.5f)
        {
            if (AFortPlayerStateAthena* Attacker = KillerOf(reinterpret_cast<AFortPawn*>(Pawn)); Attacker && Attacker != GetPlayerState())
            {
                LastAttacker = Attacker;
                LastAttackerTime = Now;
                if (!bOutside)
                {
                    DamageTaken += LastHealthShield - HealthShield;
                    if (FCoreAthenaBotController* const Shooter = Manager->FindBot(reinterpret_cast<UObject*>(Attacker)))
                    {
                        Shooter->NoteHit(this, LastHealthShield - HealthShield, Now);
                    }
                }
                // Shot by an enemy in sight: a piece goes up towards the shooter once the last defensive build is old
                // enough (DefensiveBuilding); shot by an enemy it hadn't seen, sometimes a box (Bunker's unknown threat).
                AFortPawn* AttackerPawn = reinterpret_cast<AFortPawn*>(Attacker->GetCurrentPawn());
                UnderFireEndTime = bOutside ? 0.0f : Now + 1.5f;
                if (!bOutside && !Pawn->bIsDBNO && !DefensiveBuilding(Now, AttackerPawn, L"is shot by", true) && AttackerPawn && AttackerPawn != CurrentTarget.Get() && AttackerPawn != LastSeenTarget.Get())
                {
                    Bunker(Now, AttackerPawn, true);
                }
            }
        }
        // Hit in mid-jump, or with the shooter hidden for that moment, it couldn't build: asked again (each half second,
        // NextUnderFireBuildTime) for a moment after the hit.
        else if (Now < UnderFireEndTime && Now >= NextUnderFireBuildTime && !bOutside && !Pawn->bIsDBNO)
        {
            AFortPlayerStateAthena* const Attacker = LastAttacker.Get();
            AFortPawn* const AttackerPawn = Attacker ? reinterpret_cast<AFortPawn*>(Attacker->GetCurrentPawn()) : nullptr;
            if (AttackerPawn && !AttackerPawn->bIsDying && DefensiveBuilding(Now, AttackerPawn, L"was shot by", true))
            {
                UnderFireEndTime = 0.0f;
            }
        }
        LastHealthShield = HealthShield;
    }
    // Down (squads): crawling to a teammate, bleeding out, or eliminated with the team.
    if (Pawn->bIsDBNO)
    {
        if (DBNOStartedAt <= 0.0f)
        {
            // Downed by the game (a player's hit: AFortPlayerPawnAthena's DBNO handling), not by Core's EnterDBNO.
            AFortPlayerStateAthena* Knocker = KillerOf(reinterpret_cast<AFortPawn*>(Pawn));
            Knocker = Knocker && Knocker != GetPlayerState() ? Knocker : LastAttacker.Get();
            OnEnteredDBNO(Knocker, Now, false);
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is down (DBNO, the game's)%s, %.0f health, the DBNO ability %s"), *BotName,
                *(Knocker ? L", knocked by " + Knocker->GetPlayerName() : FString()), Pawn->GetHealth(), HasDBNOAbilityActive(Pawn) ? L"active" : L"not active yet");
        }
        Downed(Now);
        UpdateFacing(Now, DeltaSeconds);
        TakeStormDamage(Now);
        return;
    }
    if (DBNOStartedAt > 0.0f)
    {
        // Up again without a bot's revive: a player teammate revived it (a bot on a player's team).
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is back up (revived by a player), %.0f health"), *BotName, Pawn->GetHealth());
        OnRevived();
    }
    // A boogie bomb's dance: the bot neither moves nor shoots until it ends (the ability's own effect stops the pawn).
    if (const bool bStunned = IsDanceStunned(); bStunned || bDanceStunned)
    {
        if (bStunned != bDanceStunned)
        {
            bDanceStunned = bStunned;
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s %s a boogie bomb's dance"), *BotName, bStunned ? L"is caught in" : L"is free of");
        }
        if (bStunned)
        {
            StopFiring();
            StopMoving();
            CancelHeal();
            TakeStormDamage(Now);
            return;
        }
    }
    if (Now >= NextPerceptionTime)
    {
        // Spread over the frames by the bot's index, so twenty bots in the last circle don't all trace in one frame.
        NextPerceptionTime = Now + 0.25f + (NextPerceptionTime <= 0.0f ? static_cast<float>(BotIndex % 8) * 0.033f : 0.0f);
        const double PerceptionStarted = FPlatformTime::Seconds();
        UpdateCurrentTarget(Now);
        Manager->AddPerceptionTime(FPlatformTime::Seconds() - PerceptionStarted);
    }
    if (HealingItem && ShouldBreakOffHeal())
    {
        CancelHeal();
    }
    if (bDanceOnKill && !IsInCombat(Now) && !HealingItem)
    {
        // 21.40's UFortAthenaAIBotEvaluator_DanceOnKill::Evaluate (0x1535A30F0).
        const FCoreAthenaBotEmoteSkills& Skills = AIBotSkills.Emotes;
        bDanceOnKill = false;
        if (Now - LastDanceOnKillRollTime >= Skills.DanceOnKillMinTime && Now - LastKillTime <= Skills.DanceOnKillMaxTime && (LastKillPosition - LocationOf(GetPawn())).Size() <= Skills.DanceOnKillMaxDistance)
        {
            LastDanceOnKillRollTime = Now;
            if (FMath::FRand() < (bLastKillWasABot ? Skills.DanceOnKillChanceToDanceOnBots : Skills.DanceOnKillChanceToDanceOnPlayers))
            {
                DanceOnKillUntil = Now + 1.5f;
            }
        }
    }
    const bool bAvoidingProjectile = AvoidProjectiles(Now);
    if (Now < DanceOnKillUntil)
    {
        // It stops first (PlayEmote refuses a moving bot).
        if (bAvoidingProjectile || IsInCombat(Now) || HealingItem || PlayEmote(Now, 3.0f))
        {
            DanceOnKillUntil = 0.0f;
        }
        else
        {
            return;
        }
    }
    if (Now < EmoteUntil && !bAvoidingProjectile)
    {
        if (!IsInCombat(Now))
        {
            return;
        }
    }
    StopEmote();
    if (HarvestTarget.Get() && IsFighting(Now))
    {
        StopHarvesting();
    }
    // A revive under way stops first if an enemy turned up (ReviveTeammate lets go of it then), so the bot fights with its
    // weapons in hand. Mid-revive its hands are on the interaction: no reload, no weapon change (CoreV2 #287).
    if (IsReviving() && (IsUnderThreat(Now) || (!ReviveTarget && !RevivePlayer.Get())))
    {
        ReviveTeammate(Now);
        if (IsReviving())
        {
            EndReviveInteraction();
            ReviveDoneAt = 0.0f;
        }
    }
    if (!HealingItem && !ThrowingItem && !HarvestTarget.Get() && !IsReviving())
    {
        ManageWeapon(Now);
        CheckWeaponFireResult(Now);
    }
    const wchar_t* Intent = L"attack";
    HeldFireReason = nullptr;
    const double DecisionStarted = FPlatformTime::Seconds();
    // The storm closing in: a heal goes on while there is time left for it and the way in (it stood still in the storm for a
    // medkit's 10 s), or where it wouldn't get out alive without (NeedsHealInStorm).
    bHeadingForSafeZone = ShouldHeadForSafeZone(Now);
    if (bHeadingForSafeZone && HealingItem && !bHealingInStorm && ShouldHeadForSafeZone(FMath::Max(Now, HealUntil), SafeZoneHealSpareTime))
    {
        CancelHeal();
    }
    // Nor a build or a box to hide in (a ramp out of where it is stuck is its way to the circle, and Phoebe's storm task
    // puts up a defensive piece on the run: cleared here, it never went up).
    if (bHeadingForSafeZone)
    {
        if (!BuildQueue.bToUnstick && !BuildQueue.bOnTheRun)
        {
            ClearBuildingQueue();
        }
        HideEndTime = 0.0f;
    }
    if (bAvoidingProjectile)
    {
        Intent = L"evade";
    }
    // Mid-revive, the bot keeps at it unless an enemy is close or shooting at it.
    else if (ReviveDoneAt > 0.0f && (ReviveTarget || RevivePlayer.Get()) && !IsUnderThreat(Now) && ReviveTeammate(Now))
    {
        StopFiring();
        SetTargeting(false);
        Intent = L"revive";
    }
    else if (TickThrow(Now))
    {
        Intent = L"throw";
    }
    // Building: it stands and holds fire until the last piece is up.
    else if (TickBuildingQueue(Now))
    {
        StopFiring();
        SetTargeting(false);
        Intent = L"build";
    }
    else if (HealingItem || !RangeAttack(Now))
    {
        StopFiring();
        SetTargeting(false);
        // Healing first when safe, then loot close by (a bot without a gun arms itself before it heads for the circle: a
        // landing spot far from the first circle otherwise sent it off empty-handed). In the storm, or with the storm
        // about to catch it (ShouldHeadForSafeZone), it runs before anything else. Then the goal it set out on, until it
        // is done (ChooseGoal: it turned back and forth between two of them, re-choosing each frame), and when it is,
        // the next one.
        const bool bArmed = HasUsableWeapon();
        // Over the bridge (BridgeGap) or up the ramp out (BuildWayUp) it just built, before its goal turns it off the side.
        if (ClimbBridgeLength > 0.0f && !HealingItem && ClimbRamp(Now))
        {
            Intent = L"bridge";
        }
        // A bot stuck against a tree, rock or wall breaks through it first (TryToUnstuck chose it).
        else if (bHarvestToUnstick && Harvest(Now))
        {
            Intent = L"harvest";
        }
        else if (ReviveInStorm(Now))
        {
            Intent = L"revive";
        }
        // Phoebe's tree (12.60 BT_Phoebe_Gameplay) has Can Heal before the unaware branch's Escape Storm: with no enemy known, a
        // bot on its way in drinks its shield first (Heal leaves out what there is no time for).
        else if (float StormDamage = 0.0f; bHeadingForSafeZone && (HealingItem || CurrentAlertLevel == ECoreAlertLevel::Unaware || NeedsHealInStorm(Now, StormDamage)) && Heal(Now))
        {
            Intent = L"heal";
        }
        else if (bHeadingForSafeZone && Storm(Now))
        {
            Intent = L"storm";
            SetGoal(ECoreAthenaBotGoal::Storm, Now);
        }
        else if (ReviveTeammate(Now))
        {
            Intent = L"revive";
        }
        else if (!HealingItem && EscapeArmedEnemy(Now, Intent))
        {
        }
        else if (Heal(Now))
        {
            Intent = L"heal";
        }
        // Low with nothing to heal with: healing on the floor nearby first (CoreV2 #373).
        else if (LootHealing(Now))
        {
            Intent = L"loot healing";
        }
        // In its box after an unseen enemy's shots (Bunker's HideEndTime), with nobody in sight to fight.
        else if (Now < HideEndTime)
        {
            StopMoving();
            Intent = L"bunker";
        }
        // A player of its team is out: their Reboot Card, then a Reboot Van.
        else if (!HealingItem && RebootTeammate(Now))
        {
            Intent = L"reboot";
        }
        // A player of its team close by lacks what it can spare.
        else if (!HealingItem && ShareWithTeammate(Now))
        {
            Intent = L"share";
        }
        // The mode's objective on the map (an Endgame stone), as players race for it.
        else if (GoForObjectivePickup(Now))
        {
            Intent = L"objective";
        }
        // A squad's player marked the map: the bot goes there (an unarmed one arms itself first).
        else if (bHasMapMarker && !bArmed && Loot(Now, 4000.0f))
        {
            Intent = L"loot";
        }
        else if (FollowMapMarker(Now))
        {
            Intent = L"marker";
        }
        // The spoils of the enemy it just eliminated.
        else if (LootElimination(Now))
        {
            Intent = L"loot";
        }
        // What lies within 15 m is taken on the way, whatever the goal (it stays the goal).
        else if (Loot(Now, 1500.0f) || (!bArmed && Loot(Now, 4000.0f)))
        {
            Intent = L"loot";
        }
        else if (SearchContainer(Now, bArmed ? 1500.0f : 5000.0f))
        {
            Intent = L"search";
        }
        else if (HuntJewelCarrier(Now))
        {
            Intent = L"objective";
        }
        else if (HoldCapturePoint(Now))
        {
            Intent = L"objective";
        }
        else if (FightForMascot(Now))
        {
            Intent = L"objective";
        }
        else if (SearchSupplyDrop(Now))
        {
            Intent = L"search";
        }
        // A bot that just lost sight of the enemy it was fighting goes where it last saw it for a moment, instead of
        // turning away to its loot and back when it shows again.
        else if (bArmed && LastSeenTarget.Get() && !LastSeenTarget.Get()->bIsDying && Now - LastTargetInSightTime < 3.0f && Dist2D(LastKnownPosition, LastSeenTargetLocation) > 300.0f)
        {
            Intent = L"chase";
            MoveTowards(LastSeenTargetLocation, Now, 250.0f);
        }
        // Materials by its way, before it sets off for what is farther away.
        else if (HarvestOnTheWay(Now))
        {
            Intent = L"harvest";
        }
        else
        {
            Intent = ChooseGoal(Now);
        }
        // Phoebe's tree (12.60 BT_Phoebe_Gameplay) runs the DefensiveBuilding evaluator as a service of its Storm and Loot
        // tasks while a threat is perceived: a bot running from the storm or looting (unarmed, out of ammo) with an enemy
        // in sight puts a piece up towards it now and then. DefensiveBuilding returns at once until its delay is over.
        AFortPawn* const Threat = CurrentTarget.Get();
        if (Threat && bHasVisualLineOfSightOnTarget && Now >= NextDefensiveBuildTime && !Threat->bIsDying)
        {
            const bool bStorm = FCString::Strcmp(Intent, L"storm") == 0;
            if (bStorm || FCString::Strcmp(Intent, L"loot") == 0 || FCString::Strcmp(Intent, L"loot healing") == 0 || FCString::Strcmp(Intent, L"search") == 0)
            {
                DefensiveBuilding(Now, Threat, bStorm ? L"runs from the storm with" : L"loots with");
            }
        }
        // A break-through Loot or SearchContainer started just now (BreakDownFromRoof: the bot is on a roof over its
        // loot) is kept for the next frame's Harvest. Stopped here, it was started again the next frame, every frame:
        // the bot stood on the roof for minutes, logging the break-through each frame (#319).
        const bool bBreakThroughStarted = bHarvestToUnstick && HarvestTargetTime == Now;
        if (HarvestTarget.Get() && FCString::Strcmp(Intent, L"harvest") != 0 && !bBreakThroughStarted)
        {
            StopHarvesting();
        }
    }
    // A slow decision (a hitch in the summary) is named, with what the bot was doing.
    if (const double DecisionMs = (FPlatformTime::Seconds() - DecisionStarted) * 1000.0; DecisionMs > 50.0)
    {
        static int32_t LoggedSlow = 0;
        if (LoggedSlow++ < 30)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's decision took %.0f ms (%s, goal %s, %.0f m from where it is going)"), *BotName, DecisionMs, Intent, GoalName(Goal), bHasMoveGoal ? Dist2D(LastKnownPosition, MoveGoal) / 100.0f : 0.0f);
        }
    }
    LogHeldFire(Now, Intent);
    TryToUnstuck(Now);
    UpdateFacing(Now, DeltaSeconds);
    TakeStormDamage(Now);
    if (!bLoggedMovement && LandedTime > 0.0f && Now - LandedTime > 6.0f)
    {
        bLoggedMovement = true;
        LogMovementDiagnostics();
    }

    if (Now >= NextLogTime)
    {
        NextLogTime = Now + 20.0f;
        AFortPawn* Target = CurrentTarget.Get();
        UCharacterMovementComponent* Movement = static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->CharacterMovement;
        const FVector Velocity = Movement ? static_cast<FVector>(Movement->Velocity) : FVector();
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s at (%.0f, %.0f, %.0f) %ss, speed %.0f (max %.0f), mode %d, style %d, %s: %.0f health, %.0f shield, %d weapons, holding %s (%d loaded), target %s%s, %d shots (%d the game's), %d searched, %d jumps, %d doors, %d reloads, %d weapon changes, %d heals (%d healing items), %d swings, %d/%d/%d materials, %d shots stopped by walls, %d goal changes, %d POIs reached, %d hunts, %d bots let be, %d evasive crouches, %d evasive jumps, %d builds (%d pieces), %d harvests on the way"), *BotName,
            LastKnownPosition.X, LastKnownPosition.Y, LastKnownPosition.Z, Intent, Velocity.Size(), MaxSpeedOf(Movement), Movement ? static_cast<int32_t>(Movement->MovementMode) : -1, static_cast<int32_t>(Pawn->CurrentMovementStyle),
            *(bPathFollowing ? FString::Printf(L"on a path (%d paths, %d failed)", PathRequests, PathFailures) : FString::Printf(L"steering (%d paths, %d failed, %s)", PathRequests, PathFailures, SteerReason)), Pawn->GetHealth(), Pawn->GetShield(),
            WeaponList.Num(), EquippedWeapon.Get() ? *NameOf(static_cast<UFortWeaponItemDefinition*>(EquippedWeapon.Get()->WeaponData)) : L"nothing",
            EquippedWeapon.Get() ? static_cast<int32_t>(EquippedWeapon.Get()->AmmoCount) : 0, Target ? *NameOf(Target) : L"none", bHasVisualLineOfSightOnTarget ? L" (in sight)" : L"", ShotsFired, NativeShots, ContainersSearched, Jumps, DoorsOpened, Reloads, WeaponSwitches, Heals, Consumables.Num(), Swings, Materials[0], Materials[1], Materials[2], BlockedShots, GoalChanges, POIsVisited, Hunts, BotsIgnored, EvasiveCrouches, EvasiveJumps, BuildsStarted, PiecesBuilt, HarvestsOnTheWay);
    }
#endif
}

void FCoreAthenaBotController::TakeTeamScore()
{
#if WITH_SERVER_CODE
    // The game mode's team score update (9.41 0x1137D10, every AFortGameModeAthena Tick through 0x116A180, for the
    // playlist's ScoringRule 3 or 6) ranks the teams by their CurrentTeamScore and, where a team's score or place changed,
    // gives them to its members' player states, then keeps them on the team info as PrevTeamScore and PrevPlacement. It
    // only writes members whose controller is an AFortPlayerControllerAthena (9.41 0x11681B9; 11.21 0x138FB69 still),
    // and Core's bots have AI controllers, so their TeamScore stayed 0. Wick's Bounty's score bar reads each team
    // leader's TeamScore (GetWaxUI_Info, 9.41 0x1279520): a bot-led team drew no arrow, and the player's own bar stayed
    // empty while a bot teammate led. The update is intact game code that runs every tick and calls nothing a bot
    // passes through, so the bot takes the values the update kept on its team, in its own update. Before the update's
    // first write the team's are 0, as the player state's are.
    const ptrdiff_t CurrentTeamScore = Natives::AFortTeamInfoAthena_CurrentTeamScore;
    AFortPlayerStateAthena* State = CurrentTeamScore > 0 ? GetPlayerState() : nullptr;
    if (!State || !AFortPlayerStateAthena::HasTeamScore())
    {
        return;
    }
    UClass* const TeamInfoAthenaClass = AFortTeamInfoAthena::StaticClass();
    const AFortTeamInfo* Team = static_cast<AFortTeamInfo*>(State->PlayerTeam);
    if (!Team || !TeamInfoAthenaClass || !reinterpret_cast<const UObject*>(Team)->IsA(TeamInfoAthenaClass))
    {
        return;
    }
    // 21.40's AFortTeamInfoAthena: CurrentTeamScore, PrevTeamScore, PrevPlacement, one int each (9.41 +0x398, +0x39C,
    // +0x3A0, the offsets 0x1137D10 reads and writes).
    const int32_t* const Scores = reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(Team) + CurrentTeamScore);
    const int32_t PrevTeamScore = Scores[1];
    const int32_t PrevPlacement = Scores[2];
    if (State->TeamScore != PrevTeamScore)
    {
        State->TeamScore = PrevTeamScore;
    }
    if (State->TeamScorePlacement != PrevPlacement)
    {
        State->TeamScorePlacement = PrevPlacement;
    }
#endif
}

void FCoreAthenaBotController::JumpOffBus(float Now)
{
#if WITH_SERVER_CODE
    // 21.40's UFortAthenaAIBotEvaluator_JumpOffBus: at the bot's moment along the path (EnterAircraft picked it), or
    // when the bus is about to leave the drop zone, the bot leaves the aircraft where it is, skydiving from the bus as a
    // player does (ExitAircraft's AFortPlayerPawnAthena::BeginSkydiving).
    if (ThankBusDriverTime == -2.0f)
    {
        // About a third of the bots thank the bus driver, as players do: at some moment between the bus leaving and
        // their jump.
        const float Before = FMath::Min(JumpTime, LatestJumpTime) - 0.5f;
        ThankBusDriverTime = FMath::FRand() < 0.35f && Before > Now + 1.0f ? Now + 1.0f + (Before - Now - 1.0f) * FMath::FRand() : -1.0f;
    }
    if (ThankBusDriverTime >= 0.0f && Now >= ThankBusDriverTime)
    {
        ThankBusDriverTime = -1.0f;
        ThankBusDriver();
    }
    if (Now < JumpTime && Now < LatestJumpTime)
    {
        return;
    }
    ThankBusDriverTime = -1.0f;
    AActor* Aircraft = GetAircraft();
    const FVector BusLocation = Aircraft ? LocationOf(Aircraft) : LastKnownPosition + FVector(0.0f, 0.0f, 15000.0f);
    const FVector Start(BusLocation.X + RandomRange(-300.0f, 300.0f), BusLocation.Y + RandomRange(-300.0f, 300.0f), BusLocation.Z - 500.0f);

    // Where to land: a gun near the bus's path, or a spot on the ground below it (21.40's _FreeFalling picks a POI).
    const TArray<FCoreAthenaBotLoot>& LootList = Manager->GetLoot();
    TArray<FVector> Near;
    const bool bHotDrop = Configuration::Get().bBotHotDrop && bHasHotDrop;
    for (const FCoreAthenaBotLoot& Entry : LootList)
    {
        // The landing spot the manager chose (a named location or a cluster of chests): a weapon in it, else its middle.
        const bool bInSpot = bHasLandingSpot && Dist2D(Entry.Location, LandingSpot) < LandingRadius;
        if (Entry.bWeapon && (bHasLandingSpot ? bInSpot : bHotDrop ? Dist2D(Entry.Location, HotDrop) < 8000.0f : Dist2D(Entry.Location, Start) < 20000.0f))
        {
            Near.Add(Entry.Location);
        }
    }
    // A chest is a gun too (the spot's room counts it).
    for (const FCoreAthenaBotContainer& Entry : Manager->GetContainers())
    {
        if (bHasLandingSpot && Entry.bChest && Entry.Container.Get() && Dist2D(Entry.Location, LandingSpot) < LandingRadius)
        {
            Near.Add(Entry.Location);
        }
    }
    if (Near.Num() == 0 && bHasLandingSpot)
    {
        DropTarget = LandingSpot;
    }
    else if (Near.Num() > 0)
    {
        DropTarget = Configuration::Get().bBotHotDrop ? Near[FMath::Rand() % Near.Num()] : Manager->PickLandingGun(this, Near);
        if (Configuration::Get().bBotHotDrop && !bHasHotDrop)
        {
            HotDrop = DropTarget;
            bHasHotDrop = true;
        }
    }
    else if (!Manager->FindGroundNear(Start, 15000.0f, DropTarget))
    {
        DropTarget = FVector(Start.X, Start.Y, 0.0f);
    }
    if (!SpawnPawnAt(Start, RandomRange(0.0f, 360.0f), true))
    {
        JumpTime = Now + 1.0f;
        LatestJumpTime = FMath::Max(LatestJumpTime, Now + 1.0f);
        return;
    }
    State = ECoreAthenaBotState::Skydiving;
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s jumps from the bus at (%.0f, %.0f, %.0f) towards (%.0f, %.0f) %.0f m away (skydiving %s)"), *BotName, Start.X, Start.Y, Start.Z,
        DropTarget.X, DropTarget.Y, Dist2D(Start, DropTarget) / 100.0f, Pawn && Pawn->bIsSkydiving ? L"yes" : L"no");
    NextLogTime = Now + 3.0f;
    LandedTime = 0.0f;
    FallLowestZTime = 0.0f;
    bLeavingVortex = false;
    HeldInAirCount = 0;
#endif
}

void FCoreAthenaBotController::ThankBusDriver()
{
#if WITH_SERVER_CODE
    // AFortPlayerControllerAthena::ServerThankBusDriver_Implementation (5.30 0xC289A0): the controller's PlayerState, when
    // it is an AFortPlayerStateAthena, gets bThankedBusDriver. Replicated, it shows in every client's feed
    // (OnRep_ThankedBusDriver). The bot's controller is an AAIController, so the RPC itself can't run on it.
    AFortPlayerStateAthena* PlayerState = GetPlayerState();
    if (!AFortPlayerStateAthena::HasThankedBusDriver() || !PlayerState || PlayerState->bThankedBusDriver)
    {
        return;
    }
    PlayerState->bThankedBusDriver = true;
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s thanks the bus driver"), *BotName);
#endif
}

void FCoreAthenaBotController::BeginFreeFalling(float Now)
{
#if WITH_SERVER_CODE
    // The game's skydive began while the bot walked (a rift's): what it was doing on the ground stops, and it comes down
    // on the ground near where it went up, as a respawn's skydive does (RespawnPlayerAfterDeath).
    AFortPlayerPawnAthena* Pawn = GetPawn();
    const FVector Location = LocationOf(Pawn);
    StopFiring();
    StopMoving();
    CancelHeal();
    if (!Manager->FindGroundNear(Location, 3000.0f, DropTarget))
    {
        DropTarget = FVector(Location.X, Location.Y, LastKnownPosition.Z);
    }
    State = ECoreAthenaBotState::Skydiving;
    ClimbEndTime = 0.0f;
    ClimbBridgeLength = 0.0f;
    LastKnownPosition = Location;
    LandedTime = 0.0f;
    FallLowestZTime = 0.0f;
    bLeavingVortex = false;
    bDiving = false;
    HeldInAirCount = 0;
    NextLogTime = Now + 3.0f;
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is put in a skydive at (%.0f, %.0f, %.0f) (glider %s) and comes down at (%.0f, %.0f, %.0f)"), *BotName, Location.X, Location.Y,
        Location.Z, Pawn->bIsParachuteOpen ? L"open" : L"closed", DropTarget.X, DropTarget.Y, DropTarget.Z);
#endif
}

void FCoreAthenaBotController::FreeFalling(float Now)
{
#if WITH_SERVER_CODE
    // 21.40's UFortAthenaAIBotEvaluator_FreeFalling: steer towards the landing spot while skydiving and under the
    // parachute, until the pawn walks.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    const FVector Location = LocationOf(Pawn);
    LastKnownPosition = Location;
    Pawn->UpdateBelowAutoDeployTestHeight();

    // What holds the pawn up in the air, before it steers (both move its destination). From 6.00 the cube's vortex under
    // the floating island lifts a pawn in it: its funnel puts the pawn in the vortex (AFortPlayerPawn::IsInVortex), where
    // the movement's gravity turns the glider's fall into a climb (6.10 0x10431D0: the vortex's own control params, and
    // VortexParams' gravity floor below them), and its top takes it out again, to glide down into it again. A player
    // rides it up to the island or steers out of it. A bot whose landing spot lay under the island gave no input over its
    // spot and bobbed at the funnel's top under its glider until it won the match (#417's log: two bots on 6.10 at Z 6900
    // and 7900, their height swinging 1 m either way, -680 to 500 u/s, one for 20 minutes). As 21.40's _FreeFalling does
    // in a sky tube (ComputeDestinationInSkyTube), the bot lands past the vortex instead.
    if (Pawn->IsInVortex() && !bLeavingVortex)
    {
        ComputeDestinationInVortex(Location);
        FallLowestZ = Location.Z;
        FallLowestZTime = Now;
    }
    // Anything else that keeps it up: a fall that hasn't gone 3 m lower in 15 s (30 s while it leaves a vortex) lands
    // elsewhere (21.40's SkyTubeDivingStuckTimeThreshold for a sky tube). A skydive drops 12 m a second, a glider 5.
    if (FallLowestZTime <= 0.0f || Location.Z < FallLowestZ - 300.0f)
    {
        FallLowestZ = Location.Z;
        FallLowestZTime = Now;
    }
    else if (Now - FallLowestZTime > (bLeavingVortex ? 30.0f : 15.0f))
    {
        ComputeDestinationWhenStuck(Now, Location);
    }

    const FVector Direction = Direction2D(Location, DropTarget);
    const float Distance = Dist2D(Location, DropTarget);
    // A player dives at their spot. The skydive's fast fall is its active air control (UFortMovementComp_CharacterAthena's
    // SkydivingControlParamsActive: terminal velocity 6000 and lateral speed 2400 against the passive 1200 and 1200 on
    // 3.1, rows Default.SkydivingControlActive.*), which the movement uses (3.1 0x9B6340, 0x9C0110) while the pawn's
    // input acceleration points down (its Z below -0.1) and along the controller's view (the dot of the two directions
    // above 0.4). A player's input follows the camera, pitched down. A bot looks at its spot (AAIController keeps a
    // focal point's pitch at 0) and its input is that heading tilted down; above the spot, mostly down with a little of
    // the heading, which keeps the dot over 0.4.
    const float Height = Location.Z - DropTarget.Z;
    const bool bWantsDive = Pawn->bIsSkydiving && !Pawn->bIsParachuteOpen;
    // Under the glider, 12.10's UFortAthenaBTTask_Glide::TickTask (0xffff80090ef9db80) steers at the destination plus its
    // GlideDestinationNoise all the way down: every GliderNoiseMinDelay to GliderNoiseMaxDelay seconds a new offset, a
    // random way round and up to GliderNoiseMaxDistance out (AI_skill_phoebe_bot_movement; 11.11's rows: 3 s, 8 s, 10 m).
    // Core gave no input within 3 m of its spot: a bot that got over its spot in the skydive hung still under its glider
    // until it landed (CoreV2 #1034).
    const bool bGliding = Pawn->bIsParachuteOpen;
    if (bGliding && Now >= GlideNoiseTime)
    {
        GlideNoiseTime = Now + RandomRange(PhoebeSkillSetValue(L"Phoebe.Skill.Movement.GliderNoiseMinDelay", AIBotSkills.SkillLevel, { 3.0f, 3.0f, 3.0f, 3.0f, 3.0f, 3.0f, 3.0f, 3.0f, 3.0f }),
            PhoebeSkillSetValue(L"Phoebe.Skill.Movement.GliderNoiseMaxDelay", AIBotSkills.SkillLevel, { 8.0f, 8.0f, 8.0f, 8.0f, 8.0f, 8.0f, 8.0f, 8.0f, 8.0f }));
        const float NoiseAngle = RandomRange(0.0f, 6.2831853f);
        const float NoiseDistance = FMath::FRand() * PhoebeSkillSetValue(L"Phoebe.Skill.Movement.GliderNoiseMaxDistance", AIBotSkills.SkillLevel,
            { 1000.0f, 1000.0f, 1000.0f, 1000.0f, 1000.0f, 1000.0f, 1000.0f, 1000.0f, 1000.0f });
        GlideDestinationNoise = FVector(FMath::Cos(NoiseAngle) * NoiseDistance, FMath::Sin(NoiseAngle) * NoiseDistance, 0.0f);
    }
    const FVector GlideDestination = DropTarget + GlideDestinationNoise;
    const bool bSteersGlide = bGliding && Dist2D(Location, GlideDestination) > 10.0f;
    if (bSteersGlide)
    {
        DiveHeading = Direction2D(Location, GlideDestination);
    }
    else if (Distance > 300.0f)
    {
        DiveHeading = Direction;
    }
    // The view the movement reads is the controller's control rotation (8.51 0x14EC3A0, the view from 0x14EA340), which
    // AAIController turns to its focal point. The point lies 1 km ahead and follows each turn of the heading. 10 m ahead
    // and set once a second, it fell behind a bot at the skydive's 15 m/s within the second, and over the spot it stayed
    // the old way after the heading turned: the bot looked back (the dot under 0.4), took the passive control's 1200 u/s
    // for most of its fall and landed long after the players (CoreV2 #925).
    const bool bHeadingTurned = DiveHeading.SizeSquared() > 0.01f && (DiveHeading | FocalHeading) < 0.996f;
    if (AAIController* AIController = Controller.Get(); AIController && (bWantsDive != bDiving || bHeadingTurned || Now >= NextShotTime))
    {
        NextShotTime = Now + 1.0f;
        FocalHeading = DiveHeading;
        AIController->SetFocalPoint(FVector(Location.X + DiveHeading.X * 100000.0f, Location.Y + DiveHeading.Y * 100000.0f, Location.Z));
        if (bWantsDive && !bDiving)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s dives at %.0f m up, %.0f m from its spot"), *BotName, Height / 100.0f, Distance / 100.0f);
        }
        bDiving = bWantsDive;
    }
    if (bWantsDive && DiveHeading.SizeSquared() > 0.01f)
    {
        FVector Dive = Distance > 300.0f ? FVector(DiveHeading.X * 0.8f, DiveHeading.Y * 0.8f, -0.6f) : FVector(DiveHeading.X * 0.5f, DiveHeading.Y * 0.5f, -0.87f);
        Dive = Dive * (1.0f / Dive.Size());
        Pawn->AddMovementInput(Dive, 1.0f, true);
    }
    else if (bSteersGlide)
    {
        Pawn->AddMovementInput(DiveHeading, 1.0f, true);
    }
    else if (!bGliding && Distance > 300.0f)
    {
        Pawn->AddMovementInput(Direction, 1.0f, true);
    }

    UCharacterMovementComponent* Movement = static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->CharacterMovement;
    const bool bWalking = Movement && Movement->MovementMode == MoveWalking;
    if (Now >= NextLogTime)
    {
        NextLogTime = Now + 5.0f;
        AAIController* AIController = Controller.Get();
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s falls at (%.0f, %.0f, %.0f), %.0f m from its spot, %.0f u/s down, view pitch %.0f (skydiving %s, parachute %s, movement %d%s, %.0f s since it last came 3 m lower)"), *BotName, Location.X, Location.Y, Location.Z,
            Distance / 100.0f, Movement ? -static_cast<float>(static_cast<FVector>(Movement->Velocity).Z) : 0.0f, AIController ? static_cast<FRotator>(AIController->ControlRotation).Pitch : 0.0f,
            Pawn->bIsSkydiving ? L"yes" : L"no", Pawn->bIsParachuteOpen ? L"open" : L"closed", Movement ? static_cast<int32_t>(Movement->MovementMode) : -1,
            Pawn->IsInVortex() ? L", in a vortex" : L"", Now - FallLowestZTime);
    }
    if (bWalking && !Pawn->bIsSkydiving && !Pawn->bIsParachuteOpen)
    {
        if (LandedTime <= 0.0f)
        {
            LandedTime = Now;
        }
        if (Now - LandedTime > 0.5f)
        {
            State = ECoreAthenaBotState::Landed;
            NextLogTime = Now + 5.0f;
            bDiving = false;
            bHasFacingYaw = false;
            bLeavingVortex = false;
            FallLowestZTime = 0.0f;
            HeldInAirCount = 0;
            if (!EquippedWeapon.Get())
            {
                EquipPickaxe();
                if (WeaponList.Num() > 0)
                {
                    EquipWeapon(BestWeaponIndex());
                }
            }
            Pawn->ForceNetUpdate();
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s lands at (%.0f, %.0f, %.0f), %.0f m from its spot"), *BotName, Location.X, Location.Y, Location.Z, Distance / 100.0f);
        }
    }
    else
    {
        LandedTime = 0.0f;
    }
#endif
}

void FCoreAthenaBotController::ComputeDestinationInVortex(const FVector& Location)
{
#if WITH_SERVER_CODE
    // The vortex's axis is its zone's (AFortAthenaLowGravZone: BGA_DudeBro_Area_Effect_C's funnel is a cone round it,
    // 74 m round at its top). The bot lands 90 m out from it, straight away from it (the game takes the pawn out of the
    // vortex as it crosses the funnel's side), or 150 m on along its heading when no zone is near or it is on the axis.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    FVector Axis = Location;
    float AxisDistance = 30000.0f;
    bool bHasAxis = false;
    if (UClass* ZoneClass = AFortAthenaLowGravZone::StaticClass())
    {
        for (AActor* Zone : UGameplayStatics::GetAllActorsOfClass(Pawn, ZoneClass))
        {
            const FVector ZoneLocation = LocationOf(Zone);
            if (Zone && !Zone->IsPendingKill() && Dist2D(ZoneLocation, Location) < AxisDistance)
            {
                AxisDistance = Dist2D(ZoneLocation, Location);
                Axis = ZoneLocation;
                bHasAxis = true;
            }
        }
    }
    const bool bAwayFromAxis = bHasAxis && AxisDistance > 100.0f;
    const FVector Away = bAwayFromAxis ? Direction2D(Axis, Location) : DiveHeading.SizeSquared() > 0.01f ? DiveHeading : FVector(1.0f, 0.0f, 0.0f);
    const FVector From = bAwayFromAxis ? Axis : Location;
    const float Out = bAwayFromAxis ? FMath::Max(9000.0f, AxisDistance + 3000.0f) : 15000.0f;
    const FVector Past(From.X + Away.X * Out, From.Y + Away.Y * Out, Location.Z);
    if (!Manager->FindGroundNear(Past, 300.0f, DropTarget))
    {
        DropTarget = FVector(Past.X, Past.Y, DropTarget.Z);
    }
    bLeavingVortex = true;
    const FVortexParams Floor = AFortPlayerPawn::HasVortexParams() ? static_cast<FVortexParams>(Pawn->VortexParams) : FVortexParams{};
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is in a vortex at (%.0f, %.0f, %.0f), %s (its gravity floor %.0f to %.0f, gravity x%.1f), and lands past it at (%.0f, %.0f, %.0f)"), *BotName,
        Location.X, Location.Y, Location.Z, *(bHasAxis ? FString::Printf(L"%.0f m from its axis at (%.0f, %.0f, %.0f)", AxisDistance / 100.0f, Axis.X, Axis.Y, Axis.Z) : FString(L"no zone near")),
        Floor.GravityFloorAltitude, Floor.GravityFloorAltitude + Floor.GravityFloorWidth, Floor.GravityFloorGravityScalar, DropTarget.X, DropTarget.Y, DropTarget.Z);
#endif
}

void FCoreAthenaBotController::ComputeDestinationWhenStuck(float Now, const FVector& Location)
{
#if WITH_SERVER_CODE
    // Held up in the air: the bot lands 60 m off instead, along its heading, and a quarter turn further each time it is
    // held again, so it doesn't head back into what held it.
    ++HeldInAirCount;
    const FVector Heading = DiveHeading.SizeSquared() > 0.01f ? DiveHeading : FVector(1.0f, 0.0f, 0.0f);
    const FVector Away = HeldInAirCount > 1 ? RotateYaw(Heading, 90.0f) : Heading;
    const FVector Far(Location.X + Away.X * 6000.0f, Location.Y + Away.Y * 6000.0f, Location.Z);
    const FVector Previous = DropTarget;
    if (!Manager->FindGroundNear(Far, 1000.0f, DropTarget))
    {
        DropTarget = FVector(Far.X, Far.Y, DropTarget.Z);
    }
    FallLowestZ = Location.Z;
    FallLowestZTime = Now;
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s hasn't come down in %.0f s at (%.0f, %.0f, %.0f), %.0f m from its spot at (%.0f, %.0f, %.0f) (skydiving %s, parachute %s%s): it lands at (%.0f, %.0f, %.0f) instead"), *BotName,
        bLeavingVortex ? 30.0f : 15.0f, Location.X, Location.Y, Location.Z, Dist2D(Location, Previous) / 100.0f, Previous.X, Previous.Y, Previous.Z, Pawn->bIsSkydiving ? L"yes" : L"no",
        Pawn->bIsParachuteOpen ? L"open" : L"closed", Pawn->IsInVortex() ? L", in a vortex" : L"", DropTarget.X, DropTarget.Y, DropTarget.Z);
#endif
}

void FCoreAthenaBotController::UpdateCurrentTarget(float Now)
{
#if WITH_SERVER_CODE
    // 8.30's perception (OnPerceptionSensed, an EAlertLevel state machine over sight, hearing and damage), cheaply: the
    // nearest enemies in sight range, the nearest one in line of sight first; one that hurt the bot is its target too.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    const FVector Location = LocationOf(Pawn);
    LastKnownPosition = Location;
    struct FCandidate
    {
        AFortPawn* Pawn;
        float Distance;
        bool bDowned;
    };
    TArray<FCandidate> Candidates;
    bool bHasStandingCandidate = false;
    AFortPawn* Previous = CurrentTarget.Get();
    // The sight config of its alert level (UFortAthenaAIBotAlertLevelConfig: Unaware, or AlertedAndUp once it is fighting
    // or was just hurt): an enemy comes into view within SightRadius and stays in view out to LoseSightRadius.
    const FCoreAthenaBotPerceptionSkills& Perception = AIBotSkills.Perception;
    const bool bAlerted = CurrentAlertLevel >= ECoreAlertLevel::Alerted;
    const float SightRadius = bAlerted ? Perception.AlertedSightRadius : Perception.UnawareSightRadius;
    const float LoseSightRadius = bAlerted ? Perception.AlertedLoseSightRadius : Perception.UnawareLoseSightRadius;
    const float PeripheralVisionHalfAngle = bAlerted ? Perception.AlertedPeripheralVisionHalfAngle : Perception.UnawarePeripheralVisionHalfAngle;
    // CoreV2 #452: on the warmup island a bot fights only bots. The game mode's bAllowDamageInWarmup lets players hurt
    // each other, but a bot choosing to fight a player there is Core's AI, not the game's, and the player comes back on
    // the island (GildedTyphoon_99 eliminated a player with its pickaxe in the reported log).
    const bool bWarmup = State == ECoreAthenaBotState::Warmup;
    // A teammate down: the enemies around are dealt with before the revive, other bots included, whatever the engage roll
    // (CoreV2 #373: bots let enemy bots be and walked over to revive in front of them).
    bool bTeammateDown = false;
    TArray<FCoreAthenaBotController*> SquadBots;
    TArray<AFortPlayerPawnAthena*> SquadPlayers;
    if (Manager->GetTeamSize() > 1 && State != ECoreAthenaBotState::Warmup)
    {
        SquadBots = Manager->TeammatesOf(this);
        SquadPlayers = Manager->PlayerTeammatesOf(this);
        for (FCoreAthenaBotController* Teammate : SquadBots)
        {
            bTeammateDown = bTeammateDown || (Teammate->IsDBNO() && Teammate->GetPawn());
        }
        for (AFortPlayerPawnAthena* Player : SquadPlayers)
        {
            bTeammateDown = bTeammateDown || (Player && Player->bIsDBNO);
        }
    }
    for (const TWeakObjectPtr<AFortPawn>& Weak : Manager->GetEnemyPawns())
    {
        AFortPawn* Other = Weak.Get();
        if (!Other || reinterpret_cast<AFortPlayerPawnAthena*>(Other) == Pawn || Other->bIsDying || Other->IsPendingKill() || Manager->TeamOfPawn(Other) == Team)
        {
            continue;
        }
        if (bWarmup && !FCoreAthenaBotManager::IsBotPawn(reinterpret_cast<const UObject*>(Other)))
        {
            continue;
        }
        const float Distance = (LocationOf(Other) - Location).Size();
        if (Distance > (Other == Previous ? LoseSightRadius : SightRadius))
        {
            continue;
        }
        // Seen only inside its view cone, as 8.30's sight sense sees (UAISenseConfig_Sight's peripheral angle): it spotted
        // and turned on enemies behind it at once (CoreV2 #938). The enemy it is fighting stays perceived, and whoever
        // hurts it is found by the damage check below.
        if (bHasFacingYaw && Other != Previous && Distance > SightAutoSuccessRange)
        {
            const FVector ToOther = Direction2D(Location, LocationOf(Other));
            float OffAxis = FMath::Atan2(ToOther.Y, ToOther.X) * (180.0f / 3.1415926535897932f) - FacingYaw;
            OffAxis = FMath::Abs(FMath::Fmod(OffAxis + 540.0f, 360.0f) - 180.0f);
            if (ToOther.SizeSquared() > 0.01f && OffAxis > PeripheralVisionHalfAngle)
            {
                continue;
            }
        }
        // Players come first: after the bus, a bot is passed by unless it is after this one (or the roll says fight), and
        // sorted 15 m farther than a player (on the warmup island every bot is fair game and players are left out, #452).
        FCoreAthenaBotController* OtherBot = State != ECoreAthenaBotState::Warmup ? Manager->FindBot(reinterpret_cast<UObject*>(Other)) : nullptr;
        if (OtherBot && Other != Previous && !(bTeammateDown && Distance < ReviveEngageRange) && !WillEngageBot(OtherBot, Now)
            && !IsFightingSquad(OtherBot, SquadBots, SquadPlayers, Now))
        {
            ++BotsIgnored;
            continue;
        }
        // A downed enemy is finished once nobody standing is closer (sorted 20 m farther). The enemy it is fighting
        // stays its target unless another is much closer (it turned from one to the other and back).
        const bool bDowned = Other->bIsDBNO;
        bHasStandingCandidate = bHasStandingCandidate || !bDowned;
        float Sorted = Distance + (bDowned ? 2000.0f : 0.0f) + (OtherBot ? 1500.0f : 0.0f);
        Sorted *= Other == Previous ? 0.7f : 1.0f;
        Candidates.Add({ Other, Sorted, bDowned });
    }
    // A Cube Monster (an AI pawn the game's attitude says is hostile to this bot: team Monster against the HumanPvP teams)
    // that comes close, or that is the one hitting it, is fought like an enemy (CoreV2 #446: the bots let the fiends and
    // brutes beat them). Only in a match that has such pawns (FCoreAthenaBotManager::GetMonsterPawns); a player or a
    // bot as close is still taken first (sorted MonsterThreatRange farther).
    if (State != ECoreAthenaBotState::Warmup)
    {
        const bool bRecentlyHurt = Now - LastHurtTime < 5.0f;
        for (const TWeakObjectPtr<AFortPawn>& Weak : Manager->GetMonsterPawns())
        {
            AFortPawn* Monster = Weak.Get();
            if (!Monster || Monster->bIsDying || Monster->IsPendingKill())
            {
                continue;
            }
            const float Distance = (LocationOf(Monster) - Location).Size();
            const bool bThreat = Distance <= MonsterThreatRange || (bRecentlyHurt && Distance <= SightRadius && IsLastDamagedBy(reinterpret_cast<AFortPawn*>(Pawn), Monster));
            if (!bThreat || !FCoreAthenaBotManager::IsHostileTo(reinterpret_cast<AFortPawn*>(Pawn), Monster))
            {
                continue;
            }
            bHasStandingCandidate = true;
            Candidates.Add({ Monster, (Distance + MonsterThreatRange) * (Monster == Previous ? 0.7f : 1.0f), false });
        }
    }
    // Don't thirst a knocked enemy right away: while a standing enemy is also in reach, drop a downed one the bot should
    // still be giving time (so a teammate can revive it), and fight the standing enemy (a reviver among them) instead. A
    // lone downed enemy, or one past its grace with no reviver, stays, so it is still finished eventually (CoreV2 #233).
    if (bHasStandingCandidate)
    {
        Candidates.RemoveAll([this, Now](const FCandidate& Candidate) { return Candidate.bDowned && ShouldDeferThirst(Candidate.Pawn, Now); });
    }
    Algo::StableSort(Candidates, [](const FCandidate& A, const FCandidate& B) { return A.Distance < B.Distance; });

    // Damage: the newest damager is an enemy pawn within an alerted bot's LoseSightRadius (a bot only while it is still
    // hurting this one: one that shot it a minute ago isn't hunted down across the map).
    AFortPlayerStateAthena* Attacker = KillerOf(Pawn);
    AFortPawn* AttackerPawn = nullptr;
    for (const TWeakObjectPtr<AFortPawn>& Weak : Manager->GetEnemyPawns())
    {
        AFortPawn* Other = Weak.Get();
        if (bWarmup && !FCoreAthenaBotManager::IsBotPawn(reinterpret_cast<const UObject*>(Other)))
        {
            continue;
        }
        if (Attacker && Other && reinterpret_cast<UObject*>(static_cast<APlayerState*>(Other->PlayerState)) == reinterpret_cast<UObject*>(Attacker) && Manager->TeamOfPawn(Other) != Team
            && (Now - LastHurtTime < 10.0f || !Manager->FindBot(reinterpret_cast<UObject*>(Other))))
        {
            AttackerPawn = Other;
        }
    }

    AFortPawn* NewTarget = nullptr;
    bool bInSight = false;
    const FVector Eye(Location.X, Location.Y, Location.Z + 60.0f);
    for (int32_t Index = 0; Index < Candidates.Num() && Index < 3 && !NewTarget; ++Index)
    {
        const FVector TargetLocation = LocationOf(Candidates[Index].Pawn);
        if (HasClearShot(Pawn, Eye, FVector(TargetLocation.X, TargetLocation.Y, TargetLocation.Z + 40.0f), Candidates[Index].Pawn))
        {
            NewTarget = Candidates[Index].Pawn;
            bInSight = true;
        }
    }
    if (!NewTarget && AttackerPawn && (LocationOf(AttackerPawn) - Location).Size() <= Perception.AlertedLoseSightRadius)
    {
        // Whoever hurt the bot is its target, but it only shoots once it sees them (it used to fire back through walls).
        const FVector AttackerLocation = LocationOf(AttackerPawn);
        NewTarget = AttackerPawn;
        bInSight = HasClearShot(Pawn, Eye, FVector(AttackerLocation.X, AttackerLocation.Y, AttackerLocation.Z + 40.0f), AttackerPawn);
        // Out of sight, only for 10 s after the last hit. A player's stayed the target for the rest of the match: the bot heard
        // no other player any more (FindHeardEnemy), didn't heal before it ran in (Threatened), and counted as one of the bots
        // after that player (CountBotsAfter), so with three of them nobody went to look where that player was heard.
        if (!bInSight && Now - FMath::Max(LastHurtTime, LastAttackerTime) >= 10.0f)
        {
            NewTarget = nullptr;
        }
    }

    // Out of sight behind the builds it just put up around itself, the last target isn't forgotten (RangeAttack breaks in).
    if (!NewTarget && Previous && !Previous->bIsDying && Now - LastTargetSeenTime < 15.0f && (LocationOf(Previous) - Location).Size() < 3000.0f && IsTargetBoxedIn(Previous))
    {
        NewTarget = Previous;
    }
    // Nor is one that just ducked behind cover: the bot remembers it for TargetForgetTime, while within
    // TargetForgetDistance of where it last saw it (Phoebe's ThreatLKP forget time and distance), and RangeAttack aims
    // at that spot (it forgot the enemy the moment the line of sight broke, CoreV2 #349). A downed one it is giving
    // time to (ShouldDeferThirst) is let go, as above.
    if (!NewTarget && Previous && Previous == LastSeenTarget.Get() && !Previous->bIsDying && !Previous->IsPendingKill() && Now - LastTargetInSightTime < TargetForgetTime
        && (LastSeenTargetLocation - Location).Size() <= TargetForgetDistance && (!Previous->bIsDBNO || !ShouldDeferThirst(Previous, Now)))
    {
        NewTarget = Previous;
        // For LoseSightTime after it went out of view it is still sensed where it really is (UAISense_Sight keeps the
        // stimulus that long in Phoebe's perception); its last known position only stays put after that.
        if (Now - LastTargetSensedTime < TargetLoseSightTime)
        {
            LastSeenTargetLocation = LocationOf(Previous);
        }
    }

    if (!NewTarget && (SquadBots.Num() > 0 || SquadPlayers.Num() > 0))
    {
        if (AFortPawn* const Marked = FindMarkedEnemy(SquadBots, SquadPlayers, Now); Marked && (!bTeammateDown || (LocationOf(Marked) - Location).Size() < ReviveEngageRange))
        {
            NewTarget = Marked;
            SetLastKnownPosition(Marked, LocationOf(Marked), RollWithDeviation(Perception.ThreatLKPForgetTime, Perception.ThreatLKPForgetTimeDeviation) + Perception.AdditionalMarkedEnemyLKPForgetTime,
                RollWithDeviation(Perception.ThreatLKPForgetDistance, Perception.ThreatLKPForgetDistanceDeviation) + Perception.AdditionalMarkedEnemyLKPForgetDistance, Now);
            LastTargetSeenTime = Now;
        }
    }

    if (!bInSight)
    {
        if (AFortPawn* const Heard = FindHeardEnemy(NewTarget, Now))
        {
            NewTarget = Heard;
            SetLastKnownPosition(Heard, HeardSoundLocation, RollWithDeviation(Perception.ThreatLKPForgetTime, Perception.ThreatLKPForgetTimeDeviation),
                RollWithDeviation(Perception.ThreatLKPForgetDistance, Perception.ThreatLKPForgetDistanceDeviation), Now);
        }
    }

    if (NewTarget != CurrentTarget.Get())
    {
        CurrentTarget = NewTarget;
        TargetAcquiredTime = Now;
        static int32_t LoggedSpots = 0;
        if (NewTarget && LoggedSpots++ < 100)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s spots %s %.0f m away"), *BotName, *NameOf(reinterpret_cast<AFortPlayerStateAthena*>(static_cast<APlayerState*>(NewTarget->PlayerState)) ?
                reinterpret_cast<UObject*>(static_cast<APlayerState*>(NewTarget->PlayerState)) : reinterpret_cast<UObject*>(NewTarget)), (LocationOf(NewTarget) - Location).Size() / 100.0f);
        }
    }
    bHasVisualLineOfSightOnTarget = bInSight;
    if (NewTarget && bInSight)
    {
        LastSeenTarget = NewTarget;
        LastSeenTargetLocation = LocationOf(NewTarget);
        LastTargetSensedTime = Now;
        TargetForgetTime = RollWithDeviation(Perception.ThreatLKPForgetTime, Perception.ThreatLKPForgetTimeDeviation);
        TargetForgetDistance = RollWithDeviation(Perception.ThreatLKPForgetDistance, Perception.ThreatLKPForgetDistanceDeviation);
        TargetLoseSightTime = RollWithDeviation(Perception.LoseSightTime, Perception.LoseSightRandomDeviation);
    }
    // Hurt by an enemy it doesn't see, it stays alerted for ThreatAlertedForgetTime (rolled as it becomes alerted).
    if (!NewTarget && Attacker && CurrentAlertLevel < ECoreAlertLevel::Alerted)
    {
        AlertedForgetTime = RollWithDeviation(Perception.ThreatAlertedForgetTime, Perception.ThreatAlertedForgetTimeDeviation);
    }
    CurrentAlertLevel = NewTarget ? ECoreAlertLevel::Threatened : (Attacker && Now - LastHurtTime < AlertedForgetTime) || Now - LastHeardSoundTime < Perception.ThreatAlertedForgetTime ? ECoreAlertLevel::Alerted : ECoreAlertLevel::Unaware;
#endif
}

bool FCoreAthenaBotController::WillEngageBot(FCoreAthenaBotController* Other, float Now) const
{
    // Whoever it is fighting or going for it is fought back (its shots hurt this bot, or will).
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Other || (Pawn && Other->GetCurrentTarget() == reinterpret_cast<AFortPawn*>(Pawn)))
    {
        return true;
    }
    // Otherwise a roll per pair of bots, the same for 30 s (so the bot doesn't change its mind each look).
    const uint32_t Period = static_cast<uint32_t>(FMath::Max(Now, 0.0f) / BotEngageRollPeriod);
    uint32_t Hash = static_cast<uint32_t>(BotIndex) * 73856093u ^ static_cast<uint32_t>(Other->GetBotIndex()) * 19349663u ^ Period * 83492791u;
    Hash ^= Hash >> 13;
    Hash *= 0x5bd1e995u;
    Hash ^= Hash >> 15;
    const int32_t BaseChance = FMath::Clamp(Manager->GetSettings().BotFightChance, 0, 100);
    const int32_t Chance = Manager->GetAliveBotCount() <= LateGameBotCount ? FMath::Min(BaseChance * 2, 100) : BaseChance;
    return static_cast<int32_t>(Hash % 100u) < Chance;
}

bool FCoreAthenaBotController::IsFightingSquad(const FCoreAthenaBotController* Other, const TArray<FCoreAthenaBotController*>& SquadBots, const TArray<AFortPlayerPawnAthena*>& SquadPlayers, float Now)
{
    const AFortPawn* const Target = Other->GetCurrentTarget();
    const AFortPlayerStateAthena* const Attacker = Now - Other->LastAttackerTime < 10.0f ? Other->LastAttacker.Get() : nullptr;
    if ((!Target && !Attacker) || Other->IsDBNO())
    {
        return false;
    }
    return Algo::AnyOf(SquadBots, [&](const FCoreAthenaBotController* Teammate) { return (Target && reinterpret_cast<AFortPawn*>(Teammate->GetPawn()) == Target) || (Attacker && Teammate->GetPlayerState() == Attacker); })
        || Algo::AnyOf(SquadPlayers, [&](AFortPlayerPawnAthena* Player)
            {
                return reinterpret_cast<AFortPawn*>(Player) == Target || (Attacker && reinterpret_cast<const UObject*>(static_cast<APlayerState*>(Player->PlayerState)) == reinterpret_cast<const UObject*>(Attacker));
            });
}

AFortPawn* FCoreAthenaBotController::FindMarkedEnemy(const TArray<FCoreAthenaBotController*>& SquadBots, const TArray<AFortPlayerPawnAthena*>& SquadPlayers, float Now)
{
#if WITH_SERVER_CODE
    // 21.40: a bot with its threat in sight marks it now and then (UpdateMarkerNotification 0x1533E89A0, EnemyMarkingDelay),
    // and OnServerMarkerAdded (0x1533D1B70) queues the marked enemy as a stimulus of the squad's other bots, taken in
    // EnemyMarkedReactionTime later (QueueStim 0x1533D4B90), which gives them its last known position. A player's own
    // markers (8.00 on) aren't read: the enemy that hurts them, or a bot that has them in sight, counts as marked.
    AFortPlayerPawnAthena* const Pawn = GetPawn();
    if (!Pawn || State != ECoreAthenaBotState::Landed || HealingItem || IsReviving() || bHeadingForSafeZone || !HasUsableWeapon() || Pawn->GetHealth() < Pawn->GetMaxHealth() * 0.5f)
    {
        MarkedEnemyReactTime = 0.0f;
        return nullptr;
    }
    const FCoreAthenaBotPerceptionSkills& Perception = AIBotSkills.Perception;
    const FVector Location = LocationOf(Pawn);
    const auto CanHelpAgainst = [&](AFortPawn* Enemy)
    {
        return Enemy && !Enemy->bIsDying && !Enemy->IsPendingKill() && !Enemy->bIsDBNO && Manager->TeamOfPawn(Enemy) != Team && (LocationOf(Enemy) - Location).Size() < MarkedEnemyHelpRange;
    };
    if (MarkedEnemyReactTime > 0.0f)
    {
        if (Now < MarkedEnemyReactTime)
        {
            return nullptr;
        }
        MarkedEnemyReactTime = 0.0f;
        AFortPawn* const Enemy = MarkedEnemy.Get();
        if (!CanHelpAgainst(Enemy) || !bHelpOnMarkedEnemy)
        {
            return nullptr;
        }
        static int32_t Logged = 0;
        if (Logged++ < 60)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s helps its squad against %s %.0f m away"), *BotName, *NameOf(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Enemy->PlayerState))),
                (LocationOf(Enemy) - Location).Size() / 100.0f);
        }
        return Enemy;
    }
    if (Now < NextEnemyMarkerTime)
    {
        return nullptr;
    }
    AFortPawn* Marked = nullptr;
    for (const FCoreAthenaBotController* Teammate : SquadBots)
    {
        if (!Marked && !Teammate->IsDBNO() && Teammate->HasTargetInSight() && CanHelpAgainst(Teammate->GetCurrentTarget()))
        {
            Marked = Teammate->GetCurrentTarget();
        }
    }
    for (int32_t Index = 0; Index < SquadPlayers.Num() && !Marked; ++Index)
    {
        AFortPawn* const Player = reinterpret_cast<AFortPawn*>(SquadPlayers[Index]);
        const AFortPlayerStateAthena* const Attacker = Manager->WasPlayerHurt(Player, Now) ? KillerOf(Player) : nullptr;
        for (const TWeakObjectPtr<AFortPawn>& Weak : Manager->GetEnemyPawns())
        {
            AFortPawn* const Enemy = Weak.Get();
            const FCoreAthenaBotController* const EnemyBot = Enemy ? Manager->FindBot(reinterpret_cast<UObject*>(Enemy)) : nullptr;
            const bool bAttacker = Attacker && Enemy && reinterpret_cast<const UObject*>(static_cast<APlayerState*>(Enemy->PlayerState)) == reinterpret_cast<const UObject*>(Attacker);
            if ((bAttacker || (EnemyBot && EnemyBot->HasTargetInSight() && EnemyBot->GetCurrentTarget() == Player)) && CanHelpAgainst(Enemy))
            {
                Marked = Enemy;
                break;
            }
        }
    }
    if (Marked)
    {
        MarkedEnemy = Marked;
        MarkedEnemyReactTime = Now + RollWithDeviation(Perception.EnemyMarkedReactionTime, Perception.EnemyMarkedReactionDeviation);
        NextEnemyMarkerTime = Now + RollWithDeviation(Perception.EnemyMarkingDelay, Perception.EnemyMarkingDelayDeviation);
        bHelpOnMarkedEnemy = FMath::FRand() < Perception.ChanceToHelpOnMarkedEnemy;
    }
#endif
    return nullptr;
}

float FCoreAthenaBotController::GetFiringNoiseRange(UFortWeaponItemDefinition* Definition)
{
    // The row's AIAthenaHearFiringNoiseRange where the build has one. The fallbacks are 14.00's rows by the kind of gun
    // (a launcher or an SMG as a rifle, Core's choice).
    float Range = 0.0f;
    if (!Definition || !IsFightingWeapon(Definition) || ReadStat(Definition, L"AIAthenaHearFiringNoiseRange", Range))
    {
        return Range;
    }
    const FString Name = Definition->GetName();
    if (Name.Contains(L"Suppressed", ESearchCase::CaseSensitive) || Name.Contains(L"Silenced", ESearchCase::CaseSensitive))
    {
        return 300.0f;
    }
    switch (WeaponTypeOf(Definition, 1))
    {
    case ECoreAthenaBotWeaponType::Pistol: return 3500.0f;
    case ECoreAthenaBotWeaponType::Shotgun: return 4000.0f;
    case ECoreAthenaBotWeaponType::Sniper: return 5500.0f;
    case ECoreAthenaBotWeaponType::SMG:
    case ECoreAthenaBotWeaponType::AssaultRifle:
    case ECoreAthenaBotWeaponType::Launcher: return 5000.0f;
    default: return Name.Contains(L"Minigun", ESearchCase::CaseSensitive) ? 5000.0f : 0.0f;
    }
}

void FCoreAthenaBotController::HandleNoise(ECoreAthenaBotNoise Noise, AFortPawn* SourceActor, const FVector& SourceLocation, float Now)
{
#if WITH_SERVER_CODE
    // 21.40's HandleStimulusActors (0x1533C2ED0) on a noise (12.61 0x1678F70 reads the loudness by the noise's tag): the
    // first one alerts the bot, which looks that way (PerceivedSounds, the aiming set's HeardSound terms); once they are
    // loud enough together it has a last known position. An explosion is loud enough alone.
    AFortPlayerPawnAthena* const Pawn = GetPawn();
    if (State != ECoreAthenaBotState::Landed || !Pawn || Pawn->bIsDBNO || HasTargetInSight())
    {
        return;
    }
    // Bots' fights keep to the engage roll, and a bot heard is only looked at: heard fights would draw the bots together
    // and end the match early.
    FCoreAthenaBotController* const SourceBot = Manager->FindBot(reinterpret_cast<UObject*>(SourceActor));
    if (SourceBot && !WillEngageBot(SourceBot, Now))
    {
        return;
    }
    const FCoreAthenaBotPerceptionSkills& Perception = AIBotSkills.Perception;
    const FCoreAthenaBotAimingSkills& Aiming = AIBotSkills.Aiming;
    const FVector Location = LocationOf(Pawn);
    const bool bForgotten = Now - LastHeardSoundTime > Perception.ThreatAlertedForgetTime;
    if (HeardSoundSource.Get() != SourceActor)
    {
        // Of two at once, the nearer.
        if (HeardSoundSource.Get() && !bForgotten && (HeardSoundLocation - Location).Size() < (SourceLocation - Location).Size())
        {
            return;
        }
        HeardSoundSource = SourceActor;
        ReceivedAccumulatedNoise = 0.0f;
    }
    else if (bForgotten)
    {
        ReceivedAccumulatedNoise = 0.0f;
    }
    LastHeardSoundTime = Now;
    const float Loudness = Noise == ECoreAthenaBotNoise::WeaponFiring ? Perception.WeaponFiringLoudness
        : Noise == ECoreAthenaBotNoise::ProjectileExplosion ? Perception.ExplosionLoudness : Perception.DefaultLoudness;
    ReceivedAccumulatedNoise += SourceBot ? 0.0f : Loudness;
    const FVector Toward = Direction2D(Location, SourceLocation);
    const float Error = (FMath::FRand() * 2.0f - 1.0f) * Perception.MaxHearingLocationError;
    HeardSoundLocation = SourceLocation + FVector(-Toward.Y * Error, Toward.X * Error, 0.0f);
    // One look, then none for 3 s (Core's), so a long fight nearby doesn't keep the bot from its way.
    if (Now > HeardSoundLookatEndTime + 3.0f)
    {
        HeardSoundLookatLocation = HeardSoundLocation;
        HeardSoundLookatStartTime = Now + RollWithDeviation(Perception.HearingReactionTime, Perception.HearingRandomDeviation) + Aiming.HeardSoundLookatDelay;
        HeardSoundLookatEndTime = HeardSoundLookatStartTime + RollWithDeviation(Aiming.HeardSoundLookatDuration, Aiming.HeardSoundLookatDurationDeviation);
        static int32_t Logged[3] = {};
        if (!SourceBot && Logged[static_cast<int32_t>(Noise)]++ < 60)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s hears %s %s %.0f m away"), *BotName, *NameOf(reinterpret_cast<UObject*>(static_cast<APlayerState*>(SourceActor->PlayerState))),
                Noise == ECoreAthenaBotNoise::WeaponFiring ? L"shoot" : Noise == ECoreAthenaBotNoise::ProjectileExplosion ? L"blow something up" : L"move", (SourceLocation - Location).Size() / 100.0f);
        }
    }
#endif
}

AFortPawn* FCoreAthenaBotController::FindHeardEnemy(const AFortPawn* Known, float Now)
{
#if WITH_SERVER_CODE
    AFortPlayerPawnAthena* const Pawn = GetPawn();
    AFortPawn* const Heard = HeardSoundSource.Get();
    const FCoreAthenaBotPerceptionSkills& Perception = AIBotSkills.Perception;
    if (!Pawn || !Heard || Heard->bIsDying || Heard->IsPendingKill() || Heard->bIsDBNO || State != ECoreAthenaBotState::Landed || (Known && Known != Heard)
        || Now - LastHeardSoundTime > Perception.ThreatAlertedForgetTime || ReceivedAccumulatedNoise < (Known ? Perception.LKPAccumulatedLoudnessLimit : Perception.AlertedAccumulatedLoudnessLimit))
    {
        return nullptr;
    }
    ReceivedAccumulatedNoise = 0.0f;
    if (Known)
    {
        return Heard;
    }
    // Whether it goes there is Core's: a fit, armed bot with nothing else on its hands, out of the storm's way, and no more
    // than MaxHuntersPerPlayer bots at one player (every bot within 50 m would come). A player's own bots stay with them.
    SafeLocationCheckInputData SafeLocation;
    PrepareSafeLocationBatchCheck(SafeLocation, Now);
    if (HealingItem || IsReviving() || bHeadingForSafeZone || !HasUsableWeapon() || Pawn->GetHealth() < Pawn->GetMaxHealth() * 0.5f || Manager->PlayerTeammatesOf(this).Num() > 0
        || !EstimateIfSafeToReachLocationBatch(SafeLocation, HeardSoundLocation) || Manager->CountBotsAfter(Heard, this) >= MaxHuntersPerPlayer)
    {
        return nullptr;
    }
    static int32_t Logged = 0;
    if (Logged++ < 60)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s goes to look where it heard %s, %.0f m away"), *BotName, *NameOf(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Heard->PlayerState))),
            (HeardSoundLocation - LocationOf(Pawn)).Size() / 100.0f);
    }
    return Heard;
#else
    return nullptr;
#endif
}

void FCoreAthenaBotController::SetLastKnownPosition(AFortPawn* Threat, const FVector& Location, float ForgetTime, float ForgetDistance, float Now)
{
    if (LastSeenTarget.Get() != Threat)
    {
        LastTargetSeenTime = -100.0f;
    }
    LastSeenTarget = Threat;
    LastSeenTargetLocation = Location;
    LastTargetInSightTime = Now;
    // Not sensed: UpdateCurrentTarget leaves the position where it is until the bot sees the enemy itself.
    LastTargetSensedTime = -100.0f;
    TargetForgetTime = ForgetTime;
    TargetForgetDistance = ForgetDistance;
}

bool FCoreAthenaBotController::ShouldDeferThirst(AFortPawn* Downed, float Now) const
{
#if WITH_SERVER_CODE
    // Late game (few players left): finish knocked enemies promptly so the match still ends.
    if (Manager->PlayersLeft() <= LateGameBotCount)
    {
        return false;
    }
    // No squadmate close enough to revive it (none at all, or the nearest too far to make it in time): nothing to wait
    // for, so it is fair game (it is still sorted behind standing enemies, so a lone downed one is finished in its time).
    const float NearestMate = Manager->NearestStandingSquadmateDistance(Downed);
    if (NearestMate >= ThirstNoReviverRange)
    {
        return false;
    }
    // A squadmate right on the body could be reviving (or about to): keep sparing the downed and fight the reviver, as a
    // player would. Otherwise hold off for a few seconds so a revive can begin.
    const float Grace = NearestMate <= ThirstReviveRange ? ThirstReviveGrace : ThirstGrace;
    return Manager->DBNODownedElapsed(Downed, Now) < Grace;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::HasAmmoFor(const FCoreAthenaBotWeapon& Weapon) const
{
    return Weapon.LoadedAmmo > 0 || HasReserveFor(Weapon);
}

bool FCoreAthenaBotController::HasReserveFor(const FCoreAthenaBotWeapon& Weapon) const
{
    return Weapon.bInfiniteAmmo || FindHeldCount(Ammo, Weapon.AmmoDefinition) > 0;
}

bool FCoreAthenaBotController::HasUsableWeapon() const
{
    return Algo::AnyOf(WeaponList, [this](const FCoreAthenaBotWeapon& Weapon) { return HasAmmoFor(Weapon); });
}

// Nearer than this a launcher is no choice while another gun has a round: RangeAttack doesn't fire one under 6 m.
static constexpr float LauncherMinDistance = 800.0f;

int32_t FCoreAthenaBotController::BestWeaponIndex() const
{
    // With no threat, Epic's EquipBestWeapon chooses for the bot's DefaultWeaponSelectionDistance (11.31 0x7FF6B9D5FA90).
    // Epic's pickaxe has an entry too (Melee, 100 with no threat) and wins where no gun's curve is at 100; Core's bot
    // keeps a gun out of a fight (its pickaxe is taken out by harvesting and unarmed fights only).
    const int32_t Index = WeaponIndexForRange(AIBotSkills.DefaultWeaponSelectionDistance);
    return Index >= 0 ? Index : WeaponList.Num() == 0 ? -1 : 0;
}

float FCoreAthenaBotController::GetWeaponEffectiveness(const FCoreAthenaBotWeapon& Weapon, float Distance)
{
    return Weapon.EffectiveDistanceRow ? EffectiveDistanceValue(Weapon.EffectiveDistanceRow, Distance) : 0.0f;
}

int32_t FCoreAthenaBotController::WeaponIndexForRange(float Distance) const
{
    // EquipBestWeapon (11.31 0x7FF6B9D5FA90): the most effective weapon with ammo loaded or in reserve; the later of two
    // equally effective ones. Close by, a launcher only when it is all there is (Core's: a rifle is on the same row, so the
    // bot stood in front of its enemy with a launcher it doesn't fire there).
    int32_t Best = -1;
    float BestScore = -1.0f;
    for (int32_t Index = 0; Index < WeaponList.Num(); ++Index)
    {
        const FCoreAthenaBotWeapon& Weapon = WeaponList[Index];
        if (!HasAmmoFor(Weapon))
        {
            continue;
        }
        const float Score = Weapon.Type == ECoreAthenaBotWeaponType::Launcher && Distance < LauncherMinDistance ? -0.5f : GetWeaponEffectiveness(Weapon, Distance);
        if (Score >= BestScore)
        {
            BestScore = Score;
            Best = Index;
        }
    }
    return Best;
}

int32_t FCoreAthenaBotController::LoadedWeaponIndexFor(int32_t Best, float Distance) const
{
    // A one-round gun (a bolt sniper, a launcher) is reloaded after each shot anyway: no swap for it.
    if (Best < 0 || WeaponList[Best].LoadedAmmo > 0 || WeaponList[Best].ClipSize <= 1)
    {
        return Best;
    }
    int32_t Loaded = -1;
    float LoadedScore = GetWeaponEffectiveness(WeaponList[Best], Distance) * 0.5f;
    for (int32_t Index = 0; Index < WeaponList.Num(); ++Index)
    {
        const FCoreAthenaBotWeapon& Weapon = WeaponList[Index];
        // A launcher isn't fired at a target close by (RangeAttack).
        if (Weapon.LoadedAmmo <= 0 || (Weapon.Type == ECoreAthenaBotWeaponType::Launcher && Distance < LauncherMinDistance))
        {
            continue;
        }
        const float Score = GetWeaponEffectiveness(Weapon, Distance);
        if (Score >= LoadedScore)
        {
            LoadedScore = Score;
            Loaded = Index;
        }
    }
    return Loaded >= 0 ? Loaded : Best;
}

bool FCoreAthenaBotController::WantsTargeting(float Now, float Distance)
{
    if (Now < NextTargetingUpdateTime)
    {
        return bWantsTargeting;
    }
    // 11.31 0x7FF6B9F2CBD0: the next roll is TargetingUpdateInterval +- TargetingUpdateIntervalMaxDeviation away.
    const FCoreAthenaBotAimingSkills& Aiming = AIBotSkills.Aiming;
    NextTargetingUpdateTime = Now + Aiming.TargetingUpdateInterval + (FMath::FRand() * 2.0f - 1.0f) * Aiming.TargetingUpdateIntervalMaxDeviation;
    const FCoreAthenaBotWeapon* Held = !bPickaxeEquipped && EquippedIndex >= 0 && EquippedIndex < WeaponList.Num() ? &WeaponList[EquippedIndex] : nullptr;
    const AFortWeapon* Weapon = EquippedWeapon.Get();
    bWantsTargeting = Held && Weapon && Weapon->AmmoCount > 0 && Distance <= Held->MaxAttackRange
        && TargetingActivationProbability(Held->WeaponInfoCategory, Distance) >= FMath::FRand();
    return bWantsTargeting;
}

int32_t FCoreAthenaBotController::WeaponSlotFor(UFortWeaponItemDefinition* Definition, int32_t LoadedAmmo) const
{
    // One gun of each kind, the better one kept (IsBetterWeapon: a higher rarity, else more damage a second from the stats
    // row); with every slot full, a gun of a more wanted kind (assault rifle and shotgun, then SMG, sniper, pistol)
    // replaces the least wanted one.
    if (!Definition)
    {
        return -2;
    }
    // A traversal or utility item (the Grappler) is no gun of the bot's (IsFightingWeapon): it leaves it on the floor.
    if (!IsFightingWeapon(Definition))
    {
        return -2;
    }
    const FCoreAthenaBotWeapon& Found = GetWeaponInfo(Definition);
    // An empty one (loot comes loaded, FFortItemEntry::LoadFullClip: somebody shot it dry) only with ammo for it.
    if (LoadedAmmo <= 0 && !HasReserveFor(Found))
    {
        return -2;
    }
    for (int32_t Index = 0; Index < WeaponList.Num(); ++Index)
    {
        const FCoreAthenaBotWeapon& Held = WeaponList[Index];
        if (Held.WeaponDefinition == Definition || Held.Type == Found.Type)
        {
            // One without a round left gives way to any of its kind. 21.40's WouldItemFitInBotInventory (0x1533eb690) takes the
            // gun with more GetRemainingAmmo only where the two fire different ammunition; Core's bot gets its magazine too.
            return !HasAmmoFor(Held) || (Held.WeaponDefinition != Definition && IsBetterWeapon(Found, Held)) ? Index : -2;
        }
    }
    if (WeaponList.Num() < MaxWeapons)
    {
        return -1;
    }
    int32_t Worst = -2;
    float WorstPriority = TypePriority(Found.Type);
    for (int32_t Index = 0; Index < WeaponList.Num(); ++Index)
    {
        const float Priority = HasAmmoFor(WeaponList[Index]) ? TypePriority(WeaponList[Index].Type) : 0.0f;
        if (Priority < WorstPriority)
        {
            WorstPriority = Priority;
            Worst = static_cast<int32_t>(Index);
        }
    }
    return Worst;
}

const FCoreAthenaBotWeapon& FCoreAthenaBotController::GetWeaponInfo(UFortWeaponItemDefinition* Definition)
{
    // Each on the heap: callers hold the returned reference while other weapons are added, and TMap moves its values.
    static TMap<UFortWeaponItemDefinition*, TUniquePtr<FCoreAthenaBotWeapon>> Cache;
    if (const TUniquePtr<FCoreAthenaBotWeapon>* Found = Cache.Find(Definition))
    {
        return **Found;
    }
    FCoreAthenaBotWeapon& Weapon = *Cache.Add(Definition, MakeUnique<FCoreAthenaBotWeapon>());
    if (Definition)
    {
        Weapon.WeaponDefinition = KeepLoaded(Definition);
        Weapon.AmmoDefinition = KeepLoaded(static_cast<TAssetPtr<UFortWorldItemDefinition>&>(Definition->AmmoData).LoadSynchronous());
        ReadWeaponStats(Weapon);
        Weapon.Rarity = UFortItemDefinition::HasRarity() ? Definition->GetRarity() : 0;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s: %s %s (%.0f damage x%d, %.2f shots/s, %d a magazine, %.2f s reload%s, %s closes to %.0f m (%.0f m aiming), fires within %.0f m)"), *NameOf(Definition), RarityName(Weapon.Rarity), WeaponTypeName(Weapon.Type),
            Weapon.Damage, Weapon.Pellets, Weapon.FiringRate, Weapon.ClipSize, Weapon.ReloadTime, Weapon.bReloadIndividualBullets ? L" by the shell" : L"", Weapon.WeaponInfoCategory,
            Weapon.IdealAttackRange / 100.0f, Weapon.TargetingIdealAttackRange / 100.0f, Weapon.MaxAttackRange / 100.0f);
    }
    return Weapon;
}

static float AthenaGameDataValue(const wchar_t* Row, float Default);

const FCoreAthenaBotConsumable* FCoreAthenaBotController::GetConsumableInfo(UFortItemDefinition* Definition)
{
    // A consumable is a ranged weapon that is its own ammo (Athena_Bandage's AmmoData is Athena_Bandage); what it gives
    // and how long it takes are its fire ability's blueprint defaults (the game's ability can't run for a bot: it isn't
    // an inventory owner, the same refusal as its guns).
    // Null for a definition that isn't a consumable bots use, so it's read once.
    static TMap<UFortItemDefinition*, TUniquePtr<FCoreAthenaBotConsumable>> Cache;
    if (const TUniquePtr<FCoreAthenaBotConsumable>* Found = Cache.Find(Definition))
    {
        return Found->Get();
    }
    Cache.Add(Definition, TUniquePtr<FCoreAthenaBotConsumable>());
    KeepLoaded(Definition);
    UFortWeaponItemDefinition* Weapon = Definition ? Cast<UFortWeaponItemDefinition>(Definition) : nullptr;
    if (!Weapon || static_cast<TAssetPtr<UFortWorldItemDefinition>&>(Weapon->AmmoData).LoadSynchronous() != reinterpret_cast<UFortWorldItemDefinition*>(Weapon))
    {
        return nullptr;
    }
    UProperty* AbilityProperty = reinterpret_cast<UObject*>(Weapon)->GetClass()->FindPropertyByName(FName(L"PrimaryFireAbility", FNAME_Find));
    UClass* AbilityClass = AbilityProperty ? reinterpret_cast<TAssetSubclassOf<UObject>*>(reinterpret_cast<uint8_t*>(Weapon) + AbilityProperty->GetOffset_ForInternal())->LoadSynchronous() : nullptr;
    const UObject* Ability = AbilityClass ? AbilityClass->GetDefaultObject() : nullptr;
    if (!Ability)
    {
        return nullptr;
    }
    auto Info = MakeUnique<FCoreAthenaBotConsumable>();
    Info->ItemDefinition = Weapon;
    Info->Health = NumberOf(Ability, L"HealingAmount", 0.0f);
    Info->Health = Info->Health > 0.0f ? Info->Health : NumberOf(Ability, L"MaxHealingAmount", 0.0f);
    Info->HealthCap = NumberOf(Ability, L"HealingCap", 100.0f);
    Info->Shield = NumberOf(Ability, L"ShieldingAmount", 0.0f);
    Info->ShieldCap = NumberOf(Ability, L"SmallShieldCap", 100.0f);
    Info->UseTime = FMath::Max(NumberOf(Ability, L"TriggerDuration", 2.0f), 0.5f);
    // From 10.00 the healing items' abilities derive from GA_Athena_MedConsumable_Parent, with other members (13.00's asset):
    // HealsHealth and HealsShields say which of the two it gives, the amounts and caps are AthenaGameData rows
    // (Default.Bandage.HealAmount 15), a cap as a share of the maximum (Default.Bandage.HealCap 0.75).
    const bool bHealsHealth = BoolOf(Ability, L"HealsHealth");
    const bool bHealsShields = BoolOf(Ability, L"HealsShields");
    if (bHealsHealth || bHealsShields)
    {
        const auto AmountOf = [Ability](const wchar_t* Row, const wchar_t* Number)
        {
            const float Amount = ScalableFloatOf(Ability, Row, 0.0f);
            return Amount > 0.0f ? Amount : NumberOf(Ability, Number, 0.0f);
        };
        const auto CapOf = [Ability](const wchar_t* HasCap, const wchar_t* Row)
        {
            const float Share = BoolOf(Ability, HasCap) ? ScalableFloatOf(Ability, Row, 0.0f) : 0.0f;
            return Share > 0.0f ? FMath::Min(Share, 1.0f) * 100.0f : 100.0f;
        };
        if (bHealsHealth && Info->Health <= 0.0f)
        {
            Info->Health = AmountOf(L"Row_HealthAmount", L"HealthHealAmount");
            Info->HealthCap = CapOf(L"HasHealthCap", L"Row_HealthCap");
        }
        if (bHealsShields && Info->Shield <= 0.0f)
        {
            Info->Shield = AmountOf(L"Row_ShieldAmount", L"ShieldHealAmount");
            Info->ShieldCap = CapOf(L"HasShieldCap", L"Row_ShieldCap");
        }
        if (Info->Health <= 0.0f && Info->Shield <= 0.0f)
        {
            UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: %s heals, but its ability %s names no amount Core knows: the bots leave it"), *NameOf(Definition), *AbilityClass->GetName());
        }
    }
    // The Chug Jug's ability gives its shield in its graph ("Gives full health and shield", Athena_SuperMedkit).
    if (AbilityClass->GetName().Contains(L"SuperMedkit", ESearchCase::CaseSensitive))
    {
        Info->Shield = 100.0f;
    }
    // The Slurp Juice: its ability holds one tick (GA_Athena_PurpleStuff, HealingAmount 1), and the rest is its effect's. The
    // rows are 13.00's AthenaGameData; where a build has none, the 75 in 1 every half second it is known for (a best guess
    // for the oldest builds, whose assets weren't read).
    if (AbilityClass->GetName().Contains(L"PurpleStuff", ESearchCase::CaseSensitive))
    {
        Info->OverTime = AthenaGameDataValue(L"Default.PurpleStuff.TotalEffectiveHealthGain", 75.0f);
        Info->AmountPerTick = FMath::Max(AthenaGameDataValue(L"Default.PurpleStuff.EffectiveHealthPerTick", 1.0f), 0.1f);
        Info->TickRate = FMath::Max(AthenaGameDataValue(L"Default.PurpleStuff.TickRate", 0.5f), 0.05f);
        Info->Health = Info->Shield = Info->OverTime;
        Info->HealthCap = Info->ShieldCap = 100.0f;
    }
    Info->MaxStackSize = FMath::Max(Definition->GetMaxStackSize(), 1);
    Info->HealthItemsEntries = HealingItemsEntriesOf(Definition, PhoebeHealthItems);
    Info->ShieldItemsEntries = HealingItemsEntriesOf(Definition, PhoebeShieldItems);
    if (Info->Health < 5.0f && Info->Shield < 5.0f)
    {
        return nullptr;
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s heals %.0f (to %.0f) and shields %.0f (to %.0f) in %.1f s, %d a stack"), *NameOf(Definition), Info->Health, Info->HealthCap, Info->Shield, Info->ShieldCap, Info->UseTime, Info->MaxStackSize);
    return Cache.Add(Definition, MoveTemp(Info)).Get();
}

// The projectile classes of the throwables that hurt, the ones the bots don't throw themselves (dynamite) included.
static TSet<UClass*>& ThrownExplosiveClasses()
{
    static TSet<UClass*> Classes;
    return Classes;
}

bool FCoreAthenaBotController::IsThrownExplosive(const UClass* Class)
{
    return ThrownExplosiveClasses().Contains(const_cast<UClass*>(Class));
}

const FCoreAthenaBotThrowable* FCoreAthenaBotController::GetThrowableInfo(UFortItemDefinition* Definition)
{
    // Null for a definition that isn't a throwable bots use, so it's read once.
    static TMap<UFortItemDefinition*, TUniquePtr<FCoreAthenaBotThrowable>> Cache;
    if (const TUniquePtr<FCoreAthenaBotThrowable>* Found = Cache.Find(Definition))
    {
        return Found->Get();
    }
    Cache.Add(Definition, TUniquePtr<FCoreAthenaBotThrowable>());
    KeepLoaded(Definition);
    // A throwable is a ranged weapon with a projectile and no ammo item of its own (it is its own ammo, or has none).
    UFortWeaponRangedItemDefinition* const Weapon = Definition ? Cast<UFortWeaponRangedItemDefinition>(Definition) : nullptr;
    UFortWorldItemDefinition* const AmmoDefinition = Weapon ? static_cast<TAssetPtr<UFortWorldItemDefinition>&>(Weapon->AmmoData).LoadSynchronous() : nullptr;
    if (!Weapon || (AmmoDefinition && AmmoDefinition != reinterpret_cast<UFortWorldItemDefinition*>(Weapon)) || GetConsumableInfo(Definition))
    {
        return nullptr;
    }
    // Explosives only: the impulse and shockwave grenades' rows deal 5, the stink bomb's 5 a tick.
    constexpr float MinDamage = 25.0f;
    FCoreAthenaBotWeapon Stats;
    Stats.WeaponDefinition = Weapon;
    Stats.Damage = 0.0f;
    ReadWeaponStats(Stats);
    UClass* const ProjectileClass = Stats.Damage >= MinDamage ? Weapon->GetProjectileTemplate() : nullptr;
    if (ProjectileClass)
    {
        KeepLoaded(ProjectileClass);
        ThrownExplosiveClasses().Add(ProjectileClass);
    }
    UProperty* const AbilityProperty = ProjectileClass ? reinterpret_cast<UObject*>(Weapon)->GetClass()->FindPropertyByName(FName(L"PrimaryFireAbility", FNAME_Find)) : nullptr;
    UClass* const AbilityClass = AbilityProperty ? reinterpret_cast<TAssetSubclassOf<UObject>*>(reinterpret_cast<uint8_t*>(Weapon) + AbilityProperty->GetOffset_ForInternal())->LoadSynchronous() : nullptr;
    const UObject* const Ability = AbilityClass ? AbilityClass->GetDefaultObject() : nullptr;
    if (!Ability || !Ability->IsA(UFortGameplayAbility::StaticClass()))
    {
        return nullptr;
    }
    auto Info = MakeUnique<FCoreAthenaBotThrowable>();
    Info->ItemDefinition = Weapon;
    Info->MaxStackSize = FMath::Max(Definition->GetMaxStackSize(), 1);
    Info->ExplodeTag = reinterpret_cast<const UFortGameplayAbility*>(Ability)->FindExplosionDamageTag();
    Info->GrenadeSpeedMin = NumberOf(Ability, L"GrenadeSpeedMin", 0.0f);
    Info->GrenadeSpeedMax = NumberOf(Ability, L"GrenadeSpeedMax", Info->GrenadeSpeedMin);
    Info->MinSpeedPitch = NumberOf(Ability, L"MinSpeedPitch", Info->MinSpeedPitch);
    Info->MaxSpeedPitch = NumberOf(Ability, L"MaxSpeedPitch", Info->MaxSpeedPitch);
    Info->GravityScale = NumberOf(Ability, L"GravityScale", 0.0f);
    Info->MaxTossPitch = NumberOf(Ability, L"MaxTossPitch", Info->MaxTossPitch);
    UProperty* const OffsetProperty = AbilityClass->FindPropertyByName(FName(L"GrenadeTargetingOriginOffset", FNAME_Find));
    if (OffsetProperty && OffsetProperty->ElementSize == sizeof(FVector))
    {
        Info->GrenadeTargetingOriginOffset = *OffsetProperty->ContainerPtrToValuePtr<FVector>(Ability);
    }
    // The dynamite's ability reads its speeds from the game data as it is thrown (Default.TNT.GrenadeSpeed.Throw, .Fumble):
    // its defaults aren't its throw's.
    const bool bSpeedAtRuntime = AbilityClass->FindPropertyByName(FName(L"GrenadeSpeedFumble", FNAME_Find)) != nullptr;
    if (Info->ExplodeTag.IsNone() || Info->GrenadeSpeedMin <= 0.0f || Info->GrenadeSpeedMax <= 0.0f || Info->GravityScale <= 0.0f || bSpeedAtRuntime)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s isn't one the bots throw (its ability %s: explosion container %s, speed %.0f to %.0f, gravity %.2f)"), *NameOf(Definition), *AbilityClass->GetName(),
            *Info->ExplodeTag.ToString(), Info->GrenadeSpeedMin, Info->GrenadeSpeedMax, Info->GravityScale);
        return nullptr;
    }
    // With the weapon it is in the hand, which its first throw would load.
    KeepLoaded(AbilityClass);
    TArray<FString> WeaponPaths;
    AddSoftMemberPaths(reinterpret_cast<UObject*>(Weapon), L"WeaponActorClass", WeaponPaths);
    AddSoftMemberPaths(reinterpret_cast<UObject*>(Weapon), L"WeaponMeshOverride", WeaponPaths);
    for (const FString& Path : WeaponPaths)
    {
        KeepLoaded(LoadObject<UObject>(nullptr, *Path));
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is thrown at %.0f to %.0f under gravity %.2f and deals %.0f (%s, %s), %d a stack"), *NameOf(Definition), Info->GrenadeSpeedMin, Info->GrenadeSpeedMax,
        Info->GravityScale, Stats.Damage, *NameOf(reinterpret_cast<UObject*>(ProjectileClass)), *Info->ExplodeTag.ToString(), Info->MaxStackSize);
    return Cache.Add(Definition, MoveTemp(Info)).Get();
}

void FCoreAthenaBotController::PreloadThrowables()
{
#if WITH_SERVER_CODE
    UFortGameData* const GameData = UFortAssetManager::Get().GetGameData();
    if (!GameData || !FFortLootPackageData::StaticStruct())
    {
        return;
    }
    const double Started = FPlatformTime::Seconds();
    TSet<FString> Seen;
    int32_t Throwable = 0;
    for (UDataTable* Table : GameData->GetLootPackageDataTables())
    {
        UScriptStruct* const RowStruct = Table ? static_cast<UScriptStruct*>(Table->RowStruct) : nullptr;
        if (!RowStruct || !RowStruct->IsChildOf(FFortLootPackageData::StaticStruct()))
        {
            continue;
        }
        for (auto& Pair : Table->GetRowMap())
        {
            FFortLootPackageData* const Row = reinterpret_cast<FFortLootPackageData*>(Pair.Value);
            TArray<FString> Path;
            if (Row)
            {
                AddSoftPath(static_cast<TAssetPtr<UFortItemDefinition>&>(Row->ItemDefinition).ToStringReference(), Path);
            }
            // Battle Royale's items but the guns (/Game/Athena/Items/..., WID_...), to load few of them: one this leaves out
            // is read when the bots first see it.
            if (Path.Num() == 0 || !Path[0].Contains(L"/Athena/") || Path[0].Contains(L"/WID_") || Seen.Contains(Path[0]))
            {
                continue;
            }
            Seen.Add(Path[0]);
            UFortItemDefinition* const Definition = static_cast<TAssetPtr<UFortItemDefinition>&>(Row->ItemDefinition).LoadSynchronous();
            Throwable += Definition && GetThrowableInfo(Definition) ? 1 : 0;
        }
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %d throwables in the match's loot loaded up front (%.0f ms)"), Throwable, (FPlatformTime::Seconds() - Started) * 1000.0);
#endif
}

bool FCoreAthenaBotController::WantsPickup(FFortItemEntry& Entry, bool bWeapon, bool bConsumable)
{
    UFortItemDefinition* const Definition = Entry.ItemDefinition;
    if (bWeapon)
    {
        return WeaponSlotFor(Cast<UFortWeaponItemDefinition>(Definition), Entry.LoadedAmmo) != -2;
    }
    if (const FCoreAthenaBotThrowable* Throwable = bConsumable ? GetThrowableInfo(Definition) : nullptr)
    {
        const int32_t* Held = Throwables.Find(Definition);
        return Held ? *Held < Throwable->MaxStackSize : Throwables.Num() == 0 && WeaponList.Num() + Consumables.Num() < MaxWeapons + MaxConsumableKinds;
    }
    if (bConsumable)
    {
        const FCoreAthenaBotConsumable* Info = GetConsumableInfo(Definition);
        const int32_t* Held = Consumables.Find(Definition);
        return Info && (Held ? *Held < Info->MaxStackSize : Consumables.Num() < MaxConsumableKinds || ConsumableToSwapFor(Definition));
    }
    // Materials (wood, stone, metal on the floor: a chest's or an eliminated player's) up to the stack a player holds
    // (CoreV2 #252: searched houses kept their floor loot).
    if (const int32_t Kind = MaterialKindOf(Definition); Kind >= 0)
    {
        return Materials[Kind] < FMath::Max(Definition->GetMaxStackSize(), 1);
    }
    // Ammo for its guns, a reserve of 120; with a free weapon slot, a little of the other kinds too, for the gun it
    // finds next (a player sweeps an ammo box's spill whole).
    const int32_t Held = FindHeldCount(Ammo, Definition);
    const bool bForItsGuns = Algo::AnyOf(WeaponList, [Definition](const FCoreAthenaBotWeapon& Weapon) { return Weapon.AmmoDefinition == Definition; });
    return Cast<UFortAmmoItemDefinition>(Definition) && (bForItsGuns ? Held < 120 : WeaponList.Num() < MaxWeapons && Held < 30);
}

UFortItemDefinition* FCoreAthenaBotController::ConsumableToSwapFor(UFortItemDefinition* Definition)
{
    // A bot holds MaxConsumableKinds kinds of healing items, a player's two slots. With both taken it never took a new
    // kind (CoreV2 #538): its first two kinds stayed for the match even when neither restores anything, the bandages and
    // the medkit of a bot at full health (Heal uses an item only while it restores something), so it walked past every
    // shield potion. A player in its place swaps the item that does nothing now for the one that does. So a held kind
    // that restores nothing at the bot's health and shield gives way to one that restores something: this is the held
    // kind (null when there is none, or the new kind restores nothing either).
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || Consumables.Num() < MaxConsumableKinds || Consumables.Contains(Definition))
    {
        return nullptr;
    }
    const float Health = Pawn->GetHealth();
    const float Shield = Pawn->GetShield();
    const float MaxHealth = FMath::Max(Pawn->GetMaxHealth(), 1.0f);
    const float MaxShield = FMath::Max(Pawn->GetMaxShield(), 1.0f);
    // What the item would give now, as Heal counts it.
    const auto GainNow = [&](const FCoreAthenaBotConsumable* Info)
    {
        return !Info ? 0.0f : FMath::Min(Info->Health, FMath::Max(FMath::Min(Info->HealthCap, MaxHealth) - Health, 0.0f)) + FMath::Min(Info->Shield, FMath::Max(FMath::Min(Info->ShieldCap, MaxShield) - Shield, 0.0f));
    };
    if (GainNow(GetConsumableInfo(Definition)) <= 0.0f)
    {
        return nullptr;
    }
    for (const TPair<UFortItemDefinition*, int32_t>& Held : Consumables)
    {
        if (Held.Key != HealingItem && GainNow(GetConsumableInfo(Held.Key)) <= 0.0f)
        {
            return Held.Key;
        }
    }
    return nullptr;
}

int32_t FCoreAthenaBotController::MaterialKindOf(const UFortItemDefinition* Definition)
{
    // Asked for every floor pickup a bot looks over: the game data's three items are looked up once.
    static const UFortItemDefinition* Resources[3] = {};
    if (!Resources[0])
    {
        if (UFortGameData* GameData = UFortAssetManager::Get().GetGameData())
        {
            Resources[0] = KeepLoaded(GameData->GetWoodItemDefinition());
            Resources[1] = KeepLoaded(GameData->GetStoneItemDefinition());
            Resources[2] = KeepLoaded(GameData->GetMetalItemDefinition());
        }
    }
    if (!Definition)
    {
        return -1;
    }
    for (int32_t Kind = 0; Kind < 3; ++Kind)
    {
        if (Resources[Kind] && Definition == Resources[Kind])
        {
            return Kind;
        }
    }
    return -1;
}

void FCoreAthenaBotController::EquipWeapon(int32_t Index)
{
#if WITH_SERVER_CODE
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || Index < 0 || Index >= WeaponList.Num())
    {
        return;
    }
    StopFiring();
    CancelReload();
    FCoreAthenaBotWeapon& Entry = WeaponList[Index];
    AFortWeapon* Weapon = TimedStep(*this, L"equip", Entry.WeaponDefinition, [&] { return Pawn->EquipWeaponDefinition(Entry.WeaponDefinition, Entry.ItemGuid); });
    if (!Weapon)
    {
        UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: %s couldn't equip %s"), *BotName, *NameOf(Entry.WeaponDefinition));
        return;
    }
    if (Entry.ClipSize <= 0)
    {
        Entry.ClipSize = FMath::Max(BulletsPerClip(Weapon), 1);
    }
    Weapon->AmmoCount = Entry.LoadedAmmo;
    EquippedWeapon = Weapon;
    EquippedIndex = Index;
    bPickaxeEquipped = false;
    // A player can't fire a gun until it's out: the weapon's own equip time (EquipTimeOf).
    EquipReadyTime = LastTickTime + EquipTimeOf(Weapon);
    // A swap lets go of the trigger: the new gun's burst starts with its own hold.
    BurstUntil = 0.0f;
#endif
}

bool FCoreAthenaBotController::IsUnderThreat(float Now) const
{
    AFortPawn* Target = CurrentTarget.Get();
    AFortPlayerPawnAthena* Pawn = GetPawn();
    return Now - LastHurtTime < 2.0f || (Target && Pawn && bHasVisualLineOfSightOnTarget && (LocationOf(Target) - LocationOf(Pawn)).Size() < 2000.0f);
}

bool FCoreAthenaBotController::IsInCombat(float Now) const
{
    return (CurrentTarget.Get() && bHasVisualLineOfSightOnTarget) || Now - LastHurtTime < 4.0f;
}

bool FCoreAthenaBotController::IsFighting(float Now) const
{
    return IsInCombat(Now) && (HasUsableWeapon() || Now - LastHurtTime < 4.0f);
}

// From here on an enemy in sight that doesn't shoot at it leaves it to its heal.
static constexpr float HealThreatDistance = 6000.0f;

bool FCoreAthenaBotController::IsHealThreatened(float Now) const
{
    const AFortPawn* const Target = CurrentTarget.Get();
    return Now - LastHurtTime < 4.0f || (Target && bHasVisualLineOfSightOnTarget && (LastKnownPosition - LocationOf(Target)).Size() < HealThreatDistance);
}

bool FCoreAthenaBotController::ShouldBreakOffHeal()
{
    if (LastHurtTime >= HealStartTime)
    {
        return true;
    }
    AFortPawn* Target = CurrentTarget.Get();
    if (!Target || !bHasVisualLineOfSightOnTarget)
    {
        HealThreatWeapon = nullptr;
        return false;
    }
    const FVector ToBot = LastKnownPosition - LocationOf(Target);
    if (ToBot.Size() < HealThreatDistance)
    {
        return true;
    }
    AFortWeapon* const Weapon = AFortPawn::HasCurrentWeapon() ? static_cast<AFortWeapon*>(Target->CurrentWeapon) : nullptr;
    const int32_t Rounds = Weapon ? static_cast<int32_t>(Weapon->AmmoCount) : 0;
    const bool bShot = Weapon && HealThreatWeapon.Get() == Weapon && Rounds < HealThreatAmmo;
    HealThreatWeapon = Weapon;
    HealThreatAmmo = Rounds;
    // Its way: the enemy's body, which turns with its aim, within 10 degrees of the bot.
    const FVector Facing = reinterpret_cast<AActor*>(Target)->GetActorRotation().Vector();
    const FVector Way = Direction2D(LocationOf(Target), LastKnownPosition);
    return bShot && Facing.X * Way.X + Facing.Y * Way.Y > 0.985f * FMath::Sqrt(Facing.X * Facing.X + Facing.Y * Facing.Y);
}

void FCoreAthenaBotController::StartReload(float Now)
{
    if (EquippedIndex < 0 || EquippedIndex >= WeaponList.Num())
    {
        return;
    }
    const FCoreAthenaBotWeapon& Entry = WeaponList[EquippedIndex];
    const int32_t Missing = Entry.ClipSize - Entry.LoadedAmmo;
    float Time = Entry.ReloadTime;
    if (Entry.bReloadIndividualBullets && Entry.ClipSize > 0)
    {
        // A shell at a time; ReloadTime is a full magazine's (IndividualReloadTimeOf). Without the montage's sections,
        // the shells' share of it.
        const int32_t Shells = Entry.bInfiniteAmmo ? Missing : FMath::Min(Missing, FMath::Max(HeldCount(Ammo, Entry.AmmoDefinition), 1));
        Time = IndividualReloadTimeOf(EquippedWeapon.Get(), Entry.ReloadTime, Entry.ClipSize, Shells);
        if (Time <= 0.0f)
        {
            Time = Entry.ReloadTime * static_cast<float>(Shells) / static_cast<float>(Entry.ClipSize);
        }
    }
    StopFiring();
    ReloadIndex = EquippedIndex;
    ReloadUntil = Now + FMath::Max(Time, 0.3f);
    // The reload as players see a player's: the weapon's ReloadAnimation (the pawn's montage).
    if (UObject* Montage = ObjectOf(reinterpret_cast<UObject*>(EquippedWeapon.Get()), L"ReloadAnimation"))
    {
        PlayReplicatedMontage(Montage, 1.0f);
    }
}

void FCoreAthenaBotController::CancelReload()
{
    if (ReloadIndex >= 0)
    {
        PlayReplicatedMontage(nullptr, 0.0f, true);
    }
    ReloadIndex = -1;
    ReloadUntil = 0.0f;
}

void FCoreAthenaBotController::ManageWeapon(float Now)
{
#if WITH_SERVER_CODE
    // 8.30's _ManageWeapon: the weapon for the target's range (11.40's EquipBestWeapon, WeaponIndexForRange),
    // reloading from the bot's own ammo (no player controller's inventory to reload from) when the magazine is empty, or
    // out of a fight when it isn't full, and changing to a weapon with ammo.
    AFortWeapon* Weapon = EquippedWeapon.Get();
    if (bPickaxeEquipped || EquippedIndex < 0 || EquippedIndex >= WeaponList.Num())
    {
        if (HasUsableWeapon())
        {
            EquipWeapon(BestWeaponIndex());
        }
        return;
    }
    FCoreAthenaBotWeapon& Entry = WeaponList[EquippedIndex];
    if (!Weapon)
    {
        EquipWeapon(EquippedIndex);
        return;
    }
    Entry.LoadedAmmo = Weapon->AmmoCount;

    // A reload under way: the magazine fills once its time is up.
    if (ReloadIndex >= 0)
    {
        if (ReloadIndex != EquippedIndex)
        {
            CancelReload();
        }
        else if (Now >= ReloadUntil)
        {
            CancelReload();
            const int32_t Missing = FMath::Max(Entry.ClipSize - Entry.LoadedAmmo, 0);
            const int32_t Loaded = Entry.bInfiniteAmmo ? Missing : FMath::Min(HeldCount(Ammo, Entry.AmmoDefinition), Missing);
            if (Loaded > 0)
            {
                if (!Entry.bInfiniteAmmo)
                {
                    HeldCount(Ammo, Entry.AmmoDefinition) -= Loaded;
                }
                Entry.LoadedAmmo += Loaded;
                Weapon->AmmoCount = Entry.LoadedAmmo;
                Weapon->ForceNetUpdate();
                ++Reloads;
            }
        }
        return;
    }

    // The weapon for the range, while fighting a target in sight (a change takes a moment before the first shot).
    AFortPawn* Target = CurrentTarget.Get();
    if (Target && bHasVisualLineOfSightOnTarget && (Now >= NextWeaponSwitch || Entry.LoadedAmmo <= 0))
    {
        const float Distance = (LocationOf(Target) - LastKnownPosition).Size();
        const int32_t ForRange = LoadedWeaponIndexFor(WeaponIndexForRange(Distance), Distance);
        // Before the swap's 3 s are up, only from an empty gun to a loaded one.
        if (ForRange >= 0 && ForRange != EquippedIndex && (Now >= NextWeaponSwitch || WeaponList[ForRange].LoadedAmmo > 0))
        {
            const FCoreAthenaBotWeapon& Next = WeaponList[ForRange];
            // A loaded weapon as effective stays out (Core's: Epic's EquipBestWeapon would take the later of the two), and
            // a swap waits 3 s, which keeps a target at the edge of two guns' ranges from swapping them back and forth.
            // A launcher goes away for any other gun close by (WeaponIndexForRange).
            if (Entry.LoadedAmmo == 0 || GetWeaponEffectiveness(Next, Distance) > GetWeaponEffectiveness(Entry, Distance) || (Entry.Type == ECoreAthenaBotWeaponType::Launcher && Distance < LauncherMinDistance))
            {
                NextWeaponSwitch = Now + 3.0f;
                static int32_t LoggedSwitches = 0;
                if (LoggedSwitches++ < 10)
                {
                    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s changes from its %s to its %s for a target %.0f m away"), *BotName, WeaponTypeName(Entry.Type), WeaponTypeName(Next.Type), Distance / 100.0f);
                }
                EquipWeapon(ForRange);
                ++WeaponSwitches;
                NextShotTime = FMath::Max(NextShotTime, Now + 0.4f);
                return;
            }
        }
    }

    const bool bHasReserve = HasReserveFor(Entry);
    if (Entry.LoadedAmmo <= 0)
    {
        if (bHasReserve)
        {
            StartReload(Now);
            // In front of an enemy a player puts a build up first and reloads behind it (Core's): the build a hit gets, on
            // that build's own delay. Not for a one-round gun's reload after each shot.
            if (Target && bHasVisualLineOfSightOnTarget && Entry.ClipSize > 1 && ReloadUntil - Now > 1.0f)
            {
                DefensiveBuilding(Now, Target, L"reloads in front of", true);
            }
        }
        else if (HasUsableWeapon())
        {
            NextWeaponSwitch = Now + 1.0f;
            EquipWeapon(Target && bHasVisualLineOfSightOnTarget ? WeaponIndexForRange((LocationOf(Target) - LastKnownPosition).Size()) : BestWeaponIndex());
        }
        else
        {
            // Not a round left for any gun.
            EquipPickaxe();
        }
        return;
    }
    // Out of a fight a player tops the magazine up, then the other guns.
    if (!IsInCombat(Now) && Now >= NextWeaponSwitch && Now - LastMascotShotTime > 2.0f)
    {
        if (Entry.LoadedAmmo < Entry.ClipSize && bHasReserve)
        {
            StartReload(Now);
            return;
        }
        for (int32_t Index = 0; Index < WeaponList.Num(); ++Index)
        {
            const FCoreAthenaBotWeapon& Other = WeaponList[Index];
            if (Index != EquippedIndex && Other.LoadedAmmo < Other.ClipSize && HasReserveFor(Other))
            {
                NextWeaponSwitch = Now + 1.0f;
                EquipWeapon(static_cast<int32_t>(Index));
                return;
            }
        }
        // Everything loaded: the gun for the likeliest fight in hand.
        const int32_t Best = BestWeaponIndex();
        if (Best >= 0 && Best != EquippedIndex)
        {
            NextWeaponSwitch = Now + 1.0f;
            EquipWeapon(Best);
        }
    }
#endif
}

void FCoreAthenaBotController::FireShot(AFortPawn* Target, float Distance)
{
#if WITH_SERVER_CODE
    AFortPlayerPawnAthena* Pawn = GetPawn();
    AFortWeapon* Weapon = EquippedWeapon.Get();
    if (!Pawn || !Target)
    {
        return;
    }
    PlayFireMontage();
    if (State == ECoreAthenaBotState::Landed && !bPickaxeEquipped && Weapon && LastTickTime >= NextFiringNoiseTime)
    {
        NextFiringNoiseTime = LastTickTime + AIBotSkills.Perception.WeaponFiringLoudnessIgnoreTime;
        Manager->ReportFiringNoise(reinterpret_cast<AFortPawn*>(Pawn), static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData), LastTickTime);
    }
    FCoreAthenaBotWeapon* Held = !bPickaxeEquipped && EquippedIndex >= 0 && EquippedIndex < WeaponList.Num() ? &WeaponList[EquippedIndex] : nullptr;
    // CoreV2 #452: a bot's warmup brawl is for show. Its shots and swings still play and show their fire and hit cues,
    // but take no health from another bot or a player: the game mode's bAllowDamageInWarmup is the players' own damage,
    // and a bot's hit there is Core's. So neither the game's fire (its ability hits and damages by itself) nor the pawn's
    // fire input runs in the warmup, only Core's shot below, which stops before its damage.
    const bool bWarmupBrawl = State == ECoreAthenaBotState::Warmup;

    // The game's own shot where its fire works for the weapon (or isn't known yet): its ability aims along the
    // controller's rotation (the focal point, with the aim error in it), spends the ammo, hits and shows the shot.
    const int32_t* Known = Held ? WeaponFireWorks.Find(Held->WeaponDefinition) : nullptr;
    const bool bFireKnown = Known != nullptr;
    // Once one weapon's ability refuses a bot (3.0: no inventory owner), none is tried again.
    static bool bGameFireRefused = false;
    const bool bTryGameFire = !bWarmupBrawl && !bGameFireRefused && Weapon && Held && Weapon->AmmoCount > 0 && (!bFireKnown || *Known == 1);
    if (bTryGameFire)
    {
        const int32_t AmmoBefore = Weapon->AmmoCount;
        if (ActivateWeaponFire(Weapon))
        {
            ++NativeShots;
            if (!bFireKnown && WeaponFireCheckTime <= 0.0f)
            {
                WeaponFireAmmoBefore = AmmoBefore;
                WeaponFireCheckTime = Manager->GetGameMode()->GetWorld()->GetTimeSeconds() + 0.35f;
            }
            return;
        }
        if (!bFireKnown)
        {
            WeaponFireWorks.Add(Held->WeaponDefinition, 0);
            bGameFireRefused = true;
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's %s didn't activate its fire ability: Core fires the bots' weapons and sends their fire cue"), *BotName, *NameOf(Held->WeaponDefinition));
        }
    }
    // The pawn's fire input, for a gun (its ability doesn't run for a bot, see bGameFireRefused). Not for the pickaxe:
    // there the input starts the pickaxe's own melee ability (GAB_Melee_ImpactCombo_Athena activates for a bot, seen on
    // a headless 5.30), whose swing plays the same montage as PlayFireMontage above, and two plays of one montage in a
    // frame cancel out for the other players (PlayFireMontage, CoreV2 #389).
    if (!bPickaxeEquipped && !bWarmupBrawl)
    {
        Pawn->PawnStartFire(0);
    }
    if (Weapon && Held && Weapon->AmmoCount > 0)
    {
        Weapon->AmmoCount = Weapon->AmmoCount - 1;
    }

    // The hit: the shot's line, from the bot's eyes through its aim point (where its tracking has the target, plus the
    // shot's aim error), turned by the gun's reticle spread as a player's shot is (ApplyWeaponSpread, CoreV2 #637: the
    // bots' shots went straight down their aim, with no bloom), passes within the target's capsule, and nothing stands
    // between them. A shotgun's pellets each take their own line through the spread; the pellets that pass are its hit.
    const FVector Location = LocationOf(Pawn);
    const FVector Eye(Location.X, Location.Y, Location.Z + 60.0f);
    const FVector TargetLocation = LocationOf(Target);
    const FVector Center(TargetLocation.X, TargetLocation.Y, TargetLocation.Z + 20.0f);
    const FVector Tracked = TrackedTarget.Get() == Target ? FVector(TrackedTargetLocation.X, TrackedTargetLocation.Y, TrackedTargetLocation.Z + 20.0f) : Center;
    const FVector Aim = Tracked + AimError;
    const float ShotTime = LastTickTime;
    FVector Ray = Aim - Eye;
    float RayLength = Ray.Size();
    bool bHit = false;
    int32_t PelletsHit = 0;
    if (RayLength > 1.0f)
    {
        const FVector AimDirection = Ray * (1.0f / RayLength);
        const FVector ToTarget = Center - Eye;
        const auto PassesTarget = [&](const FVector& Direction)
        {
            const float Along = ToTarget | Direction;
            const FVector Closest = Eye + Direction * Along;
            return Along > 0.0f && Dist2D(Closest, Center) < 45.0f && FMath::Abs(Closest.Z - Center.Z) < 90.0f;
        };
        const int32_t Pellets = Held ? FMath::Max(Held->Pellets, 1) : 1;
        FVector FirstDirection = AimDirection;
        for (int32_t Pellet = 0; Pellet < Pellets; ++Pellet)
        {
            const FVector Direction = Held ? ApplyWeaponSpread(*Held, AimDirection, ShotTime) : AimDirection;
            FirstDirection = Pellet == 0 ? Direction : FirstDirection;
            PelletsHit += PassesTarget(Direction) ? 1 : 0;
        }
        bHit = PelletsHit > 0;
        // The tracer and the blocking trace follow the first pellet's line.
        Ray = FirstDirection * RayLength;
        RayLength = Ray.Size();
    }
    if (Held)
    {
        AddWeaponSpreadHeat(*Held, ShotTime);
    }
    // A wall, a build or the ground in the way stops the shot (both the Visibility and the weapon channel), and a
    // building piece it stops takes the shot's damage as a player's shot gives it.
    UObject* Blocker = nullptr;
    FVector BlockedAt;
    const FVector ShotEnd = RayLength > 1.0f ? Eye + Ray * ((FMath::Max(RayLength, Distance) + 100.0f) / RayLength) : Center;
    const bool bClear = HasClearShot(Pawn, Eye, bHit ? Center : ShotEnd, Target, &Blocker, &BlockedAt);
    const bool bOnTarget = bHit;
    bHit = bHit && bClear;
    if (Held)
    {
        RecordShot(Held->Type, Distance, bHit);
    }
    // A launcher's shot is its rocket, the game's projectile (FireProjectile, Core-Backend #371: the bots' rockets were
    // traced shots, unseen, that hurt without an explosion). The warmup brawl's is too, but for show (#452): its rocket
    // carries none of the fire ability's effects, so it flies and goes off without hurting anyone, where the game mode
    // allows warmup damage too. A 3.6 player's whole report was the warmup island's brawl, whose launchers fired traced
    // shots with no rocket.
    if (Weapon && Held && RayLength > 1.0f && FireProjectile(Weapon, Eye, Ray * (1.0f / RayLength), bHit ? reinterpret_cast<AActor*>(Target) : nullptr, bWarmupBrawl))
    {
        // The launch as the others hear and see it, the fire ability's WeaponFireCue (its sound and muzzle flash). The
        // rocket shows its own flight and explosion, so no impact cue goes with it.
        PlayWeaponFireCue(Weapon, bHit ? Center : !bClear ? BlockedAt : Eye + Ray * (5000.0f / RayLength));
        return;
    }
    if (Weapon && Held)
    {
        const FVector ShotImpact = bHit ? Center : !bClear ? BlockedAt : Eye + (RayLength > 1.0f ? Ray * (5000.0f / RayLength) : FVector());
        // Its tracer goes to where it hit (the target, what stopped it) or past the target for a miss.
        UObject* ShotHit = bHit ? reinterpret_cast<UObject*>(Target) : !bClear ? Blocker : nullptr;
        // An automatic gun's fire cue is held while its trigger is (PlayWeaponFireCue, CoreV2 #263); any other gun's
        // fires with each shot.
        const bool bHeldFireCue = UsesPersistentFireFX(Weapon);
        if (bHeldFireCue)
        {
            PlayWeaponFireCue(Weapon, ShotImpact);
        }
        // The shot reaches the other players as a player's does, its fire and its hit in one batch
        // (PlayBatchedDamageCues, CoreV2 #389); the two cues on their own where the pawn has no batch.
        if (!PlayBatchedDamageCues(Weapon, Eye, ShotImpact, ShotHit, !bHeldFireCue))
        {
            if (!bHeldFireCue)
            {
                PlayWeaponFireCue(Weapon, ShotImpact);
            }
            PlayWeaponImpactCue(Weapon, Eye, ShotImpact, ShotHit);
        }
    }
    if (!bClear)
    {
        static int32_t LoggedBlocks = 0;
        ABuildingSMActor* Building = Blocker ? Cast<ABuildingSMActor>(Blocker) : nullptr;
        float BuildingDamage = 0.0f;
        if (Building && Weapon && !Building->bDestroyed && Building->GetHealth() > 0.0f)
        {
            DamageBuilding(Building, Weapon, BuildingDamage);
        }
        BlockedShots += bOnTarget ? 1 : 0;
        if (bOnTarget && LoggedBlocks++ < 8)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's shot at %s is stopped by %s%s"), *BotName, *NameOf(reinterpret_cast<UObject*>(Target)), *NameOf(Blocker),
                *(Building ? FString::Printf(L" (%.0f damage to it)", BuildingDamage) : FString()));
        }
        return;
    }
    if (!bHit)
    {
        return;
    }
    // The warmup brawl's hit takes no health (bWarmupBrawl above, #452).
    if (bWarmupBrawl)
    {
        return;
    }
    // The pickaxe's swing deals its own stats row's DmgPB (FFortMeleeWeaponStats derives FFortBaseWeaponStats, like the guns'
    // rows, read from the pickaxe definition's WeaponStatHandle). 20 is only the last resort when the row can't be read
    // (an early build without the handle, or a definition without a row): the usual pickaxe value.
    float Damage = 20.0f;
    if (bPickaxeEquipped)
    {
        UFortWeaponItemDefinition* PickaxeWeapon = GetPickaxeWeapon();
        float RowDamage = 0.0f;
        if (PickaxeWeapon && ReadStat(PickaxeWeapon, L"DmgPB", RowDamage) && RowDamage > 0.0f)
        {
            Damage = RowDamage;
        }
    }
    else if (Held)
    {
        Damage = Held->Damage;
    }
    if (Held && Held->Pellets > 1 && Held->bHasSpread)
    {
        // A shotgun's pellets that passed through the target, each through the gun's spread (above).
        Damage *= static_cast<float>(PelletsHit);
    }
    else if (Held && Held->Pellets > 1)
    {
        // A row without the spread: all of the pellets close up, fewer with the distance 🟡.
        const float Share = FMath::Clamp(1.0f - (Distance - 400.0f) / 2000.0f, 0.25f, 1.0f);
        Damage *= static_cast<float>(Held->Pellets) * Share;
        PelletsHit = FMath::Max(FMath::RoundToInt(static_cast<float>(Held->Pellets) * Share), 1);
    }
    else
    {
        PelletsHit = 1;
    }
    // The game's damage where it decides the outcome itself (a player's pawn, and bots in solo playlists): the hit
    // numbers, the kill feed and the death are then the game's. Bots in team playlists take Core's damage, which downs
    // them (DBNO) while a teammate stands. Core's damage is the fallback when the game's deals none.
    float Dealt = 0.0f;
    if (Weapon && Manager->UsesGameDamage(Target))
    {
        Manager->NoteBotHit(this, Target);
        if (DamagePawn(Target, Weapon, PelletsHit, Dealt))
        {
            return;
        }
    }
    Manager->ApplyBotDamage(this, Target, Damage, Held ? Held->WeaponDefinition : nullptr);
#endif
}

FVector FCoreAthenaBotController::ApplyWeaponSpread(FCoreAthenaBotWeapon& Weapon, const FVector& Direction, float Now) const
{
    if (!Weapon.bHasSpread)
    {
        return Direction;
    }
    const FCoreAthenaBotWeaponSpread& Spread = Weapon.Spread;
    float HeatMin = 0.0f;
    float HeatMax = 0.0f;
    float CoolMin = 0.0f;
    float CoolMax = 0.0f;
    SpreadCurveRange(Spread.HeatX, HeatMin, HeatMax);
    SpreadCurveRange(Spread.CoolX, CoolMin, CoolMax);
    if (Weapon.CurrentReticleSpread < 0.0f)
    {
        Weapon.CurrentReticleSpread = HeatMin;
    }
    // The cooling a player's weapon does every frame from RecoilRecoveryDelay after its last shot (0x95C590), caught up
    // here a server frame (30 Hz) at a time.
    if (Weapon.LastFireTime >= 0.0f)
    {
        const float CoolFrom = FMath::Max(Weapon.LastFireTime + Spread.RecoilRecoveryDelay, Weapon.LastSpreadUpdateTime);
        float Cooling = Now - CoolFrom;
        if (Cooling > 30.0f)
        {
            Weapon.CurrentReticleSpread = CoolMin;
            Cooling = 0.0f;
        }
        constexpr float FrameSeconds = 1.0f / 30.0f;
        while (Cooling > 0.0f && Weapon.CurrentReticleSpread > CoolMin)
        {
            const float Step = FMath::Min(Cooling, FrameSeconds);
            Weapon.CurrentReticleSpread = FMath::Clamp(Weapon.CurrentReticleSpread - EvalSpreadCurve(Spread.CoolX, Spread.CoolY, Weapon.CurrentReticleSpread) * Step, CoolMin, CoolMax);
            Cooling -= Step;
        }
    }
    Weapon.LastSpreadUpdateTime = FMath::Max(Weapon.LastSpreadUpdateTime, Now);
    // The multiplier (0x95C590): aiming down sights, standing still, in the air. 0x95C590 eases each multiplier to its
    // value (and the sights over ADSTransitionInTime); a bot's shot takes the value itself.
    float Multiplier = bTargeting ? Spread.SpreadDownsights : 1.0f;
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UCharacterMovementComponent* Movement = Pawn ? static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->CharacterMovement : nullptr;
    if (Movement)
    {
        // EMovementMode::MOVE_Falling.
        constexpr uint8_t MoveFalling = 3;
        if (static_cast<FVector>(Movement->Velocity).Size() < FMath::Max(Spread.MinSpeedForSpreadMultiplier, 0.0f))
        {
            Multiplier *= Spread.StandingStillSpreadMultiplier;
        }
        if (Movement->MovementMode == MoveFalling)
        {
            Multiplier *= Spread.AthenaJumpingFallingSpreadMultiplier;
        }
    }
    // The reticle spread is the cone's full angle in degrees, so the half-angle is half of it: the HUD's reticle (9.00 IDB
    // 0xFFFF8008277E81E0, 11.30 the same) draws its circle at tan(Spread * 0.5 * Multiplier * PI/180) / tan(FOV/2) of the
    // half screen, and the shotgun's consistent pellet pattern (0xFFFF80082598AE60, called at 0xFFFF8008259A1A97) takes
    // its radius as the spread curve's middle times PI/360. A bot's shot lands inside the circle a player's reticle shows.
    const float HalfAngleDegrees = FMath::Max(Weapon.CurrentReticleSpread * Multiplier * 0.5f, 0.0f);
    return FMath::VRandCone(Direction, HalfAngleDegrees * (3.14159265f / 180.0f));
}

void FCoreAthenaBotController::AddWeaponSpreadHeat(FCoreAthenaBotWeapon& Weapon, float Now) const
{
    if (!Weapon.bHasSpread)
    {
        return;
    }
    const FCoreAthenaBotWeaponSpread& Spread = Weapon.Spread;
    float HeatMin = 0.0f;
    float HeatMax = 0.0f;
    SpreadCurveRange(Spread.HeatX, HeatMin, HeatMax);
    const float Current = Weapon.CurrentReticleSpread < 0.0f ? HeatMin : Weapon.CurrentReticleSpread;
    Weapon.CurrentReticleSpread = FMath::Clamp(Current + EvalSpreadCurve(Spread.HeatX, Spread.HeatY, Current) * Spread.Spread, HeatMin, HeatMax);
    Weapon.LastFireTime = Now;
    Weapon.LastSpreadUpdateTime = Now;
}

// What the shooter's client sends when its copy of a bullet touches a pawn (AFortProjectileAthena::
// ServerNotifyPawnHit): the blocking hit on the pawn, from where the bullet started.
static void NotifyBulletPawnHit(AFortProjectileAthena* Bullet, AFortPawn* Target, const FVector& From)
{
    UScriptStruct* HitStruct = AFortProjectileAthena::HitResultStruct();
    if (!HitStruct || !Bullet || !Target || Target->bIsDying)
    {
        return;
    }
    const FVector TargetLocation = LocationOf(reinterpret_cast<AActor*>(Target));
    const FVector To(TargetLocation.X, TargetLocation.Y, TargetLocation.Z + 20.0f);
    FStructValue Hit(HitStruct);
    FillShotHit(HitStruct, static_cast<uint8_t*>(Hit.Get()), From, To, reinterpret_cast<UObject*>(Target),
        reinterpret_cast<UObject*>(static_cast<USceneComponent*>(reinterpret_cast<AActor*>(Target)->RootComponent)), true);
    Bullet->ServerNotifyPawnHit(Hit.Get());
}

bool FCoreAthenaBotController::FireProjectile(AFortWeapon* Weapon, const FVector& Start, const FVector& Direction, AActor* HomingTarget, bool bForShow, const FCoreAthenaBotThrowable* Throwable,
    float ThrowSpeed)
{
#if WITH_SERVER_CODE
    // What a player's launcher shot runs on the server: the fire ability (GA_Ranged_GenericProjectileExplosive_Athena, a
    // UFortGameplayAbility_RangedWeapon) makes the specs of its Hit and Explode containers and hands them, with the
    // shot's target data, to AFortWeaponRanged::SpawnProjectile (1.11 0x9C20A0): the weapon data's projectile template,
    // UFortKismetLibrary::SpawnProjectile from the trace's start along its direction (both rotations the direction's,
    // bUseDefaultPhysics, the trace's hit actor as the homing target, no initial speed, gravity 1). A bot's fire ability
    // doesn't activate (FireShot), so Core makes the specs from the containers for the bot's ability system
    // (UFortKismetLibrary::MakeGameplayEffectContainerSpecFromAbilityComponent) and calls the same spawn.
    // A throwable's ability (GA_Athena_Grenade_WithTrajectory's Server_SpawnProjectile and SetupGrenade) spawns its
    // projectile through UAbilityTask_SpawnProjectile with its own speed and gravity (bUseDefaultPhysics false: 8.51
    // 0x135D670 then takes InitialSpeed and GravityScale), no hit container and the explosion's, and gives the spawned
    // projectile the Explode.Additional container, which is what damages the buildings
    // (AFortProjectileBase::AddAdditionalExplodeEffectContainer).
    FBotUpdateStep Step(*this, L"projectile", reinterpret_cast<UObject*>(Weapon));
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UAbilitySystemComponent* AbilitySystem = Pawn ? static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent) : nullptr;
    UObject* Definition = Weapon ? reinterpret_cast<UObject*>(static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData)) : nullptr;
    // The weapons whose shot can't be made the game's way (logged once each): Core traces theirs.
    static TSet<const UObject*> Refused;
    if (!Definition || !AbilitySystem || Refused.Contains(Definition))
    {
        return false;
    }
    UFortWeaponRangedItemDefinition* RangedDefinition = Cast<UFortWeaponRangedItemDefinition>(Definition);
    // A weapon that traces its shots has no projectile (AFortWeaponRanged::IsProjectileWeapon).
    UClass* ProjectileClass = RangedDefinition ? RangedDefinition->GetProjectileTemplate() : nullptr;
    if (!ProjectileClass)
    {
        return false;
    }
    const UObject* AbilityObject = WeaponFireAbilityOf(Pawn, Weapon);
    const UFortGameplayAbility* Ability = AbilityObject && AbilityObject->IsA(UFortGameplayAbility::StaticClass()) ? reinterpret_cast<const UFortGameplayAbility*>(AbilityObject) : nullptr;
    UScriptStruct* ContainerStruct = FFortGameplayEffectContainer::StaticStruct();
    UScriptStruct* SpecStruct = FFortGameplayEffectContainerSpec::StaticStruct();
    UProperty* TargetSpecsProperty = SpecStruct ? SpecStruct->FindPropertyByName(FName(L"TargetGameplayEffectSpecs", FNAME_Find)) : nullptr;
    static UFunction* GetEffectContext = FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary:GetEffectContext");
    static UClass* AbilityLibrary = FindObject<UClass>(nullptr, L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary");
    const FName HitTag = Throwable ? FName() : FName(L"Gameplay.Application.Hit", FNAME_Find);
    const FName ExplodeTag = Throwable ? Throwable->ExplodeTag : FName(L"Gameplay.Application.Explode", FNAME_Find);
    static UFunction* AddAdditionalExplode = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortProjectileBase:AddAdditionalExplodeEffectContainer");
    const FName AdditionalTag = Throwable && AddAdditionalExplode ? FName(*(ExplodeTag.ToString() + L".Additional"), FNAME_Find) : FName();
    // The warmup brawl's rocket (bForShow) carries no effect: its specs stay empty, so it needs none of the pieces below.
    if (!bForShow && (!Ability || !ContainerStruct || !SpecStruct || !TargetSpecsProperty || !TargetSpecsProperty->GetClass()->HasAnyCastFlag(CASTCLASS_UArrayProperty) || !GetEffectContext
        || !AbilityLibrary || ExplodeTag.IsNone()))
    {
        Refused.Add(Definition);
        UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: %s's %s has projectile %s, but its shot can't be made the game's way (fire ability %s, containers %s, specs %s, GetEffectContext %s, Explode tag %s): Core traces it"),
            *BotName, *NameOf(Definition), *NameOf(reinterpret_cast<UObject*>(ProjectileClass)), *NameOf(AbilityObject), ContainerStruct ? L"found" : L"missing",
            SpecStruct && TargetSpecsProperty ? L"found" : L"missing", GetEffectContext ? L"found" : L"missing", ExplodeTag.IsNone() ? L"missing" : L"found");
        return false;
    }

    // The two containers' specs, each effect's context made the weapon's shot's (SetWeaponShotContext), as the ability's
    // own context has it for a player: the explosion's damage then comes from the weapon's stats row, by the bot.
    FStructValue HitSpec(SpecStruct);
    FStructValue ExplodeSpec(SpecStruct);
    FStructValue AdditionalSpec(SpecStruct);
    int32_t Effects[3] = {};
    const FName Tags[3] = { HitTag, ExplodeTag, AdditionalTag };
    FStructValue* Specs[3] = { &HitSpec, &ExplodeSpec, &AdditionalSpec };
    UObject* LibraryDefault = !bForShow ? AbilityLibrary->GetDefaultObject() : nullptr;
    for (int32_t Index = 0; Index < 3 && !bForShow; ++Index)
    {
        if (Tags[Index].IsNone())
        {
            continue;
        }
        FStructValue Container(ContainerStruct);
        if (!Ability->BP_GetGameplayEffectContainer(FGameplayTag{ Tags[Index] }, Container.Get())
            || !UFortKismetLibrary::MakeGameplayEffectContainerSpecFromAbilityComponent(Container.Get(), AbilitySystem, 1, Specs[Index]->Get()))
        {
            // Not every throwable's ability has the additional container.
            if (Index == 2)
            {
                continue;
            }
            Refused.Add(Definition);
            UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: %s's fire ability %s made no spec of its %s container (BP_GetGameplayEffectContainer, MakeGameplayEffectContainerSpecFromAbilityComponent): Core traces %s's shots"),
                *BotName, *NameOf(AbilityObject), *Tags[Index].ToString(), *NameOf(Definition));
            return false;
        }
        // TargetGameplayEffectSpecs: a TArray of FGameplayEffectSpecHandle, read as its bytes.
        const TArray<uint8_t>& SpecHandles = *TargetSpecsProperty->ContainerPtrToValuePtr<TArray<uint8_t>>(Specs[Index]->Get());
        UProperty* HandleProperty = static_cast<UArrayProperty*>(TargetSpecsProperty)->Inner;
        const int32_t HandleSize = HandleProperty ? static_cast<int32_t>(HandleProperty->ElementSize) : 0;
        for (int32_t Handle = 0; Handle < SpecHandles.Num() && HandleSize > 0; ++Handle)
        {
            Reflection::FParams Context(GetEffectContext, true);
            const void* SpecHandle = SpecHandles.GetData() + static_cast<size_t>(Handle) * static_cast<size_t>(HandleSize);
            if (Context.CopyStruct(L"SpecHandle", SpecHandle) && Context.Call(LibraryDefault) && SetWeaponShotContext(Context.GetAddress(L"ReturnValue"), Pawn, Weapon))
            {
                ++Effects[Index];
            }
        }
    }
    // An explosion without an effect would be for show only; Core's traced shot deals the damage then.
    if (!bForShow && Effects[0] + Effects[1] == 0)
    {
        Refused.Add(Definition);
        UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: %s's fire ability %s gives its projectile no hit or explosion effect: Core traces %s's shots"), *BotName, *NameOf(AbilityObject), *NameOf(Definition));
        return false;
    }

    // Started just ahead of the bot (Core's 🟡: the game starts it at the trace's start, the player's view), clear of its
    // own capsule.
    const FVector SpawnLocation = Throwable ? Start : Start + Direction * 80.0f;
    const FRotator Rotation = Direction.Rotation();
    AActor* Projectile = UFortKismetLibrary::SpawnProjectile(ProjectileClass, reinterpret_cast<AActor*>(Weapon), SpawnLocation, Rotation, Rotation, HitSpec.Get(), ExplodeSpec.Get(),
        !Throwable, HomingTarget, Throwable ? ThrowSpeed : 0.0f, Throwable ? Throwable->GravityScale : 1.0f, 0.0f);
    if (Projectile && Effects[2] > 0)
    {
        Reflection::FParams Additional(AddAdditionalExplode, true);
        if (Additional.CopyStruct(L"ExplodeContainer", AdditionalSpec.Get()))
        {
            Additional.Call(Projectile);
        }
    }
    // Logged once each: a weapon's first rocket for show and its first one in the match.
    // Keyed by the definition, with its low bit for bForShow (objects are aligned, so it is free).
    static TMap<uintptr_t, int32_t> Logged;
    int32_t& Count = Logged.FindOrAdd(reinterpret_cast<uintptr_t>(Definition) | (bForShow ? 1 : 0));
    if (!Projectile)
    {
        if (Count++ < 2)
        {
            UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: %s's %s spawned no %s (UFortKismetLibrary::SpawnProjectile): Core traces the shot"), *BotName, *NameOf(Definition), *NameOf(reinterpret_cast<UObject*>(ProjectileClass)));
        }
        return false;
    }
    // A bullet's server copy has no collision (AFortProjectileAthena): its pawn hit is the shooter's client's report,
    // ServerNotifyPawnHit, which a bot has no client to send (CoreV2 #670: the bots' sniper shots hurt no one). Core
    // sends it as that client would, when the bullet reaches the pawn its shot hit. A build whose server copy collides
    // hits the pawn itself.
    AFortProjectileAthena* Bullet = !bForShow && HomingTarget ? Cast<AFortProjectileAthena>(reinterpret_cast<UObject*>(Projectile)) : nullptr;
    AFortPawn* HitPawn = Bullet ? Cast<AFortPawn>(reinterpret_cast<UObject*>(HomingTarget)) : nullptr;
    UPrimitiveComponent* BulletCollision = HitPawn ? Cast<UPrimitiveComponent>(reinterpret_cast<UObject*>(static_cast<USceneComponent*>(Projectile->RootComponent))) : nullptr;
    // ECollisionEnabled::NoCollision.
    constexpr uint8_t NoCollision = 0;
    const bool bReportsPawnHit = BulletCollision && AFortProjectileAthena::HitResultStruct() && UPrimitiveComponent::FindStaticFunction_GetCollisionEnabled()
        && BulletCollision->GetCollisionEnabled() == NoCollision;
    float FlightTime = 0.0f;
    if (bReportsPawnHit)
    {
        UProjectileMovementComponent* Movement = Bullet->ProjectileMovementComponent;
        const float Speed = Movement ? static_cast<FVector>(Movement->Velocity).Size() : 0.0f;
        FlightTime = Speed > 1.0f ? (LocationOf(HomingTarget) - SpawnLocation).Size() / Speed : 0.0f;
        UWorld* World = Pawn->GetWorld();
        if (FlightTime > 0.01f && World)
        {
            const FWeakObjectPtr WeakBullet(reinterpret_cast<UObject*>(Bullet));
            const FWeakObjectPtr WeakTarget(reinterpret_cast<UObject*>(HitPawn));
            FTimerHandle Handle;
            World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakBullet, WeakTarget, SpawnLocation]()
            {
                NotifyBulletPawnHit(static_cast<AFortProjectileAthena*>(WeakBullet.Get()), static_cast<AFortPawn*>(WeakTarget.Get()), SpawnLocation);
            }), FlightTime, false);
        }
        else
        {
            NotifyBulletPawnHit(Bullet, HitPawn, SpawnLocation);
        }
    }
    if (Count++ < 1)
    {
        APawn* ProjectileInstigator = Projectile->Instigator;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's %s fires %s the game's way (%sinstigator %s)"), *BotName, *NameOf(Definition), *NameOf(reinterpret_cast<UObject*>(Projectile)),
            *(bForShow ? FString(L"for show in the warmup, no effects; ") : FString::Printf(L"%d hit and %d explosion effects; ", Effects[0], Effects[1])), *NameOf(reinterpret_cast<UObject*>(ProjectileInstigator)));
    }
    static int32_t LoggedPawnHits = 0;
    if (bReportsPawnHit && LoggedPawnHits++ < 3)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's %s has no collision on the server; Core reports its hit on %s in %.2f s (AFortProjectileAthena::ServerNotifyPawnHit)"), *BotName,
            *NameOf(reinterpret_cast<UObject*>(Projectile)), *NameOf(reinterpret_cast<UObject*>(HitPawn)), FlightTime);
    }
    return true;
#else
    return false;
#endif
}

void FCoreAthenaBotController::StopFiring()
{
    RemoveWeaponFireCue();
    EndShot();
    // The trigger is let go: a held full-auto burst ends (the next press stays due when it was).
    BurstUntil = 0.0f;
}

void FCoreAthenaBotController::EndShot()
{
    if (!bFiring)
    {
        return;
    }
    bFiring = false;
    ReleaseWeaponFire();
    if (AFortPlayerPawnAthena* Pawn = GetPawn())
    {
        Pawn->PawnStopFire(0);
    }
}

void FCoreAthenaBotController::SetTargeting(bool bNewTargeting)
{
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || bNewTargeting == bTargeting)
    {
        return;
    }
    static UBoolProperty* TargetingProperty = static_cast<UBoolProperty*>(AFortPlayerPawn::StaticClass()->FindPropertyByName(FName(L"bIsTargeting", FNAME_Find)));
    if (!TargetingProperty)
    {
        return;
    }
    bTargeting = bNewTargeting;
    TargetingProperty->SetPropertyValue(reinterpret_cast<uint8_t*>(Pawn) + TargetingProperty->GetOffset_ForInternal(), bNewTargeting);
    // 11.40's range attack evaluator, as the targeting starts (11.31 0x7FF6B9F2CBD0): with a weapon whose
    // GetShotDelayAfterTargeting is above 0 (11.40: only the sniper's, 2-4 s), the trigger is let go and the next shot
    // waits that long after it.
    if (bNewTargeting && !bPickaxeEquipped)
    {
        const FCoreAthenaBotWeapon* Held = EquippedIndex >= 0 && EquippedIndex < WeaponList.Num() ? &WeaponList[EquippedIndex] : nullptr;
        const float Delay = RangedWeaponSkillOf(Held).ShotDelayAfterTargeting;
        if (Held && Delay > 0.0f)
        {
            EndShot();
            BurstUntil = 0.0f;
            NextShotTime = FMath::Max(NextShotTime, LastTickTime + Delay);
        }
    }
    // The movement style follows, as AFortPlayerPawn's targeting change updates it (walking while aiming).
    SetMovementStyle(MovementStyle == StyleSprinting, LastTickTime);
    Pawn->ForceNetUpdate();
}

const FCoreAthenaBotRangedWeaponSkill& FCoreAthenaBotController::RangedWeaponSkillOf(const FCoreAthenaBotWeapon* Weapon) const
{
    // 11.40's UFortAthenaAIBotRangeAttackDigestedSkillSet::GetRangedWeaponSkill; the pickaxe (no entry) takes Default.
    const int32_t Category = Weapon ? FMath::Clamp(static_cast<int32_t>(Weapon->RangedSkillCategory), 0, static_cast<int32_t>(ECoreAthenaBotRangedWeaponCategory::Count) - 1) : 0;
    return AIBotSkills.RangedWeaponSkills[Category];
}

bool FCoreAthenaBotController::CanFireWeapon() const
{
    // A player's weapon fires only where AFortWeapon::CanFire allows it (6.20 0x13D0E50), which wants its pawn's weapon
    // out (AFortPawn::IsWeaponHolstered). The skydive holsters it: AFortPlayerPawnAthena::Tick adds HolsterSkydiving on
    // the server while bLocalIsSkydiving is set, and the skydive's end takes it out (6.20 0x1240170, 0x1216670). Core's
    // bot shot doesn't go through the weapon's CanFire (FireShot: the weapon's ability refuses a bot), so the bot asks the
    // pawn itself. The pawn's own skydive and glider flags count too, for a build that doesn't reflect the holster (the
    // SDKs from 3.0 on all do) and an open glider the game didn't holster for.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn)
    {
        return false;
    }
    return !Pawn->IsWeaponHolstered() && !Pawn->bIsSkydiving && !Pawn->bIsParachuteOpen;
}

bool FCoreAthenaBotController::ActivateWeaponFire(AFortWeapon* Weapon)
{
#if WITH_SERVER_CODE
    // A player's fire input activates the weapon's primary fire ability on their ability system (the player state's,
    // the pawn its avatar). The bot's controller is local to the server, so the ability runs here as a listen
    // server's own player's does.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UAbilitySystemComponent* AbilitySystem = Pawn ? static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent) : nullptr;
    if (!AbilitySystem || !Weapon || !AFortWeapon::HasPrimaryAbilitySpecHandle())
    {
        return false;
    }
    const FGameplayAbilitySpecHandle Handle = Weapon->PrimaryAbilitySpecHandle;
    FGameplayAbilitySpec* Spec = Handle.IsValid() ? AbilitySystem->FindAbilitySpecFromHandle(Handle) : nullptr;
    static int32_t Logged = 0;
    if (!Spec)
    {
        if (Logged++ < 3)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's %s has no fire ability to activate (handle %d, %d abilities on %s)"), *BotName, *NameOf(static_cast<UObject*>(static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData))),
                Handle.Handle, AbilitySystem->ActivatableAbilities.Items.Num(), *NameOf(reinterpret_cast<UObject*>(AbilitySystem)));
        }
        return false;
    }
    const bool bActivated = AbilitySystem->TryActivateAbility(Handle);
    if (!bActivated && Logged++ < 3)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's fire ability %s didn't activate (handle %d)"), *BotName, *NameOf(reinterpret_cast<UObject*>(static_cast<UGameplayAbility*>(Spec->Ability))), Handle.Handle);
    }
    bWeaponFireActive = bActivated;
    return bActivated;
#else
    return false;
#endif
}

void FCoreAthenaBotController::ReleaseWeaponFire()
{
#if WITH_SERVER_CODE
    // The fire input let go: an automatic weapon's ability waits for it (WaitInputRelease) and ends.
    if (!bWeaponFireActive)
    {
        return;
    }
    bWeaponFireActive = false;
    AFortPlayerPawnAthena* Pawn = GetPawn();
    AFortWeapon* Weapon = EquippedWeapon.Get();
    UAbilitySystemComponent* AbilitySystem = Pawn ? static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent) : nullptr;
    if (AbilitySystem && Weapon && AFortWeapon::HasPrimaryAbilitySpecHandle())
    {
        AbilitySystem->ServerSetInputReleased(Weapon->PrimaryAbilitySpecHandle);
    }
#endif
}

void FCoreAthenaBotController::PlayWeaponFireCue(AFortWeapon* Weapon, const FVector& ImpactLocation)
{
#if WITH_SERVER_CODE
    // The game's fire ability can't run for a bot: its cost check wants an inventory owner ("has a durability cost but
    // isn't being activated by an inventory owner"), which 8.30's AFortAthenaAIBotController is (it owns an
    // AFortInventory) and a stock AAIController isn't. So Core fires the shot and sends what the ability would show: its
    // WeaponFireCue, executed on every client through the pawn's multicast, as GA_Ranged_GenericDamage does.
    static UScriptStruct* CueParametersStruct = FindObject<UScriptStruct>(nullptr, L"/Script/GameplayAbilities.GameplayCueParameters");
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UFunction* Multicast = PawnCueMulticast(Pawn, L"NetMulticast_InvokeGameplayCueExecuted_WithParams");
    const UObject* Ability = WeaponFireAbilityOf(Pawn, Weapon);
    if (!Multicast || !CueParametersStruct || !Ability)
    {
        static int32_t LoggedMissing = 0;
        if (LoggedMissing++ < 3)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's shot sends no fire cue (multicast %s, cue parameters %s, ability %s)"), *BotName, Multicast ? L"found" : L"missing",
                CueParametersStruct ? L"found" : L"missing", *NameOf(Ability));
        }
        return;
    }
    const FName* Found = CueTags.Find(Ability);
    if (!Found)
    {
        FName Tag(L"GameplayCue.Weapons.Activation", FNAME_Find);
        UProperty* CueProperty = Ability->GetClass()->FindPropertyByName(FName(L"WeaponFireCue", FNAME_Find));
        if (CueProperty)
        {
            const FGameplayTagContainer& Cues = *reinterpret_cast<const FGameplayTagContainer*>(reinterpret_cast<const uint8_t*>(Ability) + CueProperty->GetOffset_ForInternal());
            if (Cues.GameplayTags.Num() > 0)
            {
                Tag = Cues.GameplayTags[0].TagName;
            }
        }
        Found = &CueTags.Add(Ability, Tag);
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's fire cue is %s"), *NameOf(Ability), *Tag.ToString());
    }
    if (Found->IsNone())
    {
        return;
    }
    // An automatic gun's fire effects loop from the first shot until the cue is removed (PlayWeaponFireFX keeps
    // bIsPlayingFireFX for a weapon with bPersistentFireFX), so its cue is held while the trigger is, not executed per
    // shot: an executed one started the loop on every client and nothing ever stopped it (CoreV2 #263: the bots' guns
    // kept their firing animation after they stopped shooting).
    // (Where the cue can't be added, the executed one goes out as before.)
    if (UsesPersistentFireFX(Weapon))
    {
        if (FireCueTag == *Found && FireCueAbilitySystem.Get())
        {
            return;
        }
        RemoveWeaponFireCue();
        if (AddWeaponFireCue(Weapon, *Found, ImpactLocation))
        {
            return;
        }
    }

    Reflection::FParams Params(Multicast, true);
    Params.Set(L"GameplayCueTag", FGameplayTag{ *Found });
    uint8_t* CueParameters = static_cast<uint8_t*>(Params.GetAddress(L"GameplayCueParameters"));
    if (!CueParameters)
    {
        return;
    }
    FillWeaponCueParameters(CueParameters, Pawn, Weapon, ImpactLocation);
    // On each client the cue reaches the weapon through the pawn (3.3): the multicast's body (0xA25440) hands it to the
    // pawn's ability system, whose avatar's IGameplayCueInterface::HandleGameplayCue (0x54BF60) finds no handler for the
    // tag on the pawn but AFortPawn::GameplayCue, its catch-all for GameplayCue.* (0xE4D340), which forwards it to the
    // pawn's CurrentWeapon (ForwardGameplayCueToTarget); AFortWeapon::GameplayCue_Weapons_Activation then plays the shot's
    // sound and muzzle flash. So the weapon fired has to be the pawn's CurrentWeapon, as it is for a player.
    if (AFortPawn::HasCurrentWeapon() && static_cast<AFortWeapon*>(Pawn->CurrentWeapon) != Weapon)
    {
        static int32_t LoggedNotCurrent = 0;
        if (LoggedNotCurrent++ < 5)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's fire cue is for %s, but its pawn's CurrentWeapon is %s: clients play it on that one"), *BotName, *NameOf(reinterpret_cast<UObject*>(Weapon)),
                *NameOf(reinterpret_cast<UObject*>(static_cast<AFortWeapon*>(Pawn->CurrentWeapon))));
        }
    }
    Params.Call(reinterpret_cast<UObject*>(Pawn));
#endif
}

bool FCoreAthenaBotController::AddWeaponFireCue(AFortWeapon* Weapon, FName Tag, const FVector& ImpactLocation)
{
#if WITH_SERVER_CODE
    // UAbilitySystemComponent::AddGameplayCue_Internal into the ability system's ActiveGameplayCues, as the ranged fire
    // ability adds its WeaponFireCue. The cue reaches each client in the ability system's replication (its player
    // state's), which runs its WhileActive on the avatar: the pawn hands it to its CurrentWeapon (AFortPawn::GameplayCue,
    // 0xE4D340), which starts the looping fire effects for a pawn it doesn't control.
    static UProperty* CuesProperty = UAbilitySystemComponent::StaticClass()->FindPropertyByName(FName(L"ActiveGameplayCues", FNAME_Find));
    static UScriptStruct* CueStruct = FActiveGameplayCue::StaticStruct();
    static UProperty* ParametersProperty = CueStruct ? CueStruct->FindPropertyByName(FName(L"Parameters", FNAME_Find)) : nullptr;
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UAbilitySystemComponent* AbilitySystem = Pawn ? static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent) : nullptr;
    if (!AbilitySystem || !CuesProperty || !CueStruct || !ParametersProperty || Tag.IsNone())
    {
        static int32_t LoggedMissing = 0;
        if (LoggedMissing++ < 3)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's held fire cue can't be added (ability system %s, ActiveGameplayCues %s, ActiveGameplayCue %s)"), *BotName,
                AbilitySystem ? L"found" : L"missing", CuesProperty ? L"found" : L"missing", CueStruct && ParametersProperty ? L"found" : L"missing");
        }
        return false;
    }
    FActiveGameplayCueContainer& Cues = *reinterpret_cast<FActiveGameplayCueContainer*>(reinterpret_cast<uint8_t*>(AbilitySystem) + CuesProperty->GetOffset_ForInternal());
    FActiveGameplayCue& Cue = Cues.AddCue(FGameplayTag{ Tag });
    FillWeaponCueParameters(reinterpret_cast<uint8_t*>(&Cue) + ParametersProperty->GetOffset_ForInternal(), Pawn, Weapon, ImpactLocation);
    FireCueTag = Tag;
    FireCueAbilitySystem = AbilitySystem;
    if (AActor* Owner = AbilitySystem->GetOwner())
    {
        Owner->ForceNetUpdate();
    }
    return true;
#else
    return false;
#endif
}

void FCoreAthenaBotController::RemoveWeaponFireCue()
{
#if WITH_SERVER_CODE
    // UAbilitySystemComponent::RemoveGameplayCue_Internal, as the ranged fire ability's EndAbility removes its
    // WeaponFireCue: each client runs the cue's Removed, and the weapon stops its fire effects (StopWeaponFireFX).
    if (FireCueTag.IsNone())
    {
        return;
    }
    const FName Tag = FireCueTag;
    FireCueTag = FName();
    FireCueUntil = 0.0f;
    UAbilitySystemComponent* AbilitySystem = FireCueAbilitySystem.Get();
    FireCueAbilitySystem = nullptr;
    static UProperty* CuesProperty = UAbilitySystemComponent::StaticClass()->FindPropertyByName(FName(L"ActiveGameplayCues", FNAME_Find));
    if (!AbilitySystem || !CuesProperty)
    {
        return;
    }
    FActiveGameplayCueContainer& Cues = *reinterpret_cast<FActiveGameplayCueContainer*>(reinterpret_cast<uint8_t*>(AbilitySystem) + CuesProperty->GetOffset_ForInternal());
    if (Cues.RemoveCue(FGameplayTag{ Tag }))
    {
        if (AActor* Owner = AbilitySystem->GetOwner())
        {
            Owner->ForceNetUpdate();
        }
    }
#endif
}

void FCoreAthenaBotController::PlayWeaponImpactCue(AFortWeapon* Weapon, const FVector& Start, const FVector& End, UObject* HitActor)
{
#if WITH_SERVER_CODE
    // What the ranged fire ability sends for each hit of its trace: its effect containers' ImpactCues executed with the
    // hit in the cue's effect context (FGameplayCueParameters::EffectContext, whose GetHitResult the weapon reads). Clients
    // play the tracer for a pawn they don't control only (the bot's pawn on every client).
    static UFunction* MakeContext = FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemComponent:MakeEffectContext");
    static UScriptStruct* CueParametersStruct = FindObject<UScriptStruct>(nullptr, L"/Script/GameplayAbilities.GameplayCueParameters");
    static UStructProperty* ContextProperty = CueParametersStruct ? static_cast<UStructProperty*>(CueParametersStruct->FindPropertyByName(FName(L"EffectContext", FNAME_Find))) : nullptr;
    static UScriptStruct* ContainerStruct = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.FortGameplayEffectContainer");
    static UProperty* ImpactCuesProperty = ContainerStruct ? ContainerStruct->FindPropertyByName(FName(L"ImpactCues", FNAME_Find)) : nullptr;
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UFunction* Multicast = PawnCueMulticast(Pawn, L"NetMulticast_InvokeGameplayCueExecuted_WithParams");
    UAbilitySystemComponent* AbilitySystem = Pawn ? static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent) : nullptr;
    const UObject* Ability = WeaponFireAbilityOf(Pawn, Weapon);
    if (!Multicast || !MakeContext || !ContextProperty || !AbilitySystem || !Ability || !Weapon)
    {
        static int32_t LoggedMissing = 0;
        if (LoggedMissing++ < 3)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's shot sends no impact cue (multicast %s, MakeEffectContext %s, cue context %s, ability %s)"), *BotName, Multicast ? L"found" : L"missing",
                MakeContext ? L"found" : L"missing", ContextProperty ? L"found" : L"missing", *NameOf(Ability));
        }
        return;
    }
    const FName* Found = ImpactCueTags.Find(Ability);
    if (!Found)
    {
        // UFortGameplayAbility::EffectContainers (a fixed array): the first container's first impact cue. A ranged
        // ability without one sends GameplayCue.Impact.Physical, as GA_Ranged_GenericDamage does.
        FName Tag;
        UProperty* ContainersProperty = Ability->GetClass()->FindPropertyByName(FName(L"EffectContainers", FNAME_Find));
        if (ContainersProperty && ImpactCuesProperty && ContainersProperty->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty) && static_cast<UStructProperty*>(ContainersProperty)->Struct == ContainerStruct)
        {
            for (int32_t Index = 0; Index < ContainersProperty->ArrayDim && Tag.IsNone(); ++Index)
            {
                const uint8_t* Container = ContainersProperty->ContainerPtrToValuePtr<uint8_t>(const_cast<UObject*>(Ability), Index);
                const FGameplayTagContainer& Cues = *reinterpret_cast<const FGameplayTagContainer*>(Container + ImpactCuesProperty->GetOffset_ForInternal());
                if (Cues.GameplayTags.Num() > 0)
                {
                    Tag = Cues.GameplayTags[0].TagName;
                }
            }
        }
        if (Tag.IsNone())
        {
            Tag = FName(L"GameplayCue.Impact.Physical", FNAME_Find);
        }
        Found = &ImpactCueTags.Add(Ability, Tag);
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's impact cue (its tracer) is %s"), *NameOf(Ability), Tag.IsNone() ? L"none" : *Tag.ToString());
    }
    if (Found->IsNone())
    {
        return;
    }
    Reflection::FParams Context(MakeContext, true);
    if (!Context.Call(reinterpret_cast<UObject*>(AbilitySystem)))
    {
        return;
    }
    void* ContextHandle = Context.GetAddress(L"ReturnValue");
    if (!ContextHandle || !static_cast<void**>(ContextHandle)[1] || !AddShotHitToContext(ContextHandle, Start, End, HitActor, HitActor != nullptr))
    {
        return;
    }
    Reflection::FParams Params(Multicast, true);
    Params.Set(L"GameplayCueTag", FGameplayTag{ *Found });
    uint8_t* CueParameters = static_cast<uint8_t*>(Params.GetAddress(L"GameplayCueParameters"));
    if (!CueParameters)
    {
        return;
    }
    FillWeaponCueParameters(CueParameters, Pawn, Weapon, End);
    ContextProperty->Struct->CopyScriptStruct(CueParameters + ContextProperty->GetOffset_ForInternal(), ContextHandle);
    Params.Call(reinterpret_cast<UObject*>(Pawn));
#endif
}

bool FCoreAthenaBotController::PlayBatchedDamageCues(AFortWeapon* Weapon, const FVector& Start, const FVector& End, UObject* HitActor, bool bWeaponActivate)
{
#if WITH_SERVER_CODE
    // How the server sends the other players a player's shot or swing: the fire ability's WeaponFireCue
    // (GameplayCue.Weapons.Activation) and its hit's ImpactCues (GameplayCue.Impact.Physical) go to the pawn's
    // replication proxy, which batches them (5.30 0xC3D010, into AccumulatedBatchData) while the ability system serves
    // the player's fire (0xA102A0), and then sends the batch (0xC48370): one NetMulticast_Athena_BatchedDamageCues with the
    // hit's location, normal and actor and whether the weapon fired. Every other client (0xC53F10; 5.0 0xBFDF50) makes the
    // cues' context itself, the pawn's CurrentWeapon as the effect causer and the weapon's muzzle as the trace's start,
    // and executes the activation (the shot's sound and muzzle flash) and the impact on the pawn: for a gun
    // AFortWeaponRanged::GameplayCue_Impact draws the tracer from the muzzle to the hit, for the pickaxe its hit's sound
    // and effect. A magnitude of 0 leaves out the batch's damage cues: the damage's own response shows those.
    // Core sent the two cues as separate executed multicasts instead, which no other player's shot uses (CoreV2 #389).
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UFunction* Multicast = PawnCueMulticast(Pawn, L"NetMulticast_Athena_BatchedDamageCues");
    if (!Multicast || !Weapon)
    {
        return false;
    }
    Reflection::FParams Params(Multicast, true);
    // 3.0 to 5.0 take the batch in one struct (BatchData); 5.10 split it into what every client gets (SharedData) and
    // the actors (NonSharedData).
    const auto Field = [&](const wchar_t* Name) -> uint8_t*
    {
        for (const wchar_t* Part : { L"BatchData", L"SharedData", L"NonSharedData" })
        {
            UProperty* Property = Params.Has(Part) ? Multicast->FindPropertyByName(FName(Part, FNAME_Find)) : nullptr;
            UProperty* Member = Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty)
                ? static_cast<UStructProperty*>(Property)->Struct->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
            if (Member)
            {
                return static_cast<uint8_t*>(Params.GetAddress(Part)) + Member->GetOffset_ForInternal();
            }
        }
        return nullptr;
    };
    uint8_t* Location = Field(L"Location");
    uint8_t* Normal = Field(L"Normal");
    uint8_t* WeaponActivate = Field(L"bWeaponActivate");
    uint8_t* Actor = Field(L"HitActor");
    if (!Location || !Normal || !WeaponActivate || !Actor)
    {
        static bool bLoggedMissing = false;
        if (!bLoggedMissing)
        {
            bLoggedMissing = true;
            UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: the pawn's batched damage cues lack a field (location %s, normal %s, weapon activate %s, hit actor %s): the bots' shots send their cues one by one"),
                Location ? L"found" : L"missing", Normal ? L"found" : L"missing", WeaponActivate ? L"found" : L"missing", Actor ? L"found" : L"missing");
        }
        return false;
    }
    // The hit's impact point and normal (the server's batch takes the hit result's ImpactPoint and ImpactNormal), facing
    // back along the shot.
    FVector Facing = Start - End;
    const float Length = Facing.Size();
    Facing = Length > 1.0f ? Facing * (1.0f / Length) : FVector(0.0f, 0.0f, 1.0f);
    *reinterpret_cast<FVector*>(Location) = End;
    *reinterpret_cast<FVector*>(Normal) = Facing;
    *reinterpret_cast<bool*>(WeaponActivate) = bWeaponActivate;
    *reinterpret_cast<UObject**>(Actor) = HitActor && HitActor->IsA(AActor::StaticClass()) ? HitActor : nullptr;
    // The server's own flush sends only a batch marked valid.
    if (uint8_t* Valid = Field(L"bIsValid"))
    {
        *reinterpret_cast<bool*>(Valid) = true;
    }
    static bool bLoggedPath = false;
    if (!bLoggedPath)
    {
        bLoggedPath = true;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: shots and pickaxe hits reach the players as the game's batched damage cues (%s:%s)"), *NameOf(reinterpret_cast<UObject*>(Multicast->GetOuter())),
            *Multicast->GetName());
    }
    return Params.Call(reinterpret_cast<UObject*>(Pawn));
#else
    return false;
#endif
}

void FCoreAthenaBotController::CheckWeaponFireResult(float Now)
{
    // The first shot of a weapon class shows whether the game's fire works for a bot: its magazine went down.
    if (WeaponFireCheckTime <= 0.0f || Now < WeaponFireCheckTime)
    {
        return;
    }
    WeaponFireCheckTime = 0.0f;
    AFortWeapon* Weapon = EquippedWeapon.Get();
    const FCoreAthenaBotWeapon* Held = !bPickaxeEquipped && EquippedIndex >= 0 && EquippedIndex < WeaponList.Num() ? &WeaponList[EquippedIndex] : nullptr;
    if (!Weapon || !Held || WeaponFireWorks.Contains(Held->WeaponDefinition))
    {
        return;
    }
    const int32_t AmmoNow = Weapon->AmmoCount;
    const bool bWorks = AmmoNow < WeaponFireAmmoBefore;
    WeaponFireWorks.Add(Held->WeaponDefinition, bWorks ? 1 : 0);
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's first shot with %s: the game's fire %s (%d -> %d loaded, active ability %s)"), *BotName, *NameOf(Held->WeaponDefinition),
        bWorks ? L"works, the game fires it" : L"spent no ammo, Core fires it", WeaponFireAmmoBefore, AmmoNow, *NameOf(static_cast<UObject*>(Weapon->ActiveAbility)));
}

bool FCoreAthenaBotController::RangeAttack(float Now)
{
#if WITH_SERVER_CODE
    const FBotTimeScope Time(*Manager, true);
    // 8.30's _RangeAttack (a ranged weapon at a target in sight; the destination is the target) and 21.40's
    // _MeleeAttack (the harvesting tool, close up). Aim: the weapon's DelayBeforeFirstShot, the aiming skill set's tracking
    // (lag, lead and offset), and the trigger held and pressed again as the weapon's FRangedWeaponSkill says.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    AFortPawn* Target = CurrentTarget.Get();
    AAIController* AIController = Controller.Get();
    if (!Target || !AIController || Target->bIsDying || !Pawn)
    {
        return false;
    }
    if (State == ECoreAthenaBotState::Warmup && !FCoreAthenaBotManager::IsBotPawn(reinterpret_cast<const UObject*>(Target)))
    {
        // CoreV2 #452: a bot never fights a player on the warmup island (UpdateCurrentTarget leaves players out; a
        // remembered one is dropped here too).
        CurrentTarget = nullptr;
        StopFiring();
        SetTargeting(false);
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    const FVector TargetLocation = LocationOf(Target);
    const float Distance = (TargetLocation - Location).Size();
    const bool bArmed = HasUsableWeapon();
    // Skydiving or gliding (its weapon holstered, CanFireWeapon), a bot neither shoots, swings nor aims down sights, as a
    // player can't (CoreV2 #429): it keeps after its target and fires once it has landed.
    const bool bCanFire = CanFireWeapon();
    if (!bCanFire)
    {
        StopFiring();
        static int32_t LoggedHeld = 0;
        if (LoggedHeld++ < 5)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s holds its fire at %s (weapon holstered %s, skydiving %s, glider %s)"), *BotName, *NameOf(Target), Pawn->IsWeaponHolstered() ? L"yes" : L"no",
                Pawn->bIsSkydiving ? L"yes" : L"no", Pawn->bIsParachuteOpen ? L"open" : L"closed");
        }
    }
    // A player who boxed themselves in: the bot saw them a moment ago, and what blocks the view now is a player's
    // build right around them. It keeps at them and shoots through the walls (a shot a build stops damages the piece),
    // or swings its pickaxe at them, until they break.
    if (!bHasVisualLineOfSightOnTarget)
    {
        // Behind the cover it just built: it would walk round its own wall at once, or, with the target near, take that wall for
        // the target's (IsTargetBoxedIn) and shoot at it.
        if (bArmed && !bHeadingForSafeZone && (Now < CoverEndTime || Now < ClimbEndTime))
        {
            StopFiring();
            SetTargeting(false);
            FaceTowards(FVector(LastSeenTargetLocation.X, LastSeenTargetLocation.Y, LastSeenTargetLocation.Z + 20.0f), Now, 0.5f);
            if (HoldCover(Now))
            {
                return true;
            }
            if (Now < HideEndTime)
            {
                return false;
            }
        }
        // One it only heard in there stays where it was heard: going by its box would tell the bot just where it is.
        if (Now - LastTargetSeenTime > 15.0f || Distance > 3000.0f || !IsTargetBoxedIn(Target))
        {
            // Behind cover: while it remembers the enemy (UpdateCurrentTarget), an armed bot holds its aim on where it
            // last saw it, aiming down sights without firing, and closes in on that spot (CoreV2 #349). The storm comes
            // first.
            if (!bArmed || bHeadingForSafeZone || Now - LastTargetInSightTime >= TargetForgetTime)
            {
                return false;
            }
            StopFiring();
            FaceTowards(FVector(LastSeenTargetLocation.X, LastSeenTargetLocation.Y, LastSeenTargetLocation.Z + 20.0f), Now, 0.5f);
            SetTargeting(bCanFire && !bPickaxeEquipped && ReloadUntil <= 0.0f && FacingError() < 45.0f && WantsTargeting(Now, (LastSeenTargetLocation - Location).Size()));
            if (Dist2D(Location, LastSeenTargetLocation) > 300.0f)
            {
                MoveTowards(LastSeenTargetLocation, Now, 250.0f);
            }
            else
            {
                // There, and nobody: it looks about, as 12.60's tree does while it investigates (BT_Phoebe_Gameplay's LKP
                // branch waits with Phoebe_HandleFocusing_FocusInvestigation, "Focus Scan Around"; the angles and times are
                // Core's). It stood and stared at the spot until it forgot the enemy.
                StopMoving();
                if (Now >= NextScanTime)
                {
                    NextScanTime = Now + RandomRange(0.7f, 1.4f);
                    ScanYaw = RandomRange(-150.0f, 150.0f);
                    static int32_t LoggedScans = 0;
                    if (LoggedScans++ < 10)
                    {
                        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s looks about where it last saw %s"), *BotName, *NameOf(Target));
                    }
                }
                SetTargeting(false);
                FaceTowards(Location + RotateYaw(FVector(1.0f, 0.0f, 0.0f), ScanYaw) * 500.0f, Now, 0.5f);
            }
            return true;
        }
        if (!bBoxedInLogged)
        {
            bBoxedInLogged = true;
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s sees %s box themselves in %.0f m away and breaks in"), *BotName, *NameOf(Target), Distance / 100.0f);
        }
    }
    else
    {
        bBoxedInLogged = false;
    }
    // Unarmed, a player loots first: they only swing their pickaxe back at someone hitting them right next to them
    // (bots that landed together brawled with their pickaxes, and half a lobby went out that way in the first zone), or at
    // an armed one next to them they can't get away from (EscapeArmedEnemy).
    if (!bArmed && (Distance > 300.0f || Now - LastHurtTime > 3.0f) && (!bCornered || Distance > EscapePickaxeRange))
    {
        return false;
    }

    // Reaction: a new target, or one seen again after a second out of sight, isn't shot at before the bot has perceived
    // it (the perception skill set's SightReactionTime, give or take SightRandomDeviation) and its weapon's
    // DelayBeforeFirstShot has passed (bReady waits both from TargetAcquiredTime). Epic's sight reaction delays the
    // stimulus before the aim reacts; Core's perception runs every 0.25 s, so the delay is applied here instead.
    const FCoreAthenaBotAimingSkills& Aiming = AIBotSkills.Aiming;
    if (Target != TrackedTarget.Get() || Now - LastTargetInSightTime > 1.0f)
    {
        TrackedTarget = Target;
        TrackedTargetLocation = TargetLocation;
        TrackedVelocity = FVector();
        TargetSamples.Reset();
        TargetAcquiredTime = Now;
        TargetSightReactionTime = RollWithDeviation(AIBotSkills.Perception.SightReactionTime, AIBotSkills.Perception.SightRandomDeviation);
        BurstUntil = 0.0f;
        LastTrackTime = Now;
        // Epic's threat info starts its combat-start window when the bot engages (Core's: when it takes the target on).
        CombatStartEndTime = Now + Aiming.CombatStartDuration;
        UpdateTrackingError(Target, Now, true);
    }
    else if (Now > NextTrackingErrorUpdateTime)
    {
        UpdateTrackingError(Target, Now, false);
    }
    // Tracking (11.40's focal point on a threat, 11.50 0xFFFF80089A360F20): the aim is on where the target was
    // TrackingReactionTime ago, led by its velocity then over that time (plus the prediction error), the velocity blended in
    // over TrackingInterpTime. A target that keeps its course is tracked; one that turns is aimed past for the reaction
    // time, and by the shot's flight time: the distance to that lagged spot over the held weapon's GetProjectileSpeed
    // (0 for the hitscan guns; a launcher's rocket or grenade). Epic skips the lead when the sum is not positive.
    {
        TargetSamples.Add({ Now, TargetLocation });
        int32_t Stale = 0;
        while (Stale + 2 < TargetSamples.Num() && TargetSamples[Stale + 1].Time <= Now - Aiming.TrackingReactionTime)
        {
            ++Stale;
        }
        if (Stale > 0)
        {
            TargetSamples.RemoveAt(0, Stale);
        }
        const float Reaction = FMath::Min(Aiming.TrackingReactionTime, Now - TargetSamples[0].Time);
        const float SampleTime = Now - Reaction;
        int32_t Next = 1;
        while (Next < TargetSamples.Num() - 1 && TargetSamples[Next].Time < SampleTime)
        {
            ++Next;
        }
        FVector LaggedLocation = TargetSamples[0].Location;
        FVector LaggedVelocity;
        if (TargetSamples.Num() > 1)
        {
            const FTargetSample& From = TargetSamples[Next - 1];
            const FTargetSample& To = TargetSamples[Next];
            const float Span = To.Time - From.Time;
            if (Span > 0.0f)
            {
                const float Alpha = FMath::Clamp((SampleTime - From.Time) / Span, 0.0f, 1.0f);
                LaggedLocation = From.Location + (To.Location - From.Location) * Alpha;
                LaggedVelocity = (To.Location - From.Location) * (1.0f / Span);
            }
        }
        const float Blend = Aiming.TrackingInterpTime > 0.0f ? FMath::Min((Now - LastTrackTime) / Aiming.TrackingInterpTime, 1.0f) : 1.0f;
        TrackedVelocity = LaggedVelocity * Blend + TrackedVelocity * (1.0f - Blend);
        LastTrackTime = Now;
        FCoreAthenaBotWeapon* const HeldWeapon = !bPickaxeEquipped && EquippedIndex >= 0 && EquippedIndex < WeaponList.Num() ? &WeaponList[EquippedIndex] : nullptr;
        AFortWeapon* const HeldActor = EquippedWeapon.Get();
        if (HeldWeapon && HeldWeapon->ProjectileSpeed < 0.0f && HeldActor && static_cast<UFortWeaponItemDefinition*>(HeldActor->WeaponData) == HeldWeapon->WeaponDefinition)
        {
            HeldWeapon->ProjectileSpeed = FMath::Max(HeldActor->GetProjectileSpeed(0.0f), 0.0f);
        }
        const float ProjectileSpeed = HeldWeapon ? HeldWeapon->ProjectileSpeed : 0.0f;
        const float TravelTime = ProjectileSpeed > 0.0f ? (LaggedLocation - Location).Size() / ProjectileSpeed : 0.0f;
        TrackedTargetLocation = LaggedLocation + TrackedVelocity * FMath::Max(TravelTime + Reaction + TrackingPredictionError, 0.0f);
    }
    // The tracking offset: across the line of fire (Epic's is along the aim direction crossed with up, so never up or
    // down), the modifier times the weapon's MaxTrackingOffsetError at this distance (hip fire or aiming down sights),
    // growing from nothing at the muzzle to its full size at 5.5 m.
    {
        const FCoreAthenaBotWeapon* const Held = !bPickaxeEquipped && EquippedIndex >= 0 && EquippedIndex < WeaponList.Num() ? &WeaponList[EquippedIndex] : nullptr;
        const float MaxOffsetError = MaxWeaponTrackingOffsetError(Held ? Held->Type : ECoreAthenaBotWeaponType::Other, bPickaxeEquipped, bTargeting, Distance);
        const float Offset = MaxOffsetError * TrackingOffsetModifier * FMath::Min(Distance, 550.0f) / 550.0f;
        const FVector Toward = Direction2D(Location, TrackedTargetLocation);
        AimError = FVector(-Toward.Y * Offset, Toward.X * Offset, 0.0f);
    }
    FaceTowards(FVector(TrackedTargetLocation.X, TrackedTargetLocation.Y, TrackedTargetLocation.Z + 20.0f) + AimError, Now, 0.5f);
    LastTargetInSightTime = Now;
    LastTargetSeenTime = Now;

    // Keep a fighting distance: close in from afar, back off when too close (a shotgun or the pickaxe wants it close).
    // With the storm closing in (ShouldHeadForSafeZone), it fights on the way: it keeps heading in, shooting, instead
    // of standing (or chasing) in the storm (CoreV2 #233).
    const bool bRunningIn = bHeadingForSafeZone && Storm(Now);
    if (!bRunningIn && bArmed && StartThrow(Now, Target, Distance))
    {
        return true;
    }
    // 11.40's range attack evaluator (11.31 0x7FF6B9F23210; 21.40 EvaluateMoveToRangePosition, then EvaluateWeaponFiring),
    // with the gun ManageWeapon took out for the range: the bot closes in while the target is past the gun's
    // IdealAttackRange (TargetingIdealAttackRange while aiming down sights), and fires only within its MaxAttackRange
    // (on the ground plane), so a bot whose only gun is a shotgun closes in instead of firing it at a target 30 m away
    // (CoreV2 #972). With no gun out yet, Core's 25 m.
    const FCoreAthenaBotWeapon* const Equipped = !bPickaxeEquipped && EquippedIndex >= 0 && EquippedIndex < WeaponList.Num() ? &WeaponList[EquippedIndex] : nullptr;
    const bool bOutOfReach = bArmed && Equipped && Dist2D(Location, TargetLocation) > Equipped->MaxAttackRange;
    const float IdealAttackRange = Equipped ? (bTargeting ? Equipped->TargetingIdealAttackRange : Equipped->IdealAttackRange) : 2500.0f;
    // Core's: at an enemy up on a build a bot with a short-ranged gun walked in until it stood under them, where the build
    // hides them. It stays about as far off as they are high, within the gun's reach (bOutOfReach), and backs off to there
    // when it is closer.
    const float Above = TargetLocation.Z - Location.Z;
    const float Distance2D = Dist2D(Location, TargetLocation);
    const float StandOff = Above > 250.0f ? FMath::Min(Above, (Equipped ? Equipped->MaxAttackRange : IdealAttackRange) * 0.8f) : 0.0f;
    const bool bBackOff = Distance < 600.0f || Distance2D < StandOff * 0.8f;
    if (bRunningIn)
    {
        if (!bArmed && !bPickaxeEquipped)
        {
            EquipPickaxe();
        }
    }
    else if (!bArmed)
    {
        if (!bPickaxeEquipped)
        {
            if (UFortWeaponItemDefinition* PickaxeWeapon = GetPickaxeWeapon())
            {
                StopFiring();
                EquippedWeapon = TimedStep(*this, L"equip", PickaxeWeapon, [&] { return Pawn->EquipWeaponDefinition(PickaxeWeapon, PickaxeItemGuid()); });
                bPickaxeEquipped = true;
                EquippedIndex = -1;
            }
        }
        MoveTowards(TargetLocation, Now, 80.0f);
    }
    else if (ClimbRamp(Now))
    {
        // Up its own ramps, firing.
    }
    else if (OffensiveBuilding(Now, Target))
    {
        // The build goes up from the next frame (TickBuildingQueue).
        StopFiring();
        return true;
    }
    else if (Distance > IdealAttackRange && Distance2D > StandOff)
    {
        // 12.30's evaluator (sub_FFFF80091FDCE120) only sets MoveToDestination while the target is past IdealAttackRange,
        // and BT_Phoebe_MoveToRange's "Range Move To" walks to the target with AcceptableRadius 50 until its decorator
        // aborts it, so the bot stops at the range's edge (the else branch here). RangeReachHysteresisRatio (21.40) is a
        // later addition: 12.30's constructor sets no such member. 50 is the BT's value, which no backport build ships.
        MoveTowards(TargetLocation, Now, 50.0f);
    }
    else
    {
        StopMoving();
        const FVector Toward = Direction2D(Location, TargetLocation);
        const FVector Side(-Toward.Y, Toward.X, 0.0f);
        // Not off a roof or a cliff, backing off or to the side (AvoidDrop's look): the other side, or neither.
        if (Now >= NextStrafeProbe)
        {
            NextStrafeProbe = Now + 0.2f;
            FCoreJumpReach Reach;
            const bool bReach = GetJumpReach(Pawn, Location, Reach);
            const float Ahead = Reach.Radius + 200.0f;
            bDropBehind = bReach && bBackOff && IsDropAhead(Pawn, Location, Reach, Toward * -1.0f, Ahead);
            bDropBeside = bReach && IsDropAhead(Pawn, Location, Reach, Side * StrafeSign, Ahead);
            if (bDropBeside)
            {
                StrafeSign = -StrafeSign;
                StrafeAmount = 0.0f;
                NextStrafeChange = Now + RandomRange(0.9f, 2.2f);
                bDropBeside = IsDropAhead(Pawn, Location, Reach, Side * StrafeSign, Ahead);
            }
        }
        // Nor back out of the circle: it would run in again from there (ShouldHeadForSafeZone's edge), over and over.
        FVector StormCenter;
        float StormRadius = 0.0f;
        const bool bStormBehind = bBackOff && Manager->GetCurrentSafeZone(StormCenter, StormRadius) && Dist2D(Location - Toward * 300.0f, StormCenter) > StormRadius * 0.97f;
        if (bBackOff && !bDropBehind && !bStormBehind)
        {
            Pawn->AddMovementInput(Direction2D(TargetLocation, Location), 0.6f, false);
        }
        // Strafing (the community list: bots strafe in fights): side to side across the line of fire, changing
        // direction every second or so.
        // The input eases from one side to the other (about a third of a second) instead of flipping in a frame.
        if (Now >= NextStrafeChange)
        {
            NextStrafeChange = Now + RandomRange(0.9f, 2.2f);
            StrafeSign = FMath::FRand() < 0.6f ? -StrafeSign : StrafeSign;
        }
        const float Step = FMath::Min(FMath::Max(Now - LastStrafeTime, 0.0f), 0.1f) * 3.0f;
        LastStrafeTime = Now;
        StrafeAmount = StrafeAmount < StrafeSign ? FMath::Min(StrafeAmount + Step, StrafeSign) : FMath::Max(StrafeAmount - Step, StrafeSign);
        SetMovementStyle(false, Now);
        if (FMath::Abs(StrafeAmount) > 0.05f && !bDropBeside)
        {
            Pawn->AddMovementInput(Side * StrafeAmount, 0.8f, false);
        }
    }
    // 12.60's BT_Phoebe_Gameplay runs the evasive maneuvers evaluator (Phoebe_EvasiveManauvers) as a service of Move To
    // Range and of LookAtThreat: while the bot closes in on, or holds its range against, a threat in sight with a gun, it
    // crouches or jumps now and then. Not on the way in from the storm (BT_Phoebe_Storm runs the escape variant).
    if (bArmed && !bPickaxeEquipped && !bRunningIn && bCanFire && bHasVisualLineOfSightOnTarget)
    {
        EvasiveManeuvers(Now, Target, Distance);
    }

    if (bFiring && Now >= FireUntil)
    {
        EndShot();
    }
    // Aiming down sights as WantsTargeting rolls it (a player doesn't while reloading or facing away).
    SetTargeting(bCanFire && bArmed && !bPickaxeEquipped && ReloadUntil <= 0.0f && FacingError() < 45.0f && WantsTargeting(Now, Distance));
    // A player turns to face a target before shooting at it.
    const FCoreAthenaBotWeapon* Ready = !bPickaxeEquipped && EquippedIndex >= 0 && EquippedIndex < WeaponList.Num() ? &WeaponList[EquippedIndex] : nullptr;
    const bool bGunReady = bPickaxeEquipped || (Now >= EquipReadyTime && (!Ready || Now >= Ready->ReadyTime));
    // The first shot waits for the weapon's DelayBeforeFirstShot (11.40's FRangedWeaponSkill; the pickaxe takes the Default
    // category, Core's choice: Epic's melee attack has none).
    const FCoreAthenaBotRangedWeaponSkill& WeaponSkill = RangedWeaponSkillOf(Ready);
    const bool bReady = Now >= TargetAcquiredTime + TargetSightReactionTime + WeaponSkill.DelayBeforeFirstShot && Now >= NextShotTime && bGunReady && ReloadUntil <= 0.0f && FacingError() < 20.0f;
    const bool bLoaded = bPickaxeEquipped ? Distance < 250.0f : (EquippedWeapon.Get() && EquippedWeapon.Get()->AmmoCount > 0);
    // A launcher's shot is the game's projectile (FireProjectile), whose explosion takes its shooter too: Battle Royale's
    // GA_Ranged_GenericProjectileExplosive_Athena hits pawns in a 5 m sphere without leaving out the instigator. A player
    // doesn't fire one into a target at their feet, so a bot holds it until it has backed off (it backs off inside 6 m,
    // above); a headless 6.30 bot match saw a bot rocket a target 3 m away and go out with it (Core-Backend #371).
    bool bLauncherTooClose = Ready && Ready->Type == ECoreAthenaBotWeaponType::Launcher && Distance < 600.0f;
    // Nor into a wall, a floor or a ceiling right in front of it: a 7.00 High Explosives bot match saw a bot under a floor
    // fire up at a target 6 m away and go out with it, the rocket going off on the floor above its head.
    if (!bLauncherTooClose && Ready && Ready->Type == ECoreAthenaBotWeaponType::Launcher && bReady && bLoaded && bCanFire && !bFiring)
    {
        const FVector Eye(Location.X, Location.Y, Location.Z + 60.0f);
        UObject* Blocker = nullptr;
        FVector BlockedAt;
        bLauncherTooClose = !HasClearShot(Pawn, Eye, FVector(TargetLocation.X, TargetLocation.Y, TargetLocation.Z + 20.0f), Target, &Blocker, &BlockedAt) && (BlockedAt - Eye).Size() < 600.0f;
    }
    // FiringRestrictedToTargetingActive (11.31 0x7FF6B9F238A8): a sniper 16 m or more away fires only aiming down sights.
    const bool bNeedsTargeting = bReady && bLoaded && Ready && !bTargeting && FiringRestrictedToTargetingActive(Ready->WeaponInfoCategory, Distance);
    HeldFireReason = !bCanFire ? L"its weapon is holstered" : ReloadUntil > 0.0f ? L"it reloads" : !bLoaded ? L"nothing is loaded or in reach" : bOutOfReach ? L"the enemy is past its gun's range"
        : !bGunReady ? L"its gun isn't out yet" : FacingError() >= 20.0f ? L"it isn't facing the enemy" : bNeedsTargeting ? L"it isn't aiming down sights yet"
        : bLauncherTooClose ? L"a launcher would hit itself" : !bReady ? L"it waits for its reaction or its next shot" : nullptr;
    if (bReady && bLoaded && bCanFire && !bFiring && !bLauncherTooClose && !bOutOfReach && !bNeedsTargeting)
    {
        NoteShot(Target, Distance, Now);
        FireShot(Target, Distance);
        bFiring = true;
        if (ShotsFired++ == 0)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s opens fire on %s %.0f m away with %s (%d loaded)"), *BotName, *NameOf(Target), Distance / 100.0f,
                EquippedWeapon.Get() ? *NameOf(static_cast<UFortWeaponItemDefinition*>(EquippedWeapon.Get()->WeaponData)) : L"nothing", EquippedWeapon.Get() ? static_cast<int32_t>(EquippedWeapon.Get()->AmmoCount) : 0);
        }
        FCoreAthenaBotWeapon* Held = !bPickaxeEquipped && EquippedIndex >= 0 && EquippedIndex < WeaponList.Num() ? &WeaponList[EquippedIndex] : nullptr;
        // Never faster than the gun itself (its stats row's FiringRate: a pump's or a bolt's delay is in it).
        const float WeaponInterval = bPickaxeEquipped ? 0.8f : Held && Held->FiringRate > 0.0f ? 1.0f / Held->FiringRate : 0.5f;
        // Core's shot is one round, pressed and let go: the press lasts at most half the gun's interval (0.12 s for a slower
        // gun), so the release comes before the next round is due. A fixed 0.12 s press held every gun to 7.5 rounds a
        // second at the 30 Hz tick, and 9.30's SMGs (9-15/s), minigun (12/s) and drum guns (9-15.8/s) fire faster.
        FireUntil = Now + FMath::Min(0.12f, WeaponInterval * 0.5f);
        // 11.40's UFortAthenaAIBotEvaluator_RangeAttack, as the fire starts (11.31 0x7FF6B9F2CBD0): the trigger is held for
        // GetRandomTriggerHoldDuration (released at once when it is 0), and the next press is due that hold plus
        // GetRandomFiringTimeDelay after this one. Core's shot is one round, so a held full-auto trigger is one shot per
        // the gun's interval until the hold ends. While it is held the gun keeps its own cadence: a round that was due
        // since the last tick counts from when it was due, not from the tick (a weapon's refire timer carries its
        // remainder), else the tick rounds 14 a second down to 10.
        const bool bHeldTrigger = Now < BurstUntil && NextShotTime > Now - WeaponInterval && NextShotTime <= Now;
        const float ShotTime = bHeldTrigger ? NextShotTime : Now;
        if (Held)
        {
            Held->ReadyTime = ShotTime + WeaponInterval;
        }
        if (Now >= BurstUntil)
        {
            const float Hold = RollWithDeviation(WeaponSkill.TriggerHoldDuration, WeaponSkill.TriggerHoldDeviationTime);
            BurstUntil = Now + Hold;
            NextTriggerPressTime = Now + Hold + RollWithDeviation(WeaponSkill.DelayBetweenShots, WeaponSkill.DelayDeviationTimeBetweenShots);
        }
        NextShotTime = ShotTime + WeaponInterval < BurstUntil ? ShotTime + WeaponInterval : FMath::Max(NextTriggerPressTime, ShotTime + WeaponInterval);
        // A held fire cue lasts while the trigger would be: through to the next shot when it follows at about the gun's
        // own rate, else for one shot's interval.
        if (!FireCueTag.IsNone())
        {
            FireCueUntil = FMath::Min(NextShotTime, Now + WeaponInterval * 1.5f) + 0.05f;
        }
    }
    return true;
#else
    return false;
#endif
}

void FCoreAthenaBotController::LogHeldFire(float Now, const wchar_t* Intent)
{
#if WITH_SERVER_CODE
    AFortPawn* const Target = CurrentTarget.Get();
    if (!Target || !bHasVisualLineOfSightOnTarget || Target->bIsDying || Target->bIsDBNO || !HasUsableWeapon() || Now - LastShotAtTime < 1.0f)
    {
        HeldFireSince = -1.0f;
        return;
    }
    if (HeldFireSince < 0.0f)
    {
        HeldFireSince = Now;
    }
    static int32_t Logged = 0;
    if (Now - HeldFireSince < 5.0f || Now < NextHeldFireLog || Logged >= 150)
    {
        return;
    }
    ++Logged;
    NextHeldFireLog = Now + 15.0f;
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s has had %s in sight %.0f m away for %.0f s without a shot: %s (doing: %s, holding %s, %d loaded)"), *BotName, *NameOf(reinterpret_cast<UObject*>(Target)),
        (LocationOf(Target) - LastKnownPosition).Size() / 100.0f, Now - HeldFireSince, HeldFireReason ? HeldFireReason : L"it isn't attacking", Intent,
        EquippedWeapon.Get() ? *NameOf(static_cast<UFortWeaponItemDefinition*>(EquippedWeapon.Get()->WeaponData)) : L"nothing", EquippedWeapon.Get() ? static_cast<int32_t>(EquippedWeapon.Get()->AmmoCount) : 0);
#endif
}

void FCoreAthenaBotController::NoteShot(AFortPawn* Target, float Distance, float Now)
{
#if WITH_SERVER_CODE
    // A new exchange: another enemy, or the same after half a minute.
    const bool bNew = ShotAtTarget.Get() != Target || Now - LastShotAtTime > 30.0f;
    LastShotAtTime = Now;
    if (!bNew)
    {
        return;
    }
    ShotAtTarget = Target;
    ShotAtSince = Now;
    bShotAtHit = false;
    const FCoreAthenaBotController* const Victim = Manager->FindBot(reinterpret_cast<UObject*>(Target));
    const AFortPlayerStateAthena* const Other = Victim && Now - Victim->LastAttackerTime < 10.0f ? Victim->LastAttacker.Get() : nullptr;
    static int32_t Logged = 0;
    if (Other && Other != GetPlayerState() && Logged < 60)
    {
        ++Logged;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s joins a fight: it shoots at %s %.0f m away, whom %s hit %.0f s ago"), *BotName, *Victim->BotName, Distance / 100.0f, *NameOf(reinterpret_cast<const UObject*>(Other)),
            Now - Victim->LastAttackerTime);
    }
#endif
}

void FCoreAthenaBotController::NoteHit(const FCoreAthenaBotController* Victim, float Damage, float Now)
{
#if WITH_SERVER_CODE
    DamageDealt += Damage;
    static int32_t Logged = 0;
    if (!bShotAtHit && ShotAtTarget.Get() && ShotAtTarget.Get() == reinterpret_cast<AFortPawn*>(Victim->GetPawn()))
    {
        bShotAtHit = true;
        if (Logged++ < 100)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s first hits %s %.1f s after its first shot at them (%.0f damage)"), *BotName, *Victim->BotName, Now - ShotAtSince, Damage);
        }
    }
#endif
}

void FCoreAthenaBotController::EvasiveManeuvers(float Now, AFortPawn* Threat, float Distance)
{
#if WITH_SERVER_CODE
    // 21.40's UFortAthenaAIBotEvaluator_EvasiveManeuvers, its crouch and jump overlays (Evaluate 0x1535a3720, OnEnter
    // 0x1535be150, OnOverlayEvasiveManeuversExecutionStatusChanged 0x1535c4f10): an overlay is chosen
    // (ComputeRandomEvasiveManeuverOverlayType); a crouch is held for GetRandomCrouchTime (CrouchTimeMin-Max) and ended by
    // StopCrouch on the world's timer, a jump lasts until the pawn lands; once either is over, the next one waits
    // GetRandomCrouchDelay / GetRandomJumpDelay. Core's bot runs it from RangeAttack each frame of the fight instead of a
    // behaviour tree service, and ends the crouch here or in Tick. The evaluator's dodge (TryTriggerDodge, a sidestep
    // across the line of fire) is left to Core's strafing in RangeAttack.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    ACharacter* const Character = Pawn ? static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn)) : nullptr;
    UCharacterMovementComponent* const Movement = Character ? static_cast<UCharacterMovementComponent*>(Character->CharacterMovement) : nullptr;
    if (!Character || !Movement)
    {
        return;
    }
    LastEvasiveManeuverTime = Now;
    const FCoreAthenaBotEvasiveManeuversSkills& Skills = AIBotSkills.EvasiveManeuvers;
    if (bEvasiveCrouching)
    {
        if (Now >= EvasiveCrouchEndTime)
        {
            StopCrouch(Now);
        }
        return;
    }
    if (bEvasiveJumping)
    {
        // The jump starts on the pawn's next movement update: it is over once the pawn is back on the ground.
        if (Now - EvasiveJumpTime < 0.2f || Movement->MovementMode != MoveWalking)
        {
            return;
        }
        bEvasiveJumping = false;
        NextEvasiveOverlayTime = Now + RollWithDeviation(Skills.JumpDelay, Skills.JumpRandomDeviationDelay);
        return;
    }
    if (Now < NextEvasiveOverlayTime)
    {
        return;
    }
    switch (ComputeRandomEvasiveManeuverOverlayType(Threat, Distance))
    {
    case ECoreAthenaBotEvasiveManeuverType::Crouch:
        if (Character->Crouch())
        {
            bEvasiveCrouching = true;
            EvasiveCrouchEndTime = Now + RandomRange(Skills.CrouchTimeMin, FMath::Max(Skills.CrouchTimeMax, Skills.CrouchTimeMin));
            ++EvasiveCrouches;
            static int32_t LoggedCrouches = 0;
            if (LoggedCrouches++ < 20)
            {
                UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s crouches for %.1f s fighting %s %.0f m away (evasive maneuvers)"), *BotName, EvasiveCrouchEndTime - Now, *NameOf(Threat), Distance / 100.0f);
            }
            return;
        }
        break;
    case ECoreAthenaBotEvasiveManeuverType::Jump:
    {
        Character->Jump();
        bEvasiveJumping = true;
        EvasiveJumpTime = Now;
        ++EvasiveJumps;
        static int32_t LoggedJumps = 0;
        if (LoggedJumps++ < 20)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s jumps fighting %s %.0f m away (evasive maneuvers)"), *BotName, *NameOf(Threat), Distance / 100.0f);
        }
        return;
    }
    default:
        break;
    }
    // Neither: Epic's evaluator moves no overlay's status then, so the next evaluation chooses again; Core waits a crouch's
    // delay before it does (a service's interval, Core's best guess).
    NextEvasiveOverlayTime = Now + RollWithDeviation(Skills.CrouchDelay, Skills.CrouchRandomDeviationDelay);
#endif
}

ECoreAthenaBotEvasiveManeuverType FCoreAthenaBotController::ComputeRandomEvasiveManeuverOverlayType(AFortPawn* Threat, float Distance) const
{
    // 21.40 0x15359fea0: only with a threat whose sight cone holds the bot (FAISystem::CheckIsTargetInSightCone from the
    // threat's location along its view: half angle 45 degrees (cos 0.7071), the cone's apex 400 back, from 50 cm out),
    // then crouch (within CrouchMaxDistance), jump (ComputeCanJump: on the ground, within JumpMaxDistance) and nothing,
    // drawn by CrouchOverlayWeight, JumpOverlayWeight and NoOverlayWeight. Epic also takes a threat whose perception state
    // byte (FFortBotTargetInfo +0x78) is 1 or 2 without the cone; what that state is wasn't settled, so Core asks the cone
    // of every threat. The threat's view is its actor's rotation here (a player pawn turns with its aim).
    AFortPlayerPawnAthena* Pawn = GetPawn();
    ACharacter* const Character = Pawn ? static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn)) : nullptr;
    UCharacterMovementComponent* const Movement = Character ? static_cast<UCharacterMovementComponent*>(Character->CharacterMovement) : nullptr;
    if (!Movement || !Threat || Pawn->bIsDBNO)
    {
        return ECoreAthenaBotEvasiveManeuverType::None;
    }
    const FVector ConeDirection = reinterpret_cast<AActor*>(Threat)->GetActorRotation().Vector();
    const FVector ConeApex = LocationOf(Threat) - ConeDirection * 400.0f;
    const FVector ToBot = LocationOf(Pawn) - ConeApex;
    const float DistanceSquared = ToBot.SizeSquared();
    if (DistanceSquared < 2500.0f || DistanceSquared > 1e12f || ((ToBot * FMath::InvSqrt(DistanceSquared)) | ConeDirection) <= 0.70710677f)
    {
        return ECoreAthenaBotEvasiveManeuverType::None;
    }
    const FCoreAthenaBotEvasiveManeuversSkills& Skills = AIBotSkills.EvasiveManeuvers;
    const float CrouchWeight = Distance < Skills.CrouchMaxDistance ? FMath::Max(Skills.CrouchOverlayWeight, 0.0f) : 0.0f;
    const bool bCanJump = Movement->MovementMode == MoveWalking && Distance < Skills.JumpMaxDistance;
    const float JumpWeight = bCanJump ? FMath::Max(Skills.JumpOverlayWeight, 0.0f) : 0.0f;
    const float Total = CrouchWeight + JumpWeight + FMath::Max(Skills.NoOverlayWeight, 0.0f);
    if (Total <= 0.0f)
    {
        return ECoreAthenaBotEvasiveManeuverType::None;
    }
    float Roll = FMath::FRand() * Total;
    if (Roll < JumpWeight)
    {
        return ECoreAthenaBotEvasiveManeuverType::Jump;
    }
    Roll -= JumpWeight;
    return Roll < CrouchWeight ? ECoreAthenaBotEvasiveManeuverType::Crouch : ECoreAthenaBotEvasiveManeuverType::None;
}

void FCoreAthenaBotController::StopCrouch(float Now)
{
    // 21.40's UFortAthenaAIBotEvaluator_EvasiveManeuvers::StopCrouch (its CrouchTimerHandle's): the pawn stands, and the
    // next overlay waits GetRandomCrouchDelay.
    if (!bEvasiveCrouching)
    {
        return;
    }
    bEvasiveCrouching = false;
    NextEvasiveOverlayTime = Now + RollWithDeviation(AIBotSkills.EvasiveManeuvers.CrouchDelay, AIBotSkills.EvasiveManeuvers.CrouchRandomDeviationDelay);
    if (AFortPlayerPawnAthena* Pawn = GetPawn(); Pawn && !Pawn->IsPendingKill())
    {
        static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->UnCrouch();
    }
}

bool FCoreAthenaBotController::IsTargetBoxedIn(AFortPawn* Target) const
{
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || !Target)
    {
        return false;
    }
    const FVector From = LocationOf(Pawn) + FVector(0.0f, 0.0f, 50.0f);
    const FVector To = LocationOf(Target) + FVector(0.0f, 0.0f, 20.0f);
    FVector Hit;
    UObject* HitActor = nullptr;
    UObject* HitComponent = nullptr;
    if (!UKismetSystemLibrary::LineTraceSingle(Pawn, From, To, 0, false, true, Hit, HitActor, HitComponent))
    {
        return false;
    }
    ABuildingSMActor* Building = HitActor ? Cast<ABuildingSMActor>(HitActor) : nullptr;
    // A player's piece (a wall, floor, ramp or roof), within a tile of the target.
    return Building && Building->bPlayerPlaced && !Building->bDestroyed && (Hit - To).Size() < 600.0f;
}

bool FCoreAthenaBotController::GoForObjectivePickup(float Now)
{
#if WITH_SERVER_CODE
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn)
    {
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    AFortPickup* Target = ObjectiveTarget.Get();
    // Still one of the match's objectives (RefreshLoot drops the stones while they are left to the players).
    const bool bStillObjective = Target && Algo::AnyOf(Manager->GetLoot(), [Target](const FCoreAthenaBotLoot& Entry) { return Entry.bObjective && Entry.Pickup.Get() == Target; });
    if (Target && (!bStillObjective || Target->bPickedUp || Target->IsPendingKill() || IsUnreachable(Target)))
    {
        Target = nullptr;
    }
    // The nearest one, unless the bot is already on its way to one.
    const bool bNewTarget = !Target;
    float Best = 0.0f;
    if (bNewTarget)
    {
        for (const FCoreAthenaBotLoot& Entry : Manager->GetLoot())
        {
            AFortPickup* Pickup = Entry.bObjective ? Entry.Pickup.Get() : nullptr;
            if (!Pickup || Pickup->bPickedUp || IsUnreachable(Pickup))
            {
                continue;
            }
            const float Distance = Dist2D(Entry.Location, Location);
            if (!Target || Distance < Best)
            {
                Best = Distance;
                Target = Pickup;
            }
        }
    }

    AFortGameModeAthena* GameMode = Target ? Manager->GetGameMode() : nullptr;
    const AFortAthenaMutator_Ashton* Ashton = GameMode ? AFortAthenaMutator_Ashton::GetCurrent(GameMode->GetWorld()) : nullptr;
    if (!Ashton || !AFortAthenaMutator_Ashton::HasVillainMembers() || !Ashton->IsVillain(GetPlayerState()))
    {
        ObjectiveTarget = nullptr;
        return false;
    }

    const FVector PickupLocation = LocationOf(Target);
    const float Distance = Dist2D(PickupLocation, Location);
    if (bNewTarget)
    {
        ObjectiveTarget = Target;
        ObjectiveClosest = Best;
        ObjectiveClosestTime = Now;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s goes for %s %.0f m away"), *BotName, *NameOf(reinterpret_cast<const UObject*>(Target->PrimaryPickupItemEntry.ItemDefinition)), Best / 100.0f);
    }
    if (Distance < 200.0f && FMath::Abs(PickupLocation.Z - Location.Z) < 250.0f)
    {
        TakePickup(Target);
        ObjectiveTarget = nullptr;
        return true;
    }
    // Getting no closer for 30 s (on a roof, across water) 🟡: given up, as Loot gives up a pickup it can't reach.
    if (Distance < ObjectiveClosest - 300.0f)
    {
        ObjectiveClosest = Distance;
        ObjectiveClosestTime = Now;
    }
    else if (Now - ObjectiveClosestTime > 30.0f)
    {
        MarkUnreachable(Target);
        ObjectiveTarget = nullptr;
        return false;
    }
    MoveTowards(PickupLocation, Now, 50.0f);
    return true;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::Loot(float Now, float MaxDistance)
{
#if WITH_SERVER_CODE
    // 21.40's UFortAthenaAIBotEvaluator_Loot (GatherNearestLoot / ComputeLootScore), for weapons and their ammo on the
    // floor: up to two weapons, then ammo for them, nearest first.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    const FVector Location = LocationOf(Pawn);
    AFortPickup* Target = LootTarget.Get();
    if (Target && (Target->bPickedUp || Target->IsPendingKill()))
    {
        Target = nullptr;
        LootTarget = nullptr;
    }
    // 21.40's OnSafezoneStateChanged lets go of the target once the bot can't get it and still be ahead of the storm.
    if (Target && !IsOkToReachLocation(LocationOf(Target), Now))
    {
        Target = nullptr;
        LootTarget = nullptr;
    }
    // The nearest wanted pickup, looked for every second. The one the bot is going for (its goal) is kept unless another
    // is less than half as far; one it only noted (farther than this call looks) gives way to whatever is nearest.
    // Healing it needs isn't left for something nearer: LootHealing sent it back the next second, and so on (a 3.7 log's
    // bots turned round up to 24 times), and each time the 20 s to give up on it began again.
    const bool bCommitted = Goal == ECoreAthenaBotGoal::Loot;
    if (Now >= NextLootSearch && (!Target || Target != KeptLootTarget.Get()) && (!Target || !bCommitted || Dist2D(LocationOf(Target), Location) > 1000.0f))
    {
        NextLootSearch = Now + 1.0f;
        const double SearchStarted = FPlatformTime::Seconds();
        float Best = 7000.0f;
        AFortPickup* Nearest = nullptr;
        // 21.40's EvaluateNearestLoot (0x1535aaca0) asks the same of each candidate.
        SafeLocationCheckInputData SafeLocation;
        PrepareSafeLocationBatchCheck(SafeLocation, Now);
        FVector LeashAround;
        float LeashRadius = 0.0f;
        const bool bLeashed = GetSquadLeash(LeashAround, LeashRadius);
        for (const FCoreAthenaBotLoot& Entry : Manager->GetLoot())
        {
            // The list is the whole map's: by its distance first, before IsTakenByTeammate walks the match's bots for it.
            const float Distance = (Entry.Location - Location).Size();
            if (Distance >= Best || FMath::Abs(Entry.Location.Z - Location.Z) >= 800.0f)
            {
                continue;
            }
            AFortPickup* Pickup = Entry.Pickup.Get();
            if (!Pickup || Pickup->bPickedUp || IsUnreachable(Pickup) || (Pickup != Target && IsTakenByTeammate(Pickup)) || (bLeashed && Dist2D(Entry.Location, LeashAround) > LeashRadius))
            {
                continue;
            }
            FFortItemEntry& PickupEntry = Pickup->PrimaryPickupItemEntry;
            if (!Manager->IsBehindBarrier(Location, Entry.Location) && WantsPickup(PickupEntry, Entry.bWeapon, Entry.bConsumable)
                && EstimateIfSafeToReachLocationBatch(SafeLocation, Entry.Location))
            {
                Best = Distance;
                Nearest = Pickup;
            }
        }
        Manager->AddLootSearchTime(FPlatformTime::Seconds() - SearchStarted);
        if (Nearest != Target && (!Target || !bCommitted || Best < (LocationOf(Target) - Location).Size() * 0.5f))
        {
            Target = Nearest;
            LootTargetTime = Now;
            LastLootPursuit = Now;
            LootTarget = Target;
        }
    }
    if (!Target)
    {
        return false;
    }
    const FVector PickupLocation = LocationOf(Target);
    // Farther than this call looks: a container nearer may come first (the target is kept for the next call).
    if (Dist2D(PickupLocation, Location) > MaxDistance)
    {
        return false;
    }
    // The time spent going for it counts (not the time the bot spent on a container meanwhile).
    LootTargetTime += Now - LastLootPursuit > 0.5f ? Now - LastLootPursuit : 0.0f;
    LastLootPursuit = Now;
    // Not reached in 20 s of going for it (behind a closed door, up on a roof): given up.
    // The next pickup is looked for at once when this one is taken or given up (a second's wait sent the bot off to
    // its next goal with loot left around it).
    if (Now - LootTargetTime > 20.0f)
    {
        MarkUnreachable(Target);
        LootTarget = nullptr;
        NextLootSearch = 0.0f;
        return false;
    }
    if (Dist2D(PickupLocation, Location) < 200.0f && FMath::Abs(PickupLocation.Z - Location.Z) < 250.0f)
    {
        // BT_Phoebe_Loot's "Loot Interaction" (FortAthenaBTTask_Interact; 21.40 ExecuteTask 0x15366a1b0 starts the
        // interaction for the context info's duration, focused on the pickup): the bot stops at the pickup and holds the
        // interaction for the loot selection skill set's LootPickupInteractionTime +- its deviation before the item is its
        // own, as a player holds the key. Core took it the frame it came within reach, mid-run. An interaction broken off
        // (a fight, the storm) starts again when the bot is back.
        if (LootInteractionTarget.Get() != Target || Now - LastLootInteractionTime > 0.5f)
        {
            LootInteractionTarget = Target;
            LootInteractionEndTime = Now + RollWithDeviation(AIBotSkills.LootPickupInteractionTime, AIBotSkills.LootPickupInteractionTimeDeviation);
        }
        LastLootInteractionTime = Now;
        if (Now < LootInteractionEndTime)
        {
            StopMoving();
            FaceTowards(PickupLocation, Now, 0.5f);
            return true;
        }
        LootInteractionTarget = nullptr;
        TakePickup(Target);
        LootTarget = nullptr;
        NextLootSearch = 0.0f;
        return true;
    }
    // Right above or below it (another floor, a roof): out of reach for a bot without a path. With a navmesh the path
    // takes it up the stairs, so it is given a few seconds first (CoreV2 #252: ammo on an upper floor was given up as
    // the bot walked under it).
    if (Dist2D(PickupLocation, Location) < 120.0f && (!Manager->HasNavigation() || Now - LootTargetTime > 8.0f))
    {
        // On the roof (or floor) over it: the bot breaks through to it (CoreV2 #275).
        if (BreakDownFromRoof(Now, PickupLocation))
        {
            LootTargetTime = Now;
            return true;
        }
        MarkUnreachable(Target);
        LootTarget = nullptr;
        NextLootSearch = 0.0f;
        return false;
    }
    MoveTowards(PickupLocation, Now, 50.0f);
    return true;
#else
    return false;
#endif
}

static TArray<UFortMontageItemDefinitionBase*>& BotEmotes()
{
    static TArray<UFortMontageItemDefinitionBase*> EmoteAssets;
    static bool bLoaded = false;
    // 1.7.2 has no UFortMontageItemDefinitionBase (its emotes are ServerEmote's): no emotes for the bots there.
    if (!bLoaded && UFortMontageItemDefinitionBase::StaticClass())
    {
        bLoaded = true;
        for (const wchar_t* Path : { L"/Game/Athena/Items/Cosmetics/Dances/EID_DanceMoves.EID_DanceMoves", L"/Game/Athena/Items/Cosmetics/Dances/EID_Floss.EID_Floss",
                 L"/Game/Athena/Items/Cosmetics/Dances/EID_Fresh.EID_Fresh", L"/Game/Athena/Items/Cosmetics/Dances/EID_BreakDance.EID_BreakDance" })
        {
            if (UFortMontageItemDefinitionBase* Emote = KeepLoaded(LoadObject<UFortMontageItemDefinitionBase>(nullptr, Path)))
            {
                EmoteAssets.Add(Emote);
            }
        }
    }
    return EmoteAssets;
}

void FCoreAthenaBotController::StopEmote()
{
#if WITH_SERVER_CODE
    if (!bEmoting)
    {
        return;
    }
    bEmoting = false;
    EmoteUntil = 0.0f;
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UAbilitySystemComponent* AbilitySystem = Pawn ? static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent) : nullptr;
    TAssetSubclassOf<UGameplayAbility>* EmoteAbility = EmoteGameplayAbility();
    UClass* AbilityClass = EmoteAbility ? EmoteAbility->LoadSynchronous() : nullptr;
    FGameplayAbilitySpec* Spec = AbilitySystem && AbilityClass ? AbilitySystem->FindAbilitySpecFromClass(AbilityClass) : nullptr;
    if (!Spec)
    {
        return;
    }
    for (const TArray<UGameplayAbility*>* Instances : { &static_cast<const TArray<UGameplayAbility*>&>(Spec->ReplicatedInstances), &static_cast<const TArray<UGameplayAbility*>&>(Spec->NonReplicatedInstances) })
    {
        for (int32_t Index = Instances->Num() - 1; Index >= 0; --Index)
        {
            if (UGameplayAbility* Instance = (*Instances)[Index])
            {
                Instance->K2_EndAbility();
                break;
            }
        }
    }
#endif
}

bool FCoreAthenaBotController::IsDanceStunned() const
{
    // The dance as the game holds it on the pawn's ability system (5.30): GA_DanceGrenade_Stun holsters the weapon and
    // applies GE_DanceStun, whose granted tag Gameplay.Action.Player.DanceStunned stays while the pawn dances (its
    // MaxAcceleration and JumpZVelocity at 0) and goes with the effect: at its end, or at the dancer's first damage
    // (GAT_DanceGrenade, which the effect grants, removes it on Event.Damage.Received, as for a player). The ability's
    // own activation counts as well: for the quarter second before it applies the effect, and on builds without the tag.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UAbilitySystemComponent* AbilitySystem = Pawn ? static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent) : nullptr;
    if (!AbilitySystem)
    {
        return false;
    }
    static const FName DanceStunnedTag(L"Gameplay.Action.Player.DanceStunned", FNAME_Find);
    if (!DanceStunnedTag.IsNone())
    {
        FGameplayTagContainer DanceStunned;
        DanceStunned.GameplayTags.Add(FGameplayTag{ DanceStunnedTag });
        if (AbilitySystem->HasAllMatchingGameplayTags(DanceStunned))
        {
            return true;
        }
    }
    UClass* AbilityClass = DanceStunAbilityClass();
    FGameplayAbilitySpec* Spec = AbilityClass ? AbilitySystem->FindAbilitySpecFromClass(AbilityClass) : nullptr;
    return Spec && Spec->ActiveCount > 0;
}

void FCoreAthenaBotController::PreloadAssets()
{
#if WITH_SERVER_CODE
    const double Started = FPlatformTime::Seconds();
    // Kept loaded as the emotes are: nothing else holds a montage, so the first collection after the warmup freed them
    // and the next bot to dance loaded its montage again in the middle of the match (CoreV2 #427).
    for (UFortMontageItemDefinitionBase* Emote : BotEmotes())
    {
        KeepLoaded(Emote->Animation.LoadSynchronous());
    }
    // 1.7.2 has no emote ability (and no emotes for the bots: BotEmotes finds none); asking for it ended the server at
    // the first bot (CoreV2 #465).
    if (TAssetSubclassOf<UGameplayAbility>* EmoteAbility = EmoteGameplayAbility())
    {
        KeepLoaded(EmoteAbility->LoadSynchronous());
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %d emotes loaded up front (%.0f ms)"), BotEmotes().Num(), (FPlatformTime::Seconds() - Started) * 1000.0);
#endif
}

void FCoreAthenaBotController::GetPreloadAssetPaths(TArray<FString>& OutPaths)
{
#if WITH_SERVER_CODE
    // PreloadAssets' heavy part, for loading in the background: the emotes' montages and the emote ability (the emotes'
    // own definitions are small and load at once).
    for (UFortMontageItemDefinitionBase* Emote : BotEmotes())
    {
        AddSoftPath(Emote->Animation.ToStringReference(), OutPaths);
    }
    if (TAssetSubclassOf<UGameplayAbility>* EmoteAbility = EmoteGameplayAbility())
    {
        AddSoftPath(EmoteAbility->ToStringReference(), OutPaths);
    }
#endif
}

FCoreAthenaBotLoadout FCoreAthenaBotController::ChooseLoadout()
{
    // A whole locker's loadout, as a player brings: an outfit and a random glider, pickaxe, contrail and back bling of
    // the build's, chosen once for the match (their item definitions are small and load at once; what they point at is
    // GetLoadoutAssetPaths').
    FCoreAthenaBotLoadout Loadout;
#if WITH_SERVER_CODE
    UClass* GliderClass = UAthenaGliderItemDefinition::StaticClass();
    UClass* PickaxeClass = UAthenaPickaxeItemDefinition::StaticClass();
    Loadout.Character = reinterpret_cast<UObject*>(RandomCharacter());
    UObject* Glider = FFortAthenaLoadout::HasGlider() ? RandomCosmetic(L"AthenaGlider") : nullptr;
    Loadout.Glider = Glider && GliderClass && Glider->IsA(GliderClass) ? Glider : reinterpret_cast<UObject*>(DefaultGlider());
    UObject* RandomPickaxe = RandomCosmetic(L"AthenaPickaxe");
    UAthenaPickaxeItemDefinition* Pickaxe = RandomPickaxe && PickaxeClass && RandomPickaxe->IsA(PickaxeClass) ? reinterpret_cast<UAthenaPickaxeItemDefinition*>(RandomPickaxe) : nullptr;
    Loadout.Pickaxe = Pickaxe && static_cast<UFortWeaponItemDefinition*>(Pickaxe->WeaponDefinition) ? Pickaxe : nullptr;
    Loadout.Contrail = FFortAthenaLoadout::HasSkyDiveContrail() ? RandomCosmetic(L"AthenaSkyDiveContrail") : nullptr;
    Loadout.Backpack = FFortAthenaLoadout::HasBackpack() && FMath::FRand() < 0.6f ? RandomCosmetic(L"AthenaBackpack") : nullptr;
#endif
    return Loadout;
}

void FCoreAthenaBotController::SetLoadout(const FCoreAthenaBotLoadout& Loadout)
{
    bLoadoutChosen = true;
    LoadoutCharacter = Loadout.Character;
    LoadoutGlider = Loadout.Glider;
    LoadoutPickaxe = Loadout.Pickaxe;
    LoadoutContrail = Loadout.Contrail;
    BackpackDefinition = Loadout.Backpack;
}

void FCoreAthenaBotController::GetLoadoutAssetPaths(const FCoreAthenaBotLoadout& Loadout, const AFortGameModeAthena* GameMode, TArray<FString>& OutPaths)
{
#if WITH_SERVER_CODE
    // What the bot's spawn loads (SpawnPawnAt): the outfit's hero names its specializations softly, which the look hero
    // (CreateLookHero) loads and whose character parts SetHeroType loads (GetSpecializationPartPaths, once a
    // specialization is in); and the pickaxe's weapon, which EquipWeaponDefinition spawns from its actor class, with its
    // mesh and its abilities. Each was a synchronous load in the frame the bot came in.
    UAthenaCharacterItemDefinition* Character = reinterpret_cast<UAthenaCharacterItemDefinition*>(Loadout.Character);
    UFortHeroType* HeroType = Character ? static_cast<UFortHeroType*>(Character->HeroDefinition) : nullptr;
    if (HeroType && UFortHeroType::HasSpecializations())
    {
        const TArray<TAssetPtr<UFortHeroSpecialization>>& Specializations = HeroType->Specializations;
        for (int32_t Index = 0; Index < Specializations.Num(); ++Index)
        {
            AddSoftPath(SoftElementAt(Specializations, Index).ToStringReference(), OutPaths);
        }
    }
    UObject* Weapon = reinterpret_cast<UObject*>(PickaxeWeaponOf(Loadout.Pickaxe, GameMode));
    for (const wchar_t* Member : { L"WeaponActorClass", L"WeaponMeshOverride", L"PrimaryFireAbility" })
    {
        AddSoftMemberPaths(Weapon, Member, OutPaths);
    }
    AddSoftMemberPaths(Weapon, L"EquippedAbilities", OutPaths);
#endif
}

void FCoreAthenaBotController::GetSpecializationPartPaths(UObject* Specialization, TArray<FString>& OutPaths)
{
#if WITH_SERVER_CODE
    UClass* SpecializationClass = UFortHeroSpecialization::HasCharacterParts() ? UFortHeroSpecialization::StaticClass() : nullptr;
    UFortHeroSpecialization* Loaded = Specialization && SpecializationClass && Specialization->IsA(SpecializationClass) ? reinterpret_cast<UFortHeroSpecialization*>(Specialization) : nullptr;
    if (!Loaded)
    {
        return;
    }
    const TArray<TAssetPtr<UCustomCharacterPart>>& Parts = Loaded->CharacterParts;
    for (int32_t Index = 0; Index < Parts.Num(); ++Index)
    {
        AddSoftPath(SoftElementAt(Parts, Index).ToStringReference(), OutPaths);
    }
#endif
}

bool FCoreAthenaBotController::PlayEmote(float Now, float Duration)
{
#if WITH_SERVER_CODE
    TArray<UFortMontageItemDefinitionBase*>& EmoteAssets = BotEmotes();
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UAbilitySystemComponent* AbilitySystem = Pawn ? static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent) : nullptr;
    TAssetSubclassOf<UGameplayAbility>* EmoteAbility = EmoteGameplayAbility();
    UClass* AbilityClass = EmoteAbility ? EmoteAbility->LoadSynchronous() : nullptr;
    UGameplayAbility* Ability = AbilityClass && AbilityClass->IsChildOf(UGameplayAbility::StaticClass()) ? static_cast<UGameplayAbility*>(AbilityClass->GetDefaultObject()) : nullptr;
    if (!AbilitySystem || !Ability || EmoteAssets.Num() == 0)
    {
        return false;
    }
    // A player stands still to emote: a bot still moving waits (it slid along dancing).
    UCharacterMovementComponent* Movement = static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->CharacterMovement;
    const FVector Velocity = Movement ? static_cast<FVector>(Movement->Velocity) : FVector();
    StopMoving();
    if (Velocity.X * Velocity.X + Velocity.Y * Velocity.Y > 40.0f * 40.0f)
    {
        return false;
    }
    // A new handle from the engine's counter (1.1 to 1.8.2, which keep their emote body, find it only here: CoreV2 #352);
    // without one the bot doesn't emote.
    FGameplayAbilitySpecHandle NewHandle;
    NewHandle.GenerateNewHandle();
    if (!NewHandle.IsValid())
    {
        return false;
    }
    UFortMontageItemDefinitionBase* Emote = EmoteAssets[FMath::Rand() % EmoteAssets.Num()];
    KeepLoaded(Emote->Animation.LoadSynchronous());
    StopFiring();
    UScriptStruct* SpecStruct = FGameplayAbilitySpec::StaticStruct();
    TArray<uint8_t> SpecStorage;
    SpecStorage.AddZeroed(SpecStruct->GetStructureSize());
    SpecStruct->InitializeStruct(SpecStorage.GetData());
    FGameplayAbilitySpec& Spec = *reinterpret_cast<FGameplayAbilitySpec*>(SpecStorage.GetData());
    Spec.Handle = NewHandle;
    Spec.Ability = Ability;
    Spec.Level = 1;
    Spec.InputID = INDEX_NONE;
    Spec.SourceObject = Emote;
    const FGameplayAbilitySpecHandle Handle = AbilitySystem->GiveAbilityAndActivateOnce(Spec);
    SpecStruct->DestroyStruct(SpecStorage.GetData());
    // Whether the ability ran: a given-once ability that activated is still on the ability system (until it ends).
    const bool bPlaying = Handle.IsValid() && AbilitySystem->FindAbilitySpecFromHandle(Handle) != nullptr;
    static int32_t Logged = 0;
    if (Logged++ < 6)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s emotes %s (%s)"), *BotName, *NameOf(Emote), bPlaying ? L"playing" : L"the emote ability didn't stay active");
    }
    if (!bPlaying)
    {
        return false;
    }
    ++Emotes;
    EmoteUntil = Now + Duration;
    bEmoting = true;
    return true;
#else
    return false;
#endif
}

void FCoreAthenaBotController::TakePickup(AFortPickup* Pickup)
{
#if WITH_SERVER_CODE
    FBotUpdateStep Step(*this, L"pick up", reinterpret_cast<const UObject*>(Pickup->PrimaryPickupItemEntry.ItemDefinition));
    // Into the bot's own inventory (8.30 keeps it in the controller's AFortInventory; Core's brain holds it), and the
    // pickup is gone as when a player takes it.
    FFortItemEntry& Entry = Pickup->PrimaryPickupItemEntry;
    // An Endgame stone: a player's pickup hands it to the game state's OnPickupPreGivenToPlayer before its items go in
    // and OnPickupPostGivenToPlayer after (the controller's IFortInventoryOwnerInterface::OnPickupPreGiven, 8.50
    // 0x16F8F60), and the mutator captures the stone there (0x10630C0 -> 0x106EC40). The bot's controller isn't a player
    // controller, so the bot's pickup calls the game state's pair itself; the stone isn't kept (Core's bot inventory has
    // no place for it), the pickup goes as a taken one does.
    AFortGameModeAthena* GameMode = Manager->GetGameMode();
    const AFortAthenaMutator_Ashton* Ashton = GameMode ? AFortAthenaMutator_Ashton::GetCurrent(GameMode->GetWorld()) : nullptr;
    const int32_t Stone = Ashton ? Ashton->FindStoneIndex(Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Entry.ItemDefinition))) : -1;
    if (Stone >= 0)
    {
        // The player interaction's check (8.51 CL-6165369, 0x1061080) admits only the villain side. The capture callback assumes that check passed.
        if (!AFortAthenaMutator_Ashton::HasVillainMembers() || !Ashton->IsVillain(GetPlayerState()))
        {
            MarkUnreachable(Pickup);
            return;
        }
        AFortGameStateAthena* GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GameMode->GetWorld()->GetGameState()));
        AController* BotController = reinterpret_cast<AController*>(Controller.Get());
        if (!GameState || !BotController || !AFortGameStateAthena::HasOnPickupGivenToPlayer())
        {
            MarkUnreachable(Pickup);
            return;
        }
        GameState->OnPickupPreGivenToPlayer(BotController, Pickup);
        Pickup->bPickedUp = true;
        Manager->ForgetLoot(Pickup);
        GameState->OnPickupPostGivenToPlayer(BotController, Pickup);
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s takes Endgame stone %d (%s), %s"), *BotName, Stone, *NameOf(reinterpret_cast<const UObject*>(static_cast<UFortItemDefinition*>(Entry.ItemDefinition))),
            Ashton->IsStoneCaptured(Stone) ? L"captured" : L"not captured");
        Pickup->K2_DestroyActor();
        return;
    }
    if (!GiveItem(Entry.ItemDefinition, FMath::Max(static_cast<int32_t>(Entry.Count), 1), FMath::Max(static_cast<int32_t>(Entry.LoadedAmmo), 0)))
    {
        MarkUnreachable(Pickup);
        return;
    }
    Pickup->bPickedUp = true;
    Manager->ForgetLoot(Pickup);
    Pickup->K2_DestroyActor();
#endif
}

bool FCoreAthenaBotController::GiveItem(UFortItemDefinition* Definition, int32_t Count, int32_t LoadedAmmo)
{
#if WITH_SERVER_CODE
    if (!Definition)
    {
        return false;
    }
    if (const FCoreAthenaBotConsumable* Consumable = GetConsumableInfo(Definition))
    {
        // A new kind with both kinds taken: the one that restores nothing now is dropped for it, as a player swaps it.
        if (UFortItemDefinition* Swapped = ConsumableToSwapFor(Definition))
        {
            const int32_t SwappedCount = HeldCount(Consumables, Swapped);
            Consumables.Remove(Swapped);
            DropItem(Swapped, SwappedCount, 0);
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s swaps its %d %s for %s"), *BotName, SwappedCount, *NameOf(Swapped), *NameOf(Definition));
        }
        // As many as the stack holds; the rest stays on the floor.
        int32_t& Held = HeldCount(Consumables, Definition);
        const int32_t Taken = FMath::Min(Count, FMath::Max(Consumable->MaxStackSize - Held, 0));
        Held += Taken;
        if (Taken < Count)
        {
            DropItem(Definition, Count - Taken, 0);
        }
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s picks up %d %s (%d held)"), *BotName, Taken, *NameOf(Definition), Held);
    }
    else if (const FCoreAthenaBotThrowable* Throwable = GetThrowableInfo(Definition))
    {
        if (Throwables.Num() > 0 && !Throwables.Contains(Definition))
        {
            return false;
        }
        int32_t& Held = HeldCount(Throwables, Definition);
        const int32_t Taken = FMath::Min(Count, FMath::Max(Throwable->MaxStackSize - Held, 0));
        Held += Taken;
        if (Taken < Count)
        {
            DropItem(Definition, Count - Taken, 0);
        }
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s picks up %d %s to throw (%d held)"), *BotName, Taken, *NameOf(Definition), Held);
    }
    else if (UFortWeaponItemDefinition* WeaponDefinition = Cast<UFortWeaponItemDefinition>(Definition))
    {
        const int32_t Slot = WeaponSlotFor(WeaponDefinition, LoadedAmmo);
        if (Slot == -2)
        {
            return false;
        }
        FCoreAthenaBotWeapon Weapon = GetWeaponInfo(WeaponDefinition);
        Weapon.ItemGuid = FGuid::NewGuid();
        Weapon.LoadedAmmo = FMath::Max(LoadedAmmo, 0);
        // A full inventory swaps: the weapon it replaces drops where the bot stands, as a player's does.
        int32_t Index = WeaponList.Num();
        if (Slot >= 0)
        {
            const FCoreAthenaBotWeapon& Replaced = WeaponList[Slot];
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s swaps its %s %s for a %s %s"), *BotName, RarityName(Replaced.Rarity), *NameOf(Replaced.WeaponDefinition), RarityName(Weapon.Rarity), *NameOf(WeaponDefinition));
            DropItem(Replaced.WeaponDefinition, 1, Replaced.LoadedAmmo);
            WeaponList[Slot] = Weapon;
            Index = Slot;
        }
        else
        {
            WeaponList.Add(Weapon);
        }
        EquippedIndex = -1;
        EquipWeapon(Index);
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s picks up %s (%s, %d loaded, %d ammo held)"), *BotName, *NameOf(WeaponDefinition), WeaponTypeName(Weapon.Type), Weapon.LoadedAmmo, HeldCount(Ammo, Weapon.AmmoDefinition));
    }
    else if (const int32_t Kind = MaterialKindOf(Definition); Kind >= 0)
    {
        // Up to the stack; the rest stays on the floor.
        const int32_t MaxStack = FMath::Max(Definition->GetMaxStackSize(), 1);
        const int32_t Taken = FMath::Min(Count, FMath::Max(MaxStack - Materials[Kind], 0));
        Materials[Kind] += Taken;
        if (Taken < Count)
        {
            DropItem(Definition, Count - Taken, 0);
        }
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s picks up %d %s (%d wood, %d stone, %d metal)"), *BotName, Taken, *NameOf(Definition), Materials[0], Materials[1], Materials[2]);
    }
    else if (Cast<UFortAmmoItemDefinition>(Definition))
    {
        HeldCount(Ammo, Definition) += Count;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s picks up %d %s"), *BotName, Count, *NameOf(Definition));
    }
    else
    {
        return false;
    }
    DropThrowableOverSlots();
    // What the bot holds, in the inventory a spectator reads for it (#937).
    SyncSpectatorInventory();
    return true;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::GiveGrantedItem(UFortItemDefinition* Definition, int32_t Count, bool bInfiniteAmmo)
{
#if WITH_SERVER_CODE
    // The weapons come loaded, as a granted weapon does; a gun the bot has no free slot for stays out (a grant adds, it
    // doesn't swap).
    UFortWeaponItemDefinition* Weapon = Definition && !GetConsumableInfo(Definition) && !GetThrowableInfo(Definition) ? Cast<UFortWeaponItemDefinition>(Definition) : nullptr;
    const int32_t LoadedAmmo = Weapon ? FMath::Max(GetWeaponInfo(Weapon).ClipSize, 1) : 0;
    bPlaylistGivesWeapons |= Weapon != nullptr;
    if (!Definition || (Weapon && WeaponSlotFor(Weapon, LoadedAmmo) != -1))
    {
        return false;
    }
    if (!GiveItem(Definition, Count, LoadedAmmo))
    {
        return false;
    }
    if (Weapon && bInfiniteAmmo)
    {
        for (FCoreAthenaBotWeapon& Held : WeaponList)
        {
            Held.bInfiniteAmmo |= Held.WeaponDefinition == Weapon;
        }
    }
    return true;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::RemoveGrantedItem(UFortItemDefinition* Definition)
{
#if WITH_SERVER_CODE
    if (!Definition)
    {
        return false;
    }
    const FGuid EquippedGuid = !bPickaxeEquipped && WeaponList.IsValidIndex(EquippedIndex) ? WeaponList[EquippedIndex].ItemGuid : FGuid();
    const int32_t RemovedWeapons = WeaponList.RemoveAll([Definition](const FCoreAthenaBotWeapon& Weapon) { return Weapon.WeaponDefinition == Definition; });
    int32_t Removed = RemovedWeapons + Ammo.Remove(Definition) + Consumables.Remove(Definition) + Throwables.Remove(Definition);
    if (const int32_t Kind = MaterialKindOf(Definition); Kind >= 0 && Materials[Kind] > 0)
    {
        Materials[Kind] = 0;
        ++Removed;
    }
    if (Removed == 0)
    {
        return false;
    }
    if (HealingItem == Definition)
    {
        HealingItem = nullptr;
    }
    if (RemovedWeapons > 0)
    {
        CancelReload();
        EquippedIndex = -1;
        for (int32_t Index = 0; Index < WeaponList.Num(); ++Index)
        {
            if (WeaponList[Index].ItemGuid == EquippedGuid)
            {
                EquippedIndex = Index;
            }
        }
        // The gun in its hands went: the pickaxe comes out until a weapon is given or found (ManageWeapon).
        if (EquippedIndex < 0 && !bPickaxeEquipped)
        {
            EquippedWeapon = nullptr;
            EquipPickaxe();
        }
    }
    SyncSpectatorInventory();
    return true;
#else
    return false;
#endif
}

void FCoreAthenaBotController::GiveStartingItems(bool bInitialSpawn)
{
#if WITH_SERVER_CODE
    // What the playlist's mutators give its players (CoreV2 #638: bots ignored the LTM's loadouts): AFortGameModeZone::
    // GetStartingItems (8.50 CL-6058028 0xFA3A20) is the game mode's StartingItems plus the answer of the first mutator's
    // FortGameModeAthena_GetInventoryOverride that answers (its loop stops at the slot's 2). The bot already has the
    // StartingItems it uses (the pickaxe); the override is AFortAthenaMutator_InventoryOverride's, asked with the bot's
    // team (GiveGrantedItem).
    AFortGameModeAthena* GameMode = Manager->GetGameMode();
    UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
    AFortGameStateAthena* GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (!GameState)
    {
        return;
    }
    // 9.01's Wick's Bounty: the mutator's answer adds the bot to its PlayerData (its lives) and gives it TokensToStartWith
    // tokens, as for a player (FortGameModeAthena.cpp's GiveMutatorStartingItems); the answer reads only the controller's
    // player state and adds no item. Asked through the game mode's own GetStartingItems: in 9.01 only Wick's Bounty and
    // the loadout mutators (handled below) answer it, so not with a loadout up.
    if (AAIController* AIController = Controller.Get(); AIController && AFortAthenaMutator_Wax::GetCurrent(World) && AFortGameModeZone::HasGetStartingItems()
        && !AFortAthenaMutator_InventoryOverride::HasActiveLoadouts(GameState))
    {
        TStructArray<FItemAndCount> StartingItems;
        GameMode->GetStartingItems(StartingItems, bInitialSpawn, reinterpret_cast<AController*>(AIController));
        StartingItems.Empty();
    }
    TArray<const FItemAndCount*> Items;
    UClass* const OverrideClass = AFortAthenaMutator_InventoryOverride::StaticClass();
    const TArray<UObject*>* MutatorList = OverrideClass && AFortAthenaMutator_InventoryOverride::HasInventoryLoadouts() ? GameState->GetGameplayMutatorList() : nullptr;
    AFortPlayerStateAthena* PlayerState = GetPlayerState();
    const uint8_t TeamIndex = PlayerState ? static_cast<uint8_t>(PlayerState->TeamIndex) : 0;
    for (int32_t Index = 0; MutatorList && Index < MutatorList->Num(); ++Index)
    {
        UObject* Mutator = (*MutatorList)[Index];
        if (!Mutator || !Mutator->IsA(OverrideClass) || (AFortAthenaMutator::HasMutatorActive() && !reinterpret_cast<AFortAthenaMutator*>(Mutator)->bMutatorActive))
        {
            continue;
        }
        if (reinterpret_cast<AFortAthenaMutator_InventoryOverride*>(Mutator)->GetInventoryOverrideForBot(bInitialSpawn, TeamIndex, GameState, Items))
        {
            break;
        }
    }
    int32_t Given = 0;
    for (const FItemAndCount* Entry : Items)
    {
        UFortItemDefinition* Definition = Entry ? static_cast<UFortItemDefinition*>(Entry->Item) : nullptr;
        Given += Definition && GiveGrantedItem(Definition, FMath::Max(static_cast<int32_t>(Entry->Count), 1)) ? 1 : 0;
    }
    if (Given > 0)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s gets the playlist's %d of %d items%s"), *BotName, Given, Items.Num(), bInitialSpawn ? L" (its first spawn)" : L"");
    }
    ApplyLoadoutGadgets(Items);
#endif
}

void FCoreAthenaBotController::ApplyLoadoutGadgets(const TArray<const FItemAndCount*>& Items)
{
#if WITH_SERVER_CODE
    // 8.50's Endgame (CoreV2 #642): a player's loadout gadget is applied by the inventory (ApplyGadgetData): its
    // CharacterParts dress them (the Chitauri's AGID_AshtonPack_Milo, the heroes' AGID_Athena_Booty_Ashton has none) and
    // its passive ability GA_AshtonPack_EquipWeapon_Milo gives the Chitauri their Milo rifle and launcher. A bot's items
    // aren't an inventory, so neither happened and bots weren't Chitauri. Core's: the gadget's parts go on the bot's
    // player state over the outfit's, and a villain bot is given the Endgame mutator's weapons among VillainItemDefs.
    AFortPlayerStateAthena* State = GetPlayerState();
    if (!State)
    {
        return;
    }
    bool bChanged = false;
    bool bDressed = false;
    for (const FItemAndCount* Entry : Items)
    {
        UFortGadgetItemDefinition* Gadget = Entry ? Cast<UFortGadgetItemDefinition>(static_cast<UFortItemDefinition*>(Entry->Item)) : nullptr;
        const UProperty* PartsProperty = Gadget ? Gadget->GetClass()->FindPropertyByName(FName(L"CharacterParts", FNAME_Find)) : nullptr;
        if (!PartsProperty)
        {
            continue;
        }
        const TArray<UCustomCharacterPart*>& Parts = *reinterpret_cast<const TArray<UCustomCharacterPart*>*>(reinterpret_cast<const uint8_t*>(Gadget) + PartsProperty->GetOffset_ForInternal());
        bDressed |= Parts.Num() > 0;
        for (UCustomCharacterPart* Part : Parts)
        {
            const EFortCustomPartType PartType = Part ? static_cast<EFortCustomPartType>(Part->CharacterPartType) : EFortCustomPartType::GetNumTypes();
            if (PartType < EFortCustomPartType::GetNumTypes() && State->GetCharacterPart(PartType) != Part)
            {
                State->GetCharacterPart(PartType) = Part;
                bChanged = true;
            }
        }
    }
    if (bChanged)
    {
        State->OnRep_CharacterParts();
        State->ForceNetUpdate();
    }
    AFortGameModeAthena* GameMode = Manager->GetGameMode();
    const AFortAthenaMutator_Ashton* Ashton = GameMode && bDressed ? AFortAthenaMutator_Ashton::GetCurrent(GameMode->GetWorld()) : nullptr;
    if (!Ashton || !Ashton->IsVillain(State))
    {
        return;
    }
    const TArray<UFortWorldItemDefinition*>& VillainItems = const_cast<AFortAthenaMutator_Ashton*>(Ashton)->VillainItemDefs;
    for (int32_t Index = 0; Index < VillainItems.Num(); ++Index)
    {
        UFortWeaponItemDefinition* Weapon = Cast<UFortWeaponItemDefinition>(static_cast<UFortItemDefinition*>(VillainItems[Index]));
        const int32_t LoadedAmmo = Weapon ? FMath::Max(GetWeaponInfo(Weapon).ClipSize, 1) : 0;
        if (Weapon && WeaponSlotFor(Weapon, LoadedAmmo) == -1)
        {
            GiveItem(Weapon, 1, LoadedAmmo);
        }
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is a Chitauri (the Endgame kit's parts and weapons)"), *BotName);
#endif
}

bool FCoreAthenaBotController::Storm(float Now)
{
    // 8.30's _Storm: the safe zone's phase and state feed the behaviour tree, which heads for the next circle.
    FVector Center;
    float Radius = 0.0f;
    if (!Manager->GetSafeZone(Center, Radius))
    {
        return false;
    }
    // The last circle closes to a point: nothing is inside it, so only once it is time to run there.
    if (Radius <= 0.0f && !bHeadingForSafeZone)
    {
        return false;
    }
    const FVector Location = LocationOf(GetPawn());
    // Once on its way in, it goes well inside (it stopped at the edge, wandered out and turned back in).
    // 0.9 is ShouldHeadForSafeZone's: with 0.95 a bot between the two kept losing its heals and builds and did not run.
    if (Dist2D(Location, Center) <= Radius * (Goal == ECoreAthenaBotGoal::Storm ? 0.75f : bHeadingForSafeZone ? 0.9f : 0.95f))
    {
        return false;
    }
    // Given up on the way in (TryToUnstuck's GiveUp: held in one place, no nearer in 15 s), it walks the detour first, as
    // ChooseGoal has it walk one for any other goal. Storm ran ahead of ChooseGoal and set the same goal again, so
    // the give-up did nothing: whole squads ran the same path round a basement or a pit until the storm took them
    // (CoreV2 #936, 8.51 log: 30 bots held 1-6 minutes, all heading for the circle).
    if (Now < DetourUntil && bHasWanderGoal)
    {
        MoveTowards(WanderGoal, Now, 100.0f);
        return true;
    }
    // A point well inside the circle on the bot's side of it.
    const FVector Inward = Direction2D(Center, Location);
    const FVector Goal = Manager->KeepToSideOfBarrier(Location, FVector(Center.X + Inward.X * Radius * 0.4f, Center.Y + Inward.Y * Radius * 0.4f, Location.Z));
    MoveTowards(Goal, Now, 300.0f);
    return true;
}

// How long before the storm has closed in a bot means to be in the next safe zone (Core's).
static constexpr float SafeZoneSpareTime = 15.0f;

bool FCoreAthenaBotController::ShouldHeadForSafeZone(float Now) const
{
    return ShouldHeadForSafeZone(Now, SafeZoneSpareTime);
}

bool FCoreAthenaBotController::ShouldHeadForSafeZone(float Now, float SpareTime) const
{
    // Inside the next circle with room to spare, nothing to run from.
    FVector Center;
    float Radius = 0.0f;
    if (!Manager->GetSafeZone(Center, Radius))
    {
        return false;
    }
    const float Remaining = Dist2D(LastKnownPosition, Center) - Radius * 0.9f;
    if (Remaining <= 0.0f)
    {
        return false;
    }
    // In the storm now: out of it first.
    FVector StormCenter;
    float StormRadius = 0.0f;
    if (Manager->GetCurrentSafeZone(StormCenter, StormRadius) && Dist2D(LastKnownPosition, StormCenter) > StormRadius * 0.97f)
    {
        return true;
    }
    // The storm's edge closes in from where it is to the next circle by SafeZoneFinishShrinkTime (it waits, then
    // shrinks at a steady pace): a bot inside the circle now that heads straight in, getting there by then, stays ahead
    // of it all the way. So it sets off once the time left is what the run takes, with 15 s to spare 🟡. The pace is
    // Phoebe's estimate (21.40 AFortAthenaAIBotController::PrepareSafeLocationBatchCheck 0x1533d4670, which
    // UFortAthenaAIBotEvaluator_Storm::ShouldEscapeStorm reaches through IsOkToReachLocation): the movement skill set's
    // TraversalSpeedEstimation while the bot is unaware, TraversalSpeedEstimationWithThreat at any higher alert level
    // (12.60 rows 300 and 200 cm/s at every skill; 300 without the skill set). A bot in a fight runs slower and stops on
    // the way, so it sets off sooner. 300 matched the whole runs to the circle in CoreV2 #968's 5.40 log (3-3.5 m/s).
    // A circle that finished closing has its next one set at the next phase.
    const float Finish = Manager->GetSafeZoneFinishShrinkTime();
    if (Finish <= Now || Finish - Now > 1800.0f)
    {
        return false;
    }
    const float RunSpeed = FMath::Max(CurrentAlertLevel != ECoreAlertLevel::Unaware ? AIBotSkills.TraversalSpeedEstimationWithThreat : AIBotSkills.TraversalSpeedEstimation, 50.0f);
    return Now + Remaining / RunSpeed + SpareTime >= Finish;
}

bool FCoreAthenaBotController::IsOkToReachLocation(const FVector& Destination, float Now) const
{
    SafeLocationCheckInputData Data;
    PrepareSafeLocationBatchCheck(Data, Now);
    return EstimateIfSafeToReachLocationBatch(Data, Destination);
}

void FCoreAthenaBotController::PrepareSafeLocationBatchCheck(SafeLocationCheckInputData& OutData, float Now) const
{
    // 21.40 0x1533d4660.
    AFortGameModeAthena* const GameMode = Manager->GetGameMode();
    AFortSafeZoneIndicator* const Indicator = GameMode ? static_cast<AFortSafeZoneIndicator*>(GameMode->SafeZoneIndicator) : nullptr;
    const float Finish = Manager->GetSafeZoneFinishShrinkTime();
    if (!Indicator || Finish <= 0.0f || !Manager->GetSafeZone(OutData.NextCenter, OutData.NextRadius) || !Manager->GetCurrentSafeZone(OutData.CurrentCenter, OutData.CurrentRadius))
    {
        return;
    }
    OutData.bHasSafeZone = true;
    OutData.CurrentLocation = LastKnownPosition;
    OutData.bInsideNextSafeZone = Dist2D(LastKnownPosition, OutData.NextCenter) < OutData.NextRadius;
    OutData.Speed = FMath::Max(CurrentAlertLevel != ECoreAlertLevel::Unaware ? AIBotSkills.TraversalSpeedEstimationWithThreat : AIBotSkills.TraversalSpeedEstimation, 50.0f);
    OutData.TimeToStartShrink = static_cast<float>(Indicator->SafeZoneStartShrinkTime) - Now;
    OutData.TimeToFinishShrink = Finish - Now;
}

bool FCoreAthenaBotController::EstimateIfSafeToReachLocationBatch(const SafeLocationCheckInputData& Data, const FVector& Destination)
{
    // 21.40 0x1533b58f0, on the ground plane as the rest of Core's storm checks. Epic goes from the indicator's LastCenter and
    // LastRadius; from the circle as it is now, the same steady shrink gives the same circle.
    if (!Data.bHasSafeZone)
    {
        return true;
    }
    const float TimeToReach = Dist2D(Destination, Data.CurrentLocation) / Data.Speed;
    const float DistanceToNext = Dist2D(Destination, Data.NextCenter);
    // Up to 0.9 of the next circle's radius, or anywhere in it once it has closed: ShouldHeadForSafeZone runs in from the ring
    // outside that until then, so a spot there needs the time as one outside does.
    if (DistanceToNext < Data.NextRadius * (Data.TimeToFinishShrink > 0.0f ? 0.9f : 1.0f))
    {
        return Data.bInsideNextSafeZone || Data.TimeToFinishShrink >= TimeToReach;
    }
    // With ShouldHeadForSafeZone's spare time (Epic's has none), which would else turn the bot back on its way there.
    if (TimeToReach + (DistanceToNext - Data.NextRadius * 0.9f) / Data.Speed + SafeZoneSpareTime > Data.TimeToFinishShrink)
    {
        return false;
    }
    const float ShrinkFrom = FMath::Max(Data.TimeToStartShrink, 0.0f);
    const float ShrinkLeft = Data.TimeToFinishShrink - ShrinkFrom;
    const float Alpha = TimeToReach <= ShrinkFrom ? 0.0f : ShrinkLeft <= 0.0f ? 1.0f : FMath::Min((TimeToReach - ShrinkFrom) / ShrinkLeft, 1.0f);
    const FVector Center = Data.CurrentCenter + (Data.NextCenter - Data.CurrentCenter) * Alpha;
    return Dist2D(Destination, Center) <= FMath::Lerp(Data.CurrentRadius, Data.NextRadius, Alpha);
}

void FCoreAthenaBotController::Wander(float Now)
{
    AFortPlayerPawnAthena* Pawn = GetPawn();
    const FVector Location = LocationOf(Pawn);
    if (!bHasWanderGoal || Dist2D(Location, WanderGoal) < 200.0f || Now >= NextWanderTime)
    {
        float Range = State == ECoreAthenaBotState::Warmup ? 800.0f : 2500.0f;
        FVector Center;
        float Radius = 0.0f;
        FVector Around = Location;
        bool bHasZone = State != ECoreAthenaBotState::Warmup && Manager->GetSafeZone(Center, Radius);
        // The last circle closes to a point: about the circle as it is, until it is time to run in.
        if (bHasZone && Radius <= 0.0f)
        {
            bHasZone = Manager->GetCurrentSafeZone(Center, Radius);
        }
        if (bHasZone && Dist2D(Location, Center) > Radius * 0.5f)
        {
            Around = FVector(Location.X + (Center.X - Location.X) * 0.3f, Location.Y + (Center.Y - Location.Y) * 0.3f, Location.Z);
        }
        // A bot on a player's team stays with its players (StayWithTeam calls it back past 25 m): it wanders around the
        // nearest one standing, within 10 m of them. Onwards, it went out 25 m, was called back, and went out again: back
        // and forth by its player (CoreV2 #264).
        bool bByPlayer = false;
        if (State != ECoreAthenaBotState::Warmup)
        {
            float Nearest = 1e9f;
            for (AFortPlayerPawnAthena* Player : Manager->PlayerTeammatesOf(this))
            {
                if (!Player->bIsDBNO && !Player->bIsSkydiving && !Player->bIsParachuteOpen && Dist2D(LocationOf(Player), Location) < Nearest)
                {
                    Nearest = Dist2D(LocationOf(Player), Location);
                    Around = LocationOf(Player);
                    bByPlayer = true;
                }
            }
        }
        if (bByPlayer)
        {
            Range = 1800.0f;
        }
        // On the ground, onwards: the next goal within 60 degrees of the way it was going (a random one each time sent it
        // back the way it came), turned back towards the middle of the safe zone near its edge.
        float Angle = RandomRange(0.0f, 6.2831853f);
        UCharacterMovementComponent* Movement = Pawn ? static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->CharacterMovement : nullptr;
        const FVector Velocity = Movement ? static_cast<FVector>(Movement->Velocity) : FVector();
        if (!bByPlayer && State != ECoreAthenaBotState::Warmup && (bHasWanderGoal || Velocity.X * Velocity.X + Velocity.Y * Velocity.Y > 100.0f * 100.0f))
        {
            const FVector Heading = Velocity.X * Velocity.X + Velocity.Y * Velocity.Y > 100.0f * 100.0f ? Direction2D(FVector(), FVector(Velocity.X, Velocity.Y, 0.0f)) : Direction2D(Location, WanderGoal);
            if (Heading.SizeSquared() > 0.01f)
            {
                Angle = FMath::Atan2(Heading.Y, Heading.X) + RandomRange(-1.05f, 1.05f);
            }
        }
        float Distance = RandomRange(Range * 0.3f, Range);
        WanderGoal = FVector(Around.X + FMath::Cos(Angle) * Distance, Around.Y + FMath::Sin(Angle) * Distance, Location.Z);
        // By its player, a squad spreads out as players do: of a few spots around them, the one farthest from where its
        // bot teammates are and are going (CoreV2 #275: all of them wandered within 10 m of the player, on top of each
        // other, and moved as one).
        if (bByPlayer)
        {
            TArray<FVector> Taken{ Around };
            for (const FCoreAthenaBotController* Teammate : Manager->TeammatesOf(this))
            {
                FVector TheirGoal;
                if (Teammate->GetState() != ECoreAthenaBotState::Landed || !Teammate->GetPawn())
                {
                    continue;
                }
                Taken.Add(LocationOf(Teammate->GetPawn()));
                if (Teammate->GetWanderGoal(TheirGoal))
                {
                    Taken.Add(TheirGoal);
                }
            }
            float BestSpacing = -1.0f;
            for (int32_t Try = 0; Try < 6; ++Try)
            {
                const float TryAngle = RandomRange(0.0f, 6.2831853f);
                const float TryDistance = RandomRange(Range * 0.3f, Range);
                const FVector Candidate(Around.X + FMath::Cos(TryAngle) * TryDistance, Around.Y + FMath::Sin(TryAngle) * TryDistance, Location.Z);
                float Spacing = 1e9f;
                for (const FVector& Other : Taken)
                {
                    Spacing = FMath::Min(Spacing, Dist2D(Candidate, Other));
                }
                if (Spacing > BestSpacing)
                {
                    BestSpacing = Spacing;
                    WanderGoal = Candidate;
                    Distance = TryDistance;
                }
            }
        }
        if (bHasZone && Dist2D(WanderGoal, Center) > Radius * 0.8f)
        {
            // Across a small circle, not out of it on the other side.
            const FVector Inward = Direction2D(Location, Center);
            Distance = FMath::Min(Distance, Dist2D(Location, Center) + Radius * 0.6f);
            WanderGoal = FVector(Location.X + Inward.X * Distance, Location.Y + Inward.Y * Distance, Location.Z);
        }
        WanderGoal = Manager->KeepToSideOfBarrier(Location, WanderGoal);
        bHasWanderGoal = true;
        NextWanderTime = Now + (State == ECoreAthenaBotState::Warmup ? RandomRange(5.0f, 9.0f) : 15.0f);
    }
    MoveTowards(WanderGoal, Now, 150.0f);
}

void FCoreAthenaBotController::SetGoal(ECoreAthenaBotGoal NewGoal, float Now)
{
    if (NewGoal != Goal)
    {
        Goal = NewGoal;
        GoalStartTime = Now;
        ++GoalChanges;
    }
}

bool FCoreAthenaBotController::PursueGoal(ECoreAthenaBotGoal InGoal, float Now)
{
    switch (InGoal)
    {
    case ECoreAthenaBotGoal::Loot: return Loot(Now, 1e9f);
    case ECoreAthenaBotGoal::Search: return SearchContainer(Now);
    case ECoreAthenaBotGoal::Storm: return Storm(Now);
    case ECoreAthenaBotGoal::Regroup: return StayWithTeam(Now);
    case ECoreAthenaBotGoal::Harvest: return Harvest(Now);
    case ECoreAthenaBotGoal::Hunt: return Investigate(Now);
    case ECoreAthenaBotGoal::TravelToPOI: return SelectNextPOI(Now);
    case ECoreAthenaBotGoal::Wander: Wander(Now); return true;
    default: return false;
    }
}

const wchar_t* FCoreAthenaBotController::ChooseGoal(float Now)
{
    // The goal the bot set out on comes first while it applies: the pickup or container it is going for, the circle, a
    // teammate it is going back to, the building it is breaking. Then a new one: the next circle, a container, the
    // team, loot farther away, materials. With none of those left (the spot looted out), a goal that takes it
    // somewhere: a player near it (Investigate), the next POI (SelectNextPOI), or onwards (Wander); these also hold
    // until they're done, unless loot or a container shows up meanwhile.
    switch (Goal)
    {
    case ECoreAthenaBotGoal::Loot:
    case ECoreAthenaBotGoal::Search:
    case ECoreAthenaBotGoal::Storm:
    case ECoreAthenaBotGoal::Regroup:
    case ECoreAthenaBotGoal::Harvest:
        if (PursueGoal(Goal, Now))
        {
            return GoalName(Goal);
        }
        break;
    default:
        break;
    }
    for (const ECoreAthenaBotGoal Next : { ECoreAthenaBotGoal::Storm, ECoreAthenaBotGoal::Search, ECoreAthenaBotGoal::Regroup, ECoreAthenaBotGoal::Loot, ECoreAthenaBotGoal::Harvest })
    {
        // Materials wait until the bot has a gun (a bot that landed empty-handed chopped trees instead of arming itself).
        if (Next == ECoreAthenaBotGoal::Harvest && !HasUsableWeapon())
        {
            continue;
        }
        if (Next != Goal && PursueGoal(Next, Now))
        {
            SetGoal(Next, Now);
            return GoalName(Next);
        }
    }
    if (Now < DetourUntil)
    {
        Wander(Now);
        return L"detour";
    }
    if ((Goal == ECoreAthenaBotGoal::Hunt || Goal == ECoreAthenaBotGoal::TravelToPOI) && PursueGoal(Goal, Now))
    {
        return GoalName(Goal);
    }
    for (const ECoreAthenaBotGoal Next : { ECoreAthenaBotGoal::Hunt, ECoreAthenaBotGoal::TravelToPOI, ECoreAthenaBotGoal::Wander })
    {
        if (Next != Goal && PursueGoal(Next, Now))
        {
            SetGoal(Next, Now);
            return GoalName(Next);
        }
    }
    // Wandering already (it is always possible).
    Wander(Now);
    SetGoal(ECoreAthenaBotGoal::Wander, Now);
    return GoalName(ECoreAthenaBotGoal::Wander);
}

bool FCoreAthenaBotController::MoveToHuntedEnemy(AFortPawn* Target, float Now)
{
#if WITH_SERVER_CODE
    // Up to the enemy itself, so a wall between them holds the bot up and it breaks through (TryToUnstuck). It stopped 3 m
    // short on the ground plane and stood there for as long as the enemy sat still behind the wall or a floor away.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn)
    {
        return false;
    }
    const FVector TargetLocation = LocationOf(Target);
    if (Dist2D(TargetLocation, LocationOf(Pawn)) > 150.0f)
    {
        HuntReachedTime = -1.0f;
        MoveTowards(TargetLocation, Now, 100.0f);
        return true;
    }
    if (BreakDownFromRoof(Now, TargetLocation))
    {
        HuntReachedTime = -1.0f;
        return true;
    }
    StopMoving();
    if (HuntReachedTime < 0.0f)
    {
        HuntReachedTime = Now;
    }
    if (Now - HuntReachedTime < 8.0f)
    {
        return true;
    }
    HuntReachedTime = -1.0f;
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is where %s is and doesn't see them (%.0f m up or down), and leaves them"), *BotName, *NameOf(Target), FMath::Abs(TargetLocation.Z - LocationOf(Pawn).Z) / 100.0f);
#endif
    return false;
}

bool FCoreAthenaBotController::Investigate(float Now)
{
#if WITH_SERVER_CODE
    // 21.40's UFortAthenaAIBotEvaluator_Investigate (GetLastKnownPosition, SetDestination): an armed bot (two guns with
    // ammo) heads for a player within 100 m inside the safe zone, at most three bots for one player; other bots are left
    // to meet it by chance (WillEngageBot). Once the player is in sight, RangeAttack fights them.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    const int32_t Armed = static_cast<int32_t>(Algo::CountIf(WeaponList, [this](const FCoreAthenaBotWeapon& Weapon) { return HasAmmoFor(Weapon); }));
    // A bot on a player's team stays with its players: it fights what comes to them rather than going hunting.
    if (!Pawn || Armed < 2 || Manager->PlayerTeammatesOf(this).Num() > 0)
    {
        HuntTarget = nullptr;
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    SafeLocationCheckInputData SafeLocation;
    PrepareSafeLocationBatchCheck(SafeLocation, Now);
    const auto Huntable = [&](AFortPawn* Other, float Range)
    {
        return Other && !Other->bIsDying && !Other->IsPendingKill() && Manager->TeamOfPawn(Other) != Team && Dist2D(LocationOf(Other), Location) < Range
            && EstimateIfSafeToReachLocationBatch(SafeLocation, LocationOf(Other));
    };
    AFortPawn* Target = HuntTarget.Get();
    if (Target && !Huntable(Target, HuntRange * 1.5f))
    {
        Target = nullptr;
        HuntTarget = nullptr;
    }
    if (!Target)
    {
        if (Now < NextHuntSearch)
        {
            return false;
        }
        NextHuntSearch = Now + 3.0f;
        float Best = HuntRange;
        for (const TWeakObjectPtr<AFortPawn>& Weak : Manager->GetEnemyPawns())
        {
            AFortPawn* Other = Weak.Get();
            if (!Huntable(Other, Best) || Manager->FindBot(reinterpret_cast<UObject*>(Other)) || Manager->CountHuntersOf(Other, this) >= MaxHuntersPerPlayer)
            {
                continue;
            }
            Best = Dist2D(LocationOf(Other), Location);
            Target = Other;
        }
        if (!Target)
        {
            return false;
        }
        HuntTarget = Target;
        HuntReachedTime = -1.0f;
        ++Hunts;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s goes after %s %.0f m away"), *BotName, *NameOf(Target), Best / 100.0f);
    }
    if (!MoveToHuntedEnemy(Target, Now))
    {
        HuntTarget = nullptr;
        NextHuntSearch = Now + 20.0f;
        return false;
    }
    return true;
#else
    return false;
#endif
}

void FCoreAthenaBotController::ClearNextDestination()
{
    NextPOI = -1;
}

bool FCoreAthenaBotController::SelectNextPOI(float Now)
{
#if WITH_SERVER_CODE
    // 21.40's UFortAthenaAIBotEvaluator_SelectNextPOI: with nothing left to loot where it is, the bot sets off for the
    // best spot near it (FindNextBestPOI: a named location or a cluster of chests with loot left, inside the next safe
    // zone, not one it has been to), a teammate's choice first so the team stays together; it arrives within a third of
    // the spot's radius, and the loot there takes over.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn)
    {
        return false;
    }
    // A bot on a player's team goes where its players go (StayWithTeam): the next spot is theirs to choose.
    if (Manager->PlayerTeammatesOf(this).Num() > 0)
    {
        ClearNextDestination();
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    const FCoreAthenaBotLandingSpot* Spot = Manager->GetPOI(NextPOI);
    if (Spot)
    {
        // A spot the storm is closing on is given up.
        FVector Center;
        float Radius = 0.0f;
        if (Manager->GetSafeZone(Center, Radius) && Dist2D(Spot->Location, Center) > Radius * 0.9f)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s gives up on %s (outside the safe zone)"), *BotName, *Spot->Name);
            ClearNextDestination();
            Spot = nullptr;
        }
        // Not there in three minutes (the way is blocked): another one.
        else if (Now - POITravelStartTime > 180.0f)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s gives up on %s (%.0f m short of it)"), *BotName, *Spot->Name, Dist2D(Location, POIDestination) / 100.0f);
            ClearNextDestination();
            Spot = nullptr;
        }
        else if (Dist2D(Location, POIDestination) < FMath::Max(Spot->Radius * 0.33f, 1500.0f))
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s arrives at %s after %.0f s"), *BotName, *Spot->Name, Now - POITravelStartTime);
            ++POIsVisited;
            ClearNextDestination();
            return false;
        }
    }
    if (!Spot)
    {
        if (Now < NextPOISearch)
        {
            return false;
        }
        NextPOISearch = Now + 3.0f;
        // Where it is now counts as looted.
        if (const int32_t Here = Manager->FindPOIAt(Location); Here >= 0 && !VisitedPOIs.Contains(Here))
        {
            VisitedPOIs.Add(Here);
        }
        int32_t Next = -1;
        for (FCoreAthenaBotController* Teammate : Manager->TeammatesOf(this))
        {
            if (Teammate->GetState() == ECoreAthenaBotState::Landed && Teammate->GetNextPOI() >= 0
                && !VisitedPOIs.Contains(Teammate->GetNextPOI()))
            {
                Next = Teammate->GetNextPOI();
                break;
            }
        }
        if (Next < 0)
        {
            Next = Manager->FindNextBestPOI(Location, VisitedPOIs);
        }
        Spot = Manager->GetPOI(Next);
        if (!Spot)
        {
            return false;
        }
        NextPOI = Next;
        VisitedPOIs.Add(Next);
        POITravelStartTime = Now;
        // A spot on the ground near its middle (the volume's centre can be in the air or inside a building).
        if (!Manager->FindGroundNear(Spot->Location, Spot->Radius * 0.25f, POIDestination))
        {
            POIDestination = FVector(Spot->Location.X, Spot->Location.Y, Location.Z);
        }
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s has looted its spot and heads for %s %.0f m away"), *BotName, *Spot->Name, Dist2D(Location, POIDestination) / 100.0f);
    }
    MoveTowards(POIDestination, Now, 300.0f);
    return true;
#else
    return false;
#endif
}

void FCoreAthenaBotController::MoveTowards(const FVector& Destination, float Now, float AcceptanceRadius)
{
#if WITH_SERVER_CODE
    const FBotTimeScope Time(*Manager, false);
    // A path on the invoker navmesh (Core's UAthenaNavSystem) where there is one, else the pawn's own movement input,
    // every frame towards the goal, around what blocks it.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    AAIController* AIController = Controller.Get();
    if (!Pawn || !AIController)
    {
        return;
    }
    const FVector Location = LocationOf(Pawn);
    if (Dist2D(Location, Destination) <= AcceptanceRadius)
    {
        StopMoving();
        return;
    }
    // Sprinting to get there, as players do (CoreV2 #373: the bots ran at 4.1 m/s for a second and a half each time their
    // target left their sight, and looked as if they walked); running only while firing.
    SetMovementStyle(!bFiring, Now);
    FVector SteerGoal = Destination;
    if (FollowPath(Destination, Now, AcceptanceRadius, SteerGoal))
    {
        bHasMoveGoal = true;
        MoveGoal = Destination;
        // A path runs through doorways (the door's nav link): the door on the way is opened before the bot walks into it.
        const FVector Next = AIController->GetImmediateMoveDestination();
        const FVector Ahead = Dist2D(Location, Next) > 10.0f ? Direction2D(Location, Next) : Direction2D(Location, Destination);
        if (Now >= NextDoorProbe)
        {
            OpenDoorInTheWay(Ahead, Now);
        }
        // A fence, hedge or railing across the path (props the navmesh paths through) is jumped on the run, as a player
        // does. Only TryToUnstuck jumped, once the bot had stood still against it for 1.5 s, without a run-up, and 1.5 s
        // later it broke it (CoreV2 #973: bots stood at fences for seconds, then broke them).
        if (Now >= NextLowObstacleProbe)
        {
            NextLowObstacleProbe = Now + 0.1f;
            JumpLowObstacleAhead(Ahead, Now);
        }
        // A wall the path doesn't know of (a piece built since its navmesh tile was made, a closed door that didn't
        // open): held up against it for most of a second, the bot steers around it for a moment instead of walking into
        // it until TryToUnstuck's checks (3 s) give up on the path (CoreV2 #252: "some bots walk into walls").
        UCharacterMovementComponent* Movement = static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->CharacterMovement;
        const FVector Velocity = Movement ? static_cast<FVector>(Movement->Velocity) : FVector();
        const bool bHeldUp = Movement && Movement->MovementMode == MoveWalking && FMath::Sqrt(Velocity.X * Velocity.X + Velocity.Y * Velocity.Y) < 60.0f
            && IsBlocked(Pawn, FVector(Location.X, Location.Y, Location.Z - 30.0f), FVector(Location.X, Location.Y, Location.Z - 30.0f) + Ahead * 90.0f)
            && IsBlocked(Pawn, FVector(Location.X, Location.Y, Location.Z + 70.0f), FVector(Location.X, Location.Y, Location.Z + 70.0f) + Ahead * 90.0f);
        if (!bHeldUp)
        {
            HeldUpOnPathSince = -1.0f;
        }
        else if (HeldUpOnPathSince < 0.0f)
        {
            HeldUpOnPathSince = Now;
        }
        else if (Now - HeldUpOnPathSince > 0.75f)
        {
            HeldUpOnPathSince = -1.0f;
            // The same wall again: the steering took it a few metres aside or back, the path led it straight back into the
            // wall the navmesh doesn't know of, and it went back and forth there every 3 s (CoreV2 #973; 5.40 log: Enzo_FN
            // between two points 2.5-4 m apart for 2.5 minutes, "wall on its path" in one status line in four). 21.40's
            // Phoebe counts blocked paths at one spot (UFortAthenaAIBotUnstuckSkillSet's
            // ConsecutiveBlockedPathCountToConsiderPathStuck within DistanceBetweenBlockedPathToConsiderPathStuck) and
            // takes it as stuck then, and its path following smashes the building it hits on its path
            // (UFortAthenaAIBotPathFollowingComponent's HitBuilding / bFindNextSmashable): the second time, the bot
            // frees itself at once (breaks the piece in the way, or builds over what it can't break), once per stretch
            // without progress as TryToUnstuck allows.
            const bool bSameSpot = Now - LastBlockedPathTime < 15.0f && Dist2D(Location, LastBlockedPathLocation) < 400.0f;
            BlockedPathCount = bSameSpot ? BlockedPathCount + 1 : 1;
            if (!bSameSpot)
            {
                LastBlockedPathLocation = Location;
            }
            LastBlockedPathTime = Now;
            if (BlockedPathCount >= 2 && !bFreedSinceProgress && FreeItself(Now, L"a wall on its path again"))
            {
                bFreedSinceProgress = true;
                BlockedPathCount = 0;
                return;
            }
            StopMoving();
            SteerReason = L"wall on its path";
            PathFailedUntil = Now + 1.5f;
            bHasSteerTarget = false;
        }
        return;
    }
    if (!bHasMoveGoal || Dist2D(MoveGoal, Destination) > 150.0f)
    {
        MoveGoal = Destination;
        bHasMoveGoal = true;
    }
    // Facing the way it goes (UpdateFacing turns it along its velocity): Battle Royale's pawn moves slower sideways and
    // backwards (its directional speed curve). Before it gets going, it turns towards the goal.
    FVector Direction = Direction2D(Location, SteerGoal);
    OpenDoorInTheWay(Direction, Now);
    SteerAroundObstacles(Direction, Now);
    // Steered, it runs straight off a cliff's edge (a path goes round, or ends there and hands over to the steering).
    if (BridgeGap(Now, Location, Direction) || AvoidDrop(Direction, SteerGoal, Now))
    {
        return;
    }
    Pawn->AddMovementInput(Direction, 1.0f, false);
#endif
}

void FCoreAthenaBotController::StopMoving()
{
    bHasMoveGoal = false;
    SteerReason = L"standing";
    if (bPathFollowing)
    {
        bPathFollowing = false;
        if (AAIController* AIController = Controller.Get())
        {
            AIController->StopMovement();
        }
    }
}

bool FCoreAthenaBotController::FollowPath(const FVector& Destination, float Now, float AcceptanceRadius, FVector& SteerGoal)
{
#if WITH_SERVER_CODE
    // 21.40's _Movement with a navmesh: AAIController::MoveToLocation with pathfinding (a partial path where the tiles
    // around the bot end), followed by the engine's path following. A far goal is reached a leg at a time, each leg's end
    // a point on the navmesh, and the next leg is asked for while the bot is still on the last one. It steers only when
    // there is no navmesh to path on (off it, its tiles not built yet) or no path, for a moment (21.40's OnGoalOffNavMesh).
    SteerGoal = Destination;
    AAIController* AIController = Controller.Get();
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Manager->HasNavigation() || State != ECoreAthenaBotState::Landed || !AIController || !Pawn)
    {
        if (bPathFollowing)
        {
            StopMoving();
        }
        SteerReason = L"no navigation";
        return false;
    }
    if (Now < PathFailedUntil)
    {
        if (bHasSteerTarget)
        {
            SteerGoal = SteerTarget;
        }
        if (bPathFollowing)
        {
            bPathFollowing = false;
            AIController->StopMovement();
        }
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    // A far goal that drifts (the storm's point on the bot's side of the circle) keeps its leg until it moves a tenth of
    // the way.
    const float GoalDrift = bOnLeg ? FMath::Max(250.0f, Dist2D(Location, Destination) * 0.1f) : 250.0f;
    if (bPathFollowing && Dist2D(PathGoal, Destination) <= GoalDrift && Now < NextPathRequest)
    {
        if (AIController->GetMoveStatus() != PathIdle)
        {
            // Still on its way: a leg's last stretch asks for the next leg, so the bot never stops between legs.
            if (!bOnLeg || Dist2D(Location, PathTarget) > NextLegDistance || Now - LastPathRequest < 1.0f)
            {
                return true;
            }
        }
        else
        {
            bPathFollowing = false;
            if (!bOnLeg && Dist2D(Location, Destination) <= AcceptanceRadius + LastStepDistance)
            {
                // The path ends at the goal's point on the navmesh, a step from the goal itself (an item by a wall, a
                // chest's front): the last step is straight in.
                SteerReason = L"last step";
                PathFailedUntil = Now + 0.75f;
                bHasSteerTarget = false;
                return false;
            }
            if (Dist2D(Location, PathRequestLocation) < 150.0f)
            {
                // A path that took it nowhere: a partial one ending where it stood (the goal is past the navmesh built
                // so far, or cut off from it).
                SteerReason = L"path ends here";
                PathFailedUntil = Now + 1.0f;
                bHasSteerTarget = false;
                return false;
            }
        }
    }
    // At most a few requests a second (a path that ends at once is asked for again).
    if (Now - LastPathRequest < 0.25f)
    {
        return bPathFollowing;
    }
    return RequestPath(Destination, Now, AcceptanceRadius, SteerGoal);
#else
    return false;
#endif
}

#if WITH_SERVER_CODE
// NavFilter_Phoebe (13.00), the filter Epic's bots ask for their paths with: every area to smash through costs 60 times
// the way across it, so a path goes through a wall only where the way round is much longer. Without it a wall costs a
// path its area's entering cost alone. Which area a wall gets (UFortMetaNavArea::PickAreaClass, 7.40 0xC06240): its own
// NavArea classes, else UFortNavArea_DefaultSmashable, or by its health one of the agent's strengths, children of
// UFortNavAreaAutomatic in the data (HuskStrength00_C and up), UFortNavArea_StoneWall where that has none.
static constexpr float SmashableTravelCost = 60.0f;
static const wchar_t* const SmashableNavAreas[] = { L"FortNavArea_WoodenWall", L"FortNavArea_StoneWall", L"FortNavArea_WallCorner", L"FortNavArea_CheapObstacle", L"FortNavArea_Obstacle",
    L"FortNavArea_ClosedDoors", L"FortNavArea_DefaultSmashable", L"FortNavArea_PlayerBuiltSmashable", L"FortNavArea_PortalOrSmash", L"FortNavArea_SmashableJump", L"FortNavArea_HuskNull",
    L"FortNavArea_JumpDownSmashable_C", L"FortNavArea_JumpDownSmashable2_C", L"FortNavArea_JumpDownSmashable3_C" };

// NavFilter_Phoebe for the builds that don't have it (it comes with 8.30's bots). Core can't add a UClass, so the bots
// ask with the base class, which nothing else is known to ask with; its default object has Areas only while a bot's own
// request makes the navigation data's filter of them (UNavigationQueryFilter::GetQueryFilter, 7.40 0x2F2A510): the areas'
// own costs, which husks and creatures path with, stay.
struct FBotNavFilter
{
    // The bots' navmesh (UAthenaNavSystem::GetNavData), a new one each match.
    FWeakObjectPtr NavData;
    // The navigation data has the filter.
    bool bMade = false;
    bool bAreasLogged = false;
    // Dearer paths search further: the first TrialPaths paths found with the filter and as many without it, in turn, are
    // compared (a failed request counts on neither side), and the filter is dropped for the match where it costs more than twice the time.
    static constexpr int32_t TrialPaths = 100;
    bool bTrialDone = false;
    bool bDropped = false;
    int32_t TrialCount[2] = {};
    double TrialMs[2] = {};
    // The minute's path requests, for the log.
    float MinuteStart = 0.0f;
    int32_t MinuteCount = 0;
    int32_t MinuteFailed = 0;
    double MinuteMs = 0.0;
    double MinuteWorstMs = 0.0;

    EPathFollowingRequestResult::Type MoveToLocation(AAIController* AIController, ANavigationData* InNavData, const FVector& Dest, float AcceptanceRadius, float Now, bool bStraightThrough);

private:
    // Every loaded area to smash through: Epic's list and the strengths. The filter passes over one the navigation data
    // doesn't have.
    int32_t AddSmashableAreas(UNavigationQueryFilter* Filter);
    void NoteRequest(bool bFiltered, bool bInTrial, bool bFailed, double Ms, float Now);
};
static FBotNavFilter BotNavFilter;

int32_t FBotNavFilter::AddSmashableAreas(UNavigationQueryFilter* Filter)
{
    UClass* const AutomaticClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortNavAreaAutomatic");
    FString Smashable;
    FString Others;
    int32_t Count = 0;
    UClass* const NavAreaClass = UNavArea::StaticClass();
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* const AreaClass = *It;
        if (!NavAreaClass || !AreaClass->IsChildOf(NavAreaClass))
        {
            continue;
        }
        const FString Name = reinterpret_cast<UObject*>(AreaClass)->GetName();
        bool bSmashable = AutomaticClass && AreaClass->IsChildOf(AutomaticClass);
        for (const wchar_t* const Area : SmashableNavAreas)
        {
            bSmashable = bSmashable || Name == Area;
        }
        const UNavArea* const Area = static_cast<const UNavArea*>(AreaClass->GetDefaultObject());
        FString& List = bSmashable ? Smashable : Others;
        List += FString::Printf(L"%s%s (%.1f, entering %.0f)", List.IsEmpty() ? L"" : L", ", *Name, Area ? Area->DefaultCost : 0.0f, Area ? Area->FixedAreaEnteringCost : 0.0f);
        if (bSmashable)
        {
            Filter->AddTravelCostOverride(AreaClass, SmashableTravelCost);
            ++Count;
        }
    }
    if (!bAreasLogged)
    {
        bAreasLogged = true;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: paths on %s cost %.0f times the way through %d areas to smash: %s; the other areas: %s"), *GetNameSafe(NavData.Get()), SmashableTravelCost, Count,
            *Smashable, *Others);
    }
    return Count;
}

void FBotNavFilter::NoteRequest(bool bFiltered, bool bInTrial, bool bFailed, double Ms, float Now)
{
    if (bInTrial && !bFailed)
    {
        ++TrialCount[bFiltered];
        TrialMs[bFiltered] += Ms;
        if (TrialCount[0] >= TrialPaths && TrialCount[1] >= TrialPaths)
        {
            bTrialDone = true;
            const double Plain = TrialMs[0] / TrialCount[0];
            const double Filtered = TrialMs[1] / TrialCount[1];
            bDropped = Filtered > Plain * 2.0;
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: a path takes %.3f ms with the walls' cost and %.3f ms without: %s"), Filtered, Plain, bDropped ? L"the cost is dropped for this match" : L"it stays");
        }
    }
    if (MinuteCount == 0)
    {
        MinuteStart = Now;
    }
    ++MinuteCount;
    MinuteFailed += bFailed ? 1 : 0;
    MinuteMs += Ms;
    MinuteWorstMs = FMath::Max(MinuteWorstMs, Ms);
    if (Now - MinuteStart >= 60.0f)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %d path requests in the last %.0f s, %d failed, %.3f ms on average, %.2f ms the worst, walls' cost %s"), MinuteCount, Now - MinuteStart, MinuteFailed,
            MinuteMs / MinuteCount, MinuteWorstMs, !bMade || bDropped ? L"off" : bTrialDone ? L"on" : L"on trial");
        MinuteCount = 0;
        MinuteFailed = 0;
        MinuteMs = 0.0;
        MinuteWorstMs = 0.0;
    }
}

EPathFollowingRequestResult::Type FBotNavFilter::MoveToLocation(AAIController* AIController, ANavigationData* InNavData, const FVector& Dest, float AcceptanceRadius, float Now, bool bStraightThrough)
{
    if (InNavData && NavData.Get() != reinterpret_cast<UObject*>(InNavData))
    {
        *this = FBotNavFilter();
        NavData = FWeakObjectPtr(reinterpret_cast<UObject*>(InNavData));
        bDropped = !UNavigationQueryFilter::HasAreas();
        bTrialDone = bDropped;
        if (bDropped)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: no navigation filter on this build, a wall costs a path its area's own cost"));
        }
    }
    const bool bInTrial = InNavData && !bTrialDone && !bStraightThrough;
    const bool bFilter = InNavData && !bDropped && !bStraightThrough && (bTrialDone || TrialCount[1] <= TrialCount[0]);
    UNavigationQueryFilter* const Filter = bFilter && !bMade ? static_cast<UNavigationQueryFilter*>(UNavigationQueryFilter::StaticClass()->GetDefaultObject()) : nullptr;
    const int32_t OwnAreas = Filter ? Filter->Areas.Num() : 0;
    if (Filter && AddSmashableAreas(Filter) == 0)
    {
        bDropped = true;
        bTrialDone = true;
    }
    const double Started = FPlatformTime::Seconds();
    const EPathFollowingRequestResult::Type Result = AIController->MoveToLocation(Dest, AcceptanceRadius, false, true, false, false, true, bFilter && !bDropped ? UNavigationQueryFilter::StaticClass() : nullptr);
    const double Ms = (FPlatformTime::Seconds() - Started) * 1000.0;
    if (Filter)
    {
        while (Filter->Areas.Num() > OwnAreas)
        {
            Filter->Areas.RemoveAt(Filter->Areas.Num() - 1);
        }
        // Only a request that got as far as its path made the filter.
        bMade = !bDropped && Result == EPathFollowingRequestResult::RequestSuccessful;
    }
    // The first one makes the filter too, and an answer without a search isn't a path's time.
    if (!Filter && Result != EPathFollowingRequestResult::AlreadyAtGoal)
    {
        NoteRequest(bFilter, bInTrial, Result == EPathFollowingRequestResult::Failed, Ms, Now);
    }
    return Result;
}
#endif

bool FCoreAthenaBotController::RequestPath(const FVector& Destination, float Now, float AcceptanceRadius, FVector& SteerGoal)
{
#if WITH_SERVER_CODE
    AAIController* AIController = Controller.Get();
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UWorld* World = Manager->GetGameMode()->GetWorld();
    const FVector Location = LocationOf(Pawn);
    LastPathRequest = Now;
    const auto Steer = [&](const wchar_t* Reason, float Seconds)
    {
        if (bPathFollowing)
        {
            bPathFollowing = false;
            AIController->StopMovement();
        }
        SteerReason = Reason;
        PathFailedUntil = Now + Seconds;
        bHasSteerTarget = false;
        return false;
    };

    // The bot on the navmesh: within the navmesh's default query extent, which the path search projects its start with.
    // Just off it (pressed into the edge the navmesh keeps from walls, on a prop, by a hole), it goes straight back onto
    // its nearest point within Core's wider 600 x 600 x 400 and asks again from there. That and the goals' extents below
    // are the backport's own search radii (no Epic function makes these legs and recoveries).
    FVector OnNavMesh;
    if (!UAthenaNavSystem::ProjectPointToNavigation(World, Location, OnNavMesh))
    {
        if (UAthenaNavSystem::ProjectPointToNavigation(World, Location, OnNavMesh, FVector(600.0f, 600.0f, 400.0f)))
        {
            Steer(L"back to the navmesh", 0.5f);
            SteerGoal = OnNavMesh;
            SteerTarget = OnNavMesh;
            bHasSteerTarget = true;
            return false;
        }
        return Steer(L"off the navmesh", 1.0f);
    }

    // The path's end on the navmesh. A far goal: a leg 30 m along the way (inside the 40 m of tiles built around the
    // bot), projected onto the navmesh with the height between, else a shorter or a turned one. A path search across
    // hundreds of metres held the game thread for seconds. A near goal: its own point on the navmesh, near it.
    const bool bFar = Dist2D(Location, Destination) > LegGoalDistance;
    FVector Target;
    bool bHasTarget = false;
    if (bFar)
    {
        const FVector Way = Direction2D(Location, Destination);
        for (const float Length : { 3000.0f, 2000.0f, 1200.0f })
        {
            for (const float Angle : { 0.0f, 20.0f, -20.0f, 45.0f, -45.0f })
            {
                const FVector Turned = RotateYaw(Way, Angle);
                const FVector Point(Location.X + Turned.X * Length, Location.Y + Turned.Y * Length, Location.Z);
                if (UAthenaNavSystem::ProjectPointToNavigation(World, Point, Target, FVector(200.0f, 200.0f, 2000.0f)))
                {
                    bHasTarget = true;
                    break;
                }
            }
            if (bHasTarget)
            {
                break;
            }
        }
    }
    else
    {
        bHasTarget = UAthenaNavSystem::ProjectPointToNavigation(World, Destination, Target, FVector(300.0f, 300.0f, 400.0f))
            || UAthenaNavSystem::ProjectPointToNavigation(World, Destination, Target, FVector(800.0f, 800.0f, 1500.0f));
    }
    if (!bHasTarget)
    {
        ++PathFailures;
        return Steer(bFar ? L"no leg on the navmesh" : L"goal off the navmesh", 1.0f);
    }

    // In the storm the shortest way counts, walls to break included: the way round could cost it more health than the
    // wall does time.
    FVector ZoneCenter;
    float ZoneRadius = 0.0f;
    const bool bInStorm = Manager->GetCurrentSafeZone(ZoneCenter, ZoneRadius) && Dist2D(Location, ZoneCenter) > ZoneRadius;
    const EPathFollowingRequestResult::Type Result = BotNavFilter.MoveToLocation(AIController, UAthenaNavSystem::GetNavData(World), Target, bFar ? 150.0f : AcceptanceRadius, Now, bInStorm);
    ++PathRequests;
    if (Result == EPathFollowingRequestResult::Failed)
    {
        ++PathFailures;
        return Steer(L"no path", 1.0f);
    }
    if (Result == EPathFollowingRequestResult::AlreadyAtGoal)
    {
        // At the goal's point on the navmesh already: the last step straight in.
        return Steer(L"last step", 0.75f);
    }
    if (PathRequests == 1)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s follows its first path, to (%.0f, %.0f, %.0f) %.0f m away"), *BotName, Destination.X, Destination.Y, Destination.Z, Dist2D(Location, Destination) / 100.0f);
    }
    bPathFollowing = true;
    bOnLeg = bFar;
    PathGoal = Destination;
    PathTarget = Target;
    PathRequestLocation = Location;
    NextPathRequest = Now + (bFar ? 6.0f : 4.0f);
    SteerReason = L"";
    // The bot faces along its path itself (UpdateFacing follows the velocity), turning smoothly at corners.
    return true;
#else
    return false;
#endif
}

void FCoreAthenaBotController::OpenDoorInTheWay(const FVector& Direction, float Now)
{
#if WITH_SERVER_CODE
    // A player walks up to a closed door and presses interact (AFortPlayerController::ServerAttemptInteract on the door
    // component). The bot does the same through the wall's IFortInteractInterface::ServerOnAttemptInteract: the game's own
    // door code swings it away from the bot, turns its collision off and its nav link open, as for a player, and closes
    // it again only as the game does for players. A door is left open behind the bot, as players leave them.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || Now < NextDoorProbe || Direction.SizeSquared() < 0.01f || !ABuildingWall::HasDoor())
    {
        return;
    }
    NextDoorProbe = Now + 0.25f;
    const FVector Location = LocationOf(Pawn);
    // Waist height, a door's reach ahead (a player's interact reaches about 2.5 m).
    const FVector Start(Location.X, Location.Y, Location.Z);
    UObject* Hit = nullptr;
    if (!IsBlocked(Pawn, Start, Start + Direction * 220.0f, &Hit) || !Hit)
    {
        return;
    }
    ABuildingWall* Wall = Cast<ABuildingWall>(Hit);
    if (!Wall || !Wall->IsDoor() || Wall->bDoorOpen || (Wall == RefusedDoor && Now < RefusedDoorUntil))
    {
        return;
    }
    FaceTowards(LocationOf(reinterpret_cast<AActor*>(Wall)), Now, 0.3f);
    if (Wall->ServerOnAttemptInteract(reinterpret_cast<AFortPawn*>(Pawn)))
    {
        ++DoorsOpened;
        static int32_t LoggedDoors = 0;
        if (LoggedDoors++ < 12)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s opens %s (%s)"), *BotName, *NameOf(reinterpret_cast<UObject*>(Wall)), Wall->bDoorOpen ? L"open" : L"still closed");
        }
        return;
    }
    RefusedDoor = Wall;
    RefusedDoorUntil = Now + 5.0f;
    static int32_t LoggedRefusals = 0;
    if (LoggedRefusals++ < 12)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s can't open %s (the door's interaction refused it)"), *BotName, *NameOf(reinterpret_cast<UObject*>(Wall)));
    }
#endif
}

bool FCoreAthenaBotController::JumpLowObstacleAhead(const FVector& Direction, float Now)
{
#if WITH_SERVER_CODE
    // Best guess at Epic's: 21.40's navmesh marks low props with UFortNavArea_LowJump and its path following jumps them;
    // Core's invoker navmesh has no such areas, so the bot looks ahead along its path itself. Something above a step and
    // below the height its jump lifts its feet to, with no more than a step's rise just past it (a fence, not a flight of
    // stairs or a ledge the path climbs), within a quarter second of its run plus its radius: it jumps now, so that its
    // run carries it over (path following moves it by acceleration, which also steers it in the air).
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UCharacterMovementComponent* Movement = Pawn ? static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->CharacterMovement : nullptr;
    if (!Pawn || !Movement || Pawn->bIsDBNO || Movement->MovementMode != MoveWalking || Now < NextJumpTime || Direction.SizeSquared() < 0.01f)
    {
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    FCoreJumpReach Reach;
    if (!GetJumpReach(Pawn, Location, Reach))
    {
        return false;
    }
    const float Low = Reach.Feet + Reach.StepHeight + 5.0f;
    const float Clear = Reach.Feet + Reach.JumpHeight - 15.0f;
    if (Clear <= Low + 10.0f)
    {
        return false;
    }
    const FVector Velocity = Movement->Velocity;
    const float Speed = FMath::Sqrt(Velocity.X * Velocity.X + Velocity.Y * Velocity.Y);
    const float Reach2D = Reach.Radius + 30.0f + Speed * 0.25f;
    const FVector LowStart(Location.X, Location.Y, Low);
    FVector Hit;
    UObject* HitActor = nullptr;
    UObject* HitComponent = nullptr;
    if (!UKismetSystemLibrary::LineTraceSingle(Pawn, LowStart, LowStart + Direction * Reach2D, 0, false, true, Hit, HitActor, HitComponent) || (HitActor && Cast<APawn>(HitActor)))
    {
        return false;
    }
    const float HitDistance = Dist2D(LowStart, Hit);
    const FVector ClearStart(Location.X, Location.Y, Clear);
    if (IsBlocked(Pawn, ClearStart, ClearStart + Direction * (HitDistance + Reach.Radius * 2.0f + 30.0f)))
    {
        return false;
    }
    // The ground a radius past it: there, and no more than a step above the bot's feet.
    const FVector Past(Hit.X + Direction.X * (Reach.Radius + 30.0f), Hit.Y + Direction.Y * (Reach.Radius + 30.0f), 0.0f);
    FVector Ground;
    UObject* GroundActor = nullptr;
    UObject* GroundComponent = nullptr;
    if (!UKismetSystemLibrary::LineTraceSingle(Pawn, FVector(Past.X, Past.Y, Clear), FVector(Past.X, Past.Y, Reach.Feet - 200.0f), 0, false, true, Ground, GroundActor, GroundComponent)
        || Ground.Z > Reach.Feet + Reach.StepHeight)
    {
        return false;
    }
    NextJumpTime = Now + 1.2f;
    static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->Jump();
    ++Jumps;
    static int32_t Logged = 0;
    if (Logged++ < 12)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s jumps over %s on its path (%.0f cm high, it jumps %.0f cm)"), *BotName, HitActor ? *NameOf(HitActor) : L"something",
            Low - Reach.Feet, Reach.JumpHeight);
    }
    return true;
#else
    return false;
#endif
}

void FCoreAthenaBotController::SteerAroundObstacles(FVector& Direction, float Now)
{
#if WITH_SERVER_CODE
    // Without a path: traces ahead at knee height from the capsule's middle and both its sides. Something low (the
    // head-height traces are clear) is jumped; a wall or a rock turns the bot, for a moment, to the side that opens up
    // first, with the most room that way, keeping to the side it turned to last (no back and forth along a wall).
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || Direction.SizeSquared() < 0.01f)
    {
        return;
    }
    if (Now < AvoidUntil)
    {
        Direction = AvoidDirection;
        return;
    }
    if (Now < NextObstacleProbe)
    {
        return;
    }
    NextObstacleProbe = Now + 0.2f;
    UCharacterMovementComponent* Movement = static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->CharacterMovement;
    if (!Movement || Movement->MovementMode != MoveWalking)
    {
        return;
    }
    // Only when the bot is held up: a slope it walks up also blocks the knee trace.
    const FVector Velocity = Movement->Velocity;
    const float MaxSpeed = MaxSpeedOf(Movement);
    if (Velocity.Size() > FMath::Max(MaxSpeed, 300.0f) * 0.6f)
    {
        return;
    }
    const FVector Location = LocationOf(Pawn);
    const FVector Knee(Location.X, Location.Y, Location.Z - 30.0f);
    const FVector Head(Location.X, Location.Y, Location.Z + 70.0f);
    // The room ahead along Way: the shortest of the traces at knee height from the capsule's middle and its two sides
    // (36 uu), and at head height from its middle, up to Length.
    const auto Room = [&](const FVector& Way, float Length)
    {
        const FVector Side = RotateYaw(Way, 90.0f) * 36.0f;
        float Shortest = Length;
        for (const FVector& Start : { Knee, Knee + Side, Knee - Side, Head })
        {
            FVector Hit;
            UObject* HitActor = nullptr;
            UObject* HitComponent = nullptr;
            if (UKismetSystemLibrary::LineTraceSingle(Pawn, Start, Start + Way * Length, 0, false, true, Hit, HitActor, HitComponent) && !(HitActor && Cast<APawn>(HitActor)))
            {
                Shortest = FMath::Min(Shortest, Dist2D(Start, Hit));
            }
        }
        return Shortest;
    };
    UObject* Obstacle = nullptr;
    if (!IsBlocked(Pawn, Knee, Knee + Direction * 150.0f, &Obstacle))
    {
        return;
    }
    static int32_t LoggedObstacles = 0;
    if (Obstacle && LoggedObstacles++ < 12)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is held up by %s (%s)"), *BotName, *NameOf(Obstacle), *NameOf(Obstacle->GetClass()));
    }
    // A downed (DBNO) pawn crawls and can't jump, as a downed player can't (CoreV2 #233): it steers around instead.
    // A mountainside isn't jumped at: the bot turns along it (and, stuck, TryToUnstuck builds up it).
    if (!Pawn->bIsDBNO && !IsBlocked(Pawn, Head, Head + Direction * 150.0f) && !IsSteepSlopeAhead(Pawn, Location, Direction))
    {
        if (Now >= NextJumpTime)
        {
            NextJumpTime = Now + 1.2f;
            static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->Jump();
            ++Jumps;
        }
        return;
    }
    // Each side's first clear heading (3 m of room), the smaller turn winning; the same turn on both sides goes to the
    // one with more room, then the side it took last.
    constexpr float Clear = 300.0f;
    float BestAngle = 0.0f;
    float BestRoom = -1.0f;
    for (const float Turn : { 30.0f, 55.0f, 80.0f, 105.0f, 135.0f })
    {
        for (const float Side : { AvoidSide < 0.0f ? -1.0f : 1.0f, AvoidSide < 0.0f ? 1.0f : -1.0f })
        {
            const float Space = Room(RotateYaw(Direction, Turn * Side), 500.0f);
            if (Space >= Clear && Space > BestRoom + 50.0f)
            {
                BestAngle = Turn * Side;
                BestRoom = Space;
            }
        }
        if (BestRoom >= 0.0f)
        {
            break;
        }
    }
    if (BestRoom >= 0.0f)
    {
        AvoidSide = BestAngle > 0.0f ? 1.0f : -1.0f;
        AvoidDirection = RotateYaw(Direction, BestAngle);
        AvoidUntil = Now + 0.4f + 0.004f * FMath::Abs(BestAngle);
        Direction = AvoidDirection;
        return;
    }
    AvoidDirection = Direction * -1.0f;
    AvoidUntil = Now + 1.0f;
    Direction = AvoidDirection;
#endif
}

bool FCoreAthenaBotController::AvoidDrop(FVector& Direction, const FVector& SteerGoal, float Now)
{
#if WITH_SERVER_CODE
    // Core's own: 21.40's bots only walk the navmesh, which ends at such an edge. Without a path they ran off Neo Tilted's
    // and Snobby Shores' roofs to their goal below (10.40 logs: dead by the fall seconds after looting up there).
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UCharacterMovementComponent* Movement = Pawn ? static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->CharacterMovement : nullptr;
    if (!Movement || Movement->MovementMode != MoveWalking || State != ECoreAthenaBotState::Landed || Direction.SizeSquared() < 0.01f)
    {
        bHeldAtDrop = false;
        return false;
    }
    if (Now < NextDropProbe)
    {
        return bHeldAtDrop;
    }
    NextDropProbe = Now + 0.2f;
    bHeldAtDrop = false;
    const FVector Location = LocationOf(Pawn);
    FCoreJumpReach Reach;
    if (!GetJumpReach(Pawn, Location, Reach))
    {
        return false;
    }
    // As far as it gets until the next look and while it stops, and no further than its goal (loot by the edge).
    const FVector Velocity = Movement->Velocity;
    const float Speed = FMath::Sqrt(Velocity.X * Velocity.X + Velocity.Y * Velocity.Y);
    const float Ahead = FMath::Min(Reach.Radius + 60.0f + Speed * 0.4f, Dist2D(Location, SteerGoal));
    const FVector Knee(Location.X, Location.Y, Reach.Feet + Reach.StepHeight);
    const auto IsDrop = [Pawn, &Location, &Reach](const FVector& Way, float Distance)
    {
        return IsDropAhead(Pawn, Location, Reach, Way, Distance);
    };
    // Halfway too: the far point may lie past a gap.
    if (!IsDrop(Direction, Ahead) && !IsDrop(Direction, Ahead * 0.5f))
    {
        return false;
    }
    if (Now - LastDropTime > 10.0f)
    {
        DropsSince = Now;
    }
    LastDropTime = Now;
    // In the storm with no other way found, the fall is the better chance.
    FVector ZoneCenter;
    float ZoneRadius = 0.0f;
    if (Now - DropsSince > 20.0f && Manager->GetCurrentSafeZone(ZoneCenter, ZoneRadius) && Dist2D(Location, ZoneCenter) > ZoneRadius)
    {
        return false;
    }
    static int32_t Logged = 0;
    const bool bLog = Logged < 20;
    if (BreakDownFromRoof(Now, SteerGoal))
    {
        bHeldAtDrop = true;
        return true;
    }
    // Along the edge: the smaller turn first, on the side it turned to last.
    const float FirstSide = AvoidSide < 0.0f ? -1.0f : 1.0f;
    for (const float Turn : { 30.0f, 55.0f, 80.0f, 105.0f, 135.0f, 165.0f })
    {
        for (const float Side : { FirstSide, -FirstSide })
        {
            const FVector Way = RotateYaw(Direction, Turn * Side);
            if (IsBlocked(Pawn, Knee, Knee + Way * 150.0f) || IsDrop(Way, FMath::Max(Ahead, 200.0f)) || IsDrop(Way, FMath::Max(Ahead, 200.0f) * 0.5f))
            {
                continue;
            }
            AvoidSide = Side;
            AvoidDirection = Way;
            AvoidUntil = Now + 0.4f + 0.004f * Turn;
            Direction = Way;
            if (bLog)
            {
                ++Logged;
                UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s turns %.0f degrees at a drop at (%.0f, %.0f, %.0f)"), *BotName, Turn * Side, Location.X, Location.Y, Location.Z);
            }
            return false;
        }
    }
    // TryToUnstuck takes it from here: it sees the bot stand.
    bHeldAtDrop = true;
    if (bLog)
    {
        ++Logged;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s stands at a drop at (%.0f, %.0f, %.0f), no way along it"), *BotName, Location.X, Location.Y, Location.Z);
    }
    return true;
#else
    return false;
#endif
}

void FCoreAthenaBotController::SetMovementStyle(bool bSprint, float Now)
{
    // At most one change a second: a player doesn't flick sprint on and off. Aiming down sights walks (AFortPlayerPawn's
    // movement style update: Walking while bIsTargeting, before sprint), and the sights going up or down changes it at
    // once, as it does for a player (CoreV2 #373: the bots aimed down sights at full speed).
    AFortPlayerPawnAthena* Pawn = GetPawn();
    const uint8_t Style = bTargeting ? StyleWalking : bSprint ? StyleSprinting : StyleRunning;
    const bool bSightsChanged = (Style == StyleWalking) != (MovementStyle == StyleWalking);
    if (!Pawn || (MovementStyle == Style && static_cast<uint8_t>(Pawn->CurrentMovementStyle) == Style) || (MovementStyle != 0xFF && MovementStyle != Style && Now < NextMovementStyleChange && !bSightsChanged))
    {
        return;
    }
    NextMovementStyleChange = Now + 1.0f;
    MovementStyle = Style;
    reinterpret_cast<AFortPawn*>(Pawn)->SetCurrentMovementStyle(Style);
}

void FCoreAthenaBotController::FaceTowards(const FVector& Point, float Now, float Hold)
{
    FacePoint = Point;
    bHasFacePoint = true;
    FacePointUntil = Now + Hold;
}

void FCoreAthenaBotController::UpdateTrackingError(AFortPawn* Target, float Now, bool bNewTarget)
{
    // 11.50 0xFFFF80089A364320 (AFortAthenaAIBotController's tracking error update on its aiming digested skill set).
    const FCoreAthenaBotAimingSkills& Aiming = AIBotSkills.Aiming;
    TrackingPredictionError = (FMath::FRand() * 2.0f - 1.0f) * Aiming.MaxTrackingPredictionError;
    // Epic's "against AIs": a target pawn no player controls.
    const bool bPlayerTarget = Target && Cast<AFortPlayerPawnAthena>(Target) && !FCoreAthenaBotManager::IsBotPawn(reinterpret_cast<const UObject*>(Target));
    if (bNewTarget)
    {
        TrackingErrorMultiplier = Aiming.MaxTrackingOffsetErrorMultiplier * (bPlayerTarget ? 1.0f : Aiming.AdjustedTrackingOffsetErrorMultiplierAgainstAIs);
    }
    else
    {
        TrackingErrorMultiplier *= Aiming.TargetAcquisitionRate;
    }
    TrackingErrorMultiplier = FMath::Clamp(TrackingErrorMultiplier, Aiming.MaxTrackingOffsetErrorMultiplier * 0.05f, Aiming.MaxTrackingOffsetErrorMultiplier);

    // ETrackingOffsetModifierCurve (11.50 0xFFFF80089A3489F0): against a player, CombatStart while the combat-start window
    // lasts, then TargetLowHealthThreshold while their health is under the bracket's threshold; Default otherwise.
    int32_t Curve = 0;
    if (bPlayerTarget)
    {
        const float MaxHealth = Target->GetMaxHealth();
        if (CombatStartEndTime > Now)
        {
            Curve = 1;
        }
        else if (MaxHealth > 0.0f && Target->GetHealth() / MaxHealth < Aiming.TargetLowHealthThreshold)
        {
            Curve = 2;
        }
    }
    // GetTrackingOffsetModifierInternal (11.50 0xFFFF80089A5112F0): a bucket drawn by the curve's weights, a value within
    // its tenth, and the sign either way (GetTrackingOffsetModifier passes 0.5); evenly from -1 to 1 without weights.
    const int32_t (&Cumulative)[10] = Aiming.TrackingOffsetModifiers[Curve];
    const int32_t Total = Cumulative[9];
    float Modifier;
    if (Total <= 0)
    {
        Modifier = FMath::FRand() * 2.0f - 1.0f;
    }
    else
    {
        const int32_t Roll = FMath::Min(static_cast<int32_t>(FMath::FRand() * static_cast<float>(Total + 1)), Total);
        int32_t Bucket = 0;
        while (Bucket < 9 && (Cumulative[Bucket] <= 0 || Roll > Cumulative[Bucket]))
        {
            ++Bucket;
        }
        Modifier = FMath::FRand() * 0.1f + static_cast<float>(Bucket) * 0.1f;
        if (FMath::FRand() <= 0.5f)
        {
            Modifier = -Modifier;
        }
    }
    TrackingOffsetModifier = Modifier * TrackingErrorMultiplier;
    NextTrackingErrorUpdateTime = Now + Aiming.TrackingErrorUpdateInterval;
}

float FCoreAthenaBotController::FacingError() const
{
    if (!bHasFacePoint || !bHasFacingYaw)
    {
        return 180.0f;
    }
    const FVector Direction = Direction2D(LastKnownPosition, FacePoint);
    if (Direction.SizeSquared() < 0.01f)
    {
        return 0.0f;
    }
    float Delta = FMath::Atan2(Direction.Y, Direction.X) * (180.0f / 3.1415926535897932f) - FacingYaw;
    Delta = FMath::Fmod(Delta + 540.0f, 360.0f) - 180.0f;
    return FMath::Abs(Delta);
}

void FCoreAthenaBotController::UpdateFacing(float Now, float DeltaSeconds)
{
#if WITH_SERVER_CODE
    AFortPlayerPawnAthena* Pawn = GetPawn();
    AAIController* AIController = Controller.Get();
    if (!Pawn || !AIController)
    {
        return;
    }
    const FVector Location = LocationOf(Pawn);
    if (!bHasFacingYaw)
    {
        FacingYaw = static_cast<FRotator>(AIController->ControlRotation).Yaw;
        bHasFacingYaw = true;
    }
    // What it wants to look at: the point it was given (a target, a chest), else the way it moves, else its goal.
    UCharacterMovementComponent* Movement = static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->CharacterMovement;
    const FVector Velocity = Movement ? static_cast<FVector>(Movement->Velocity) : FVector();
    const float Speed2D = FMath::Sqrt(Velocity.X * Velocity.X + Velocity.Y * Velocity.Y);
    // A pawn that starts or stops moving is sent to clients at once: some bots stood in their idle pose while moving
    // until a hit or a jump sent them again.
    if ((Speed2D > 50.0f) != bWasMoving)
    {
        bWasMoving = Speed2D > 50.0f;
        Pawn->ForceNetUpdate();
    }
    // A shot it heard comes before where it goes or what it loots, not before an enemy in sight or work with its hands.
    const bool bLookAtHeardSound = Now >= HeardSoundLookatStartTime && Now < HeardSoundLookatEndTime && !HasTargetInSight() && !Pawn->bIsDBNO && !HealingItem && !IsReviving() && !HarvestTarget.Get()
        && BuildQueue.Descriptors.Num() == 0;
    FVector Desired;
    if (bLookAtHeardSound)
    {
        Desired = Direction2D(Location, HeardSoundLookatLocation);
    }
    else if (bHasFacePoint && Now < FacePointUntil)
    {
        Desired = Direction2D(Location, FacePoint);
    }
    else if (Speed2D > 150.0f)
    {
        Desired = FVector(Velocity.X / Speed2D, Velocity.Y / Speed2D, 0.0f);
    }
    else if (bHasMoveGoal)
    {
        Desired = Direction2D(Location, MoveGoal);
    }
    else if (bHasFacePoint)
    {
        Desired = Direction2D(Location, FacePoint);
    }
    if (Desired.SizeSquared() > 0.01f)
    {
        // A player's turn: quick onto a target (540 degrees a second), easier while moving about (300).
        const float TurnRate = bLookAtHeardSound || Now - LastTargetInSightTime < 1.0f ? 540.0f : 300.0f;
        float Delta = FMath::Atan2(Desired.Y, Desired.X) * (180.0f / 3.1415926535897932f) - FacingYaw;
        Delta = FMath::Fmod(Delta + 540.0f, 360.0f) - 180.0f;
        const float MaxStep = TurnRate * FMath::Clamp(DeltaSeconds, 0.0f, 0.1f);
        FacingYaw += FMath::Clamp(Delta, -MaxStep, MaxStep);
        FacingYaw = FMath::Fmod(FacingYaw + 540.0f, 360.0f) - 180.0f;
    }
    const float Radians = FacingYaw * (3.1415926535897932f / 180.0f);
    const float Z = bLookAtHeardSound ? Location.Z + 60.0f : bHasFacePoint && Now < FacePointUntil ? FacePoint.Z : Location.Z + 60.0f;
    AIController->SetFocalPoint(FVector(Location.X + FMath::Cos(Radians) * 1000.0f, Location.Y + FMath::Sin(Radians) * 1000.0f, Z));
#endif
}

void FCoreAthenaBotController::LogMovementDiagnostics()
{
    // What the bot's movement reads its speed from (the speeds of its movement set for its style), once after landing.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UCharacterMovementComponent* Movement = Pawn ? static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->CharacterMovement : nullptr;
    if (!Movement)
    {
        return;
    }
    UFortMovementSet* Set = Pawn->MovementSet;
    const FVector Velocity = Movement->Velocity;
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's movement: speed %.0f, max %.0f, mode %d, style %d, movement set %s (walk %.0f, run %.0f, sprint %.0f), max walk %.0f, %s"),
        *BotName, Velocity.Size(), MaxSpeedOf(Movement), static_cast<int32_t>(Movement->MovementMode), static_cast<int32_t>(Pawn->CurrentMovementStyle), *NameOf(reinterpret_cast<UObject*>(Set)),
        Set ? static_cast<float>(Set->WalkSpeed.CurrentValue) : -1.0f, Set ? static_cast<float>(Set->RunSpeed.CurrentValue) : -1.0f, Set ? static_cast<float>(Set->SprintSpeed.CurrentValue) : -1.0f,
        static_cast<float>(Movement->MaxWalkSpeed), bPathFollowing ? L"on a path" : L"steering");
}

bool FCoreAthenaBotController::IsUnreachable(const void* Object) const
{
    return Object && Unreachable.Contains(Object);
}

void FCoreAthenaBotController::MarkUnreachable(const void* Object)
{
    if (Object && !IsUnreachable(Object))
    {
        Unreachable.Add(Object);
    }
}

bool FCoreAthenaBotController::IsTakenByTeammate(const void* Object) const
{
    if (!Object)
    {
        return false;
    }
    for (const FCoreAthenaBotController* Teammate : Manager->TeammatesOf(this))
    {
        if (Teammate->GetState() == ECoreAthenaBotState::Landed && (Teammate->GetLootTarget() == Object || Teammate->GetContainerTarget() == Object))
        {
            return true;
        }
    }
    return false;
}

bool FCoreAthenaBotController::GetSquadLeash(FVector& OutAround, float& OutRadius) const
{
    // 🟡 40 m: a house or two from its player, so it still reaches them in a few seconds (it regroups past 25 m).
    const FVector Location = LastKnownPosition;
    float Nearest = 1e9f;
    for (AFortPlayerPawnAthena* Player : Manager->PlayerTeammatesOf(this))
    {
        if (!Player->bIsDBNO && !Player->bIsSkydiving && !Player->bIsParachuteOpen && Dist2D(LocationOf(Player), Location) < Nearest)
        {
            Nearest = Dist2D(LocationOf(Player), Location);
            OutAround = LocationOf(Player);
        }
    }
    OutRadius = 4000.0f;
    return Nearest < 1e9f;
}

// The actor's own gameplay tags when it has IGameplayTagAssetInterface (ServerAttemptInteract's
// Cast<IGameplayTagAssetInterface>): its reflected GetOwnedGameplayTags, which UFunction::Invoke calls on the actor's
// interface. A building actor's are its StaticGameplayTags.
static bool GetOwnedGameplayTags(UObject* Actor, FGameplayTagContainer& OutTags)
{
    static UClass* Interface = FindObject<UClass>(nullptr, L"/Script/GameplayTags.GameplayTagAssetInterface");
    static UFunction* Function = FindObject<UFunction>(nullptr, L"/Script/GameplayTags.GameplayTagAssetInterface:GetOwnedGameplayTags");
    Reflection::FParams Params(Function, true);
    if (!Actor || !Interface || !Function || !UKismetSystemLibrary::DoesImplementInterface(Actor, Interface) || !Params.Call(Actor))
    {
        return false;
    }
    OutTags = Params.Take<FGameplayTagContainer>(L"TagContainer");
    return true;
}

bool FCoreAthenaBotController::SearchContainer(float Now, float MaxDistance)
{
#if WITH_SERVER_CODE
    // Ammo boxes are worth it while the bot wants ammo for its guns; chests while it wants anything, a better gun too
    // (a free slot, or one below epic: the community list, bots look for better loot).
    AFortPlayerPawnAthena* Pawn = GetPawn();
    bool bWantsAmmo = false;
    bool bWantsBetter = WeaponList.Num() < MaxWeapons;
    for (const FCoreAthenaBotWeapon& Weapon : WeaponList)
    {
        const int32_t* Found = Ammo.Find(Weapon.AmmoDefinition);
        bWantsAmmo = bWantsAmmo || !Found || *Found < 60;
        bWantsBetter = bWantsBetter || Weapon.Rarity < EpicRarity;
    }
    const bool bWantsChest = bWantsAmmo || bWantsBetter || Consumables.Num() == 0;
    ABuildingContainer* Target = ContainerTarget.Get();
    if (Target && (Target->IsPendingKill() || Target->bDestroyed || Target->IsAlreadySearched(reinterpret_cast<AFortPawn*>(Pawn))))
    {
        Manager->OnContainerSearched(Target);
        Target = nullptr;
        ContainerTarget = nullptr;
        SearchUntil = 0.0f;
        NextContainerSearch = 0.0f;
    }
    if (!Pawn || (!bWantsChest && !Target))
    {
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    // As a pickup (Loot): not one the storm gets to first.
    if (Target && SearchUntil <= 0.0f && !IsOkToReachLocation(LocationOf(Target), Now))
    {
        Target = nullptr;
        ContainerTarget = nullptr;
    }
    // One the bot only noted (it isn't its goal) gives way to the nearest when it looks again.
    if (Target && Goal != ECoreAthenaBotGoal::Search && SearchUntil <= 0.0f && Now >= NextContainerSearch)
    {
        Target = nullptr;
    }
    if (!Target && Now >= NextContainerSearch)
    {
        NextContainerSearch = Now + 2.0f;
        float Best = 5000.0f;
        SafeLocationCheckInputData SafeLocation;
        PrepareSafeLocationBatchCheck(SafeLocation, Now);
        FVector LeashAround;
        float LeashRadius = 0.0f;
        const bool bLeashed = GetSquadLeash(LeashAround, LeashRadius);
        for (const FCoreAthenaBotContainer& Entry : Manager->GetContainers())
        {
            ABuildingContainer* Container = Entry.Container.Get();
            const float Distance = Dist2D(Entry.Location, Location) * (Entry.bChest ? 0.8f : 1.0f);
            if (Container && (Entry.bChest || bWantsAmmo) && !IsUnreachable(Container) && !Manager->IsBehindBarrier(Location, Entry.Location) && Distance < Best && FMath::Abs(Entry.Location.Z - Location.Z) < 800.0f
                && !IsTakenByTeammate(Container) && (!bLeashed || Dist2D(Entry.Location, LeashAround) <= LeashRadius)
                && EstimateIfSafeToReachLocationBatch(SafeLocation, Entry.Location))
            {
                Best = Distance;
                Target = Container;
            }
        }
        if (Target != ContainerTarget.Get())
        {
            ContainerTargetTime = Now;
            LastContainerPursuit = Now;
        }
        ContainerTarget = Target;
    }
    if (!Target)
    {
        return false;
    }
    // Farther than this call looks: kept for the goal's call.
    if (Dist2D(LocationOf(Target), Location) > MaxDistance && SearchUntil <= 0.0f)
    {
        return false;
    }
    // The time spent going for it counts (not the time the bot spent on something else meanwhile).
    ContainerTargetTime += Now - LastContainerPursuit > 0.5f ? Now - LastContainerPursuit : 0.0f;
    LastContainerPursuit = Now;
    if (Now - ContainerTargetTime > 25.0f && SearchUntil <= 0.0f)
    {
        MarkUnreachable(Target);
        ContainerTarget = nullptr;
        NextContainerSearch = 0.0f;
        return false;
    }
    const FVector ContainerLocation = LocationOf(Target);
    if (Dist2D(ContainerLocation, Location) < 190.0f && FMath::Abs(ContainerLocation.Z - Location.Z) < 250.0f)
    {
        // A player holds the interact for the search's time, the container's GetSearchTime (its SearchSpeed row). 1.5 s
        // where the build has no SearchSpeed or the row isn't found (Core's 🟡, kept so a bot never searches at once).
        StopMoving();
        if (SearchUntil <= 0.0f)
        {
            const float SearchTime = Target->GetSearchTime();
            SearchUntil = Now + (SearchTime > 0.0f ? SearchTime : 1.5f);
            FaceTowards(ContainerLocation, Now, 1.5f);
            return true;
        }
        if (Now < SearchUntil)
        {
            return true;
        }
        SearchUntil = 0.0f;
        const bool bLoot = TimedStep(*this, L"search", Target, [&] { return Target->ServerOnAttemptInteract(reinterpret_cast<AFortPawn*>(Pawn)); });
        ++ContainersSearched;
        // Searching a building isn't being stuck in it (TryToUnstuck).
        StuckSeconds = 0.0f;
        UnstuckAttempts = 0;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s searches %s%s"), *BotName, *NameOf(reinterpret_cast<UObject*>(Target)), bLoot ? L"" : L" (nothing came out)");
        // A successful search scores as a player's does (CoreV2 #387): AFortPlayerController::
        // ServerAttemptInteract_Implementation (5.30 0x11C63C0) hands the receiving actor's own tags to its player
        // state's scoring once the interaction succeeds, which Score Royale counts as a chest or an ammo box.
        AFortPlayerStateAthena* PlayerState = bLoot ? GetPlayerState() : nullptr;
        FGameplayTagContainer ContainerTags;
        if (PlayerState && PlayerState->IsScoringMatch() && GetOwnedGameplayTags(reinterpret_cast<UObject*>(Target), ContainerTags))
        {
            PlayerState->HandleScoringEvent(ContainerTags);
        }
        Manager->OnContainerSearched(Target);
        ContainerTarget = nullptr;
        LootTarget = nullptr;
        NextLootSearch = 0.0f;
        return true;
    }
    SearchUntil = 0.0f;
    if (Dist2D(ContainerLocation, Location) < 120.0f)
    {
        // On the roof (or floor) over it: the bot breaks through to it (CoreV2 #275).
        if (BreakDownFromRoof(Now, ContainerLocation))
        {
            ContainerTargetTime = Now;
            return true;
        }
        MarkUnreachable(Target);
        ContainerTarget = nullptr;
        NextContainerSearch = 0.0f;
        return false;
    }
    MoveTowards(ContainerLocation, Now, 100.0f);
    return true;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::HasMatchingGameplayTag(AFortPawn* Pawn, const FName& TagName)
{
#if WITH_SERVER_CODE
    static UClass* const TagInterface = FindObject<UClass>(nullptr, L"/Script/GameplayTags.GameplayTagAssetInterface");
    static UFunction* const Function = FindObject<UFunction>(nullptr, L"/Script/GameplayTags.GameplayTagAssetInterface:HasMatchingGameplayTag");
    if (!Pawn || TagName.IsNone() || !TagInterface || !Function || !UKismetSystemLibrary::DoesImplementInterface(reinterpret_cast<UObject*>(Pawn), TagInterface))
    {
        return false;
    }
    Reflection::FParams Params(Function, true);
    return Params.Set(L"TagToCheck", FGameplayTag{ TagName }) && Params.Call(reinterpret_cast<UObject*>(Pawn)) && Params.Take<bool>(L"ReturnValue");
#else
    return false;
#endif
}

bool FCoreAthenaBotController::HuntJewelCarrier(float Now)
{
#if WITH_SERVER_CODE
    // Core's (Epic's bots never played The Getaway). The carrier is on everyone's map, so a bot knows where it is. Four
    // bots at most for one; once it is in sight, RangeAttack fights it.
    constexpr float MaxDistance = 15000.0f;
    constexpr int32_t MaxBots = 4;
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || Manager->GetJewelCarriers().Num() == 0 || !HasUsableWeapon() || Manager->PlayerTeammatesOf(this).Num() > 0)
    {
        JewelCarrierTarget = nullptr;
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    const auto CanHunt = [&](AFortPawn* Carrier, float Range)
    {
        return Carrier && !Carrier->bIsDying && !Carrier->IsPendingKill() && Manager->TeamOfPawn(Carrier) != Team && Dist2D(LocationOf(Carrier), Location) < Range && IsOkToReachLocation(LocationOf(Carrier), Now);
    };
    AFortPawn* Target = JewelCarrierTarget.Get();
    if (Target && (!Manager->GetJewelCarriers().Contains(JewelCarrierTarget) || !CanHunt(Target, MaxDistance * 1.5f)))
    {
        Target = nullptr;
        JewelCarrierTarget = nullptr;
    }
    if (!Target && Now >= NextJewelCarrierSearch)
    {
        NextJewelCarrierSearch = Now + 3.0f;
        float Best = MaxDistance;
        for (const TWeakObjectPtr<AFortPawn>& Weak : Manager->GetJewelCarriers())
        {
            AFortPawn* Carrier = Weak.Get();
            if (CanHunt(Carrier, Best) && Manager->CountBotsAfterCarrier(Carrier) < MaxBots)
            {
                Best = Dist2D(LocationOf(Carrier), Location);
                Target = Carrier;
            }
        }
        if (Target)
        {
            JewelCarrierTarget = Target;
            HuntReachedTime = -1.0f;
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s goes after the jewel carrier %s %.0f m away"), *BotName, *NameOf(Target), Best / 100.0f);
        }
    }
    if (!Target)
    {
        return false;
    }
    if (!MoveToHuntedEnemy(Target, Now))
    {
        JewelCarrierTarget = nullptr;
        NextJewelCarrierSearch = Now + 20.0f;
        return false;
    }
    return true;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::HoldCapturePoint(float Now)
{
#if WITH_SERVER_CODE
    // Core's (Epic's bots never played Disco Domination). Standing on the floor is what captures it, for a bot as for a
    // player. A team sends eight bots at most to one, so the rest go to the others or play on.
    constexpr float MaxDistance = 30000.0f;
    constexpr float FloorRadius = 350.0f;
    constexpr int32_t MaxTeamBots = 8;
    AFortPlayerPawnAthena* Pawn = GetPawn();
    AFortPlayerStateAthena* PlayerState = GetPlayerState();
    if (!Pawn || !PlayerState || Manager->GetCapturePoints().Num() == 0 || !HasUsableWeapon())
    {
        CapturePointTarget = nullptr;
        return false;
    }
    // A fight on the floor goes on there; it goes back to it afterwards.
    if (IsInCombat(Now))
    {
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    FVector LeashAround;
    float LeashRadius = 0.0f;
    const bool bLeashed = GetSquadLeash(LeashAround, LeashRadius);
    const auto CanGoTo = [&](const FCoreAthenaBotCapturePoint& Entry)
    {
        return Entry.CapturePoint.Get() && !IsUnreachable(Entry.CapturePoint.Get()) && (!bLeashed || Dist2D(Entry.Location, LeashAround) <= LeashRadius) && IsOkToReachLocation(Entry.Location, Now);
    };
    const AAthenaCapturePoint* const Current = CapturePointTarget.Get();
    const FCoreAthenaBotCapturePoint* Target = Current ? Manager->GetCapturePoints().FindByPredicate([Current](const FCoreAthenaBotCapturePoint& Entry) { return Entry.CapturePoint.Get() == Current; }) : nullptr;
    if (!Target || !CanGoTo(*Target))
    {
        Target = nullptr;
        CapturePointTarget = nullptr;
    }
    if (!Target && Now >= NextCapturePointSearch)
    {
        NextCapturePointSearch = Now + 3.0f;
        float Best = MaxDistance;
        for (const FCoreAthenaBotCapturePoint& Entry : Manager->GetCapturePoints())
        {
            const float Distance = Dist2D(Entry.Location, Location);
            if (Distance < Best && CanGoTo(Entry) && Manager->CountBotsAtCapturePoint(Entry.CapturePoint.Get(), static_cast<uint8_t>(PlayerState->TeamIndex)) < MaxTeamBots)
            {
                Best = Distance;
                Target = &Entry;
            }
        }
        if (Target)
        {
            CapturePointTarget = Target->CapturePoint;
            CapturePointTargetTime = Now;
            LastCapturePointPursuit = Now;
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s goes for the dance floor %s %.0f m away"), *BotName, *NameOf(reinterpret_cast<UObject*>(CapturePointTarget.Get())), Best / 100.0f);
        }
    }
    if (!Target)
    {
        return false;
    }
    // Only the time spent going for it counts, not a fight, a heal or a respawn on the way (as SearchContainer's).
    CapturePointTargetTime += Now - LastCapturePointPursuit > 0.5f ? Now - LastCapturePointPursuit : 0.0f;
    LastCapturePointPursuit = Now;
    if (Dist2D(Target->Location, Location) > FloorRadius || FMath::Abs(Target->Location.Z - Location.Z) > 500.0f)
    {
        // Not reached in 90 s: given up.
        if (Now - CapturePointTargetTime > 90.0f)
        {
            MarkUnreachable(CapturePointTarget.Get());
            CapturePointTarget = nullptr;
            return false;
        }
        // Each to its own place on it.
        const float Angle = static_cast<float>(BotIndex) * 2.4f;
        MoveTowards(FVector(Target->Location.X + FMath::Cos(Angle) * FloorRadius * 0.5f, Target->Location.Y + FMath::Sin(Angle) * FloorRadius * 0.5f, Target->Location.Z), Now, 100.0f);
        return true;
    }
    CapturePointTargetTime = Now;
    StopMoving();
    if (Now >= NextCapturePointDance)
    {
        const bool bFirst = NextCapturePointDance <= 0.0f;
        NextCapturePointDance = Now + RandomRange(12.0f, 30.0f);
        if (!bFirst)
        {
            PlayEmote(Now, 4.0f);
        }
    }
    return true;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::FightForMascot(float Now)
{
#if WITH_SERVER_CODE
    // Core's (Epic's bots never played Food Fight). The mascot takes a bot's damage: its OnDamageServer (7.40 0x10BD2D0)
    // refuses its own team's only from a player controller, so a bot never shoots at its own.
    constexpr float MaxDistance = 25000.0f;
    constexpr float FireDistance = 3500.0f;
    constexpr float GuardDistance = 2500.0f;
    const int32_t Role = BotIndex % 5;
    AFortPlayerPawnAthena* Pawn = GetPawn();
    AFortPlayerStateAthena* PlayerState = GetPlayerState();
    if (!Pawn || !PlayerState || Role > 2 || Manager->GetMascots().Num() == 0 || !HasUsableWeapon() || IsInCombat(Now))
    {
        return false;
    }
    const bool bAttacks = Role < 2;
    const uint8_t OwnTeam = static_cast<uint8_t>(PlayerState->TeamIndex);
    const FCoreAthenaBotMascot* Entry = Manager->GetMascots().FindByPredicate([bAttacks, OwnTeam](const FCoreAthenaBotMascot& Other) { return (Other.TeamNum != OwnTeam) == bAttacks; });
    AAthenaBarrierObjective* Mascot = Entry ? Entry->Mascot.Get() : nullptr;
    const FVector Location = LocationOf(Pawn);
    FVector LeashAround;
    float LeashRadius = 0.0f;
    if (!Mascot || Mascot->IsPendingKill() || IsUnreachable(Mascot) || Dist2D(Entry->Location, Location) > MaxDistance || !IsOkToReachLocation(Entry->Location, Now)
        || (GetSquadLeash(LeashAround, LeashRadius) && Dist2D(Entry->Location, LeashAround) > LeashRadius))
    {
        return false;
    }
    // A gun with more than its last magazine, which is for whoever turns up (a launcher's rockets are the fire ability's
    // own): the one in hand if it is one.
    const auto CanSpend = [this](const FCoreAthenaBotWeapon& Weapon) { return Weapon.Type != ECoreAthenaBotWeaponType::Launcher && HasReserveFor(Weapon); };
    const int32_t WeaponIndex = !bPickaxeEquipped && WeaponList.IsValidIndex(EquippedIndex) && CanSpend(WeaponList[EquippedIndex]) ? EquippedIndex : WeaponList.IndexOfByPredicate(CanSpend);
    if (bAttacks && WeaponIndex < 0)
    {
        return false;
    }
    const float Distance = (Entry->Location - Location).Size();
    if (!bAttacks)
    {
        // Close by, it loots and builds as anywhere, and fights who comes for the mascot (RangeAttack).
        if (Distance < GuardDistance)
        {
            return false;
        }
        MoveTowards(Entry->Location, Now, GuardDistance * 0.6f);
        return true;
    }
    const FVector Eye(Location.X, Location.Y, Location.Z + 60.0f);
    UObject* Blocker = nullptr;
    FVector BlockedAt = Entry->Location;
    const bool bClear = Distance < FireDistance && HasClearShot(Pawn, Eye, Entry->Location, Mascot, &Blocker, &BlockedAt);
    // The fort around it is shot down as a player does.
    ABuildingSMActor* Building = !bClear && Distance < FireDistance && Blocker ? Cast<ABuildingSMActor>(Blocker) : nullptr;
    if (Building && (!ABuildingActor::HasPlayerPlaced() || !Building->bPlayerPlaced || Building->bDestroyed || static_cast<uint8_t>(Building->Team) == OwnTeam))
    {
        Building = nullptr;
    }
    if (!bClear && !Building)
    {
        // Under it with no line to it: left alone.
        if (Dist2D(Entry->Location, Location) < 600.0f)
        {
            MarkUnreachable(Mascot);
            return false;
        }
        MoveTowards(Entry->Location, Now, 300.0f);
        return true;
    }
    if (bPickaxeEquipped || WeaponIndex != EquippedIndex)
    {
        LastMascotShotTime = Now;
        EquipWeapon(WeaponIndex);
        return true;
    }
    FCoreAthenaBotWeapon* const Held = &WeaponList[WeaponIndex];
    AFortWeapon* const Weapon = EquippedWeapon.Get();
    if (!Weapon)
    {
        return false;
    }
    StopMoving();
    FaceTowards(bClear ? Entry->Location : BlockedAt, Now, 1.0f);
    if (ReloadUntil > 0.0f || Now < EquipReadyTime || Now < Held->ReadyTime || Now < NextShotTime || Weapon->AmmoCount <= 0 || FacingError() > 20.0f)
    {
        return true;
    }
    const float WeaponInterval = Held->FiringRate > 0.0f ? 1.0f / Held->FiringRate : 0.5f;
    Held->ReadyTime = Now + WeaponInterval;
    NextShotTime = Now + FMath::Max(WeaponInterval, 0.3f);
    LastMascotShotTime = Now;
    Weapon->AmmoCount = Weapon->AmmoCount - 1;
    PlayFireMontage();
    UObject* const Victim = bClear ? reinterpret_cast<UObject*>(Mascot) : reinterpret_cast<UObject*>(Building);
    if (!PlayBatchedDamageCues(Weapon, Eye, BlockedAt, Victim, true))
    {
        PlayWeaponFireCue(Weapon, BlockedAt);
        PlayWeaponImpactCue(Weapon, Eye, BlockedAt, Victim);
    }
    if (!bClear)
    {
        float BuildingDamage = 0.0f;
        DamageBuilding(Building, Weapon, BuildingDamage);
        return true;
    }
    const float Before = Mascot->GetHealth();
    ApplyWeaponDamageEffect(Victim, Weapon, false, &Eye);
    const float After = Mascot->GetHealth();
    static int32_t Logged = 0;
    if (Logged++ < 6)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s shoots at the other team's %s %.0f m away: health %.0f -> %.0f"), *BotName, *NameOf(reinterpret_cast<UObject*>(Mascot)), Distance / 100.0f, Before, After);
    }
    MascotMisses = After < Before ? 0 : MascotMisses + 1;
    if (MascotMisses >= 10)
    {
        MarkUnreachable(Mascot);
    }
    return true;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::SearchSupplyDrop(float Now)
{
#if WITH_SERVER_CODE
    // Core's. Phoebe loots supply drops only from 11.00 (UFortServerBotManagerAthena::UpdateSupplyDropStatus puts the
    // landed ones in its loot octree). Two bots at most for one, or half the lobby would run for it.
    constexpr float MaxDistance = 8000.0f;
    constexpr int32_t MaxBots = 2;
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || Manager->GetSupplyDrops().Num() == 0 || IsInCombat(Now))
    {
        SupplyDropTarget = nullptr;
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    const auto FindEntry = [this](const AFortAthenaSupplyDrop* SupplyDrop)
    {
        return Manager->GetSupplyDrops().FindByPredicate([SupplyDrop](const FCoreAthenaBotSupplyDrop& Entry) { return Entry.SupplyDrop.Get() == SupplyDrop; });
    };
    // One a player stands at is theirs.
    const auto IsPlayerAt = [this](const FVector& DropLocation)
    {
        return Algo::AnyOf(Manager->GetEnemyPawns(), [&](const TWeakObjectPtr<AFortPawn>& Weak)
        {
            AFortPawn* Other = Weak.Get();
            return Other && !Other->bIsDying && !Other->bIsDBNO && (LocationOf(Other) - DropLocation).Size() < 1000.0f && !Manager->FindBot(reinterpret_cast<UObject*>(Other));
        });
    };
    AFortAthenaSupplyDrop* Target = SupplyDropTarget.Get();
    if (Target && (IsPlayerAt(LocationOf(Target)) || !FindEntry(Target) || Target->IsPendingKill() || Target->IsOpened() || IsUnreachable(Target) || !IsOkToReachLocation(LocationOf(Target), Now)))
    {
        Target = nullptr;
        SupplyDropTarget = nullptr;
    }
    if (!Target && Now >= NextSupplyDropSearch)
    {
        NextSupplyDropSearch = Now + 3.0f;
        FVector LeashAround;
        float LeashRadius = 0.0f;
        const bool bLeashed = GetSquadLeash(LeashAround, LeashRadius);
        float Best = MaxDistance;
        for (const FCoreAthenaBotSupplyDrop& Entry : Manager->GetSupplyDrops())
        {
            AFortAthenaSupplyDrop* SupplyDrop = Entry.SupplyDrop.Get();
            const float Distance = Dist2D(Entry.Location, Location);
            if (SupplyDrop && Entry.bLanded && Distance < Best && FMath::Abs(Entry.Location.Z - Location.Z) < 2000.0f && !IsUnreachable(SupplyDrop) && !Manager->IsBehindBarrier(Location, Entry.Location)
                && (!bLeashed || Dist2D(Entry.Location, LeashAround) <= LeashRadius) && Manager->CountBotsGoingFor(SupplyDrop) < MaxBots && !IsPlayerAt(Entry.Location) && IsOkToReachLocation(Entry.Location, Now))
            {
                Best = Distance;
                Target = SupplyDrop;
            }
        }
        if (Target)
        {
            SupplyDropTarget = Target;
            SupplyDropTargetTime = Now;
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s goes for %s %.0f m away"), *BotName, *NameOf(reinterpret_cast<UObject*>(Target)), Best / 100.0f);
        }
    }
    if (!Target)
    {
        return false;
    }
    const FVector DropLocation = LocationOf(Target);
    if (Dist2D(DropLocation, Location) > 220.0f || FMath::Abs(DropLocation.Z - Location.Z) > 300.0f)
    {
        // Under or over it, as near as MoveTowards goes: a bot on the roof over it breaks through, any other looks elsewhere.
        const FCoreAthenaBotSupplyDrop* const Entry = FindEntry(Target);
        if (Entry && Entry->bLanded && Dist2D(DropLocation, Location) <= 150.0f)
        {
            if (BreakDownFromRoof(Now, DropLocation))
            {
                SupplyDropTargetTime = Now;
                return true;
            }
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s can't get to %s, %.0f m %s it"), *BotName, *NameOf(reinterpret_cast<UObject*>(Target)), FMath::Abs(DropLocation.Z - Location.Z) / 100.0f,
                DropLocation.Z > Location.Z ? L"above" : L"below");
            MarkUnreachable(Target);
            SupplyDropTarget = nullptr;
            return false;
        }
        // Not reached in 60 s (on a roof, across water): given up.
        if (Now - SupplyDropTargetTime > 60.0f)
        {
            MarkUnreachable(Target);
            SupplyDropTarget = nullptr;
            return false;
        }
        MoveTowards(DropLocation, Now, 150.0f);
        return true;
    }
    // Held as a player holds it; one broken off starts again.
    if (Now - LastSupplyDropInteractionTime > 0.5f)
    {
        const float SearchTime = Target->GetSearchTime();
        SupplyDropSearchUntil = Now + (SearchTime > 0.0f ? SearchTime : 5.0f);
    }
    LastSupplyDropInteractionTime = Now;
    StopMoving();
    FaceTowards(DropLocation, Now, 1.0f);
    if (Now < SupplyDropSearchUntil)
    {
        return true;
    }
    const bool bTaken = TimedStep(*this, L"open", Target, [&] { return Target->ServerOnAttemptInteract(reinterpret_cast<AFortPawn*>(Pawn), true, nullptr, &DropLocation); });
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s opens %s%s"), *BotName, *NameOf(reinterpret_cast<UObject*>(Target)), bTaken ? L"" : L" (it refused the interaction)");
    MarkUnreachable(Target);
    SupplyDropTarget = nullptr;
    if (bTaken)
    {
        Manager->OnSupplyDropOpened(Target);
        NextLootSearch = 0.0f;
    }
    return true;
#else
    return false;
#endif
}

UFortWeaponItemDefinition* FCoreAthenaBotController::GetPickaxeWeapon() const
{
#if WITH_SERVER_CODE
    return PickaxeWeaponOf(LoadoutPickaxe, Manager->GetGameMode());
#else
    return nullptr;
#endif
}

void FCoreAthenaBotController::LogStartingPickaxe(const AFortGameModeAthena* GameMode)
{
#if WITH_SERVER_CODE
    if (!UAthenaPickaxeItemDefinition::StaticClass())
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: this build has no pickaxe cosmetics, the bots' pickaxe is the starting items' %s (its damage effect %s)"), *NameOf(StartingPickaxeWeapon(GameMode)), *NameOf(MeleeDamageEffect()));
    }
#endif
}

void FCoreAthenaBotController::EquipPickaxe()
{
#if WITH_SERVER_CODE
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UFortWeaponItemDefinition* PickaxeWeapon = GetPickaxeWeapon();
    if (!Pawn || !PickaxeWeapon || (bPickaxeEquipped && EquippedWeapon.Get()))
    {
        return;
    }
    StopFiring();
    CancelReload();
    EquippedWeapon = TimedStep(*this, L"equip", PickaxeWeapon, [&] { return Pawn->EquipWeaponDefinition(PickaxeWeapon, PickaxeItemGuid()); });
    bPickaxeEquipped = true;
    EquippedIndex = -1;
#endif
}

bool FCoreAthenaBotController::SwingAtBuilding(ABuildingSMActor* Building, float& OutDamage, bool bWeakSpot)
{
    OutDamage = 0.0f;
    AFortWeapon* Pickaxe = bPickaxeEquipped ? EquippedWeapon.Get() : nullptr;
    if (Pickaxe)
    {
        PlayFireMontage();
    }
    if (!Pickaxe || !DamageBuilding(Building, Pickaxe, OutDamage, bWeakSpot))
    {
        return false;
    }
    // The swing's hit for the other players, as the melee ability sends it for a player's: its impact cue with the hit
    // (the point the bot swings at, on the building), in the pawn's batched damage cues (PlayBatchedDamageCues), which
    // the pickaxe's impact handler (AFortWeapon::GameplayCue_Impact) plays as the hit's sound and effect on the
    // building. The damage effect alone only took the building's health down, silently (CoreV2 #377).
    if (OutDamage > 0.0f)
    {
        const FVector Eye = LocationOf(GetPawn()) + FVector(0.0f, 0.0f, 60.0f);
        if (!PlayBatchedDamageCues(Pickaxe, Eye, HarvestPoint, reinterpret_cast<UObject*>(Building), false))
        {
            PlayWeaponImpactCue(Pickaxe, Eye, HarvestPoint, reinterpret_cast<UObject*>(Building));
        }
    }
    return true;
}

#if WITH_SERVER_CODE
namespace
{
    // A weapon's fire montage (its fire ability's UFortGameplayAbility::MontageInfo: the melee combo plays it with
    // PlayMontageInfoAndWaitForTrigger), its play rate, and how long one swing of it lasts at that rate.
    struct FBotFireMontage
    {
        UObject* Montage = nullptr;
        float PlayRate = 1.0f;
        float SwingInterval = 0.0f;
    };
}

static FBotFireMontage FireMontageOf(UFortWeaponItemDefinition* Definition)
{
    static TMap<UFortWeaponItemDefinition*, FBotFireMontage> Montages;
    if (!Definition)
    {
        return FBotFireMontage();
    }
    if (const FBotFireMontage* Found = Montages.Find(Definition))
    {
        return *Found;
    }
    UProperty* AbilityProperty = reinterpret_cast<UObject*>(Definition)->GetClass()->FindPropertyByName(FName(L"PrimaryFireAbility", FNAME_Find));
    UClass* AbilityClass = AbilityProperty ? reinterpret_cast<TAssetSubclassOf<UObject>*>(reinterpret_cast<uint8_t*>(Definition) + AbilityProperty->GetOffset_ForInternal())->LoadSynchronous() : nullptr;
    FBotFireMontage Entry;
    Entry.Montage = AbilityClass ? ObjectOf(AbilityClass->GetDefaultObject(), L"MontageInfo", L"MontageToPlay", &Entry.PlayRate, L"AnimPlayRate") : nullptr;
    Entry.PlayRate = Entry.PlayRate > 0.0f ? Entry.PlayRate : 1.0f;
    // A held pickaxe swings once per combo section (PlayerMeleeCombo: Swing1 -> Swing2 -> Swing1, each section
    // linking into the next), and a montage played from its start plays section 0 first.
    UAnimMontage* AnimMontage = Entry.Montage ? Cast<UAnimMontage>(Entry.Montage) : nullptr;
    if (AnimMontage && AnimMontage->IsValidSectionIndex(0))
    {
        Entry.SwingInterval = AnimMontage->GetSectionLength(0) / Entry.PlayRate;
    }
    static int32_t Logged = 0;
    if (Logged++ < 8)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's fire montage: %s (%s), %.2f s a section"), *NameOf(Definition), *NameOf(Entry.Montage), *NameOf(AbilityClass), Entry.SwingInterval);
    }
    KeepLoaded(Definition);
    KeepLoaded(Entry.Montage);
    Montages.Add(Definition, Entry);
    return Entry;
}
#endif

float FCoreAthenaBotController::PickaxeSwingInterval() const
{
#if WITH_SERVER_CODE
    // A player holding fire with the pickaxe swings once a combo section; 0.9 s where the montage can't be read.
    AFortWeapon* Pickaxe = bPickaxeEquipped ? EquippedWeapon.Get() : nullptr;
    const FBotFireMontage FireMontage = FireMontageOf(Pickaxe ? static_cast<UFortWeaponItemDefinition*>(Pickaxe->WeaponData) : nullptr);
    if (FireMontage.SwingInterval >= 0.2f && FireMontage.SwingInterval <= 2.0f)
    {
        return FireMontage.SwingInterval;
    }
#endif
    return 0.9f;
}

void FCoreAthenaBotController::PlayFireMontage()
{
#if WITH_SERVER_CODE
    AFortWeapon* Weapon = EquippedWeapon.Get();
    UFortWeaponItemDefinition* Definition = Weapon ? static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData) : nullptr;
    if (!Definition)
    {
        return;
    }
    const FBotFireMontage FireMontage = FireMontageOf(Definition);
    if (FireMontage.Montage)
    {
        // Once per swing. Each play through the ability system (UAbilitySystemComponent::PlayMontage) flips the
        // replicated montage's ForcePlayBit, and another client replays a montage it is already showing only when that
        // bit has changed since the pawn's last update (OnRep_ReplicatedAnimMontage). The pawn's fire input started the
        // pickaxe's own melee ability right before (5.30: GAB_Melee_ImpactCombo_Athena, its PlayerMeleeCombo with the
        // bit flipped once, then flipped back by this), so every swing after the first reached the clients as no change
        // at all; seen on a headless 5.30 (CoreV2 #389). The fire input is now left out for the pickaxe.
        if (PlayReplicatedMontage(FireMontage.Montage, FireMontage.PlayRate))
        {
            EndMontageAfterSection(FireMontage.Montage);
        }
        return;
    }
    // A gun's fire ability (GA_Ranged_GenericDamage) has no montage: a player's shot shows on the pawn through the
    // gun's own fire animation (AFortWeaponRanged::FireAnimation, FireDownsightsAnimation while aiming), the pawn's
    // montage, as its ReloadAnimation is for the reload.
    UObject* GunMontage = bTargeting ? ObjectOf(reinterpret_cast<UObject*>(Weapon), L"FireDownsightsAnimation") : nullptr;
    GunMontage = GunMontage ? GunMontage : ObjectOf(reinterpret_cast<UObject*>(Weapon), L"FireAnimation");
    static int32_t LoggedGun = 0;
    if (LoggedGun < 4 && GunMontage)
    {
        ++LoggedGun;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's fire animation: %s%s"), *NameOf(Definition), *NameOf(GunMontage), bTargeting ? L" (aiming)" : L"");
    }
    if (GunMontage)
    {
        PlayReplicatedMontage(GunMontage, 1.0f);
    }
#endif
}

void FCoreAthenaBotController::EndMontageAfterSection(UObject* Montage)
{
#if WITH_SERVER_CODE
    // The melee combo's sections link into each other (PlayerMeleeCombo: Swing1 -> Swing2 -> Swing1), so a player's
    // pickaxe keeps swinging while their fire input is held and their ability chains the swings. A bot's swing is one
    // section: UAnimInstance::Montage_SetNextSection(the playing section, None) ends the montage after it, and the
    // ability system's next replicated update (AnimMontage_UpdateReplicatedData's NextSectionID) ends it on the clients.
    static UFunction* GetAnimInstance = FindObject<UFunction>(nullptr, L"/Script/Engine.SkeletalMeshComponent:GetAnimInstance");
    static UFunction* GetCurrentSection = FindObject<UFunction>(nullptr, L"/Script/Engine.AnimInstance:Montage_GetCurrentSection");
    static UFunction* SetNextSection = FindObject<UFunction>(nullptr, L"/Script/Engine.AnimInstance:Montage_SetNextSection");
    static UProperty* MeshProperty = ACharacter::StaticClass()->FindPropertyByName(FName(L"Mesh", FNAME_Find));
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || !Montage || !GetAnimInstance || !GetCurrentSection || !SetNextSection || !MeshProperty)
    {
        return;
    }
    UObject* Mesh = *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(Pawn) + MeshProperty->GetOffset_ForInternal());
    Reflection::FParams Instance(GetAnimInstance, true);
    UObject* AnimInstance = Mesh && Instance.Call(Mesh) ? Instance.Take<UObject*>(L"ReturnValue") : nullptr;
    Reflection::FParams Current(GetCurrentSection, true);
    Current.Set(L"Montage", Montage);
    const FName Section = AnimInstance && Current.Call(AnimInstance) ? Current.Take<FName>(L"ReturnValue") : FName();
    if (Section.IsNone())
    {
        return;
    }
    Reflection::FParams Next(SetNextSection, true);
    Next.Set(L"SectionNameToChange", Section);
    Next.Set(L"NextSection", FName());
    Next.Set(L"Montage", Montage);
    Next.Call(AnimInstance);
#endif
}

bool FCoreAthenaBotController::ApplyWeaponDamageEffect(UObject* TargetActor, AFortWeapon* Weapon, bool bMelee, const FVector* HitFrom, const FVector* WeakSpotPoint)
{
#if WITH_SERVER_CODE
    // The game's handling of the hit runs in it: a piece's harvest and its destruction, a pawn's damage and elimination.
    FBotUpdateStep Step(*this, L"hit", TargetActor);
    // A weapon's hit as its ability applies it: the weapon's damage effect (GE_Ranged_GenericDamage for a gun, the
    // pickaxe's GE_Melee_GenericDamage), made on the bot's ability system and applied to the target's. Its execution,
    // UFortDamageFormulaExecutionCalculation (3.1 0xC49090), takes the base damage from the context's damage source:
    // FFortGameplayEffectContext::DamageSourceObject (an IFortDamageSourceInterface; AFortWeapon's reads its WeaponData's
    // stats row: a building takes its environment damage, a pawn its damage with the range's falloff). A context with no
    // damage source deals 0 (what phase 4 saw); the ability fills it with the weapon, and so does Core here. The damage
    // then goes the game's own way: the target's health, its damage response (the hit's numbers and direction, the
    // pawn's Damagers), and for a pawn its death or DBNO with the bot's controller as the instigator.
    static UClass* RangedEffect = KeepLoaded(LoadObject<UClass>(nullptr, L"/Game/Abilities/Weapons/Ranged/GE_Ranged_GenericDamage.GE_Ranged_GenericDamage_C"));
    static UFunction* MakeContext = FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemComponent:MakeEffectContext");
    static UFunction* MakeSpec = FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemComponent:MakeOutgoingSpec");
    static UFunction* ApplyToTarget = FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemComponent:BP_ApplyGameplayEffectSpecToTarget");
    static UScriptStruct* FortContext = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.FortGameplayEffectContext");
    static UProperty* DamageSourceProperty = FortContext ? FortContext->FindPropertyByName(FName(L"DamageSourceObject", FNAME_Find)) : nullptr;
    UClass* DamageEffect = bMelee ? MeleeDamageEffect() : RangedEffect;
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UAbilitySystemComponent* Source = Pawn ? static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent) : nullptr;
    UAbilitySystemComponent* Target = TargetActor ? UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(reinterpret_cast<AActor*>(TargetActor)) : nullptr;
    static int32_t Logged = 0;
    if (!DamageEffect || !MakeContext || !MakeSpec || !ApplyToTarget || !DamageSourceProperty || !Weapon || !Source || !Target)
    {
        if (Logged++ < 3)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s can't hit %s: effect %s, functions %s, damage source %s, weapon %s, the bot's ability system %s, the target's %s"), *BotName, *NameOf(TargetActor),
                *NameOf(DamageEffect), MakeContext && MakeSpec && ApplyToTarget ? L"found" : L"missing", DamageSourceProperty ? L"found" : L"missing", *NameOf(reinterpret_cast<UObject*>(Weapon)),
                *NameOf(reinterpret_cast<UObject*>(Source)), *NameOf(reinterpret_cast<UObject*>(Target)));
        }
        return false;
    }
    Reflection::FParams Context(MakeContext, true);
    if (!Context.Call(reinterpret_cast<UObject*>(Source)))
    {
        return false;
    }
    // The weapon as the damage source, the pawn as instigator and the weapon as causer, as for a player's shot
    // (SetWeaponShotContext): the bot's ability system is owned by its player state (OnRep_PlayerState), so
    // MakeEffectContext names the player state.
    void* ContextHandle = Context.GetAddress(L"ReturnValue");
    if (!SetWeaponShotContext(ContextHandle, Pawn, Weapon))
    {
        return false;
    }
    if (HitFrom)
    {
        AddHitToContext(ContextHandle, TargetActor, *HitFrom);
    }
    if (WeakSpotPoint)
    {
        // A weak spot hit is told by its bone name, ABuildingWeakSpot::HitBoneName ("WeakSpot", 6.00 0xD6640), which a
        // player's melee targeting writes in place of the weak spot actor it hit (21.40's
        // FFortAbilityTargetSelection::AddDamageZoneBoneNameToHitIfNecessary). From it the damage execution makes the
        // hit's surface the material's weak spot one (UFortGlobals::DetermineImpactSurfaceType, 6.00 0xEB4820), for which
        // the weapon's stats give more damage, and the piece's resources follow the damage. The spot itself is the
        // player's own (its controller's weak spot data), so OnDamageServer (6.00 0xD02630) keeps no count for a bot.
        static const FName HitBoneName(L"WeakSpot");
        AActor* const Building = reinterpret_cast<AActor*>(TargetActor);
        AddShotHitToContext(ContextHandle, LocationOf(Pawn) + FVector(0.0f, 0.0f, 60.0f), *WeakSpotPoint, TargetActor, true, reinterpret_cast<UObject*>(static_cast<USceneComponent*>(Building->RootComponent)), HitBoneName);
    }
    Reflection::FParams Spec(MakeSpec, true);
    if (!Spec.Set(L"GameplayEffectClass", DamageEffect) || !Spec.Set(L"Level", 1.0f) || !Spec.CopyStruct(L"Context", ContextHandle) || !Spec.Call(reinterpret_cast<UObject*>(Source)))
    {
        return false;
    }
    const void* Handle = Spec.GetAddress(L"ReturnValue");
    if (!Handle || !*static_cast<void* const*>(Handle))
    {
        return false;
    }
    Reflection::FParams Apply(ApplyToTarget, true);
    return Apply.CopyStruct(L"SpecHandle", Handle) && Apply.Set(L"Target", Target) && Apply.Call(reinterpret_cast<UObject*>(Source));
#else
    return false;
#endif
}

bool FCoreAthenaBotController::DamageBuilding(ABuildingSMActor* Building, AFortWeapon* Weapon, float& OutDamage, bool bWeakSpot)
{
#if WITH_SERVER_CODE
    OutDamage = 0.0f;
    const float Before = Building->GetHealth();
    if (!ApplyWeaponDamageEffect(reinterpret_cast<UObject*>(Building), Weapon, Weapon == EquippedWeapon.Get() && bPickaxeEquipped, nullptr, bWeakSpot ? &HarvestPoint : nullptr))
    {
        return false;
    }
    OutDamage = Before - Building->GetHealth();
    static int32_t Logged = 0;
    static int32_t LoggedWeakSpots = 0;
    if ((bWeakSpot ? LoggedWeakSpots : Logged)++ < 6)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s hits %s%s with %s: health %.0f -> %.0f"), *BotName, bWeakSpot ? L"the weak spot of " : L"", *NameOf(reinterpret_cast<UObject*>(Building)), *NameOf(static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData)), Before, Building->GetHealth());
    }
    return true;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::DamagePawn(AFortPawn* Victim, AFortWeapon* Weapon, int32_t Hits, float& OutDamage)
{
#if WITH_SERVER_CODE
    // A shot that hit, the game's way (ApplyWeaponDamageEffect), once per pellet that hit: a player sees the hit as any
    // other (its damage, the hit direction), and goes down or out through the game's own death path, with this bot as
    // the instigator for the kill feed.
    OutDamage = 0.0f;
    if (!Victim || !Weapon || Victim->bIsDying)
    {
        return false;
    }
    const float Before = Victim->GetHealth() + Victim->GetShield();
    const float HealthBefore = Victim->GetHealth();
    const float ShieldBefore = Victim->GetShield();
    bool bApplied = false;
    for (int32_t Index = 0; Index < FMath::Max(Hits, 1) && !Victim->bIsDying; ++Index)
    {
        const FVector From = LocationOf(GetPawn()) + FVector(0.0f, 0.0f, 60.0f);
        bApplied |= ApplyWeaponDamageEffect(reinterpret_cast<UObject*>(Victim), Weapon, bPickaxeEquipped && Weapon == EquippedWeapon.Get(), &From);
    }
    // A pawn that can't be damaged (the warmup island's, a player in god mode) shows the hit's numbers and keeps its
    // health and shield, as the game's own hits leave a player there.
    if (FCoreAthenaBotManager::IsInvulnerable(Victim) && !Victim->bIsDying && (Victim->GetHealth() != HealthBefore || Victim->GetShield() != ShieldBefore))
    {
        Victim->SetHealth(HealthBefore);
        Victim->SetShield(ShieldBefore);
    }
    OutDamage = Before - (Victim->bIsDying ? 0.0f : Victim->GetHealth() + Victim->GetShield());
    static int32_t Logged = 0;
    if (bApplied && Logged++ < 8)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s hits %s with %s the game's way (%d x, %.0f damage: %.0f -> %.0f%s)"), *BotName, *NameOf(reinterpret_cast<UObject*>(Victim)),
            *NameOf(static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData)), FMath::Max(Hits, 1), OutDamage, Before, Victim->bIsDying ? 0.0f : Victim->GetHealth() + Victim->GetShield(),
            Victim->bIsDying ? L", eliminated" : Victim->bIsDBNO ? L", down" : L"");
    }
    return bApplied && OutDamage > 0.0f;
#else
    return false;
#endif
}

void FCoreAthenaBotController::StopHarvesting()
{
    if (!bHarvestToUnstick)
    {
        // The next harvest on the way waits the harvest skill set's delay, a quarter of it while the bot can't pay for more
        // than a few pieces (Core's); the time spent here doesn't count against the way to its next spot (SelectNextPOI).
        const float Delay = FMath::Max(RollWithDeviation(AIBotSkills.DelayBetweenHarvest, AIBotSkills.DeviationTimeBetweenHarvest), 0.0f);
        NextHarvestTime = LastTickTime + (Materials[0] + Materials[1] + Materials[2] < 50 ? Delay * 0.25f : Delay);
        // Harvest looks for the next target at once otherwise, whatever the delay.
        NextHarvestSearch = FMath::Max(NextHarvestSearch, LastTickTime + 3.0f);
        POITravelStartTime += FMath::Clamp(LastTickTime - HarvestTargetTime, 0.0f, 20.0f);
    }
    HarvestTarget = nullptr;
    bHarvestToUnstick = false;
    if (bPickaxeEquipped && HasUsableWeapon())
    {
        EquipWeapon(BestWeaponIndex());
    }
}

void FCoreAthenaBotController::OnResourcesHarvested(ABuildingSMActor* Building, UFortItemDefinition* ResourceItem, int32_t Count, bool bDestroyed)
{
#if WITH_SERVER_CODE
    bHarvestCredited = true;
    UFortGameData* GameData = UFortAssetManager::Get().GetGameData();
    if (!GameData || Count <= 0)
    {
        return;
    }
    const int32_t Kind = ResourceItem == GameData->GetWoodItemDefinition() ? 0 : ResourceItem == GameData->GetStoneItemDefinition() ? 1 : ResourceItem == GameData->GetMetalItemDefinition() ? 2 : -1;
    if (Kind < 0)
    {
        return;
    }
    // A player's materials stop at the item's stack size (999 on 3.x).
    const int32_t MaxStack = ResourceItem->GetMaxStackSize() > 0 ? ResourceItem->GetMaxStackSize() : 999;
    Materials[Kind] = FMath::Min(Materials[Kind] + Count, MaxStack);
    SyncSpectatorInventory();
    static int32_t Logged = 0;
    if (Logged++ < 8 || bDestroyed)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s harvests %d %s from %s%s (%d wood, %d stone, %d metal)"), *BotName, Count, Kind == 0 ? L"wood" : Kind == 1 ? L"stone" : L"metal",
            *NameOf(reinterpret_cast<UObject*>(Building)), bDestroyed ? L", which breaks" : L"", Materials[0], Materials[1], Materials[2]);
    }
#endif
}

bool FCoreAthenaBotController::FindBuildingInTheWay(float Now)
{
#if WITH_SERVER_CODE
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || !bHasMoveGoal || IsFighting(Now))
    {
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    // The way it is trying to go first (inside a house its path turns through rooms, and the wall that holds it up is
    // seldom the one towards its goal: the goal's way alone found nothing to break), then the way to its goal.
    const FVector Ahead = WayAhead(Now, Location);
    const FVector ToGoal = Direction2D(Location, MoveGoal);
    TArray<FVector> Ways;
    for (const FVector& Way : { Ahead, ToGoal })
    {
        if (Way.SizeSquared() > 0.01f && Algo::NoneOf(Ways, [&Way](const FVector& Other) { return (Other - Way).SizeSquared() < 0.01f; }))
        {
            Ways.Add(Way);
        }
    }
    // Ahead, and a little to each side, at knee, chest and head height.
    for (const FVector& Direction : Ways)
    {
        for (const float Yaw : { 0.0f, -25.0f, 25.0f })
        {
            for (const float Height : { -30.0f, 30.0f, 70.0f })
            {
                const FVector Start(Location.X, Location.Y, Location.Z + Height);
                FVector Hit;
                UObject* HitActor = nullptr;
                UObject* HitComponent = nullptr;
                if (!UKismetSystemLibrary::LineTraceSingle(Pawn, Start, Start + RotateYaw(Direction, Yaw) * 200.0f, 0, false, true, Hit, HitActor, HitComponent))
                {
                    continue;
                }
                ABuildingSMActor* Building = HitActor ? Cast<ABuildingSMActor>(HitActor) : nullptr;
                // Not a chest or an ammo box: the bot searches those.
                if (Building && !Cast<ABuildingContainer>(HitActor) && !Building->bDestroyed && Building->GetHealth() > 0.0f && !IsUnreachable(Building) && !IsTeamRamp(Building))
                {
                    HarvestTarget = Building;
                    HarvestTargetTime = Now;
                    HarvestPoint = Hit;
                    bHarvestToUnstick = true;
                    ++BreakThroughs;
                    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is stuck against %s (%.0f health) and breaks through it"), *BotName, *NameOf(reinterpret_cast<UObject*>(Building)), Building->GetHealth());
                    return true;
                }
            }
        }
    }
    return false;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::BreakDownFromRoof(float Now, const FVector& Below)
{
#if WITH_SERVER_CODE
    // Where it is going is well below (a level is 384 uu), and what it stands on is a building's piece (a roof, a
    // floor): no path leads down from there (the roof's navmesh doesn't reach the ground, or the loot is in the house
    // under it), so it breaks the piece and drops through. On the ground or a rock there is nothing to break.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || HarvestTarget.Get() || IsFighting(Now))
    {
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    if (Location.Z - Below.Z < 250.0f)
    {
        return false;
    }
    FVector Hit;
    UObject* HitActor = nullptr;
    UObject* HitComponent = nullptr;
    if (!UKismetSystemLibrary::LineTraceSingle(Pawn, Location, FVector(Location.X, Location.Y, Location.Z - 300.0f), 0, false, true, Hit, HitActor, HitComponent))
    {
        return false;
    }
    ABuildingSMActor* Building = HitActor ? Cast<ABuildingSMActor>(HitActor) : nullptr;
    if (!Building || Cast<ABuildingContainer>(HitActor) || Building->bDestroyed || Building->GetHealth() <= 0.0f || IsUnreachable(Building) || IsTeamRamp(Building))
    {
        return false;
    }
    // Under the piece there must be something to land on, no lower than where it is going and at most three levels
    // down. A catwalk over 10.40's Pressure Plant pit, its goal a few metres lower, was broken and the bots fell 60 m to
    // their death (CoreV2 #814). The trace starts below the piece so it doesn't hit the piece itself.
    const float MaxDrop = FMath::Min(Hit.Z - Below.Z + 300.0f, 3.0f * 384.0f);
    const FVector UnderPiece(Hit.X, Hit.Y, Hit.Z - 60.0f);
    if (!IsBlocked(Pawn, UnderPiece, FVector(UnderPiece.X, UnderPiece.Y, Hit.Z - MaxDrop)))
    {
        return false;
    }
    StopMoving();
    HarvestTarget = Building;
    HarvestTargetTime = Now;
    HarvestPoint = Hit;
    bHarvestToUnstick = true;
    ++BreakThroughs;
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is up on %s (%.0f health), %.0f m above where it is going, and breaks through it"), *BotName, *NameOf(reinterpret_cast<UObject*>(Building)),
        Building->GetHealth(), (Location.Z - Below.Z) / 100.0f);
    return true;
#else
    return false;
#endif
}

// The player building grid: 512 uu cells, 384 uu a level.
static constexpr float BuildingCellSize = 512.0f;
static constexpr float BuildingLevelHeight = 384.0f;
// What a Battle Royale piece costs a player, whichever the material: only where the build's game data has no cost row.
static constexpr int32_t FallbackBuildingPieceCost = 10;
// How far a bot keeps from the middle of a wall it is about to build (its capsule's radius and the wall's half
// thickness, with room to spare), and the most a wall may stand above the ground at its middle: a player's wall
// needs the world's support, and shots passed under a bot's wall hanging over a dip.
static constexpr float BotWallClearance = 60.0f;
static constexpr float MaxWallGroundGap = 50.0f;

// A grid axis: 0 +X, 1 +Y, 2 -X, 3 -Y (a quarter turn to the right each, as yaw turns X towards Y).
static void GridAxis(int32_t Axis, int32_t& OutX, int32_t& OutY)
{
    static constexpr int32_t Axes[4][2] = { { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 } };
    OutX = Axes[((Axis % 4) + 4) % 4][0];
    OutY = Axes[((Axis % 4) + 4) % 4][1];
}

static bool IsWallPiece(ECoreOrientedConstructionBuildingType Type)
{
    return Type == ECoreOrientedConstructionBuildingType::WallForward || Type == ECoreOrientedConstructionBuildingType::WallRight || Type == ECoreOrientedConstructionBuildingType::WallBack
        || Type == ECoreOrientedConstructionBuildingType::WallLeft;
}

// The axis a piece faces from its cell, relative to the build's forward.
static int32_t PieceAxisOffset(ECoreOrientedConstructionBuildingType Type)
{
    switch (Type)
    {
    case ECoreOrientedConstructionBuildingType::WallRight:
        return 1;
    case ECoreOrientedConstructionBuildingType::WallBack:
        return 2;
    case ECoreOrientedConstructionBuildingType::WallLeft:
        return 3;
    default:
        return 0;
    }
}

static const wchar_t* PieceName(ECoreOrientedConstructionBuildingType Type)
{
    return IsWallPiece(Type) ? L"wall" : Type == ECoreOrientedConstructionBuildingType::RampForward ? L"ramp" : Type == ECoreOrientedConstructionBuildingType::Floor ? L"floor" : L"cone";
}

// The Battle Royale build tool's pieces (its BuildingItemData_Wall, _Stair_W, _RoofS and _Floor place these): 0 wall,
// 1 ramp, 2 cone, 3 floor; by material, 0 wood, 1 stone, 2 metal.
static UClass* PlayerBuildingClass(int32_t Piece, int32_t MaterialKind)
{
    static const wchar_t* const Paths[4][3] = {
        {
            L"/Game/Building/ActorBlueprints/Player/Wood/L1/PBWA_W1_Solid.PBWA_W1_Solid_C",
            L"/Game/Building/ActorBlueprints/Player/Stone/L1/PBWA_S1_Solid.PBWA_S1_Solid_C",
            L"/Game/Building/ActorBlueprints/Player/Metal/L1/PBWA_M1_Solid.PBWA_M1_Solid_C",
        },
        {
            L"/Game/Building/ActorBlueprints/Player/Wood/L1/PBWA_W1_StairW.PBWA_W1_StairW_C",
            L"/Game/Building/ActorBlueprints/Player/Stone/L1/PBWA_S1_StairW.PBWA_S1_StairW_C",
            L"/Game/Building/ActorBlueprints/Player/Metal/L1/PBWA_M1_StairW.PBWA_M1_StairW_C",
        },
        {
            L"/Game/Building/ActorBlueprints/Player/Wood/L1/PBWA_W1_RoofC.PBWA_W1_RoofC_C",
            L"/Game/Building/ActorBlueprints/Player/Stone/L1/PBWA_S1_RoofC.PBWA_S1_RoofC_C",
            L"/Game/Building/ActorBlueprints/Player/Metal/L1/PBWA_M1_RoofC.PBWA_M1_RoofC_C",
        },
        {
            L"/Game/Building/ActorBlueprints/Player/Wood/L1/PBWA_W1_Floor.PBWA_W1_Floor_C",
            L"/Game/Building/ActorBlueprints/Player/Stone/L1/PBWA_S1_Floor.PBWA_S1_Floor_C",
            L"/Game/Building/ActorBlueprints/Player/Metal/L1/PBWA_M1_Floor.PBWA_M1_Floor_C",
        },
    };
    static UClass* Classes[4][3] = {};
    static bool bLoaded[4][3] = {};
    if (Piece < 0 || Piece > 3 || MaterialKind < 0 || MaterialKind > 2)
    {
        return nullptr;
    }
    if (!bLoaded[Piece][MaterialKind])
    {
        bLoaded[Piece][MaterialKind] = true;
        UClass* Class = LoadObject<UClass>(nullptr, Paths[Piece][MaterialKind]);
        Classes[Piece][MaterialKind] = Class && Class->IsChildOf(ABuildingSMActor::StaticClass()) ? KeepLoaded(Class) : nullptr;
        if (!Classes[Piece][MaterialKind])
        {
            UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: no building class %s"), Paths[Piece][MaterialKind]);
        }
    }
    return Classes[Piece][MaterialKind];
}

static UBuildingStructuralSupportSystem* StructuralSupportSystemOf(UWorld* World)
{
    AFortGameStateZone* GameState = World ? Cast<AFortGameStateZone>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    return GameState ? static_cast<UBuildingStructuralSupportSystem*>(GameState->StructuralSupportSystem) : nullptr;
}

// The building grid's cell at Location, as the game finds a player's piece's: the structural support system's
// K2_GetGridBoxFromWorldLoc (3.5.1 0xAF7590; before 3.5 its unreflected native, from GridOrigin) rounds X and Y to
// the nearest cell centre (the grid origin plus whole 512 uu cells, so a cell's edges are half a cell off the
// origin's) and floors Z to a 384 uu level above the origin. Core's cells from the world origin and the ground under
// the bot put the bots' pieces off the grid (CoreV2 #264, and #706 before 3.5).
static bool GetBuildingGridCell(UWorld* World, const FVector& Location, FVector& OutCellMin)
{
    UBuildingStructuralSupportSystem* SupportSystem = StructuralSupportSystemOf(World);
    const FBox Box = SupportSystem ? SupportSystem->K2_GetGridBoxFromWorldLoc(Location) : FBox();
    static bool bLogged = false;
    if (!Box.IsValid)
    {
        if (!bLogged)
        {
            bLogged = true;
            UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: no building grid (%s), the bots build on cells from the world origin"), SupportSystem ? L"no grid box" : L"no structural support system");
        }
        return false;
    }
    OutCellMin = Box.Min;
    if (!bLogged)
    {
        bLogged = true;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: the building grid's cell at (%.0f, %.0f, %.0f) is (%.0f, %.0f, %.0f) to (%.0f, %.0f, %.0f)"), Location.X, Location.Y, Location.Z,
            Box.Min.X, Box.Min.Y, Box.Min.Z, Box.Max.X, Box.Max.Y, Box.Max.Z);
    }
    return true;
}

// What the structural grid says about a bot's piece, asked as a player's is: ServerCreateBuildingActor's
// AFortPlayerController::CanPlaceBuildableClassInStructuralGrid asks UBuildingStructuralSupportSystem's
// CanAddBuildingActorClassToGrid with the piece's class, place and rotation, unmirrored, without static overlap. A
// grid slot holds one piece: one already there, of any material and whichever way round (ExistingActor), keeps the
// bot's out. InvalidActor when the grid can't be asked (no support system; before 3.5 the build reflects no query).
static EFortStructuralGridQueryResults::Type QueryStructuralGrid(UObject* WorldContextObject, UWorld* World, UClass* PieceClass, const FVector& Origin, float Yaw)
{
    UBuildingStructuralSupportSystem* SupportSystem = StructuralSupportSystemOf(World);
    if (!SupportSystem || !PieceClass || !UBuildingStructuralSupportSystem::HasCanAddBuildingActorToGrid())
    {
        return EFortStructuralGridQueryResults::InvalidActor;
    }
    return SupportSystem->CanAddBuildingActorClassToGrid(WorldContextObject, PieceClass, Origin, FRotator(0.0f, Yaw, 0.0f), false, nullptr, false);
}

static const wchar_t* StructuralGridQueryResultName(EFortStructuralGridQueryResults::Type Result)
{
    switch (Result)
    {
    case EFortStructuralGridQueryResults::CanAdd:
        return L"CanAdd";
    case EFortStructuralGridQueryResults::ExistingActor:
        return L"ExistingActor";
    case EFortStructuralGridQueryResults::Obstructed:
        return L"Obstructed";
    case EFortStructuralGridQueryResults::NoStructuralSupport:
        return L"NoStructuralSupport";
    case EFortStructuralGridQueryResults::InvalidActor:
        return L"InvalidActor";
    case EFortStructuralGridQueryResults::ReachedLimit:
        return L"ReachedLimit";
    case EFortStructuralGridQueryResults::NoEditPermission:
        return L"NoEditPermission";
    default:
        return L"a layout requirement";
    }
}

// The piece's class: the queue's material, the descriptor's piece (0 wall, 1 ramp, 2 cone, 3 floor).
// What a piece of a material costs, as AFortPlayerController::PayBuildableClassPlacementCost charges a player: the sum of
// UFortGameData::GetBuildingCost over the piece's levels (a new piece's one level, its class default's CurrentBuildingLevel),
// which reads BuildingCostHandles[ResourceType] at that level and, only with a player's ability system, scales it by
// the BuildCost attribute (a bot has none), rounded half up. Read once from the build's data, FallbackBuildingPieceCost
// where the build has no such row. The controller function itself isn't called: it takes the cost from the inventory
// a bot doesn't have and counts the piece in the player's stats.
static int32_t BuildingPieceCostOf(int32_t MaterialKind)
{
    static int32_t Costs[3] = {};
    static bool bRead[3] = {};
    if (MaterialKind < 0 || MaterialKind > 2)
    {
        return FallbackBuildingPieceCost;
    }
    if (!bRead[MaterialKind])
    {
        UFortGameData* GameData = UFortGameData::HasBuildingCostHandles() ? UFortAssetManager::Get().GetGameData() : nullptr;
        if (!GameData)
        {
            return FallbackBuildingPieceCost;
        }
        bRead[MaterialKind] = true;
        Costs[MaterialKind] = FallbackBuildingPieceCost;
        int32_t Level = 1;
        if (UClass* PieceClass = PlayerBuildingClass(0, MaterialKind))
        {
            if (const ABuildingActor* Default = Cast<ABuildingActor>(PieceClass->GetDefaultObject()))
            {
                Level = FMath::Max<int32_t>(Level, Default->CurrentBuildingLevel);
            }
        }
        // The C++ FCurveTableRowHandle is a reflection shell (sizeof 1), so the array steps by the build's struct size
        // (0x10); indexing the C++ type read stone's and metal's handles a byte in and crashed (CoreV2 #997).
        UScriptStruct* HandleStruct = FCurveTableRowHandle::StaticStruct();
        if (!HandleStruct)
        {
            return Costs[MaterialKind];
        }
        const FCurveTableRowHandle& Handle = *reinterpret_cast<const FCurveTableRowHandle*>(reinterpret_cast<const uint8_t*>(&GameData->BuildingCostHandles)
            + static_cast<size_t>(MaterialKind) * HandleStruct->GetStructureSize());
        float Cost = 0.0f;
        if (Handle.Eval(static_cast<float>(Level), &Cost, L"BuildingPieceCostOf"))
        {
            Costs[MaterialKind] = static_cast<int32_t>(FMath::FloorToFloat(FMath::Max(Cost, 0.0f) + 0.5f));
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: a piece of material %d costs %d (game data BuildingCostHandles, level %d)"), MaterialKind, Costs[MaterialKind], Level);
        }
    }
    return Costs[MaterialKind];
}

static UClass* PieceClassFor(ECoreOrientedConstructionBuildingType Type, int32_t MaterialKind)
{
    return PlayerBuildingClass(IsWallPiece(Type) ? 0 : Type == ECoreOrientedConstructionBuildingType::RampForward ? 1 : Type == ECoreOrientedConstructionBuildingType::Floor ? 3 : 2, MaterialKind);
}

bool FCoreAthenaBotController::IsTeamRamp(ABuildingSMActor* Building) const
{
#if WITH_SERVER_CODE
    // A player doesn't pickaxe the ramp they or a teammate just built to get out: the bots built their climb-out ramp,
    // walked into it or stood under it, and broke it as what held them in, again and again (8.51 log: 111 of their
    // break-throughs were their squad's PBWA_*_StairW, seconds after they placed it). A ramp is a build tool stair
    // piece, of the classes the bots place (PlayerBuildingClass); the team is the one the piece was given (BuildPiece,
    // ScoreBuildingConstruction).
    AFortPlayerStateAthena* PlayerState = GetPlayerState();
    if (!Building || !PlayerState || !ABuildingActor::HasPlayerPlaced() || !Building->bPlayerPlaced || static_cast<uint8_t>(Building->Team) != static_cast<uint8_t>(PlayerState->TeamIndex))
    {
        return false;
    }
    for (int32_t MaterialKind = 0; MaterialKind < 3; ++MaterialKind)
    {
        UClass* RampClass = PlayerBuildingClass(1, MaterialKind);
        if (RampClass && reinterpret_cast<UObject*>(Building)->IsA(RampClass))
        {
            return true;
        }
    }
#endif
    return false;
}

FVector FCoreAthenaBotController::WayAhead(float Now, const FVector& Location) const
{
    if (AAIController* AIController = Controller.Get(); AIController && bPathFollowing)
    {
        const FVector Next = AIController->GetImmediateMoveDestination();
        if (Dist2D(Location, Next) > 10.0f)
        {
            return Direction2D(Location, Next);
        }
    }
    if (bHasSteerTarget && Now < PathFailedUntil && Dist2D(Location, SteerTarget) > 10.0f)
    {
        return Direction2D(Location, SteerTarget);
    }
    return Direction2D(Location, MoveGoal);
}

bool FCoreAthenaBotController::FreeItself(float Now, const wchar_t* Why)
{
#if WITH_SERVER_CODE
    // A stuck player doesn't walk back and forth: they break the wall that holds them in, break the floor to get down,
    // or build up and over what they can't walk up (Chapter 2's bots ramp up hills and out of holes the same way).
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || !bHasMoveGoal || IsFighting(Now) || HarvestTarget.Get() || BuildQueue.Descriptors.Num() > 0 || Pawn->bIsDBNO)
    {
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    if (FindBuildingInTheWay(Now) || BreakDownFromRoof(Now, MoveGoal))
    {
        return true;
    }
    // Not where it's going down to: a hill, a cliff or a wall that isn't a building's in the way at head height (what
    // the bot can't step or jump onto), or where it's going a level and more above (out of a basement, up a slope).
    const float Rise = MoveGoal.Z - Location.Z;
    const FVector Ahead = WayAhead(Now, Location);
    const FVector Knee(Location.X, Location.Y, Location.Z - 30.0f);
    const FVector Head(Location.X, Location.Y, Location.Z + 70.0f);
    const bool bWallAhead = Ahead.SizeSquared() > 0.01f && ((IsBlocked(Pawn, Knee, Knee + Ahead * 120.0f) && IsBlocked(Pawn, Head, Head + Ahead * 120.0f)) || IsSteepSlopeAhead(Pawn, Location, Ahead));
    // Under a building's floor with where it's going above (a basement): the ceiling broken first, then the ramp. A ramp
    // built first ran into the floor above and the bot stayed down there (CoreV2 #373: bots stuck in basements failed to
    // build out). Also with a wall it can't break ahead and where it's going not below: a goal on the map (the storm's
    // circle, a wander spot) has the bot's own height, so from a basement it was never above, the ceiling stayed, the
    // ramp under it was refused, and the bot stayed down there until the storm took it (CoreV2 #765).
    if ((Rise > 250.0f || (bWallAhead && Location.Z - MoveGoal.Z < 250.0f)) && BreakUpThroughCeiling(Now, Location))
    {
        return true;
    }
    if (Location.Z - MoveGoal.Z < 250.0f && (bWallAhead || Rise > 250.0f) && BuildWayUp(Now, Location))
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is stuck (%s, %s) and builds %s"), *BotName, Why, bWallAhead ? L"a slope or a wall it can't get over" : L"where it is going is above it", BuildQueue.Reason);
        return true;
    }
    return false;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::BuildWayUp(float Now, const FVector& Location)
{
#if WITH_SERVER_CODE
    // A ramp in the bot's cell rising the way it is trying to go, and a second from its top where the hill goes on
    // (StartBuildingQueue leaves out a piece whose place isn't clear: no ground under it, a house's wall). Bounded: one
    // build every 6 s, four in a minute, two pieces each, and only what it can pay for.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UCharacterMovementComponent* Movement = Pawn ? static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->CharacterMovement : nullptr;
    if (!Pawn || !Movement || Movement->MovementMode != MoveWalking || State != ECoreAthenaBotState::Landed || !Pawn->bCanBeDamaged || Now < NextUnstickBuildTime
        || Natives::ABuildingActor_InitializeBuildingActorIndex < 0 || Natives::ABuildingActor_PostInitializeSpawnedBuildingActorIndex < 0)
    {
        return false;
    }
    if (Now - UnstickBuildWindowStart > 60.0f)
    {
        UnstickBuildWindowStart = Now;
        UnstickBuildsInWindow = 0;
    }
    if (UnstickBuildsInWindow >= 4)
    {
        return false;
    }
    NextUnstickBuildTime = Now + 2.0f;
    const FVector Ahead = WayAhead(Now, Location);
    if (Ahead.SizeSquared() < 0.01f)
    {
        return false;
    }
    const TArray<FCoreAthenaBotBuildDescriptor> Descriptors = {
        { { 0, 0, 0 }, ECoreOrientedConstructionBuildingType::RampForward },
        { { 1, 0, 1 }, ECoreOrientedConstructionBuildingType::RampForward },
    };
    const float Delay = AIBotSkills.Building.DelayBetweenBuildPieces;
    if (!StartBuildingQueue(Now, Location + Ahead * 500.0f, Descriptors, Delay, Delay, 0.0f, Delay, 0.0f, L"a ramp to climb out on", true))
    {
        return false;
    }
    // The upper ramp only on top of the first: alone it would hang in the air, out of reach.
    if (BuildQueue.Descriptors[0].Location[2] != 0)
    {
        ClearBuildingQueue();
        return false;
    }
    NextUnstickBuildTime = Now + 6.0f;
    ++UnstickBuildsInWindow;
    ++Climbs;
    return true;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::BridgeGap(float Now, const FVector& Location, const FVector& Direction)
{
#if WITH_SERVER_CODE
    // Core's own (21.40 has no evaluator that bridges). Its floors hang over the gap from the one in the bot's cell, so only
    // where the structural grid answers for their support (3.5+).
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UCharacterMovementComponent* Movement = Pawn ? static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->CharacterMovement : nullptr;
    if (!Movement || Movement->MovementMode != MoveWalking || Now < NextGapProbe || Now < NextUnstickBuildTime || BuildQueue.Descriptors.Num() > 0 || Direction.SizeSquared() < 0.01f
        || State != ECoreAthenaBotState::Landed || !Pawn->bCanBeDamaged || Pawn->bIsDBNO || IsInCombat(Now) || !bHasMoveGoal || Location.Z - MoveGoal.Z >= 250.0f
        || !UBuildingStructuralSupportSystem::HasCanAddBuildingActorToGrid() || Natives::ABuildingActor_InitializeBuildingActorIndex < 0
        || Natives::ABuildingActor_PostInitializeSpawnedBuildingActorIndex < 0)
    {
        return false;
    }
    NextGapProbe = Now + 0.2f;
    if (Now - UnstickBuildWindowStart > 60.0f)
    {
        UnstickBuildWindowStart = Now;
        UnstickBuildsInWindow = 0;
    }
    FCoreJumpReach Reach;
    if (UnstickBuildsInWindow >= 4 || !GetJumpReach(Pawn, Location, Reach))
    {
        return false;
    }
    // The ground along the grid axis the floors go (StartBuildingQueue's), looked for from the bot's height down.
    const FVector Forward = FMath::Abs(Direction.X) >= FMath::Abs(Direction.Y) ? FVector(Direction.X >= 0.0f ? 1.0f : -1.0f, 0.0f, 0.0f) : FVector(0.0f, Direction.Y >= 0.0f ? 1.0f : -1.0f, 0.0f);
    const auto GroundAt = [&](float Distance, float LowestZ, float& OutZ)
    {
        const FVector Where = Location + Forward * Distance;
        FVector Hit;
        UObject* HitActor = nullptr;
        UObject* HitComponent = nullptr;
        const bool bHit = UKismetSystemLibrary::LineTraceSingle(Pawn, Where, FVector(Where.X, Where.Y, LowestZ), 0, false, true, Hit, HitActor, HitComponent);
        OutZ = Hit.Z;
        return bHit;
    };
    // A gap: more than a level down, its edge near enough to stop at.
    constexpr float SampleStep = 64.0f;
    constexpr int32_t EdgeSamples = 6;
    constexpr int32_t MaxBridgeCells = 3;
    float Z = 0.0f;
    int32_t Edge = 1;
    while (Edge <= EdgeSamples && GroundAt(SampleStep * static_cast<float>(Edge), Reach.Feet - BuildingLevelHeight, Z))
    {
        ++Edge;
    }
    if (Edge > EdgeSamples)
    {
        return false;
    }
    // The floors lie at the bottom of the grid's level the bot stands in, so only from the lower part of one: they would
    // else hang well under the edge.
    float FeetGround = 0.0f;
    FVector CellMin;
    if (!GroundAt(0.0f, Location.Z - 300.0f, FeetGround)
        || !GetBuildingGridCell(Manager->GetGameMode() ? Manager->GetGameMode()->GetWorld() : nullptr, FVector(Location.X, Location.Y, FeetGround + 10.0f), CellMin))
    {
        return false;
    }
    // The floor's collision (13.00's PBW_W1_Floor) tops out 16 above its origin.
    const float FloorTop = CellMin.Z + 16.0f;
    if (FeetGround - FloorTop > 150.0f)
    {
        return false;
    }
    // The far side: ground the bot can step onto from the floor, or a drop of less than a level, for two samples running.
    const float FromBack = Forward.X > 0.0f ? Location.X - CellMin.X : Forward.X < 0.0f ? CellMin.X + BuildingCellSize - Location.X : Forward.Y > 0.0f ? Location.Y - CellMin.Y : CellMin.Y + BuildingCellSize - Location.Y;
    const float Farthest = static_cast<float>(MaxBridgeCells + 1) * BuildingCellSize - FromBack;
    float FarSide = 0.0f;
    for (float Distance = SampleStep * static_cast<float>(Edge + 1); Distance < Farthest; Distance += SampleStep)
    {
        if (!GroundAt(Distance, FloorTop - BuildingLevelHeight, Z))
        {
            continue;
        }
        float Next = 0.0f;
        if (Z > FloorTop + Reach.StepHeight || !GroundAt(Distance + SampleStep, FloorTop - BuildingLevelHeight, Next) || Next > Z + Reach.StepHeight)
        {
            return false;
        }
        FarSide = Distance + SampleStep;
        break;
    }
    // Where it is going lies beyond, and nothing stands in the way over.
    const FVector Knee(Location.X, Location.Y, FMath::Max(Reach.Feet, FloorTop + Reach.StepHeight) + 20.0f);
    const FVector Head(Location.X, Location.Y, Location.Z + 70.0f);
    if (FarSide <= 0.0f || ((MoveGoal - Location) | Forward) < FarSide || IsBlocked(Pawn, Knee, Knee + Forward * FarSide) || IsBlocked(Pawn, Head, Head + Forward * FarSide))
    {
        return false;
    }
    const float BridgeLength = FromBack + FarSide;
    const int32_t LastCell = FMath::Min(static_cast<int32_t>(BridgeLength / BuildingCellSize), MaxBridgeCells);
    TArray<FCoreAthenaBotBuildDescriptor> Descriptors;
    for (int32_t Cell = 0; Cell <= LastCell; ++Cell)
    {
        Descriptors.Add({ { Cell, 0, 0 }, ECoreOrientedConstructionBuildingType::Floor });
    }
    NextUnstickBuildTime = Now + 2.0f;
    const float Delay = AIBotSkills.Building.DelayBetweenBuildPieces;
    if (!StartBuildingQueue(Now, Location + Forward * 500.0f, Descriptors, Delay, Delay, 0.0f, Delay, 0.0f, L"a bridge over a gap", true))
    {
        return false;
    }
    // All of it or nothing; only the bot's own cell may have its floor already.
    int32_t Over = 0;
    for (const FCoreAthenaBotBuildDescriptor& Descriptor : BuildQueue.Descriptors)
    {
        Over += Descriptor.Location[0] > 0 ? 1 : 0;
    }
    if (Over != LastCell)
    {
        ClearBuildingQueue();
        return false;
    }
    BuildQueue.BridgeLength = BridgeLength;
    NextUnstickBuildTime = Now + 6.0f;
    ++UnstickBuildsInWindow;
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s bridges a gap %.0f m wide (%d floors)"), *BotName, (FarSide - SampleStep * static_cast<float>(Edge)) / 100.0f, BuildQueue.Descriptors.Num());
    return true;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::BreakUpThroughCeiling(float Now, const FVector& Location)
{
#if WITH_SERVER_CODE
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || HarvestTarget.Get() || IsFighting(Now))
    {
        return false;
    }
    FVector Hit;
    UObject* HitActor = nullptr;
    UObject* HitComponent = nullptr;
    if (!UKismetSystemLibrary::LineTraceSingle(Pawn, FVector(Location.X, Location.Y, Location.Z + 60.0f), FVector(Location.X, Location.Y, Location.Z + 450.0f), 0, false, true, Hit, HitActor, HitComponent))
    {
        return false;
    }
    ABuildingSMActor* Building = HitActor ? Cast<ABuildingSMActor>(HitActor) : nullptr;
    if (!Building || Cast<ABuildingContainer>(HitActor) || Building->bDestroyed || Building->GetHealth() <= 0.0f || IsUnreachable(Building) || IsTeamRamp(Building))
    {
        return false;
    }
    StopMoving();
    HarvestTarget = Building;
    HarvestTargetTime = Now;
    HarvestPoint = Hit;
    bHarvestToUnstick = true;
    ++BreakThroughs;
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is under %s (%.0f health) with where it is going above, and breaks up through it"), *BotName, *NameOf(reinterpret_cast<UObject*>(Building)), Building->GetHealth());
    return true;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::DefensiveBuilding(float Now, AFortPawn* Threat, const wchar_t* Why, bool bUnderFire)
{
#if WITH_SERVER_CODE
    // 21.40's UFortAthenaAIBotEvaluator_DefensiveBuilding: Evaluate (0x1535a3550) goes on once the last build is
    // CanBuildNextTimeDelay old, a delay OnEnter (0x1535bdff0) rolls as max(DefensiveBuildingDelayBetweenBuilds +
    // U(-Deviation, Deviation), 0); EvaluateDefensiveBuilding (0x1535a8d10) then needs a threat the bot has line of sight
    // on, more than a building cell away across the ground (2D distance squared > 512 squared), and builds one template
    // of GetRandomDefensiveBuildingList (0x153564d50: weighted by DefensiveBuildingTemplateWeights, 12.60's single wall,
    // single ramp and single roof) towards it, on the edge of the bot's own cell that faces it. Epic rolls nothing else:
    // Core's old extra 20-45% chance per hit is gone. Not on the warmup island (nobody can be hurt there), nor where the
    // place isn't clear (a house's wall, anyone's piece).
    AFortPlayerPawnAthena* Pawn = GetPawn();
    // Under fire (Core's, bUnderFire) the bot has a delay of its own.
    float& NextBuildTime = bUnderFire ? NextUnderFireBuildTime : NextDefensiveBuildTime;
    if (!Pawn || !Threat || Now < NextBuildTime || BuildQueue.Descriptors.Num() > 0 || State != ECoreAthenaBotState::Landed || !Pawn->bCanBeDamaged || Pawn->bIsDBNO
        || Natives::ABuildingActor_InitializeBuildingActorIndex < 0 || Natives::ABuildingActor_PostInitializeSpawnedBuildingActorIndex < 0)
    {
        return false;
    }
    const FCoreAthenaBotBuildingSkills& Skills = AIBotSkills.Building;
    // A threat out of sight or too close is looked at again in half a second (Tick asks every frame while the bot loots;
    // the line of sight below is a trace).
    NextBuildTime = Now + 0.5f;
    UCharacterMovementComponent* Movement = static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->CharacterMovement;
    if (!Movement || Movement->MovementMode != MoveWalking)
    {
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    const FVector ThreatLocation = LocationOf(Threat);
    const float Distance = Dist2D(Location, ThreatLocation);
    // Line of sight: nothing between the bot's eyes and the threat's.
    const FVector Eye(Location.X, Location.Y, Location.Z + 60.0f);
    if (Distance <= BuildingCellSize || IsBlocked(Pawn, Eye, FVector(ThreatLocation.X, ThreatLocation.Y, ThreatLocation.Z + 60.0f)))
    {
        return false;
    }
    // On the way in from the storm, nothing between the bot and the circle (Core's: it would run into its own wall).
    FVector ZoneCenter;
    float ZoneRadius = 0.0f;
    if (bHeadingForSafeZone && Manager->GetSafeZone(ZoneCenter, ZoneRadius) && (Direction2D(Location, ZoneCenter) | Direction2D(Location, ThreatLocation)) > 0.5f)
    {
        return false;
    }
    // One template by its weight. The roof is a cone on the bot's own cell, standing on the ground it stands on (a level
    // up, as Bunker's, it would have no walls to rest on).
    const float TotalWeight = Skills.SingleWallWeight + Skills.SingleRampWeight + Skills.SingleRoofWeight;
    const float Roll = FMath::FRand() * TotalWeight;
    FCoreAthenaBotBuildDescriptor Template = { { 0, 0, 0 }, ECoreOrientedConstructionBuildingType::WallForward };
    const wchar_t* Kind = L"a wall";
    // Under fire the wall comes first (Core's): a ramp or a cone alone leaves the bot in the open.
    if (!bUnderFire && TotalWeight > 0.0f && Roll >= Skills.SingleWallWeight + Skills.SingleRampWeight)
    {
        Template = { { 0, 0, 0 }, ECoreOrientedConstructionBuildingType::Roof };
        Kind = L"a cone";
    }
    else if (!bUnderFire && TotalWeight > 0.0f && Roll >= Skills.SingleWallWeight)
    {
        Template.BuildingType = ECoreOrientedConstructionBuildingType::RampForward;
        Kind = L"a ramp";
    }
    // Often more than the wall, the better the bot (Core's): with a ramp behind it to fight over, or three walls
    // when the next hits would finish the bot. Not on the run from the storm.
    TArray<FCoreAthenaBotBuildDescriptor> Descriptors;
    Descriptors.Add(Template);
    bool bClimb = false;
    if (bUnderFire && !bHeadingForSafeZone && FMath::FRand() < Skills.CoverOdds)
    {
        const bool bLow = Pawn->GetHealth() + Pawn->GetShield() < 75.0f;
        Descriptors.Reset();
        Descriptors.Add({ { 0, 0, 0 }, ECoreOrientedConstructionBuildingType::WallForward });
        if (bLow)
        {
            Descriptors.Add({ { 0, 0, 0 }, ECoreOrientedConstructionBuildingType::WallLeft });
            Descriptors.Add({ { 0, 0, 0 }, ECoreOrientedConstructionBuildingType::WallRight });
        }
        else
        {
            Descriptors.Add({ { 0, 0, 0 }, ECoreOrientedConstructionBuildingType::RampForward });
        }
        bClimb = !bLow;
        Kind = bLow ? L"three walls" : L"a wall and a ramp";
    }
    if (!StartBuildingQueue(Now, ThreatLocation, Descriptors, 0.0f, Skills.DelayBetweenBuildPieces, 0.0f, Skills.DelayBetweenBuildPieces, 0.0f, Kind, false, bClimb))
    {
        return false;
    }
    BuildQueue.bOnTheRun = Descriptors.Num() == 1;
    if (bUnderFire)
    {
        NextUnderFireBuildTime = Now + Skills.UnderFireDelayBetweenBuilds * RandomRange(0.8f, 1.2f);
        CoverEndTime = bHeadingForSafeZone ? 0.0f : Now + static_cast<float>(BuildQueue.Descriptors.Num()) * Skills.DelayBetweenBuildPieces + RandomRange(3.0f, 6.0f);
    }
    NextDefensiveBuildTime = Now + FMath::Max(Skills.DefensiveBuildingDelayBetweenBuilds + RandomRange(-1.0f, 1.0f) * Skills.DefensiveBuildingDelayDeviationBetweenBuilds, 0.0f);
    static int32_t Logged = 0;
    if (Logged++ < 40)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s %s %s %.0f m away in sight and builds %s towards it (%d pieces; next defensive build in %.0f s at the earliest)"), *BotName, Why,
            *NameOf(reinterpret_cast<UObject*>(Threat)), Distance / 100.0f, BuildQueue.Reason, BuildQueue.Descriptors.Num(), (bUnderFire ? NextUnderFireBuildTime : NextDefensiveBuildTime) - Now);
    }
    return true;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::HoldCover(float Now)
{
#if WITH_SERVER_CODE
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || bHeadingForSafeZone || (Now >= CoverEndTime && Now >= ClimbEndTime))
    {
        return false;
    }
    // Low with something to heal with: a few seconds after the last hit RangeAttack lets go, so Heal takes over behind the
    // cover (and boxes the bot in, Bunker).
    if (Pawn->GetHealth() + Pawn->GetShield() < 75.0f && Consumables.Num() > 0)
    {
        if (!IsInCombat(Now))
        {
            HideEndTime = FMath::Max(HideEndTime, CoverEndTime);
            return false;
        }
        CoverEndTime = FMath::Max(CoverEndTime, LastHurtTime + 5.0f);
        StopMoving();
        return true;
    }
    // A magazine half empty is filled before it looks out again.
    if (ReloadIndex < 0 && !bPickaxeEquipped && EquippedIndex >= 0 && EquippedIndex < WeaponList.Num() && EquippedWeapon.Get())
    {
        const FCoreAthenaBotWeapon& Entry = WeaponList[EquippedIndex];
        if (Entry.LoadedAmmo * 2 <= Entry.ClipSize && HasReserveFor(Entry))
        {
            StartReload(Now);
        }
    }
    if (ReloadIndex >= 0 || !ClimbRamp(Now))
    {
        StopMoving();
    }
    return true;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::OffensiveBuilding(float Now, AFortPawn* Target)
{
#if WITH_SERVER_CODE
    // Core's best guess: 21.40 has no evaluator that attacks with builds (its perks are Bunker and Ambush, its building
    // component's own lists the defensive and the wall stealing ones). A player goes up at an enemy who holds the height, or
    // sits in a build, on ramps with a wall in front of them: the wall and the ramp in the bot's cell, then a ramp and its
    // wall from the first one's top (left out where the structural grid gives them no support). A ramp costs what a wall does.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || !Target || Now < NextOffensiveBuildTime || BuildQueue.Descriptors.Num() > 0 || State != ECoreAthenaBotState::Landed || !Pawn->bCanBeDamaged || Pawn->bIsDBNO
        || Natives::ABuildingActor_InitializeBuildingActorIndex < 0 || Natives::ABuildingActor_PostInitializeSpawnedBuildingActorIndex < 0)
    {
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    const FVector TargetLocation = LocationOf(Target);
    const float Distance = Dist2D(Location, TargetLocation);
    const bool bAbove = TargetLocation.Z - Location.Z > 250.0f;
    // Without the line of sight, RangeAttack only gets here for a target in a build of its own (IsTargetBoxedIn).
    if ((!bAbove && bHasVisualLineOfSightOnTarget) || Distance < 1200.0f || Distance > 5000.0f)
    {
        return false;
    }
    // One roll every few seconds, whatever comes of it.
    NextOffensiveBuildTime = Now + 4.0f;
    const FCoreAthenaBotBuildingSkills& Skills = AIBotSkills.Building;
    UCharacterMovementComponent* Movement = static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->CharacterMovement;
    if (!Movement || Movement->MovementMode != MoveWalking || FMath::FRand() > Skills.OffensiveOdds)
    {
        return false;
    }
    TArray<FCoreAthenaBotBuildDescriptor> Descriptors = {
        { { 0, 0, 0 }, ECoreOrientedConstructionBuildingType::WallForward },
        { { 0, 0, 0 }, ECoreOrientedConstructionBuildingType::RampForward },
        { { 1, 0, 1 }, ECoreOrientedConstructionBuildingType::RampForward },
        { { 1, 0, 1 }, ECoreOrientedConstructionBuildingType::WallForward },
    };
    // A third level up at an enemy the second leaves above it, no more: the bot may come off the side of it in the fight.
    if (TargetLocation.Z - Location.Z > 2.0f * BuildingLevelHeight)
    {
        Descriptors.Add({ { 2, 0, 2 }, ECoreOrientedConstructionBuildingType::RampForward });
        Descriptors.Add({ { 2, 0, 2 }, ECoreOrientedConstructionBuildingType::WallForward });
    }
    const float Delay = Skills.DelayBetweenBuildPieces;
    if (!StartBuildingQueue(Now, TargetLocation, Descriptors, 0.0f, Delay, 0.0f, Delay, 0.0f, L"ramps with walls to attack on", false, true))
    {
        return false;
    }
    // Only with the first ramp: the rest hangs on it.
    if (Algo::NoneOf(BuildQueue.Descriptors, [](const FCoreAthenaBotBuildDescriptor& Descriptor) { return Descriptor.BuildingType == ECoreOrientedConstructionBuildingType::RampForward && Descriptor.Location[2] == 0; }))
    {
        ClearBuildingQueue();
        return false;
    }
    NextOffensiveBuildTime = Now + Skills.OffensiveDelayBetweenBuilds * RandomRange(0.8f, 1.2f);
    static int32_t Logged = 0;
    if (Logged++ < 40)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s ramps up at %s %.0f m away, %s (%d pieces)"), *BotName, *NameOf(reinterpret_cast<UObject*>(Target)), Distance / 100.0f,
            bAbove ? L"above it" : L"behind a build", BuildQueue.Descriptors.Num());
    }
    return true;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::ClimbRamp(float Now)
{
#if WITH_SERVER_CODE
    // Up the ramps it just built, straight along them (no navmesh tile has them yet), and it stops short of the top's edge.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || ClimbCells <= 0 || Now >= ClimbEndTime)
    {
        ClimbBridgeLength = 0.0f;
        return false;
    }
    int32_t ForwardX = 0;
    int32_t ForwardY = 0;
    GridAxis(ClimbForward, ForwardX, ForwardY);
    const FVector Forward(static_cast<float>(ForwardX), static_cast<float>(ForwardY), 0.0f);
    const FVector Middle(ClimbCellMinX + BuildingCellSize * 0.5f, ClimbCellMinY + BuildingCellSize * 0.5f, 0.0f);
    const FVector Location = LocationOf(Pawn);
    const FVector FromMiddle(Location.X - Middle.X, Location.Y - Middle.Y, 0.0f);
    const float Along = (FromMiddle | Forward) + BuildingCellSize * 0.5f;
    const FVector Side = FromMiddle - Forward * (FromMiddle | Forward);
    const bool bBridge = ClimbBridgeLength > 0.0f;
    const float Length = bBridge ? ClimbBridgeLength : static_cast<float>(ClimbCells) * BuildingCellSize;
    // Over the bridge: on with where it was going.
    if (bBridge && Along >= Length)
    {
        ClimbBridgeLength = 0.0f;
        ClimbEndTime = 0.0f;
        return false;
    }
    // Pushed off them, or past them.
    if (Along < -150.0f || Along > Length + 50.0f || Side.Size() > BuildingCellSize * 0.5f + 50.0f)
    {
        ClimbEndTime = 0.0f;
        ClimbBridgeLength = 0.0f;
        return false;
    }
    StopMoving();
    if (bBridge || Along < Length - 110.0f)
    {
        FVector Way = Forward - Side * (1.0f / BuildingCellSize);
        Way = Way * (1.0f / Way.Size());
        Pawn->AddMovementInput(Way, 1.0f, false);
    }
    return true;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::Bunker(float Now, AFortPawn* Threat, bool bUnknownThreat, const wchar_t* Reason)
{
#if WITH_SERVER_CODE
    // 21.40's UFortAthenaAIBotEvaluator_Bunker with UFortAthenaAIPerk_Bunker: the bot boxes itself in, four walls on its
    // cell's edges (the one towards the threat first), a cone on top (OddsToUseRoofBuilding) and a ramp inside up to
    // the front wall (OddsToBuildForwardRamp), each piece after the perk's delays (InitialBuildDelay, then
    // SamePieceBuildDelay between walls and DifferentPieceBuildDelay between kinds). It does so as it heals (the
    // evaluator's HealingStatusKey) and, at OddsToBeUsedAgainstUnknownThreat, when an enemy it hadn't seen shoots it;
    // the perk's cooldown keeps it to now and then.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || Now < NextBunkerTime || BuildQueue.Descriptors.Num() > 0 || State != ECoreAthenaBotState::Landed || !Pawn->bCanBeDamaged || Pawn->bIsDBNO
        || Natives::ABuildingActor_InitializeBuildingActorIndex < 0 || Natives::ABuildingActor_PostInitializeSpawnedBuildingActorIndex < 0)
    {
        return false;
    }
    const FCoreAthenaBotBuildingSkills& Skills = AIBotSkills.Building;
    // A failed roll isn't rolled again for a moment (a burst of hits is one chance, not ten).
    NextBunkerTime = Now + (bUnknownThreat ? 3.0f : 1.0f);
    UCharacterMovementComponent* Movement = static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->CharacterMovement;
    if (!Movement || Movement->MovementMode != MoveWalking || FMath::FRand() > (bUnknownThreat ? Skills.OddsToBeUsedAgainstUnknownThreat : Skills.BunkerOddsToActivate))
    {
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    // Towards the threat, the enemy it last saw, or the way it faces.
    FVector Towards = Location + RotateYaw(FVector(1.0f, 0.0f, 0.0f), FacingYaw) * 500.0f;
    if (Threat)
    {
        Towards = LocationOf(Threat);
    }
    else if (LastSeenTarget.Get() && Now - LastTargetInSightTime < 30.0f)
    {
        Towards = LastSeenTargetLocation;
    }
    TArray<FCoreAthenaBotBuildDescriptor> Descriptors = {
        { { 0, 0, 0 }, ECoreOrientedConstructionBuildingType::WallForward },
        { { 0, 0, 0 }, ECoreOrientedConstructionBuildingType::WallLeft },
        { { 0, 0, 0 }, ECoreOrientedConstructionBuildingType::WallRight },
        { { 0, 0, 0 }, ECoreOrientedConstructionBuildingType::WallBack },
    };
    const bool bRamp = FMath::FRand() < Skills.OddsToBuildForwardRamp;
    const bool bRoof = FMath::FRand() < Skills.OddsToUseRoofBuilding;
    if (bRamp)
    {
        Descriptors.Add({ { 0, 0, 0 }, ECoreOrientedConstructionBuildingType::RampForward });
    }
    if (bRoof)
    {
        Descriptors.Add({ { 0, 0, 1 }, ECoreOrientedConstructionBuildingType::Roof });
    }
    if (!StartBuildingQueue(Now, Towards, Descriptors, Skills.InitialBuildDelay, Skills.SamePieceBuildDelay, Skills.SamePieceBuildDelayRandomDeviation, Skills.DifferentPieceBuildDelay,
            Skills.DifferentPieceBuildDelayRandomDeviation, Reason ? Reason : bUnknownThreat ? L"a box (shot by an enemy it hadn't seen)" : L"a box to heal in"))
    {
        return false;
    }
    // A box is three walls at least (a house's wall may be the fourth).
    const int32_t Walls = static_cast<int32_t>(Algo::CountIf(BuildQueue.Descriptors, [](const FCoreAthenaBotBuildDescriptor& Descriptor) { return IsWallPiece(Descriptor.BuildingType); }));
    if (Walls < 3)
    {
        ClearBuildingQueue();
        return false;
    }
    NextBunkerTime = Now + Skills.BunkerCooldownDuration;
    // Under fire it stays in the box a little after the last piece; healing, until the item is used (Heal holds it).
    if (bUnknownThreat)
    {
        HideEndTime = Now + Skills.InitialBuildDelay + static_cast<float>(BuildQueue.Descriptors.Num()) * Skills.DifferentPieceBuildDelay + RandomRange(2.0f, 4.0f);
    }
    static int32_t Logged = 0;
    if (Logged++ < 12)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s builds %s: %d walls%s%s"), *BotName, BuildQueue.Reason, Walls, bRamp ? L", a ramp" : L"", bRoof ? L", a cone" : L"");
    }
    return true;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::StartBuildingQueue(float Now, const FVector& Towards, const TArray<FCoreAthenaBotBuildDescriptor>& Descriptors, float InitialDelay, float SameDelay,
    float SameDeviation, float DifferentDelay, float DifferentDeviation, const wchar_t* Reason, bool bToUnstick, bool bClimb)
{
#if WITH_SERVER_CODE
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || Descriptors.Num() == 0 || IsBuildingRestricted())
    {
        return false;
    }
    // The material it has the most of, as a player picks one for a build.
    const int32_t Kind = static_cast<int32_t>(Algo::MaxElement(Materials) - Materials);
    if (Materials[Kind] < BuildingPieceCostOf(Kind))
    {
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    // The ground under the bot's feet, and the building grid's cell there: every piece of the build is on the grid, as
    // a player's is (a box's walls and roof line up, and with everyone's pieces).
    FVector Ground;
    UObject* GroundActor = nullptr;
    UObject* GroundComponent = nullptr;
    if (!UKismetSystemLibrary::LineTraceSingle(Pawn, FVector(Location.X, Location.Y, Location.Z), FVector(Location.X, Location.Y, Location.Z - 300.0f), 0, false, true, Ground, GroundActor, GroundComponent)
        || (GroundActor && Cast<APawn>(GroundActor)))
    {
        return false;
    }
    FCoreAthenaBotBuildingQueue Queue;
    FVector CellMin;
    if (!GetBuildingGridCell(Manager->GetGameMode() ? Manager->GetGameMode()->GetWorld() : nullptr, FVector(Location.X, Location.Y, Ground.Z + 10.0f), CellMin))
    {
        CellMin = FVector(FMath::FloorToFloat(Location.X / BuildingCellSize) * BuildingCellSize, FMath::FloorToFloat(Location.Y / BuildingCellSize) * BuildingCellSize, Ground.Z);
    }
    Queue.CellMinX = CellMin.X;
    Queue.CellMinY = CellMin.Y;
    Queue.BaseZ = CellMin.Z;
    const FVector Way = Direction2D(Location, Towards);
    Queue.Forward = FMath::Abs(Way.X) >= FMath::Abs(Way.Y) ? (Way.X >= 0.0f ? 0 : 2) : (Way.Y >= 0.0f ? 1 : 3);
    Queue.MaterialKind = Kind;
    Queue.InitialBuildDelay = InitialDelay;
    Queue.SamePieceBuildDelay = SameDelay;
    Queue.SamePieceBuildDelayRandomDeviation = SameDeviation;
    Queue.DifferentPieceBuildDelay = DifferentDelay;
    Queue.DifferentPieceBuildDelayRandomDeviation = DifferentDeviation;
    Queue.Reason = Reason;
    Queue.bToUnstick = bToUnstick;
    Queue.bClimb = bClimb;
    // The pieces whose place is clear now, as many as it can pay for (the placement reads the queue's frame).
    BuildQueue = MoveTemp(Queue);
    TArray<FCoreAthenaBotBuildDescriptor> Clear;
    for (const FCoreAthenaBotBuildDescriptor& Descriptor : Descriptors)
    {
        if ((Clear.Num() + 1) * BuildingPieceCostOf(Kind) > Materials[Kind])
        {
            break;
        }
        if (IsPiecePlaceClear(Descriptor))
        {
            Clear.Add(Descriptor);
        }
    }
    if (Clear.Num() == 0)
    {
        BuildQueue = FCoreAthenaBotBuildingQueue();
        return false;
    }
    BuildQueue.Descriptors = MoveTemp(Clear);
    if (bClimb || bToUnstick)
    {
        // Its own ramps are counted from the first; the last build's are no longer the ones to go up.
        ClimbCells = 0;
        ClimbEndTime = 0.0f;
        ClimbBridgeLength = 0.0f;
    }
    NextBuildPiece = 0;
    LastBuildTime = Now;
    DelayBeforeNextBuildPiece = InitialDelay;
    ++BuildsStarted;
    StopMoving();
    return true;
#else
    return false;
#endif
}

void FCoreAthenaBotController::ClearBuildingQueue()
{
    BuildQueue = FCoreAthenaBotBuildingQueue();
    NextBuildPiece = 0;
    DelayBeforeNextBuildPiece = 0.0f;
}

bool FCoreAthenaBotController::TickBuildingQueue(float Now)
{
#if WITH_SERVER_CODE
    if (BuildQueue.Descriptors.Num() == 0)
    {
        return false;
    }
    // A build ends with the bot down, off its feet (a ramp to go up or a bridge's floor lifts it off them as it appears under it), or out of its
    // cell (pushed, or it had to move).
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UCharacterMovementComponent* Movement = Pawn ? static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->CharacterMovement : nullptr;
    const FVector Location = LocationOf(Pawn);
    if (!Pawn || !Movement || State != ECoreAthenaBotState::Landed || Pawn->bIsDBNO || (Movement->MovementMode != MoveWalking && !BuildQueue.bClimb && !BuildQueue.bToUnstick && BuildQueue.BridgeLength <= 0.0f) || NextBuildPiece >= BuildQueue.Descriptors.Num()
        || Location.X < BuildQueue.CellMinX || Location.X >= BuildQueue.CellMinX + BuildingCellSize || Location.Y < BuildQueue.CellMinY || Location.Y >= BuildQueue.CellMinY + BuildingCellSize)
    {
        ClearBuildingQueue();
        return false;
    }
    // The bot looks the way it builds, as a player aims a piece, also while it steps into place: it backs up to a ramp's
    // low edge rather than turning round to walk there (its facing follows its velocity otherwise), so the ramp goes up
    // where it looks, not behind it (CoreV2 #324: bots stuck in a 1x1 built their stairs behind themselves).
    int32_t ForwardX = 0;
    int32_t ForwardY = 0;
    GridAxis(BuildQueue.Forward, ForwardX, ForwardY);
    FaceTowards(Location + FVector(static_cast<float>(ForwardX), static_cast<float>(ForwardY), 0.0f) * 500.0f, Now, 0.5f);
    // A wall goes up beside the bot, not through it: by its cell's edge, the bot's capsule stuck out of a wall placed
    // there (the piece spawns whatever overlaps it), and players shot it through its own wall (CoreV2 #264). It steps
    // towards the cell's middle first, for a second and a half at most.
    const FCoreAthenaBotBuildDescriptor& Upcoming = BuildQueue.Descriptors[NextBuildPiece];
    FVector WallOrigin;
    float WallYaw = 0.0f;
    if (IsWallPiece(Upcoming.BuildingType) && Now < LastBuildTime + DelayBeforeNextBuildPiece + 1.5f && GetPiecePlacement(Upcoming, WallOrigin, WallYaw))
    {
        const FVector Across = RotateYaw(FVector(0.0f, 1.0f, 0.0f), WallYaw);
        const FVector Along = RotateYaw(FVector(1.0f, 0.0f, 0.0f), WallYaw);
        const float FromWall = FMath::Abs((Location.X - WallOrigin.X) * Across.X + (Location.Y - WallOrigin.Y) * Across.Y);
        const float AlongWall = FMath::Abs((Location.X - WallOrigin.X) * Along.X + (Location.Y - WallOrigin.Y) * Along.Y);
        if (FromWall < BotWallClearance && AlongWall < BuildingCellSize * 0.5f + BotWallClearance)
        {
            MoveTowards(FVector(BuildQueue.CellMinX + BuildingCellSize * 0.5f, BuildQueue.CellMinY + BuildingCellSize * 0.5f, Location.Z), Now, 40.0f);
            return true;
        }
    }
    // A ramp to climb out on goes up under the bot from where it stands: it steps back to the ramp's low edge first (it
    // stood against the hill, under the ramp's high end), for a second and a half at most.
    if ((BuildQueue.bToUnstick || BuildQueue.bClimb) && Upcoming.BuildingType == ECoreOrientedConstructionBuildingType::RampForward && Upcoming.Location[0] == 0 && Upcoming.Location[2] == 0
        && Now < LastBuildTime + DelayBeforeNextBuildPiece + 1.5f)
    {
        int32_t BackX = 0;
        int32_t BackY = 0;
        GridAxis(BuildQueue.Forward, BackX, BackY);
        const FVector LowEnd(BuildQueue.CellMinX + BuildingCellSize * 0.5f - static_cast<float>(BackX) * 160.0f, BuildQueue.CellMinY + BuildingCellSize * 0.5f - static_cast<float>(BackY) * 160.0f, Location.Z);
        if (Dist2D(Location, LowEnd) > 60.0f)
        {
            MoveTowards(LowEnd, Now, 40.0f);
            return true;
        }
    }
    StopMoving();
    if (Now < LastBuildTime + DelayBeforeNextBuildPiece)
    {
        return true;
    }
    const FCoreAthenaBotBuildDescriptor Descriptor = BuildQueue.Descriptors[NextBuildPiece++];
    // Placed only if its place is still clear (someone may have built there meanwhile).
    if (!IsPiecePlaceClear(Descriptor) || !BuildPiece(Descriptor))
    {
        static int32_t LoggedSkipped = 0;
        if (LoggedSkipped++ < 12)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s leaves out a %s of %s (its place isn't clear or it can't pay)"), *BotName, PieceName(Descriptor.BuildingType), BuildQueue.Reason);
        }
        // A bridge with a hole in it leads nowhere.
        if (Descriptor.BuildingType == ECoreOrientedConstructionBuildingType::Floor && Descriptor.Location[0] > 0)
        {
            ClearBuildingQueue();
            return true;
        }
    }
    else if (BuildQueue.BridgeLength > 0.0f && NextBuildPiece >= BuildQueue.Descriptors.Num())
    {
        // The last floor is up: over it (ClimbRamp).
        ClimbCellMinX = BuildQueue.CellMinX;
        ClimbCellMinY = BuildQueue.CellMinY;
        ClimbForward = BuildQueue.Forward;
        ClimbCells = Descriptor.Location[0] + 1;
        ClimbBridgeLength = BuildQueue.BridgeLength;
        ClimbEndTime = Now + 4.0f + 2.0f * static_cast<float>(ClimbCells);
    }
    else if ((BuildQueue.bClimb || BuildQueue.bToUnstick) && Descriptor.BuildingType == ECoreOrientedConstructionBuildingType::RampForward && Descriptor.Location[0] == ClimbCells)
    {
        // A ramp to go up (ClimbRamp), if it goes on from the last one: with one left out below it, the bot would walk off
        // the end.
        ClimbCellMinX = BuildQueue.CellMinX;
        ClimbCellMinY = BuildQueue.CellMinY;
        ClimbForward = BuildQueue.Forward;
        ClimbCells = Descriptor.Location[0] + 1;
        ClimbEndTime = Now + 4.0f + 2.0f * static_cast<float>(ClimbCells);
        // One out of where it is stuck is gone up and off its top end. Left to its path, which doesn't know the ramp yet, the
        // bot went back under it (3.7 log: 14 of a bot's ramps, each time still there 15 s later).
        if (BuildQueue.bToUnstick)
        {
            ClimbBridgeLength = static_cast<float>(ClimbCells) * BuildingCellSize + 50.0f;
        }
    }
    if (NextBuildPiece >= BuildQueue.Descriptors.Num() || Materials[BuildQueue.MaterialKind] < BuildingPieceCostOf(BuildQueue.MaterialKind))
    {
        ClearBuildingQueue();
        return true;
    }
    const bool bSamePiece = IsWallPiece(Descriptor.BuildingType) == IsWallPiece(BuildQueue.Descriptors[NextBuildPiece].BuildingType)
        && (IsWallPiece(Descriptor.BuildingType) || Descriptor.BuildingType == BuildQueue.Descriptors[NextBuildPiece].BuildingType);
    LastBuildTime = Now;
    DelayBeforeNextBuildPiece = bSamePiece ? BuildQueue.SamePieceBuildDelay + RandomRange(-1.0f, 1.0f) * BuildQueue.SamePieceBuildDelayRandomDeviation
                                           : BuildQueue.DifferentPieceBuildDelay + RandomRange(-1.0f, 1.0f) * BuildQueue.DifferentPieceBuildDelayRandomDeviation;
    return true;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::GetPiecePlacement(const FCoreAthenaBotBuildDescriptor& Descriptor, FVector& OutLocation, float& OutYaw) const
{
    // The piece's cell from the origin cell (forward, right, up).
    int32_t ForwardX = 0;
    int32_t ForwardY = 0;
    int32_t RightX = 0;
    int32_t RightY = 0;
    GridAxis(BuildQueue.Forward, ForwardX, ForwardY);
    GridAxis(BuildQueue.Forward + 1, RightX, RightY);
    // Cells from the origin cell's lower corner.
    const float CellX = static_cast<float>(ForwardX * Descriptor.Location[0] + RightX * Descriptor.Location[1]) + BuildQueue.CellMinX / BuildingCellSize;
    const float CellY = static_cast<float>(ForwardY * Descriptor.Location[0] + RightY * Descriptor.Location[1]) + BuildQueue.CellMinY / BuildingCellSize;
    const float Z = BuildQueue.BaseZ + static_cast<float>(Descriptor.Location[2]) * BuildingLevelHeight;
    // The pieces' meshes (3.x's PBW_W1_*): a wall spans 512 along its X, its origin the bottom middle; a ramp (StairW) and
    // a cone (RoofC) span 512 along X and along +Y from their origin, the middle of one edge. The ramp is high at its
    // origin's edge (392) and meets the ground at the far one. A floor spans the same as a cone, 8 under its origin to 16
    // over it (13.00's PBW_W1_Floor).
    if (Descriptor.BuildingType == ECoreOrientedConstructionBuildingType::Roof || Descriptor.BuildingType == ECoreOrientedConstructionBuildingType::Floor)
    {
        OutLocation = FVector((static_cast<float>(CellX) + 0.5f) * BuildingCellSize, static_cast<float>(CellY) * BuildingCellSize, Z);
        OutYaw = 0.0f;
        return true;
    }
    // A wall on the cell's edge on that side; a ramp rising to that edge, its origin there and its +Y back into the cell.
    int32_t SideX = 0;
    int32_t SideY = 0;
    GridAxis(BuildQueue.Forward + PieceAxisOffset(Descriptor.BuildingType), SideX, SideY);
    OutLocation = FVector((static_cast<float>(CellX) + 0.5f + 0.5f * static_cast<float>(SideX)) * BuildingCellSize, (static_cast<float>(CellY) + 0.5f + 0.5f * static_cast<float>(SideY)) * BuildingCellSize, Z);
    if (IsWallPiece(Descriptor.BuildingType))
    {
        OutYaw = SideX != 0 ? 90.0f : 0.0f;
    }
    else
    {
        // Yaw turns +Y to (-sin, cos): pointing it back into the cell, against the side.
        OutYaw = SideX > 0 ? 90.0f : SideX < 0 ? -90.0f : SideY > 0 ? 180.0f : 0.0f;
    }
    return true;
}

bool FCoreAthenaBotController::IsPiecePlaceClear(const FCoreAthenaBotBuildDescriptor& Descriptor) const
{
#if WITH_SERVER_CODE
    AFortPlayerPawnAthena* Pawn = GetPawn();
    FVector Origin;
    float Yaw = 0.0f;
    if (!Pawn || !GetPiecePlacement(Descriptor, Origin, Yaw))
    {
        return false;
    }
    // Its grid slot free, as the structural grid has it for a player's piece: a piece of any material already there
    // keeps it out, whichever way round (CoreV2 #390: a bot's ramp went up inside another of a different material, which
    // the traces above the slope below ran clear of). Its support may still come from the build's earlier pieces (a
    // box's cone on its walls, the upper ramp on the lower), so no support yet doesn't keep it out of the queue; the
    // grid is asked again as it goes up (BuildPiece).
    const EFortStructuralGridQueryResults::Type GridResult =
        QueryStructuralGrid(Pawn, Manager->GetGameMode() ? Manager->GetGameMode()->GetWorld() : nullptr, PieceClassFor(Descriptor.BuildingType, BuildQueue.MaterialKind), Origin, Yaw);
    if (GridResult != EFortStructuralGridQueryResults::CanAdd && GridResult != EFortStructuralGridQueryResults::NoStructuralSupport && GridResult != EFortStructuralGridQueryResults::InvalidActor)
    {
        static int32_t LoggedTaken = 0;
        if (LoggedTaken++ < 12)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s leaves a %s out of %s: the structural grid says %s"), *BotName, PieceName(Descriptor.BuildingType), BuildQueue.Reason, StructuralGridQueryResultName(GridResult));
        }
        return false;
    }
    // Ground under it, a step below the build's at most (not hanging over a drop): under a wall's middle, under a ramp's
    // or a cone's cell centre (half a cell along their +Y from the origin's edge). The grid's level can be partly in
    // the ground (as a player's piece is on a slope), so it is looked for from the level's top down.
    const FVector Probe = IsWallPiece(Descriptor.BuildingType) ? Origin : Origin + RotateYaw(FVector(0.0f, 1.0f, 0.0f), Yaw) * (BuildingCellSize * 0.5f);
    // A piece on the build's own ramp (bClimb) is held up by it; without the grid to ask for its support it stays out.
    const bool bOnOwnRamp = BuildQueue.bClimb && Descriptor.Location[2] > 0;
    // So is a bridge's floor, by the one before it.
    const bool bFloor = Descriptor.BuildingType == ECoreOrientedConstructionBuildingType::Floor;
    if ((bOnOwnRamp || bFloor) && GridResult == EFortStructuralGridQueryResults::InvalidActor)
    {
        return false;
    }
    if (Descriptor.BuildingType != ECoreOrientedConstructionBuildingType::Roof && !bFloor && !bOnOwnRamp)
    {
        FVector Ground;
        UObject* GroundActor = nullptr;
        UObject* GroundComponent = nullptr;
        if (!UKismetSystemLibrary::LineTraceSingle(Pawn, FVector(Probe.X, Probe.Y, Origin.Z + BuildingLevelHeight), FVector(Probe.X, Probe.Y, Origin.Z - 250.0f), 0, false, true, Ground, GroundActor, GroundComponent)
            || (GroundActor && Cast<APawn>(GroundActor)) || (IsWallPiece(Descriptor.BuildingType) && Ground.Z < Origin.Z - MaxWallGroundGap))
        {
            return false;
        }
    }
    // Where the grid can't be asked (before 3.5, whose support system reflects no query), the slot is looked at
    // instead: a ramp or a cone takes its cell's middle, so a piece already in the cell, of any material and whichever
    // way round, is found going down through the middle, from under the level's top to well above its floor. A wall
    // already on the edge is in the way of the traces across it below.
    if (GridResult == EFortStructuralGridQueryResults::InvalidActor && !IsWallPiece(Descriptor.BuildingType))
    {
        FVector Hit;
        UObject* HitActor = nullptr;
        UObject* HitComponent = nullptr;
        if (UKismetSystemLibrary::LineTraceSingle(Pawn, FVector(Probe.X, Probe.Y, Origin.Z + BuildingLevelHeight - 20.0f), FVector(Probe.X, Probe.Y, Origin.Z + 50.0f), 0, false, true, Hit, HitActor, HitComponent)
            && HitActor && Cast<ABuildingSMActor>(HitActor))
        {
            return false;
        }
    }
    // Nothing where it goes (a house's wall, a tree, anyone's piece): traces through its body.
    if (IsWallPiece(Descriptor.BuildingType))
    {
        // Along the edge, short of the corners (a neighbouring wall's thickness), and across it, at knee and head height.
        const FVector Along = RotateYaw(FVector(1.0f, 0.0f, 0.0f), Yaw) * (BuildingCellSize * 0.5f - 40.0f);
        const FVector Across = RotateYaw(FVector(0.0f, 1.0f, 0.0f), Yaw) * 40.0f;
        for (const float Height : { 50.0f, 300.0f })
        {
            const FVector Middle(Origin.X, Origin.Y, Origin.Z + Height);
            if (IsBlocked(Pawn, Middle - Along, Middle + Along) || IsBlocked(Pawn, Middle - Across, Middle + Across))
            {
                return false;
            }
        }
        return true;
    }
    if (Descriptor.BuildingType == ECoreOrientedConstructionBuildingType::RampForward)
    {
        // Above the slope, from the low edge to short of the high one, in the middle and towards both sides. A ramp to
        // climb out on (bToUnstick) may run into the hill it climbs, as a player's ramp up a slope does; a building's piece
        // (a house's, anyone's, a rock) in its way still keeps it out.
        const FVector Back = RotateYaw(FVector(0.0f, 1.0f, 0.0f), Yaw);
        const FVector Side = RotateYaw(FVector(1.0f, 0.0f, 0.0f), Yaw);
        for (const float Offset : { -200.0f, 0.0f, 200.0f })
        {
            const FVector Low = Origin + Back * (BuildingCellSize - 40.0f) + Side * Offset;
            const FVector High = Origin + Back * 60.0f + Side * Offset;
            UObject* Hit = nullptr;
            if (IsBlocked(Pawn, FVector(Low.X, Low.Y, Origin.Z + 60.0f + 376.0f * (40.0f / BuildingCellSize)), FVector(High.X, High.Y, Origin.Z + 60.0f + 376.0f * ((BuildingCellSize - 60.0f) / BuildingCellSize)), &Hit)
                && (!BuildQueue.bToUnstick || !Hit || Cast<ABuildingSMActor>(Hit)))
            {
                return false;
            }
        }
        return true;
    }
    // A cone: across its cell's diagonals, above the walls' tops. A floor: the same, where the bot walks; it may lie in
    // the ground at the edge.
    const float MinX = Probe.X - BuildingCellSize * 0.5f + 40.0f;
    const float MaxX = Probe.X + BuildingCellSize * 0.5f - 40.0f;
    const float MinY = Probe.Y - BuildingCellSize * 0.5f + 40.0f;
    const float MaxY = Probe.Y + BuildingCellSize * 0.5f - 40.0f;
    const float Height = Origin.Z + 60.0f;
    const auto IsDiagonalClear = [&](const FVector& Start, const FVector& End)
    {
        UObject* Hit = nullptr;
        return !IsBlocked(Pawn, Start, End, &Hit) || (bFloor && Hit && !Cast<ABuildingSMActor>(Hit));
    };
    return IsDiagonalClear(FVector(MinX, MinY, Height), FVector(MaxX, MaxY, Height)) && IsDiagonalClear(FVector(MinX, MaxY, Height), FVector(MaxX, MinY, Height));
#else
    return false;
#endif
}

bool FCoreAthenaBotController::IsBuildingRestricted() const
{
#if WITH_SERVER_CODE
    // A player can't build where the game takes build mode away: the controller's build mode check (10.31 0x68A25E0)
    // asks the pawn's IGameplayTagAssetInterface::HasMatchingGameplayTag for Gameplay.Action.Player.BlockBuildMode and
    // refuses build mode while the pawn has it. A gameplay effect grants it, so a bot's pawn has it wherever a player's
    // would.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    static const FName BlockBuildModeTag(L"Gameplay.Action.Player.BlockBuildMode", FNAME_Find);
    if (HasMatchingGameplayTag(reinterpret_cast<AFortPawn*>(Pawn), BlockBuildModeTag))
    {
        return true;
    }
    // ServerCreateBuildingActor's own IsBuildingRestricted: InteractBuild in the game state's globally blocked ability tags.
    static const FName InteractBuildTag(L"Gameplay.Action.Player.InteractBuild", FNAME_Find);
    UWorld* World = Manager->GetGameMode() ? Manager->GetGameMode()->GetWorld() : nullptr;
    AFortGameStateZone* GameState = World && AFortGameStateZone::HasExplicitGloballyBlockedAbilityTags() ? Cast<AFortGameStateZone>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    return GameState && !InteractBuildTag.IsNone() && GameState->ExplicitGloballyBlockedAbilityTags.HasTag(FGameplayTag{ InteractBuildTag });
#else
    return false;
#endif
}

bool FCoreAthenaBotController::BuildPiece(const FCoreAthenaBotBuildDescriptor& Descriptor)
{
#if WITH_SERVER_CODE
    // A player's piece goes through AFortPlayerController::ServerCreateBuildingActor, whose checks (CanAffordTo...,
    // CanPlaceBuildableClassInStructuralGrid) are the player controller's own virtuals; a bot's controller is an
    // AAIController. So the bot's piece asks the structural grid what CanPlaceBuildableClassInStructuralGrid asks it,
    // and is spawned and initialized the way that body does it after its checks (SetMirrored, InitializeBuildingActor,
    // PostInitializeSpawnedBuildingActor), with the bot's team, and the navmesh around it is rebuilt.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UWorld* World = Manager->GetGameMode() ? Manager->GetGameMode()->GetWorld() : nullptr;
    const int32_t Kind = BuildQueue.MaterialKind;
    if (!Pawn || !World || Kind < 0 || Kind > 2 || Materials[Kind] < BuildingPieceCostOf(Kind) || Natives::ABuildingActor_InitializeBuildingActorIndex < 0
        || Natives::ABuildingActor_PostInitializeSpawnedBuildingActorIndex < 0)
    {
        return false;
    }
    // Checked again for each piece: the bot may have moved into a no-build place since the queue started.
    if (IsBuildingRestricted())
    {
        static int32_t LoggedRestricted = 0;
        if (LoggedRestricted++ < 12)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s leaves a %s out of %s: building is restricted where it is"), *BotName, PieceName(Descriptor.BuildingType), BuildQueue.Reason);
        }
        return false;
    }
    UClass* PieceClass = PieceClassFor(Descriptor.BuildingType, Kind);
    FVector Origin;
    float Yaw = 0.0f;
    if (!PieceClass || !GetPiecePlacement(Descriptor, Origin, Yaw))
    {
        return false;
    }
    // Only where the grid would take a player's piece, asked right before the spawn as ServerCreateBuildingActor and
    // AFortAIController::CreateBuildingActor (5.40 0xA28B40) ask it: anything but CanAdd leaves the piece out (a
    // piece already in the slot, or nothing to hold it up). InvalidActor: the grid can't be asked (before 3.5), and
    // IsPiecePlaceClear's look at the slot stands for it.
    const EFortStructuralGridQueryResults::Type GridResult = QueryStructuralGrid(Pawn, World, PieceClass, Origin, Yaw);
    if (GridResult != EFortStructuralGridQueryResults::CanAdd && GridResult != EFortStructuralGridQueryResults::InvalidActor)
    {
        static int32_t LoggedRefused = 0;
        if (LoggedRefused++ < 12)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s leaves a %s out of %s: the structural grid says %s"), *BotName, PieceName(Descriptor.BuildingType), BuildQueue.Reason, StructuralGridQueryResultName(GridResult));
        }
        return false;
    }
    FBotUpdateStep Step(*this, L"build", reinterpret_cast<const UObject*>(PieceClass));
    FActorSpawnParameters SpawnParameters;
    SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    FTransform SpawnTransform;
    SpawnTransform.Rotation = FRotator(0.0f, Yaw, 0.0f).Quaternion();
    SpawnTransform.SetLocation(Origin);
    ABuildingSMActor* Building = Cast<ABuildingSMActor>(World->SpawnActor(PieceClass, &SpawnTransform, SpawnParameters));
    if (!Building)
    {
        return false;
    }
    if (Natives::ABuildingSMActor_SetMirroredIndex >= 0)
    {
        CallVirtual<void>(Building, Natives::ABuildingSMActor_SetMirroredIndex, false);
    }
    AFortPlayerStateAthena* PlayerState = GetPlayerState();
    const int32_t WorldPlayerId = PlayerState ? static_cast<int32_t>(PlayerState->WorldPlayerId) : -1;
    // As a player's piece (MarkPlayerPlaced in FortPlayerControllerBuilding.cpp): a bot has no WorldPlayerId, so the game
    // leaves the bit unset. Without it IsTeamRamp never knew a bot's ramp, and the bots broke their own (3.7 to 10.40 logs:
    // about 60 ramps), and harvested their own pieces.
    if (ABuildingActor::HasPlayerPlaced())
    {
        Building->bPlayerPlaced = true;
    }
    CallVirtual<void>(Building, Natives::ABuildingActor_InitializeBuildingActorIndex, EFortBuildingInitializationReason::Spawned, WorldPlayerId, static_cast<void*>(nullptr), static_cast<void*>(nullptr), false);
    CallVirtual<void>(Building, Natives::ABuildingActor_PostInitializeSpawnedBuildingActorIndex, EFortBuildingInitializationReason::Spawned);
    // The bot's team, as Battle Royale's ScoreBuildingConstruction gives a player's piece theirs (#120): its team can
    // edit it, and its shots and its teammates' pass it as their own.
    if (PlayerState && Building->Team == EFortTeam::GetSpectator())
    {
        Building->SetTeam(PlayerState->TeamIndex);
    }
    // TEMPORARY (#701, bots' pieces editable on 7.40): the team the piece ended up with. Remove once #701 is resolved.
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots (#701): %s (team %d) placed %s: %s"), *BotName, PlayerState ? static_cast<int32_t>(static_cast<uint8_t>(PlayerState->TeamIndex)) : -1,
        *NameOf(reinterpret_cast<UObject*>(Building)), *Building->DescribeTeamsForEditDiagnostic());
    UAthenaNavSystem::AddDirtyArea(Building);
    Materials[Kind] -= BuildingPieceCostOf(Kind);
    SyncSpectatorInventory();
    ++PiecesBuilt;
    static int32_t Logged = 0;
    if (Logged++ < 24)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s builds %s (%s, %d wood, %d stone, %d metal left)"), *BotName, *NameOf(reinterpret_cast<UObject*>(Building)), BuildQueue.Reason, Materials[0], Materials[1], Materials[2]);
    }
    return true;
#else
    return false;
#endif
}

// How much farther a harvest target of this material seems than one of the material the bot lacks most (Core's): wood
// first, for the pieces that go up quickest, and from 100 wood on whichever of stone and metal it has less of.
static float HarvestDistanceFactor(const int32_t (&Materials)[3], int32_t Kind)
{
    if (Materials[0] < 100)
    {
        return Kind == 0 ? 1.0f : 1.6f;
    }
    const int32_t Lacked = Materials[2] < Materials[1] ? 2 : 1;
    return Kind == Lacked ? 1.0f : Kind == 0 ? 2.0f : 1.3f;
}

bool FCoreAthenaBotController::Harvest(float Now)
{
#if WITH_SERVER_CODE
    // Whether a swing damages a building at all, learnt from the first swings of any bot.
    static bool bHarvestWorks = true;
    static int32_t Misses = 0;
    static int32_t Hits = 0;
    static bool bLoggedPath = false;
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!bHarvestWorks || !Pawn)
    {
        return false;
    }
    ABuildingSMActor* Target = HarvestTarget.Get();
    if (Target && (Target->IsPendingKill() || Target->bDestroyed || Target->GetHealth() <= 0.0f))
    {
        StopHarvesting();
        Target = nullptr;
    }
    // Materials: out of a fight, up to a stack of each a player would build with (Core's 🟡 300 in all: Epic's bots
    // have no counterpart; 12.30's AI_skill_phoebe_bot_harvest holds only DelayBetweenHarvest, DeviationTimeBetweenHarvest,
    // HarvestingMaxDistance and WeakSpotHitProbability, and BT_Phoebe_Gameplay no harvest-amount check).
    const int32_t Total = Materials[0] + Materials[1] + Materials[2];
    if (IsFighting(Now) || (!bHarvestToUnstick && Total >= 300))
    {
        if (Target)
        {
            StopHarvesting();
        }
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    if (!Target)
    {
        if (bHarvestToUnstick || Now < NextHarvestSearch)
        {
            bHarvestToUnstick = false;
            return false;
        }
        NextHarvestSearch = Now + 3.0f;
        // A tree, rock, wall or car near the bot: traces around it at waist height, from a new angle each look, those
        // ahead of it before those behind.
        const FVector Ahead = RotateYaw(FVector(1.0f, 0.0f, 0.0f), FacingYaw);
        const float FirstAngle = RandomRange(0.0f, 45.0f);
        float Best = 1e9f;
        SafeLocationCheckInputData SafeLocation;
        PrepareSafeLocationBatchCheck(SafeLocation, Now);
        const FVector Start(Location.X, Location.Y, Location.Z + 20.0f);
        for (int32_t Step = 0; Step < 8; ++Step)
        {
            const FVector Direction = RotateYaw(FVector(1.0f, 0.0f, 0.0f), FirstAngle + 45.0f * static_cast<float>(Step));
            FVector Hit;
            UObject* HitActor = nullptr;
            UObject* HitComponent = nullptr;
            if (!UKismetSystemLibrary::LineTraceSingle(Pawn, Start, Start + Direction * 1500.0f, 0, false, true, Hit, HitActor, HitComponent))
            {
                continue;
            }
            ABuildingSMActor* Building = HitActor ? Cast<ABuildingSMActor>(HitActor) : nullptr;
            const uint8_t Resource = Building ? static_cast<uint8_t>(Building->ResourceType) : 0;
            const int32_t Kind = !Building ? -1 : Resource == EFortResourceType::GetWood() ? 0 : Resource == EFortResourceType::GetStone() ? 1 : Resource == EFortResourceType::GetMetal() ? 2 : -1;
            const bool bHarvestable = Kind >= 0;
            const float Distance = bHarvestable ? Dist2D(Hit, Location) * ((Direction | Ahead) < 0.0f ? 1.6f : 1.0f) * HarvestDistanceFactor(Materials, Kind) : 0.0f;
            // Not a chest or an ammo box: the bot searches those.
            if (bHarvestable && !Cast<ABuildingContainer>(HitActor) && !Building->bPlayerPlaced && !Building->bDestroyed && Building->GetHealth() > 0.0f && !IsUnreachable(Building) && Distance < Best
                && EstimateIfSafeToReachLocationBatch(SafeLocation, Hit))
            {
                Best = Distance;
                Target = Building;
                HarvestPoint = Hit;
            }
        }
        if (!Target)
        {
            return false;
        }
        HarvestTarget = Target;
        HarvestTargetTime = Now;
    }
    if (Now - HarvestTargetTime > (bHarvestToUnstick ? 30.0f : 20.0f))
    {
        MarkUnreachable(Target);
        StopHarvesting();
        return false;
    }
    if (Dist2D(HarvestPoint, Location) > 170.0f)
    {
        MoveTowards(HarvestPoint, Now, 120.0f);
        return true;
    }
    StopMoving();
    FaceTowards(HarvestPoint, Now, 1.0f);
    EquipPickaxe();
    if (Now < NextHarvestSwing)
    {
        return true;
    }
    // At the pickaxe's own rate, as a player holding fire swings (CoreV2 #766: a fixed 0.9 s left a pause after each
    // one-section swing).
    NextHarvestSwing = Now + PickaxeSwingInterval();
    ++Swings;
    // No fire input here (the pawn's PawnStartFire and PawnStopFire, which this did until CoreV2 #389): on 5.30 it starts
    // the pickaxe's own melee ability, whose swing SwingAtBuilding's montage then replaced in the same frame, and the two
    // plays cancelled out for the other players (PlayFireMontage).
    float Damage = 0.0f;
    bHarvestCredited = false;
    const bool bWeakSpot = Target->AllowsWeakSpots() && WeakSpotBuilding.Get() == Target && FMath::FRand() < AIBotSkills.WeakSpotHitProbability;
    const bool bApplied = SwingAtBuilding(Target, Damage, bWeakSpot);
    if (!bApplied || Damage <= 0.0f)
    {
        MarkUnreachable(Target);
        StopHarvesting();
        if (Hits == 0 && ++Misses >= 5)
        {
            bHarvestWorks = false;
            UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: harvesting is off: %d swings at buildings did no damage (the pickaxe's damage effect%s)"), Misses,
                bApplied ? L" applies but its damage execution gives 0" : L" couldn't be applied");
        }
        return false;
    }
    ++Hits;
    WeakSpotBuilding = Target;
    // The materials: the building's own resource spawn (Core's ABuildingSMActor::AttemptSpawnResources, which credits
    // a bot instigator). The game's damage response calls it for a player's hit; when it didn't for the bot's, Core does.
    if (!bHarvestCredited)
    {
        Target->AttemptSpawnResources(Pawn, Damage, bWeakSpot);
    }
    if (!bLoggedPath)
    {
        bLoggedPath = true;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: a pickaxe hit's materials come from %s"), bHarvestCredited ? L"the building's damage response (AttemptSpawnResources)" : L"Core's call of AttemptSpawnResources");
    }
    return true;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::HarvestOnTheWay(float Now)
{
#if WITH_SERVER_CODE
    // Core's best guess at Phoebe's harvesting. Its skill set ships (AI_skill_phoebe_bot_harvest: DelayBetweenHarvest,
    // DeviationTimeBetweenHarvest, HarvestingMaxDistance, WeakSpotHitProbability; 21.40 keeps it as
    // CacheHarvestDigestedSkillSet), but no evaluator or behaviour tree task that reads it was found. Core takes the
    // delay from it; HarvestingMaxDistance's 80 m would need a list of the map's trees and rocks, so it looks 15 m round
    // the bot (eight traces, at most every 3 s) for what is by its way anyway.
    // Core's harvest came last, once no loot, container or teammate was left, so most bots reached their fights with too
    // little to build with (8.51 and 10.40 logs: 35-53% of the status lines under 50 materials).
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || bHarvestToUnstick)
    {
        return false;
    }
    if (HarvestTarget.Get())
    {
        return Harvest(Now);
    }
    // How much is enough grows with the skill (Core's): ten pieces for the weakest, thirty for the best.
    const float Wanted = FMath::Lerp(100.0f, 300.0f, FMath::Clamp(AIBotSkills.SkillLevel / 3000.0f, 0.0f, 1.0f));
    if (Now < NextHarvestTime || Now < DetourUntil || static_cast<float>(Materials[0] + Materials[1] + Materials[2]) >= Wanted || bHeadingForSafeZone || CurrentTarget.Get()
        || CurrentAlertLevel != ECoreAlertLevel::Unaware || Now - LastHurtTime < 8.0f || !HasUsableWeapon())
    {
        return false;
    }
    // A bot on a player's team keeps up with them (StayWithTeam calls it back past 25 m).
    FVector LeashAround;
    float LeashRadius = 0.0f;
    if (GetSquadLeash(LeashAround, LeashRadius) && Dist2D(LastKnownPosition, LeashAround) > 2000.0f)
    {
        return false;
    }
    if (!Harvest(Now) || !HarvestTarget.Get())
    {
        return false;
    }
    ++HarvestsOnTheWay;
    static int32_t Logged = 0;
    if (Logged++ < 40)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s stops by %s %.0f m away for materials (%d wood, %d stone, %d metal, wants %.0f; goal %s)"), *BotName, *NameOf(reinterpret_cast<UObject*>(HarvestTarget.Get())),
            Dist2D(HarvestPoint, LastKnownPosition) / 100.0f, Materials[0], Materials[1], Materials[2], Wanted, GoalName(Goal));
    }
    return true;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::PlayReplicatedMontage(UObject* Montage, float PlayRate, bool bStop)
{
#if WITH_SERVER_CODE
    // How an ability's PlayMontageAndWait reaches other players (UAbilitySystemComponent::PlayMontage): the ability
    // system's replicated montage, FGameplayAbilityRepAnimMontage RepAnimMontageInfo, which each client plays in
    // OnRep_ReplicatedAnimMontage for a pawn it doesn't control, a new montage or a flipped ForcePlayBit starting it.
    // AFortPlayerPawnAthena keeps its own copy (RepAnimMontageInfo, OnRep_ReplicatedAnimMontage) and gets the same.
    // The bot's reload and healing abilities can't run (no inventory owner), so Core sets it as they would.
    static UScriptStruct* RepStruct = FindObject<UScriptStruct>(nullptr, L"/Script/GameplayAbilities.GameplayAbilityRepAnimMontage");
    AFortPlayerPawnAthena* Pawn = GetPawn();
    UObject* AbilitySystem = Pawn ? reinterpret_cast<UObject*>(static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent)) : nullptr;
    if (!RepStruct || !AbilitySystem || (!Montage && !bStop))
    {
        return false;
    }
    const auto Field = [](const wchar_t* Name) { return RepStruct->FindPropertyByName(FName(Name, FNAME_Find)); };
    static UProperty* MontageField = Field(L"AnimMontage");
    static UProperty* RateField = Field(L"PlayRate");
    static UProperty* PositionField = Field(L"Position");
    static UProperty* BlendField = Field(L"BlendTime");
    static UBoolProperty* StoppedField = static_cast<UBoolProperty*>(Field(L"IsStopped"));
    static UBoolProperty* PlayBitField = static_cast<UBoolProperty*>(Field(L"ForcePlayBit"));
    static UBoolProperty* SkipCorrectionField = static_cast<UBoolProperty*>(Field(L"SkipPositionCorrection"));
    if (!MontageField || !RateField || !PositionField || !StoppedField || !PlayBitField)
    {
        return false;
    }
    UProperty* AbilityInfoProperty = AbilitySystem->GetClass()->FindPropertyByName(FName(L"RepAnimMontageInfo", FNAME_Find));
    uint8_t* AbilityInfo = AbilityInfoProperty ? reinterpret_cast<uint8_t*>(AbilitySystem) + AbilityInfoProperty->GetOffset_ForInternal() : nullptr;
    // The game's own way first, as a weapon's equip animation reaches the players (AFortWeapon's equip calls the pawn's
    // PlayAnimMontage): AFortPawn::PlayAnimMontage (4.5 0xF5E240) is UAbilitySystemComponent::PlayMontage (0x58AA00),
    // which sets the ability system's LocalAnimMontageInfo and RepAnimMontageInfo together, and StopAnimMontage
    // (0xF6CC30) is its CurrentMontageStop. Writing RepAnimMontageInfo alone showed nothing once the bot had equipped a
    // weapon (#363): from then on its LocalAnimMontageInfo holds the equip montage, and the ability system's tick
    // (UAbilitySystemComponent::TickComponent, 0x591890, AnimMontage_UpdateReplicatedData 0x5619A0 on the server)
    // copies that montage back over RepAnimMontageInfo before the frame replicates. The pawn's copy follows the
    // ability system's when the pawn replicates (AFortPlayerPawnAthena, 0xAA5300).
    if (bStop)
    {
        static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->StopAnimMontage(nullptr);
    }
    else if (static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->PlayAnimMontage(Montage, PlayRate > 0.0f ? PlayRate : 1.0f) > 0.0f && AbilityInfo && *reinterpret_cast<UObject**>(AbilityInfo + MontageField->GetOffset_ForInternal()) == Montage)
    {
        // A montage Core wrote before skips the clients' position and next-section corrections; PlayMontage leaves the
        // flag as it found it.
        if (SkipCorrectionField)
        {
            SkipCorrectionField->SetPropertyValue_InContainer(AbilityInfo, false);
        }
        Pawn->ForceNetUpdate();
        static int32_t LoggedGame = 0;
        if (LoggedGame++ < 6)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s plays %s for the players (the pawn's PlayAnimMontage)"), *BotName, *NameOf(Montage));
        }
        return true;
    }
    // Where the game's way doesn't replicate it (no anim instance on the server, or a pawn whose PlayAnimMontage
    // doesn't go through its ability system): the replicated records as an ability's montage fills them.
    int32_t Written = 0;
    for (UObject* Owner : { AbilitySystem, reinterpret_cast<UObject*>(Pawn) })
    {
        UProperty* Property = Owner->GetClass()->FindPropertyByName(FName(L"RepAnimMontageInfo", FNAME_Find));
        if (!Property)
        {
            continue;
        }
        uint8_t* Info = reinterpret_cast<uint8_t*>(Owner) + Property->GetOffset_ForInternal();
        if (bStop)
        {
            StoppedField->SetPropertyValue_InContainer(Info, true);
        }
        else
        {
            *reinterpret_cast<UObject**>(Info + MontageField->GetOffset_ForInternal()) = Montage;
            *reinterpret_cast<float*>(Info + RateField->GetOffset_ForInternal()) = PlayRate > 0.0f ? PlayRate : 1.0f;
            *reinterpret_cast<float*>(Info + PositionField->GetOffset_ForInternal()) = 0.0f;
            if (BlendField)
            {
                *reinterpret_cast<float*>(Info + BlendField->GetOffset_ForInternal()) = 0.25f;
            }
            StoppedField->SetPropertyValue_InContainer(Info, false);
            PlayBitField->SetPropertyValue_InContainer(Info, !PlayBitField->GetPropertyValue_InContainer(Info));
            if (SkipCorrectionField)
            {
                SkipCorrectionField->SetPropertyValue_InContainer(Info, true);
            }
        }
        ++Written;
    }
    static int32_t Logged = 0;
    if (!bStop && Logged++ < 6)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s plays %s for the players (%d replicated montage records)"), *BotName, *NameOf(Montage), Written);
    }
    return Written > 0;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::IsDBNO() const
{
    AFortPlayerPawnAthena* Pawn = GetPawn();
    return Pawn && Pawn->bIsDBNO;
}

bool FCoreAthenaBotController::CanGoDBNO() const
{
    // Battle Royale's DBNO (GAB_AthenaDBNO): in a team playlist a player whose teammate is still up goes down instead of
    // out; a team all down is eliminated. The teammate is the game's (FCoreAthenaBotManager::HasStandingTeammate), so a
    // bot Core's damage knocks and one a player's knocks go down alike. And only where the game mode would knock a player
    // down (its DBNO check, which the player pawn's knock asks): 6.31's Team Rumble has none while its players respawn
    // (NotWhenRespawning), so a bot there is out at once, as a player is.
    if (Manager->GetTeamSize() <= 1 || !IsAlive() || IsDBNO() || !Manager->HasStandingTeammate(this))
    {
        return false;
    }
    AFortGameModeAthena* GameMode = Manager->GetGameMode();
    return !GameMode || GameMode->GetDBNOEnabled(GetPlayerState());
}

// A row of AthenaGameData (/Game/Athena/Balance/DataTables/AthenaGameData), the curve table the DBNO abilities and
// effects read (Default.DBNO.InitialHealth, BleedDamage, BleedTick), or Default when it hasn't the row.
static float AthenaGameDataValue(const wchar_t* Row, float Default)
{
    return CurveTableValue(L"/Game/Athena/Balance/DataTables/AthenaGameData.AthenaGameData", Row, Default);
}

// GE_Athena_DBNO_Start heals a downed pawn to Default.DBNO.InitialHealth; GE_Athena_DBNO_Bleed takes
// Default.DBNO.BleedDamage every Default.DBNO.BleedTick s.
// A playlist's game data can replace the rows (13.30: Mash's ReviveHealth 100, Beagles' BleedDamage 0), and one process
// serves many matches: they are read once per world, as its bots first ask for them.
struct FDBNOValues
{
    float InitialHealth = 100.0f;
    float BleedDamage = 1.0f;
    float BleedTick = 1.0f;
    float ReviveHealth = 30.0f;
};

static const FDBNOValues& GetDBNOValues()
{
    static FDBNOValues Values;
    static TWeakObjectPtr<UWorld> ValuesWorld;
    UWorld* const World = GWorld;
    if (!World || ValuesWorld.Get() != World)
    {
        ValuesWorld = World;
        Values.InitialHealth = FMath::Max(AthenaGameDataValue(L"Default.DBNO.InitialHealth", 100.0f), 1.0f);
        Values.BleedDamage = AthenaGameDataValue(L"Default.DBNO.BleedDamage", 1.0f);
        Values.BleedTick = FMath::Max(AthenaGameDataValue(L"Default.DBNO.BleedTick", 1.0f), 0.1f);
        Values.ReviveHealth = AthenaGameDataValue(L"Default.DBNO.ReviveHealth", 30.0f);
    }
    return Values;
}

// GAB_AthenaDBNO is active on the pawn (it applies the bleed, GE_Athena_DBNO_Bleed, and removes it as it ends).
static bool HasDBNOAbilityActive(AFortPlayerPawnAthena* Pawn)
{
    UAbilitySystemComponent* AbilitySystem = Pawn ? static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent) : nullptr;
    static UClass* DBNOAbility = KeepLoaded(LoadObject<UClass>(nullptr, L"/Game/Abilities/NPC/Generic/GAB_AthenaDBNO.GAB_AthenaDBNO_C"));
    FGameplayAbilitySpec* Spec = AbilitySystem && DBNOAbility ? AbilitySystem->FindAbilitySpecFromClass(DBNOAbility) : nullptr;
    return Spec && Spec->ActiveCount > 0;
}

// UAbilitySystemBlueprintLibrary::SendGameplayEventToActor, with the payload's instigator.
static bool SendGameplayEvent(AActor* Actor, const wchar_t* Tag, UObject* Instigator)
{
    static UFunction* Send = FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary:SendGameplayEventToActor");
    static UClass* LibraryClass = FindObject<UClass>(nullptr, L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary");
    static UScriptStruct* PayloadStruct = FindObject<UScriptStruct>(nullptr, L"/Script/GameplayAbilities.GameplayEventData");
    static UProperty* InstigatorProperty = PayloadStruct ? PayloadStruct->FindPropertyByName(FName(L"Instigator", FNAME_Find)) : nullptr;
    static UProperty* TargetProperty = PayloadStruct ? PayloadStruct->FindPropertyByName(FName(L"Target", FNAME_Find)) : nullptr;
    UObject* Library = LibraryClass ? LibraryClass->GetDefaultObject() : nullptr;
    const FName TagName(Tag, FNAME_Find);
    Reflection::FParams Params(Send, true);
    uint8_t* Payload = static_cast<uint8_t*>(Params.GetAddress(L"Payload"));
    if (!Library || TagName.IsNone() || !Payload || !Params.Set(L"Actor", Actor) || !Params.Set(L"EventTag", FGameplayTag{ TagName }))
    {
        return false;
    }
    if (InstigatorProperty)
    {
        *reinterpret_cast<UObject**>(Payload + InstigatorProperty->GetOffset_ForInternal()) = Instigator;
    }
    if (TargetProperty)
    {
        *reinterpret_cast<UObject**>(Payload + TargetProperty->GetOffset_ForInternal()) = reinterpret_cast<UObject*>(Actor);
    }
    return Params.Call(Library);
}

void FCoreAthenaBotController::EnterDBNO(AFortPlayerStateAthena* InDowner, float Now, const FGameplayTagContainer& DamageTags)
{
#if WITH_SERVER_CODE
    // Down, not out: the pawn's bIsDBNO (replicated: clients show it crawling, with its DBNO icon), its DBNO health
    // (AthenaGameData Default.DBNO.InitialHealth), the box teammates revive through, and the game's own DBNO ability,
    // GAB_AthenaDBNO, which a player's death event (Event.Damage.DiedAthena) triggers: its montage (DBNO_Athena_Intro), its
    // start effect and its bleed effect (GE_Athena_DBNO_Bleed). The native damage response that sends that event for a
    // player doesn't run for a bot's Core-made hit, so Core sends it.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || Pawn->bIsDBNO)
    {
        return;
    }
    Pawn->bIsDBNO = true;
    Pawn->SetHealth(GetDBNOValues().InitialHealth);
    if (Natives::AFortPlayerPawn_UpdateDBNOInteractCollision)
    {
        Natives::AFortPlayerPawn_UpdateDBNOInteractCollision(reinterpret_cast<AFortPawn*>(Pawn));
    }
    UAbilitySystemComponent* AbilitySystem = static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent);
    static UClass* DBNOAbility = KeepLoaded(LoadObject<UClass>(nullptr, L"/Game/Abilities/NPC/Generic/GAB_AthenaDBNO.GAB_AthenaDBNO_C"));
    bool bAbility = false;
    if (AbilitySystem && DBNOAbility && DBNOAbility->IsChildOf(UGameplayAbility::StaticClass()))
    {
        GiveAbility(AbilitySystem, DBNOAbility);
        AController* DownerController = InDowner ? Cast<AController>(reinterpret_cast<UObject*>(InDowner->GetOwner())) : nullptr;
        bAbility = SendGameplayEvent(reinterpret_cast<AActor*>(Pawn), L"Event.Damage.DiedAthena", reinterpret_cast<UObject*>(DownerController));
    }
    // The knock's death report, as the pawn's DBNO handling stores a player's (1.10 0x4528F0): DeathCause from the hit's
    // damage tags (ToDeathCause, not DBNO), bDBNO, the downer's player state as Killer. Its OnRep_DeathInfo (1.10
    // 0x4878B0) writes the kill feed's "knocked out ... with a shotgun" line from them. Only on builds whose death report
    // is these fields alone (no bInitialized, before 4.5); later ones store it whole and feed the squad bar from it.
    AFortPlayerStateAthena* PlayerState = GetPlayerState();
    if (PlayerState && AFortPlayerStateAthena::HasEliminator() && !FDeathInfo::HasInitialized() && AFortPlayerStateAthena::HasToDeathCause())
    {
        FDeathInfo& DeathInfo = PlayerState->DeathInfo;
        DeathInfo.DeathCause = AFortPlayerStateAthena::ToDeathCause(Pawn, DamageTags, false);
        DeathInfo.bDBNO = true;
        DeathInfo.FinisherOrDowner = InDowner && InDowner != PlayerState ? InDowner : nullptr;
        if (FDeathInfo::HasDistance())
        {
            DeathInfo.Distance = 0.0f;
        }
        PlayerState->ForceNetUpdate();
    }
    // The server part of the pawn's StartDBNO, which a player's knock runs after the build's: what drops on DBNO.
    Pawn->StartDBNO();
    OnEnteredDBNO(InDowner, Now, true);
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is down (DBNO)%s, %.0f health, the DBNO ability %s"), *BotName, *(InDowner ? L", knocked by " + InDowner->GetPlayerName() : FString()),
        Pawn->GetHealth(), bAbility ? L"triggered" : L"not triggered");
#endif
}

void FCoreAthenaBotController::OnEnteredDBNO(AFortPlayerStateAthena* InDowner, float Now, bool bHealed)
{
#if WITH_SERVER_CODE
    // Down by Core's knock (EnterDBNO, which gave the pawn its DBNO health) or the game's (a player's hit: Tick finds the
    // pawn DBNO at the knock's 0 health, the DBNO ability's start effect heals it a moment later): the bot stops what it
    // was doing and starts bleeding.
    StopFiring();
    CancelReload();
    CancelHeal();
    if (HarvestTarget.Get())
    {
        StopHarvesting();
    }
    StopMoving();
    EmoteUntil = 0.0f;
    EndReviveInteraction();
    ReviveTarget = nullptr;
    RevivePlayer = nullptr;
    ReviveDoneAt = 0.0f;
    Downer = InDowner;
    DBNOStartedAt = Now;
    bDBNOHealed = bHealed;
    NextBleedTime = Now + GetDBNOValues().BleedTick;
    AFortPlayerPawnAthena* Pawn = GetPawn();
    LastDBNOHealth = Pawn ? Pawn->GetHealth() : 0.0f;
    ++TimesDowned;
#endif
}

void FCoreAthenaBotController::Downed(float Now)
{
#if WITH_SERVER_CODE
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn)
    {
        return;
    }
    StopFiring();
    // The team all down: eliminated (the last one knocked is everyone's finisher). A teammate standing anywhere on the
    // team keeps the bot down, as the game's DBNO handling counts one; it crawls to the nearest of its squad.
    const bool bTeammateUp = Manager->HasStandingTeammate(this);
    bool bHasNearest = false;
    FVector Nearest;
    float NearestDistance = 1e9f;
    const FVector Location = LocationOf(Pawn);
    const auto Consider = [&](const FVector& Other)
    {
        const float Distance = Dist2D(Other, Location);
        if (Distance < NearestDistance)
        {
            NearestDistance = Distance;
            Nearest = Other;
            bHasNearest = true;
        }
    };
    for (FCoreAthenaBotController* Teammate : Manager->TeammatesOf(this))
    {
        if (Teammate->GetState() == ECoreAthenaBotState::Landed && !Teammate->IsDBNO())
        {
            Consider(LocationOf(Teammate->GetPawn()));
        }
    }
    // A bot on a player's team: a player teammate standing is one to crawl to (their revive is the game's own, through
    // the downed pawn's DBNO interaction; Tick notices the bot is up).
    for (AFortPlayerPawnAthena* Player : Manager->PlayerTeammatesOf(this))
    {
        if (!Player->bIsDBNO)
        {
            Consider(LocationOf(Player));
        }
    }
    AFortPlayerStateAthena* Finisher = Downer.Get();
    const auto Eliminate = [this, Pawn, Finisher](const wchar_t* Reason, const wchar_t* Why)
    {
        AController* Killer = Finisher ? Cast<AController>(reinterpret_cast<UObject*>(Finisher->GetOwner())) : nullptr;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is eliminated while down (%s)"), *BotName, Why);
        Pawn->SetHealth(1.0f);
        Pawn->ForceKillWithReason(FGameplayTag{ FName(Reason, FNAME_Find) }, Killer, Killer ? reinterpret_cast<AActor*>(static_cast<APawn*>(Killer->Pawn)) : nullptr);
    };
    // The DBNO health: a pawn the game downed is at the knock's 0 health until GAB_AthenaDBNO's start effect
    // (GE_Athena_DBNO_Start, after the ability's 0.01 s delay) heals it to Default.DBNO.InitialHealth; that 0 isn't a
    // bleed-out (#248: bots knocked by players were eliminated the moment they went down). Core heals it the same when
    // the ability hasn't within half a second.
    if (!bDBNOHealed)
    {
        if (Pawn->GetHealth() > 0.5f)
        {
            bDBNOHealed = true;
        }
        else if (Now - DBNOStartedAt < 0.5f)
        {
            StopMoving();
            return;
        }
        else
        {
            Pawn->SetHealth(GetDBNOValues().InitialHealth);
            bDBNOHealed = true;
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s had no DBNO health from the game's DBNO ability, Core gives it %.0f"), *BotName, Pawn->GetHealth());
        }
        LastDBNOHealth = Pawn->GetHealth();
        NextBleedTime = Now + GetDBNOValues().BleedTick;
    }
    if (!bTeammateUp)
    {
        Eliminate(L"Gameplay.Damage.DBNOBleedOut", L"no teammate left standing");
        return;
    }
    // Bleeding: GE_Athena_DBNO_Bleed (AthenaGameData Default.DBNO.BleedDamage every Default.DBNO.BleedTick s) while the
    // DBNO ability that applied it is active (the effect pauses while a player revives the pawn,
    // Gameplay.Status.DBNOBeingRevived). Core bleeds the pawn the same only without the ability, when its health hasn't
    // moved.
    if (Now >= NextBleedTime)
    {
        const float BleedDamage = GetDBNOValues().BleedDamage;
        const float BleedTick = GetDBNOValues().BleedTick;
        NextBleedTime = Now + BleedTick;
        const float Health = Pawn->GetHealth();
        const bool bCoreBleeds = !HasDBNOAbilityActive(Pawn) && Health >= LastDBNOHealth - 0.01f && Health > 0.0f;
        if (bCoreBleeds)
        {
            Pawn->SetHealth(Health - BleedDamage);
        }
        static int32_t LoggedBleeds = 0;
        if (LoggedBleeds < 12)
        {
            ++LoggedBleeds;
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s bleeds while down: %.0f -> %.0f (%s, %.1f every %.1f s)"), *BotName, LastDBNOHealth, Pawn->GetHealth(),
                bCoreBleeds ? L"Core's bleed" : L"the game's bleed or a hit", BleedDamage, BleedTick);
        }
        LastDBNOHealth = Pawn->GetHealth();
    }
    if (Pawn->GetHealth() <= 0.5f)
    {
        Eliminate(L"Gameplay.Damage.DBNOBleedOut", L"bled out");
        return;
    }
    // Crawling to the nearest teammate standing, who comes to revive it.
    if (bHasNearest && NearestDistance > 250.0f)
    {
        MoveTowards(Nearest, Now, 200.0f);
    }
    else
    {
        StopMoving();
    }
#endif
}

ABuildingActor* FCoreAthenaBotController::GetRebootTarget(float Now) const
{
    // One it left for a fight or a heal is anyone's again.
    return IsAlive() && !IsDBNO() && LastRebootPursuit > 0.0f && Now - LastRebootPursuit < 3.0f ? RebootTarget.Get() : nullptr;
}

UFortItemDefinition* FCoreAthenaBotController::ChooseItemToShare(AFortPlayerPawnAthena* Player, int32_t& OutCount, int32_t& OutWeaponIndex)
{
    OutCount = 0;
    OutWeaponIndex = -1;
#if WITH_SERVER_CODE
    AFortPlayerPawnAthena* const Pawn = GetPawn();
    AFortPlayerControllerAthena* const Controller = Player ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(static_cast<AController*>(static_cast<APawn*>(Player)->Controller))) : nullptr;
    AFortInventory* const Inventory = Controller ? static_cast<AFortInventory*>(Controller->WorldInventory) : nullptr;
    if (!Pawn || !Inventory)
    {
        return nullptr;
    }
    const auto CanDrop = [](UFortItemDefinition* Definition, int32_t Count)
    {
        UFortWorldItemDefinition* const WorldDefinition = Cast<UFortWorldItemDefinition>(Definition);
        return WorldDefinition && WorldDefinition->bCanBeDropped && !WorldDefinition->ShouldDestroyOnDrop(Count);
    };
    const auto Restores = [](AFortPlayerPawnAthena* Who, const FCoreAthenaBotConsumable& Info, float& OutHealth, float& OutShield)
    {
        OutHealth = Info.Health > 0.0f ? FMath::Max(FMath::Min(Info.HealthCap, Who->GetMaxHealth()) - Who->GetHealth(), 0.0f) : 0.0f;
        OutShield = Info.Shield > 0.0f ? FMath::Max(FMath::Min(Info.ShieldCap, Who->GetMaxShield()) - Who->GetShield(), 0.0f) : 0.0f;
    };
    // Core's guess at when a player asks their squad: health under 75, shield under 50.
    const bool bNeedsHealth = Player->GetHealth() < 75.0f;
    const bool bNeedsShield = Player->GetShield() < 50.0f;
    const auto Helps = [&](const FCoreAthenaBotConsumable& Info)
    {
        float Health = 0.0f;
        float Shield = 0.0f;
        Restores(Player, Info, Health, Shield);
        return (bNeedsHealth && Health > 5.0f) || (bNeedsShield && Shield > 5.0f);
    };
    // What the player holds: a gun with ammo, healing that helps now, and the ammo their guns are short of.
    bool bHasGun = false;
    bool bHasHealing = false;
    TArray<const FCoreAthenaBotWeapon*> ShortOfAmmo;
    for (UFortWorldItem* Item : static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances)
    {
        FFortItemEntry* const Entry = Item ? &static_cast<FFortItemEntry&>(Item->ItemEntry) : nullptr;
        UFortItemDefinition* const Definition = Entry ? static_cast<UFortItemDefinition*>(Entry->ItemDefinition) : nullptr;
        UFortWeaponItemDefinition* const WeaponDefinition = Definition ? Cast<UFortWeaponItemDefinition>(Definition) : nullptr;
        if (!WeaponDefinition)
        {
            continue;
        }
        if (const FCoreAthenaBotConsumable* Info = GetConsumableInfo(Definition))
        {
            bHasHealing |= Helps(*Info);
            continue;
        }
        if (GetThrowableInfo(Definition) || !IsFightingWeapon(WeaponDefinition))
        {
            continue;
        }
        const FCoreAthenaBotWeapon& Info = GetWeaponInfo(WeaponDefinition);
        if (!Info.AmmoDefinition || Info.AmmoDefinition == Definition || Info.ClipSize <= 0)
        {
            continue;
        }
        const int32_t Reserve = Inventory->GetItemQuantity(Info.AmmoDefinition);
        bHasGun |= static_cast<int32_t>(Entry->LoadedAmmo) + Reserve > 0;
        if (Reserve < Info.ClipSize && !(AFortPlayerController::HasInfiniteAmmoFlag() && Controller->bInfiniteAmmo))
        {
            ShortOfAmmo.Add(&Info);
        }
    }
    const bool bFull = Inventory->IsBackpackFull();
    // A gun: the least rare of those it isn't holding, while another with ammo stays with it.
    if (!bHasGun && !bFull)
    {
        int32_t Usable = 0;
        for (int32_t Index = 0; Index < WeaponList.Num(); ++Index)
        {
            const FCoreAthenaBotWeapon& Weapon = WeaponList[Index];
            if (!HasAmmoFor(Weapon))
            {
                continue;
            }
            ++Usable;
            if (Index != EquippedIndex && !Weapon.bInfiniteAmmo && CanDrop(Weapon.WeaponDefinition, 1) && (OutWeaponIndex < 0 || Weapon.Rarity < WeaponList[OutWeaponIndex].Rarity))
            {
                OutWeaponIndex = Index;
            }
        }
        if (Usable >= 2 && OutWeaponIndex >= 0)
        {
            OutCount = 1;
            return WeaponList[OutWeaponIndex].WeaponDefinition;
        }
        OutWeaponIndex = -1;
    }
    // Healing: as many as the player can use now; the bot keeps one of what would still do something for itself.
    if ((bNeedsHealth || bNeedsShield) && !bHasHealing && !bFull)
    {
        for (const TPair<UFortItemDefinition*, int32_t>& Held : Consumables)
        {
            const FCoreAthenaBotConsumable* const Info = GetConsumableInfo(Held.Key);
            if (!Info || !Helps(*Info))
            {
                continue;
            }
            float Health = 0.0f;
            float Shield = 0.0f;
            Restores(Pawn, *Info, Health, Shield);
            const int32_t Spare = Health > 5.0f || Shield > 5.0f ? Held.Value - 1 : Held.Value;
            Restores(Player, *Info, Health, Shield);
            const float Uses = FMath::Max(Info->Health > 0.0f ? Health / Info->Health : 0.0f, Info->Shield > 0.0f ? Shield / Info->Shield : 0.0f);
            const int32_t Count = FMath::Min(Spare, FMath::Max(FMath::CeilToInt(Uses), 1));
            if (Count > 0 && CanDrop(Held.Key, Count))
            {
                OutCount = Count;
                return Held.Key;
            }
        }
    }
    // Ammo: two magazines, past the two the bot keeps for each gun of its own that takes it.
    for (const FCoreAthenaBotWeapon* Short : ShortOfAmmo)
    {
        int32_t Spare = FindHeldCount(Ammo, Short->AmmoDefinition);
        for (const FCoreAthenaBotWeapon& Weapon : WeaponList)
        {
            Spare -= Weapon.AmmoDefinition == Short->AmmoDefinition ? Weapon.ClipSize * 2 : 0;
        }
        const int32_t Count = FMath::Min(Spare, Short->ClipSize * 2);
        if (Count > 0 && Count * 2 >= Short->ClipSize && CanDrop(Short->AmmoDefinition, Count))
        {
            OutCount = Count;
            return Short->AmmoDefinition;
        }
    }
#endif
    return nullptr;
}

bool FCoreAthenaBotController::ShareWithTeammate(float Now)
{
#if WITH_SERVER_CODE
    // Core's: Phoebe has nothing like it. As a squadmate does, through the same drop as every other item of the bot's.
    // Only loot is shared: where the playlist's mutators hand out weapons, each of them reaches the bot through
    // GiveGrantedItem, whether it had room for it or not. That leaves out Gun Game and Swap, whose mutators
    // answer ShouldHaveInfiniteAmmo for a player's weapon; another mutator that answers it isn't asked.
    AFortPlayerPawnAthena* const Pawn = GetPawn();
    if (!Pawn || State != ECoreAthenaBotState::Landed || !bOnPlayersTeam || bPlaylistGivesWeapons || IsInCombat(Now) || IsUnderThreat(Now) || bHeadingForSafeZone)
    {
        SharePlayer = nullptr;
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    const auto IsNear = [&](AFortPlayerPawnAthena* Player)
    {
        const FVector Where = LocationOf(Player);
        return !Player->bIsDBNO && !Player->bIsDying && !Player->bIsSkydiving && !Player->bIsParachuteOpen && !Player->GetVehicleActor()
            && Dist2D(Where, Location) < 1500.0f && FMath::Abs(Where.Z - Location.Z) < 250.0f && !Manager->IsBehindBarrier(Location, Where);
    };
    AFortPlayerPawnAthena* Player = SharePlayer.Get();
    int32_t Count = 0;
    int32_t WeaponIndex = -1;
    if (!Player)
    {
        if (Now < NextShareCheck)
        {
            return false;
        }
        NextShareCheck = Now + 1.0f;
        // One thing a minute for each player from the whole squad, and nothing more for three while the last one still
        // lies there.
        const TArray<FCoreAthenaBotController*> Teammates = Manager->TeammatesOf(this);
        const auto IsServed = [Now](const FCoreAthenaBotController* Bot, AFortPlayerPawnAthena* Candidate)
        {
            const AFortPickup* const Last = Bot->LastSharedPickup.Get();
            return (Bot->SharePlayer.Get() == Candidate && Now - Bot->ShareStartTime < 8.0f)
                || (Bot->LastSharedPlayer.Get() == Candidate && Now - Bot->LastSharedTime < (Last && !Last->bPickedUp ? 180.0f : 60.0f));
        };
        for (AFortPlayerPawnAthena* Candidate : Manager->PlayerTeammatesOf(this))
        {
            if (IsNear(Candidate) && !IsServed(this, Candidate)
                && !Algo::AnyOf(Teammates, [&](const FCoreAthenaBotController* Bot) { return IsServed(Bot, Candidate); })
                && ChooseItemToShare(Candidate, Count, WeaponIndex))
            {
                Player = Candidate;
                break;
            }
        }
        if (!Player)
        {
            return false;
        }
        SharePlayer = Player;
        ShareStartTime = Now;
    }
    // Chosen again each time: the player may have found one, or the bot used its own.
    UFortItemDefinition* const Definition = IsNear(Player) ? ChooseItemToShare(Player, Count, WeaponIndex) : nullptr;
    if (!Definition || Now - ShareStartTime > 8.0f)
    {
        SharePlayer = nullptr;
        NextShareCheck = Now + 15.0f;
        return false;
    }
    const FVector PlayerLocation = LocationOf(Player);
    FaceTowards(PlayerLocation, Now, 1.0f);
    if (Dist2D(PlayerLocation, Location) > 250.0f)
    {
        MoveTowards(PlayerLocation, Now, 200.0f);
        return true;
    }
    StopMoving();
    SharePlayer = nullptr;
    // Its own drop isn't loot for the squad's bots. The item leaves the bot only once its pickup is there.
    const auto Give = [&](UFortItemDefinition* Item, int32_t ItemCount, int32_t LoadedAmmo)
    {
        AFortPickup* const Pickup = DropItem(Item, ItemCount, LoadedAmmo);
        MarkUnreachable(Pickup);
        for (FCoreAthenaBotController* Teammate : Manager->TeammatesOf(this))
        {
            Teammate->MarkUnreachable(Pickup);
        }
        return Pickup;
    };
    const auto Take = [](TMap<UFortItemDefinition*, int32_t>& Counts, UFortItemDefinition* Item, int32_t Taken)
    {
        if ((HeldCount(Counts, Item) -= Taken) <= 0)
        {
            Counts.Remove(Item);
        }
    };
    if (WeaponIndex >= 0)
    {
        const FCoreAthenaBotWeapon Weapon = WeaponList[WeaponIndex];
        LastSharedPickup = Give(Weapon.WeaponDefinition, 1, Weapon.LoadedAmmo);
        if (!LastSharedPickup.Get())
        {
            NextShareCheck = Now + 15.0f;
            return false;
        }
        CancelReload();
        WeaponList.RemoveAt(WeaponIndex);
        EquippedIndex -= EquippedIndex > WeaponIndex ? 1 : 0;
        // With its ammo: half of it when another gun of the bot's takes the same.
        const int32_t Held = FindHeldCount(Ammo, Weapon.AmmoDefinition);
        const bool bShared = Algo::AnyOf(WeaponList, [&](const FCoreAthenaBotWeapon& Other) { return Other.AmmoDefinition == Weapon.AmmoDefinition; });
        if (const int32_t Rounds = bShared ? Held / 2 : Held; Rounds > 0 && Give(Weapon.AmmoDefinition, Rounds, 0))
        {
            Take(Ammo, Weapon.AmmoDefinition, Rounds);
        }
    }
    else
    {
        LastSharedPickup = Give(Definition, Count, 0);
        if (!LastSharedPickup.Get())
        {
            NextShareCheck = Now + 15.0f;
            return false;
        }
        Take(Consumables.Contains(Definition) ? Consumables : Ammo, Definition, Count);
    }
    LastSharedPlayer = Player;
    LastSharedTime = Now;
    SyncSpectatorInventory();
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s drops %d %s for its teammate %s"), *BotName, Count, *NameOf(Definition), *NameOf(reinterpret_cast<UObject*>(Player)));
    return true;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::RebootTeammate(float Now)
{
#if WITH_SERVER_CODE
    // Core's: these builds' own bots don't exist, and a player whose squad was all bots could never be rebooted. A player's
    // steps: the card, then holding interact at a van that isn't in use or on cooldown.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || !bOnPlayersTeam || IsUnderThreat(Now) || !ABuildingGameplayActorSpawnMachine::CanBotsReboot())
    {
        RebootDoneAt = 0.0f;
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    if (Now - LastRebootPursuit > 0.5f)
    {
        // Back from something else: the interaction starts over.
        RebootDoneAt = 0.0f;
        RebootClosest = 1e9f;
        RebootClosestTime = Now;
    }
    if (Now >= NextRebootCheck)
    {
        NextRebootCheck = Now + 1.0f;
        const TArray<AFortPlayerControllerAthena*> Eliminated = Manager->EliminatedPlayerTeammatesOf(this);
        AFortPlayerControllerAthena* CollectedPlayer = nullptr;
        for (AFortPlayerControllerAthena* Player : Eliminated)
        {
            UAthenaResurrectionComponent* const Component = static_cast<UAthenaResurrectionComponent*>(static_cast<UObject*>(Player->ResurrectionComponent));
            if (Component && Component->PlayerIdsForResurrection.Num() > 0)
            {
                CollectedPlayer = Player;
            }
        }
        const TArray<FCoreAthenaBotController*> Teammates = Manager->TeammatesOf(this);
        ABuildingActor* const Previous = RebootTarget.Get();
        ABuildingActor* Target = nullptr;
        bool bTargetIsVan = false;
        float Best = 1e9f;
        SafeLocationCheckInputData SafeLocation;
        PrepareSafeLocationBatchCheck(SafeLocation, Now);
        // The nearest one it can get to ahead of the storm; the one it is on its way to stays its target.
        const auto Consider = [&](ABuildingActor* Candidate, bool bVan, float MaxDistance)
        {
            if (Candidate->IsPendingKill() || IsUnreachable(Candidate) || Algo::AnyOf(Teammates, [&](const FCoreAthenaBotController* Teammate)
            {
                ABuildingActor* const Taken = Teammate->GetRebootTarget(Now);
                return Taken && (Taken == Candidate || (bVan && reinterpret_cast<UObject*>(Taken)->IsA(ABuildingGameplayActorSpawnMachine::StaticClass())));
            }))
            {
                return;
            }
            const FVector Place = LocationOf(Candidate);
            const float Distance = Candidate == Previous ? 0.0f : Dist2D(Place, Location);
            if (Distance < Best && Distance < MaxDistance && EstimateIfSafeToReachLocationBatch(SafeLocation, Place))
            {
                Best = Distance;
                Target = Candidate;
                bTargetIsVan = bVan;
            }
        };
        if (Eliminated.Num() > 0)
        {
            // A card stays 90 s (Default.SCMachine.PickupLife): not one over 300 m away.
            for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(Pawn, ABuildingGameplayActorSpawnChip::StaticClass()))
            {
                ABuildingGameplayActorSpawnChip* const Card = static_cast<ABuildingGameplayActorSpawnChip*>(Actor);
                // The Blueprint's bAllowInteract: once the card shows, a moment after the elimination.
                if (Card && Eliminated.Contains(static_cast<AFortPlayerControllerAthena*>(Card->OwnerPlayerController)) && BoolOf(reinterpret_cast<const UObject*>(Card), L"bAllowInteract"))
                {
                    Consider(Card, false, 30000.0f);
                }
            }
        }
        // The van once no card is left to fetch.
        if (!Target && CollectedPlayer)
        {
            static const uint8_t WaitingForUse = ESpawnMachineState::GetWaitingForUse();
            for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(Pawn, ABuildingGameplayActorSpawnMachine::StaticClass()))
            {
                ABuildingGameplayActorSpawnMachine* const Van = static_cast<ABuildingGameplayActorSpawnMachine*>(Actor);
                if (Van && static_cast<uint8_t>(Van->SpawnMachineState) == WaitingForUse)
                {
                    Consider(Van, true, 1e9f);
                }
            }
        }
        if (Target != Previous)
        {
            RebootDoneAt = 0.0f;
            RebootClosest = 1e9f;
            RebootClosestTime = Now;
            if (Target)
            {
                UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s goes for %s %.0f m away"), *BotName, bTargetIsVan ? L"a Reboot Van" : L"a teammate's Reboot Card", Best / 100.0f);
            }
        }
        RebootTarget = Target;
        RebootPlayer = bTargetIsVan ? CollectedPlayer : nullptr;
    }
    ABuildingActor* const Target = RebootTarget.Get();
    if (!Target || Target->IsPendingKill())
    {
        return false;
    }
    LastRebootPursuit = Now;
    const bool bVan = reinterpret_cast<UObject*>(Target)->IsA(ABuildingGameplayActorSpawnMachine::StaticClass());
    const FVector TargetLocation = LocationOf(Target);
    const float Distance = Dist2D(TargetLocation, Location);
    // The van's sides are up to 3 m from its middle.
    if (Distance > (bVan ? 400.0f : 200.0f) || FMath::Abs(TargetLocation.Z - Location.Z) > 250.0f)
    {
        RebootDoneAt = 0.0f;
        // Getting no closer for 20 s: given up, as GoForObjectivePickup does.
        if (Distance < RebootClosest - 300.0f)
        {
            RebootClosest = Distance;
            RebootClosestTime = Now;
        }
        else if (Now - RebootClosestTime > 20.0f)
        {
            MarkUnreachable(Target);
            RebootTarget = nullptr;
            NextRebootCheck = 0.0f;
            return false;
        }
        MoveTowards(TargetLocation, Now, 50.0f);
        return true;
    }
    StopMoving();
    FaceTowards(TargetLocation, Now, 1.0f);
    RebootClosestTime = Now;
    if (RebootDoneAt <= 0.0f)
    {
        // The rows' values on 10.40 (Default.SCMachine.InteractTime and PickupInteractTime) are the build's; else 10 s and 1 s.
        RebootDoneAt = Now + InteractionTimeOf(reinterpret_cast<const UObject*>(Target), bVan ? 10.0f : 1.0f);
        return true;
    }
    if (Now < RebootDoneAt)
    {
        return true;
    }
    RebootDoneAt = 0.0f;
    AFortPlayerControllerAthena* const Player = RebootPlayer.Get();
    const bool bDone = bVan ? Player && static_cast<ABuildingGameplayActorSpawnMachine*>(Target)->RebootByBot(reinterpret_cast<AFortPawn*>(Pawn), Player)
        : Target->ServerOnAttemptInteract(reinterpret_cast<AFortPawn*>(Pawn), true);
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s %s%s"), *BotName, bVan ? L"starts a Reboot Van for its team" : L"picks up a teammate's Reboot Card", bDone ? L"" : L" (refused)");
    if (!bDone)
    {
        MarkUnreachable(Target);
    }
    RebootTarget = nullptr;
    NextRebootCheck = Now + 1.0f;
    return true;
#else
    return false;
#endif
}

AFortPlayerPawnAthena* FCoreAthenaBotController::GetReviveTargetPawn() const
{
    return ReviveTarget ? ReviveTarget->GetPawn() : RevivePlayer.Get();
}

bool FCoreAthenaBotController::IsBeingRevivedByOther(AFortPlayerPawnAthena* Downed) const
{
#if WITH_SERVER_CODE
    // 21.40's DBNORevivingActorsCount with a ReviveTarget that isn't the bot's own.
    for (const FCoreAthenaBotController* Teammate : Manager->TeammatesOf(this))
    {
        if (Teammate->IsReviving() && Teammate->GetReviveTargetPawn() == Downed)
        {
            return true;
        }
    }
    // A player's revive. The count alone isn't enough: a reviver who left the match may not have been taken off it.
    if (Downed && AFortPlayerPawnAthena::HasDBNORevivalStacking() && static_cast<uint8_t>(Downed->DBNORevivalStacking) > 0)
    {
        for (AFortPlayerPawnAthena* Player : Manager->PlayerTeammatesOf(this))
        {
            if (Player != Downed && !Player->bIsDBNO && (LocationOf(Player) - LocationOf(Downed)).Size() < 400.0f)
            {
                return true;
            }
        }
    }
#endif
    return false;
}

bool FCoreAthenaBotController::CanReviveInStorm(AFortPlayerPawnAthena* Downed, float Now) const
{
#if WITH_SERVER_CODE
    // Core's rule: a player goes out for a squadmate when they can be back before the storm has taken too much.
    AFortPlayerPawnAthena* const Pawn = GetPawn();
    SafeLocationCheckInputData Data;
    PrepareSafeLocationBatchCheck(Data, Now);
    if (!Pawn || !Downed || !Downed->bIsDBNO || Downed->bIsDying || Downed->IsPendingKill() || !Data.bHasSafeZone)
    {
        return false;
    }
    const FVector DownedLocation = LocationOf(Downed);
    const float DownedFromCenter = Dist2D(DownedLocation, Data.CurrentCenter);
    if (DownedFromCenter <= Data.CurrentRadius && Dist2D(Data.CurrentLocation, Data.CurrentCenter) <= Data.CurrentRadius)
    {
        return false;
    }
    // An enemy it knows of near either of them (IsUnderThreat has the ones close by in sight).
    const bool bEnemyNear = LastSeenTarget.Get() && !LastSeenTarget.Get()->bIsDying && Now - LastTargetInSightTime < 30.0f
        && (Dist2D(LastSeenTargetLocation, DownedLocation) < 5000.0f || Dist2D(LastSeenTargetLocation, Data.CurrentLocation) < 5000.0f);
    // Its own revive counts in the pawn's DBNORevivalStacking too, so with a player beside them it would read as the player's.
    const bool bRevivingIt = IsReviving() && RevivePlayer.Get() == Downed;
    if (IsUnderThreat(Now) || bEnemyNear || Now - LastHurtTime < 10.0f || (!bRevivingIt && IsBeingRevivedByOther(Downed)))
    {
        return false;
    }
    for (const FCoreAthenaBotController* Teammate : Manager->TeammatesOf(this))
    {
        if (Teammate->GetReviveTargetPawn() == Downed && !Teammate->IsDBNO() && !Teammate->IsUnderThreat(Now))
        {
            return false;
        }
    }
    const float ReviveTime = bRevivingIt ? FMath::Max(ReviveDoneAt - Now, 0.0f)
        : FMath::Max(NumberOf(reinterpret_cast<UObject*>(Downed), L"ReviveFromDBNOTime", 10.0f), 1.0f);
    const float There = (DownedLocation - Data.CurrentLocation).Size() / Data.Speed;
    // Back into the circle as it is, or into the next one where the storm moves before then or leaves no time to go on in.
    float Back = FMath::Max(DownedFromCenter - Data.CurrentRadius, 0.0f) / Data.Speed;
    FVector Center = Data.CurrentCenter;
    float Radius = Data.CurrentRadius;
    const FVector BackAt = DownedFromCenter > Data.CurrentRadius ? Data.CurrentCenter + Direction2D(Data.CurrentCenter, DownedLocation) * Data.CurrentRadius : DownedLocation;
    const float OnToNext = FMath::Max(Dist2D(BackAt, Data.NextCenter) - Data.NextRadius * 0.9f, 0.0f) / Data.Speed;
    if (There + ReviveTime + Back > Data.TimeToStartShrink || There + ReviveTime + Back + OnToNext + SafeZoneSpareTime > Data.TimeToFinishShrink)
    {
        Center = Data.NextCenter;
        Radius = Data.NextRadius;
        Back = FMath::Max(Dist2D(DownedLocation, Center) - Radius, 0.0f) / Data.Speed;
    }
    // The next phase's storm takes more.
    if (There + ReviveTime + Back > Data.TimeToFinishShrink)
    {
        return false;
    }
    // The part of the way there outside that circle: no longer than the way back from there.
    const float ThereInStorm = Dist2D(Data.CurrentLocation, Center) > Radius ? There : FMath::Min(There, Back);
    const float Lost = Manager->GetStormDamagePerSecond(Pawn) * (ThereInStorm + ReviveTime + Back);
    // The downed player bleeds until the revive starts, and the storm takes their health too.
    const float Bleed = FMath::Max(GetDBNOValues().BleedDamage, 0.01f) / GetDBNOValues().BleedTick;
    const float DownedLost = Bleed * (IsReviving() ? 0.0f : There) + Manager->GetStormDamagePerSecond(Downed) * (There + ReviveTime);
    // 25 health to spare to set out, 10 to go on: it doesn't turn back over a few steps' difference 🟡.
    return Pawn->GetHealth() > Lost + (RevivePlayer.Get() == Downed ? 10.0f : 25.0f) && Downed->GetHealth() > DownedLost;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::ReviveInStorm(float Now)
{
#if WITH_SERVER_CODE
    if (ReviveTarget || Manager->GetTeamSize() <= 1)
    {
        return false;
    }
    AFortPlayerPawnAthena* Downed = RevivePlayer.Get();
    if (!Downed)
    {
        float Best = 1e9f;
        for (AFortPlayerPawnAthena* Player : Manager->PlayerTeammatesOf(this))
        {
            const float Distance = Player->bIsDBNO ? Dist2D(LocationOf(Player), LastKnownPosition) : 1e9f;
            if (Distance < Best && CanReviveInStorm(Player, Now))
            {
                Best = Distance;
                Downed = Player;
            }
        }
        if (!Downed)
        {
            return false;
        }
        CancelHeal();
        RevivePlayer = Downed;
        ReviveDoneAt = 0.0f;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s goes into the storm for %s, %.0f m away (%.0f health, the storm takes %.1f a second)"), *BotName, *NameOf(Downed), Best / 100.0f,
            GetPawn()->GetHealth(), Manager->GetStormDamagePerSecond(GetPawn()));
    }
    else if (!CanReviveInStorm(Downed, Now))
    {
        // Up, dead, an enemy about, or no longer worth it: ReviveTeammate ends a revive under way. One out of the storm is
        // ReviveTeammate's own, in its turn.
        FVector Center;
        float Radius = 0.0f;
        if (Manager->GetCurrentSafeZone(Center, Radius) && (Dist2D(LastKnownPosition, Center) > Radius || Dist2D(LocationOf(Downed), Center) > Radius))
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s gives up going into the storm for %s"), *BotName, *NameOf(Downed));
            EndReviveInteraction();
            RevivePlayer = nullptr;
            ReviveDoneAt = 0.0f;
        }
        return false;
    }
    return ReviveTeammate(Now);
#else
    return false;
#endif
}

bool FCoreAthenaBotController::ReviveTeammate(float Now)
{
#if WITH_SERVER_CODE
    // 21.40's UFortAthenaAIBotEvaluator_Revive (Evaluate 0x1535e1fc0, FindBestAllyToRevive 0x1535ecda0): the nearest downed
    // squadmate nobody else is reviving, however far, that the bot can get to ahead of the storm (IsOkToReachLocation).
    // Out of a fight, it stands by it for the pawn's ReviveFromDBNOTime, then the game's own revive
    // (AFortPlayerPawn::ReviveFromDBNO, BlueprintAuthorityOnly; Core's restored one where the build strips it).
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || Manager->GetTeamSize() <= 1)
    {
        return false;
    }
    // The downed teammate: a bot (ReviveTarget), or a player (RevivePlayer) for a bot on a player's team.
    FCoreAthenaBotController* Target = ReviveTarget;
    AFortPlayerPawnAthena* PlayerTarget = Target ? nullptr : RevivePlayer.Get();
    // A revive is safe: no enemy in sight and nobody shooting at the bot, and neither of them in the storm (the bot
    // goes for the circle first; the downed teammate crawls after it), but for a player it can get out of there alive for.
    FVector StormCenter;
    float StormRadius = 0.0f;
    const bool bHasStorm = Manager->GetCurrentSafeZone(StormCenter, StormRadius);
    const auto InStorm = [&](AFortPlayerPawnAthena* Someone)
    {
        return bHasStorm && Someone && Dist2D(LocationOf(Someone), StormCenter) > StormRadius;
    };
    const auto TargetPawn = [&]() { return Target ? Target->GetPawn() : PlayerTarget; };
    const auto TargetName = [&]() { return Target ? Target->GetBotName() : PlayerTarget ? NameOf(PlayerTarget) : FString(); };
    const bool bThreat = IsUnderThreat(Now) || (CurrentTarget.Get() && bHasVisualLineOfSightOnTarget)
        || ((InStorm(Pawn) || InStorm(TargetPawn())) && !(PlayerTarget && CanReviveInStorm(PlayerTarget, Now)));
    const bool bTargetValid = (Target ? Target->IsAlive() && Target->IsDBNO() && Target->GetPawn()
        : PlayerTarget && PlayerTarget->bIsDBNO && !PlayerTarget->bIsDying && !PlayerTarget->IsPendingKill()) && (IsReviving() || !IsBeingRevivedByOther(TargetPawn()));
    if (!bTargetValid || bThreat)
    {
        if ((Target || PlayerTarget) && ReviveDoneAt > 0.0f)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s stops reviving %s"), *BotName, *TargetName());
        }
        EndReviveInteraction();
        ReviveTarget = nullptr;
        RevivePlayer = nullptr;
        ReviveDoneAt = 0.0f;
        Target = nullptr;
        PlayerTarget = nullptr;
        if (bThreat)
        {
            return false;
        }
    }
    const FVector Location = LocationOf(Pawn);
    if (!Target && !PlayerTarget)
    {
        float Best = 1e9f;
        // Farther than 60 m, one it reaches before it has bled out (Epic's bots set off all the same).
        const float BleedPerSecond = FMath::Max(GetDBNOValues().BleedDamage, 0.01f) / GetDBNOValues().BleedTick;
        const auto DistanceTo = [&](AFortPlayerPawnAthena* Downed)
        {
            if (!Downed || !Downed->bIsDBNO || InStorm(Downed))
            {
                return 1e9f;
            }
            const float Distance = Dist2D(LocationOf(Downed), Location);
            const bool bInTime = Distance < 6000.0f || Distance / 500.0f < Downed->GetHealth() / BleedPerSecond;
            return bInTime && IsOkToReachLocation(LocationOf(Downed), Now) && !IsBeingRevivedByOther(Downed) ? Distance : 1e9f;
        };
        for (FCoreAthenaBotController* Teammate : Manager->TeammatesOf(this))
        {
            const float Distance = DistanceTo(Teammate->GetPawn());
            if (Distance < Best)
            {
                Best = Distance;
                Target = Teammate;
            }
        }
        // A bot on a player's team revives its downed player teammates too.
        for (AFortPlayerPawnAthena* Player : Manager->PlayerTeammatesOf(this))
        {
            const float Distance = DistanceTo(Player);
            if (Distance < Best)
            {
                Best = Distance;
                Target = nullptr;
                PlayerTarget = Player;
            }
        }
        if (!Target && !PlayerTarget)
        {
            return false;
        }
        ReviveTarget = Target;
        RevivePlayer = PlayerTarget;
        ReviveDoneAt = 0.0f;
        // An item it was using is put away: used standing still, it stayed in its hands on the run there, and its time ran on.
        CancelHeal();
    }
    AFortPlayerPawnAthena* Downed = TargetPawn();
    const FVector DownedLocation = LocationOf(Downed);
    // The interaction's reach counts height too: a teammate downed 60 m below at the foot of a drop (10.40's Pressure
    // Plant pit, CoreV2 #815) was within 180 uu across of the bots on the catwalk above it, and they revived it from
    // there. Half a building level of height still covers a slope or a step.
    if (Dist2D(DownedLocation, Location) > 180.0f || FMath::Abs(DownedLocation.Z - Location.Z) > 200.0f)
    {
        // Out of the interaction's reach (the downed pawn crawled off, or the bot was pushed): it starts over there.
        if (ReviveDoneAt > 0.0f)
        {
            EndReviveInteraction();
        }
        ReviveDoneAt = 0.0f;
        MoveTowards(DownedLocation, Now, 120.0f);
        return true;
    }
    StopMoving();
    FaceTowards(DownedLocation, Now, 1.0f);
    // With an enemy about a moment ago it boxes the two of them in first (Core's: Epic's bunker evaluator does so for a
    // heal), once for a downed teammate, and only where both are in one building cell, so that no wall goes between them.
    if (ReviveDoneAt <= 0.0f && ReviveBoxPawn.Get() != Downed)
    {
        ReviveBoxPawn = Downed;
        UWorld* World = Manager->GetGameMode() ? Manager->GetGameMode()->GetWorld() : nullptr;
        FVector OwnCell;
        FVector DownedCell;
        const bool bRecentEnemy = !InStorm(Pawn) && (Now - LastHurtTime < 30.0f || (LastSeenTarget.Get() && Now - LastTargetInSightTime < 30.0f));
        if (bRecentEnemy && GetBuildingGridCell(World, Location, OwnCell) && GetBuildingGridCell(World, FVector(DownedLocation.X, DownedLocation.Y, Location.Z), DownedCell)
            && Dist2D(OwnCell, DownedCell) < 10.0f && Bunker(Now, nullptr, false, L"a box to revive in"))
        {
            return true;
        }
    }
    if (ReviveDoneAt <= 0.0f)
    {
        // A player holds the interaction with the downed pawn: hands busy, no gun up, no reload or heal under way. The
        // interaction's start is the game's ServerDBNOReviveStarted: the downed pawn's revive cue and tag (its "being
        // revived" animation, the bleed paused), as for a player's revive (CoreV2 #287: the bots reloaded and looked
        // about as they revived, and no revive showed).
        StopFiring();
        SetTargeting(false);
        CancelReload();
        CancelHeal();
        BeginReviveInteraction(Downed);
        const float ReviveTime = NumberOf(reinterpret_cast<UObject*>(Downed), L"ReviveFromDBNOTime", 10.0f);
        ReviveDoneAt = Now + FMath::Max(ReviveTime, 1.0f);
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s revives %s (%.0f s, %s)"), *BotName, *TargetName(), ReviveTime,
            ReviveInteractionPawn.Get() ? L"the game's revive interaction" : L"no revive interaction in this build");
        return true;
    }
    if (Now < ReviveDoneAt)
    {
        return true;
    }
    ReviveTarget = nullptr;
    RevivePlayer = nullptr;
    ReviveDoneAt = 0.0f;
    static UFunction* Revive = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerPawn:ReviveFromDBNO");
    Reflection::FParams Params(Revive, true);
    AAIController* Reviver = Controller.Get();
    if (Revive && Params.Set(L"EventInstigator", reinterpret_cast<AController*>(Reviver)))
    {
        Params.Call(reinterpret_cast<UObject*>(Downed));
    }
    const bool bNative = !Downed->bIsDBNO;
    if (!bNative)
    {
        // The game's revive refused the AI controller (CanReviveFromDBNO): Core gets the pawn up as the revive effect
        // would (GE_Athena_Revive: AthenaGameData Default.DBNO.ReviveHealth), and ends its DBNO ability.
        const float ReviveHealth = GetDBNOValues().ReviveHealth;
        Downed->bIsDBNO = false;
        Downed->SetHealth(FMath::Max(ReviveHealth, 1.0f));
        if (Natives::AFortPlayerPawn_UpdateDBNOInteractCollision)
        {
            Natives::AFortPlayerPawn_UpdateDBNOInteractCollision(reinterpret_cast<AFortPawn*>(Downed));
        }
        SendGameplayEvent(reinterpret_cast<AActor*>(Downed), L"Event.RevivedAthena", reinterpret_cast<UObject*>(Reviver));
        UAbilitySystemComponent* AbilitySystem = static_cast<UAbilitySystemComponent*>(Downed->AbilitySystemComponent);
        const FName DBNOTag(L"Gameplay.Action.Player.DBNOAthena", FNAME_Find);
        if (AbilitySystem && !DBNOTag.IsNone() && Natives::UAbilitySystemComponent_CancelAbilities)
        {
            FGameplayTagContainer Tags;
            Tags.GameplayTags.Add(FGameplayTag{ DBNOTag });
            Natives::UAbilitySystemComponent_CancelAbilities(AbilitySystem, &Tags, nullptr, nullptr);
        }
        // From 6.00 a player's squad shows them down from their player state's death info, which the game's knock (the
        // pawn's StartDBNO) stores: cleared as the restored revive clears a player's (CoreV2 #425).
        AFortPlayerStateAthena* DownedState = AFortPlayerStateAthena::HasDeathInfoSquadStates() ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Downed->PlayerState))) : nullptr;
        if (DownedState && DownedState->DeathInfo.bDBNO)
        {
            DownedState->ClearDeathInfo();
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's death info cleared (bDBNO %s), its squad no longer sees it down"), *TargetName(), DownedState->DeathInfo.bDBNO ? L"true" : L"false");
        }
    }
    // Up: out of its "being revived" state, as AFortPlayerPawnAthena's ServerReviveFromDBNO ends it after a player's.
    EndReviveInteraction();
    if (Target)
    {
        Target->OnRevived();
    }
    ++Revives;
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s revived %s (%s), %.0f health"), *BotName, *TargetName(), bNative ? L"the game's ReviveFromDBNO" : L"Core's, the game's refused", Downed->GetHealth());
    return true;
#else
    return false;
#endif
}

// The slot of an AFortPlayerControllerAthena RPC's _Implementation (from its exec), or -1 where the build lacks it or
// strips it to the shared stub.
static int32_t AthenaControllerImplementationIndex(const wchar_t* Path)
{
    UFunction* Function = FindObject<UFunction>(nullptr, Path);
    const int32_t Index = Function ? Finder::ImplementationIndex(Function) : -1;
    UClass* Class = Index >= 0 ? AFortPlayerControllerAthena::StaticClass() : nullptr;
    UObject* Default = Class ? Class->GetDefaultObject(false) : nullptr;
    void** VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    return VTable && VTable[Index] && !Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])) ? Index : -1;
}

// What the pawn's ability system replicates as its montage (RepAnimMontageInfo: the montage, its ForcePlayBit and
// IsStopped), for the log.
static FString DescribeReplicatedMontage(AFortPlayerPawnAthena* Pawn)
{
    static UScriptStruct* RepStruct = FindObject<UScriptStruct>(nullptr, L"/Script/GameplayAbilities.GameplayAbilityRepAnimMontage");
    UObject* AbilitySystem = Pawn ? reinterpret_cast<UObject*>(static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent)) : nullptr;
    UProperty* InfoProperty = AbilitySystem ? AbilitySystem->GetClass()->FindPropertyByName(FName(L"RepAnimMontageInfo", FNAME_Find)) : nullptr;
    UProperty* MontageField = RepStruct ? RepStruct->FindPropertyByName(FName(L"AnimMontage", FNAME_Find)) : nullptr;
    UBoolProperty* PlayBitField = RepStruct ? static_cast<UBoolProperty*>(RepStruct->FindPropertyByName(FName(L"ForcePlayBit", FNAME_Find))) : nullptr;
    UBoolProperty* StoppedField = RepStruct ? static_cast<UBoolProperty*>(RepStruct->FindPropertyByName(FName(L"IsStopped", FNAME_Find))) : nullptr;
    if (!InfoProperty || !MontageField || !PlayBitField || !StoppedField)
    {
        return L"no replicated montage";
    }
    const uint8_t* Info = reinterpret_cast<const uint8_t*>(AbilitySystem) + InfoProperty->GetOffset_ForInternal();
    return FString::Printf(L"%s (ForcePlayBit %d%s)", *NameOf(*reinterpret_cast<UObject* const*>(Info + MontageField->GetOffset_ForInternal())),
        PlayBitField->GetPropertyValue_InContainer(const_cast<uint8_t*>(Info)) ? 1 : 0, StoppedField->GetPropertyValue_InContainer(const_cast<uint8_t*>(Info)) ? L", stopped" : L"");
}

void FCoreAthenaBotController::BeginReviveInteraction(AFortPlayerPawnAthena* Downed)
{
#if WITH_SERVER_CODE
    // A player's revive starts as their controller's long interaction with the downed pawn (AFortPlayerController, 5.40
    // 0x11E5B70): after OnStartLongInteract (PlayerPawn_Athena's skips nothing for a downed pawn) the pawn's interaction
    // animation, AFortPlayerPawn::StartItemInteractionAbility: GA_DefaultPlayer_InteractSearch and its looping Search
    // montage, which the server's activation of that ability replicates to every other client (CoreV2 #393: a reviving
    // bot showed nothing, as it never activated it). The bot's controller is local to the server, so the ability runs
    // here as a listen server's own player's does. Its montage is the only one played this frame: the reload's and the
    // heal's were cancelled first, and EndReviveInteraction just ended the last one's ability.
    //
    // Then AFortPlayerControllerAthena's part (0xC39C40) sends ServerDBNOReviveStarted for a downed pawn:
    // ServerDBNOReviveStarted_Implementation (3.5.1 0xA2CF00, 4.1 0xA6D140): the pawn's DBNORevivalStacking goes
    // up, and with the first reviver its ability system gets Gameplay.Status.DBNOBeingRevived (which pauses its bleed)
    // and the replicated GameplayCue.Athena.Player.BeingRevivedFromDBNO (its revive animation and effect on every
    // client). The body reads nothing of the controller it runs on but its player state, for the reviver's squad status;
    // a bot's controller is an AAIController, so it runs on the class default, as Core's restored ServerReviveFromDBNO
    // runs ServerDBNOReviveInterrupted (that status is left out).
    static const int32_t Index = AthenaControllerImplementationIndex(L"/Script/FortniteGame.FortPlayerControllerAthena:ServerDBNOReviveStarted");
    EndReviveInteraction();
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || !Downed || !Downed->bIsDBNO)
    {
        return;
    }
    // The ability system refuses the activation while the pawn's ability tags are blocked (seen on 5.40 as
    // Activate.Failed.Tags.Blocked), as it would a player's: the revive then goes on without the animation.
    const FString MontageBefore = DescribeReplicatedMontage(Pawn);
    bReviveInteractionAbility = Pawn->StartItemInteractionAbility();
    static int32_t Logged = 0;
    if (Logged++ < 8)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's revive %s its interaction ability (Gameplay.Action.Player.InteractSearch): the replicated montage %s -> %s"), *BotName,
            bReviveInteractionAbility ? L"activated" : L"didn't activate", *MontageBefore, *DescribeReplicatedMontage(Pawn));
    }
    UClass* Class = AFortPlayerControllerAthena::StaticClass();
    UObject* Default = Class ? Class->GetDefaultObject(false) : nullptr;
    if (Index < 0 || !Default || !AFortPlayerPawnAthena::HasDBNORevivalStacking())
    {
        return;
    }
    CallVirtual<void>(reinterpret_cast<AFortPlayerControllerAthena*>(Default), Index, Downed);
    ReviveInteractionPawn = Downed;
#endif
}

void FCoreAthenaBotController::EndReviveInteraction()
{
#if WITH_SERVER_CODE
    // The interaction let go of or completed: the controller's long-interaction end (5.40 0x11A80B0) ends the pawn's
    // animation, AFortPlayerPawn::StopItemInteractionAbility, which cancels the search ability and stops its montage.
    if (bReviveInteractionAbility)
    {
        bReviveInteractionAbility = false;
        if (AFortPlayerPawnAthena* Pawn = GetPawn())
        {
            Pawn->StopItemInteractionAbility();
            static int32_t Logged = 0;
            if (Logged++ < 6)
            {
                UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's revive interaction ends: the replicated montage is %s"), *BotName, *DescribeReplicatedMontage(Pawn));
            }
        }
    }
    // ServerDBNOReviveInterrupted_Implementation (3.5.1 0xA2CE10): one reviver fewer, and with the last one gone the tag
    // and the cue come off. Its count is a byte taken down unchecked, so it is only called on a pawn the bot is counted
    // on.
    static const int32_t Index = AthenaControllerImplementationIndex(L"/Script/FortniteGame.FortPlayerControllerAthena:ServerDBNOReviveInterrupted");
    AFortPlayerPawnAthena* Downed = ReviveInteractionPawn.Get();
    ReviveInteractionPawn = nullptr;
    UClass* Class = AFortPlayerControllerAthena::StaticClass();
    UObject* Default = Class ? Class->GetDefaultObject(false) : nullptr;
    if (!Downed || Downed->IsPendingKill() || Index < 0 || !Default || static_cast<uint8_t>(Downed->DBNORevivalStacking) == 0)
    {
        return;
    }
    CallVirtual<void>(reinterpret_cast<AFortPlayerControllerAthena*>(Default), Index, Downed);
#endif
}

void FCoreAthenaBotController::OnRevived()
{
    Downer = nullptr;
    DBNOStartedAt = 0.0f;
    LastHurtTime = -100.0f;
    StopMoving();
}

bool FCoreAthenaBotController::StayWithTeam(float Now)
{
#if WITH_SERVER_CODE
    // Teammates stick together (the community list): a bot with nothing to do rejoins the nearest teammate standing when
    // it has drifted more than 25 m away.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || Manager->GetTeamSize() <= 1)
    {
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    float Best = 1e9f;
    FVector TeammateLocation;
    // A bot on a player's team follows its players: the nearest one standing on the ground, before any bot teammate.
    for (AFortPlayerPawnAthena* Player : Manager->PlayerTeammatesOf(this))
    {
        if (Player->bIsDBNO || Player->bIsSkydiving || Player->bIsParachuteOpen)
        {
            continue;
        }
        const FVector Other = LocationOf(Player);
        const float Distance = Dist2D(Other, Location);
        if (Distance < Best)
        {
            Best = Distance;
            TeammateLocation = Other;
        }
    }
    const bool bToPlayer = Best < 1e9f;
    for (FCoreAthenaBotController* Teammate : bToPlayer ? TArray<FCoreAthenaBotController*>() : Manager->TeammatesOf(this))
    {
        if (Teammate->GetState() != ECoreAthenaBotState::Landed || Teammate->IsDBNO() || !Teammate->GetPawn())
        {
            continue;
        }
        const FVector Other = LocationOf(Teammate->GetPawn());
        const float Distance = Dist2D(Other, Location);
        if (Distance < Best)
        {
            Best = Distance;
            TeammateLocation = Other;
        }
    }
    // Its player in the storm: it waits for them inside, at the point of the circle nearest to them, or of the next one once
    // the circle shrinks or there is no more time to go in from there. It ran out to them and back in, over and over.
    SafeLocationCheckInputData SafeLocation;
    PrepareSafeLocationBatchCheck(SafeLocation, Now);
    if (bToPlayer && Best < 40000.0f && SafeLocation.bHasSafeZone && Dist2D(TeammateLocation, SafeLocation.CurrentCenter) > SafeLocation.CurrentRadius)
    {
        const auto NearestInside = [&TeammateLocation](const FVector& Center, float Radius)
        {
            const FVector Outward = Direction2D(Center, TeammateLocation);
            return FVector(Center.X + Outward.X * Radius, Center.Y + Outward.Y * Radius, TeammateLocation.Z);
        };
        FVector WaitLocation = NearestInside(SafeLocation.CurrentCenter, SafeLocation.CurrentRadius * 0.9f);
        if (SafeLocation.TimeToStartShrink <= 0.0f || !EstimateIfSafeToReachLocationBatch(SafeLocation, WaitLocation))
        {
            WaitLocation = NearestInside(SafeLocation.NextCenter, SafeLocation.NextRadius * 0.85f);
        }
        bHasWanderGoal = false;
        MoveTowards(WaitLocation, Now, 150.0f);
        return true;
    }
    // Once on its way back, it goes all the way (it stopped at 25 m, wandered off and came back).
    if (Best > (Goal == ECoreAthenaBotGoal::Regroup ? 1000.0f : 2500.0f) && Best < 40000.0f)
    {
        // The wander goal it had is behind it now: back with the team, it picks a new one there (Wander), instead of
        // walking out to it again and being called back at 25 m, over and over (CoreV2 #264).
        bHasWanderGoal = false;
        MoveTowards(TeammateLocation, Now, 800.0f);
        return true;
    }
    return false;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::FollowMapMarker(float Now)
{
#if WITH_SERVER_CODE
    // The squad's map marker (3.3: a player's MapIndicatorPos, ServerPlaceMapCursor's), looked for twice a second.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || !bOnPlayersTeam)
    {
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    if (Now >= NextMapMarkerCheck)
    {
        NextMapMarkerCheck = Now + 0.5f;
        FVector Marker;
        FString Player;
        if (!Manager->GetSquadMapMarker(this, Location, Marker, Player))
        {
            if (bHasMapMarker)
            {
                bHasMapMarker = false;
                UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's squad marker is gone, it goes back to playing"), *BotName);
            }
            return false;
        }
        // A new marker (or one moved): where it is on the ground.
        if (!bHasMapMarker || Dist2D(Marker, MapMarker) > 100.0f)
        {
            bHasMapMarker = true;
            bMapMarkerReached = false;
            MapMarker = Marker;
            MapMarkerGround = Marker;
            FVector Ground;
            if (Manager->FindGroundNear(FVector(Marker.X, Marker.Y, Location.Z), 200.0f, Ground))
            {
                MapMarkerGround = Ground;
            }
            ++MapMarkersFollowed;
            ClearNextDestination();
            HuntTarget = nullptr;
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s heads for %s's map marker %.0f m away"), *BotName, *Player, Dist2D(Location, MapMarkerGround) / 100.0f);
        }
    }
    if (!bHasMapMarker || bMapMarkerReached)
    {
        return false;
    }
    // The storm comes first: a marker outside the circle waits until the circle reaches it.
    FVector StormCenter;
    float StormRadius = 0.0f;
    if ((Manager->GetCurrentSafeZone(StormCenter, StormRadius) && Dist2D(MapMarkerGround, StormCenter) > StormRadius) || !IsOkToReachLocation(MapMarkerGround, Now))
    {
        return false;
    }
    // There: it takes what lies close by, then plays on from there (its goals: loot, the team, the circle). It stood at
    // the marker with nothing to do until the marker went or the storm came, and a marker left on the map (the drop's)
    // held it there for the whole circle (CoreV2 #275: "freeze and stand in place without a goal until the next zone").
    if (Dist2D(Location, MapMarkerGround) < 800.0f)
    {
        if (Loot(Now, 1500.0f) || SearchContainer(Now, 1500.0f))
        {
            return true;
        }
        bMapMarkerReached = true;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s reached its squad's map marker and plays on"), *BotName);
        return false;
    }
    MoveTowards(MapMarkerGround, Now, 400.0f);
    return true;
#else
    return false;
#endif
}

// TryToUnstuck's last way out. Epic counts attempts, not seconds (21.40's UFortAthenaAIBotUnstuckSkillSet: three blocked
// paths at one spot, or three partial paths each within 20 s of the last), because its bots only break a way through before
// they teleport. Core's bots jump, break, build, give up on goals and go round first, and each of those starts Epic's kind
// of count again, so the seconds and the area are Core's guesses: 20 m across takes in a bot walking round a basement.
static constexpr float TeleportStuckSeconds = 30.0f;
static constexpr float TeleportStuckSecondsInStorm = 15.0f;
static constexpr float TeleportStuckArea = 2000.0f;
// The give-ups in a row at one spot on the way into the circle after which its detours (15, 30 and 45 m, GiveUp) have all led
// back: they leave the area, so the seconds start again with each and never got a bot held by a cliff or a pit out. Core's guess.
static constexpr int32_t TeleportStormGiveUps = 5;
static constexpr int32_t TeleportStormGiveUpsInStorm = 3;
// AI_skill_phoebe_bot_unstuck (read in 14.10): no teleport within 100 m of a player who has the bot or its new spot in a
// cone of 120 degrees.
static constexpr float MaxDistanceToPlayerToTeleport = 10000.0f;
static constexpr float PlayerToPhoebeAngleVisibilityConeToTeleport = 120.0f;
// Core's guesses: a player this near may turn round or hear it, and an enemy this near would be a fight at once.
static constexpr float TeleportPlayerDistance = 2500.0f;
static constexpr float TeleportEnemyDistance = 3000.0f;
// The points looked at, nearest ring first. Epic's EQS_Phoebe_FindValidLocationAroundBot has 5 rings of 20 points up to
// 100 m; Core's navmesh only has tiles within 40 m of its bots.
static constexpr float TeleportRings[] = { 1000.0f, 1600.0f, 2200.0f, 2800.0f, 3400.0f };
static constexpr int32_t TeleportPointsPerRing = 20;

// 21.40's BotUtils::IsPositionInAnyPlayerVisionCone (distance and angle only, no trace), with TeleportPlayerDistance on top.
static bool IsPositionInAnyPlayerVisionCone(AFortGameModeAthena* GameMode, const FVector& Position)
{
    const float MinDot = FMath::Cos(PlayerToPhoebeAngleVisibilityConeToTeleport * 0.5f * 0.0174532925f);
    const TArray<AFortPlayerControllerAthena*>& Alive = GameMode->AlivePlayers;
    for (AFortPlayerControllerAthena* Player : Alive)
    {
        APawn* const Pawn = Player ? Player->GetPawn() : nullptr;
        if (!Pawn)
        {
            continue;
        }
        const FVector ToPosition = Position - LocationOf(reinterpret_cast<AActor*>(Pawn));
        const float Distance = ToPosition.Size();
        if (Distance < TeleportPlayerDistance)
        {
            return true;
        }
        const FRotator View = reinterpret_cast<AController*>(Player)->GetControlRotation();
        const float Yaw = View.Yaw * 0.0174532925f;
        const float Pitch = View.Pitch * 0.0174532925f;
        const FVector Forward(FMath::Cos(Yaw) * FMath::Cos(Pitch), FMath::Sin(Yaw) * FMath::Cos(Pitch), FMath::Sin(Pitch));
        if (Distance < MaxDistanceToPlayerToTeleport && ToPosition.X * Forward.X + ToPosition.Y * Forward.Y + ToPosition.Z * Forward.Z > MinDot * Distance)
        {
            return true;
        }
    }
    return false;
}

// The ground under the open sky at Point: the first thing a trace from above meets, so a cellar or a room is never it, and
// no building's piece, tree or rock.
static bool FindOpenGround(AFortPlayerPawnAthena* Pawn, const FVector& Point, FVector& OutGround)
{
    UObject* HitActor = nullptr;
    UObject* HitComponent = nullptr;
    return UKismetSystemLibrary::LineTraceSingle(Pawn, FVector(Point.X, Point.Y, Point.Z + 10000.0f), FVector(Point.X, Point.Y, Point.Z - 10000.0f), 0, false, true, OutGround, HitActor, HitComponent)
        && !(HitActor && (Cast<ABuildingActor>(HitActor) || Cast<APawn>(HitActor)));
}

// Whether a bot at Spot gets 20 m away from it, along Direction or up to 45 degrees off it: further than a cellar, a pit or
// a roof goes. A whole path on the navmesh, or without one there open ground it can walk up and down, step by step.
static bool HasWayOutFrom(AFortPlayerPawnAthena* Pawn, const FVector& Spot, const FVector& Direction, bool bOnNavMesh)
{
    UWorld* const World = reinterpret_cast<AActor*>(Pawn)->GetWorld();
    for (const float Angle : { 0.0f, 45.0f, -45.0f })
    {
        const FVector Way = RotateYaw(Direction, Angle);
        if (bOnNavMesh)
        {
            FVector End;
            FVector Ground;
            if (FindOpenGround(Pawn, Spot + Way * 2000.0f, Ground) && UAthenaNavSystem::ProjectPointToNavigation(World, Ground, End, FVector(200.0f, 200.0f, 200.0f))
                && UNavigationSystem::HasCompletePath(reinterpret_cast<UObject*>(World), Spot, End, UAthenaNavSystem::GetNavData(World)))
            {
                return true;
            }
            continue;
        }
        FVector From = Spot;
        int32_t Steps = 0;
        for (; Steps < 10; ++Steps)
        {
            FVector Next;
            // 2 m a step: no steeper than the 45 degrees a character walks, and nothing in the way at waist height.
            if (!FindOpenGround(Pawn, FVector(From.X + Way.X * 200.0f, From.Y + Way.Y * 200.0f, From.Z), Next) || FMath::Abs(Next.Z - From.Z) > 190.0f
                || IsBlocked(Pawn, FVector(From.X, From.Y, From.Z + 100.0f), FVector(Next.X, Next.Y, Next.Z + 100.0f)))
            {
                break;
            }
            From = Next;
        }
        if (Steps == 10)
        {
            return true;
        }
    }
    return false;
}

bool FCoreAthenaBotController::CanTeleport(float Now) const
{
    // Epic's asks for no vehicle, which Core's bots never drive. The rest is what keeps Core's bots where they are for a
    // while on purpose: a fight, healing, a revive, the bunker, a dance.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    return Pawn && State == ECoreAthenaBotState::Landed && !Pawn->bIsDBNO && !Pawn->bIsDying && !Pawn->bIsSkydiving && !Pawn->bIsParachuteOpen && !Pawn->IsInVortex() && !HasTargetInSight()
        && !IsFighting(Now) && !IsUnderThreat(Now) && !HealingItem && !IsReviving() && !IsDanceStunned() && Now >= HideEndTime;
}

void FCoreAthenaBotController::HandleTeleport(float Now)
{
#if WITH_SERVER_CODE
    // 21.40's UFortAthenaBTTask_BotUnstuckTeleport: its query's points around the bot, projected onto the navmesh, with a
    // path from there to somewhere, not under the landscape, not seen by a player; the first one TeleportTo takes is it.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    AFortGameModeAthena* GameMode = Manager->GetGameMode();
    const auto Stop = [&](float Seconds)
    {
        TeleportPoint = -1;
        NextTeleportSearch = Now + Seconds;
    };
    if (!Pawn || !GameMode || !CanTeleport(Now))
    {
        Stop(1.5f);
        return;
    }
    // One bot looks at a time, so many stuck at once cost no more than one.
    static float LastSearchTime = -1.0f;
    if (LastSearchTime == Now)
    {
        return;
    }
    LastSearchTime = Now;
    UWorld* const World = GameMode->GetWorld();
    const FVector Location = LocationOf(Pawn);
    if (TeleportPoint == 0)
    {
        // Seen, it waits where it is, however long that takes.
        if (IsPositionInAnyPlayerVisionCone(GameMode, Location))
        {
            Stop(3.0f);
            return;
        }
        FVector OnNavMesh;
        bTeleportOnNavMesh = UAthenaNavSystem::ProjectPointToNavigation(World, Location, OnNavMesh, FVector(1000.0f, 1000.0f, 1000.0f));
        TeleportAngle = RandomRange(0.0f, 360.0f);
        // Stuck again where the last teleport left it: the nearest ground was still on this side of what holds it (bots went
        // back into the same trap up to six times). A ring further out each time, the points towards its goal first.
        TeleportFirstPoint = 0;
        if (Now - LastTeleportTime < 120.0f && Dist2D(Location, LastTeleportLocation) < 2500.0f)
        {
            TeleportFirstPoint = FMath::Min(TeleportsInARow, 3) * TeleportPointsPerRing;
            FVector Center;
            float Radius = 0.0f;
            const FVector Onwards = Goal != ECoreAthenaBotGoal::Storm && bHasMoveGoal ? Direction2D(Location, MoveGoal) : Manager->GetSafeZone(Center, Radius) ? Direction2D(Location, Center) : FVector();
            if (Onwards.SizeSquared() > 0.01f)
            {
                TeleportAngle = FMath::Atan2(Onwards.Y, Onwards.X) * 57.29578f;
            }
        }
    }
    FVector ZoneCenter;
    float ZoneRadius = 0.0f;
    const bool bHasZone = Manager->GetCurrentSafeZone(ZoneCenter, ZoneRadius);
    const float ZoneDistance = bHasZone ? Dist2D(Location, ZoneCenter) : 0.0f;
    FVector NextCenter;
    float NextRadius = 0.0f;
    const bool bHasNextZone = Manager->GetSafeZone(NextCenter, NextRadius);
    constexpr int32_t NumPoints = TeleportPointsPerRing * static_cast<int32_t>(sizeof(TeleportRings) / sizeof(TeleportRings[0]));
    for (int32_t Looked = 0; Looked < 4 && TeleportPoint < NumPoints; ++Looked)
    {
        const int32_t Point = (TeleportFirstPoint + TeleportPoint++) % NumPoints;
        // From TeleportAngle outwards to both sides: 0, 1, -1, 2, -2...
        const int32_t InRing = Point % TeleportPointsPerRing;
        const FVector Way = RotateYaw(FVector(1.0f, 0.0f, 0.0f), TeleportAngle + 360.0f / TeleportPointsPerRing * static_cast<float>((InRing + 1) / 2) * (InRing % 2 ? 1.0f : -1.0f));
        FVector Ground;
        if (!FindOpenGround(Pawn, Location + Way * TeleportRings[Point / TeleportPointsPerRing], Ground))
        {
            continue;
        }
        FVector Spot = Ground;
        if (bTeleportOnNavMesh && !UAthenaNavSystem::ProjectPointToNavigation(World, Ground, Spot, FVector(42.0f, 42.0f, 100.0f)))
        {
            continue;
        }
        // Not into the storm, and when the bot is in it, no further out.
        if ((bHasZone && Dist2D(Spot, ZoneCenter) > FMath::Max(ZoneRadius, ZoneDistance)) || Manager->IsBehindBarrier(Location, Spot)
            || (Now - LastTeleportTime < 120.0f && Dist2D(Spot, LastTeleportLocation) < 1500.0f))
        {
            continue;
        }
        bool bEnemyNear = false;
        for (const TWeakObjectPtr<AFortPawn>& Weak : Manager->GetEnemyPawns())
        {
            AFortPawn* const Other = Weak.Get();
            bEnemyNear = bEnemyNear || (Other && !Other->bIsDying && Manager->TeamOfPawn(reinterpret_cast<const APawn*>(Other)) != GetTeam() && (LocationOf(Other) - Spot).Size() < TeleportEnemyDistance);
        }
        if (bEnemyNear || IsPositionInAnyPlayerVisionCone(GameMode, Spot))
        {
            continue;
        }
        // On from there the way it is going: to its goal, into the circle when that goal is too near to tell, else away.
        const FVector Onwards = Goal != ECoreAthenaBotGoal::Storm && bHasMoveGoal && Dist2D(Spot, MoveGoal) > 2000.0f ? Direction2D(Spot, MoveGoal)
            : bHasNextZone && Dist2D(Spot, NextCenter) > 2000.0f ? Direction2D(Spot, NextCenter) : Way;
        if (HasWayOutFrom(Pawn, Spot, Onwards, bTeleportOnNavMesh))
        {
            UCapsuleComponent* const Capsule = static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->CapsuleComponent;
            const FVector Arrival(Spot.X, Spot.Y, Spot.Z + (Capsule ? Capsule->GetScaledCapsuleHalfHeight() : 96.0f));
            const float ArrivalYaw = FMath::Atan2(Onwards.Y, Onwards.X) * 57.29578f;
            if (!IsPositionInAnyPlayerVisionCone(GameMode, Location) && reinterpret_cast<AActor*>(Pawn)->TeleportTo(Arrival, FRotator(0.0f, ArrivalYaw, 0.0f)))
            {
                const FVector NewLocation = LocationOf(Pawn);
                UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s was stuck for %.0f s (%s, goal %s, %d ways out tried, %d give-ups in a row on its way into the safe zone) and is teleported from (%.0f, %.0f, %.0f) to (%.0f, %.0f, %.0f), %.0f m, %s"), *BotName, StuckSeconds,
                    LastStuckReason, GoalName(Goal), UnstuckAttempts, StormGiveUpsInARow, Location.X, Location.Y, Location.Z, NewLocation.X, NewLocation.Y, NewLocation.Z, Dist2D(Location, NewLocation) / 100.0f, bTeleportOnNavMesh ? L"on the navmesh" : L"no navmesh there");
                TeleportsInARow = Now - LastTeleportTime < 120.0f && Dist2D(Location, LastTeleportLocation) < 2500.0f ? TeleportsInARow + 1 : 1;
                LastTeleportTime = Now;
                LastTeleportLocation = NewLocation;
                Stop(0.0f);
                // What it couldn't reach from in there isn't gone back in for; its path and its counts start again.
                MarkUnreachable(LootTarget.Get());
                MarkUnreachable(ContainerTarget.Get());
                LootTarget = nullptr;
                ContainerTarget = nullptr;
                StopHarvesting();
                ClearBuildingQueue();
                ClimbBridgeLength = 0.0f;
                StopMoving();
                bHasWanderGoal = false;
                bHasSteerTarget = false;
                DetourUntil = 0.0f;
                PathFailedUntil = 0.0f;
                NextPathRequest = 0.0f;
                StuckArea = FBox();
                StuckSeconds = 0.0f;
                UnstuckAttempts = 0;
                StuckChecks = 0;
                StormGiveUpsInARow = 0;
                BlockedPathCount = 0;
                ConfineSince = -1.0f;
                ProgressDistance = -1.0f;
                bFreedSinceProgress = false;
                LastStuckCheckLocation = NewLocation;
                FacingYaw = ArrivalYaw;
                LastKnownPosition = NewLocation;
                return;
            }
        }
        // One look for a way out an update.
        break;
    }
    if (TeleportPoint >= NumPoints)
    {
        static int32_t LoggedNoSpot = 0;
        if (LoggedNoSpot++ < 30)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is stuck at (%.0f, %.0f, %.0f) for %.0f s (%s) and there is no spot to teleport it to (%s)"), *BotName, Location.X, Location.Y, Location.Z, StuckSeconds, LastStuckReason,
                bTeleportOnNavMesh ? L"on the navmesh" : L"no navmesh there");
        }
        Stop(10.0f);
    }
#endif
}

void FCoreAthenaBotController::TryToUnstuck(float Now)
{
#if WITH_SERVER_CODE
    // 21.40's UFortAthenaAIBotEvaluator_Movement::TryToUnstuck: a bot that wants to move and hasn't, jumps; still stuck,
    // it gives up on its goal and goes somewhere else.
    if (TeleportPoint >= 0)
    {
        HandleTeleport(Now);
    }
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || Now < NextStuckCheck)
    {
        return;
    }
    NextStuckCheck = Now + 1.5f;
    const FVector Location = LocationOf(Pawn);
    const bool bMoving = bHasMoveGoal;
    FVector StormCenter;
    float StormRadius = 0.0f;
    const bool bInStorm = Manager->GetCurrentSafeZone(StormCenter, StormRadius) && Dist2D(Location, StormCenter) > StormRadius;
    FVector WayInCenter;
    float WayInRadius = 0.0f;
    const bool bHeldOnWayIn = StormGiveUpsInARow >= (bInStorm ? TeleportStormGiveUpsInStorm : TeleportStormGiveUps) && Now - LastGiveUpTime < 60.0f && Dist2D(Location, LastGiveUpLocation) < 2500.0f
        && Manager->GetSafeZone(WayInCenter, WayInRadius) && Dist2D(Location, WayInCenter) > WayInRadius;
    // Nothing below got it out: it still hasn't left the area, so it is teleported (HandleTeleport). Only the time it wanted
    // to move on counts, and only getting further than the area takes starts it again, not a new goal, a detour or a ramp.
    FBox Area = StuckArea;
    Area += Location;
    const FVector AreaExtent = Area.GetExtent();
    if (!StuckArea.IsValid || FMath::Max(FMath::Max(AreaExtent.X, AreaExtent.Y), AreaExtent.Z) > TeleportStuckArea * 0.5f)
    {
        StuckArea = FBox(Location, Location);
        StuckSeconds = 0.0f;
        UnstuckAttempts = 0;
        TeleportPoint = bHeldOnWayIn ? TeleportPoint : -1;
    }
    else
    {
        StuckArea = Area;
        if (bMoving && CanTeleport(Now) && (!HarvestTarget.Get() || bHarvestToUnstick))
        {
            StuckSeconds += 1.5f;
        }
        if (TeleportPoint < 0 && Now >= NextTeleportSearch && StuckSeconds >= (bInStorm ? TeleportStuckSecondsInStorm : TeleportStuckSeconds) && UnstuckAttempts >= (bInStorm ? 1 : 2) && CanTeleport(Now))
        {
            TeleportPoint = 0;
        }
    }
    if (bHeldOnWayIn && TeleportPoint < 0 && Now >= NextTeleportSearch && CanTeleport(Now))
    {
        TeleportPoint = 0;
    }
    const auto NoteAttempt = [&](const wchar_t* Why)
    {
        ++UnstuckAttempts;
        LastStuckReason = Why;
    };
    // Giving up: the loot or container it was going for, and, stuck again near where it gave up last time, the far goal
    // it keeps coming back to (the POI it was heading for, the player it hunted); then a detour away from where it was
    // going. CoreV2 #233: bots stuck wandering around the same spot walked their detour and went back to the goal they
    // couldn't reach, again and again (a POI was given up only after 3 minutes, a hunted player never).
    const auto GiveUp = [&](const wchar_t* Why)
    {
        NoteAttempt(Why);
        StuckChecks = 0;
        MarkUnreachable(LootTarget.Get());
        MarkUnreachable(ContainerTarget.Get());
        MarkUnreachable(SupplyDropTarget.Get());
        LootTarget = nullptr;
        ContainerTarget = nullptr;
        SupplyDropTarget = nullptr;
        SearchUntil = 0.0f;
        NextContainerSearch = Now + 6.0f;
        const bool bAgain = Now - LastGiveUpTime < 30.0f && Dist2D(Location, LastGiveUpLocation) < 1500.0f;
        if (bAgain && Goal == ECoreAthenaBotGoal::TravelToPOI && NextPOI >= 0)
        {
            const FCoreAthenaBotLandingSpot* Spot = Manager->GetPOI(NextPOI);
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s gives up on %s (%s, %.0f m short of it)"), *BotName, Spot ? *Spot->Name : L"its next spot", Why, Dist2D(Location, POIDestination) / 100.0f);
            ClearNextDestination();
        }
        if (bAgain && Goal == ECoreAthenaBotGoal::Hunt && HuntTarget.Get())
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s stops going after %s (%s)"), *BotName, *NameOf(HuntTarget.Get()), Why);
            HuntTarget = nullptr;
            NextHuntSearch = Now + 20.0f;
        }
        // The detour: 7 m off to a side or back, away from the way that didn't go.
        const FVector Away = bHasMoveGoal ? Direction2D(MoveGoal, Location) : FVector();
        float Angle = Away.SizeSquared() > 0.01f ? FMath::Atan2(Away.Y, Away.X) + RandomRange(-1.6f, 1.6f) : RandomRange(0.0f, 6.2831853f);
        float DetourDistance = 700.0f;
        float DetourSeconds = 3.0f;
        // The safe zone is the one goal it can't give up: stuck again near the same spot on its way in, it goes round
        // the cliff, pit or building that holds it, 15 m to one side, then 30 m to the other, then 45 m, side to side. The 7 m detour
        // led back onto the same legs into the same trap (CoreV2 #968, 5.40 50v50: 14 bots held 1.5-5 minutes at one
        // spot heading for the circle, all dead to the storm within 3 s; 7 and 5 more at two other spots). 21.40's
        // _Movement does the same with its unstuck steering attempts (HandleUnstuckSteering, each a new direction).
        if (Goal == ECoreAthenaBotGoal::Storm && Away.SizeSquared() > 0.01f)
        {
            const bool bStuckHereBefore = Now - LastGiveUpTime < 60.0f && Dist2D(Location, LastGiveUpLocation) < 2500.0f;
            StormGiveUpsInARow = bStuckHereBefore ? StormGiveUpsInARow + 1 : 1;
            if (StormGiveUpsInARow > 1)
            {
                const int32_t Step = FMath::Min(StormGiveUpsInARow - 1, 3);
                const float Turn = (StormGiveUpsInARow % 2 == 0 ? 1.0f : -1.0f) * RandomRange(1.2f, 1.9f);
                const FVector Ahead = Direction2D(Location, MoveGoal);
                Angle = FMath::Atan2(Ahead.Y, Ahead.X) + Turn;
                DetourDistance = 1500.0f * Step;
                DetourSeconds = 3.0f + 3.0f * Step;
                UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is stuck on its way into the safe zone again (%s) and goes %.0f m round (%.0f degrees off its way)"), *BotName, Why,
                    DetourDistance / 100.0f, Turn * 57.29578f);
            }
        }
        LastGiveUpTime = Now;
        LastGiveUpLocation = Location;
        bHasWanderGoal = true;
        WanderGoal = FVector(Location.X + FMath::Cos(Angle) * DetourDistance, Location.Y + FMath::Sin(Angle) * DetourDistance, Location.Z);
        NextWanderTime = Now + DetourSeconds;
        // On its way somewhere far (a POI, a player, the circle), it walks the detour first, then sets off again.
        DetourUntil = Now + DetourSeconds;
        ProgressDistance = -1.0f;
        bFreedSinceProgress = false;
    };
    // Moving but getting no nearer (circling an obstacle, sliding along a wall, paths that end where it stands) isn't
    // caught by the 60 cm check below: 15 s without coming 3 m nearer to a goal over 10 m away counts as stuck too.
    if (bMoving && Now >= DetourUntil)
    {
        // Storm's goal lies on the bot's side of the circle and moves as the bot does: going back and forth 25 m along a
        // cliff moved it more than 5 m, which started the count again each time (3.7 log: 200 s at one spot without giving
        // up once, until the storm took the bot). The circle's centre stays.
        FVector ProgressTo = MoveGoal;
        FVector ZoneCenter;
        float ZoneRadius = 0.0f;
        if (Goal == ECoreAthenaBotGoal::Storm && Manager->GetSafeZone(ZoneCenter, ZoneRadius))
        {
            ProgressTo = ZoneCenter;
        }
        const float GoalDistance = Dist2D(Location, ProgressTo);
        if (ProgressDistance < 0.0f || Dist2D(ProgressTo, ProgressGoal) > 500.0f || GoalDistance < ProgressDistance - 300.0f)
        {
            ProgressGoal = ProgressTo;
            ProgressDistance = GoalDistance;
            ProgressSince = Now;
            bFreedSinceProgress = false;
        }
        else if (GoalDistance > 1000.0f && Now - ProgressSince > 8.0f && !bFreedSinceProgress && FreeItself(Now, L"no nearer in 8 s"))
        {
            // Walking about on a roof with no way down, or along a cliff it can't get up: through it, or up it (8 s; it
            // gave up only after 15). Once: still no nearer 15 s after it, it gives up. Starting the count again after
            // each ramp or break, it never did, and built and broke its way round the same spot for minutes (CoreV2 #968).
            NoteAttempt(L"no nearer in 8 s");
            bFreedSinceProgress = true;
            ProgressSince = Now;
            LastStuckCheckLocation = Location;
            return;
        }
        else if (GoalDistance > 1000.0f && Now - ProgressSince > 15.0f)
        {
            GiveUp(L"no nearer in 15 s");
            LastStuckCheckLocation = Location;
            return;
        }
    }
    else if (!bMoving)
    {
        ProgressDistance = -1.0f;
    }
    // Held in one place: wanting to move and still within 2.5 m of where it was 4.5 s ago (CoreV2 #287: bots twitched
    // back and forth against walls, hills and in basements for a long time. Turning away from a wall for a second, the
    // path and the steering taking turns, or the detour and back moved them more than the 60 cm below between two
    // looks, so that check never counted up, and the one above needs 15 s and a goal 10 m away).
    const bool bBusy = HarvestTarget.Get() || BuildQueue.Descriptors.Num() > 0;
    if (bMoving && !bBusy && !IsFighting(Now))
    {
        if (ConfineSince < 0.0f || Dist2D(Location, ConfineAnchor) > 250.0f)
        {
            ConfineAnchor = Location;
            ConfineSince = Now;
        }
        else if (Now - ConfineSince > 4.5f)
        {
            ConfineSince = -1.0f;
            StuckChecks = 0;
            LastStuckCheckLocation = Location;
            // No nearer to where it's going for 15 s and a ramp or a break already tried: it gives up rather than build
            // again (CoreV2 #968: ramps built every 10-20 s held 14 bots at one spot until the storm took them).
            const bool bNoProgress = bFreedSinceProgress && ProgressDistance >= 0.0f && Now - ProgressSince > 15.0f;
            if (bNoProgress || !FreeItself(Now, L"held in one place"))
            {
                GiveUp(L"held in one place");
            }
            else
            {
                NoteAttempt(L"held in one place");
                bFreedSinceProgress = true;
            }
            return;
        }
    }
    else
    {
        ConfineSince = -1.0f;
    }
    if (bMoving && Dist2D(Location, LastStuckCheckLocation) < 60.0f)
    {
        ++StuckChecks;
        if (!Pawn->bIsDBNO)
        {
            static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->Jump();
            ++Jumps;
        }
        // Something it can break is in the way (the pickaxe, as a stuck player does), or a slope it can build up. Looked
        // for before the path is let go: StopMoving below drops the move goal the look needs (it found nothing on a path).
        if (StuckChecks == 2 && FreeItself(Now, L"stuck"))
        {
            NoteAttempt(L"stuck");
            StuckChecks = 0;
            ConfineSince = -1.0f;
            LastStuckCheckLocation = Location;
            return;
        }
        if (StuckChecks == 2 && bPathFollowing)
        {
            // The path doesn't get it anywhere (something the navmesh doesn't know of is in the way): steer a moment.
            StopMoving();
            SteerReason = L"stuck on its path";
            PathFailedUntil = Now + 2.0f;
            bHasSteerTarget = false;
        }
        if (StuckChecks >= 3)
        {
            GiveUp(L"stuck");
        }
    }
    else
    {
        StuckChecks = 0;
    }
    LastStuckCheckLocation = Location;
#endif
}

void FCoreAthenaBotController::TakeStormDamage(float Now)
{
#if WITH_SERVER_CODE
    if (Now < NextStormTick)
    {
        return;
    }
    NextStormTick = Now + 1.0f;
    AFortPlayerPawnAthena* Pawn = GetPawn();
    FVector Center;
    float Radius = 0.0f;
    if (!Pawn || !Pawn->bCanBeDamaged || !Manager->GetCurrentSafeZone(Center, Radius))
    {
        LastStormHealth = -1.0f;
        return;
    }
    const float Health = Pawn->GetHealth();
    if (Dist2D(LocationOf(Pawn), Center) <= Radius)
    {
        LastStormHealth = -1.0f;
        return;
    }
    // The game's storm hurts the pawn (its possession gave it GE_OutsideSafeZone, SpawnPawnAt): only said in the log, the
    // first time a circle is seen taking the bot's health. Core's stand-in below is for a pawn it didn't reach: a build
    // whose game mode has no such effect, or one whose possession didn't put it on.
    if (bGameStormDamage)
    {
        AFortGameModeAthena* GameMode = Manager->GetGameMode();
        const int32_t Phase = GameMode ? static_cast<int32_t>(GameMode->SafeZonePhase) : 0;
        if (LastStormHealth >= 0.0f && Health < LastStormHealth - 0.1f && LoggedStormPhase != Phase)
        {
            LoggedStormPhase = Phase;
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: the storm of circle %d hurts %s %.0f m outside it (%.0f health, %.0f in the last second%s)"), Phase, *BotName,
                (Dist2D(LocationOf(Pawn), Center) - Radius) / 100.0f, Health, LastStormHealth - Health, State == ECoreAthenaBotState::Skydiving ? L", skydiving" : L"");
        }
        LastStormHealth = Health;
        return;
    }
    // Outside: the game's own storm took some since the last second, or Core takes it.
    const bool bGameHurts = LastStormHealth >= 0.0f && Health < LastStormHealth - 0.1f;
    if (!bGameHurts)
    {
        const float NewHealth = Health - Manager->GetStormDamagePerSecond(Pawn);
        if (NewHealth <= 0.5f)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: the storm takes %s"), *BotName);
            Pawn->SetHealth(1.0f);
            Pawn->ForceKillWithReason(FGameplayTag{ FName(L"Gameplay.Damage.OutsideSafeZone", FNAME_Find) }, nullptr, nullptr);
            return;
        }
        Pawn->SetHealth(NewHealth);
    }
    LastStormHealth = Pawn->GetHealth();
#endif
}

AFortPickup* FCoreAthenaBotController::DropItem(UFortItemDefinition* Definition, int32_t Count, int32_t LoadedAmmo, const FVector* DeathSpot)
{
#if WITH_SERVER_CODE
    FBotUpdateStep Step(*this, L"drop", reinterpret_cast<const UObject*>(Definition));
    AFortPlayerPawnAthena* Pawn = GetPawn();
    AFortGameModeAthena* GameMode = Manager->GetGameMode();
    UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
    UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
    // What the definition's DropBehavior destroys leaves no pickup, as a player's drop.
    const UFortWorldItemDefinition* const WorldDefinition = Cast<UFortWorldItemDefinition>(Definition);
    if (!Pawn || !World || !Definition || Count <= 0 || !EntryStruct || (WorldDefinition && WorldDefinition->ShouldDestroyOnDrop(Count)))
    {
        return nullptr;
    }
    const FVector Location = LocationOf(Pawn);
    TArray<uint8_t> Storage;
    Storage.AddZeroed(EntryStruct->GetStructureSize());
    FFortItemEntry* Entry = reinterpret_cast<FFortItemEntry*>(Storage.GetData());
    FFortItemEntry::Construct(Entry, Definition, Count, 0);
    Entry->LoadedAmmo = LoadedAmmo;
    // Spread around where the bot fell, as a player's death drop lands: each item at its own angle (the golden angle
    // from the last) and 120-280 uu out, so none land stacked.
    static uint32_t DropCount = 0;
    const float Angle = static_cast<float>(DropCount++) * 2.39996f + RandomRange(-0.3f, 0.3f);
    const float Radius = RandomRange(120.0f, 280.0f);
    const FVector Spot(Location.X + FMath::Cos(Angle) * Radius, Location.Y + FMath::Sin(Angle) * Radius, Location.Z);
    // Tossed from the pawn as a player's drop is (AFortPickup::TossPickup with the pawn as its owner): an untossed
    // pickup never took clients' auto-pickup.
    AFortPickup* const Pickup = AFortPickup::CreatePickup(World, *Entry, &Location);
    if (Pickup)
    {
        if (DeathSpot)
        {
            // A death drop, as DropInventoryOnDeath tosses a player's.
            Pickup->PawnWhoDroppedPickup = reinterpret_cast<AFortPawn*>(Pawn);
            Pickup->TossOntoFloor(*DeathSpot, reinterpret_cast<AFortPawn*>(Pawn));
        }
        else
        {
            Pickup->TossPickup(Spot, reinterpret_cast<AFortPawn*>(Pawn), 0);
        }
    }
    EntryStruct->DestroyStruct(Entry);
    return Pickup;
#else
    return nullptr;
#endif
}

void FCoreAthenaBotController::DropInventory()
{
#if WITH_SERVER_CODE
    // 8.30's bots drop their loot as players do: each weapon (with its magazine), the ammo and the healing items, where
    // the bot fell. A player's death drop (AFortPlayerControllerAthena::DropInventoryOnDeath) is followed: each item gets
    // its own spot on the rings around the body (GetInventoryDropSpots) and is tossed onto it (TossOntoFloor). The plain
    // toss the bots used falls short of the spot it is aimed at (#89: aimed 1.2 to 2.8m out, it comes down 10 to 35 out),
    // so a bot's loot lay in a pile (#339).
    //
    // The game state's mutators have a say in each item too, as they have in a player's: DropInventoryOnDeath asks
    // AFortPlayerController::ShouldDropItem, which asks each mutator's FortGameStateAthena_ShouldDropItem and stops at the
    // first that answers (6.31 CL-4573279 0xCBAD80). 6.30+ answers with AFortAthenaMutator_InventoryOverride (0xD3C4C0),
    // and 6.31's Team Rumble has one at ForceKeep (RespawnInventoryDropMutator), so a player keeps everything. A bot has
    // no player controller to ask through, and dropped all of it on each death (CoreV2 #537); the mutator's answer for
    // the bot's item is ShouldDropBotItem. What it keeps stays with the bot through its respawn (RespawnPlayerAfterDeath).
    HealingItem = nullptr;
    HealOverTimeLeft = 0.0f;
    ThrowingItem = nullptr;
    AFortGameModeAthena* GameMode = Manager->GetGameMode();
    UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
    AFortGameStateAthena* GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    UClass* const OverrideClass = AFortAthenaMutator_InventoryOverride::StaticClass();
    const TArray<UObject*>* MutatorList = GameState && OverrideClass && AFortAthenaMutator_InventoryOverride::HasDropOverrides() ? GameState->GetGameplayMutatorList() : nullptr;
    int32_t Kept = 0;
    const auto ShouldDrop = [&](UFortItemDefinition* Definition)
    {
        for (int32_t Index = 0; MutatorList && Definition && Index < MutatorList->Num(); ++Index)
        {
            UObject* Mutator = (*MutatorList)[Index];
            if (!Mutator || !Mutator->IsA(OverrideClass) || (AFortAthenaMutator::HasMutatorActive() && !reinterpret_cast<AFortAthenaMutator*>(Mutator)->bMutatorActive))
            {
                continue;
            }
            bool bShouldDrop = true;
            if (reinterpret_cast<AFortAthenaMutator_InventoryOverride*>(Mutator)->ShouldDropBotItem(Definition, bShouldDrop))
            {
                Kept += bShouldDrop ? 0 : 1;
                return bShouldDrop;
            }
        }
        return true;
    };
    struct FBotDrop
    {
        UFortItemDefinition* Definition;
        int32_t Count;
        int32_t LoadedAmmo;
    };
    TArray<FBotDrop> Drops;
    const auto AddDrop = [&Drops](UFortItemDefinition* Definition, int32_t Count, int32_t LoadedAmmo)
    {
        if (Definition && Count > 0)
        {
            Drops.Add({ Definition, Count, LoadedAmmo });
        }
    };
    WeaponList.RemoveAll([&](const FCoreAthenaBotWeapon& Weapon)
    {
        if (!ShouldDrop(Weapon.WeaponDefinition))
        {
            return false;
        }
        AddDrop(Weapon.WeaponDefinition, 1, Weapon.LoadedAmmo);
        return true;
    });
    for (TMap<UFortItemDefinition*, int32_t>* Stacks : { &Ammo, &Consumables, &Throwables })
    {
        TArray<UFortItemDefinition*> Dropped;
        for (const TPair<UFortItemDefinition*, int32_t>& Stack : *Stacks)
        {
            if (ShouldDrop(Stack.Key))
            {
                AddDrop(Stack.Key, Stack.Value, 0);
                Dropped.Add(Stack.Key);
            }
        }
        for (UFortItemDefinition* Definition : Dropped)
        {
            Stacks->Remove(Definition);
        }
    }
    UFortGameData* GameData = UFortAssetManager::Get().GetGameData();
    UFortItemDefinition* const Resources[3] = { GameData ? GameData->GetWoodItemDefinition() : nullptr, GameData ? GameData->GetStoneItemDefinition() : nullptr,
        GameData ? GameData->GetMetalItemDefinition() : nullptr };
    for (int32_t Kind = 0; Kind < 3; ++Kind)
    {
        if (!Resources[Kind] || Materials[Kind] <= 0 || ShouldDrop(Resources[Kind]))
        {
            AddDrop(Resources[Kind], Materials[Kind], 0);
            Materials[Kind] = 0;
        }
    }
    if (AFortPlayerPawnAthena* Pawn = GetPawn(); Pawn && Drops.Num() > 0)
    {
        const TArray<FVector> Spots = AFortPlayerControllerAthena::GetInventoryDropSpots(reinterpret_cast<AActor*>(Pawn), LocationOf(Pawn), Drops.Num());
        for (int32_t Index = 0; Index < Drops.Num() && Index < Spots.Num(); ++Index)
        {
            DropItem(Drops[Index].Definition, Drops[Index].Count, Drops[Index].LoadedAmmo, &Spots[Index]);
        }
    }
    if (Kept > 0)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s keeps %d items, the game state's mutators say so, and drops %d"), *BotName, Kept, Drops.Num());
    }
    // What it dropped left its inventory; what a mutator kept stays in it.
    SyncSpectatorInventory();
    HarvestTarget = nullptr;
    EquippedIndex = -1;
#endif
}

void FCoreAthenaBotController::DropItemsOnDeathBeforeRespawning()
{
#if WITH_SERVER_CODE
    // A player who comes back also leaves what the playlist's AFortAthenaMutator_ItemDropOnDeath drops (6.31's Team
    // Rumble: a share of each ammo stack and a stack of wood, stone or metal; its
    // AFortGameModeAthena_OnPawnDeathBeforeRespawning, 0xD30000). The game calls it from the pawn's death (0xD09E00) only
    // for a pawn an AFortPlayerControllerAthena controls, so a bot's death never reaches it (CoreV2 #537):
    // DropBotItemsOnDeath drops the same for the bot, from what it holds of each ammo.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    AFortGameModeAthena* GameMode = Manager->GetGameMode();
    UClass* const DropClass = AFortAthenaMutator_ItemDropOnDeath::StaticClass();
    if (!Pawn || !GameMode || !DropClass || !AFortAthenaMutator_ItemDropOnDeath::HasItemsToDrop())
    {
        return;
    }
    // The mutator answers nothing of the game state's, so it is one of the game mode's (6.31's Team Rumble: 3 mutators
    // for the game mode, 2 for the game state).
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(GameMode, DropClass))
    {
        AFortAthenaMutator_ItemDropOnDeath* Mutator = reinterpret_cast<AFortAthenaMutator_ItemDropOnDeath*>(Actor);
        if (Mutator && !Actor->IsPendingKill() && (!AFortAthenaMutator::HasMutatorActive() || Mutator->bMutatorActive))
        {
            Mutator->DropBotItemsOnDeath(reinterpret_cast<AFortPawn*>(Pawn), Ammo);
            return;
        }
    }
#endif
}

bool FCoreAthenaBotController::NeedsHealInStorm(float Now, float& OutDamagePerSecond) const
{
    // Core's (21.40's Heal evaluator wasn't read for it): as a player far out does, it heals when the storm would take the
    // rest of its health on the way. All six that died in the storm in a 3.7 match had been held near one spot on their
    // way out, four of them with healing items on them.
    AFortPlayerPawnAthena* const Pawn = GetPawn();
    FVector Center;
    float Radius = 0.0f;
    if (!Pawn || Consumables.Num() == 0 || !Manager->GetCurrentSafeZone(Center, Radius))
    {
        return false;
    }
    const float Outside = Dist2D(LastKnownPosition, Center) - Radius;
    if (Outside <= 0.0f)
    {
        return false;
    }
    OutDamagePerSecond = Manager->GetStormDamagePerSecond(Pawn);
    // The last circle has closed: there is no way out, and whoever heals more than the storm takes stays up longest.
    if (Radius <= 0.0f)
    {
        return true;
    }
    // The pace is ShouldHeadForSafeZone's. Its spare time only for a bot that is held up on its way: one at the edge steps in
    // rather than stand still for an item.
    const float RunSpeed = FMath::Max(AIBotSkills.TraversalSpeedEstimation, 50.0f);
    const bool bHeldUp = StormGiveUpsInARow > 0 && Now - LastGiveUpTime < 60.0f;
    return Pawn->GetHealth() <= OutDamagePerSecond * (Outside / RunSpeed + (bHeldUp ? SafeZoneSpareTime : 0.0f));
}

void FCoreAthenaBotController::TickHealOverTime(float Now)
{
#if WITH_SERVER_CODE
    AFortPlayerPawnAthena* const Pawn = GetPawn();
    if (HealOverTimeLeft <= 0.0f || !Pawn || Pawn->bIsDBNO || Pawn->bIsDying)
    {
        HealOverTimeLeft = 0.0f;
        return;
    }
    const float MaxHealth = FMath::Max(Pawn->GetMaxHealth(), 1.0f);
    const float MaxShield = FMath::Max(Pawn->GetMaxShield(), 1.0f);
    while (HealOverTimeLeft > 0.0f && Now >= NextHealOverTimeTick)
    {
        NextHealOverTimeTick += HealOverTimeTickRate;
        const float Amount = FMath::Min(HealOverTimeAmount, HealOverTimeLeft);
        HealOverTimeLeft -= Amount;
        if (const float Health = Pawn->GetHealth(); Health < MaxHealth)
        {
            Pawn->SetHealth(FMath::Min(Health + Amount, MaxHealth));
        }
        else if (const float Shield = Pawn->GetShield(); Shield < MaxShield)
        {
            Pawn->SetShield(FMath::Min(Shield + Amount, MaxShield));
        }
    }
#endif
}

bool FCoreAthenaBotController::Heal(float Now)
{
#if WITH_SERVER_CODE
    // 21.40's UFortAthenaAIBotEvaluator_Heal. A player holds the item for its use time (the ability's TriggerDuration),
    // standing still; a hit or an enemy that is a danger interrupts it (ShouldBreakOffHeal), and the item isn't used up.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn)
    {
        return false;
    }
    if (HealingItem)
    {
        if (ShouldBreakOffHeal())
        {
            CancelHeal();
            return false;
        }
        StopMoving();
        if (Now < HealUntil)
        {
            return true;
        }
        const FCoreAthenaBotConsumable* Info = GetConsumableInfo(HealingItem);
        const float Health = Pawn->GetHealth();
        const float Shield = Pawn->GetShield();
        const float MaxHealth = FMath::Max(Pawn->GetMaxHealth(), 1.0f);
        const float MaxShield = FMath::Max(Pawn->GetMaxShield(), 1.0f);
        if (Info && Info->OverTime > 0.0f)
        {
            HealOverTimeLeft = Info->OverTime;
            HealOverTimeAmount = Info->AmountPerTick;
            HealOverTimeTickRate = Info->TickRate;
            NextHealOverTimeTick = Now + Info->TickRate;
        }
        else if (Info && Info->Health > 0.0f && Health < FMath::Min(Info->HealthCap, MaxHealth))
        {
            Pawn->SetHealth(FMath::Min(Health + Info->Health, FMath::Min(Info->HealthCap, MaxHealth)));
        }
        if (Info && Info->OverTime <= 0.0f && Info->Shield > 0.0f && Shield < FMath::Min(Info->ShieldCap, MaxShield))
        {
            Pawn->SetShield(FMath::Min(Shield + Info->Shield, FMath::Min(Info->ShieldCap, MaxShield)));
        }
        LastHealthShield = Pawn->GetHealth() + Pawn->GetShield();
        ++Heals;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s uses %s: %.0f health, %.0f shield (was %.0f, %.0f)"), *BotName, *NameOf(HealingItem), Pawn->GetHealth(), Pawn->GetShield(), Health, Shield);
        if (--HeldCount(Consumables, HealingItem) <= 0)
        {
            Consumables.Remove(HealingItem);
        }
        SyncSpectatorInventory();
        CancelHeal();
        NextHealCheck = Now + 0.5f;
        return true;
    }
    // Any enemy in sight kept it from starting, however far off: bots went without a shield, the potions on them.
    if (Now < NextHealCheck || Consumables.Num() == 0 || IsHealThreatened(Now))
    {
        return false;
    }
    NextHealCheck = Now + 1.0f;
    // Not in the storm (the bot runs out of it first), unless it wouldn't get out alive.
    FVector Center;
    float Radius = 0.0f;
    float StormDamage = 0.0f;
    const bool bInStorm = Manager->GetCurrentSafeZone(Center, Radius) && Dist2D(LastKnownPosition, Center) > Radius;
    if (bInStorm && !NeedsHealInStorm(Now, StormDamage))
    {
        return false;
    }
    // Which items may be used: the healing skill set's (AI_skill_phoebe_bot_healing): an item its HealthItems or
    // ShieldItems list is used while that resource is under the highest threshold of an entry listing it (a bandage
    // under 70 health, a medkit under 85, a small shield under 40 shield, a shield potion under 80, a Chug Jug under 40
    // of either) and below the item's own cap (its ability's HealingCap / SmallShieldCap). Core's best guess at
    // UFortAthenaAIBotEvaluator_Heal's use of them: its body wasn't read (no 11.x IDB served for it). An item no entry
    // lists (a build whose items lack those tags) keeps Core's own rule: at least 40 % of what it gives, and 25 or its
    // half. Among the usable ones, the one that restores most for its time (Core's).
    const float Health = Pawn->GetHealth();
    const float Shield = Pawn->GetShield();
    const float MaxHealth = FMath::Max(Pawn->GetMaxHealth(), 1.0f);
    const float MaxShield = FMath::Max(Pawn->GetMaxShield(), 1.0f);
    UFortItemDefinition* Best = nullptr;
    float BestScore = 0.0f;
    for (const TPair<UFortItemDefinition*, int32_t>& Held : Consumables)
    {
        UFortItemDefinition* const Definition = Held.Key;
        const FCoreAthenaBotConsumable* Info = Held.Value > 0 ? GetConsumableInfo(Definition) : nullptr;
        // One Slurp Juice at a time, and none in the storm, which it is too slow for.
        if (!Info || (Info->OverTime > 0.0f && (bInStorm || HealOverTimeLeft > 0.0f)))
        {
            continue;
        }
        const float HealthGain = FMath::Min(Info->Health, FMath::Max(FMath::Min(Info->HealthCap, MaxHealth) - Health, 0.0f));
        const float ShieldGain = FMath::Min(Info->OverTime > 0.0f ? Info->OverTime - HealthGain : Info->Shield, FMath::Max(FMath::Min(Info->ShieldCap, MaxShield) - Shield, 0.0f));
        const float Worth = Info->OverTime > 0.0f ? Info->OverTime : Info->Health + Info->Shield;
        // No time left for the item and the way into the circle, which would put the item away (Tick).
        if (!bInStorm && ShouldHeadForSafeZone(Now + Info->UseTime, SafeZoneHealSpareTime))
        {
            continue;
        }
        if (bInStorm)
        {
            // The storm goes past the shield. Only what it lives to finish and gives back more than the storm takes meanwhile.
            const float Lost = StormDamage * Info->UseTime;
            const float Gain = FMath::Min(Info->Health, FMath::Max(FMath::Min(Info->HealthCap, MaxHealth) - (Health - Lost), 0.0f));
            if (Health <= Lost + 1.0f || Gain <= Lost)
            {
                continue;
            }
        }
        else if (Info->HealthItemsEntries || Info->ShieldItemsEntries)
        {
            const bool bForHealth = HealthGain > 0.0f && Health < HealingItemsUseThreshold(Info->HealthItemsEntries, AIBotSkills.HealthItemsUseThresholds);
            const bool bForShield = ShieldGain > 0.0f && Shield < HealingItemsUseThreshold(Info->ShieldItemsEntries, AIBotSkills.ShieldItemsUseThresholds);
            if (!bForHealth && !bForShield)
            {
                continue;
            }
        }
        else if (HealthGain + ShieldGain < FMath::Min(Worth * 0.5f, 25.0f) || (HealthGain + ShieldGain) < Worth * 0.4f)
        {
            continue;
        }
        // The Slurp Juice's time is its ticks' as well: what restores at once comes first.
        const float Score = (HealthGain * 1.2f + ShieldGain) / (Info->UseTime + Info->OverTime / Info->AmountPerTick * Info->TickRate);
        if (Score > BestScore)
        {
            BestScore = Score;
            Best = Definition;
        }
    }
    if (!Best)
    {
        return false;
    }
    StopFiring();
    StopMoving();
    CancelReload();
    HealingItem = Best;
    bHealingInStorm = bInStorm;
    HealStartTime = Now;
    HealThreatWeapon = nullptr;
    HealUntil = Now + GetConsumableInfo(Best)->UseTime;
    // The item in the bot's hands while it uses it, as players see a player's.
    if (UFortWeaponItemDefinition* ItemWeapon = Cast<UFortWeaponItemDefinition>(Best))
    {
        if (AFortWeapon* Held = TimedStep(*this, L"equip", ItemWeapon, [&] { return Pawn->EquipWeaponDefinition(ItemWeapon, FGuid::NewGuid()); }))
        {
            EquippedWeapon = Held;
            EquippedIndex = -1;
            bPickaxeEquipped = false;
        }
        // Its use as players see it: the fire ability's montage (GA_Athena_Bandage's AnimMontageInfo: WrapBandages_Athena
        // at 0.75).
        FBotUpdateStep Step(*this, L"use animation of", reinterpret_cast<const UObject*>(ItemWeapon));
        UProperty* AbilityProperty = reinterpret_cast<UObject*>(ItemWeapon)->GetClass()->FindPropertyByName(FName(L"PrimaryFireAbility", FNAME_Find));
        UClass* AbilityClass = AbilityProperty ? reinterpret_cast<TAssetSubclassOf<UObject>*>(reinterpret_cast<uint8_t*>(ItemWeapon) + AbilityProperty->GetOffset_ForInternal())->LoadSynchronous() : nullptr;
        float PlayRate = 1.0f;
        UObject* Montage = AbilityClass ? ObjectOf(AbilityClass->GetDefaultObject(), L"AnimMontageInfo", L"MontageToPlay", &PlayRate, L"AnimPlayRate") : nullptr;
        if (!Montage && AbilityClass)
        {
            // GA_Athena_MedConsumable_Parent's (10.00+).
            Montage = ObjectOf(AbilityClass->GetDefaultObject(), L"MontageInfo", L"MontageToPlay", &PlayRate, L"AnimPlayRate");
        }
        if (Montage)
        {
            PlayReplicatedMontage(Montage, PlayRate);
        }
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s starts using %s (%.0f health, %.0f shield, %.1f s%s)"), *BotName, *NameOf(Best), Health, Shield, HealUntil - Now,
        bInStorm ? *FString::Printf(L", in the storm, which takes %.1f a second", StormDamage) : L"");
    // Sometimes it boxes itself in to heal (21.40's UFortAthenaAIBotEvaluator_Bunker, its HealingStatusKey).
    if (!bInStorm && !bHeadingForSafeZone)
    {
        Bunker(Now, nullptr, false);
    }
    return true;
#else
    return false;
#endif
}

void FCoreAthenaBotController::CancelHeal()
{
    CancelThrow();
    if (!HealingItem)
    {
        return;
    }
    HealingItem = nullptr;
    bHealingInStorm = false;
    HealUntil = 0.0f;
    PlayReplicatedMontage(nullptr, 0.0f, true);
    EquipAfterItem(BestWeaponIndex());
}

void FCoreAthenaBotController::EquipAfterItem(int32_t WeaponIndex)
{
    if (HasUsableWeapon())
    {
        EquipWeapon(WeaponIndex);
    }
    else if (AFortPlayerPawnAthena* Pawn = GetPawn())
    {
        if (UFortWeaponItemDefinition* PickaxeWeapon = GetPickaxeWeapon())
        {
            EquippedWeapon = TimedStep(*this, L"equip", PickaxeWeapon, [&] { return Pawn->EquipWeaponDefinition(PickaxeWeapon, PickaxeItemGuid()); });
            bPickaxeEquipped = true;
            EquippedIndex = -1;
        }
    }
}

void FCoreAthenaBotController::DropThrowableOverSlots()
{
#if WITH_SERVER_CODE
    if (Throwables.Num() == 0 || WeaponList.Num() + Consumables.Num() + Throwables.Num() <= MaxWeapons + MaxConsumableKinds)
    {
        return;
    }
    CancelThrow();
    for (const TPair<UFortItemDefinition*, int32_t>& Stack : Throwables)
    {
        DropItem(Stack.Key, Stack.Value, 0);
    }
    Throwables.Empty();
#endif
}

bool FCoreAthenaBotController::AimThrow(const FCoreAthenaBotThrowable& Throwable, AFortPawn* Target, FVector& OutStart, FVector& OutDirection, float& OutSpeed) const
{
#if WITH_SERVER_CODE
    AFortPlayerPawnAthena* const Pawn = GetPawn();
    ACharacter* const Character = Pawn ? static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn)) : nullptr;
    UCharacterMovementComponent* const Movement = Character ? static_cast<UCharacterMovementComponent*>(Character->CharacterMovement) : nullptr;
    // The world's gravity (2800 in Battle Royale): the pawn's movement's without its own scale.
    const float PawnGravityScale = NumberOf(reinterpret_cast<UObject*>(Movement), L"GravityScale", 1.0f);
    const float WorldGravity = Movement && PawnGravityScale > 0.0f ? -reinterpret_cast<UMovementComponent*>(Movement)->GetGravityZ() / PawnGravityScale : 0.0f;
    const float Gravity = WorldGravity * Throwable.GravityScale;
    if (Gravity <= 1.0f || !Target)
    {
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    const FVector TargetLocation = LocationOf(Target);
    const FVector Toward = Direction2D(Location, TargetLocation);
    const FVector& Offset = Throwable.GrenadeTargetingOriginOffset;
    OutStart = Location + Toward * Offset.X + FVector(-Toward.Y, Toward.X, 0.0f) * Offset.Y + FVector(0.0f, 0.0f, Offset.Z);
    // The feet, a capsule's half height below.
    const FVector Body(TargetLocation.X, TargetLocation.Y, TargetLocation.Z - (bThrowAtFeet ? 85.0f : 0.0f));
    constexpr float DegreesPerRadian = 180.0f / 3.1415926535897932f;
    FVector Aim = Body + AimError;
    float Pitch = 0.0f;
    float FlightTime = 0.0f;
    // The speed depends on the pitch and the lead on the flight time: both settle in a few rounds.
    for (int32_t Round = 0; Round < 3; ++Round)
    {
        const float SpeedAlpha = (FMath::Clamp(Pitch, Throwable.MinSpeedPitch, Throwable.MaxSpeedPitch) - Throwable.MinSpeedPitch) / FMath::Max(Throwable.MaxSpeedPitch - Throwable.MinSpeedPitch, 1.0f);
        OutSpeed = FMath::Lerp(Throwable.GrenadeSpeedMin, Throwable.GrenadeSpeedMax, SpeedAlpha);
        const float Across = FMath::Max(Dist2D(OutStart, Aim), 1.0f);
        const float Up = Aim.Z - OutStart.Z;
        const float SpeedSquared = OutSpeed * OutSpeed;
        const float Root = SpeedSquared * SpeedSquared - Gravity * (Gravity * Across * Across + 2.0f * Up * SpeedSquared);
        if (Root < 0.0f)
        {
            return false;
        }
        // The lower of the two arcs.
        const float Angle = FMath::Atan2(SpeedSquared - FMath::Sqrt(Root), Gravity * Across);
        Pitch = Angle * DegreesPerRadian;
        FlightTime = Across / FMath::Max(OutSpeed * FMath::Cos(Angle), 1.0f);
        Aim = Body + AimError + TrackedVelocity * FlightTime;
    }
    if (Pitch > Throwable.MaxTossPitch)
    {
        return false;
    }
    const FVector Along = Direction2D(OutStart, Aim);
    OutDirection = Along * FMath::Cos(Pitch / DegreesPerRadian) + FVector(0.0f, 0.0f, FMath::Sin(Pitch / DegreesPerRadian));

    // Nothing in the arc's way before it is about there, and no player of the bot's team where it comes down (5 m, the
    // explosion's sphere).
    constexpr float ExplosionRadius = 500.0f;
    for (AFortPlayerPawnAthena* Teammate : Manager->PlayerTeammatesOf(this))
    {
        if ((LocationOf(Teammate) - Aim).Size() < ExplosionRadius)
        {
            return false;
        }
    }
    constexpr int32_t Segments = 6;
    FVector From = OutStart;
    for (int32_t Segment = 1; Segment <= Segments; ++Segment)
    {
        const float Time = FlightTime * static_cast<float>(Segment) / static_cast<float>(Segments);
        const FVector To = OutStart + OutDirection * (OutSpeed * Time) - FVector(0.0f, 0.0f, 0.5f * Gravity * Time * Time);
        UObject* Blocker = nullptr;
        FVector BlockedAt;
        if (!HasClearShot(Pawn, From, To, Target, &Blocker, &BlockedAt))
        {
            return (BlockedAt - Aim).Size() < ExplosionRadius * 0.5f;
        }
        From = To;
    }
    return true;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::StartThrow(float Now, AFortPawn* Target, float Distance)
{
#if WITH_SERVER_CODE
    // Core's: never nearer than this, whatever a build's own MidRange row says (the explosion takes its thrower too).
    constexpr float MinThrowDistance = 1500.0f;
    // MidRange's plateau (100 at 32 to 48 m; 2 or 3 elsewhere).
    constexpr float MinEffectiveness = 50.0f;
    AFortPlayerPawnAthena* const Pawn = GetPawn();
    const FCoreAthenaBotRangedWeaponSkill& Skill = AIBotSkills.RangedWeaponSkills[static_cast<int32_t>(ECoreAthenaBotRangedWeaponCategory::Throwable)];
    if (Throwables.Num() == 0 || !Pawn || State != ECoreAthenaBotState::Landed || !bHasVisualLineOfSightOnTarget || Target->bIsDBNO || Now < NextThrowTime || Now < BurstUntil || ReloadIndex >= 0
        || bPickaxeEquipped || EquippedIndex < 0 || bEvasiveJumping || Distance < MinThrowDistance || Now < TargetAcquiredTime + TargetSightReactionTime + Skill.DelayBeforeFirstShot || !CanFireWeapon()
        || EffectiveDistanceValue(L"MidRange", Distance) < MinEffectiveness)
    {
        return false;
    }
    UFortItemDefinition* Definition = nullptr;
    for (const TPair<UFortItemDefinition*, int32_t>& Stack : Throwables)
    {
        Definition = Stack.Value > 0 ? Stack.Key : Definition;
    }
    const FCoreAthenaBotThrowable* const Info = Definition ? GetThrowableInfo(Definition) : nullptr;
    FVector Start;
    FVector Direction;
    float Speed = 0.0f;
    bThrowAtFeet = FMath::FRand() < AIBotSkills.Aiming.ThrowableChanceToAimAtTargetFeet;
    if (!Info || !AimThrow(*Info, Target, Start, Direction, Speed))
    {
        NextThrowTime = Now + 1.0f;
        return false;
    }
    StopFiring();
    SetTargeting(false);
    FGuid& Guid = ThrowableWeaponGuids.FindOrAdd(Definition);
    if (!Guid.IsValid())
    {
        Guid = FGuid::NewGuid();
    }
    AFortWeapon* const Weapon = TimedStep(*this, L"equip", Info->ItemDefinition, [&] { return Pawn->EquipWeaponDefinition(Info->ItemDefinition, Guid); });
    if (!Weapon)
    {
        NextThrowTime = Now + 30.0f;
        return false;
    }
    EquippedWeapon = Weapon;
    EquippedIndex = -1;
    EquipReadyTime = LastTickTime + EquipTimeOf(Weapon);
    ThrowingItem = Definition;
    ThrowStartTime = Now;
    ThrowReleaseTime = 0.0f;
    ThrowEndTime = 0.0f;
    ThrowStart = Start;
    ThrowDirection = Direction;
    ThrowSpeed = Speed;
    ThrowAimedTime = Now;
    return true;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::TickThrow(float Now)
{
#if WITH_SERVER_CODE
    // How long the bot waits to be able to throw, and how long the arm takes to let go (Core's: the ability throws at the
    // Triggered of its MontageInfo's GrenadeFrag_Cook_Outro).
    constexpr float MaxWait = 3.0f;
    constexpr float ReleaseDelay = 0.15f;
    if (!ThrowingItem)
    {
        return false;
    }
    AFortPlayerPawnAthena* const Pawn = GetPawn();
    AFortWeapon* const Weapon = EquippedWeapon.Get();
    const FCoreAthenaBotThrowable* const Info = GetThrowableInfo(ThrowingItem);
    // Something else came into its hands meanwhile (a weapon it was given).
    if (!Pawn || !Info || !Weapon || static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData) != Info->ItemDefinition)
    {
        ThrowingItem = nullptr;
        return false;
    }
    StopFiring();
    SetTargeting(false);
    StopMoving();
    if (ThrowEndTime > 0.0f)
    {
        if (Now >= ThrowEndTime)
        {
            CancelThrow();
        }
        return true;
    }
    AFortPawn* const Target = CurrentTarget.Get();
    // It fights on with its gun for a while before it tries again: tried again a second later, a throw that kept failing left
    // the bot changing between the grenade and its gun, shooting nothing for up to 37 s.
    constexpr float RetryDelay = 20.0f;
    // The throw's own montage holsters the grenade a frame or two after it starts (14.30: bWeaponHolstered set 0.03 to 0.1 s
    // into GrenadeFrag_Cook_Outro), so once the arm moves only a skydive or a glide ends the throw.
    const bool bCanThrow = ThrowReleaseTime > 0.0f ? !Pawn->bIsSkydiving && !Pawn->bIsParachuteOpen : CanFireWeapon();
    if (!Target || Target->bIsDying || Target->bIsDBNO || !bCanThrow || Now - ThrowStartTime > MaxWait)
    {
        NextThrowTime = Now + RetryDelay;
        CancelThrow();
        return false;
    }
    // A target behind a tree for one frame doesn't end the throw: the bot waits for it, and lets go where it last aimed once
    // the arm moves.
    if (bHasVisualLineOfSightOnTarget)
    {
        FVector Start;
        FVector Direction;
        float Speed = 0.0f;
        if (AimThrow(*Info, Target, Start, Direction, Speed))
        {
            ThrowStart = Start;
            ThrowDirection = Direction;
            ThrowSpeed = Speed;
            ThrowAimedTime = Now;
        }
        LastTargetInSightTime = Now;
        LastTargetSeenTime = Now;
    }
    FaceTowards(LocationOf(Pawn) + ThrowDirection * 1000.0f, Now, 0.5f);
    const UObject* const Ability = WeaponFireAbilityOf(Pawn, Weapon);
    if (ThrowReleaseTime <= 0.0f)
    {
        if (ThrowAimedTime >= Now && Now >= EquipReadyTime && FacingError() < 20.0f)
        {
            ThrowReleaseTime = Now + ReleaseDelay;
            if (UObject* const Montage = ObjectOf(Ability, L"MontageInfo", L"MontageToPlay"))
            {
                PlayReplicatedMontage(Montage, 1.0f);
            }
        }
        return true;
    }
    if (Now < ThrowReleaseTime)
    {
        return true;
    }
    ThrowEndTime = Now + NumberOf(Ability, L"PostThrowEndDelay", 0.4f);
    const FCoreAthenaBotRangedWeaponSkill& Skill = AIBotSkills.RangedWeaponSkills[static_cast<int32_t>(ECoreAthenaBotRangedWeaponCategory::Throwable)];
    NextThrowTime = Now + RollWithDeviation(Skill.TriggerHoldDuration, Skill.TriggerHoldDeviationTime) + RollWithDeviation(Skill.DelayBetweenShots, Skill.DelayDeviationTimeBetweenShots);
    const float Distance = (LocationOf(Target) - ThrowStart).Size();
    if (!FireProjectile(Weapon, ThrowStart, ThrowDirection, nullptr, false, Info, ThrowSpeed))
    {
        // The game's way doesn't make this one (FireProjectile says why): the bot leaves its throwables alone.
        NextThrowTime = Now + 600.0f;
        return true;
    }
    NoteShot(Target, Distance, Now);
    int32_t& Held = HeldCount(Throwables, ThrowingItem);
    --Held;
    if (Throws++ == 0)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s throws its first %s at %s %.0f m away (%s, %.0f degrees up, %d left)"), *BotName, *NameOf(ThrowingItem), *NameOf(Target), Distance / 100.0f,
            bThrowAtFeet ? L"at the feet" : L"at the body", ThrowDirection.Rotation().Pitch, Held);
    }
    if (Held <= 0)
    {
        Throwables.Remove(ThrowingItem);
    }
    SyncSpectatorInventory();
    return true;
#else
    return false;
#endif
}

void FCoreAthenaBotController::CancelThrow()
{
    if (!ThrowingItem)
    {
        return;
    }
    ThrowingItem = nullptr;
    if (ThrowReleaseTime > 0.0f && ThrowEndTime <= 0.0f)
    {
        PlayReplicatedMontage(nullptr, 0.0f, true);
    }
    AFortPawn* const Target = CurrentTarget.Get();
    const float Distance = Target && bHasVisualLineOfSightOnTarget ? (LocationOf(Target) - LastKnownPosition).Size() : AIBotSkills.DefaultWeaponSelectionDistance;
    EquipAfterItem(LoadedWeaponIndexFor(WeaponIndexForRange(Distance), Distance));
}

bool FCoreAthenaBotController::AvoidProjectiles(float Now)
{
#if WITH_SERVER_CODE
    // Core's from here: one that lands this near without the bot looking is heard; the time it is run from at most; and how
    // far ahead a thrown one's way is looked at.
    constexpr float HeardDistance = 400.0f;
    constexpr float MaxAvoidTime = 5.0f;
    constexpr float LookAheadTime = 0.5f;
    AFortPlayerPawnAthena* const Pawn = GetPawn();
    if (!Pawn || State != ECoreAthenaBotState::Landed || Pawn->bIsDBNO || IsReviving())
    {
        AvoidedProjectile = nullptr;
        return false;
    }
    const FCoreAthenaBotEvasiveManeuversSkills& Skills = AIBotSkills.EvasiveManeuvers;
    const FVector Location = LocationOf(Pawn);
    AActor* Projectile = AvoidedProjectile.Get();
    if (Projectile && (!FCoreAthenaBotManager::IsLiveExplosive(Projectile) || Now > AvoidProjectileTime + MaxAvoidTime || (Now >= AvoidProjectileTime && (LocationOf(Projectile) - Location).Size() >= AvoidProjectileDistance)))
    {
        // Away from it, or it went off. One it didn't get away from in time isn't run from again for a moment.
        NextAvoidProjectileCheck = Now + (Now > AvoidProjectileTime + MaxAvoidTime ? 3.0f : 0.1f);
        AvoidedProjectile = nullptr;
        Projectile = nullptr;
        StopMoving();
    }
    if (!Projectile)
    {
        if (Now < NextAvoidProjectileCheck)
        {
            return false;
        }
        NextAvoidProjectileCheck = Now + 0.1f;
        float Nearest = Skills.AvoidProjectilesEvasiveDistanceMin;
        const float Radians = FacingYaw * (3.1415926535897932f / 180.0f);
        const FVector Facing(FMath::Cos(Radians), FMath::Sin(Radians), 0.0f);
        const FVector Eye(Location.X, Location.Y, Location.Z + 60.0f);
        for (const TWeakObjectPtr<AActor>& Entry : Manager->GetThrownExplosives())
        {
            AActor* const Candidate = Entry.Get();
            if (!Candidate || !FCoreAthenaBotManager::IsLiveExplosive(Candidate))
            {
                continue;
            }
            // A teammate's doesn't hurt it, its own does.
            const APawn* const Thrower = Candidate->Instigator;
            if (Thrower && Thrower != reinterpret_cast<APawn*>(Pawn) && Manager->TeamOfPawn(Thrower) == Team)
            {
                continue;
            }
            const FVector At = LocationOf(Candidate);
            const float Away = (At - Location).Size();
            // The nearest it comes on its way; one just thrown leaves its thrower.
            const FVector Ahead = Candidate->GetVelocity() * LookAheadTime;
            const float AheadSquared = Ahead.SizeSquared();
            const float Alpha = AheadSquared > 1.0f ? FMath::Clamp(((Location - At) | Ahead) / AheadSquared, 0.0f, 1.0f) : 0.0f;
            const float Distance = (At + Ahead * Alpha - Location).Size();
            if (Thrower == reinterpret_cast<APawn*>(Pawn) && AheadSquared > 150.0f * 150.0f)
            {
                continue;
            }
            if (Away > Skills.AvoidProjectilesReactionDistanceMax || Distance >= Nearest || (Away > HeardDistance && (Direction2D(Location, At) | Facing) < 0.3f))
            {
                continue;
            }
            UObject* Blocker = nullptr;
            if (IsBlocked(Pawn, Eye, FVector(At.X, At.Y, At.Z + 10.0f), &Blocker) && Blocker != reinterpret_cast<UObject*>(Candidate))
            {
                continue;
            }
            Nearest = Distance;
            Projectile = Candidate;
        }
        if (!Projectile)
        {
            return false;
        }
        AvoidedProjectile = Projectile;
        AvoidProjectileTime = Now + RandomRange(Skills.AvoidProjectilesReactionTimeMin, Skills.AvoidProjectilesReactionTimeMax);
        AvoidProjectileDistance = RandomRange(Skills.AvoidProjectilesEvasiveDistanceMin, Skills.AvoidProjectilesEvasiveDistanceMax);
        AvoidProjectileGoalUntil = 0.0f;
        static int32_t Logged = 0;
        if (Logged++ < 40)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s runs from a %s %.1f m away"), *BotName, *Projectile->GetClass()->GetName(), (LocationOf(Projectile) - Location).Size() / 100.0f);
        }
    }
    if (Now < AvoidProjectileTime)
    {
        return false;
    }
    StopFiring();
    SetTargeting(false);
    CancelHeal();
    ClearBuildingQueue();
    if (HarvestTarget.Get())
    {
        StopHarvesting();
    }
    if (Now >= AvoidProjectileGoalUntil || Dist2D(Location, AvoidProjectileGoal) < 100.0f)
    {
        AvoidProjectileGoalUntil = Now + 0.75f;
        const FVector At = LocationOf(Projectile);
        // Straight away from it, else to the side that is free.
        const FVector Away = Dist2D(At, Location) > 10.0f ? Direction2D(At, Location) : RotateYaw(FVector(1.0f, 0.0f, 0.0f), RandomRange(0.0f, 360.0f));
        const float Run = FMath::Max(AvoidProjectileDistance - (At - Location).Size(), 0.0f) + 200.0f;
        const FVector Knee(Location.X, Location.Y, Location.Z - 30.0f);
        AvoidProjectileGoal = Location + Away * Run;
        static constexpr float Angles[] = { 0.0f, 45.0f, -45.0f, 90.0f, -90.0f };
        for (const float Angle : Angles)
        {
            const FVector Direction = RotateYaw(Away, Angle);
            if (!IsBlocked(Pawn, Knee, Knee + Direction * 300.0f))
            {
                AvoidProjectileGoal = Location + Direction * Run;
                break;
            }
        }
    }
    // It turns its back and runs, whoever it was looking at.
    FaceTowards(FVector(AvoidProjectileGoal.X, AvoidProjectileGoal.Y, Location.Z + 60.0f), Now, 0.1f);
    MoveTowards(AvoidProjectileGoal, Now, 50.0f);
    return true;
#else
    return false;
#endif
}

void FCoreAthenaBotController::OnMatchEnded(float Now)
{
#if WITH_SERVER_CODE
    // The manager's update stops with the match: a held trigger kept the gun's looping fire effects going over the winners'
    // screen, and a bot on a path ran on.
    AFortPlayerPawnAthena* const Pawn = GetPawn();
    if (!Pawn || Pawn->IsPendingKill() || Pawn->bIsDying || (State != ECoreAthenaBotState::Landed && State != ECoreAthenaBotState::Skydiving))
    {
        return;
    }
    StopFiring();
    if (State != ECoreAthenaBotState::Landed)
    {
        return;
    }
    SetTargeting(false);
    StopCrouch(Now);
    CancelHeal();
    ClearBuildingQueue();
    if (HarvestTarget.Get())
    {
        StopHarvesting();
    }
    if (IsReviving())
    {
        EndReviveInteraction();
        ReviveDoneAt = 0.0f;
    }
    StopMoving();
    const AFortPlayerStateAthena* const PlayerState = GetPlayerState();
    if (PlayerState && PlayerState->Place == 1 && !Pawn->bIsDBNO)
    {
        VictoryEmoteTime = Now + RandomRange(0.7f, 2.5f);
    }
#endif
}

bool FCoreAthenaBotController::TickVictoryEmote(float Now)
{
#if WITH_SERVER_CODE
    if (VictoryEmoteTime <= 0.0f || Now < VictoryEmoteTime)
    {
        return VictoryEmoteTime > 0.0f;
    }
    AFortPlayerPawnAthena* const Pawn = GetPawn();
    const UCharacterMovementComponent* const Movement = Pawn ? static_cast<ACharacter*>(reinterpret_cast<APawn*>(Pawn))->CharacterMovement : nullptr;
    if (!Movement || Pawn->IsPendingKill() || Pawn->bIsDying || Pawn->bIsDBNO)
    {
        VictoryEmoteTime = 0.0f;
        return false;
    }
    // Still in the air, or not yet standing (PlayEmote): a moment later.
    if (Movement->MovementMode != MoveWalking || !PlayEmote(Now, 10.0f))
    {
        VictoryEmoteTime = Now + 0.25f;
        return true;
    }
    VictoryEmoteTime = 0.0f;
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s dances for its win"), *BotName);
#endif
    return false;
}

bool FCoreAthenaBotController::EscapeArmedEnemy(float Now, const wchar_t*& OutIntent)
{
#if WITH_SERVER_CODE
    // Core's: what a player without a gun does. Phoebe's evaluators have no such case (its bots loot on, unarmed).
    AFortPlayerPawnAthena* Pawn = GetPawn();
    AFortPawn* Threat = CurrentTarget.Get();
    bCornered = false;
    if (!Pawn || !Threat || Threat->bIsDying || Threat->bIsDBNO || State != ECoreAthenaBotState::Landed || HasUsableWeapon())
    {
        return false;
    }
    const FCoreAthenaBotController* ThreatBot = Manager->FindBot(reinterpret_cast<UObject*>(Threat));
    AFortWeapon* const ThreatWeapon = AFortPawn::HasCurrentWeapon() ? static_cast<AFortWeapon*>(Threat->CurrentWeapon) : nullptr;
    if (ThreatBot ? !ThreatBot->HasUsableWeapon() : !ThreatWeapon || !Cast<UFortWeaponRangedItemDefinition>(static_cast<UFortWeaponItemDefinition*>(ThreatWeapon->WeaponData)))
    {
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    const FVector ThreatLocation = bHasVisualLineOfSightOnTarget ? LocationOf(Threat) : LastSeenTargetLocation;
    const float ThreatDistance = (ThreatLocation - Location).Size();
    if (ThreatDistance > EscapeEnemyRange)
    {
        return false;
    }
    // The nearest gun the bot gets to first, and not towards the enemy unless it lies at its feet.
    AFortPickup* Gun = EscapeGun.Get();
    if (Gun && (Gun->bPickedUp || Gun->IsPendingKill() || Gun != LootTarget.Get() || IsUnreachable(Gun)))
    {
        Gun = nullptr;
    }
    const FVector ToThreat = Direction2D(Location, ThreatLocation);
    if (!Gun && Now >= NextEscapeGunSearch)
    {
        NextEscapeGunSearch = Now + 1.0f;
        float Best = EscapeGunRange;
        SafeLocationCheckInputData SafeLocation;
        PrepareSafeLocationBatchCheck(SafeLocation, Now);
        for (const FCoreAthenaBotLoot& Entry : Manager->GetLoot())
        {
            AFortPickup* Pickup = Entry.Pickup.Get();
            const float Distance = (Entry.Location - Location).Size();
            if (!Entry.bWeapon || Distance >= Best || !Pickup || Pickup->bPickedUp || IsUnreachable(Pickup) || IsTakenByTeammate(Pickup) || FMath::Abs(Entry.Location.Z - Location.Z) > 800.0f
                || (Entry.Location - ThreatLocation).Size() <= Distance || (Distance > 500.0f && (Direction2D(Location, Entry.Location) | ToThreat) > 0.5f)
                || Manager->IsBehindBarrier(Location, Entry.Location) || !WantsPickup(Pickup->PrimaryPickupItemEntry, true, false) || !EstimateIfSafeToReachLocationBatch(SafeLocation, Entry.Location))
            {
                continue;
            }
            Best = Distance;
            Gun = Pickup;
        }
        if (Gun)
        {
            if (Gun != LootTarget.Get())
            {
                LootTarget = Gun;
                LootTargetTime = Now;
                LastLootPursuit = Now;
            }
            static int32_t LoggedGuns = 0;
            if (LoggedGuns++ < 20)
            {
                UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s has no gun and runs from %s, %.0f m away, for one %.0f m away"), *BotName, *NameOf(Threat), ThreatDistance / 100.0f, Best / 100.0f);
            }
        }
    }
    EscapeGun = Gun;
    if (Gun)
    {
        EscapeCoverEndTime = 0.0f;
        KeptLootTarget = Gun;
        SetGoal(ECoreAthenaBotGoal::Loot, Now);
        if (Loot(Now, EscapeGunRange))
        {
            OutIntent = L"loot";
            return true;
        }
        EscapeGun = nullptr;
    }
    // Else out of its sight for a moment: the nearest place around the bot, not towards the enemy, that something solid
    // hides and that it can walk straight to.
    const bool bThere = Dist2D(Location, EscapeCover) < 100.0f;
    if (Now < EscapeCoverEndTime && bThere && bHasVisualLineOfSightOnTarget)
    {
        EscapeCoverEndTime = 0.0f;
        NextEscapeCoverSearch = Now;
    }
    if (Now >= EscapeCoverEndTime && Now >= NextEscapeCoverSearch && bHasVisualLineOfSightOnTarget)
    {
        NextEscapeCoverSearch = Now + 2.0f;
        static constexpr float Distances[] = { 400.0f, 900.0f };
        static constexpr float Angles[] = { 0.0f, 45.0f, -45.0f, 90.0f, -90.0f };
        const FVector Eye(ThreatLocation.X, ThreatLocation.Y, ThreatLocation.Z + 60.0f);
        const FVector Knee(Location.X, Location.Y, Location.Z - 30.0f);
        bool bFound = false;
        for (const float Distance : Distances)
        {
            for (const float Angle : Angles)
            {
                const FVector Offset = RotateYaw(ToThreat * -1.0f, Angle) * Distance;
                const FVector Spot(Location.X + Offset.X, Location.Y + Offset.Y, Location.Z);
                if (!bFound && IsBlocked(Pawn, Eye, FVector(Spot.X, Spot.Y, Spot.Z + 60.0f)) && !IsBlocked(Pawn, Knee, FVector(Spot.X, Spot.Y, Knee.Z)))
                {
                    bFound = true;
                    EscapeCover = Spot;
                    EscapeCoverEndTime = Now + Distance / 400.0f + RandomRange(2.0f, 4.0f);
                    // Then it goes looking for a gun again.
                    NextEscapeCoverSearch = EscapeCoverEndTime + 8.0f;
                    static int32_t LoggedCovers = 0;
                    if (LoggedCovers++ < 20)
                    {
                        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s has no gun and hides from %s, %.0f m away"), *BotName, *NameOf(Threat), ThreatDistance / 100.0f);
                    }
                }
            }
        }
    }
    if (Now < EscapeCoverEndTime)
    {
        OutIntent = L"cover";
        if (Dist2D(Location, EscapeCover) < 100.0f)
        {
            StopMoving();
        }
        else
        {
            MoveTowards(EscapeCover, Now, 50.0f);
        }
        return true;
    }
    bCornered = bHasVisualLineOfSightOnTarget;
    return false;
#else
    return false;
#endif
}

bool FCoreAthenaBotController::LootHealing(float Now)
{
#if WITH_SERVER_CODE
    // 21.40's Loot evaluator scores what the bot needs: hurt, the healing it lacks comes first. Out of a fight and not in
    // the storm (Heal's own conditions), its health or shield under the healing skill set's lowest use threshold (where
    // Epic's Heal evaluator uses any listed item; Core's guess before: health and shield together under 50) with nothing
    // it carries that would restore it.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    AFortPickup* const HealingTarget = KeptLootTarget.Get();
    KeptLootTarget = nullptr;
    if (!Pawn || IsInCombat(Now) || bHeadingForSafeZone)
    {
        return false;
    }
    const float Health = Pawn->GetHealth();
    const float Shield = Pawn->GetShield();
    const bool bNeedsHealth = Health < AIBotSkills.HealthItemsUseThresholds[0];
    const bool bNeedsShield = Shield < AIBotSkills.ShieldItemsUseThresholds[0];
    // Everyone lands without a shield: a gun comes before one.
    if (!bNeedsHealth && (!bNeedsShield || !HasUsableWeapon()))
    {
        return false;
    }
    const float MaxHealth = FMath::Max(Pawn->GetMaxHealth(), 1.0f);
    const float MaxShield = FMath::Max(Pawn->GetMaxShield(), 1.0f);
    const auto Helps = [&](const FCoreAthenaBotConsumable* Info)
    {
        return Info && ((bNeedsHealth && Info->Health > 0.0f && Health < FMath::Min(Info->HealthCap, MaxHealth) - 5.0f)
            || (bNeedsShield && Info->Shield > 0.0f && Shield < FMath::Min(Info->ShieldCap, MaxShield) - 5.0f));
    };
    for (const TPair<UFortItemDefinition*, int32_t>& Held : Consumables)
    {
        if (Held.Value > 0 && Helps(GetConsumableInfo(Held.Key)))
        {
            return false;
        }
    }
    AFortPickup* Current = LootTarget.Get();
    UFortItemDefinition* CurrentDefinition = Current ? Current->PrimaryPickupItemEntry.ItemDefinition : nullptr;
    bool bGoingForHealing = Current && !Current->bPickedUp && !Current->IsPendingKill() && Current == HealingTarget && CurrentDefinition && Helps(GetConsumableInfo(CurrentDefinition));
    if (!bGoingForHealing && Now >= NextHealingLootSearch)
    {
        NextHealingLootSearch = Now + 1.0f;
        const FVector Location = LocationOf(Pawn);
        float Best = 4000.0f;
        AFortPickup* Nearest = nullptr;
        SafeLocationCheckInputData SafeLocation;
        PrepareSafeLocationBatchCheck(SafeLocation, Now);
        for (const FCoreAthenaBotLoot& Entry : Manager->GetLoot())
        {
            const float Distance = (Entry.Location - Location).Size();
            if (!Entry.bConsumable || Distance >= Best || FMath::Abs(Entry.Location.Z - Location.Z) > 800.0f)
            {
                continue;
            }
            AFortPickup* Pickup = Entry.Pickup.Get();
            if (!Pickup || Pickup->bPickedUp || IsUnreachable(Pickup) || IsTakenByTeammate(Pickup) || Manager->IsBehindBarrier(Location, Entry.Location))
            {
                continue;
            }
            UFortItemDefinition* Definition = Pickup->PrimaryPickupItemEntry.ItemDefinition;
            if (WantsPickup(Pickup->PrimaryPickupItemEntry, false, true) && Helps(GetConsumableInfo(Definition)) && EstimateIfSafeToReachLocationBatch(SafeLocation, Entry.Location))
            {
                Best = Distance;
                Nearest = Pickup;
            }
        }
        if (Nearest)
        {
            UFortItemDefinition* NearestDefinition = Nearest->PrimaryPickupItemEntry.ItemDefinition;
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is low (%.0f health, %.0f shield) and goes for %s %.0f m away"), *BotName, Health, Shield, *NameOf(NearestDefinition), Best / 100.0f);
            // The one it was already after (before a fight, say) keeps its time.
            if (Nearest != Current)
            {
                LootTarget = Nearest;
                LootTargetTime = Now;
                LastLootPursuit = Now;
            }
            SetGoal(ECoreAthenaBotGoal::Loot, Now);
            bGoingForHealing = true;
        }
    }
    if (!bGoingForHealing)
    {
        return false;
    }
    KeptLootTarget = LootTarget;
    return Loot(Now, 4000.0f);
#else
    return false;
#endif
}

bool FCoreAthenaBotController::LootElimination(float Now)
{
#if WITH_SERVER_CODE
    // Core's. Past Loot's 15 m a bot went for its next chest first, and left what the player it had just shot dropped.
    AFortPlayerPawnAthena* Pawn = GetPawn();
    if (!Pawn || Now >= EliminationLootUntil || IsInCombat(Now))
    {
        return false;
    }
    const FVector Location = LocationOf(Pawn);
    const auto IsSpoils = [this](const FVector& Where)
    {
        return Dist2D(Where, EliminationLocation) < 600.0f && FMath::Abs(Where.Z - EliminationLocation.Z) < 500.0f;
    };
    // There: Loot takes what lies about.
    if (IsSpoils(Location))
    {
        EliminationLootUntil = 0.0f;
        return false;
    }
    AFortPickup* Current = LootTarget.Get();
    if (Current && !Current->bPickedUp && Goal == ECoreAthenaBotGoal::Loot && IsSpoils(LocationOf(Current)))
    {
        return Loot(Now, 7000.0f);
    }
    // The drops show up with the manager's next look at the floor.
    if (Now < NextEliminationLootSearch)
    {
        return false;
    }
    NextEliminationLootSearch = Now + 0.5f;
    FVector LeashAround;
    float LeashRadius = 0.0f;
    if ((GetSquadLeash(LeashAround, LeashRadius) && Dist2D(EliminationLocation, LeashAround) > LeashRadius) || !IsOkToReachLocation(EliminationLocation, Now) || Manager->IsBehindBarrier(Location, EliminationLocation))
    {
        return false;
    }
    float Best = 7000.0f;
    AFortPickup* Nearest = nullptr;
    for (const FCoreAthenaBotLoot& Entry : Manager->GetLoot())
    {
        AFortPickup* Pickup = Entry.Pickup.Get();
        if (!Pickup || Pickup->bPickedUp || !IsSpoils(Entry.Location) || FMath::Abs(Entry.Location.Z - Location.Z) >= 800.0f || IsUnreachable(Pickup) || IsTakenByTeammate(Pickup))
        {
            continue;
        }
        const float Distance = (Entry.Location - Location).Size();
        if (Distance < Best && WantsPickup(Pickup->PrimaryPickupItemEntry, Entry.bWeapon, Entry.bConsumable))
        {
            Best = Distance;
            Nearest = Pickup;
        }
    }
    if (!Nearest)
    {
        return false;
    }
    static int32_t Logged = 0;
    if (Logged++ < 40)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s goes for what the enemy it eliminated dropped, %.0f m away"), *BotName, Best / 100.0f);
    }
    LootTarget = Nearest;
    LootTargetTime = Now;
    LastLootPursuit = Now;
    NextLootSearch = Now + 1.0f;
    SetGoal(ECoreAthenaBotGoal::Loot, Now);
    return Loot(Now, 7000.0f);
#else
    return false;
#endif
}

void FCoreAthenaBotController::SetLandingSpot(const FVector& Spot, float Radius, float InJumpTime)
{
    bHasLandingSpot = true;
    LandingSpot = Spot;
    LandingRadius = Radius;
    JumpTime = InJumpTime;
}

float FCoreAthenaBotController::GetRandomJumpOffAngle() const
{
    // 12.10's UFortAthenaAIBotEvaluator_JumpOffBus::Evaluate (0xffff80090ef5af20) jumps once the angle between the
    // flight's direction and the bus-to-destination direction reaches the bot's own angle, drawn between its movement
    // skill set's JumpOffMinAngle and JumpOffMaxAngle (AI_skill_phoebe_bot_movement; rows from 11.11's Phoebe_SkillSets,
    // CL-10082788): before the bus passes its spot (under 90) or after it.
    const float Min = PhoebeSkillSetValue(L"Phoebe.Skill.Movement.JumpOffMinAngle", AIBotSkills.SkillLevel, { 65.0f, 65.0f, 65.0f, 65.0f, 65.0f, 65.0f, 70.0f, 75.0f, 65.0f });
    const float Max = PhoebeSkillSetValue(L"Phoebe.Skill.Movement.JumpOffMaxAngle", AIBotSkills.SkillLevel, { 115.0f, 115.0f, 115.0f, 115.0f, 115.0f, 115.0f, 110.0f, 105.0f, 115.0f });
    return RandomRange(Min, Max);
}

void FCoreAthenaBotController::FollowTeammateDrop(const FVector& Where, const FVector& Spot, bool bLanded, float Now)
{
    // Teammates drop together: on the bus, the bot jumps a moment after its player, aiming for the weapons around where
    // they are (JumpOffBus); falling, it heads for its own spot in their area (another building's loot, apart from the
    // player's and the other bots', SquadDropSpot), so the team lands in the same place but not in one building (CoreV2
    // #446: the bots landed on the player's roof).
    if (State == ECoreAthenaBotState::InAircraft)
    {
        if (!bFollowingDrop)
        {
            bFollowingDrop = true;
            bHasLandingSpot = true;
            LandingSpot = Spot;
            LandingRadius = 2500.0f;
            JumpTime = FMath::Min(JumpTime, Now + RandomRange(0.3f, 1.5f));
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s jumps after its player teammate"), *BotName);
        }
        return;
    }
    if (State == ECoreAthenaBotState::Skydiving)
    {
        if (!bFollowingDrop || Dist2D(Spot, DropTarget) > 500.0f)
        {
            static int32_t Logged = 0;
            if (bLanded && Logged++ < 20)
            {
                UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s lands near its player teammate, %.0f m from them"), *BotName, Dist2D(Spot, Where) / 100.0f);
            }
        }
        bFollowingDrop = true;
        // A loot spot has its height; the fallback spot beside the player takes the ground's once the player is down,
        // until then the target keeps the height it had.
        DropTarget = FVector(Spot.X, Spot.Y, bLanded ? Spot.Z : DropTarget.Z);
    }
}

AFortPlayerStateAthena* FCoreAthenaBotController::GetLastDamager(AFortPawn* DeadPawn, const AFortPlayerStateAthena* VictimState)
{
    return DeadPawn ? KillerOf(DeadPawn, VictimState) : nullptr;
}

AFortPlayerStateAthena* FCoreAthenaBotController::GetEliminator(AFortPlayerPawnAthena* DeadPawn, float Now)
{
    AFortPlayerStateAthena* BotKiller = DeadPawn ? Manager->LastBotAttackerOf(DeadPawn) : nullptr;
    AFortPlayerStateAthena* Killer = DeadPawn ? KillerOf(DeadPawn, GetPlayerState()) : nullptr;
    // The pawn may be gone already (or its damagers cleared): whoever hurt it last, within 15 s.
    if (!Killer && LastAttacker.Get() && Now - LastAttackerTime < 15.0f)
    {
        Killer = LastAttacker.Get();
    }
    // Bled out while down: the one who knocked it is its eliminator.
    return Killer ? Killer : BotKiller ? BotKiller : Downer.Get();
}

void FCoreAthenaBotController::OnFortPlayerDied(AFortPlayerPawnAthena* DeadPawn)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* PlayerState = GetPlayerState();
    if (!DeadPawn || DeadPawn != GetPawn() || !PlayerState || State == ECoreAthenaBotState::Dead || !AFortPlayerStateAthena::HasEliminator() || !FDeathInfo::HasDowner())
    {
        return;
    }
    AFortPlayerStateAthena* const Eliminator = GetEliminator(DeadPawn, LastTickTime);
    FDeathInfo& DeathInfo = PlayerState->DeathInfo;
    DeathInfo.FinisherOrDowner = Eliminator ? Eliminator : PlayerState;
    DeathInfo.Downer = reinterpret_cast<AActor*>(Eliminator);
    if (FDeathInfo::HasDeathLocation())
    {
        DeathInfo.DeathLocation = DeadPawn->GetTransform().GetLocation();
    }
    if (FDeathInfo::HasInitialized())
    {
        DeathInfo.bInitialized = true;
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's pawn died, its death info names %s before the death is broadcast"), *BotName,
        Eliminator ? *Eliminator->GetPlayerName() : L"nobody");
#endif
}

void FCoreAthenaBotController::OnPossesedPawnDied(AFortPlayerStateAthena* KillerState)
{
#if WITH_SERVER_CODE
    // 21.40's AFortAthenaAIBotController::OnPossesedPawnDied. The bot's player state takes its death report as a
    // player's does (AFortPlayerControllerAthena's handler): who eliminated it (else itself) and how; it replicates
    // (OnRep_DeathInfo), which writes the clients' kill feed.
    StopFiring();
    EndReviveInteraction();
    ReviveTarget = nullptr;
    RevivePlayer = nullptr;
    ReviveDoneAt = 0.0f;
    AFortPlayerPawnAthena* Pawn = GetPawn();
    AFortPlayerStateAthena* PlayerState = GetPlayerState();
    // The death's effects (OnDeathPlayEffects: the elimination drone, BP_VictoryDrone) play on a client as the dead
    // pawn's actor channel closes torn off: AFortPlayerPawnAthena::TornOff (3.3 0xA34600), from UActorChannel::CleanUp
    // (0x205ACA0). The damage cue's death path doesn't play them for an Athena pawn (its PlayDying, 0xA2B5D0, leaves out
    // AFortPawn's, 0xE6EA70). The death tears the pawn off (0xA21190), the server replicates that and closes the
    // channel; but an RPC sent on the torn-off pawn afterwards opens a new channel to it (InternalProcessRemoteFunction,
    // 0x21F14E0, has no torn-off check), which the server closes again at once (the pawn is torn off), and the client
    // tears it off again: the drone once more (CoreV2 #254, #263: 3 or 4 drones for one death). Those RPCs are the
    // gameplay cues of the bot's ability system, whose avatar the body still is: its DBNO ability's bleed
    // (GE_Athena_DBNO_Bleed, every Default.DBNO.BleedTick s) on a bot killed while down, and hits on the body. A player's
    // death leaves no such ability running on the body; the bot's is ended here (the ability removes its bleed as it
    // ends), the bleed taken off with it, and the body takes no more hits (damage off, as the warmup island's pawns have
    // it); its movement stops.
    if (Pawn)
    {
        Pawn->bCanBeDamaged = false;
        Pawn->ForceNetUpdate();
        UAbilitySystemComponent* AbilitySystem = static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent);
        const FName DBNOTag(L"Gameplay.Action.Player.DBNOAthena", FNAME_Find);
        if (AbilitySystem && !DBNOTag.IsNone() && Natives::UAbilitySystemComponent_CancelAbilities)
        {
            FGameplayTagContainer Tags;
            Tags.GameplayTags.Add(FGameplayTag{ DBNOTag });
            Natives::UAbilitySystemComponent_CancelAbilities(AbilitySystem, &Tags, nullptr, nullptr);
        }
        static UClass* BleedEffect = KeepLoaded(LoadObject<UClass>(nullptr, L"/Game/Athena/MappedEffects/GE_Athena_DBNO_Bleed.GE_Athena_DBNO_Bleed_C"));
        if (AbilitySystem && BleedEffect)
        {
            AbilitySystem->RemoveActiveGameplayEffectBySourceEffect(BleedEffect, nullptr, -1);
        }
        // The storm's effect, which the pawn's EndPlay takes off when the body goes (AFortPlayerPawn's, 6.10 0x11D9E90):
        // the body stays, and the effect is on the player state's ability system, which a respawned bot's next pawn shares.
        AFortGameModeAthena* Athena = bGameStormDamage && AFortGameModeAthena::HasOutsideSafeZoneEffect() ? Manager->GetGameMode() : nullptr;
        if (UClass* StormEffect = AbilitySystem && Athena ? static_cast<UClass*>(Athena->GE_OutsideSafeZone) : nullptr)
        {
            AbilitySystem->RemoveActiveGameplayEffectBySourceEffect(StormEffect, nullptr, -1);
        }
    }
    if (AAIController* AIController = Controller.Get())
    {
        AIController->StopMovement();
    }
    bPathFollowing = false;
    bHasMoveGoal = false;
    bool bStormDeath = false;
    if (PlayerState && AFortPlayerStateAthena::HasEliminator())
    {
        FDeathInfo& DeathInfo = PlayerState->DeathInfo;
        DeathInfo.FinisherOrDowner = KillerState ? KillerState : PlayerState;
        // The eliminator as Downer too (from 9.00), as Core's player death handler stores it (OnFortPlayerDied did already).
        if (FDeathInfo::HasDowner())
        {
            DeathInfo.Downer = reinterpret_cast<AActor*>(KillerState);
        }
        DeathInfo.bDBNO = false;
        if (Pawn && AFortPawn::HasDeathTags() && AFortPlayerStateAthena::HasToDeathCause())
        {
            DeathInfo.DeathCause = AFortPlayerStateAthena::ToDeathCause(Pawn, Pawn->DeathTags, false);
            bStormDeath = DeathInfo.DeathCause == EDeathCause::GetOutsideSafeZone();
        }
        // From 8.30 the death info carries the killing hit's damage tags, as a player's (the player state's store, 8.30
        // 0xF9DB30, copies them in). The client's kill feed (9.00 0x10AE940) picks its line from them: the game data's
        // FortDeathCauseData (/Game/Balance/DeathCauseData) keys each message by a tag (Weapon.Ranged.Massive, Thanos's
        // beam; Weapon.Ranged.Shotgun; Gameplay.Damage.OutsideSafeZone ...); with none it falls back to
        // DeathCause.Eliminated's "finally eliminated" (CoreV2 #691).
        if (Pawn && FDeathInfo::HasDeathTags() && AFortPawn::HasDeathTags())
        {
            DeathInfo.DeathTags = Pawn->DeathTags;
        }
        if (Pawn && FDeathInfo::HasPawnTags())
        {
            FDeathInfo::GetPawnTags(KillerState && KillerState != PlayerState ? static_cast<AFortPawn*>(KillerState->GetCurrentPawn()) : nullptr, DeathInfo.FinisherOrDownerTags);
            FDeathInfo::GetPawnTags(Pawn, DeathInfo.VictimTags);
        }
        if (FDeathInfo::HasDistance())
        {
            AFortPlayerPawn* KillerPawn = KillerState && KillerState != PlayerState ? KillerState->GetCurrentPawn() : nullptr;
            // A fall's distance when the hit that killed the bot was falling damage, as a player's.
            const FGameplayTagContainer NoTags;
            DeathInfo.Distance = Pawn && AFortPawn::HasDeathTags() ? AFortPlayerPawnAthena::GetDeathInfoDistance(Pawn, KillerPawn, Pawn->DeathTags)
                : AFortPlayerPawnAthena::GetDeathInfoDistance(Pawn, KillerPawn, NoTags);
        }
        if (FDeathInfo::HasDeathLocation() && Pawn)
        {
            DeathInfo.DeathLocation = Pawn->GetTransform().GetLocation();
        }
        // A death stored as the game stores a player's (4.5 0xAE1C40): without it the player state isn't dead to the
        // clients (IsDead), so a bot teammate's squad bar entry kept its name and an empty health bar.
        if (FDeathInfo::HasInitialized())
        {
            DeathInfo.bInitialized = true;
        }
        PlayerState->ForceNetUpdate();
    }
    DropInventory();
    State = ECoreAthenaBotState::Dead;
    ClimbEndTime = 0.0f;
    ClimbBridgeLength = 0.0f;
    CurrentTarget = nullptr;
    LootTarget = nullptr;
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s died at (%.0f, %.0f, %.0f)%s%s"), *BotName, LastKnownPosition.X, LastKnownPosition.Y, LastKnownPosition.Z,
        bStormDeath ? L" in the storm" : L"", *(KillerState ? L", eliminated by " + KillerState->GetPlayerName() : FString(L" (nobody's elimination)")));
    // A playlist that brings its players back (Playground, CoreV2 #344): the bot stays in the match and doesn't spectate,
    // as a respawning player doesn't (Core's AFortPlayerControllerAthena death handler asks the same).
    AFortGameModeAthena* GameMode = Manager->GetGameMode();
    UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
    if (World && PlayerState && GameMode->IsRespawningAllowed(PlayerState))
    {
        // The native pawn death path dispatches this only for a player controller. Core's bot already
        // handles its inventory below; Ashton decides whether this death costs a villain respawn.
        // The game calls it (8.51 0x1030940) before AFortPawn's death handler (0x16A04C0) ends in
        // DetachFromControllerPendingDestroy (0x2DD3520): AController::PawnPendingDestroy (0x2B4ADC0) unpossesses
        // an AI controller's pawn, and APawn::UnPossessed (0x2DE7510) clears its PlayerState. Ashton's override
        // takes the dying pawn's team from that PlayerState (CoreV2 #744), so the pawn has it back for the call.
        AFortAthenaMutator_Ashton* Ashton = AFortAthenaMutator_Ashton::GetCurrent(World);
        AAIController* AIController = Controller.Get();
        if (Ashton && Pawn && AIController)
        {
            const bool bRestoreState = !static_cast<APlayerState*>(Pawn->PlayerState);
            if (bRestoreState)
            {
                Pawn->PlayerState = static_cast<APlayerState*>(AIController->PlayerState);
            }
            Ashton->AFortGameModeAthena_OnPawnDeathBeforeRespawning(Pawn);
            if (bRestoreState)
            {
                Pawn->PlayerState = nullptr;
            }
        }
        DropItemsOnDeathBeforeRespawning();
        // A player waits the playlist's RespawnTime (AFortGameStateAthena's 7.40 0xFFFF8009E1171340, 10.40 0xFFFF800893BCE050:
        // its value at level 0, which none of these builds' mutators but Air Royale's overrides).
        AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
        UFortPlaylistAthena* const Playlist = GameState && UFortPlaylistAthena::HasRespawnTime() ? GameState->GetCurrentPlaylist() : nullptr;
        const float PlaylistDelay = Playlist ? Playlist->RespawnTime.GetValueAtLevel(0.0f) : 0.0f;
        const float Delay = PlaylistDelay > 0.0f ? PlaylistDelay : RespawnDelay;
        RespawnTime = World->GetTimeSeconds() + Delay;
        RespawnFallbackTime = World->GetTimeSeconds() + RespawnDelay;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s respawns in %.0f s, the playlist brings its players back"), *BotName, Delay);
        return;
    }
    // Out of the match, it spectates the player who eliminated it, as an eliminated player does (CoreV2 #251). One
    // eliminated by a bot, the storm, a fall or anything else just leaves the match (CoreV2 #255).
    if (World && Manager->FindPlayerToSpectate(this, KillerState))
    {
        OnBeginSpectating(KillerState, World->GetTimeSeconds());
    }
#endif
}

void FCoreAthenaBotController::RespawnPlayerAfterDeath(float Now)
{
#if WITH_SERVER_CODE
    // As AFortPlayerControllerAthena::RespawnPlayerAfterDeath brings a player back on such a playlist (CoreV2 #344): a new
    // pawn once the countdown is over, in the safe zones phase (PlayerCanRestart), skydiving from RespawnHeight over where
    // the old one died, with the pickaxe and whatever the playlist let it keep (the rest dropped where it fell).
    // Once respawns end, a bot whose playlist has it wait longer than RespawnDelay comes back at that: it counts as one of
    // the match's players while it waits, and the match couldn't end.
    AFortGameModeAthena* GameMode = Manager->GetGameMode();
    if (Now < RespawnTime && (Now < RespawnFallbackTime || (GameMode && GameMode->IsRespawningAllowed(GetPlayerState()))))
    {
        return;
    }
    UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
    AFortGameStateAthena* GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (!GameState || GameState->GamePhase > EAthenaGamePhase::GetSafeZones())
    {
        // The match is over: the bot stays dead.
        RespawnTime = -1.0f;
        return;
    }
    if (GameState->GamePhase != EAthenaGamePhase::GetSafeZones())
    {
        RespawnTime = Now + 1.0f;
        RespawnFallbackTime = RespawnTime;
        return;
    }
    AFortPlayerStateAthena* PlayerState = GetPlayerState();
    FVector DeathLocation = LastKnownPosition;
    if (PlayerState && FDeathInfo::HasDeathLocation() && AFortPlayerStateAthena::HasEliminator())
    {
        const FVector Stored = PlayerState->DeathInfo.DeathLocation;
        if (Stored.X != 0.0f || Stored.Y != 0.0f || Stored.Z != 0.0f)
        {
            DeathLocation = Stored;
        }
    }
    // The ground near where it died. A bot the storm took in the air comes back over that ground: over the spot in the air
    // each respawn began higher than the last, and the storm took it on the way down every time (8.51 Endgame log: 12
    // bots 17 times each, 229 of the match's 411 deaths).
    if (!Manager->FindGroundNear(DeathLocation, 3000.0f, DropTarget))
    {
        DropTarget = DeathLocation;
    }
    else if (DeathLocation.Z - DropTarget.Z > 3000.0f)
    {
        DeathLocation.Z = DropTarget.Z;
    }
    // Outside the storm's circle it steers for the next one on the way down, as a player does (Core's: a spot on its side
    // of the circle, well inside).
    FVector StormCenter;
    float StormRadius = 0.0f;
    if (Manager->GetCurrentSafeZone(StormCenter, StormRadius) && Dist2D(DeathLocation, StormCenter) > StormRadius)
    {
        FVector ZoneCenter = StormCenter;
        float ZoneRadius = StormRadius;
        if (!Manager->GetSafeZone(ZoneCenter, ZoneRadius))
        {
            ZoneCenter = StormCenter;
            ZoneRadius = StormRadius;
        }
        const FVector Outward = Direction2D(ZoneCenter, DeathLocation);
        const FVector Inside = Manager->KeepToSideOfBarrier(DeathLocation, FVector(ZoneCenter.X + Outward.X * ZoneRadius * 0.6f, ZoneCenter.Y + Outward.Y * ZoneRadius * 0.6f, DropTarget.Z));
        if (!Manager->FindGroundNear(Inside, FMath::Min(ZoneRadius * 0.3f, 3000.0f), DropTarget))
        {
            DropTarget = Inside;
        }
        static int32_t Logged = 0;
        if (Logged++ < 30)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s died %.0f m outside the circle and steers its respawn for the next one, %.0f m away"), *BotName,
                (Dist2D(DeathLocation, StormCenter) - StormRadius) / 100.0f, Dist2D(DeathLocation, DropTarget) / 100.0f);
        }
    }
    // The playlist's RespawnHeight where it has one, before 5.41 the bus's height (AFortGameModeAthena::GetRespawnHeight),
    // as a player's respawn.
    const float RespawnHeight = GameMode->GetRespawnHeight(DeathLocation);
    const FVector Start(DeathLocation.X, DeathLocation.Y, DeathLocation.Z + RespawnHeight);

    // The body goes, as the restarted player's old pawn does.
    if (AFortPlayerPawnAthena* OldPawn = GetPawn())
    {
        if (AAIController* AIController = Controller.Get())
        {
            AIController->UnPossess();
        }
        if (!OldPawn->IsPendingKill())
        {
            OldPawn->K2_DestroyActor();
        }
    }
    PlayerBotPawn = nullptr;
    // What the game state's mutators kept through the death (DropInventory: Team Rumble keeps everything) comes back with
    // the bot, as a respawned player still holds theirs (CoreV2 #537); the rest was dropped where it fell.
    // Core's TMap can't be moved: the counts are copied out in their order and back.
    TArray<FCoreAthenaBotWeapon> KeptWeapons = MoveTemp(WeaponList);
    TArray<TPair<UFortItemDefinition*, int32_t>> KeptAmmo;
    TArray<TPair<UFortItemDefinition*, int32_t>> KeptConsumables;
    for (const TPair<UFortItemDefinition*, int32_t>& Stack : Ammo)
    {
        KeptAmmo.Add(Stack);
    }
    TArray<TPair<UFortItemDefinition*, int32_t>> KeptThrowables;
    for (const TPair<UFortItemDefinition*, int32_t>& Stack : Consumables)
    {
        KeptConsumables.Add(Stack);
    }
    for (const TPair<UFortItemDefinition*, int32_t>& Stack : Throwables)
    {
        KeptThrowables.Add(Stack);
    }
    const int32_t KeptMaterials[3] = { Materials[0], Materials[1], Materials[2] };
    ClearInventory();
    WeaponList = MoveTemp(KeptWeapons);
    for (const TPair<UFortItemDefinition*, int32_t>& Stack : KeptAmmo)
    {
        Ammo.Add(Stack.Key, Stack.Value);
    }
    for (const TPair<UFortItemDefinition*, int32_t>& Stack : KeptConsumables)
    {
        Consumables.Add(Stack.Key, Stack.Value);
    }
    for (const TPair<UFortItemDefinition*, int32_t>& Stack : KeptThrowables)
    {
        Throwables.Add(Stack.Key, Stack.Value);
    }
    Materials[0] = KeptMaterials[0];
    Materials[1] = KeptMaterials[1];
    Materials[2] = KeptMaterials[2];
    // ClearInventory emptied the mirror; what the bot kept comes back into it.
    SyncSpectatorInventory();
    CurrentTarget = nullptr;
    LastAttacker = nullptr;
    Downer = nullptr;
    DBNOStartedAt = 0.0f;
    NextDeathCheck = 0.0f;
    LastHealthShield = -1.0f;
    LastHurtTime = -100.0f;
    bDiving = false;
    if (!SpawnPawnAt(Start, RandomRange(0.0f, 360.0f), true))
    {
        RespawnTime = Now + 1.0f;
        RespawnFallbackTime = RespawnTime;
        return;
    }
    RespawnTime = -1.0f;
    // Alive again to the clients (IsDead reads DeathInfo's bInitialized, which the death set): the death info cleared,
    // as AFortPlayerControllerAthena::RespawnPlayerAfterDeath (4.2 0xA57AD0) clears a player's once they are back. Every
    // change of DeathInfo replicates as OnRep_DeathInfo, which adds a kill feed line whenever its FinisherOrDowner is set
    // (5.10 0xC492D0 checks nothing else): with only bInitialized cleared, the respawn wrote the bot's elimination to the
    // kill feed a second time (CoreV2 #374).
    if (PlayerState && AFortPlayerStateAthena::HasEliminator())
    {
        FDeathInfo& DeathInfo = PlayerState->DeathInfo;
        DeathInfo.FinisherOrDowner = nullptr;
        if (FDeathInfo::HasDowner())
        {
            DeathInfo.Downer = nullptr;
        }
        DeathInfo.bDBNO = false;
        if (FDeathInfo::HasDistance())
        {
            DeathInfo.Distance = 0.0f;
        }
        if (FDeathInfo::HasDeathLocation())
        {
            DeathInfo.DeathLocation = FVector(0.0f, 0.0f, 0.0f);
        }
        if (FDeathInfo::HasInitialized())
        {
            DeathInfo.bInitialized = false;
        }
        PlayerState->ForceNetUpdate();
    }
    State = ECoreAthenaBotState::Skydiving;
    LandedTime = 0.0f;
    FallLowestZTime = 0.0f;
    bLeavingVortex = false;
    HeldInAirCount = 0;
    NextLogTime = Now + 3.0f;
    LastKnownPosition = Start;
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s respawns in the air at (%.0f, %.0f, %.0f), %.0f over where it died"), *BotName, Start.X, Start.Y, Start.Z, RespawnHeight);
#endif
}

void FCoreAthenaBotController::OnBeginSpectating(AFortPlayerStateAthena* KillerState, float Now)
{
#if WITH_SERVER_CODE
    // A player's SpectateOnDeath starts 5 seconds after the death and looks again every 2 (1.9's timer, which Core's
    // AFortPlayerControllerAthena::OnPawnDied sets); the bot does the same, for a while of its own.
    AFortPlayerStateAthena* PlayerState = GetPlayerState();
    if (!PlayerState || !AFortPlayerStateAthena::HasSpectators())
    {
        return;
    }
    SpectateEndTime = Now + RandomRange(20.0f, 120.0f);
    NextSpectateCheckTime = Now + 5.0f;
    SpectatedPlayer = KillerState;
#endif
}

void FCoreAthenaBotController::TickSpectating(float Now)
{
#if WITH_SERVER_CODE
    if (!IsSpectating() || Now < NextSpectateCheckTime)
    {
        return;
    }
    NextSpectateCheckTime = Now + 2.0f;
    AFortPlayerStateAthena* PlayerState = GetPlayerState();
    if (!PlayerState || Now >= SpectateEndTime)
    {
        OnEndSpectating();
        return;
    }
    // The player it watched left (their player state is gone, its pointer stale): only its own side to clear, as the
    // game's EndSpectating would read the stale one.
    AFortPlayerStateAthena* Watched = SpectatedPlayer.Get();
    if (!Watched && static_cast<AFortPlayerStateAthena*>(PlayerState->SpectatingTarget))
    {
        PlayerState->SpectatingTarget = nullptr;
    }
    // Its eliminator while they're in the match; once they're out (or gone), it stops (CoreV2 #255: no other player).
    AFortPlayerStateAthena* Next = Manager->FindPlayerToSpectate(this, Watched);
    if (!Next)
    {
        OnEndSpectating();
        return;
    }
    if (Next == static_cast<AFortPlayerStateAthena*>(PlayerState->SpectatingTarget))
    {
        return;
    }
    PlayerState->BeginSpectating(Next);
    SpectatedPlayer = Next;
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s spectates %s (%d spectating, %.0f s left)"), *BotName, *Next->GetPlayerName(),
        Next->Spectators.SpectatorArray.Num(), SpectateEndTime - Now);
#endif
}

void FCoreAthenaBotController::OnEndSpectating()
{
#if WITH_SERVER_CODE
    if (!IsSpectating())
    {
        return;
    }
    SpectateEndTime = -1.0f;
    AFortPlayerStateAthena* PlayerState = GetPlayerState();
    if (PlayerState && AFortPlayerStateAthena::HasSpectators())
    {
        if (!SpectatedPlayer.Get())
        {
            PlayerState->SpectatingTarget = nullptr;
        }
        PlayerState->EndSpectating();
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s stops spectating"), *BotName);
    }
    SpectatedPlayer = nullptr;
#endif
}

// NPLAY TEST ONLY BELOW
#include "Items/FortInventoryOwnerInterface.h"
// TEST ONLY (1410gs SM1), never pushed, from here to its #endif
#if WITH_SERVER_CODE
// TEST ONLY (1400living), never pushed: two test accounts join through the game mode's Login and PostLogin, play and leave.
#include "McpProfile.h"
#include "Engine/Player.h"
#include "GameFramework/PlayerController.h"
#include "Online/FortMcpProfileCollections.h"
#include "Quests/FortQuestManager.h"
#include "Athena/FortPlayerControllerAthenaXPComponent.h"
#include "Player/FortControllerComponent_Collections.h"
#include "UObject/StructOnScope.h"
#define SM1LOG(Format, ...) UE_LOG(LogAthenaBots, Log, TEXT("SM1 ") Format, ##__VA_ARGS__)
extern "C" __declspec(dllimport) wchar_t* __stdcall GetCommandLineW();

struct FSM1Account
{
    const wchar_t* Tag;
    const wchar_t* Option;
    FString Id;
    FWeakObjectPtr Controller;
    FWeakObjectPtr Victim;
    int32_t LandedAt = -1;
    int32_t JumpTries = 0;
    int32_t GoneAt = -1;
    bool bChest = false;
    bool bFish = false;
    bool bElimination = false;
    bool bSetupRead = false;
};

static void SM1Check(const FSM1Account& P, bool bOk, const wchar_t* What, const FString& Value = FString())
{
    SM1LOG("%s %s: %s %s", bOk ? L"PASS" : L"FAIL", P.Tag, What, *Value);
}

static AFortPlayerControllerAthena* SM1ControllerOf(const FSM1Account& P) { return reinterpret_cast<AFortPlayerControllerAthena*>(P.Controller.Get()); }

static AFortPlayerPawnAthena* SM1PawnOf(AFortPlayerControllerAthena* PC)
{
    return PC ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(reinterpret_cast<AController*>(PC)->Pawn))) : nullptr;
}

static AFortPlayerStateAthena* SM1StateOf(AFortPlayerControllerAthena* PC)
{
    return PC ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<AController*>(PC)->PlayerState))) : nullptr;
}

// A client's server call: run where the server receives it.
template <typename SetType>
static bool SM1Rpc(UObject* Object, const wchar_t* Name, SetType Set)
{
    UFunction* const Function = Object ? Object->FindFunction(FName(Name)) : nullptr;
    Reflection::FParams Params(Function, true);
    const bool bCalled = Function && Set(Params) && Params.Call(Object);
    SM1LOG("  %s on %s: %d", Name, *NameOf(Object), bCalled ? 1 : 0);
    return bCalled;
}

static UObject* SM1Component(AFortPlayerControllerAthena* PC, const wchar_t* Path)
{
    UClass* const Class = FindObject<UClass>(nullptr, Path);
    const TArray<UActorComponent*> Found = Class ? reinterpret_cast<AActor*>(PC)->GetComponentsByClass(Class) : TArray<UActorComponent*>();
    return Found.Num() ? reinterpret_cast<UObject*>(Found[0]) : nullptr;
}

static void SM1Login(UWorld* World, AFortGameModeAthena* GameMode, FSM1Account& P)
{
    static UScriptStruct* const IdStruct = FindObject<UScriptStruct>(nullptr, L"/Script/Engine.UniqueNetIdRepl");
    UObject* const Interface = OnlineEngineInterface();
    if (!IdStruct || !Interface || !Finder::ResolveCreateUniquePlayerIdLive(*reinterpret_cast<void* const* const*>(Interface)) || Natives::AGameModeBase_LoginIndex < 0)
    {
        SM1Check(P, false, L"login prepared");
        return;
    }
    // What the connection's PlayerID is.
    FStructOnScope IdScope(IdStruct);
    void* Made[2] = {};
    const FString IdString = P.Id;
    CallVirtual<void**>(Interface, Natives::UOnlineEngineInterface_CreateUniquePlayerIdIndex, Made, &IdString, static_cast<FName>(NAME_None));
    void** const Shared = reinterpret_cast<void**>(IdScope.GetStructMemory() + sizeof(void*));
    Shared[0] = Made[0];
    Shared[1] = Made[1];
    const FUniqueNetIdRepl& Id = *reinterpret_cast<const FUniqueNetIdRepl*>(IdScope.GetStructMemory());
    SM1Check(P, *reinterpret_cast<void**>(IdScope.GetStructMemory()) && Id.IsValid() && Id.ToString().Equals(P.Id), L"the id is the account's");

    // UWorld::SpawnPlayActor's steps, without the connection: Login, the controller's roles, PostLogin (the next slot).
    const FString Portal;
    const FString Options = FString::Printf(L"?Name=Living%s?bIsFirstServerJoin=1", P.Tag);
    FString Error;
    APlayerController* const New = CallVirtual<APlayerController*>(reinterpret_cast<UObject*>(GameMode), Natives::AGameModeBase_LoginIndex, static_cast<UPlayer*>(nullptr), static_cast<int32_t>(ROLE_AutonomousProxy), &Portal, &Options, &Id, &Error);
    SM1Check(P, New != nullptr, L"Login gives a controller", Error);
    if (!New)
    {
        return;
    }
    reinterpret_cast<AActor*>(New)->RemoteRole = ROLE_AutonomousProxy;
    P.Controller = FWeakObjectPtr(reinterpret_cast<UObject*>(New));
    // PostLogin reads the controller's Player unchecked (CurrentNetSpeed, 14.00 0x4AE4867) and takes one that is no local
    // player for a net connection (IsSplitscreenPlayer, 0x4D38FA0). A connection without a driver stands in that long: the
    // engine drops every call to its client (AActor::GetFunctionCallspace, 0x483FC30). Taken off again after it: the later
    // steps check for a missing Player, and Destroy leaves a controller with a connection to the connection.
    static UClass* const ConnectionClass = FindObject<UClass>(nullptr, L"/Script/Engine.SimulatedClientNetConnection");
    UProperty* const ConnectionProperty = reinterpret_cast<UObject*>(New)->GetClass()->FindPropertyByName(FName(L"NetConnection"));
    UPlayer* const Connection = ConnectionClass && ConnectionProperty ? reinterpret_cast<UPlayer*>(NewObject<UObject>(reinterpret_cast<UObject*>(New), ConnectionClass)) : nullptr;
    SM1Check(P, Connection != nullptr, L"a connection for PostLogin");
    if (!Connection)
    {
        return;
    }
    reinterpret_cast<UObject*>(Connection)->AddToRoot();
    if (ConnectionClass->GetPropertiesSize() == 0x1AB0)
    {
        // ClientWorldPackageName (unreflected, 14.00 +5568): set when a real client is welcomed; without it PostLogin counts
        // the player as still travelling (HasClientLoadedCurrentLevel, 0x4D37E30).
        *reinterpret_cast<FName*>(reinterpret_cast<uintptr_t>(Connection) + 5568) = reinterpret_cast<UObject*>(World)->GetOutermost()->GetFName();
    }
    New->Player = Connection;
    *ConnectionProperty->ContainerPtrToValuePtr<UPlayer*>(New) = Connection;
    CallVirtual<void>(reinterpret_cast<UObject*>(GameMode), Natives::AGameModeBase_LoginIndex + 1, New);
    New->Player = nullptr;
    *ConnectionProperty->ContainerPtrToValuePtr<UPlayer*>(New) = nullptr;
    // Its outers are the controller, the level and the world: left rooted, it keeps the old world and the next map reload
    // crashes (14.00 0x4ACCE9B; AC1, AC1b; clean in RC1, where the root was cleared later in the match, not here).
    reinterpret_cast<UObject*>(Connection)->RemoveFromRoot();
    SM1Check(P, true, L"PostLogin done", NameOf(reinterpret_cast<UObject*>(New)));
}

// TEST ONLY (1410items), never pushed: a player without a client uses 14.10's items.
#define PLOG(Format, ...) UE_LOG(LogAthenaBots, Log, TEXT("PROBE ") Format, ##__VA_ARGS__)
static AActor* ProbeSpawn(UWorld* World, const wchar_t* Path, const FVector& At)
{
    UClass* const Class = LoadObject<UClass>(nullptr, Path);
    FTransform Transform;
    Transform.Translation = At;
    FActorSpawnParameters Info;
    Info.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AActor* const Actor = Class ? World->SpawnActor(Class, &Transform, Info) : nullptr;
    PLOG("spawn %s: %s", Path, *NameOf(reinterpret_cast<UObject*>(Actor)));
    return Actor;
}

static FVector ProbeHome;

static UAbilitySystemComponent* ProbeSystem(AActor* Actor) { return Actor ? UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Actor) : nullptr; }

static FString ProbeTags(AActor* Actor)
{
    FString Text;
    if (const UAbilitySystemComponent* const System = ProbeSystem(Actor))
    {
        FGameplayTagContainer Tags;
        System->GetOwnedGameplayTags(Tags);
        for (int32_t I = 0; I < Tags.GameplayTags.Num(); ++I)
        {
            Text = FString::Printf(L"%s %s", *Text, *Tags.GameplayTags[I].TagName.ToString());
        }
    }
    return Text;
}

static FString ProbeAbilities(AActor* Actor)
{
    FString Text;
    if (UAbilitySystemComponent* const System = ProbeSystem(Actor))
    {
        FGameplayAbilitySpecContainer& Specs = System->ActivatableAbilities;
        TStructArray<FGameplayAbilitySpec>& Items = Specs.Items;
        for (int32_t I = 0; I < Items.Num(); ++I)
        {
            UGameplayAbility* const Ability = Items[I].Ability;
            const FString Name = NameOf(reinterpret_cast<UObject*>(Ability));
            if (!Name.Contains(L"Quest") && (Name.Contains(L"HighTower") || Name.Contains(L"Flopper") || Name.Contains(L"Surface") || Name.Contains(L"ZeroPoint") || Name.Contains(L"Cosmos") || Name.Contains(L"Dragon") || Name.Contains(L"DoubleDouble") || Name.Contains(L"WaffleTruck") || Name.Contains(L"HidingProp") || Name.Contains(L"Ranged")))
            {
                Text = FString::Printf(L"%s %s(%d)", *Text, *Name, static_cast<int32_t>(Items[I].ActiveCount));
            }
        }
    }
    return Text;
}

static bool ProbeHit(AFortPlayerPawnAthena* By, AFortWeapon* Weapon, AActor* V)
{
    static UClass* const Effect = LoadObject<UClass>(nullptr, L"/Game/Abilities/Weapons/Ranged/GE_Ranged_GenericDamage.GE_Ranged_GenericDamage_C");
    UAbilitySystemComponent* const Source = static_cast<UAbilitySystemComponent*>(By->AbilitySystemComponent);
    UAbilitySystemComponent* const Target = ProbeSystem(V);
    Reflection::FParams Context(FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemComponent:MakeEffectContext"), true);
    if (!Effect || !Source || !Target || !Weapon || !Context.Call(reinterpret_cast<UObject*>(Source)))
    {
        PLOG("no hit: source %d target %d weapon %d", Source ? 1 : 0, Target ? 1 : 0, Weapon ? 1 : 0);
        return false;
    }
    void* const Handle = Context.GetAddress(L"ReturnValue");
    SetWeaponShotContext(Handle, By, Weapon);
    AddHitToContext(Handle, reinterpret_cast<UObject*>(V), LocationOf(reinterpret_cast<AActor*>(By)));
    Reflection::FParams Spec(FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemComponent:MakeOutgoingSpec"), true);
    if (!Spec.Set(L"GameplayEffectClass", Effect) || !Spec.Set(L"Level", 1.0f) || !Spec.CopyStruct(L"Context", Handle) || !Spec.Call(reinterpret_cast<UObject*>(Source)))
    {
        return false;
    }
    Reflection::FParams Apply(FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemComponent:BP_ApplyGameplayEffectSpecToTarget"), true);
    return Apply.CopyStruct(L"SpecHandle", Spec.GetAddress(L"ReturnValue")) && Apply.Set(L"Target", Target) && Apply.Call(reinterpret_cast<UObject*>(Source));
}

static void ProbeOwned(UWorld* World, const wchar_t* ClassPath, const wchar_t* Filter)
{
    UClass* const Class = FindObject<UClass>(nullptr, ClassPath);
    for (AActor* const Actor : Class ? UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), Class) : TArray<AActor*>())
    {
        const FString Name = NameOf(reinterpret_cast<UObject*>(Actor));
        if (Name.Contains(Filter) && (LocationOf(Actor) - ProbeHome).Size() < 8000.0f)
        {
            ABuildingActor* const Building = Cast<ABuildingActor>(reinterpret_cast<UObject*>(Actor));
            const FVector L = LocationOf(Actor);
            PLOG("   %s at (%.0f, %.0f, %.0f) owner %s instigator %s health %.1f of %.1f tags%s", *Name, L.X, L.Y, L.Z, *NameOf(reinterpret_cast<UObject*>(Actor->GetOwner())), *NameOf(reinterpret_cast<UObject*>(static_cast<APawn*>(Actor->Instigator))),
                Building ? Building->GetHealth() : -1.0f, Building ? Building->GetMaxHealth() : -1.0f, *ProbeTags(Actor));
        }
    }
}

static AActor* ProbeFind(UWorld* World, const wchar_t* ClassPath, const wchar_t* Filter)
{
    UClass* const Class = FindObject<UClass>(nullptr, ClassPath);
    for (AActor* const Actor : Class ? UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), Class) : TArray<AActor*>())
    {
        if (NameOf(reinterpret_cast<UObject*>(Actor)).Contains(Filter) && (LocationOf(Actor) - ProbeHome).Size() < 8000.0f)
        {
            return Actor;
        }
    }
    return nullptr;
}

// The specs' handles first: an activation may change the list.
static TArray<FGameplayAbilitySpecHandle> ProbeHandles(AActor* Actor, const wchar_t* Filter, bool bActive)
{
    TArray<FGameplayAbilitySpecHandle> Handles;
    if (UAbilitySystemComponent* const System = ProbeSystem(Actor))
    {
        FGameplayAbilitySpecContainer& Specs = System->ActivatableAbilities;
        TStructArray<FGameplayAbilitySpec>& Items = Specs.Items;
        for (int32_t I = 0; I < Items.Num(); ++I)
        {
            UGameplayAbility* const Ability = Items[I].Ability;
            if (NameOf(reinterpret_cast<UObject*>(Ability)).Contains(Filter) && !NameOf(reinterpret_cast<UObject*>(Ability)).Contains(L"Quest") && (static_cast<int32_t>(Items[I].ActiveCount) > 0) == bActive)
            {
                Handles.Add(Items[I].Handle);
            }
        }
    }
    return Handles;
}

static TMap<int32_t, int32_t> ProbeKeys;

// As the client's request: an ability its client predicts starts on the server only with the client's prediction key.
static int32_t ProbeActivate(AActor* Actor, const wchar_t* Filter)
{
    static UScriptStruct* const EventStruct = FindObject<UScriptStruct>(nullptr, L"/Script/GameplayAbilities.GameplayEventData");
    static int32_t NextKey = 100;
    int32_t Started = 0;
    for (const FGameplayAbilitySpecHandle& Handle : ProbeHandles(Actor, Filter, false))
    {
        UAbilitySystemComponent* const System = ProbeSystem(Actor);
        const FGameplayAbilitySpec* const Spec = System->FindAbilitySpecFromHandle(Handle);
        const FString Name = Spec ? NameOf(reinterpret_cast<UObject*>(static_cast<UGameplayAbility*>(Spec->Ability))) : FString(L"gone");
        if (!Spec || Name.Contains(L"Cancel") || Name.Contains(L"RemoveCoolDown"))
        {
            continue;
        }
        FStructValue Key(FPredictionKey::StaticStruct());
        FStructValue Event(EventStruct);
        static_cast<FPredictionKey*>(Key.Get())->Current = static_cast<int16_t>(NextKey);
        ProbeKeys.FindOrAdd(Handle.Handle) = NextKey++;
        const bool bStarted = System->InternalTryActivateAbility(Handle, *static_cast<const FPredictionKey*>(Key.Get()), nullptr, nullptr, static_cast<const FGameplayEventData*>(Event.Get()));
        PLOG("  activate %s: %d", *Name, bStarted ? 1 : 0);
        if (!bStarted)
        {
            const FString Why = System->DescribeActivationFailure(*Spec);
            PLOG("  refused: %s", *Why);
        }
        Started += bStarted ? 1 : 0;
    }
    return Started;
}

// What the client sends: its side of WaitNetSync (EAbilityGenericReplicatedEvent::GenericSignalFromClient).
static void ProbeSignal(AActor* Actor, const wchar_t* Filter, uint8_t Event)
{
    static UFunction* const Function = FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemComponent:ServerSetReplicatedEvent");
    for (const FGameplayAbilitySpecHandle& Handle : ProbeHandles(Actor, Filter, true))
    {
        FStructValue Key(FPredictionKey::StaticStruct());
        static_cast<FPredictionKey*>(Key.Get())->Current = static_cast<int16_t>(ProbeKeys.FindOrAdd(Handle.Handle));
        Reflection::FParams Params(Function, true);
        const bool bSent = Params.Set(L"EventType", Event) && Params.CopyStruct(L"AbilityHandle", &Handle) && Params.CopyStruct(L"AbilityOriginalPredictionKey", Key.Get()) && Params.CopyStruct(L"CurrentPredictionKey", Key.Get())
            && Params.Call(reinterpret_cast<UObject*>(ProbeSystem(Actor)));
        PLOG("  event %d to %d: %d", Event, Handle.Handle, bSent ? 1 : 0);
    }
}

static AFortPlayerControllerAthena* ProbePlayer(UWorld* World, const FVector& At, uint8_t Team)
{
    AActor* const NewController = ProbeSpawn(World, L"/Game/Athena/Athena_PlayerController.Athena_PlayerController_C", At);
    AActor* const NewPawn = ProbeSpawn(World, L"/Game/Athena/PlayerPawn_Athena.PlayerPawn_Athena_C", At);
    AFortPlayerController* const NewPlayer = reinterpret_cast<AFortPlayerController*>(NewController);
    if (NewPlayer && !NewPlayer->WorldInventory)
    {
        FActorSpawnParameters Info;
        Info.Owner = NewController;
        Info.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        AFortInventory* const Inventory = World->SpawnActor<AFortInventory>(AFortInventory::StaticClass(), Info);
        Inventory->InventoryType = 0;
        NewPlayer->WorldInventory = Inventory;
    }
    UFunction* const Possess = NewController ? reinterpret_cast<UObject*>(NewController)->FindFunction(FName(L"Possess")) : nullptr;
    Reflection::FParams Params(Possess, true);
    const bool bPossessed = Possess && NewPawn && Params.Set(L"InPawn", NewPawn) && Params.Call(reinterpret_cast<UObject*>(NewController));
    AFortPlayerStateAthena* const State = NewPawn ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<APawn*>(NewPawn)->PlayerState))) : nullptr;
    if (State)
    {
        State->TeamIndex = EFortTeam{ Team };
        // What Login gives: whose building a piece is.
        State->WorldPlayerId = 9000 + Team;
    }
    if (NewPawn)
    {
        reinterpret_cast<AFortPlayerPawnAthena*>(NewPawn)->SetMaxHealth(100.0f);
        reinterpret_cast<AFortPlayerPawnAthena*>(NewPawn)->SetHealth(100.0f);
    }
    PLOG("player of team %d: possessed %d, state %d, abilities %s", Team, bPossessed ? 1 : 0, State ? 1 : 0, *NameOf(reinterpret_cast<UObject*>(ProbeSystem(NewPawn))));
    return reinterpret_cast<AFortPlayerControllerAthena*>(NewController);
}

static AFortPlayerPawnAthena* ProbePawn(AFortPlayerController* Controller)
{
    return Controller ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(reinterpret_cast<AController*>(Controller)->Pawn))) : nullptr;
}

static UFortWorldItem* ProbeItem(AFortPlayerController* Controller, const UFortItemDefinition* Definition)
{
    AFortInventory* const Inventory = Controller->WorldInventory;
    if (!Inventory)
    {
        return nullptr;
    }
    FFortItemList& List = Inventory->Inventory;
    TArray<UFortWorldItem*>& Instances = List.ItemInstances;
    for (UFortWorldItem* const Item : Instances)
    {
        const FFortItemEntry& Entry = Item->ItemEntry;
        if (static_cast<UFortItemDefinition*>(Entry.ItemDefinition) == Definition)
        {
            return Item;
        }
    }
    return nullptr;
}

static bool ProbeTake(AFortPlayerController* Controller, const wchar_t* Path, int32_t Count = 1)
{
    UFortWorldItemDefinition* const Definition = LoadObject<UFortWorldItemDefinition>(nullptr, Path);
    if (!Definition)
    {
        PLOG("no item %s", Path);
        return false;
    }
    UFortKismetLibrary::K2_GiveItemToPlayer(Controller, Definition, Count, false, 1, true);
    UFortWorldItem* const Item = ProbeItem(Controller, Definition);
    if (Item)
    {
        const FFortItemEntry& Entry = Item->ItemEntry;
        Controller->ServerExecuteInventoryItem_Implementation(Entry.ItemGuid);
    }
    PLOG("take %s: item %d, in hand %s", *NameOf(reinterpret_cast<UObject*>(Definition)), Item ? 1 : 0, *NameOf(reinterpret_cast<UObject*>(static_cast<AFortWeapon*>(ProbePawn(Controller)->CurrentWeapon))));
    return Item != nullptr;
}

static void ProbeDrop(AFortPlayerController* Controller, const wchar_t* Path)
{
    UFortWorldItem* const Item = ProbeItem(Controller, LoadObject<UFortWorldItemDefinition>(nullptr, Path));
    if (Item)
    {
        const FFortItemEntry& Entry = Item->ItemEntry;
        const FGuid Guid = Entry.ItemGuid;
        Controller->ServerSpawnInventoryDrop_Implementation(Guid, 1);
    }
    PLOG("drop: item %d, left %d", Item ? 1 : 0, ProbeItem(Controller, LoadObject<UFortWorldItemDefinition>(nullptr, Path)) ? 1 : 0);
}

static void ProbeState(const wchar_t* When, UWorld* World, AFortPlayerController* Controller)
{
    AFortPlayerPawnAthena* const Pawn = ProbePawn(Controller);
    if (!Pawn)
    {
        PLOG("%s: no pawn", When);
        return;
    }
    AActor* const Actor = reinterpret_cast<AActor*>(Pawn);
    const FVector L = LocationOf(Actor);
    PLOG("%s: at (%.0f, %.0f, %.0f) health %.0f shield %.0f holds %s; abilities%s; tags%s", When, L.X, L.Y, L.Z, Pawn->GetHealth(), Pawn->GetShield(), *NameOf(reinterpret_cast<UObject*>(static_cast<AFortWeapon*>(Pawn->CurrentWeapon))), *ProbeAbilities(Actor), *ProbeTags(Actor));
    ProbeOwned(World, L"/Script/FortniteGame.BuildingGameplayActor", L"HighTower");
    ProbeOwned(World, L"/Script/FortniteGame.BuildingGameplayActor", L"Curie");
    ProbeOwned(World, L"/Script/FortniteGame.FortProjectileBase", L"Prj");
}

// The drone's own memory of its last death event: who the damage was by.
static FString ProbeFrame(AActor* Actor, const wchar_t* Function, const wchar_t* Name)
{
    UObject* const Object = reinterpret_cast<UObject*>(Actor);
    UFunction* const Graph = Object->FindFunction(FName(Function));
    UProperty* const Frame = Graph ? Graph->GetOuter()->IsA(UClass::StaticClass()) ? static_cast<UClass*>(Graph->GetOuter())->FindPropertyByName(FName(L"UberGraphFrame")) : nullptr : nullptr;
    UProperty* const Value = Graph ? Graph->FindPropertyByName(FName(Name)) : nullptr;
    uint8_t* const Memory = Frame ? *Frame->ContainerPtrToValuePtr<uint8_t*>(Object) : nullptr;
    return Memory && Value ? NameOf(*Value->ContainerPtrToValuePtr<UObject*>(Memory)) : FString::Printf(L"unreadable (%d %d %d)", Graph ? 1 : 0, Frame ? 1 : 0, Value ? 1 : 0);
}

static FString ProbeFinisher(AFortPlayerControllerAthena* Dead)
{
    UObject* const State = reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<AController*>(Dead)->PlayerState));
    UProperty* const Info = State ? State->GetClass()->FindPropertyByName(FName(L"DeathInfo", FNAME_Find)) : nullptr;
    static UScriptStruct* const Struct = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.DeathInfo");
    UProperty* const Finisher = Struct ? Struct->FindPropertyByName(FName(L"FinisherOrDowner", FNAME_Find)) : nullptr;
    return Info && Finisher ? NameOf(*Finisher->ContainerPtrToValuePtr<UObject*>(Info->ContainerPtrToValuePtr<uint8_t>(State))) : FString(L"unreadable");
}


static void ProbeInventory(AFortPlayerController* Controller)
{
    AFortInventory* const Inventory = Controller->WorldInventory;
    TArray<UFortWorldItem*>& Instances = static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances;
    FString Text;
    for (UFortWorldItem* const Item : Instances)
    {
        const FFortItemEntry& Entry = Item->ItemEntry;
        Text = FString::Printf(L"%s %s x%d ammo %d%s;", *Text, *NameOf(reinterpret_cast<UObject*>(static_cast<UFortItemDefinition*>(Entry.ItemDefinition))), static_cast<int32_t>(Entry.Count), static_cast<int32_t>(Entry.LoadedAmmo),
            Entry.inventory_overflow_date ? L" OVERFLOW" : L"");
    }
    PLOG("inventory, room for %d:%s", Inventory->GetBackpackSpace(), *Text);
}

static float ProbeFloat(UObject* Object, const wchar_t* Name)
{
    UProperty* const Property = Object ? Object->GetClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    return Property ? *Property->ContainerPtrToValuePtr<float>(Object) : -99.0f;
}

static float ProbeHealth(AActor* Actor)
{
    UFunction* const Function = Actor ? reinterpret_cast<UObject*>(Actor)->FindFunction(FName(Cast<ABuildingActor>(reinterpret_cast<UObject*>(Actor)) ? L"GetHealth" : L"GetVehicleHealth", FNAME_Find)) : nullptr;
    Reflection::FParams Params(Function, true);
    return Function && Params.Call(reinterpret_cast<UObject*>(Actor)) ? Params.Take<float>(L"ReturnValue") : -1.0f;
}


static void ProbeFill(AFortPlayerController* Controller)
{
    if (AFortPlayerPawnAthena* const Pawn = ProbePawn(Controller))
    {
        Pawn->SetHealth(100.0f);
        Pawn->SetShield(100.0f);
    }
}

// The second logged-in player, put on the ground there with full health and shield.

// Real pickups, as a player takes them (AFortPickup::GivePickupTo).
static void ProbeListPickups(UWorld* World, const wchar_t* When, const FVector& At)
{
    FString Text;
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), AFortPickup::StaticClass()))
    {
        AFortPickup* const Pickup = Cast<AFortPickup>(reinterpret_cast<UObject*>(Actor));
        if (Pickup && !Pickup->bPickedUp && (LocationOf(Actor) - At).Size() < 1500.0f)
        {
            const FFortItemEntry& Entry = Pickup->PrimaryPickupItemEntry;
            Text = FString::Printf(L"%s %s x%d;", *Text, *NameOf(reinterpret_cast<UObject*>(static_cast<UFortItemDefinition*>(Entry.ItemDefinition))), static_cast<int32_t>(Entry.Count));
        }
    }
    PLOG("on the ground, %s:%s", When, *Text);
}

static void ProbePickUp(UWorld* World, AFortPlayerController* Controller, const wchar_t* Path)
{
    UFortWorldItemDefinition* const Definition = LoadObject<UFortWorldItemDefinition>(nullptr, Path);
    UClass* const OwnerInterface = UFortInventoryOwnerInterface::StaticClass();
    IFortInventoryOwnerInterface* const InventoryOwner = OwnerInterface && Natives::UObject_GetInterfaceAddress
        ? static_cast<IFortInventoryOwnerInterface*>(Natives::UObject_GetInterfaceAddress(reinterpret_cast<UObject*>(Controller), OwnerInterface)) : nullptr;
    const FVector At = LocationOf(reinterpret_cast<AActor*>(ProbePawn(Controller)));
    AFortPickup* const Pickup = Definition ? UFortKismetLibrary::K2_SpawnPickupInWorld(reinterpret_cast<UObject*>(World), Definition, 1, At, FVector(0.0f, 0.0f, 0.0f), 1, false) : nullptr;
    if (Pickup && InventoryOwner)
    {
        Pickup->GivePickupTo(InventoryOwner, true);
    }
    PLOG("pick up %s: pickup %d, owner %d", *NameOf(reinterpret_cast<UObject*>(Definition)), Pickup ? 1 : 0, InventoryOwner ? 1 : 0);
    ProbeInventory(Controller);
}

static void ProbeHold(AFortPlayerController* Controller, const wchar_t* Path)
{
    if (UFortWorldItem* const Item = ProbeItem(Controller, LoadObject<UFortWorldItemDefinition>(nullptr, Path)))
    {
        const FFortItemEntry& Entry = Item->ItemEntry;
        Controller->ServerExecuteInventoryItem_Implementation(Entry.ItemGuid);
    }
    PLOG("in hand: %s", *NameOf(reinterpret_cast<UObject*>(static_cast<AFortWeapon*>(ProbePawn(Controller)->CurrentWeapon))));
}

static void ProbeClear(AFortPlayerController* Controller)
{
    TArray<FGuid> Guids;
    TArray<UFortWorldItem*>& Instances = static_cast<FFortItemList&>(static_cast<AFortInventory*>(Controller->WorldInventory)->Inventory).ItemInstances;
    for (UFortWorldItem* const Item : Instances)
    {
        const FFortItemEntry& Entry = Item->ItemEntry;
        const UFortWorldItemDefinition* const Definition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Entry.ItemDefinition));
        if (Definition && Definition->bInventorySizeLimited && Definition->bCanBeDropped)
        {
            Guids.Add(Entry.ItemGuid);
        }
    }
    for (const FGuid& Guid : Guids)
    {
        UFortKismetLibrary::K2_RemoveItemFromPlayerByGuid(Controller, Guid, -1, true);
    }
}

static FString ProbeMontage(AActor* Actor)
{
    Reflection::FParams Params(reinterpret_cast<UObject*>(Actor)->FindFunction(FName(L"GetCurrentMontage")), true);
    return Params.Call(reinterpret_cast<UObject*>(Actor)) ? NameOf(Params.Take<UObject*>(L"ReturnValue")) : FString(L"unreadable");
}

// What another montage or a stun does to the cast: ACharacter::StopAnimMontage ends the one that plays as interrupted.
static bool ProbeInterrupt(AActor* Actor)
{
    Reflection::FParams Params(reinterpret_cast<UObject*>(Actor)->FindFunction(FName(L"StopAnimMontage")), true);
    return Params.Call(reinterpret_cast<UObject*>(Actor));
}

// A pawn without a client never lands: the game's own SetMovementMode ends its parachute.
static void ProbeMove(AActor* Pawn, uint8_t Mode)
{
    UObject* const Movement = Pawn ? ObjectOf(reinterpret_cast<UObject*>(Pawn), L"CharacterMovement") : nullptr;
    Reflection::FParams Params(Movement ? Movement->FindFunction(FName(L"SetMovementMode")) : nullptr, true);
    const bool bCalled = Movement && Params.Set(L"NewMovementMode", Mode) && Params.Call(Movement);
    PLOG("movement mode %d: called %d, tags%s", Mode, bCalled ? 1 : 0, *ProbeTags(Pawn));
}


// What a skydive leaves on the pawn: the flags, the holster, and how it moves.
static void ProbeFlags(AActor* Pawn, const wchar_t* When)
{
    UObject* const Of = reinterpret_cast<UObject*>(Pawn);
    FString Text;
    for (const wchar_t* Name : { L"bIsSkydiving", L"bLocalIsSkydiving", L"bIsSkydivingFromBus", L"bIsParachuteOpen", L"bIsParachuteForcedOpen", L"bWeaponHolstered" })
    {
        const bool bThere = Of && Of->GetClass()->FindPropertyByName(FName(Name, FNAME_Find));
        Text += FString(L" ") + Name + (!bThere ? L" (none)" : BoolOf(Of, Name) ? L" 1" : L" 0");
    }
    UObject* const Movement = Of ? ObjectOf(Of, L"CharacterMovement") : nullptr;
    UProperty* const Speed = Movement ? Movement->GetClass()->FindPropertyByName(FName(L"Velocity", FNAME_Find)) : nullptr;
    const FVector V = Speed ? *Speed->ContainerPtrToValuePtr<FVector>(Movement) : FVector(0.0f, 0.0f, 0.0f);
    PLOG("flags %s, %s:%s; velocity (%.0f, %.0f, %.0f)", When, *NameOf(Of), *Text, V.X, V.Y, V.Z);
}

// The game's own end of the skydive, which a player's landing calls.
static void ProbeLand(AActor* Pawn)
{
    UFunction* const End = Pawn ? reinterpret_cast<UObject*>(Pawn)->FindFunction(FName(L"EndSkydiving")) : nullptr;
    Reflection::FParams Params(End, true);
    const bool bCalled = End && Params.Call(reinterpret_cast<UObject*>(Pawn));
    PLOG("EndSkydiving on %s: function %d, called %d", *NameOf(reinterpret_cast<UObject*>(Pawn)), End ? 1 : 0, bCalled ? 1 : 0);
}

// On the ground, with nothing left of the bus, and able to fire: else no step says anything about the powers.
static bool ProbeStands(AFortPlayerController* Controller, const wchar_t* Who)
{
    AActor* const Pawn = reinterpret_cast<AActor*>(ProbePawn(Controller));
    UObject* const Movement = Pawn ? ObjectOf(reinterpret_cast<UObject*>(Pawn), L"CharacterMovement") : nullptr;
    UProperty* const Mode = Movement ? Movement->GetClass()->FindPropertyByName(FName(L"MovementMode", FNAME_Find)) : nullptr;
    const int32_t Moves = Mode ? *Mode->ContainerPtrToValuePtr<uint8_t>(Movement) : -1;
    const FString Tags = Pawn ? ProbeTags(Pawn) : FString(L"no pawn");
    bool bClean = Pawn != nullptr;
    for (const wchar_t* Left : { L"Parachuting", L"Skydiving", L"InAircraft", L"Soy.Boarding" }) { bClean = bClean && !Tags.Contains(Left); }
    const int32_t Fired = Pawn ? ProbeActivate(Pawn, L"Ranged_GenericDamage") : 0;
    const bool bOk = bClean && Moves == 1 && Fired > 0;
    PLOG("%s %s stands on the ground: movement mode %d (1 walks), tags clean %d, rifle started %d; tags%s", bOk ? L"PASS" : L"FAIL", Who, Moves, bClean ? 1 : 0, Fired, *Tags);
    return bOk;
}

static int32_t ProbeKills(AFortPlayerController* Controller)
{
    UObject* const State = reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<AController*>(Controller)->PlayerState));
    UProperty* const Kills = State ? State->GetClass()->FindPropertyByName(FName(L"KillScore", FNAME_Find)) : nullptr;
    return Kills ? *Kills->ContainerPtrToValuePtr<int32_t>(State) : -1;
}


static TArray<UProperty*> NPropertiesOf(const UStruct* Struct)
{
    TArray<UProperty*> Found;
    for (TFieldIterator<UProperty> It(Struct); It; ++It) { Found.Add(*It); }
    return Found;
}

// ---- nplay's own script ----
#define NLOG(Format, ...) UE_LOG(LogAthenaBots, Log, TEXT("NPLAY ") Format, ##__VA_ARGS__)
struct FNPlayer
{
    FSM1Account Login;
    int32_t Match = 1;
    // The client this stands in for: its moves, its camera.
    FWeakObjectPtr DrivenPawn;
    float ClientTime = 0.0f;
    FVector Accel = FVector(0.0f, 0.0f, 0.0f);
    FRotator Look = FRotator(0.0f, 0.0f, 0.0f);
    float MaxZ = -1000000.0f;
    float MinHealth = 1000.0f;
    bool bDrive = true;
    bool bKeep = true;
    bool bOnGround = false;
};
static FNPlayer NP[8] = {
    { { L"A", L"-SM1A=" }, 1 }, { { L"B", L"-SM1B=" }, 1 }, { { L"C", L"-SM1C=" }, 1 }, { { L"H", L"-SM1H=" }, 1 },
    { { L"D", L"-SM1D=" }, 2 }, { { L"E", L"-SM1E=" }, 2 }, { { L"F", L"-SM1F=" }, 1 }, { { L"G", L"-SM1G=" }, 1 } };
static FNPlayer& NA = NP[0]; static FNPlayer& NB = NP[1]; static FNPlayer& NC = NP[2]; static FNPlayer& NH = NP[3];

static AFortPlayerControllerAthena* NPc(const FNPlayer& P) { return SM1ControllerOf(P.Login); }
static AFortPlayerPawnAthena* NPawn(const FNPlayer& P) { return SM1PawnOf(NPc(P)); }
static AActor* NActor(const FNPlayer& P) { return reinterpret_cast<AActor*>(NPawn(P)); }
static void NCheck(bool bOk, const wchar_t* What, const FString& Value = FString()) { NLOG("%s %s: %s", bOk ? L"PASS" : L"FAIL", What, *Value); }

static void NParams(const wchar_t* Path)
{
    UFunction* const Function = FindObject<UFunction>(nullptr, Path);
    FString Text;
    for (UProperty* Property : Function ? NPropertiesOf(Function) : TArray<UProperty*>()) { Text = FString::Printf(L"%s %s(%d)", *Text, *Property->GetName(), static_cast<int32_t>(Property->ElementSize)); }
    NLOG("params %s: %s", Path, Function ? *Text : L"NO FUNCTION");
}

static FVector NVelocity(AActor* Pawn)
{
    UObject* const Movement = Pawn ? ObjectOf(reinterpret_cast<UObject*>(Pawn), L"CharacterMovement") : nullptr;
    UProperty* const Speed = Movement ? Movement->GetClass()->FindPropertyByName(FName(L"Velocity", FNAME_Find)) : nullptr;
    return Speed ? *Speed->ContainerPtrToValuePtr<FVector>(Movement) : FVector(0.0f, 0.0f, 0.0f);
}

static int32_t NMode(AActor* Pawn)
{
    UObject* const Movement = Pawn ? ObjectOf(reinterpret_cast<UObject*>(Pawn), L"CharacterMovement") : nullptr;
    UProperty* const Mode = Movement ? Movement->GetClass()->FindPropertyByName(FName(L"MovementMode", FNAME_Find)) : nullptr;
    return Mode ? *Mode->ContainerPtrToValuePtr<uint8_t>(Movement) : -1;
}

static AActor* NVehicle(AActor* Pawn)
{
    static UFunction* const Function = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerPawn:GetVehicleActor");
    Reflection::FParams Params(Function, true);
    return Pawn && Function && Params.Call(reinterpret_cast<UObject*>(Pawn)) ? Params.Take<AActor*>(L"ReturnValue") : nullptr;
}

static void NLine(const wchar_t* When, const FNPlayer& P)
{
    AFortPlayerPawnAthena* const Pawn = NPawn(P);
    AActor* const Actor = reinterpret_cast<AActor*>(Pawn);
    if (!Pawn) { NLOG("  %s, %s: no pawn", When, P.Login.Tag); return; }
    const FVector L = LocationOf(Actor), V = NVelocity(Actor);
    NLOG("  %s, %s: (%.0f, %.0f, %.0f) speed (%.0f, %.0f, %.0f) mode %d, health %.0f shield %.0f (lowest %.0f), highest z %.0f, ignores next fall %d, DBNO %d, hand %s, vehicle %s; abilities%s", When, P.Login.Tag, L.X, L.Y, L.Z, V.X, V.Y, V.Z, NMode(Actor), Pawn->GetHealth(), Pawn->GetShield(),
        P.MinHealth, P.MaxZ, BoolOf(reinterpret_cast<UObject*>(Pawn), L"bIgnoreNextFallingDamage") ? 1 : 0, Pawn->bIsDBNO ? 1 : 0, *NameOf(reinterpret_cast<UObject*>(static_cast<AFortWeapon*>(Pawn->CurrentWeapon))), *NameOf(reinterpret_cast<UObject*>(NVehicle(Actor))), *ProbeAbilities(Actor));
}

// A client's frame: one ServerMove (its location (1, 2, 3), a double move's first half: unchecked) and one camera update.
static void NDrive(float Delta)
{
    static UFunction* const Move = FindObject<UFunction>(nullptr, L"/Script/Engine.Character:ServerMove");
    static UFunction* const Camera = FindObject<UFunction>(nullptr, L"/Script/Engine.PlayerController:ServerUpdateCamera");
    for (FNPlayer& P : NP)
    {
        AFortPlayerPawnAthena* const Pawn = P.Login.LandedAt >= 0 && P.Login.GoneAt < 0 ? NPawn(P) : nullptr;
        AActor* const Actor = reinterpret_cast<AActor*>(Pawn);
        if (!Pawn || Pawn->bIsDying) { continue; }
        P.MaxZ = FMath::Max(P.MaxZ, LocationOf(Actor).Z);
        P.MinHealth = FMath::Min(P.MinHealth, Pawn->GetHealth() + Pawn->GetShield());
        if (!P.bDrive || NVehicle(Actor)) { continue; }
        if (P.DrivenPawn.Get() != reinterpret_cast<UObject*>(Pawn)) { P.DrivenPawn = FWeakObjectPtr(reinterpret_cast<UObject*>(Pawn)); P.ClientTime = 0.0f; }
        P.ClientTime += Delta;
        const uint32_t Pitch = static_cast<uint16_t>(static_cast<int32_t>(P.Look.Pitch * 65536.0f / 360.0f)), Yaw = static_cast<uint16_t>(static_cast<int32_t>(P.Look.Yaw * 65536.0f / 360.0f));
        const FVector Unchecked(1.0f, 2.0f, 3.0f);
        Reflection::FParams Params(Move, true);
        if (Move && Params.Set(L"TimeStamp", P.ClientTime) && Params.CopyStruct(L"InAccel", &P.Accel) && Params.CopyStruct(L"ClientLoc", &Unchecked) && Params.Set(L"View", (Yaw << 16) | Pitch) && Params.Set(L"ClientMovementMode", static_cast<uint8_t>(FMath::Max(NMode(Actor), 0))))
        {
            Params.Call(reinterpret_cast<UObject*>(Pawn));
        }
        Reflection::FParams View(Camera, true);
        const FVector Eye = LocationOf(Actor) + FVector(0.0f, 0.0f, 80.0f);
        if (Camera && View.CopyStruct(L"CamLoc", &Eye) && View.Set(L"CamPitchAndYaw", static_cast<int32_t>((Yaw << 16) | Pitch)))
        {
            View.Call(reinterpret_cast<UObject*>(NPc(P)));
        }
    }
}

static bool NGround(UWorld* World, const FVector& Over, FVector& Out)
{
    UObject* Floor = nullptr;
    UObject* Part = nullptr;
    return UKismetSystemLibrary::LineTraceSingle(reinterpret_cast<UObject*>(World), Over + FVector(0.0f, 0.0f, 3000.0f), Over - FVector(0.0f, 0.0f, 6000.0f), 0, false, false, Out, Floor, Part);
}

static void NPut(UWorld* World, FNPlayer& P, const FVector& At, float Up = 110.0f)
{
    FVector Point;
    AActor* const Pawn = NActor(P);
    if (Pawn && NGround(World, At, Point)) { Pawn->TeleportTo(Point + FVector(0.0f, 0.0f, Up), P.Look); }
    P.Accel = FVector(0.0f, 0.0f, 0.0f);
}

static void NFill(FNPlayer& P) { if (NPc(P) && NPawn(P)) { ProbeFill(NPc(P)); } P.MinHealth = 1000.0f; P.MaxZ = -1000000.0f; }

static void NLookAt(FNPlayer& P, const FVector& At)
{
    const FVector D = At - (LocationOf(NActor(P)) + FVector(0.0f, 0.0f, 80.0f));
    P.Look = FRotator(static_cast<float>(atan2(D.Z, sqrt(D.X * D.X + D.Y * D.Y)) * 57.29578), static_cast<float>(atan2(D.Y, D.X) * 57.29578), 0.0f);
    NPc(P)->SetControlRotation(P.Look);
}

static void NLeave(FNPlayer& P, int32_t T)
{
    NLine(L"just before leaving", P);
    P.Login.GoneAt = T;
    reinterpret_cast<AActor*>(NPc(P))->Destroy(); // AController::Destroyed and the game mode's Logout, as a lost connection's cleanup
    NLOG("%s has left", P.Login.Tag);
}

static void NPawnAfter(const wchar_t* When, UObject* PawnObject)
{
    AFortPlayerPawnAthena* const Pawn = reinterpret_cast<AFortPlayerPawnAthena*>(PawnObject);
    if (!Pawn) { NLOG("  %s: the pawn is gone", When); return; }
    AActor* const Actor = reinterpret_cast<AActor*>(Pawn);
    const FVector L = LocationOf(Actor);
    NLOG("  %s: %s at (%.0f, %.0f, %.0f) mode %d, health %.0f, DBNO %d, dying %d, controller %s, hand %s, vehicle %s, hoister %s, hoistee %s; active%s; tags%s", When, *NameOf(PawnObject), L.X, L.Y, L.Z, NMode(Actor), Pawn->GetHealth(), Pawn->bIsDBNO ? 1 : 0, Pawn->bIsDying ? 1 : 0,
        *NameOf(reinterpret_cast<UObject*>(static_cast<AController*>(reinterpret_cast<APawn*>(Pawn)->Controller))), *NameOf(reinterpret_cast<UObject*>(static_cast<AFortWeapon*>(Pawn->CurrentWeapon))), *NameOf(reinterpret_cast<UObject*>(NVehicle(Actor))),
        *NameOf(ObjectOf(PawnObject, L"DBNOHoister")), *NameOf(ObjectOf(PawnObject, L"DBNOHoistee")), *ProbeAbilities(Actor), *ProbeTags(Actor));
}

static void NDeath(const wchar_t* When, const FNPlayer& P)
{
    AFortPlayerControllerAthena* const PC = NPc(P);
    AFortPlayerStateAthena* const State = SM1StateOf(PC);
    if (!PC || !State) { NLOG("  %s, %s: no controller", When, P.Login.Tag); return; }
    UObject* const Object = reinterpret_cast<UObject*>(PC);
    FDeathInfo& Info = State->DeathInfo;
    AActor* const Finisher = Info.FinisherOrDowner;
    UProperty* const Report = Object->GetClass()->FindPropertyByName(FName(L"PlayerDeathReport", FNAME_Find));
    APlayerState* const Killer = Report ? *reinterpret_cast<APlayerState**>(Report->ContainerPtrToValuePtr<uint8_t>(Object) + FFortPlayerDeathReport::KillerPlayerStateOffset()) : nullptr;
    UProperty* const Name = Object->GetClass()->FindPropertyByName(FName(L"StateName", FNAME_Find));
    Reflection::FParams View(FindObject<UFunction>(nullptr, L"/Script/Engine.Controller:GetViewTarget"), true);
    AActor* const Target = View.Call(Object) ? View.Take<AActor*>(L"ReturnValue") : nullptr;
    AFortPlayerStateAthena* const Watched = State->SpectatingTarget;
    NLOG("  %s, %s: place %d, cause %d, distance %.0f, finisher %s, initialized %d, DBNO %d, report's killer %s; controller state %s, to spectate %s, view target %s, watches %s", When, P.Login.Tag, static_cast<int32_t>(State->Place), static_cast<int32_t>(Info.DeathCause), static_cast<float>(Info.Distance),
        *NameOf(reinterpret_cast<UObject*>(Finisher)), Info.bInitialized ? 1 : 0, Info.bDBNO ? 1 : 0, *NameOf(reinterpret_cast<UObject*>(Killer)), Name ? *Name->ContainerPtrToValuePtr<FName>(Object)->ToString() : L"?", *NameOf(reinterpret_cast<UObject*>(static_cast<APawn*>(PC->PlayerToSpectateOnDeath))),
        *NameOf(reinterpret_cast<UObject*>(Target)), Watched ? *Watched->GetPlayerName() : L"nobody");
}

static AActor* NWall(UWorld* World, const FVector& At, float Yaw)
{
    AActor* const Wall = ProbeSpawn(World, L"/Game/Building/ActorBlueprints/Player/Wood/L1/PBWA_W1_Solid.PBWA_W1_Solid_C", At);
    if (Wall) { Wall->TeleportTo(At, FRotator(0.0f, Yaw, 0.0f)); }
    return Wall;
}


// Things a client does between two of the script's seconds.
struct FNLater { float In; void (*Run)(); };
static TArray<FNLater> NQueue;
static FWeakObjectPtr NWorldPtr;
static float NWatch = 0.0f;
static UWorld* NWorld() { return reinterpret_cast<UWorld*>(NWorldPtr.Get()); }
static void NLater(float In, void (*Run)()) { NQueue.Add(FNLater{ In, Run }); }
static void NFrame(float Delta)
{
    for (int32_t I = 0; I < NQueue.Num();)
    {
        NQueue[I].In -= Delta;
        if (NQueue[I].In > 0.0f) { ++I; continue; }
        void (*const Run)() = NQueue[I].Run;
        NQueue.RemoveAt(I);
        Run();
    }
    if (NWatch > 0.0f)
    {
        NWatch -= Delta;
        static UClass* const Class = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortProjectileBase");
        for (AActor* const Actor : Class && NWorld() ? UGameplayStatics::GetAllActorsOfClass(NWorldPtr.Get(), Class) : TArray<AActor*>())
        {
            const FVector L = LocationOf(Actor);
            if (NameOf(reinterpret_cast<UObject*>(Actor)).Contains(L"SkyStrike")) { NLOG("  hammer %s at (%.0f, %.0f, %.0f)", *NameOf(reinterpret_cast<UObject*>(Actor)), L.X, L.Y, L.Z); }
        }
    }
}

static void NLaunch(FNPlayer& P, float Up)
{
    const FVector Velocity(0.0f, 0.0f, Up);
    if (NActor(P)) { SM1Rpc(reinterpret_cast<UObject*>(NActor(P)), L"LaunchCharacter", [&](Reflection::FParams& Params) { return Params.CopyStruct(L"LaunchVelocity", &Velocity) && Params.Set(L"bXYOverride", true) && Params.Set(L"bZOverride", true); }); }
}

// The ability instance's own values, and where the server's camera of the player is.
static void NStrike(const wchar_t* When)
{
    UAbilitySystemComponent* const System = ProbeSystem(NActor(NC));
    for (const FGameplayAbilitySpecHandle& Handle : ProbeHandles(NActor(NC), L"SkyStrike", false))
    {
        FGameplayAbilitySpec* const Spec = const_cast<FGameplayAbilitySpec*>(System->FindAbilitySpecFromHandle(Handle));
        TArray<UGameplayAbility*>& Instances = Spec->ReplicatedInstances;
        TArray<UGameplayAbility*>& Others = Spec->NonReplicatedInstances;
        for (int32_t I = 0; I < Instances.Num() + Others.Num(); ++I)
        {
            UObject* const Ability = reinterpret_cast<UObject*>(I < Instances.Num() ? Instances[I] : Others[I - Instances.Num()]);
            const auto Vec = [&](const wchar_t* Name) { UProperty* const Property = Ability->GetClass()->FindPropertyByName(FName(Name, FNAME_Find)); return Property ? *Property->ContainerPtrToValuePtr<FVector>(Ability) : FVector(-1.0f, -1.0f, -1.0f); };
            const FVector From = Vec(L"HammerTraceStart"), To = Vec(L"HammerTraceEnd");
            NLOG("  %s, %s: from (%.0f, %.0f, %.0f) to (%.0f, %.0f, %.0f), spawned %d", When, *NameOf(Ability), From.X, From.Y, From.Z, To.X, To.Y, To.Z, BoolOf(Ability, L"SpawnedProjectileAlready") ? 1 : 0);
        }
    }
    UObject* const Camera = ObjectOf(reinterpret_cast<UObject*>(NPc(NC)), L"PlayerCameraManager");
    UFunction* const Where = Camera ? Camera->FindFunction(FName(L"GetCameraLocation")) : nullptr;
    UFunction* const Turned = Camera ? Camera->FindFunction(FName(L"GetCameraRotation")) : nullptr;
    Reflection::FParams A(Where, true), B(Turned, true);
    if (Where && Turned && A.Call(Camera) && B.Call(Camera))
    {
        const FVector L = A.Take<FVector>(L"ReturnValue");
        const FRotator R = B.Take<FRotator>(L"ReturnValue");
        NLOG("  %s, camera (%.0f, %.0f, %.0f) pitch %.1f yaw %.1f, looks %.1f %.1f; montage %s", When, L.X, L.Y, L.Z, R.Pitch, R.Yaw, NC.Look.Pitch, NC.Look.Yaw, *ProbeMontage(NActor(NC)));
    }
}

// What a client's UFortAbilityTask_PlayMontageWaitTarget sends as its montage triggers.
static void NTriggered(FNPlayer& P, const wchar_t* Filter)
{
    static UFunction* const Function = FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemComponent:ServerSetReplicatedTargetData");
    for (const FGameplayAbilitySpecHandle& Handle : ProbeHandles(NActor(P), Filter, true))
    {
        FStructValue Key(FPredictionKey::StaticStruct());
        static_cast<FPredictionKey*>(Key.Get())->Current = static_cast<int16_t>(ProbeKeys.FindOrAdd(Handle.Handle));
        Reflection::FParams Params(Function, true);
        const bool bSent = Function && Params.CopyStruct(L"AbilityHandle", &Handle) && Params.CopyStruct(L"AbilityOriginalPredictionKey", Key.Get()) && Params.CopyStruct(L"CurrentPredictionKey", Key.Get()) && Params.Call(reinterpret_cast<UObject*>(ProbeSystem(NActor(P))));
        NLOG("  montage triggered, sent %d", bSent ? 1 : 0);
    }
}

static bool NRide(FNPlayer& P, AActor* Car)
{
    UFunction* const Function = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortInteractInterface:ServerOnAttemptInteract");
    UProperty* const Param = Function ? Function->FindPropertyByName(FName(L"InteractType")) : nullptr;
    UScriptStruct* const Struct = Param ? static_cast<UStructProperty*>(Param)->Struct : nullptr;
    void* const Interface = Car ? Natives::UObject_GetInterfaceAddress(reinterpret_cast<UObject*>(Car), FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortInteractInterface")) : nullptr;
    if (!Struct || !Interface || !NPawn(P) || Natives::IFortInteractInterface_ServerOnAttemptInteractIndex < 0) { NLOG("MISS interaction: struct %d interface %d", Struct ? 1 : 0, Interface ? 1 : 0); return false; }
    Reflection::FParams Params(Function, true);
    uint8_t* const Type = static_cast<uint8_t*>(Params.GetAddress(L"InteractType"));
    const FWeakObjectPtr Pawn(reinterpret_cast<UObject*>(NPawn(P)));
    FMemory::Memcpy(Type + Struct->FindPropertyByName(FName(L"RequestingPawn"))->GetOffset_ForInternal(), &Pawn, sizeof(Pawn));
    const bool bTaken = reinterpret_cast<bool (*)(void*, const void*)>((*static_cast<void***>(Interface))[Natives::IFortInteractInterface_ServerOnAttemptInteractIndex])(Interface, Type);
    NLOG("%s takes %s: %d", P.Login.Tag, *NameOf(reinterpret_cast<UObject*>(Car)), bTaken ? 1 : 0);
    return bTaken;
}

static const wchar_t* const NGauntlets = L"/HighTower/Items/Tomato/Repulsors/CoreBR/WID_HighTower_Tomato_Repulsor_CoreBR.WID_HighTower_Tomato_Repulsor_CoreBR";
static const wchar_t* const NRifle = L"/Game/Athena/Items/Weapons/WID_Assault_Auto_Athena_C_Ore_T02.WID_Assault_Auto_Athena_C_Ore_T02";
static const wchar_t* const NUnibeam = L"/HighTower/Items/Tomato/RepulsorCannon/CoreBR/WID_HighTower_Tomato_RepulsorCannon_CoreBR.WID_HighTower_Tomato_RepulsorCannon_CoreBR";
static const wchar_t* const NMjolnir = L"/HighTower/Items/Tapas/SkyStrike/CoreBR/WID_HighTower_Tapas_SkyStrike_CoreBR.WID_HighTower_Tapas_SkyStrike_CoreBR";
static const wchar_t* const NFlopper = L"/Game/Athena/Items/Consumables/Flopper/BattleFlopper/WID_Athena_BattleFlopper.WID_Athena_BattleFlopper";

static int32_t NIndicated(FNPlayer& P, const wchar_t* List)
{
    UObject* const Component = ObjectOf(reinterpret_cast<UObject*>(NPc(P)), L"IndicatedActorManagementComponent");
    UProperty* const Property = Component ? Component->GetClass()->FindPropertyByName(FName(List, FNAME_Find)) : nullptr;
    const uint8_t* const Memory = Property ? Property->ContainerPtrToValuePtr<uint8_t>(Component) : nullptr;
    AActor* const Near = NActor(NB);
    AActor* const Far = NActor(NH);
    int32_t Found = 0;
    for (int32_t Offset = 0; Memory && Offset < 0x200; Offset += 8)
    {
        const int32_t Num = *reinterpret_cast<const int32_t*>(Memory + Offset + 8), Max = *reinterpret_cast<const int32_t*>(Memory + Offset + 12);
        const uint8_t* const Data = *reinterpret_cast<const uint8_t* const*>(Memory + Offset);
        if (!Data || Num <= 0 || Num > Max || Max >= 64) { continue; }
        bool bNear = false, bFar = false;
        for (int32_t In = 0; In < Num * 0x20; In += 8) // at least 0x20 a row
        {
            bNear = bNear || (Near && *reinterpret_cast<AActor* const*>(Data + In) == Near);
            bFar = bFar || (Far && *reinterpret_cast<AActor* const*>(Data + In) == Far);
        }
        NLOG("  %s +%x: %d rows, names the near enemy %d, the far one %d", List, Offset, Num, bNear ? 1 : 0, bFar ? 1 : 0);
        Found |= (bNear ? 1 : 0) | (bFar ? 2 : 0);
        break;
    }
    return Found;
}

static FVector NHome;
static FWeakObjectPtr NWallPtr, NCarPtr, NLeftPawn[2], NVictim, NCarrier;

static bool NFindHome(UWorld* World)
{
    for (int32_t Spot = 0; Spot < 400; ++Spot)
    {
        const FVector Over(-40000.0f + 4000.0f * (Spot % 20), -40000.0f + 4000.0f * (Spot / 20), 3000.0f);
        FVector Point[4];
        bool bFlat = true;
        const FVector Off[4] = { FVector(0.0f, 0.0f, 0.0f), FVector(1500.0f, 0.0f, 0.0f), FVector(3000.0f, 0.0f, 0.0f), FVector(0.0f, 1500.0f, 0.0f) };
        for (int32_t I = 0; I < 4 && bFlat; ++I)
        {
            UObject* Floor = nullptr;
            UObject* Part = nullptr;
            const FVector From = Over + Off[I] + FVector(0.0f, 0.0f, 15000.0f);
            bFlat = UKismetSystemLibrary::LineTraceSingle(reinterpret_cast<UObject*>(World), From, From - FVector(0.0f, 0.0f, 25000.0f), 0, false, false, Point[I], Floor, Part)
                && NameOf(Floor).Contains(L"Landscape") && Point[I].Z > 100.0f && fabsf(Point[I].Z - Point[0].Z) < 250.0f;
        }
        FVector Eye;
        UObject* Block = nullptr;
        UObject* Part = nullptr;
        if (bFlat && !UKismetSystemLibrary::LineTraceSingle(reinterpret_cast<UObject*>(World), Point[0] + FVector(0.0f, 0.0f, 180.0f), Point[2] + FVector(0.0f, 0.0f, 150.0f), 0, false, false, Eye, Block, Part))
        {
            NHome = Point[0];
            NLOG("home (%.0f, %.0f, %.0f), flat and clear for 30 m", NHome.X, NHome.Y, NHome.Z);
            return true;
        }
    }
    return false;
}

// ---- 14.20: what a player can use ----
#include "Packed.h"
static AActor* NNearest(UWorld* World, const wchar_t* Part, const FVector& To, const wchar_t* Without = nullptr)
{
    AActor* Best = nullptr;
    float Distance = 0.0f;
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), AActor::StaticClass()))
    {
        UObject* const Object = reinterpret_cast<UObject*>(Actor);
        const FString Name = Object->GetClass()->GetName();
        if (!Name.Contains(Part) || (Without && Name.Contains(Without)) || Object->IsPendingKill()) { continue; }
        const float D = (LocationOf(Actor) - To).Size();
        if (!Best || D < Distance) { Best = Actor; Distance = D; }
    }
    const FVector L = Best ? LocationOf(Best) : FVector(0.0f, 0.0f, 0.0f);
    NLOG("nearest %s: %s at (%.0f, %.0f, %.0f)", Part, *NameOf(reinterpret_cast<UObject*>(Best)), L.X, L.Y, L.Z);
    return Best;
}

static double NNumber(AActor* Actor, const wchar_t* Name)
{
    UObject* const Object = reinterpret_cast<UObject*>(Actor);
    UProperty* const Property = Object ? Object->GetClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    if (!Property) { return -1.0; }
    const uint8_t* const Value = Property->ContainerPtrToValuePtr<uint8_t>(Object);
    if (Property->GetClass()->HasAnyCastFlag(CASTCLASS_UBoolProperty)) { return BoolOf(Object, Name) ? 1.0 : 0.0; }
    if (Property->ElementSize == 1) { return *Value; }
    if (Property->GetClass()->HasAnyCastFlag(CASTCLASS_UFloatProperty)) { return *reinterpret_cast<const float*>(Value); }
    return Property->ElementSize == 4 ? *reinterpret_cast<const int32_t*>(Value) : -1.0;
}

static float NAsk(AActor* Actor, const wchar_t* Name)
{
    UFunction* const Function = Actor ? reinterpret_cast<UObject*>(Actor)->FindFunction(FName(Name, FNAME_Find)) : nullptr;
    Reflection::FParams Params(Function, true);
    return Function && Params.Call(reinterpret_cast<UObject*>(Actor)) ? Params.Take<float>(L"ReturnValue") : -1.0f;
}

static bool NBeside(FNPlayer& P, AActor* Actor, float Distance = 150.0f, float Up = 60.0f)
{
    AActor* const Pawn = NActor(P);
    if (!Pawn || !Actor) { return false; }
    bool bMoved = false;
    P.Accel = FVector(0.0f, 0.0f, 0.0f);
    // In front of it first: a lock and some props take nobody from the side.
    const FVector Front = Actor->GetTransform().TransformPosition(FVector(1.0f, 0.0f, 0.0f)) - LocationOf(Actor);
    const double Yaw = atan2(Front.Y, Front.X);
    static const double Turns[8] = { 0.0, 0.5, -0.5, 1.0, -1.0, 1.6, -1.6, 3.14 };
    for (int32_t I = 0; I < 8 && !bMoved; ++I)
    {
        const FVector At = LocationOf(Actor) + FVector(Distance * static_cast<float>(cos(Yaw + Turns[I])), Distance * static_cast<float>(sin(Yaw + Turns[I])), Up);
        bMoved = Pawn->TeleportTo(At, P.Look) != 0;
    }
    NLookAt(P, LocationOf(Actor));
    NLOG("  %s beside %s: %d, %.0f away", P.Login.Tag, *NameOf(reinterpret_cast<UObject*>(Actor)), bMoved ? 1 : 0, (LocationOf(Pawn) - LocationOf(Actor)).Size());
    return bMoved;
}

// The client's interact key. Type: 1 a press, 2 a long press. Second: the second interaction.
static void NUse(FNPlayer& P, AActor* With, uint8_t Type, uint8_t Second = 0, UObject* Data = nullptr)
{
    if (!NPc(P) || !With) { NLOG("  nothing to use"); return; }
    NLOG("  %s uses %s, type %d, interaction %d", P.Login.Tag, *NameOf(reinterpret_cast<UObject*>(With)), Type, Second);
    SM1Rpc(SM1Component(NPc(P), L"/Script/FortniteGame.FortControllerComponent_Interaction"), L"ServerAttemptInteract", [&](Reflection::FParams& Params)
    { return Params.Set(L"ReceivingActor", With) && Params.Set(L"InteractType", Type) && Params.Set(L"InteractionBeingAttempted", Second) && (!Data || Params.Set(L"OptionalObjectData", Data)); });
}

static int32_t NCount(FNPlayer& P, const wchar_t* Path)
{
    UFortWorldItemDefinition* const Definition = LoadObject<UFortWorldItemDefinition>(nullptr, Path);
    UFortWorldItem* const Item = Definition && NPc(P) ? ProbeItem(NPc(P), Definition) : nullptr;
    return Item ? static_cast<int32_t>(static_cast<const FFortItemEntry&>(Item->ItemEntry).Count) : 0;
}

static TArray<AActor*> NOldPickups;
static void NLootBefore(UWorld* World) { NOldPickups = UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), AFortPickup::StaticClass()); }
static int32_t NLoot(UWorld* World, const wchar_t* What, const FVector& At, float Range = 1500.0f)
{
    FString Text;
    int32_t Found = 0;
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), AFortPickup::StaticClass()))
    {
        if (NOldPickups.Contains(Actor) || (LocationOf(Actor) - At).Size() > Range) { continue; }
        ++Found;
        const FFortItemEntry& Entry = reinterpret_cast<AFortPickup*>(Actor)->PrimaryPickupItemEntry;
        Text = FString::Printf(L"%s %dx %s;", *Text, static_cast<int32_t>(Entry.Count), *NameOf(reinterpret_cast<UObject*>(static_cast<UFortItemDefinition*>(Entry.ItemDefinition))));
    }
    NLOG("  loot of %s: %d new:%s", What, Found, *Text);
    return Found;
}

static FString NHand(FNPlayer& P) { return NPawn(P) ? NameOf(reinterpret_cast<UObject*>(static_cast<AFortWeapon*>(NPawn(P)->CurrentWeapon))) : FString(L"no pawn"); }
static void NHurt(FNPlayer& P, float Health, float Shield) { P.bKeep = false; if (NPawn(P)) { NPawn(P)->SetHealth(Health); NPawn(P)->SetShield(Shield); } P.MinHealth = 1000.0f; }
static float NHp(FNPlayer& P) { return NPawn(P) ? NPawn(P)->GetHealth() : -1.0f; }
static float NSh(FNPlayer& P) { return NPawn(P) ? NPawn(P)->GetShield() : -1.0f; }

// Distance further along the line from From to To.
static FVector NAway(const FVector& From, const FVector& To, float Distance)
{
    const double Yaw = atan2(To.Y - From.Y, To.X - From.X);
    return To + FVector(Distance * static_cast<float>(cos(Yaw)), Distance * static_cast<float>(sin(Yaw)), 120.0f);
}

static const wchar_t* const NWood = L"/Game/Items/ResourcePickups/WoodItemData.WoodItemData";
static const wchar_t* const NStone = L"/Game/Items/ResourcePickups/StoneItemData.StoneItemData";
static const wchar_t* const NMetal = L"/Game/Items/ResourcePickups/MetalItemData.MetalItemData";
static const wchar_t* const NKeycard = L"/Game/Athena/Items/Gameplay/Keycards/AGID_Athena_Keycard_Tomato.AGID_Athena_Keycard_Tomato";
static const wchar_t* const NRod = L"/Game/Athena/Items/Consumables/FloppingRabbit/WID_Athena_FloppingRabbit.WID_Athena_FloppingRabbit";
static const wchar_t* const NStark = L"/HighTower/Items/Tomato/Tomato_Rifle/WID_Assault_Stark_Athena_SR_Ore_T03.WID_Assault_Stark_Athena_SR_Ore_T03";
static const wchar_t* const NClaws = L"/HighTower/Items/Wasabi/Claws/CoreBR/WID_HighTower_Wasabi_Claws_CoreBR.WID_HighTower_Wasabi_Claws_CoreBR";
static const wchar_t* const NPumpHandle = L"/Game/Athena/Items/Weapons/Prototype/PetrolPump/WID_Petrol_Pump.WID_Petrol_Pump";

static void NMaterials(const wchar_t* When) { NLOG("  %s: wood %d, stone %d, metal %d, hand %s", When, NCount(NC, NWood), NCount(NC, NStone), NCount(NC, NMetal), *NHand(NC)); }

static FWeakObjectPtr NThing, NOther, NCard;
static AActor* NOf(const FWeakObjectPtr& P) { return reinterpret_cast<AActor*>(P.Get()); }
static void NFind(UWorld* World, FWeakObjectPtr& Out, const wchar_t* Part, const FVector& To, const wchar_t* Without = nullptr) { Out = FWeakObjectPtr(reinterpret_cast<UObject*>(NNearest(World, Part, To, Without))); }

static void NCensus(UWorld* World)
{
    TMap<FString, int32_t> Counts;
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), AActor::StaticClass()))
    {
        const FString Name = reinterpret_cast<UObject*>(Actor)->GetClass()->GetName();
        for (const wchar_t* Part : { L"SCMachine", L"Wumba", L"FlopperSpawn", L"GasPump", L"FactionChest", L"Keycard", L"SupplyDrop", L"CampFire", L"Campfire", L"Slurp", L"HidingProp", L"Tiered_Chest", L"Vending", L"BGA_Petrol", L"Vault_Door", L"Cake", L"Mushroom", L"Dingo", L"Drone" })
        {
            if (Name.Contains(Part)) { ++Counts.FindOrAdd(Name); break; }
        }
    }
    FString Text;
    for (const auto& Pair : Counts) { Text = FString::Printf(L"%s %s %d;", *Text, *Pair.Key, Pair.Value); }
    NLOG("census:%s", *Text);
}

static bool NHas(FNPlayer& P) { return NPawn(P) && !NPawn(P)->bIsDying; }

// A jet of the pump's own projectile, as its ability spawns it: from the pawn, at the car.
static void NFuelJet(UWorld* World, AActor* From, AActor* Car)
{
    static int32_t Shot = 0;
    const FVector Aim = LocationOf(Car) + FVector(0.0f, 0.0f, 30.0f + 40.0f * static_cast<float>(Shot++ % 3));
    FVector D = Aim - LocationOf(From);
    D.Z = 0.0f;
    const float Size = D.Size();
    D = D * (1.0f / Size);
    AActor* const Jet = ProbeSpawn(World, L"/Game/Weapons/Prototype/Petrol/B_Prj_Petrol_Pump.B_Prj_Petrol_Pump_C", LocationOf(From) + D * 60.0f + FVector(0.0f, 0.0f, 40.0f));
    UObject* const Object = reinterpret_cast<UObject*>(Jet);
    UProperty* const By = Object ? Object->GetClass()->FindPropertyByName(FName(L"Instigator", FNAME_Find)) : nullptr;
    if (By) { *By->ContainerPtrToValuePtr<AActor*>(Object) = From; }
    if (Jet) { Jet->TeleportTo(FVector(LocationOf(From).X + D.X * 90.0f, LocationOf(From).Y + D.Y * 90.0f, Aim.Z), FRotator(0.0f, 0.0f, 0.0f)); }
    UObject* const Movement = Object ? ObjectOf(Object, L"ProjectileMovementComponent") : nullptr;
    UProperty* const Speed = Movement ? Movement->GetClass()->FindPropertyByName(FName(L"Velocity", FNAME_Find)) : nullptr;
    if (Speed) { *Speed->ContainerPtrToValuePtr<FVector>(Movement) = D * 1500.0f; }
    static FWeakObjectPtr Flying;
    Flying = FWeakObjectPtr(Object);
    for (const float When : { 0.05f, 0.15f, 0.4f })
    {
        NLater(When, []() { AActor* const Now = NOf(Flying); const FVector At = Now ? LocationOf(Now) : FVector(0.0f, 0.0f, 0.0f); NLOG("  jet later: %d at (%.0f, %.0f, %.0f)", Now ? 1 : 0, At.X, At.Y, At.Z); });
    }
    const FVector JetAt = Jet ? LocationOf(Jet) : FVector(0.0f, 0.0f, 0.0f);
    NLOG("  the car at (%.0f, %.0f, %.0f)", LocationOf(Car).X, LocationOf(Car).Y, LocationOf(Car).Z); NLOG("  jet at (%.0f, %.0f, %.0f), the car %.0f from it", JetAt.X, JetAt.Y, JetAt.Z, (LocationOf(Car) - JetAt).Size());
    NLOG("  jet %s, instigator %d, speed %d, fuel in it %.1f", *NameOf(Object), By ? 1 : 0, Speed ? 1 : 0, Jet ? NNumber(Jet, L"FuelAmount") : -1.0);
}

// The guards: where each stands, and how many moved since the last look.
static void NGuards(UWorld* World, const FVector& Near)
{
    static TMap<FString, FVector> Old;
    int32_t All = 0, Moved = 0;
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), AFortPlayerPawn::StaticClass()))
    {
        const FString Name = NameOf(reinterpret_cast<UObject*>(Actor));
        if (!Name.Contains(L"Gasket")) { continue; }
        const FVector At = LocationOf(Actor);
        const FVector* const Last = Old.Find(Name);
        ++All;
        Moved += Last && (*Last - At).Size() > 50.0f ? 1 : 0;
        if ((At - Near).Size() < 5000.0f) { NLOG("  guard %s at (%.0f, %.0f, %.0f), %.0f from C, moved %.0f", *Name, At.X, At.Y, At.Z, (At - Near).Size(), Last ? (*Last - At).Size() : -1.0f); }
        Old.Add(Name, At);
    }
    NLOG("  guards: %d, %d of them moved since the last look", All, Moved);
}

// For nbots1420: one guard that came after the last phase change and the last death is killed.
static void NLateGuard(UWorld* World, int32_t S)
{
    static TSet<FString> Before;
    static FWeakObjectPtr Guard;
    static int32_t FoundAt = 0;
    if (S == 270) { NLOG("==== a guard that comes now"); }
    if (S == 270 || (!Guard.Get() && !FoundAt))
    {
        for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), AFortPlayerPawn::StaticClass()))
        {
            const FString Name = NameOf(reinterpret_cast<UObject*>(Actor));
            if (!Name.Contains(L"Gasket")) { continue; }
            if (S == 270) { Before.Add(Name); continue; }
            if (Before.Contains(Name) || FoundAt) { continue; }
            Guard = FWeakObjectPtr(reinterpret_cast<UObject*>(Actor));
            FoundAt = S;
            NLOG("  new guard %s", *Name);
        }
        if (S == 290 && !FoundAt) { NLOG("FAIL no new guard came"); }
        return;
    }
    if (!Guard.Get()) { if (S == FoundAt + 9) { NLOG("  the guard is gone; C's eliminations at the end: %d", static_cast<int32_t>(SM1StateOf(NPc(NC))->KillScore)); } return; }
    AFortPlayerPawnAthena* const Pawn = reinterpret_cast<AFortPlayerPawnAthena*>(Guard.Get());
    if (S == FoundAt + 9) { NLOG("  C's eliminations at the end: %d", static_cast<int32_t>(SM1StateOf(NPc(NC))->KillScore)); }
    if (S == FoundAt + 1) { NBeside(NC, NOf(Guard), 300.0f); }
    if (S == FoundAt + 6) { NBeside(NC, NOf(Guard), 300.0f); }
    if (S == FoundAt + 3 || S == FoundAt + 7)
    {
        NLOG("  C's eliminations before: %d", static_cast<int32_t>(SM1StateOf(NPc(NC))->KillScore));
        int32_t Hits = 0;
        for (; Hits < 80 && !Pawn->bIsDying && !(S == FoundAt + 3 && Pawn->bIsDBNO) && ProbeHit(NPawn(NC), NPawn(NC)->CurrentWeapon, NOf(Guard)); ++Hits) {}
        NLOG("  %d hits, the guard's down %d, dying %d", Hits, Pawn->bIsDBNO ? 1 : 0, Pawn->bIsDying ? 1 : 0);
    }
    if (S == FoundAt + 5) { NLOG("  C's eliminations after: %d", static_cast<int32_t>(SM1StateOf(NPc(NC))->KillScore)); }
}

static bool NTour(UWorld* World, int32_t N, int32_t T)
{
    static const int32_t Ranges[][2] = { { 0, 0 }, { 270, 294 } };
    int32_t S = -1, Before0 = 0;
    for (const auto& Range : Ranges)
    {
        const int32_t Length = Range[1] - Range[0] + 1;
        if (N < Before0 + Length) { S = Range[0] + N - Before0; break; }
        Before0 += Length;
    }
    if (S < 0) { return false; }
    AFortPlayerControllerAthena* const Me = NPc(NC);
    AActor* const Mine = NActor(NC);
    static float Before = 0.0f, Speed = 0.0f;
    static int32_t Items = 0, Left = 0, Opened = -1;
    static bool bCaught = false;
    static FVector DropAt;
    FNPlayer& F = NP[6];
    FNPlayer& G = NP[7];
    if (!Me || !Mine) { NLOG("FAIL C is gone at %d", S); return false; }
    switch (S)
    {
    case 0:
        NCensus(World);
        NPut(World, NB, NHome + FVector(300.0f, 0.0f, 0.0f)); NPut(World, NH, NHome + FVector(0.0f, 4500.0f, 0.0f)); NPut(World, F, NHome + FVector(-2500.0f, 0.0f, 0.0f)); NPut(World, G, NHome + FVector(-2500.0f, 800.0f, 0.0f));
        ProbeClear(Me);
        for (const wchar_t* Path : { NWood, NStone, NMetal }) { UFortKismetLibrary::K2_GiveItemToPlayer(Me, LoadObject<UFortWorldItemDefinition>(nullptr, Path), 500, false, 1, true); }
        ProbeTake(Me, NRifle); NMaterials(L"start");
        break;
    case 1: NLOG("==== campfire"); NFind(World, NThing, L"EnvCampFire", NHome); NBeside(NC, NOf(NThing), 130.0f); break;
    case 3: NHurt(NC, 30.0f, 0.0f); Items = NCount(NC, NWood); NUse(NC, NOf(NThing), 2); break;
    case 5: NLOG("  lit %.0f, wood %d", NNumber(NOf(NThing), L"LitRepBool"), NCount(NC, NWood)); if (NNumber(NOf(NThing), L"LitRepBool") != 1.0) { NUse(NC, NOf(NThing), 1); } break;
    case 11: Before = NHp(NC); NCheck(Before > 30.0f, L"the lit campfire heals", FString::Printf(L"30 to %.0f, wood %d to %d", Before, Items, NCount(NC, NWood))); Items = NCount(NC, NWood); NUse(NC, NOf(NThing), 2); break;
    case 13: NCheck(NNumber(NOf(NThing), L"Stoked") == 1.0, L"stoking the fire", FString::Printf(L"wood %d to %d, health %.0f", Items, NCount(NC, NWood), NHp(NC))); break;
    case 15: NLOG("==== slurp mushroom"); NFind(World, NThing, L"CBGA_SilkyMoose", NHome); NBeside(NC, NOf(NThing), 90.0f); NHurt(NC, 100.0f, 0.0f); break;
    case 16: NUse(NC, NOf(NThing), 1); break;
    case 18: if (NSh(NC) <= 0.0f) { NUse(NC, NOf(NThing), 2); } break;
    case 21: NCheck(NSh(NC) > 0.0f, L"the slurp mushroom gives shield", FString::Printf(L"health %.0f shield %.0f, mushroom %s", NHp(NC), NSh(NC), *NameOf(NThing.Get()))); break;
    case 22: NLOG("==== slurp barrel"); NFind(World, NThing, L"Athena_Prop_SilkyBingo_C", NHome);
        if (!NOf(NThing)) { NThing = FWeakObjectPtr(reinterpret_cast<UObject*>(ProbeSpawn(World, L"/Game/Athena/Items/Gameplay/SilkyBingo/Athena_Prop_SilkyBingo.Athena_Prop_SilkyBingo_C", NHome))); NLOG("  none on the map, one spawned: %d", NOf(NThing) ? 1 : 0); }
        NBeside(NC, NOf(NThing), 160.0f); NHurt(NC, 100.0f, 0.0f); break;
    case 24:
        if (NOf(NThing)) { NLOG("  the barrel is a %s, health %.0f", *NThing.Get()->GetClass()->GetName(), NAsk(NOf(NThing), L"GetHealth")); }
        for (Items = 0; Items < 40 && NOf(NThing) && !NThing.Get()->IsPendingKill() && NAsk(NOf(NThing), L"GetHealth") > 0.0f && ProbeHit(NPawn(NC), NPawn(NC)->CurrentWeapon, NOf(NThing)); ++Items) {}
        NLOG("  shot %d times, its health %.0f", Items, NOf(NThing) ? NAsk(NOf(NThing), L"GetHealth") : -1.0f);
        break;
    case 25: case 26: NLOG("  barrel %s, C %.0f and %.0f", *NameOf(NThing.Get()), NHp(NC), NSh(NC)); break;
    case 28: NCheck(Items > 0 && NSh(NC) > 0.0f, L"the broken slurp barrel gives shield", FString::Printf(L"health %.0f shield %.0f", NHp(NC), NSh(NC))); NC.bKeep = true; break;
    case 30: NLOG("==== hiding prop"); NFind(World, NThing, L"HidingProp_", NHome); NBeside(NC, NOf(NThing), 170.0f); break;
    case 32: NUse(NC, NOf(NThing), 1); break;
    case 35: NCheck(ProbeTags(Mine).Contains(L"HidingProp"), L"hides in the prop", ProbeTags(Mine)); NUse(NC, NOf(NThing), 1); break;
    case 39: NCheck(!ProbeTags(Mine).Contains(L"HidingInProp") && NMode(Mine) > 0, L"out of the prop again", FString::Printf(L"mode %d,%s", NMode(Mine), *ProbeTags(Mine))); NLine(L"out of the prop", NC); break;
    case 41:
        NLOG("==== petrol pump"); NFind(World, NThing, L"GasPump_Valet", NHome); NBeside(NC, NOf(NThing), 130.0f);
        if (NOf(NThing)) { NOther = FWeakObjectPtr(reinterpret_cast<UObject*>(ProbeSpawn(World, L"/Valet/BasicCar/Valet_BasicCar_Vehicle.Valet_BasicCar_Vehicle_C", NAway(LocationOf(NOf(NThing)), LocationOf(Mine), 330.0f)))); }
        break;
    case 43: NUse(NC, NOf(NThing), 1); break;
    case 45: NCheck(NHand(NC).Contains(L"Petrol_Pump"), L"the pump's handle is in the hand", FString::Printf(L"%s, in use %.0f", *NHand(NC), NNumber(NOf(NThing), L"PumpHandleInUse"))); ProbeInventory(Me);
        if (NOf(NOther)) { SM1Rpc(NOther.Get(), L"SetFuel", [](Reflection::FParams& Params) { return Params.Set(L"NewFuel", 5.0f); }); Before = NAsk(NOf(NOther), L"GetFuel"); NLookAt(NC, LocationOf(NOf(NOther))); NLOG("  the car is %.0f away", (LocationOf(Mine) - LocationOf(NOf(NOther))).Size()); }
        break;
    // From 14.10 the car's OnServerAltInteract is empty: AFortProjectilePetrol fills the car it hits.
    case 46: case 47: if (NOf(NOther)) { NLookAt(NC, LocationOf(NOf(NOther))); NLOG("  sprays %d; abilities%s; fuel %.1f", ProbeActivate(Mine, L"Petrol_Projectile"), *ProbeAbilities(Mine), NAsk(NOf(NOther), L"GetFuel")); } break;
    case 48: case 49: case 50: if (NOf(NOther)) { NLOG("  fuel %.1f of %.1f", NAsk(NOf(NOther), L"GetFuel"), NAsk(NOf(NOther), L"GetFuelCapacity")); NFuelJet(World, Mine, NOf(NOther)); } break;
    case 51: NCheck(NAsk(NOf(NOther), L"GetFuel") > Before + 1.0f, L"the pump fills the car", FString::Printf(L"%.1f to %.1f", Before, NAsk(NOf(NOther), L"GetFuel"))); ProbeTake(Me, NRifle); break;
    case 52: NCheck(NCount(NC, NPumpHandle) == 0 && NNumber(NOf(NThing), L"PumpHandleInUse") == 0.0, L"the handle goes back when it is put away", FString::Printf(L"%d in the backpack, in use %.0f", NCount(NC, NPumpHandle), NNumber(NOf(NThing), L"PumpHandleInUse"))); break;
    case 53: if (NOf(NOther)) { NBeside(NC, NOf(NOther), 230.0f); NUse(NC, NOf(NOther), 1); } break;
    case 56: NCheck(NVehicle(Mine) == NOf(NOther) && NOf(NOther), L"C sits in the car"); SM1Rpc(reinterpret_cast<UObject*>(Me), L"ServerAttemptExitVehicle", [](Reflection::FParams&) { return true; }); break;
    case 58: NCheck(!NVehicle(Mine), L"C is out of the car"); NLine(L"out", NC); break;
    case 60:
        NLOG("==== upgrade bench"); NFind(World, NThing, L"B_Athena_Wumba", NHome);
        if (!NOf(NThing)) { NThing = FWeakObjectPtr(reinterpret_cast<UObject*>(ProbeSpawn(World, L"/Game/Athena/Items/Gameplay/Wumba/B_Athena_Wumba.B_Athena_Wumba_C", NHome))); NLOG("  none on the map, one spawned"); }
        NBeside(NC, NOf(NThing), 150.0f); ProbeTake(Me, NRifle);
        break;
    case 62: NMaterials(L"before"); Items = NCount(NC, NWood); NUse(NC, NOf(NThing), 2, 0, reinterpret_cast<UObject*>(static_cast<AFortWeapon*>(NPawn(NC)->CurrentWeapon))); break;
    case 64: NMaterials(L"after"); if (NCount(NC, NWood) == Items) { NUse(NC, NOf(NThing), 2, 1, reinterpret_cast<UObject*>(static_cast<AFortWeapon*>(NPawn(NC)->CurrentWeapon))); } break;
    case 66: NMaterials(L"after"); ProbeInventory(Me); NCheck(NCount(NC, NWood) < Items, L"the bench upgrades the rifle", FString::Printf(L"wood %d to %d, hand %s", Items, NCount(NC, NWood), *NHand(NC))); ProbeTake(Me, NRifle); break;
    case 68: NLOG("==== faction chest"); NFind(World, NThing, L"FactionChest_C", NHome); if (NBeside(NC, NOf(NThing), 130.0f)) {} NLootBefore(World); if (NOf(NThing)) { DropAt = LocationOf(NOf(NThing)); } break;
    case 70: NUse(NC, NOf(NThing), 2); break;
    case 73: NCheck(NLoot(World, L"the faction chest", DropAt) > 0, L"the faction chest opens"); break;
    case 74: NLOG("==== vault"); NFind(World, NThing, L"Keycard_Lock_Tomato", NHome); NBeside(NC, NOf(NThing), 110.0f, 20.0f); NLOG("  lock state %.0f", NNumber(NOf(NThing), L"LockState")); NUse(NC, NOf(NThing), 2); break;
    case 76: NCheck(NNumber(NOf(NThing), L"LockState") == 1.0, L"no card, no vault", FString::Printf(L"lock state %.0f", NNumber(NOf(NThing), L"LockState"))); ProbePickUp(World, Me, NKeycard); break;
    case 78: NCheck(NCount(NC, NKeycard) == 1, L"the keycard is picked up", ProbeTags(Mine)); NUse(NC, NOf(NThing), 2); break;
    case 80: NLOG("  lock state %.0f, card %d", NNumber(NOf(NThing), L"LockState"), NCount(NC, NKeycard)); if (NNumber(NOf(NThing), L"LockState") == 1.0) { NUse(NC, NOf(NThing), 1); } break;
    case 86:
        NCheck(NNumber(NOf(NThing), L"LockState") > 1.0 || NNumber(NOf(NThing), L"LockState") == 0.0, L"the card opens the lock", FString::Printf(L"lock state %.0f, card %d", NNumber(NOf(NThing), L"LockState"), NCount(NC, NKeycard)));
        if (NOf(NThing)) { NFind(World, NOther, L"Vault_Door", LocationOf(NOf(NThing))); NFind(World, NCard, L"FactionChest_NoLocks", LocationOf(NOf(NThing))); NBeside(NC, NOf(NCard), 130.0f); NLootBefore(World); if (NOf(NCard)) { DropAt = LocationOf(NOf(NCard)); } }
        break;
    case 88: NUse(NC, NOf(NCard), 2); break;
    case 91: NCheck(NLoot(World, L"the vault's chest", DropAt) > 0, L"the vault's chest opens"); break;
    // The rod as far as the server alone takes it; a client's bite and pull are its own.
    case 92: NLOG("==== fishing hole"); NFind(World, NThing, L"FlopperSpawn_World", NHome); if (NOf(NThing)) { DropAt = LocationOf(NOf(NThing)); } NBeside(NC, NOf(NThing), 500.0f, 150.0f); ProbeTake(Me, NRod); NLootBefore(World); break;
    case 94: if (NOf(NThing)) { NLookAt(NC, DropAt); } NLine(L"with the rod", NC); ProbeActivate(Mine, L"FloppingRabbit"); NLater(0.8f, []() { ProbeSignal(NActor(NC), L"FloppingRabbit", 4); NTriggered(NC, L"FloppingRabbit"); }); break;
    case 95: case 96: case 98: { AActor* const Hook = NNearest(World, L"Prj_Athena_FloppingRabbit", DropAt); NLOG("  hook %.0f from the hole; abilities%s; montage %s", Hook ? (LocationOf(Hook) - DropAt).Size() : -1.0f, *ProbeAbilities(Mine), *ProbeMontage(Mine)); break; }
    case 100:
    {
        bCaught = NLoot(World, L"the rod", LocationOf(Mine)) > 0;
        UFunction* const Function = NThing.Get() ? NThing.Get()->FindFunction(FName(L"SpawnItem")) : nullptr;
        FString Text;
        for (UProperty* const Property : Function ? NPropertiesOf(Function) : TArray<UProperty*>()) { Text = FString::Printf(L"%s %s(%d)", *Text, *Property->GetName(), static_cast<int32_t>(Property->ElementSize)); }
        NLOG("  SpawnItem:%s", *Text);
        Reflection::FParams Params(Function, true);
        for (UProperty* const Property : Function ? NPropertiesOf(Function) : TArray<UProperty*>())
        {
            if (Property->GetClass()->HasAnyCastFlag(CASTCLASS_UObjectProperty) && Property->GetName().Contains(L"Player")) { *reinterpret_cast<AActor**>(Params.GetAddress(*Property->GetName())) = Mine; }
            else if (Property->GetClass()->HasAnyCastFlag(CASTCLASS_UBoolProperty) && Property->GetName().Contains(L"Rod")) { Params.Set(*Property->GetName(), true); }
        }
        NLOG("  the hole's own SpawnItem called %d", Function && Params.Call(NThing.Get()) ? 1 : 0);
        break;
    }
    case 104: NCheck(NLoot(World, L"the fishing hole", DropAt, 3000.0f) > 0, L"the hole gives a catch", FString::Printf(L"uses left %.0f", NNumber(NOf(NThing), L"Uses"))); break;
    case 106:
        NLOG("==== reboot van"); F.bKeep = G.bKeep = false; NPut(World, NC, NHome + FVector(-2500.0f, -600.0f, 0.0f)); ProbeTake(Me, NRifle);
        NCheck(SM1StateOf(NPc(F)) && SM1StateOf(NPc(G)) && SM1StateOf(NPc(F))->TeamIndex == SM1StateOf(NPc(G))->TeamIndex, L"F and G are a team");
        break;
    case 108: case 110: case 111: case 112: case 113:
    {
        if (S > 110 && !NHas(F)) { break; }
        const float Had = NHp(F);
        int32_t Hits = 0;
        for (; Hits < 60 && NHas(F) && !(S == 108 && NPawn(F)->bIsDBNO) && ProbeHit(NPawn(NC), NPawn(NC)->CurrentWeapon, NActor(F)); ++Hits) {}
        if (S == 108) { NCheck(NPawn(F) && NPawn(F)->bIsDBNO, L"F is knocked"); Left = static_cast<int32_t>(Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()))->PlayersLeft); }
        NLOG("  %d hits, F's health %.0f to %.0f, dying %d", Hits, Had, NHp(F), NHas(F) ? 0 : 1); NDeath(L"F shot", F);
    }
        break;
    case 114: NCheck(!NHas(F), L"F is eliminated"); NCheck(SM1StateOf(NPc(F)) && static_cast<int32_t>(SM1StateOf(NPc(F))->Place) == 0, L"F is out, the team stays in, no place yet"); NFind(World, NCard, L"SCMachine_Pickup", NHome); if (NOf(NCard)) { NPut(World, G, LocationOf(NOf(NCard)) - FVector(450.0f, 0.0f, 0.0f)); } break;
    case 116: if (NOf(NCard)) { NBeside(G, NOf(NCard), 110.0f, 40.0f); NLOG("  the card's UnHide %.0f, OwnerTeam %.0f, G's team %d", NNumber(NOf(NCard), L"UnHide"), NNumber(NOf(NCard), L"OwnerTeam"), static_cast<int32_t>(SM1StateOf(NPc(G))->TeamIndex)); } break;
    case 117: NUse(G, NOf(NCard), 2); break;
    case 118: NLine(L"after the press", G); break;
    case 119: G.Accel = FVector(0.0f, 0.0f, 0.0f); NCheck(!NHas(F) && (!NOf(NCard) || NNumber(NOf(NCard), L"HideAndKill") == 1.0 || NNumber(NOf(NCard), L"IsPendingKill") == 1.0), L"G has F's reboot card", NameOf(NCard.Get())); NFind(World, NThing, L"BGA_Athena_SCMachine_C", NHome); NBeside(G, NOf(NThing), 330.0f, 80.0f); NLOG("  van state %.0f", NNumber(NOf(NThing), L"SpawnMachineState")); break;
    case 121: NUse(G, NOf(NThing), 2); break;
    case 123: NLOG("  van state %.0f", NNumber(NOf(NThing), L"SpawnMachineState")); if (NNumber(NOf(NThing), L"SpawnMachineState") == 1.0) { NUse(G, NOf(NThing), 1); } break;
    case 126:
        if (NPawn(F)) { SM1Rpc(reinterpret_cast<UObject*>(NPc(F)), L"ServerAcknowledgePossession", [&](Reflection::FParams& Params) { return Params.Set(L"P", reinterpret_cast<APawn*>(NPawn(F))); }); SM1Rpc(reinterpret_cast<UObject*>(NPc(F)), L"ServerClientPawnLoaded", [](Reflection::FParams& Params) { return Params.Set(L"bIsPawnLoaded", true); }); }
        NLine(L"F", F); break;
    case 130: case 134: NLOG("  van state %.0f", NNumber(NOf(NThing), L"SpawnMachineState")); NLine(L"F", F); break;
    case 138:
        NCheck(NHas(F) && !NPawn(F)->bIsDBNO && NHp(F) > 0.0f, L"the van brings F back", FString::Printf(L"van state %.0f, PlayersLeft %d to %d", NNumber(NOf(NThing), L"SpawnMachineState"), Left, static_cast<int32_t>(Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()))->PlayersLeft)));
        if (NPawn(F)) { ProbeInventory(NPc(F)); } NLoot(World, L"the van", NOf(NThing) ? LocationOf(NOf(NThing)) : NHome); NDeath(L"F is back", F);
        break;
    case 142: NLine(L"F later", F); if (NPawn(F)) { NCheck(NMode(NActor(F)) == 1, L"F stands on the ground"); } F.bKeep = G.bKeep = true; break;
    // For Season 14's quests (nquests): two places, and the Downfall quests' actors.
    case 200: NLOG("==== the vault's visit"); NGuards(World, FVector(55296.0f, -16384.0f, -3264.0f)); NLOG("  moved %d", Mine->TeleportTo(FVector(55296.0f, -16384.0f, -3264.0f), NC.Look) != 0 ? 1 : 0); break;
    case 203: NLine(L"at the vault", NC); break;
    case 240: case 245: case 250: case 255: case 259: NLine(L"stays at the vault", NC); NGuards(World, LocationOf(Mine)); break;
    case 205: NLOG("==== the laboratory's visit"); NLOG("  moved %d", Mine->TeleportTo(FVector(65280.0f, 71168.0f, 1728.0f), NC.Look) != 0 ? 1 : 0); break;
    case 208: NLine(L"at the laboratory", NC); break;
    case 210: case 216: case 222: case 228:
    {
        static const wchar_t* const Actors[] = { L"AthenaQuestActor_DF_BB1_0", L"AthenaQuestActor_LS1_Paperboy", L"AthenaQuestActor_DF_LS2_Map", L"AthenaQuestActor_DF_LS3_Trap" };
        NLOG("==== %s", Actors[(S - 210) / 6]);
        NFind(World, NThing, Actors[(S - 210) / 6], NHome);
        NBeside(NC, NOf(NThing), 120.0f);
        break;
    }
    case 218: NLOG("  hits the paperboy: %d", ProbeHit(NPawn(NC), NPawn(NC)->CurrentWeapon, NOf(NThing)) ? 1 : 0); break;
    case 230: NUse(NC, NOf(NThing), 2); break;
    case 212: case 224: NC.Accel = FVector(0.0f, 0.0f, 0.0f); NLine(L"beside it", NC); NUse(NC, NOf(NThing), 1); break;
    case 232: NBeside(NC, NOf(NThing), 90.0f); NUse(NC, NOf(NThing), 2); break;
    case 144: NLOG("==== Stark rifle"); NC.Look = FRotator(0.0f, 0.0f, 0.0f); NPut(World, NC, NHome); NPut(World, NB, NHome + FVector(220.0f, 0.0f, 0.0f)); ProbeTake(Me, NStark); NB.bKeep = false; break;
    case 146:
        NFill(NB); NCheck(ProbeActivate(Mine, L"Stark") > 0, L"the Stark rifle fires", ProbeAbilities(Mine)); Before = NHp(NB) + NSh(NB); ProbeHit(NPawn(NC), NPawn(NC)->CurrentWeapon, NActor(NB));
        NCheck(NHp(NB) + NSh(NB) < Before, L"the Stark rifle hurts", FString::Printf(L"%.0f to %.0f", Before, NHp(NB) + NSh(NB)));
        break;
    case 148: NLOG("==== claws"); NPut(World, NC, NHome); ProbeClear(Me); ProbeTake(Me, NClaws); break;
    case 150: NLine(L"with the claws", NC); NLOG("  tags%s", *ProbeTags(Mine)); NHurt(NC, 40.0f, 0.0f); Before = 40.0f; NC.Accel = FVector(0.0f, 2048.0f, 0.0f); break;
    case 152: Speed = NVelocity(Mine).Size(); NC.Accel = FVector(0.0f, 0.0f, 0.0f); NLOG("  walks at %.0f", Speed); break;
    case 158: NCheck(NHp(NC) > Before, L"the claws heal their owner", FString::Printf(L"%.0f to %.0f", Before, NHp(NC))); NC.bKeep = true; NFill(NC); break;
    case 160: NC.Look = FRotator(0.0f, 0.0f, 0.0f); NPut(World, NC, NHome); NPut(World, NB, NHome + FVector(170.0f, 0.0f, 0.0f)); break;
    // The swing's own trace needs its client's montage: the hit is the probe's, while the swing's ability gives its tags.
    case 162: NFill(NB); NLookAt(NC, LocationOf(NActor(NB))); NLOG("  swings %d", ProbeActivate(Mine, L"Claws_Mantis")); NLater(0.2f, []() { NLOG("  swing's tags%s", *ProbeTags(NActor(NC))); ProbeHit(NPawn(NC), NPawn(NC)->CurrentWeapon, NActor(NB)); }); NLater(0.4f, []() { NLOG("  montage %s", *ProbeMontage(NActor(NC))); }); break;
    case 164: NCheck(NB.MinHealth < 199.0f, L"a swing of the claws hurts", FString::Printf(L"B %.0f of 200; abilities%s", NB.MinHealth, *ProbeAbilities(Mine))); break;
    case 165: NFill(NB); NPut(World, NC, NHome); NPut(World, NB, NHome + FVector(300.0f, 0.0f, 0.0f)); break;
    case 167: NLaunch(NC, 700.0f); NLater(0.35f, []() { NLOG("  spin slash %d", ProbeActivate(NActor(NC), L"SpinSlash_Attack")); NLine(L"slash begins", NC); }); NLater(0.7f, []() { NLine(L"slash", NC); }); NLater(1.0f, []() { NLine(L"slash", NC); }); break;
    case 170: NLine(L"after the slash", NC); NLine(L"after the slash", NB); NCheck(NB.MinHealth < 199.0f, L"the spin slash hurts", FString::Printf(L"B %.0f of 200", NB.MinHealth)); break;
    case 172: ProbeDrop(Me, NClaws); ProbeTake(Me, NRifle); break;
    case 174: NCheck(!ProbeTags(Mine).Contains(L"Wasabi"), L"nothing of the claws stays after the drop", ProbeTags(Mine)); NB.bKeep = true; break;
    case 176: NLOG("==== llama"); NFind(World, NThing, L"SupplyDrop_Llama", NHome); NBeside(NC, NOf(NThing), 150.0f); NLootBefore(World); if (NOf(NThing)) { DropAt = LocationOf(NOf(NThing)); } break;
    case 178: NUse(NC, NOf(NThing), 2); break;
    case 182: NCheck(NLoot(World, L"the llama", DropAt) > 0, L"the llama opens"); NLOG("==== supply drop"); Opened = -1; NThing = FWeakObjectPtr(); break;
    default:
        if (S >= 270 && S <= 294) { NLateGuard(World, S); break; }
        if (S >= 200 && S < 300) { break; }
        if (S > 183 && Opened < 0 && S % 4 == 0)
        {
            const FVector Last = NOf(NThing) ? LocationOf(NOf(NThing)) : FVector(0.0f, 0.0f, 0.0f);
            if (!NOf(NThing)) { NFind(World, NThing, L"AthenaSupplyDrop_C", NHome); }
            else if ((Last - DropAt).Size() < 1.0f) { Opened = S; NBeside(NC, NOf(NThing), 190.0f); NLootBefore(World); }
            DropAt = Last;
        }
        if (Opened > 0 && S == Opened + 2) { NUse(NC, NOf(NThing), 2); }
        if (Opened > 0 && S == Opened + 6) { NCheck(NLoot(World, L"the supply drop", DropAt) > 0, L"the supply drop opens"); return false; }
        if (S > 420) { NLOG("FAIL no supply drop landed"); return false; }
        break;
    }
    return true;
}

#include "Athena/AI/FortAthenaAISpawnerData.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Pawns/FortAIPawn.h"
// ---- d1420's own steps (TEST ONLY) ----
static const wchar_t* const NCan = L"/Game/Athena/Items/Weapons/Prototype/WID_Launcher_Petrol.WID_Launcher_Petrol";
static const wchar_t* const NRocket = L"/Game/Athena/Items/Weapons/WID_Launcher_Rocket_Athena_R_Ore_T03.WID_Launcher_Rocket_Athena_R_Ore_T03";
static const wchar_t* const NCarClass = L"/Valet/BasicCar/Valet_BasicCar_Vehicle.Valet_BasicCar_Vehicle_C";

// What a client sends as its shot or swing hits: ServerTryActivateAbility, then its target data with the trace's hit.
static int16_t DPKey = 400;
static FGameplayAbilitySpecHandle DPHandle;
static bool DPTry(FNPlayer& P, const wchar_t* Filter)
{
    const TArray<FGameplayAbilitySpecHandle> Handles = ProbeHandles(NActor(P), Filter, false);
    UAbilitySystemComponent* const System = ProbeSystem(NActor(P));
    if (Handles.Num() == 0 || !System) { NLOG("  no idle ability %s", Filter); return false; }
    DPHandle = Handles[0];
    ++DPKey;
    FStructValue Key(FPredictionKey::StaticStruct());
    static_cast<FPredictionKey*>(Key.Get())->Current = DPKey;
    Reflection::FParams Try(FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemComponent:ServerTryActivateAbility"), true);
    return Try.CopyStruct(L"AbilityToActivate", &DPHandle) && Try.Set(L"InputPressed", true) && Try.CopyStruct(L"PredictionKey", Key.Get()) && Try.Call(reinterpret_cast<UObject*>(System));
}
static bool DPHit(FNPlayer& P, AActor* Target, const FGameplayTag* Tag = nullptr)
{
    UAbilitySystemComponent* const System = ProbeSystem(NActor(P));
    if (!System || !Target) { return false; }
    const FVector Eye = LocationOf(NActor(P)) + FVector(0.0f, 0.0f, 60.0f), At = LocationOf(Target) + FVector(0.0f, 0.0f, 40.0f);
    Reflection::FParams Hit(FindObject<UFunction>(nullptr, L"/Script/Engine.GameplayStatics:MakeHitResult"), true);
    Hit.Set(L"bBlockingHit", true); Hit.Set(L"Time", 0.5f); Hit.Set(L"Distance", (At - Eye).Size()); Hit.CopyStruct(L"Location", &At); Hit.CopyStruct(L"ImpactPoint", &At);
    const FVector Up(0.0f, 0.0f, 1.0f);
    Hit.CopyStruct(L"Normal", &Up); Hit.CopyStruct(L"ImpactNormal", &Up); Hit.Set(L"HitActor", Target);
    UProperty* const Root = reinterpret_cast<UObject*>(Target)->GetClass()->FindPropertyByName(FName(L"RootComponent", FNAME_Find));
    if (Root) { Hit.Set(L"HitComponent", *Root->ContainerPtrToValuePtr<UObject*>(Target)); }
    Hit.CopyStruct(L"TraceStart", &Eye); Hit.CopyStruct(L"TraceEnd", &At);
    const bool bMade = Hit.Call(FindObject<UObject>(nullptr, L"/Script/Engine.Default__GameplayStatics"));
    Reflection::FParams Data(FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary:AbilityTargetDataFromHitResult"), true);
    const bool bData = bMade && Data.CopyStruct(L"HitResult", Hit.GetAddress(L"ReturnValue")) && Data.Call(FindObject<UObject>(nullptr, L"/Script/GameplayAbilities.Default__AbilitySystemBlueprintLibrary"));
    FStructValue Key(FPredictionKey::StaticStruct());
    static_cast<FPredictionKey*>(Key.Get())->Current = DPKey;
    Reflection::FParams Send(FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemComponent:ServerSetReplicatedTargetData"), true);
    const bool bSent = bData && Send.CopyStruct(L"AbilityHandle", &DPHandle) && Send.CopyStruct(L"AbilityOriginalPredictionKey", Key.Get()) && Send.CopyStruct(L"CurrentPredictionKey", Key.Get())
        && (!Tag || Send.CopyStruct(L"ApplicationTag", Tag)) && Send.CopyStruct(L"ReplicatedTargetDataHandle", Data.GetAddress(L"ReturnValue")) && Send.Call(reinterpret_cast<UObject*>(System));
    NLOG("  hit made %d, target data sent %d", bMade ? 1 : 0, bSent ? 1 : 0);
    return bSent;
}
static void DPRelease(FNPlayer& P)
{
    if (UAbilitySystemComponent* const System = ProbeSystem(NActor(P))) { System->ServerSetInputReleased(DPHandle); }
}
static FString DPProjectiles(const FVector& Near)
{
    static UClass* const Class = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortProjectileBase");
    FString Text;
    for (AActor* const Actor : Class && NWorld() ? UGameplayStatics::GetAllActorsOfClass(NWorldPtr.Get(), Class) : TArray<AActor*>())
    {
        const FVector L = LocationOf(Actor);
        if ((L - Near).Size() < 5000.0f) { Text = FString::Printf(L"%s %s at (%.0f, %.0f, %.0f);", *Text, *NameOf(reinterpret_cast<UObject*>(Actor)), L.X, L.Y, L.Z); }
    }
    return Text;
}
static FWeakObjectPtr DPTarget;
static void DPShoot(FNPlayer& P, const wchar_t* Filter, AActor* Target)
{
    if (!Target || !NPawn(P)) { NLOG("  nothing to shoot"); return; }
    NLookAt(P, LocationOf(Target) + FVector(0.0f, 0.0f, 40.0f));
    const bool bTried = DPTry(P, Filter);
    NLOG("  %s asked for %s: %d; abilities%s; ammo %d", P.Login.Tag, Filter, bTried ? 1 : 0, *ProbeAbilities(NActor(P)), NPawn(P)->CurrentWeapon ? static_cast<int32_t>(static_cast<AFortWeapon*>(NPawn(P)->CurrentWeapon)->AmmoCount) : -1);
    DPHit(P, Target);
    DPTarget = FWeakObjectPtr(reinterpret_cast<UObject*>(Target));
    NLater(0.05f, []() { if (DPTarget.Get()) { NLOG("  in flight:%s", *DPProjectiles(LocationOf(NOf(DPTarget)))); } });
    NLater(0.2f, []() { if (DPTarget.Get()) { NLOG("  in flight later:%s", *DPProjectiles(LocationOf(NOf(DPTarget)))); } });
    if (&P == &NC) { NLater(0.4f, []() { DPRelease(NC); }); }
}

// The claws' ApplicationTags, from the weapon component's UFortMantisData.
static TArray<FGameplayTag> DPSwings(AActor* Weapon)
{
    TArray<FGameplayTag> Found;
    UClass* const Class = FindObject<UClass>(nullptr, L"/Script/MantisRuntime.FortMantisWeaponComponent");
    for (TObjectIterator<UObject> It; Class && It; ++It)
    {
        if (!It->IsA(Class) || It->GetOuter() != reinterpret_cast<UObject*>(Weapon)) { continue; }
        UObject* const Data = ObjectOf(*It, L"MantisData");
        UProperty* const Property = Data ? Data->GetClass()->FindPropertyByName(FName(L"Techniques", FNAME_Find)) : nullptr;
        const uint8_t* const List = Property ? Property->ContainerPtrToValuePtr<uint8_t>(Data) : nullptr;
        const int32_t Num = List ? *reinterpret_cast<const int32_t*>(List + 8) : 0;
        for (int32_t I = 0; I < Num && I < 20; ++I)
        {
            const uint8_t* const Technique = *reinterpret_cast<const uint8_t* const*>(List) + 0xB8 * I;
            const FGameplayTag Tag = *reinterpret_cast<const FGameplayTag*>(Technique + 0xB0);
            NLOG("  technique %d %s of %s: tag %s", I, *reinterpret_cast<const FName*>(Technique)->ToString(), *NameOf(Data), *Tag.TagName.ToString());
            if (!Tag.TagName.IsNone()) { Found.Add(Tag); }
        }
    }
    return Found;
}
static TArray<FGameplayTag> DPTags;

static bool DPZip(FNPlayer& P, AActor* Line, bool bOn, bool bJumped)
{
    AFortPlayerPawnAthena* const Pawn = NPawn(P);
    UProperty* const Property = Pawn ? reinterpret_cast<UObject*>(Pawn)->GetClass()->FindPropertyByName(FName(L"ZiplineState", FNAME_Find)) : nullptr;
    if (!Property) { return false; }
    const uint8_t* const Now = Property->ContainerPtrToValuePtr<uint8_t>(Pawn);
    alignas(8) uint8_t State[0x28];
    FMemory::Memcpy(State, Now, sizeof(State));
    *reinterpret_cast<AActor**>(State) = bOn ? Line : *reinterpret_cast<AActor* const*>(Now);
    State[8] = bOn ? 1 : 0;
    State[9] = bJumped ? 1 : 0;
    *reinterpret_cast<int32_t*>(State + 0xC) += 1;
    return SM1Rpc(reinterpret_cast<UObject*>(Pawn), L"ServerSendZiplineState", [&](Reflection::FParams& Params) { return Params.CopyStruct(L"InZiplineState", State); });
}

static FWeakObjectPtr DPLines[3], DPGorger, DPChoppa;
static FVector DPGorgerAt;
static int32_t DPGone = -1;
static int32_t DPScore(FNPlayer& P) { AFortPlayerStateAthena* const State = SM1StateOf(NPc(P)); return State ? static_cast<int32_t>(State->KillScore) : -1; }

static bool DPTour(UWorld* World, int32_t S)
{
    AFortPlayerControllerAthena* const Me = NPc(NC);
    AActor* const Mine = NActor(NC);
    FNPlayer& F = NP[6];
    FNPlayer& G = NP[7];
    static float Before = 0.0f;
    static FVector DropAt;
    if (NC.Login.GoneAt >= 0) { if (S == 182 && NPc(NC)) { NDeath(L"C later", NC); reinterpret_cast<AActor*>(NPc(NC))->Destroy(); } return S < 192; }
    if (!Me || !Mine) { NLOG("FAIL C is gone at %d", S); return false; }
    switch (S)
    {
    case 0:
        NCensus(World);
        NPut(World, NB, NHome + FVector(300.0f, 0.0f, 0.0f)); NPut(World, NH, NHome + FVector(0.0f, 4500.0f, 0.0f)); NPut(World, F, NHome + FVector(-2500.0f, 0.0f, 0.0f)); NPut(World, G, NHome + FVector(-2500.0f, 800.0f, 0.0f));
        ProbeClear(Me);
        break;
    case 1: NLOG("==== fish"); NFind(World, NThing, L"FlopperSpawn_World", NHome); if (NOf(NThing)) { DropAt = LocationOf(NOf(NThing)); } NBeside(NC, NOf(NThing), 500.0f, 150.0f); ProbeTake(Me, NRod); NLootBefore(World); break;
    case 2: case 3: case 4: case 5: case 6: case 7:
    {
        if (!NOf(NThing) || NThing.Get()->IsPendingKill()) { NFind(World, NThing, L"FlopperSpawn_World", NHome); }
        UFunction* const Function = NThing.Get() ? NThing.Get()->FindFunction(FName(L"SpawnItem")) : nullptr;
        if (!Function) { NLOG("  no hole"); break; }
        if (UProperty* const Uses = NThing.Get()->GetClass()->FindPropertyByName(FName(L"Uses", FNAME_Find))) { *Uses->ContainerPtrToValuePtr<int32_t>(NThing.Get()) = 10; }
        Reflection::FParams Params(Function, true);
        for (UProperty* const Property : NPropertiesOf(Function))
        {
            const FString Name = Property->GetName();
            if (Property->GetClass()->HasAnyCastFlag(CASTCLASS_UObjectProperty) && (Name.Contains(L"Player") || Name.Contains(L"Target"))) { *reinterpret_cast<AActor**>(Params.GetAddress(*Name)) = Mine; }
            else if (Property->GetClass()->HasAnyCastFlag(CASTCLASS_UBoolProperty) && Name.Contains(L"Rod")) { Params.Set(*Name, true); }
        }
        NLOG("  a catch: %d", Params.Call(NThing.Get()) ? 1 : 0);
        break;
    }
    case 15: NLoot(World, L"the fishing", DropAt, 4000.0f); break;
    case 17:
    {
        NLOG("==== ziplines");
        UClass* const Class = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaZipline");
        int32_t All = 0, Tagged = 0;
        for (AActor* const Actor : Class ? UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), Class) : TArray<AActor*>())
        {
            ++All;
            const FString Tags = ProbeTags(Actor);
            if (!Tags.Contains(L"Athena.Quests.Zipline")) { continue; }
            const FVector L = LocationOf(Actor);
            NLOG("  %s at (%.0f, %.0f, %.0f):%s", *NameOf(reinterpret_cast<UObject*>(Actor)), L.X, L.Y, L.Z, *Tags);
            if (Tagged < 3) { DPLines[Tagged] = FWeakObjectPtr(reinterpret_cast<UObject*>(Actor)); }
            ++Tagged;
        }
        NCheck(Tagged > 0, L"the quest's ziplines are on the map", FString::Printf(L"%d of %d", Tagged, All));
        break;
    }
    case 18: case 24: { AActor* const Line = NOf(DPLines[S == 18 ? 0 : 1]); if (Line) { Mine->TeleportTo(LocationOf(Line) + FVector(0.0f, 0.0f, 200.0f), NC.Look); } NC.bDrive = false; break; }
    case 19: case 25: NCheck(DPZip(NC, NOf(DPLines[S == 19 ? 0 : 1]), true, false), L"the ride's state is taken"); NLine(L"on the line", NC); break;
    case 21: case 27: NLine(L"rides", NC); DPZip(NC, nullptr, false, S == 27); break;
    case 22: case 28: NLine(L"off the line", NC); NC.bDrive = true; break;
    case 31:
        NLOG("==== petrol pump"); NFind(World, NThing, L"GasPump_Valet", NHome); NBeside(NC, NOf(NThing), 130.0f);
        if (NOf(NThing)) { NOther = FWeakObjectPtr(reinterpret_cast<UObject*>(ProbeSpawn(World, NCarClass, NAway(LocationOf(NOf(NThing)), LocationOf(Mine), 330.0f)))); }
        if (AActor* const Car = NOf(NOther)) { FVector At = LocationOf(Car); At.Z = LocationOf(NOf(NThing)).Z + 20.0f; const bool bPut = Car->TeleportTo(At, FRotator(0.0f, 90.0f, 0.0f)); NLOG("  the car stands beside the pump: %d, (%.0f, %.0f, %.0f)", bPut ? 1 : 0, LocationOf(Car).X, LocationOf(Car).Y, LocationOf(Car).Z); }
        break;
    case 33: NUse(NC, NOf(NThing), 1); break;
    case 35: case 45:
        if (S == 45) { NLOG("==== gas can"); ProbeClear(Me); ProbeTake(Me, NCan); ProbeInventory(Me); }
        NLOG("  hand %s", *NHand(NC));
        if (NOf(NOther)) { SM1Rpc(NOther.Get(), L"SetFuel", [](Reflection::FParams& Params) { return Params.Set(L"NewFuel", 5.0f); }); Before = NAsk(NOf(NOther), L"GetFuel"); NLOG("  the car is %.0f away, fuel %.1f", (LocationOf(Mine) - LocationOf(NOf(NOther))).Size(), Before); NLOG("  C at (%.0f, %.0f, %.0f), the car at (%.0f, %.0f, %.0f)", LocationOf(Mine).X, LocationOf(Mine).Y, LocationOf(Mine).Z, LocationOf(NOf(NOther)).X, LocationOf(NOf(NOther)).Y, LocationOf(NOf(NOther)).Z); }
        break;
    case 36: case 37: case 38: case 39: case 40: case 47: case 48: case 49: case 50: case 51: DPShoot(NC, L"Petrol_Projectile", NOf(NOther)); if (NOf(NOther)) { NLOG("  fuel %.1f", NAsk(NOf(NOther), L"GetFuel")); } break;
    case 42: case 53: NCheck(NOf(NOther) && NAsk(NOf(NOther), L"GetFuel") > Before + 1.0f, S == 42 ? L"the pump's own fire fills the car" : L"the can's own fire fills the car", FString::Printf(L"%.1f to %.1f", Before, NOf(NOther) ? NAsk(NOf(NOther), L"GetFuel") : -1.0f)); break;
    case 55: NLOG("==== claws"); ProbeClear(Me); ProbeTake(Me, NClaws); NC.Look = FRotator(0.0f, 0.0f, 0.0f); NPut(World, NC, NHome); NPut(World, NB, NHome + FVector(170.0f, 0.0f, 0.0f)); break;
    case 57: DPTags = DPSwings(reinterpret_cast<AActor*>(static_cast<AFortWeapon*>(NPawn(NC)->CurrentWeapon))); NLine(L"with the claws", NC); break;
    case 59: case 61: case 63: case 65:
    {
        NB.bKeep = false; NFill(NB); NPut(World, NB, NHome + FVector(170.0f, 0.0f, 0.0f)); NLookAt(NC, LocationOf(NActor(NB)));
        static FGameplayTag Tag;
        const int32_t Index = (S - 59) / 2;
        Tag = DPTags.IsValidIndex(Index) ? DPTags[Index] : FGameplayTag();
        NLOG("  swing %d with %s: %d", Index, *Tag.TagName.ToString(), DPTry(NC, L"Claws_Mantis") ? 1 : 0);
        NLater(0.2f, []() { NLOG("  active%s, montage %s", *ProbeAbilities(NActor(NC)), *ProbeMontage(NActor(NC))); DPHit(NC, NActor(NB), &Tag); });
        break;
    }
    case 60: case 62: case 64: case 66: NCheck(NB.MinHealth < 199.0f, L"the claws' ground swing hurts", FString::Printf(L"B %.0f of 200 left", NB.MinHealth)); NLine(L"after the swing", NB); if (S == 66) { NB.bKeep = true; } break;
    case 68:
    {
        NLOG("==== Gorger"); ProbeClear(Me); ProbeTake(Me, NRifle);
        NPut(World, NC, NHome); NPawn(NC)->SetMaxHealth(20000.0f); NPawn(NC)->SetHealth(20000.0f); NC.bKeep = false;
        UClass* const Data = LoadObject<UClass>(nullptr, L"/LowTower/AISpawnerData/Hardy/BP_AISpawnerData_LowTower_Hardy.BP_AISpawnerData_LowTower_Hardy_C");
        UObject* const Scope = reinterpret_cast<UObject*>(World->GetGameState());
        UObject* const List = Data ? UFortAthenaAISpawnerData::CreateComponentListFromClass(Data, Scope) : nullptr;
        Reflection::FParams Get(FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortAIFunctionLibrary:GetAISpawner"), true);
        UObject* const Spawner = Get.Set(L"WorldContextObject", Scope) && Get.Call(FindObject<UObject>(nullptr, L"/Script/FortniteGame.Default__FortAIFunctionLibrary")) ? Get.Take<UObject*>(L"ReturnValue") : nullptr;
        FTransform Transform;
        Transform.Translation = NHome + FVector(2200.0f, 0.0f, 400.0f);
        Reflection::FParams Request(Spawner ? Spawner->FindFunction(FName(L"RequestSpawn")) : nullptr, true);
        NLOG("  asked for a Gorger: %d", Spawner && List && Request.Set(L"AISpawnerComponentList", List) && Request.CopyStruct(L"SpawnTransform", &Transform) && Request.Call(Spawner) ? 1 : 0);
        break;
    }
    case 122:
    {
        NLOG("==== Choppa"); NPut(World, NC, NHome); NC.bKeep = true;
        NFind(World, DPChoppa, L"HoagieVehicle", NHome); NBeside(G, NOf(DPChoppa), 260.0f); ProbeTake(Me, NRifle);
        break;
    }
    case 124: NUse(G, NOf(DPChoppa), 1); break;
    case 126: case 128: case 130: case 132:
        if (S == 126) { NCheck(NOf(DPChoppa) && NVehicle(NActor(G)) == NOf(DPChoppa), L"G drives the Choppa"); }
        if (NOf(DPChoppa) && !NVehicle(NActor(F)))
        {
            static const FVector Sides[4] = { FVector(1.0f, 0.0f, 0.0f), FVector(0.0f, -1.0f, 0.0f), FVector(0.0f, 1.0f, 0.0f), FVector(-1.0f, 0.0f, 0.0f) };
            AActor* const V = NOf(DPChoppa);
            const FVector Side = V->GetTransform().TransformPosition(Sides[(S - 126) / 2]) - LocationOf(V);
            bool bPut = false;
            for (float D : { 130.0f, 180.0f, 230.0f, 300.0f, 400.0f }) { if (!bPut) { bPut = NActor(F)->TeleportTo(LocationOf(V) + Side * D + FVector(0.0f, 0.0f, 60.0f), F.Look) != 0; } }
            NLookAt(F, LocationOf(V));
        }
        break;
    case 127: case 129: case 131: case 133: if (NOf(DPChoppa) && !NVehicle(NActor(F))) { NLookAt(F, LocationOf(NOf(DPChoppa))); NUse(F, NOf(DPChoppa), 1); } break;
    case 135:
        NCheck(NOf(DPChoppa) && NVehicle(NActor(F)) == NOf(DPChoppa), L"F is the Choppa's passenger");
        F.bKeep = G.bKeep = false; NHurt(F, 40.0f, 0.0f); NHurt(G, 40.0f, 0.0f);
        if (AActor* const V = NOf(DPChoppa)) { NLOG("  up: %d; C's eliminations %d", V->TeleportTo(LocationOf(V) + FVector(0.0f, 0.0f, 9000.0f), FRotator(0.0f, 0.0f, 0.0f)) ? 1 : 0, DPScore(NC)); }
        break;
    case 137:
        if (AActor* const V = NOf(DPChoppa))
        {
            const float Had = NAsk(V, L"GetHealth");
            int32_t Hits = 0;
            for (; Hits < 400 && NAsk(V, L"GetHealth") > 0.0f && ProbeHit(NPawn(NC), NPawn(NC)->CurrentWeapon, V); ++Hits) {}
            NLOG("  shot %d times: health %.0f to %.0f, critical health %.0f", Hits, Had, NAsk(V, L"GetHealth"), NNumber(V, L"ServerCriticalHealth"));
            NLine(L"as it turns critical", F); NLine(L"as it turns critical", G);
        }
        break;
    default:
        if (S >= 69 && S < 122)
        {
            AFortPlayerPawnAthena* const Self = NPawn(NC);
            AFortAIPawn* Gorger = reinterpret_cast<AFortAIPawn*>(DPGorger.Get());
            if (!Gorger && DPGone < 0)
            {
                for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), AFortAIPawn::StaticClass()))
                {
                    if (reinterpret_cast<UObject*>(Actor)->GetClass()->GetName().Contains(L"Hardy")) { DPGorger = FWeakObjectPtr(reinterpret_cast<UObject*>(Actor)); NLOG("PASS a Gorger came: %s, health %.0f", *NameOf(DPGorger.Get()), reinterpret_cast<AFortAIPawn*>(Actor)->GetHealth()); break; }
                }
                if (S == 95 && !DPGorger.Get()) { NLOG("FAIL no Gorger came"); }
                break;
            }
            if (Gorger && DPGone < 0) { DPGorgerAt = LocationOf(reinterpret_cast<AActor*>(Gorger)); }
            if (Gorger && DPGone < 0 && S % 4 == 0) { NLOG("  Gorger at (%.0f, %.0f, %.0f), %.0f from C, health %.0f, C %.0f", DPGorgerAt.X, DPGorgerAt.Y, DPGorgerAt.Z, (DPGorgerAt - LocationOf(Mine)).Size(), Gorger->GetHealth(), NHp(NC)); }
            if (DPGone > 0 && S == DPGone + 10) { NPawn(NC)->SetMaxHealth(100.0f); }
            if (Gorger && DPGone < 0 && S >= 90)
            {
                if (S == 90) { NLootBefore(World); }
                int32_t Hits = 0;
                // Its body takes no harm, its open weak points do.
                UClass* const Points = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortWeakPoint");
                for (AActor* const Point : Points ? UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), Points) : TArray<AActor*>())
                {
                    Reflection::FParams State(reinterpret_cast<UObject*>(Point)->FindFunction(FName(L"GetWeakPointState", FNAME_Find)), true);
                    if (State.Call(reinterpret_cast<UObject*>(Point)) && State.Take<uint8_t>(L"ReturnValue") == 2)
                    {
                        for (int32_t I = 0; I < 6 && !Gorger->bIsDying && ProbeHit(Self, Self->CurrentWeapon, Point); ++I) { ++Hits; }
                    }
                }
                NLOG("  %d hits, the Gorger's health %.0f, dying %d", Hits, Gorger->GetHealth(), Gorger->bIsDying ? 1 : 0);
                if (Gorger->bIsDying) { DPGone = S; NLOG("PASS the Gorger falls"); }
            }
            if (DPGone > 0 && (S == DPGone + 3 || S == DPGone + 6 || S == DPGone + 9)) { NLoot(World, L"the Gorger", DPGorgerAt, 4000.0f); }
            break;
        }
        if (S > 137)
        {
            AActor* const V = NOf(DPChoppa);
            if (V && !DPChoppa.Get()->IsPendingKill())
            {
                NLOG("  Choppa z %.0f, speed %.0f, state %.0f, health %.0f, critical %.0f; F %.0f and %.0f, G %.0f and %.0f", LocationOf(V).Z, NVelocity(V).Size(), NNumber(V, L"HoagieStateRep"), NAsk(V, L"GetHealth"), NNumber(V, L"ServerCriticalHealth"), NHp(F), NSh(F), NHp(G), NSh(G));
            }
            if (S == 139 || S == 145 || S == 160 || S == 172) { NLine(L"F", F); NLine(L"G", G); NDeath(L"F", F); NDeath(L"G", G); NLOG("  C's eliminations %d", DPScore(NC)); }
            if (S == 174)
            {
                // Out of the match, so that what it earned is saved.
                NC.bKeep = false; Me->GetPawn(); ProbeTake(NPc(NB), NRifle);
                NPawn(NC)->SetMaxHealth(100.0f); NPawn(NC)->SetHealth(100.0f);
                int32_t Hits = 0;
                for (; Hits < 80 && NHas(NC) && ProbeHit(NPawn(NB), NPawn(NB)->CurrentWeapon, NActor(NC)); ++Hits) {}
                NCheck(!NHas(NC), L"C is eliminated", FString::Printf(L"%d hits", Hits)); NDeath(L"C", NC); NC.Login.GoneAt = S;
            }
            if (S >= 180) { return false; }
        }
        break;
    }
    return true;
}

// Team Rumble, Knockout, Joy Ride without bots: who falls comes back, who scores, what the mode does.
// The outfits whose own emote changes their look: B wears one from its next life on.
struct FDPVariant { FName Channel; FName Active; uint8_t Pad[0x20]; UObject* Item; uint8_t Data[0x10]; };
static_assert(sizeof(FDPVariant) == 0x48, "McpVariantChannelInfo");
static TArray<FDPVariant>* DPVariants(FFortAthenaLoadout* Loadout)
{
    return Loadout ? reinterpret_cast<TArray<FDPVariant>*>(reinterpret_cast<uint8_t*>(Loadout) + 0x48) : nullptr;
}
static FString DPText(const TArray<FDPVariant>* Variants)
{
    FString Text;
    for (int32_t I = 0; Variants && I < Variants->Num(); ++I)
    {
        const FDPVariant& V = (*Variants)[I];
        FName Channel = V.Channel, Active = V.Active;
        Text = FString::Printf(L"%s [%s = %s of %s]", *Text, *Channel.ToString(), *Active.ToString(), *NameOf(V.Item));
    }
    return Variants && Variants->Num() ? Text : FString(L" none");
}
static UObject* DPMontage(AFortPlayerPawnAthena* Pawn)
{
    UFunction* const Function = Pawn ? reinterpret_cast<UObject*>(Pawn)->FindFunction(FName(L"GetCurrentMontage", FNAME_Find)) : nullptr;
    Reflection::FParams Params(Function, true);
    return Function && Params.Call(reinterpret_cast<UObject*>(Pawn)) ? Params.Take<UObject*>(L"ReturnValue") : nullptr;
}
static void DPLook(const wchar_t* When, FNPlayer& P)
{
    AFortPlayerControllerAthena* const PC = NPc(P);
    AFortPlayerPawnAthena* const Pawn = NPawn(P);
    UObject* const State = PC ? reinterpret_cast<UObject*>(SM1StateOf(PC)) : nullptr;
    UProperty* const Overrides = State ? State->GetClass()->FindPropertyByName(FName(L"ActiveVariantOverrides", FNAME_Find)) : nullptr;
    FFortAthenaLoadout* const Mine = PC ? PC->GetCosmeticLoadout() : nullptr;
    FFortAthenaLoadout* const Worn = Pawn ? Pawn->GetCosmeticLoadout() : nullptr;
    NLOG("LOOK %s %s: controller %s%s; pawn %s%s; state's overrides%s; mode %d, montage %s", P.Login.Tag, When, *NameOf(Mine ? reinterpret_cast<UObject*>(static_cast<UAthenaCharacterItemDefinition*>(Mine->Character)) : nullptr), *DPText(DPVariants(Mine)),
        *NameOf(Worn ? reinterpret_cast<UObject*>(static_cast<UAthenaCharacterItemDefinition*>(Worn->Character)) : nullptr), *DPText(DPVariants(Worn)), *DPText(Overrides ? Overrides->ContainerPtrToValuePtr<TArray<FDPVariant>>(State) : nullptr),
        NMode(NActor(P)), *NameOf(DPMontage(Pawn)));
}
static void DPEmote(FNPlayer& P)
{
    const wchar_t* const Name = &P == &NB ? L"EID_HightowerHoneydew" : &P == &NA ? L"EID_HightowerTapas" : L"EID_HightowerTomato";
    UObject* const Emote = LoadObject<UObject>(nullptr, *FString::Printf(L"/Game/Athena/Items/Cosmetics/Dances/%s.%s", Name, Name));
    NLOG("  %s plays %s (%s)", P.Login.Tag, Name, *NameOf(Emote));
    SM1Rpc(reinterpret_cast<UObject*>(NPc(P)), L"ServerPlayEmoteItem", [&](Reflection::FParams& Params) { return Params.Set(L"EmoteAsset", Emote); });
}

static bool DPFlow(UWorld* World, int32_t S, int32_t T)
{
    AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    static int32_t FellAt = -1, Falls = 0;
    static bool bBack = true;
    static FWeakObjectPtr Taxi, Plain;
    static float Had[2] = { 0.0f, 0.0f };
    const bool bTaxis = wcsstr(GetCommandLineW(), L"-DPTaxi") != nullptr;
    if (S == 0)
    {
        for (FNPlayer& P : NP) { if (NPawn(P)) { P.bKeep = false; NLine(L"begins", P); ProbeInventory(NPc(P)); } }
    }
    // A client says it is ready for the respawn it is told of.
    for (FNPlayer& P : NP)
    {
        AFortPlayerStateAthena* const State = P.Login.GoneAt < 0 ? SM1StateOf(NPc(P)) : nullptr;
        if (State && AFortPlayerStateAthena::HasRespawnData() && State->RespawnData.bRespawnDataAvailable && !State->RespawnData.bClientIsReady)
        {
            NLOG("  %s's client is ready to respawn", P.Login.Tag);
            SM1Rpc(reinterpret_cast<UObject*>(NPc(P)), L"ServerClientIsReadyToRespawn", [](Reflection::FParams&) { return true; });
        }
    }
    if (S % 10 == 5)
    {
        FString Text;
        for (FNPlayer& P : NP) { if (AFortPlayerStateAthena* const State = SM1StateOf(NPc(P))) { Text = FString::Printf(L"%s %s team %d, eliminations %d, team's %.0f, place %d, alive %d;", *Text, P.Login.Tag, static_cast<int32_t>(static_cast<uint8_t>(State->TeamIndex)), static_cast<int32_t>(State->KillScore), NNumber(reinterpret_cast<AActor*>(State), L"TeamKillScore"), static_cast<int32_t>(State->Place), NHas(P) ? 1 : 0); } }
        NLOG("  scores:%s teams left %d, circle %d, winning team %.0f", *Text, static_cast<int32_t>(GameState->TeamsLeft), static_cast<int32_t>(GameState->SafeZonePhase), NNumber(reinterpret_cast<AActor*>(GameState), L"WinningTeam"));
    }
    if (bTaxis && S == 6)
    {
        UClass* const Component = FindObject<UClass>(nullptr, L"/Script/NitrogenRuntime.NitrogenVehicleComponent");
        for (TObjectIterator<UObject> It; Component && It && !Taxi.Get(); ++It)
        {
            UObject* const Owner = It->IsA(Component) ? It->GetOuter() : nullptr;
            if (Owner && !NameOf(Owner).Contains(L"Default__") && reinterpret_cast<AActor*>(Owner)->GetWorld() == World) { Taxi = FWeakObjectPtr(Owner); }
        }
        AActor* const DPCar = NNearest(World, L"Valet_BasicCar_Vehicle", LocationOf(NOf(Taxi) ? NOf(Taxi) : NActor(NC)));
        if (NOf(Taxi) && DPCar)
        {
            FTransform Where; Where.Translation = LocationOf(NOf(Taxi)) + FVector(0.0f, 1500.0f, 200.0f);
            FActorSpawnParameters Info; Info.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
            Plain = FWeakObjectPtr(reinterpret_cast<UObject*>(World->SpawnActor(reinterpret_cast<UObject*>(DPCar)->GetClass(), &Where, Info)));
        }
        NCheck(NOf(Taxi) && NOf(Plain), L"a taxi, and one the mode did not make", FString::Printf(L"%s, %s, C in %s", *NameOf(Taxi.Get()), *NameOf(Plain.Get()), *NameOf(reinterpret_cast<UObject*>(NVehicle(NActor(NC))))));
        if (NVehicle(NActor(NC))) { SM1Rpc(reinterpret_cast<UObject*>(NPc(NC)), L"ServerAttemptExitVehicle", [](Reflection::FParams&) { return true; }); }
    }
    if (bTaxis && S >= 10 && S < 40 && NPawn(NC))
    {
        const int32_t Which = S < 25 ? 0 : 1;
        AActor* const V = NOf(Which == 0 ? Taxi : Plain);
        const int32_t At = (S - 10) % 15;
        if (V && At == 0) { NC.bKeep = true; ProbeTake(NPc(NC), NRocket); Had[Which] = NAsk(V, L"GetHealth"); NLOG("  %s: health %.0f, tags%s", Which == 0 ? L"the taxi" : L"the plain one", Had[Which], *ProbeTags(V)); }
        if (V && At == 5) { NBeside(NC, V, 500.0f, 1200.0f); DPShoot(NC, L"Ranged", V); }
        if (V && At == 14) { NLOG("  %s: health %.0f to %.0f", Which == 0 ? L"the taxi" : L"the plain one", Had[Which], NAsk(V, L"GetHealth")); Had[Which] -= NAsk(V, L"GetHealth"); }
        if (S == 39) { NCheck(Had[0] > Had[1] * 1.5f && Had[1] > 0.0f, L"a rocket does a taxi more harm", FString::Printf(L"%.0f against %.0f", Had[0], Had[1])); NC.bKeep = false; }
    }
    const int32_t First = bTaxis ? 42 : 12;
    // She-Hulk (B), Thor (A) and Iron Man (H), each worn by the account: an emote, the first two again; B's life after it.
    static int32_t StoodAt = -1;
    const bool bEmotes = wcsstr(GetCommandLineW(), L"-DPEmote") != nullptr;
    const int32_t Most = bEmotes ? 1 : 3;
    if (bEmotes)
    {
        FNPlayer* const Three[] = { &NA, &NB, &NH };
        for (FNPlayer* const P : Three)
        {
            if (!NHas(*P)) { continue; }
            if (S == 1 && NVehicle(NActor(*P))) { SM1Rpc(reinterpret_cast<UObject*>(NPc(*P)), L"ServerAttemptExitVehicle", [](Reflection::FParams&) { return true; }); }
            if (S == 7 || S == 18 || S == 30) { DPLook(S == 7 ? L"before" : S == 18 ? L"after one" : L"after two", *P); }
            if (S == 7 || (S == 19 && P != &NB)) { DPEmote(*P); }
            if (S == 8 || S == 10) { DPLook(L"during", *P); }
        }
        if (Falls == 1 && bBack && NHas(NB))
        {
            if (StoodAt < 0) { StoodAt = S; DPLook(L"just back", NB); }
            if (S == StoodAt + 1 && NVehicle(NActor(NB))) { SM1Rpc(reinterpret_cast<UObject*>(NPc(NB)), L"ServerAttemptExitVehicle", [](Reflection::FParams&) { return true; }); }
            if (StoodAt >= 0 && S == StoodAt + 5) { DPLook(L"in the next life", NB); DPEmote(NB); }
            if (StoodAt >= 0 && S == StoodAt + 8) { DPLook(L"during", NB); }
            if (StoodAt >= 0 && S == StoodAt + 16) { DPLook(L"after the next life's", NB); }
        }
    }
    if (S >= First && Falls < Most && bBack && NHas(NB) && NHas(NC) && (FellAt < 0 || S >= FellAt + 25))
    {
        ProbeTake(NPc(NC), NRifle);
        NLOG("==== B falls, %d", Falls + 1);
        int32_t Hits = 0;
        for (; Hits < 80 && NHas(NB) && ProbeHit(NPawn(NC), NPawn(NC)->CurrentWeapon, NActor(NB)); ++Hits) {}
        NLOG("  %d hits, B dying %d, health %.0f, C's eliminations %d", Hits, NHas(NB) ? 0 : 1, NHp(NB), DPScore(NC));
        if (!NHas(NB)) { bBack = false; ++Falls; FellAt = S; NDeath(L"at the death", NB); }
    }
    if (FellAt >= 0 && !bBack)
    {
        if (S == FellAt + 2 || S == FellAt + 8) { NDeath(L"after the death", NB); }
        if (NHas(NB) && S > FellAt + 1)
        {
            bBack = true;
            NLOG("PASS B is back %d s later", S - FellAt); NLine(L"back", NB); ProbeInventory(NPc(NB));
            SM1Rpc(reinterpret_cast<UObject*>(NPc(NB)), L"ServerAcknowledgePossession", [&](Reflection::FParams& Params) { return Params.Set(L"P", reinterpret_cast<APawn*>(NPawn(NB))); });
            SM1Rpc(reinterpret_cast<UObject*>(NPc(NB)), L"ServerClientPawnLoaded", [](Reflection::FParams& Params) { return Params.Set(L"bIsPawnLoaded", true); });
        }
        else if (S == FellAt + 60) { NLOG("FAIL B did not come back in 60 s"); Falls = Most; bBack = true; }
    }
    if (bBack && FellAt >= 0 && (S == FellAt + 14 || S == FellAt + 20)) { NLine(L"B since", NB); }
    (void)T;
    return S < (bEmotes ? (StoodAt >= 0 ? StoodAt + 18 : 130) : 260);
}

// A match of Epic's bots only: what they do, then everyone but one falls; the second match on the same server for a while.
void DPWolverine(UWorld* World, int32_t T);
static void DPBots(UWorld* World, bool bOnlyLook = false)
{
    static FWeakObjectPtr Seen;
    static int32_t Match = 0, T = 0, AirAt = -1, FinishAt = -1, EndAt = -1;
    static TMap<FString, FVector> Last;
    static bool bDone = false;
    if (Seen.Get() != reinterpret_cast<UObject*>(World)) { Seen = FWeakObjectPtr(reinterpret_cast<UObject*>(World)); ++Match; T = 0; AirAt = FinishAt = EndAt = -1; Last.Empty(); NLOG("match %d begins", Match); }
    AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    if (!GameState || bDone) { return; }
    ++T;
    const int32_t Phase = static_cast<uint8_t>(GameState->GamePhase);
    AirAt = AirAt < 0 && Phase >= static_cast<uint8_t>(EAthenaGamePhase::GetAircraft()) ? T : AirAt;
    if (Match == 1 && !bOnlyLook) { DPWolverine(World, T); }
    TArray<AFortPlayerPawnAthena*> Bots;
    TMap<FString, int32_t> Others;
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), AFortPawn::StaticClass()))
    {
        AFortPlayerPawnAthena* const P = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(Actor));
        const FString Name = reinterpret_cast<UObject*>(Actor)->GetClass()->GetName();
        if (!P || Name.Contains(L"Gasket")) { if (!reinterpret_cast<AFortPawn*>(Actor)->bIsDying) { ++Others.FindOrAdd(Name); } }
        else if (!P->bIsDying) { Bots.Add(P); }
    }
    if (T % 20 == 0)
    {
        TMap<int32_t, AActor*> Mates;
        int32_t Pairs = 0, Near = 0;
        double Apart = 0.0;
        for (AFortPlayerPawnAthena* const P : Bots)
        {
            AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<APawn*>(P)->PlayerState)));
            if (!State) { continue; }
            const int32_t Team = static_cast<int32_t>(static_cast<uint8_t>(State->TeamIndex));
            if (AActor** const Other = Mates.Find(Team)) { const float Away = Dist2D(LocationOf(*Other), LocationOf(reinterpret_cast<AActor*>(P))); ++Pairs; Near += Away < 10000.0f ? 1 : 0; Apart += Away; }
            else { Mates.Add(Team, reinterpret_cast<AActor*>(P)); }
        }
        if (Pairs > 0) { NLOG("MATES match %d, %d s: %d teams with mates alive, %d of them within 100 m, %.0f m apart on average", Match, T, Pairs, Near, Apart / Pairs / 100.0); }
        AFortSafeZoneIndicator* const Zone = static_cast<AFortSafeZoneIndicator*>(GameState->SafeZoneIndicator);
        const FVector Z = Zone ? Zone->GetSafeZoneCenter() : FVector(0.0f, 0.0f, 0.0f);
        const float Radius = Zone ? static_cast<float>(Zone->Radius) : 0.0f;
        int32_t InAir = 0, Armed = 0, In = 0, Still = 0, Low = 0, Down = 0, Shielded = 0;
        FString Text;
        for (int32_t I = 0; I < Bots.Num(); ++I)
        {
            AFortPlayerPawnAthena* const P = Bots[I];
            AActor* const Actor = reinterpret_cast<AActor*>(P);
            const FVector L = LocationOf(Actor);
            const FString Name = NameOf(reinterpret_cast<UObject*>(P));
            const FString Hand = NameOf(reinterpret_cast<UObject*>(static_cast<AFortWeapon*>(P->CurrentWeapon)));
            const bool bFlies = NMode(Actor) != 1;
            const FVector* const Old = Last.Find(Name);
            InAir += bFlies ? 1 : 0; Armed += Hand != L"none" && !Hand.Contains(L"Melee") && !Hand.Contains(L"Harvest") && !Hand.Contains(L"Pickaxe") ? 1 : 0;
            In += Radius > 0.0f && FVector(L.X - Z.X, L.Y - Z.Y, 0.0f).Size() < Radius ? 1 : 0;
            Still += Old && !bFlies && (*Old - L).Size() < 100.0f ? 1 : 0;
            Low += L.Z < -8000.0f ? 1 : 0; Down += P->bIsDBNO ? 1 : 0; Shielded += P->GetShield() > 0.0f ? 1 : 0;
            if (I % 12 == 0 && T % 60 == 0) { Text = FString::Printf(L"%s [%s (%.0f, %.0f, %.0f) %.0f+%.0f %s, went %.0f]", *Text, *Name, L.X, L.Y, L.Z, P->GetHealth(), P->GetShield(), *Hand, Old ? (*Old - L).Size() : -1.0f); }
            Last.Add(Name, L);
        }
        FString Rest;
        for (const auto& Pair : Others) { Rest = FString::Printf(L"%s %s %d;", *Rest, *Pair.Key, Pair.Value); }
        NLOG("BOTS match %d, %d s, phase %d, circle %d radius %.0f, left %d (bots %d), teams %d: %d pawns, %d in the air, %d hold a weapon, %d with shield, %d in the circle, %d stood still, %d down, %d below the map; others:%s", Match, T, Phase, static_cast<int32_t>(GameState->SafeZonePhase), Radius,
            static_cast<int32_t>(GameState->PlayersLeft), static_cast<int32_t>(GameState->PlayerBotsLeft), static_cast<int32_t>(GameState->TeamsLeft), Bots.Num(), InAir, Armed, Shielded, In, Still, Down, Low, *Rest);
        if (!Text.IsEmpty()) { NLOG("BOTS%s", *Text); }
    }
    if (bOnlyLook) { return; }
    if (EndAt < 0 && Phase >= static_cast<uint8_t>(EAthenaGamePhase::GetEndGame()))
    {
        EndAt = T;
        NLOG("%s match %d ends at %d s, %s; %d pawns left, winning team %.0f", FinishAt >= 0 || Bots.Num() <= 4 ? L"PASS" : L"FAIL", Match, T, FinishAt >= 0 ? L"by the script" : L"by itself", Bots.Num(), NNumber(reinterpret_cast<AActor*>(GameState), L"WinningTeam"));
        for (AFortPlayerPawnAthena* const P : Bots) { AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<APawn*>(P)->PlayerState))); NLOG("  winner %s: place %d, eliminations %d", *NameOf(reinterpret_cast<UObject*>(P)), State ? static_cast<int32_t>(State->Place) : -1, State ? static_cast<int32_t>(State->KillScore) : -1); }
    }
    // -DPNatural: nobody is killed by the script; the match ends as the mode does, or the look is over after 13 min.
    if (wcsstr(GetCommandLineW(), L"-DPNatural"))
    {
        if (T % 60 == 0)
        {
            FString Teams; TMap<int32_t, int32_t> Seen;
            for (AFortPlayerPawnAthena* const P : Bots)
            {
                AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<APawn*>(P)->PlayerState)));
                const int32_t Team = State ? static_cast<int32_t>(static_cast<uint8_t>(State->TeamIndex)) : -1;
                if (int32_t* const Count = Seen.Find(Team)) { ++*Count; continue; }
                Seen.Add(Team, 1);
                Teams = FString::Printf(L"%s team %d score %.0f;", *Teams, Team, State ? NNumber(reinterpret_cast<AActor*>(State), L"TeamKillScore") : -1.0f);
            }
            NLOG("NATURAL %d s:%s winning score %.0f", T, Teams.Len() < 200 ? *Teams : L" many teams", NNumber(reinterpret_cast<AActor*>(GameState), L"WinningScore"));
        }
        if ((EndAt >= 0 && T == EndAt + 20) || (AirAt >= 0 && T == AirAt + 780)) { bDone = true; NLOG("ALL DONE"); }
        return;
    }
    if (Match == 1 && EndAt < 0 && AirAt >= 0 && T >= AirAt + 560)
    {
        if (FinishAt < 0) { FinishAt = T; NLOG("finish: everyone but one falls, %d pawns", Bots.Num()); }
        if ((T - FinishAt) % 5 == 0)
        {
            for (int32_t I = 1; I < Bots.Num(); ++I) { Bots[I]->ForceKillWithReason(FGameplayTag{ FName(L"Gameplay.Damage.Physical") }, nullptr, nullptr); }
        }
    }
    if (Match >= 2 && AirAt >= 0 && T == AirAt + 160) { bDone = true; NLOG("%s the second match plays: %d pawns", Bots.Num() > 10 ? L"PASS" : L"FAIL", Bots.Num()); NLOG("ALL DONE"); }
}

// -DPWin: normal solo Battle Royale with Epic's bots. C's match goes on for a while, then all fall but one bot, which C shoots.
static FWeakObjectPtr DPLastBot;
static bool DPLast(AFortPlayerPawnAthena* Pawn)
{
    if (!DPLastBot.Get() && NameOf(reinterpret_cast<UObject*>(Pawn)).Contains(L"Phoebe")) { DPLastBot = FWeakObjectPtr(reinterpret_cast<UObject*>(Pawn)); NLOG("  the last bot is %s", *NameOf(DPLastBot.Get())); }
    return DPLastBot.Get() == reinterpret_cast<UObject*>(Pawn);
}
static void DPKillLast(UWorld* World)
{
    AFortPlayerPawnAthena* const Last = reinterpret_cast<AFortPlayerPawnAthena*>(DPLastBot.Get());
    AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    if (!Last || Last->bIsDying || !NPawn(NC)) { return; }
    NLOG("  before the last shot: PlayersLeft %d, PlayerBotsLeft %d, TeamsLeft %d", static_cast<int32_t>(GameState->PlayersLeft), static_cast<int32_t>(GameState->PlayerBotsLeft), static_cast<int32_t>(GameState->TeamsLeft));
    ProbeTake(NPc(NC), NRifle);
    int32_t Hits = 0;
    for (; Hits < 40 && !Last->bIsDying && ProbeHit(NPawn(NC), NPawn(NC)->CurrentWeapon, reinterpret_cast<AActor*>(Last)); ++Hits) {}
    NLOG("  C hit the last bot %d times, dying %d, C's eliminations %d, phase %d", Hits, Last->bIsDying ? 1 : 0, DPScore(NC), static_cast<int32_t>(static_cast<uint8_t>(GameState->GamePhase)));
}
static void DPEnd(UWorld* World)
{
    AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    NLOG("  the end: winning team %.0f, C's team %d, eliminations %d", NNumber(reinterpret_cast<AActor*>(GameState), L"WinningTeam"),
        SM1StateOf(NPc(NC)) ? static_cast<int32_t>(static_cast<uint8_t>(SM1StateOf(NPc(NC))->TeamIndex)) : -1, DPScore(NC));
}
// -DPStorm, with -DPWin: nobody shoots. Once circle 1 is small enough all fall but five bots, which are put outside it.
static bool DPStorm() { return wcsstr(GetCommandLineW(), L"-DPStorm") != nullptr; }
static bool DPDuo() { AFortPlayerStateAthena* const C = SM1StateOf(NPc(NC)); AFortPlayerStateAthena* const H = SM1StateOf(NPc(NH)); return C && H && static_cast<uint8_t>(C->TeamIndex) == static_cast<uint8_t>(H->TeamIndex); }
// B knocks H, C revives H, B eliminates H while C lives, C eliminates B.
static void DPDuoSteps(UWorld* World, int32_t Since)
{
    AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    const auto Left = [&]() { return FString::Printf(L"PlayersLeft %d, PlayerBotsLeft %d, TeamsLeft %d, phase %d", static_cast<int32_t>(GameState->PlayersLeft), static_cast<int32_t>(GameState->PlayerBotsLeft), static_cast<int32_t>(GameState->TeamsLeft), static_cast<int32_t>(static_cast<uint8_t>(GameState->GamePhase))); };
    NH.bKeep = NB.bKeep = false;
    if (Since == 2) { NCheck(NHas(NH) && NHas(NB), L"H and B are there for the knock", Left()); NBeside(NH, NActor(NC), 300.0f); }
    if (Since == 4 && NHas(NH)) { NBeside(NB, NActor(NH), 500.0f); }
    if ((Since == 6 || (Since >= 22 && Since <= 25)) && NHas(NH) && NHas(NB))
    {
        ProbeTake(NPc(NB), NRifle);
        int32_t Hits = 0;
        for (; Hits < (Since >= 23 ? 10 : 60) && NHas(NH) && !((Since == 6 || Since == 22) && NPawn(NH)->bIsDBNO) && ProbeHit(NPawn(NB), NPawn(NB)->CurrentWeapon, NActor(NH)); ++Hits) {}
        NLOG("  B hit H %d times", Hits);
        if (Since == 6) { NCheck(NHas(NH) && NPawn(NH)->bIsDBNO, L"Duos: H is knocked, not out", Left()); }
        NLine(L"after B's hits", NH);
    }
    if (Since == 12 && NHas(NH))
    {
        NLOG("  C revives H: %d", SM1Rpc(reinterpret_cast<UObject*>(NPawn(NH)), L"ServerReviveFromDBNO", [](Reflection::FParams& Params) { return Params.Set(L"EventInstigator", reinterpret_cast<AController*>(NPc(NC))); }) ? 1 : 0);
    }
    if (Since == 14) { NCheck(NHas(NH) && !NPawn(NH)->bIsDBNO, L"Duos: H is up again", FString::Printf(L"health %.0f, %s", NPawn(NH) ? NPawn(NH)->GetHealth() : -1.0f, *Left())); }
    if (Since == 26)
    {
        NCheck(!NHas(NH) && static_cast<uint8_t>(GameState->GamePhase) < static_cast<uint8_t>(EAthenaGamePhase::GetEndGame()), L"Duos: H is out, C's team plays on", Left());
        NDeath(L"out while C lives", NH);
    }
    if (Since == 30 && NHas(NB))
    {
        ProbeTake(NPc(NC), NRifle);
        int32_t Hits = 0;
        for (; Hits < 80 && NHas(NB) && ProbeHit(NPawn(NC), NPawn(NC)->CurrentWeapon, NActor(NB)); ++Hits) {}
        if (NHas(NB)) { NPawn(NB)->ForceKillWithReason(FGameplayTag{ FName(L"Gameplay.Damage.Physical") }, nullptr, nullptr); }
        NLOG("  C hit B %d times; %s", Hits, *Left());
    }
}
static AFortSafeZoneIndicator* DPZone(UWorld* World)
{
    AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    return GameState ? static_cast<AFortSafeZoneIndicator*>(GameState->SafeZoneIndicator) : nullptr;
}
static void DPIntoStorm(UWorld* World, int32_t Since)
{
    static FWeakObjectPtr Left[5];
    AFortSafeZoneIndicator* const Zone = DPZone(World);
    if (!Zone || !NPawn(NC)) { return; }
    const FVector Center = Zone->GetSafeZoneCenter();
    const auto Out = [&](AActor* const Actor, int32_t Which)
    {
        for (int32_t Turn = 0; Turn < 72; ++Turn)
        {
            const float Angle = Turn * 0.35f + Which * 1.2f;
            FVector At;
            if (NGround(World, FVector(Center.X, Center.Y, 3000.0f) + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0f) * (Zone->Radius + 12000.0f), At) && Actor->TeleportTo(At + FVector(0.0f, 0.0f, 150.0f), FRotator(0.0f, 0.0f, 0.0f))) { return true; }
        }
        return false;
    };
    if (Since == 0)
    {
        int32_t Kept = 0;
        FVector Ground;
        for (int32_t Turn = 0; Turn < 36 && !NGround(World, FVector(Center.X, Center.Y, 3000.0f) + FVector(FMath::Cos(Turn * 0.7f), FMath::Sin(Turn * 0.7f), 0.0f) * (Turn * 1000.0f), Ground); ++Turn) {}
        NActor(NC)->TeleportTo(Ground + FVector(0.0f, 0.0f, 150.0f), NC.Look);
        for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), AFortPlayerPawnAthena::StaticClass()))
        {
            AFortPlayerPawnAthena* const Pawn = reinterpret_cast<AFortPlayerPawnAthena*>(Actor);
            if (Pawn == NPawn(NC) || Pawn->bIsDying || (DPDuo() && (Pawn == NPawn(NH) || Pawn == NPawn(NB)))) { continue; }
            if (Kept < 5 && NameOf(reinterpret_cast<UObject*>(Pawn)).Contains(L"Phoebe"))
            {
                const bool bPut = Out(Actor, Kept);
                NLOG("  %s %s, %.0f outside, health %.0f", *NameOf(reinterpret_cast<UObject*>(Pawn)), bPut ? L"is put into the storm" : L"found no place", Dist2D(LocationOf(Actor), Center) - Zone->Radius, Pawn->GetHealth());
                Left[Kept++] = FWeakObjectPtr(reinterpret_cast<UObject*>(Pawn));
            }
            else { Pawn->ForceKillWithReason(FGameplayTag{ FName(L"Gameplay.Damage.Physical") }, nullptr, nullptr); }
        }
    }
    if (DPDuo()) { DPDuoSteps(World, Since); }
    // Bots walk back in and heal: they are put out again. Health is only cut from 60 s on: before that the lines show what the storm takes first.
    if (Since > 0 && Since % 6 == 0) { for (int32_t I = 0; I < 5; ++I) { AFortPlayerPawnAthena* const Pawn = reinterpret_cast<AFortPlayerPawnAthena*>(Left[I].Get()); if (Pawn && !Pawn->bIsDying) { Out(reinterpret_cast<AActor*>(Pawn), I); if (Since >= 60 && Pawn->GetHealth() > 40.0f) { Pawn->SetHealth(40.0f); } } } }
    if (Since % 10 == 0 || Since < 12)
    {
        AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
        FString Text;
        for (FWeakObjectPtr& Bot : Left) { AFortPlayerPawnAthena* const Pawn = reinterpret_cast<AFortPlayerPawnAthena*>(Bot.Get()); if (Pawn && !Pawn->bIsDying) { Text = FString::Printf(L"%s [%.0f+%.0f, %.0f outside, tag inside %d]", *Text, Pawn->GetHealth(), Pawn->GetShield(), Dist2D(LocationOf(reinterpret_cast<AActor*>(Pawn)), Center) - Zone->Radius, ProbeTags(reinterpret_cast<AActor*>(Pawn)).Contains(L"InsideSafeZone") ? 1 : 0); } }
        NLOG("  storm finish %d s: PlayersLeft %d, PlayerBotsLeft %d, circle %d radius %.0f:%s", Since, static_cast<int32_t>(GameState->PlayersLeft), static_cast<int32_t>(GameState->PlayerBotsLeft), static_cast<int32_t>(GameState->SafeZonePhase), Zone->Radius, *Text);
    }
}

// TEST ONLY (1440bots): -DPLong, with -DPWin -DPStorm: Epic's bots play on their own until -DPEndBy=<unix time> or 14 min of play; the
// run writes down where they land, what they hold, ride and drink, who stands still and how much of every place is walkable.
#include "Athena/FortPoiVolume.h"
#include <ctime>
static bool DPLong() { static const bool bLong = wcsstr(GetCommandLineW(), L"-DPLong") != nullptr; return bLong; }
static bool DPLateNow() { static const wchar_t* const By = wcsstr(GetCommandLineW(), L"-DPEndBy="); static const int64_t End = By ? _wtoi64(By + 9) : 0; return End > 0 && static_cast<int64_t>(time(nullptr)) >= End; }
struct FDPBot { FVector Still; int32_t StillSince = 0; bool bFlew = false; bool bLanded = false; bool bStuck = false; float Health = 100.0f; float Shield = 0.0f; FString Car; FString Hand; FVector CarAt; };
static TMap<FString, FDPBot> DPBotsSeen;
static FString DPPlace(AActor* Pawn)
{
    const FString Tags = ProbeTags(Pawn);
    const wchar_t* At = wcsstr(*Tags, L"Athena.Location.");
    FString Text;
    while (At)
    {
        const wchar_t* const End = wcsstr(At, L" ");
        const FString One = End ? FString(At).Left(static_cast<int32_t>(End - At)) : FString(At);
        if (One.Contains(L"POI") || One.Contains(L"Unnamed") || One.Contains(L"Landmark")) { Text = Text.IsEmpty() ? One : Text + L"+" + One; }
        At = wcsstr(At + 5, L"Athena.Location.");
    }
    return Text.IsEmpty() ? FString(L"open country") : Text;
}
static bool DPOnMesh(UWorld* World, const FVector& At) { FVector Out; return UAthenaNavSystem::ProjectPointToNavigation(World, At, Out); }
static FString DPList(const TMap<FString, int32_t>& Counts)
{
    FString Text;
    for (const auto& Pair : Counts) { Text = FString::Printf(L"%s %s %d;", *Text, *Pair.Key, Pair.Value); }
    return Text;
}
static FString DPKind(const FString& Name) { const wchar_t* const End = wcsstr(*Name, L"_C_2"); return End ? Name.Left(static_cast<int32_t>(End - *Name)) : Name; }
// Two volumes a second: 7 by 7 points of the ground in the place's box, how many lie on the navmesh.
static void DPSurvey(UWorld* World)
{
    static FWeakObjectPtr Seen;
    static TArray<FWeakObjectPtr> Volumes;
    static int32_t Next = 0;
    if (Seen.Get() != reinterpret_cast<UObject*>(World))
    {
        Seen = FWeakObjectPtr(reinterpret_cast<UObject*>(World)); Volumes.Empty(); Next = 0;
        for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), AFortPoiVolume::StaticClass())) { Volumes.Add(FWeakObjectPtr(reinterpret_cast<UObject*>(Actor))); }
        NLOG("PLACES: %d volumes to walk", Volumes.Num());
    }
    for (int32_t Turn = 0; Turn < 2 && Next < Volumes.Num(); ++Turn, ++Next)
    {
        AFortPoiVolume* const Volume = reinterpret_cast<AFortPoiVolume*>(Volumes[Next].Get());
        if (!Volume) { continue; }
        const FBox Box = Volume->GetShapeBox();
        if (!Box.IsValid) { NLOG("PLACE %s: no shape", *Volume->DescribeLocationTags()); continue; }
        int32_t Ground = 0, Mesh = 0;
        for (int32_t I = 0; I < 49; ++I)
        {
            const FVector Over(Box.Min.X + (Box.Max.X - Box.Min.X) * (I % 7 + 0.5f) / 7.0f, Box.Min.Y + (Box.Max.Y - Box.Min.Y) * (I / 7 + 0.5f) / 7.0f, 3000.0f);
            FVector At;
            if (NGround(World, Over, At)) { ++Ground; Mesh += DPOnMesh(World, At) ? 1 : 0; }
        }
        const FVector Mid((Box.Min.X + Box.Max.X) * 0.5f, (Box.Min.Y + Box.Max.Y) * 0.5f, 0.0f);
        NLOG("PLACE %s at (%.0f, %.0f), %.0f by %.0f: %d of %d ground points on the navmesh", *Volume->DescribeLocationTags(), Mid.X, Mid.Y, Box.Max.X - Box.Min.X, Box.Max.Y - Box.Min.Y, Mesh, Ground);
        if (Next + 1 == Volumes.Num()) { NLOG("PLACES: all walked"); }
    }
}
static void DPClassCount(UWorld* World)
{
    static TArray<FString> Parts;
    static bool bRead = false;
    if (!bRead)
    {
        bRead = true;
        const wchar_t* At = wcsstr(GetCommandLineW(), L"-DPClasses=");
        FString Text = At ? FString(At + 11) : FString();
        if (const wchar_t* const End = wcsstr(*Text, L" ")) { Text = Text.Left(static_cast<int32_t>(End - *Text)); }
        while (!Text.IsEmpty())
        {
            const wchar_t* const Comma = wcsstr(*Text, L",");
            Parts.Add(Comma ? Text.Left(static_cast<int32_t>(Comma - *Text)) : Text);
            Text = Comma ? FString(Comma + 1) : FString();
        }
    }
    if (Parts.Num() == 0) { return; }
    TMap<FString, int32_t> Counts; TMap<FString, FVector> First;
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), AActor::StaticClass()))
    {
        const FString Name = reinterpret_cast<UObject*>(Actor)->GetClass()->GetName();
        for (const FString& Part : Parts) { if (Name.Contains(*Part)) { if (++Counts.FindOrAdd(Name) == 1) { First.Add(Name, LocationOf(Actor)); } break; } }
    }
    for (const auto& Pair : Counts) { const FVector* const At = First.Find(Pair.Key); NLOG("CLASS %s: %d, one at (%.0f, %.0f, %.0f)", *Pair.Key, Pair.Value, At->X, At->Y, At->Z); }
    NLOG("CLASS: %d kinds of %d words", Counts.Num(), Parts.Num());
}
static void DPWatch(UWorld* World, int32_t Air)
{
    static int32_t Landed = 0, LandedOnMesh = 0, Heals = 0, Rides = 0, Stuck = 0;
    static TMap<FString, int32_t> LandedAt, RodeIn, HealedWith, HandsSeen;
    if (Air == 0) { NLOG("LONG the bus phase begins"); }
    if (Air == 5 || Air % 240 == 120) { DPClassCount(World); }
    if (Air >= 90) { DPSurvey(World); }
    TMap<FString, int32_t> Hands, Riding;
    int32_t Num = 0, Off = 0;
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), AFortPlayerPawnAthena::StaticClass()))
    {
        AFortPlayerPawnAthena* const P = reinterpret_cast<AFortPlayerPawnAthena*>(Actor);
        const FString Name = NameOf(reinterpret_cast<UObject*>(P));
        if (P->bIsDying || !Name.Contains(L"Phoebe")) { continue; }
        ++Num;
        const FVector L = LocationOf(Actor);
        FDPBot& Bot = DPBotsSeen.FindOrAdd(Name);
        const int32_t Mode = NMode(Actor);
        AActor* const Car = NVehicle(Actor);
        const FString Hand = DPKind(NameOf(reinterpret_cast<UObject*>(static_cast<AFortWeapon*>(P->CurrentWeapon))));
        Bot.bFlew = Bot.bFlew || Mode != 1;
        if (!Bot.bLanded && Bot.bFlew && Mode == 1 && !Car && Air > 12)
        {
            Bot.bLanded = true; ++Landed;
            const bool bMesh = DPOnMesh(World, L); const FString Place = DPPlace(Actor);
            LandedOnMesh += bMesh ? 1 : 0; ++LandedAt.FindOrAdd(Place); Bot.Still = L; Bot.StillSince = Air;
            NLOG("LANDED %s at (%.0f, %.0f, %.0f), %d s after the bus phase began, %s, navmesh %d", *Name, L.X, L.Y, L.Z, Air, *Place, bMesh ? 1 : 0);
        }
        if (P->GetHealth() > Bot.Health + 3.0f || P->GetShield() > Bot.Shield + 3.0f)
        {
            ++Heals; ++HealedWith.FindOrAdd(Hand);
            if (Heals <= 60) { NLOG("HEALS %s %.0f+%.0f to %.0f+%.0f, in hand %s", *Name, Bot.Health, Bot.Shield, P->GetHealth(), P->GetShield(), *Hand); }
        }
        Bot.Health = P->GetHealth(); Bot.Shield = P->GetShield();
        if (Hand != Bot.Hand) { Bot.Hand = Hand; ++HandsSeen.FindOrAdd(Hand); }
        const FString CarName = Car ? DPKind(NameOf(reinterpret_cast<UObject*>(Car))) : FString();
        if (CarName != Bot.Car)
        {
            if (Car) { ++Rides; ++RodeIn.FindOrAdd(CarName); Bot.CarAt = L; NLOG("RIDES %s gets into %s at (%.0f, %.0f, %.0f)", *Name, *CarName, L.X, L.Y, L.Z); }
            else { NLOG("RIDES %s leaves %s after %.0f m as the crow flies", *Name, *Bot.Car, Dist2D(L, Bot.CarAt) / 100.0f); }
            Bot.Car = CarName;
        }
        if (Car) { ++Riding.FindOrAdd(CarName); }
        ++Hands.FindOrAdd(Hand);
        if (Bot.bLanded && !Car && !P->bIsDBNO)
        {
            if ((L - Bot.Still).Size() > 150.0f) { Bot.Still = L; Bot.StillSince = Air; Bot.bStuck = false; }
            else if (!Bot.bStuck && Air - Bot.StillSince >= 60) { Bot.bStuck = true; ++Stuck; NLOG("STILL %s for 60 s at (%.0f, %.0f, %.0f), %s, navmesh %d, mode %d, in hand %s", *Name, L.X, L.Y, L.Z, *DPPlace(Actor), DPOnMesh(World, L) ? 1 : 0, Mode, *Hand); }
        }
        if (Air % 60 == 0 && Bot.bLanded && Mode == 1 && !Car && !DPOnMesh(World, L)) { ++Off; }
    }
    if (Air % 60 == 0 && Air > 0)
    {
        NLOG("LONG %d s: %d bots, landed %d (%d on the navmesh), off the navmesh now %d, healed %d times, rode %d times, stood still for a minute %d", Air, Num, Landed, LandedOnMesh, Off, Heals, Rides, Stuck);
        NLOG("LONG hands:%s", *DPList(Hands));
        if (Riding.Num() > 0) { NLOG("LONG riding:%s", *DPList(Riding)); }
        if (Air % 180 == 0) { NLOG("LONG landed at:%s", *DPList(LandedAt)); NLOG("LONG healed with:%s rode in:%s ever in hand:%s", *DPList(HealedWith), *DPList(RodeIn), *DPList(HandsSeen)); }
    }
}

// TEST ONLY (1440boss): Shadow Midas and his henchmen, candy, broom, barrel, Pumpkin Launcher, She-Hulk's Fists, with a stand-in on the ground before any bus.
// BossPlain runs in a plain start (-DPBoss): nobody joins, no match is played, and it ends the server before a bus phase.
static float BMove(FNPlayer& P, const wchar_t* Name)
{
    UObject* const Movement = NPawn(P) ? ObjectOf(reinterpret_cast<UObject*>(NPawn(P)), L"CharacterMovement") : nullptr;
    UProperty* const Value = Movement ? Movement->GetClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    return Value ? *Value->ContainerPtrToValuePtr<float>(Movement) : -1.0f;
}
static void BLine(const wchar_t* When, FNPlayer& P)
{
    if (!NPawn(P)) { NLOG("BOSS %s: %s has no pawn", When, P.Login.Tag); return; }
    const FVector L = LocationOf(NActor(P)), V = NVelocity(NActor(P));
    NLOG("BOSS %s: health %.0f shield %.0f, gravity %.2f, walk %.0f, jump %.0f, mode %d, at (%.0f, %.0f, %.0f), speed (%.0f, %.0f, %.0f), in hand %s, abilities%s, tags%s", When, NHp(P), NSh(P), BMove(P, L"GravityScale"), BMove(P, L"MaxWalkSpeed"), BMove(P, L"JumpZVelocity"),
        NMode(NActor(P)), L.X, L.Y, L.Z, V.X, V.Y, V.Z, *NHand(P), *ProbeAbilities(NActor(P)), *ProbeTags(NActor(P)));
}
// The client's request for one ability by its exact Blueprint name.
static bool BTry(FNPlayer& P, const wchar_t* Class)
{
    UAbilitySystemComponent* const System = ProbeSystem(NActor(P));
    for (const FGameplayAbilitySpecHandle& Handle : ProbeHandles(NActor(P), Class, false))
    {
        const FGameplayAbilitySpec* const Spec = System->FindAbilitySpecFromHandle(Handle);
        if (!Spec || reinterpret_cast<UObject*>(static_cast<UGameplayAbility*>(Spec->Ability))->GetClass()->GetName() != Class) { continue; }
        DPHandle = Handle; ++DPKey;
        FStructValue Key(FPredictionKey::StaticStruct());
        static_cast<FPredictionKey*>(Key.Get())->Current = DPKey;
        Reflection::FParams Try(FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemComponent:ServerTryActivateAbility"), true);
        return Try.CopyStruct(L"AbilityToActivate", &DPHandle) && Try.Set(L"InputPressed", true) && Try.CopyStruct(L"PredictionKey", Key.Get()) && Try.Call(reinterpret_cast<UObject*>(System));
    }
    NLOG("BOSS FAIL no idle ability %s; has%s", Class, *ProbeAbilities(NActor(P)));
    return false;
}
static TArray<AActor*> BGuards(UWorld* World, const wchar_t* Part)
{
    TArray<AActor*> Out;
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), AFortPlayerPawnAthena::StaticClass()))
    {
        if (reinterpret_cast<UObject*>(Actor)->GetClass()->GetName().Contains(Part) && !reinterpret_cast<AFortPlayerPawnAthena*>(Actor)->bIsDying) { Out.Add(Actor); }
    }
    return Out;
}
static void BCensus(UWorld* World)
{
    for (const wchar_t* Part : { L"GasketPlayerPawn_MangAlpha", L"GasketPlayerPawn_MangXBow", L"GasketPlayerPawn_MangLauncher", L"Lonely" })
    {
        const TArray<AActor*> Found = BGuards(World, Part);
        NLOG("BOSS census %s: %d", Part, Found.Num());
        for (AActor* const Actor : Found)
        {
            AFortPlayerPawnAthena* const Pawn = reinterpret_cast<AFortPlayerPawnAthena*>(Actor);
            const FVector L = LocationOf(Actor);
            FFortAthenaLoadout* const Worn = Pawn->GetCosmeticLoadout();
            NLOG("BOSS  %s at (%.0f, %.0f, %.0f) %.0f+%.0f, in hand %s, wears %s%s", *NameOf(reinterpret_cast<UObject*>(Actor)), L.X, L.Y, L.Z, Pawn->GetHealth(), Pawn->GetShield(), *NameOf(reinterpret_cast<UObject*>(static_cast<AFortWeapon*>(Pawn->CurrentWeapon))),
                *NameOf(Worn ? reinterpret_cast<UObject*>(static_cast<UAthenaCharacterItemDefinition*>(Worn->Character)) : nullptr), *DPText(DPVariants(Worn)));
            UObject* const State = reinterpret_cast<UObject*>(static_cast<APlayerState*>(Pawn->PlayerState));
            UProperty* const Overrides = State ? State->GetClass()->FindPropertyByName(FName(L"ActiveVariantOverrides", FNAME_Find)) : nullptr;
            NLOG("BOSS   state %s, its variants%s", *NameOf(State), *DPText(Overrides ? Overrides->ContainerPtrToValuePtr<TArray<FDPVariant>>(State) : nullptr));
        }
    }
}
static void BKill(UWorld* World, FNPlayer& P, const wchar_t* Part, const wchar_t* Loot)
{
    static FString Item; static FVector At; static FWeakObjectPtr Victim;
    const TArray<AActor*> Found = BGuards(World, Part);
    if (Found.Num() == 0) { NLOG("BOSS FAIL nobody of %s to kill", Part); return; }
    NBeside(P, Found[0], 500.0f);
    ProbeTake(NPc(P), NRifle);
    NLootBefore(World);
    AFortPlayerPawnAthena* const Pawn = reinterpret_cast<AFortPlayerPawnAthena*>(Found[0]);
    At = LocationOf(Found[0]); Item = Loot; Victim = FWeakObjectPtr(reinterpret_cast<UObject*>(Pawn));
    NLOG("BOSS %s before he dies: tags%s", *NameOf(reinterpret_cast<UObject*>(Pawn)), *ProbeTags(Found[0]));
    int32_t Hits = 0;
    for (; Hits < 200 && !Pawn->bIsDying && !Pawn->bIsDBNO && ProbeHit(NPawn(P), NPawn(P)->CurrentWeapon, Found[0]); ++Hits) {}
    NLOG("BOSS %s after %d hits: down %d, dying %d", *NameOf(reinterpret_cast<UObject*>(Pawn)), Hits, Pawn->bIsDBNO ? 1 : 0, Pawn->bIsDying ? 1 : 0);
    NLater(1.5f, []() { AFortPlayerPawnAthena* const V = reinterpret_cast<AFortPlayerPawnAthena*>(Victim.Get()); for (int32_t I = 0; V && I < 60 && !V->bIsDying && NPawn(NH) && ProbeHit(NPawn(NH), NPawn(NH)->CurrentWeapon, reinterpret_cast<AActor*>(V)); ++I) {} });
    NLater(2.5f, []() { AFortPlayerPawnAthena* const V = reinterpret_cast<AFortPlayerPawnAthena*>(Victim.Get()); for (int32_t I = 0; V && I < 60 && !V->bIsDying && NPawn(NH) && ProbeHit(NPawn(NH), NPawn(NH)->CurrentWeapon, reinterpret_cast<AActor*>(V)); ++I) {} });
    NLater(3.5f, []() { AFortPlayerPawnAthena* const V = reinterpret_cast<AFortPlayerPawnAthena*>(Victim.Get()); for (int32_t I = 0; V && I < 60 && !V->bIsDying && NPawn(NH) && ProbeHit(NPawn(NH), NPawn(NH)->CurrentWeapon, reinterpret_cast<AActor*>(V)); ++I) {} });
    NLater(4.5f, []() { AFortPlayerPawnAthena* const V = reinterpret_cast<AFortPlayerPawnAthena*>(Victim.Get()); for (int32_t I = 0; V && I < 60 && !V->bIsDying && NPawn(NH) && ProbeHit(NPawn(NH), NPawn(NH)->CurrentWeapon, reinterpret_cast<AActor*>(V)); ++I) {} });
    NLater(5.5f, []() { if (NWorld()) { NLOG("BOSS expects %s:", *Item); NLoot(NWorld(), L"the guard", At, 1500.0f); } });
}
// The stand-in never logged in: his movement component is switched on and he is put on his feet.
static void BStand(UWorld* World, FNPlayer& P)
{
    AActor* const Actor = NActor(P);
    UObject* const Moves = Actor ? ObjectOf(reinterpret_cast<UObject*>(Actor), L"CharacterMovement") : nullptr;
    if (!Moves) { return; }
    static bool bTold = false;
    if (!bTold)
    {
        bTold = true;
        Reflection::FParams Is(Moves->FindFunction(FName(L"IsActive")), true);
        const bool bAsked = Is.Call(Moves);
        NLOG("BOSS his movement component is active: %d (asked %d)", bAsked && Is.Take<bool>(L"ReturnValue") ? 1 : 0, bAsked ? 1 : 0);
    }
    Reflection::FParams On(Moves->FindFunction(FName(L"Activate")), true);
    if (On.Set(L"bReset", true)) { On.Call(Moves); }
    NPut(World, P, NHome + FVector(1500.0f, 0.0f, 0.0f));
    Reflection::FParams Mode(Moves->FindFunction(FName(L"SetMovementMode")), true);
    const uint8_t Walk = 1;
    if (Mode.Set(L"NewMovementMode", Walk)) { Mode.Call(Moves); }
}
static AActor* BFreshBucket(UWorld* World, const FVector& To)
{
    AActor* Best = nullptr; float Distance = 0.0f;
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), ABuildingContainer::StaticClass()))
    {
        ABuildingContainer* const Bucket = reinterpret_cast<ABuildingContainer*>(Actor);
        if (!reinterpret_cast<UObject*>(Actor)->GetClass()->GetName().Contains(L"Candy_Bucket_0") || reinterpret_cast<UObject*>(Actor)->IsPendingKill() || BoolOf(reinterpret_cast<UObject*>(Actor), L"bAlreadySearched") || ProbeHealth(Actor) <= 0.0f) { continue; }
        const float D = (LocationOf(Actor) - To).Size();
        if (!Best || D < Distance) { Best = Actor; Distance = D; }
    }
    return Best;
}
// TEST ONLY (1500move): 15.00's sand, orb, crystals, new fish, new weapons and loot, on the stand-in H and a target A.
#define M15(Format, ...) NLOG("PROBE1500M " Format, ##__VA_ARGS__)
static FWeakObjectPtr MThing;
static FVector MCentre, MFrom;
static int32_t MSpot = 0, MSand = -1, MNext = 0;
static void MLine(const wchar_t* When, FNPlayer& P)
{
    if (!NPawn(P)) { M15("%s: %s has no pawn", When, P.Login.Tag); return; }
    const FVector L = LocationOf(NActor(P)), V = NVelocity(NActor(P));
    M15("%s: %s health %.0f shield %.0f mode %d at (%.0f, %.0f, %.0f) speed %.0f up %.0f walk %.0f in hand %s ammo %d tags%s", When, P.Login.Tag, NHp(P), NSh(P), NMode(NActor(P)), L.X, L.Y, L.Z, FVector(V.X, V.Y, 0.0f).Size(), V.Z, BMove(P, L"MaxWalkSpeed"),
        *NHand(P), NPawn(P)->CurrentWeapon ? static_cast<int32_t>(static_cast<AFortWeapon*>(NPawn(P)->CurrentWeapon)->AmmoCount) : -1, *ProbeTags(NActor(P)));
}
static int32_t MCount(UWorld* World, const wchar_t* Part, const FVector& Near, float Range)
{
    int32_t Count = 0;
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), AActor::StaticClass()))
    {
        if (reinterpret_cast<UObject*>(Actor)->GetClass()->GetName().Contains(Part) && (Range <= 0.0f || (LocationOf(Actor) - Near).Size() < Range)) { ++Count; }
    }
    return Count;
}
static void MRoll(const wchar_t* Group, int32_t Times)
{
    TMap<FString, int32_t> Count;
    int32_t Empty = 0;
    for (int32_t I = 0; I < Times; ++I)
    {
        TStructArray<FFortItemEntry> Drops;
        if (!UFortKismetLibrary::PickLootDrops(Drops, FName(Group), 0, -1) || Drops.Num() == 0) { ++Empty; continue; }
        for (int32_t D = 0; D < Drops.Num(); ++D) { ++Count.FindOrAdd(NameOf(reinterpret_cast<UObject*>(static_cast<UFortItemDefinition*>(Drops[D].ItemDefinition)))); }
    }
    M15("%d rolls of %s: %d empty;%s", Times, Group, Empty, *DPList(Count));
}
static const wchar_t* const MCrystalEffect = L"/Game/Athena/Items/ForagedItems/ZeroPoint/GE_Athena_ZeroPoint_Grant.GE_Athena_ZeroPoint_Grant_C";
static const wchar_t* const MWeapons[][2] = {
    { L"/Game/Athena/Items/Weapons/WID_Shotgun_BreakBarrel_Dragon_Athena_SR_Ore_T03.WID_Shotgun_BreakBarrel_Dragon_Athena_SR_Ore_T03", L"GA_Break_Dragon_Shotgun_C" },
    { L"/Game/Athena/Items/Weapons/WaffleTruck/WID_WaffleTruck_Dub.WID_WaffleTruck_Dub", L"GA_Shotgun_DoubleDouble_Damage" },
    { L"/Game/Athena/Items/Weapons/WaffleTruck/WID_WaffleTruck_BoomSniper.WID_WaffleTruck_BoomSniper", L"GA_Ranged_WaffleTruck_BoomSniper" },
    { L"/Game/Athena/Items/Weapons/WaffleTruck/WID_WaffleTruck_Sniper_StormScout.WID_WaffleTruck_Sniper_StormScout", L"GA_Ranged_AthenaSniper" },
    { L"/Game/Athena/Items/Weapons/WaffleTruck/WID_WaffleTruck_Pistol_ThermalScope.WID_WaffleTruck_Pistol_ThermalScope", L"GA_Ranged_GenericDamage" },
    { L"/Game/Athena/Items/Weapons/WaffleTruck/WID_WaffleTruck_Pistol_Tracking.WID_WaffleTruck_Pistol_Tracking", L"GA_Ranged_GenericDamage" },
    { L"/CosmosGameplay/Items/CosmosRifle/WID_Sniper_Cosmos_Athena_VR.WID_Sniper_Cosmos_Athena_VR", L"GA_AthenaSniperProjectile_CosmosRifle" },
    { L"/CosmosGameplay/Items/CosmoAssaultRifle/WID_Cosmos_AR_Athena_UC.WID_Cosmos_AR_Athena_UC", L"GA_Ranged_Athena_Cosmos_AR" } };
static const wchar_t* const MJetpack = L"/CosmosGameplay/Items/CosmosJelly/AGID_Cosmos_Jelly.AGID_Cosmos_Jelly";
static const wchar_t* const MRiftFish = L"/Game/Athena/Items/Consumables/Flopper/RiftFlopper/WID_Athena_Flopper_Rift.WID_Athena_Flopper_Rift";
static const wchar_t* const MZeroFish = L"/Game/Athena/Items/Consumables/Flopper/ZeroFlopper/WID_Athena_Flopper_Zero.WID_Athena_Flopper_Zero";

// Sand, from S 0: a spot of the desert a second and a half, then ten seconds still, then moving, then the jump out.
static bool MSandStep(UWorld* World, int32_t S)
{
    FNPlayer& P = NH;
    if (MSand < 0)
    {
        if (S >= 60) { M15("FAIL no sand found around the desert's centre after %d spots", MSpot); return false; }
        if (S > 0 && ProbeTags(NActor(P)).Contains(L"Status.Sand.Surface")) { MSand = S; MLine(L"on deep sand", P); return true; }
        if (S % 3 == 0)
        {
            const float Turn = 2.4f * static_cast<float>(MSpot), Out = 4000.0f + 900.0f * static_cast<float>(MSpot);
            ++MSpot;
            NPut(World, P, MCentre + FVector(Out * cosf(Turn), Out * sinf(Turn), 0.0f), 200.0f);
            P.Accel = FVector(2048.0f, 0.0f, 0.0f);
        }
        if (S % 3 == 2) { P.Accel = FVector(0.0f, 0.0f, 0.0f); MLine(L"spot", P); }
        return true;
    }
    const int32_t T = S - MSand;
    if (T <= 9) { P.Accel = FVector(0.0f, 0.0f, 0.0f); MLine(L"still on the sand", P); }
    if (T == 9)
    {
        const bool bUnder = ProbeTags(NActor(P)).Contains(L"Status.Sand.Burrowed");
        M15("%s under the sand after 9 s; mounds near: %d; abilities%s", bUnder ? L"PASS" : L"FAIL not", MCount(World, L"Mound", LocationOf(NActor(P)), 1000.0f), *ProbeAbilities(NActor(P)));
        P.Accel = FVector(2048.0f, 0.0f, 0.0f);
    }
    if (T > 9 && T < 13) { MLine(L"moving under the sand", P); }
    if (T == 13) { M15("jump: %d", DPTry(P, L"FortGameplayAbility_Jump") ? 1 : 0); NLater(0.3f, []() { MLine(L"0.3 s after the jump", NH); }); NLater(0.8f, []() { DPRelease(NH); MLine(L"0.8 s after the jump", NH); }); }
    if (T == 16) { P.Accel = FVector(0.0f, 0.0f, 0.0f); MLine(L"3 s after the jump", P); }
    return T < 17;
}
static void MFire(int32_t W)
{
    M15("==== %s", MWeapons[W][0]);
    DPShoot(NH, MWeapons[W][1], NActor(NA));
    NLater(0.15f, []() { DPRelease(NH); MLine(L"0.15 s", NA); MLine(L"0.15 s", NH); });
    NLater(1.0f, []() { MLine(L"1 s", NA); });
}
// A client acknowledges its pawn; before that the server drops its moves (NotifyServerReceivedClientData).
static void MAcknowledge(FNPlayer& P)
{
    UObject* const Controller = reinterpret_cast<UObject*>(NPc(P));
    UProperty* const Property = Controller ? Controller->GetClass()->FindPropertyByName(FName(L"AcknowledgedPawn", FNAME_Find)) : nullptr;
    if (Property) { *Property->ContainerPtrToValuePtr<UObject*>(Controller) = reinterpret_cast<UObject*>(NPawn(P)); }
}
// Outside the warm-up a hit asks the shooter's stat manager, which a stand-in doesn't have.
static void MPhase(UWorld* World, uint8_t Phase)
{
    UObject* const State = reinterpret_cast<UObject*>(World->GetGameState());
    UProperty* const Property = State ? State->GetClass()->FindPropertyByName(FName(L"GamePhase", FNAME_Find)) : nullptr;
    if (Property) { uint8_t& Value = *Property->ContainerPtrToValuePtr<uint8_t>(State); if (Value != Phase) { M15("phase %d for %d", Phase, Value); Value = Phase; } }
}
static bool BossTour(UWorld* World, int32_t S)
{
    MAcknowledge(NH);
    MAcknowledge(NA);
    MPhase(World, 2);
    static int32_t After = -1;
    FNPlayer& P = NH;
    if (S == 1) { After = -1; MRoll(L"Loot_AthenaTreasure", 1000); }
    if (S == 2) { MRoll(L"Loot_AthenaFloorLoot", 1000); }
    if (S == 3) { MRoll(L"Loot_AthenaSupplyDrop", 300); MRoll(L"Loot_ApolloTreasure_Rare", 200); }
    if (S == 4) { MRoll(L"Loot_Cosmos", 5); MRoll(L"Loot_ForagedItem_ZeroPoint", 5); MRoll(L"Loot_AthenaFlopper_High", 300); }
    if (S == 5)
    {
        NA.Login.Controller = FWeakObjectPtr(reinterpret_cast<UObject*>(ProbePlayer(World, NHome + FVector(2700.0f, 0.0f, 300.0f), 78)));
        NA.bKeep = false; NA.Login.LandedAt = 0; NA.Login.GoneAt = -1; NA.bDrive = true;
        ProbeLand(NActor(NA));
        M15("orbs %d, crystals %d, H's abilities%s", MCount(World, L"BP_ZeroPoint", NHome, 0.0f), MCount(World, L"Pretzel_Shard", NHome, 0.0f), *ProbeAbilities(NActor(P)));
        AActor* const Orb = NNearest(World, L"BP_ZeroPoint_2Point0", NHome);
        MThing = FWeakObjectPtr(reinterpret_cast<UObject*>(Orb));
        MCentre = Orb ? LocationOf(Orb) : FVector(6144.0f, 3072.0f, 0.0f);
        // the orb hangs high over the crater: the ground is where the crystals stand
        if (AActor* const Shard = NNearest(World, L"Pretzel_Shard", MCentre)) { MCentre.Z = LocationOf(Shard).Z; }
    }
    if (!NHas(P)) { if (S % 10 == 0) { M15("FAIL H has no living pawn at %d", S); } return S < 200; }
    if (S < 8) { return true; }
    if (After < 0) { if (!MSandStep(World, S - 8)) { After = S + 2; } return true; }
    const int32_t T = S - After;
    // The orb: health and shield low, dropped into it.
    if (T == 1 && NOf(MThing))
    {
        P.bKeep = false; NPawn(P)->SetHealth(40.0f); NPawn(P)->SetShield(0.0f);
        NActor(P)->TeleportTo(LocationOf(NOf(MThing)) + FVector(0.0f, 0.0f, 1500.0f), P.Look);
        MLine(L"above the orb", P);
        for (int32_t I = 1; I <= 16; ++I) { NLater(0.5f * static_cast<float>(I), []() { MLine(L"orb", NH); }); }
    }
    if (T == 14) { NFill(P); P.bKeep = true; ProbeLand(NActor(P)); }
    // A crystal prop dies, its crystal is used, the dash goes through a player's wall.
    if (T == 16)
    {
        AActor* const Shard = NNearest(World, L"Pretzel_Shard", MCentre, L"NoDestroy");
        if (Shard) { NBeside(P, Shard, 400.0f, 150.0f); MFrom = LocationOf(Shard); }
        MThing = FWeakObjectPtr(reinterpret_cast<UObject*>(Shard));
    }
    if (T == 18 && NOf(MThing))
    {
        // As a drop roll is a chance: ten props.
        int32_t Killed = 0;
        for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), AActor::StaticClass()))
        {
            const FString Name = reinterpret_cast<UObject*>(Actor)->GetClass()->GetName();
            if (Killed >= 10 || !Name.Contains(L"Pretzel_Shard") || Name.Contains(L"NoDestroy")) { continue; }
            UFunction* const Kill = reinterpret_cast<UObject*>(Actor)->FindFunction(FName(L"ForceDeath"));
            UAbilitySystemComponent* const System = ProbeSystem(Actor);
            Reflection::FParams Params(Kill, true);
            const bool bCalled = Kill && Params.Call(reinterpret_cast<UObject*>(Actor));
            if (!bCalled && NPawn(P)->CurrentWeapon) { for (int32_t I = 0; I < 40 && ProbeHealth(Actor) > 0.0f; ++I) { ProbeHit(NPawn(P), NPawn(P)->CurrentWeapon, Actor); } }
            M15("shard %s: called %d, system %d, health now %.0f", *Name, bCalled ? 1 : 0, System ? 1 : 0, ProbeHealth(Actor));
            ++Killed;
        }
    }
    if (T == 21)
    {
        AActor* const Crystal = NNearest(World, L"CBGA_Athena_ZeroPoint", MFrom);
        M15("%s crystals lying: %d", Crystal ? L"PASS" : L"FAIL", MCount(World, L"CBGA_Athena_ZeroPoint", MFrom, 0.0f));
        MThing = FWeakObjectPtr(reinterpret_cast<UObject*>(Crystal ? Crystal : ProbeSpawn(World, L"/Game/Athena/Items/ForagedItems/ZeroPoint/CBGA_Athena_ZeroPoint.CBGA_Athena_ZeroPoint_C", NHome + FVector(600.0f, 0.0f, 60.0f))));
        NBeside(P, NOf(MThing), 120.0f, 60.0f);
    }
    if (T == 23) { NUse(P, NOf(MThing), 0); }
    if (T == 26)
    {
        M15("%s after the crystal: abilities%s", ProbeAbilities(NActor(P)).Contains(L"ZeroPoint_Dash") ? L"PASS" : L"FAIL no dash", *ProbeAbilities(NActor(P)));
        NPut(World, P, NHome); P.Look = FRotator(0.0f, 0.0f, 0.0f); NPc(P)->SetControlRotation(P.Look);
        NWall(World, NHome + FVector(400.0f, 0.0f, 0.0f), 0.0f);
    }
    if (T == 28)
    {
        MFrom = LocationOf(NActor(P));
        P.Accel = FVector(2048.0f, 0.0f, 0.0f);
        M15("dash: %d", BTry(P, L"GA_Athena_ZeroPoint_Dash_C") ? 1 : 0);
        NLater(0.6f, []() { NH.Accel = FVector(0.0f, 0.0f, 0.0f); const FVector L = LocationOf(NActor(NH)); M15("%s dashed %.0f units, %.0f forward, the wall at 400", (L - MFrom).X > 450.0f ? L"PASS" : L"FAIL", (L - MFrom).Size(), (L - MFrom).X); });
    }
    if (T == 31) { ProbeTake(NPc(P), MZeroFish); }
    if (T == 33) { M15("eat the zero point fish: %d", DPTry(P, L"GA_Athena_Flopper_Zero") ? 1 : 0); }
    if (T == 37) { MLine(L"after the zero point fish", P); M15("abilities%s, fish left %d", *ProbeAbilities(NActor(P)), NCount(P, MZeroFish)); }
    if (T == 38) { ProbeTake(NPc(P), MRiftFish); }
    if (T == 40) { M15("eat the rift fish: %d", DPTry(P, L"GA_Athena_Rift_Flopper") ? 1 : 0); }
    if (T == 42 || T == 44 || T == 46) { MLine(L"after the rift fish", P); M15("rift portals %d", MCount(World, L"RiftPortal_Item", NHome, 0.0f)); }
    if (T == 48) { ProbeLand(NActor(P)); }
    // Every new weapon at A, 700 units away.
    const int32_t First = 52, Each = 7, W = (T - First) / Each, At = T >= First ? (T - First) % Each : -1;
    if (T >= First && W < 8)
    {
        if (At == 0) { NFill(NA); NPut(World, P, NHome + FVector(1500.0f, 0.0f, 0.0f)); NPut(World, NA, NHome + FVector(2200.0f, 0.0f, 0.0f)); }
        if (At == 1) { ProbeTake(NPc(P), MWeapons[W][0]); }
        if (At == 3) { MFire(W); }
        if (At == 5) { M15("abilities%s", *ProbeAbilities(NActor(P))); if (W == 6) { M15("melee: %d", DPTry(P, L"GA_Cosmos_MeleeAttack") ? 1 : 0); NLater(0.8f, []() { MLine(L"after the melee", NA); }); } }
        if (At == 6) { ProbeDrop(NPc(P), MWeapons[W][0]); }
        return true;
    }
    const int32_t J = T - First - Each * 8;
    if (J == 1) { ProbeTake(NPc(P), MJetpack); }
    if (J == 3) { MLine(L"with the jetpack", P); M15("abilities%s, fuel %.0f", *ProbeAbilities(NActor(P)), NAsk(NActor(P), L"Fuel")); M15("jump: %d", DPTry(P, L"GA_Cosmos_Jump") ? 1 : 0); }
    if (J == 4) { M15("hover: %d", BTry(P, L"GA_Cosmos_Jelly_JumpHover_C") ? 1 : 0); }
    if (J >= 4 && J < 8) { MLine(L"hovering", P); }
    if (J == 8) { DPRelease(P); ProbeDrop(NPc(P), MJetpack); }
    if (J == 10) { MLine(L"jetpack dropped", P); M15("DONE"); }
    return J < 11;
}
// Once a second. The stand-in is H's place in the helpers: a pawn and a controller made here, no login, so no countdown.
static void BossPlain(UWorld* World)
{
    static FWeakObjectPtr Seen;
    static int32_t T = 0, Begun = -1;
    static bool bDone = false;
    if (Seen.Get() != reinterpret_cast<UObject*>(World)) { Seen = FWeakObjectPtr(reinterpret_cast<UObject*>(World)); T = 0; Begun = -1; NHome = FVector(0.0f, 0.0f, 0.0f); }
    AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    if (!GameState || bDone) { return; }
    ++T;
    const int32_t Phase = static_cast<uint8_t>(GameState->GamePhase);
    const bool bBus = Phase >= static_cast<int32_t>(static_cast<uint8_t>(EAthenaGamePhase::GetAircraft()));
    const bool bBots = static_cast<int32_t>(GameState->PlayerBotsLeft) > 0;
    if (bBus || bBots || T > 520) { NLOG("BOSS STOP: %s", bBus ? L"the bus phase begins" : bBots ? L"Epic's bots are here" : L"the time is up"); NLOG("ALL DONE"); bDone = true; return; }
    if (T % 20 == 1) { NLOG("BOSS plain start, %d s: phase %d, playlist %s, guards %d", T, Phase, *NameOf(reinterpret_cast<UObject*>(GameState->GetCurrentPlaylist())), BGuards(World, L"Gasket").Num()); }
    if (T == 45) // for 1440map
    {
        TMap<FString, int32_t> Count;
        for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), AActor::StaticClass()))
        {
            const FString Name = reinterpret_cast<UObject*>(Actor)->GetClass()->GetName();
            if (Name.Contains(L"Candy") || Name.Contains(L"WitchBroom")) { ++Count.FindOrAdd(Name); }
        }
        NLOG("BOSS standing:%s", *DPList(Count));
    }
    if (Begun < 0)
    {
        if (T < 60) { return; }
        if (!NFindHome(World)) { NLOG("BOSS FAIL no home"); NLOG("ALL DONE"); bDone = true; return; }
        NH.Login.Controller = FWeakObjectPtr(reinterpret_cast<UObject*>(ProbePlayer(World, NHome + FVector(1500.0f, 0.0f, 300.0f), 77)));
        NH.bKeep = true; NH.Login.LandedAt = 0; NH.Login.GoneAt = -1; NH.bDrive = true; // ServerMove each frame: he falls and lands
        ProbeLand(NActor(NH));
        Begun = T;
    }
    if (NH.bKeep && NPawn(NH) && !NPawn(NH)->bIsDying) { NPawn(NH)->SetHealth(100.0f); }
    if (!BossTour(World, T - Begun)) { NLOG("ALL DONE"); bDone = true; }
}

static bool DPWin(UWorld* World, int32_t S)
{
    if (DPLong())
    {
        if (S == 0) { NC.bKeep = true; NLOG("LONG the bots play on their own from here"); }
        const bool bLate = DPLateNow();
        if (S >= 840 || bLate) { NLOG("LONG over after %d s%s", S, bLate ? L", the time given is up" : L""); }
        return S < 840 && !bLate;
    }
    if (S == 0) { NC.bKeep = true; for (FNPlayer& P : NP) { if (NPawn(P)) { NLine(L"begins", P); } } }
    if (S % 15 == 5) { NLine(L"C", NC); }
    // the pump, the gas can and the claws once more, among bots
    if (S >= 10 && S < 45) { DPTour(World, S + 21); }
    if (DPStorm() && DPZone(World) && DPZone(World)->Radius > 100000.0f) { return true; }
    return S < 90;
}

static const wchar_t* DPMode() { return wcsstr(GetCommandLineW(), L"-DPBots") ? L"bots" : wcsstr(GetCommandLineW(), L"-DPWin") ? L"win" : wcsstr(GetCommandLineW(), L"-DPFlow") ? L"flow" : L"tour"; }
// TEST ONLY (1440bots): -DPNav, a start without players and without bots: the navigation data the bot manager would ask for is made,
// the island filled (or read from its file) and every place walked. Two starts: the first writes the file, the second reads it.
static void DPNav(UWorld* World)
{
    static FWeakObjectPtr Seen;
    static int32_t T = 0, WalkAt = -1;
    static bool bMade = false;
    if (Seen.Get() != reinterpret_cast<UObject*>(World)) { Seen = FWeakObjectPtr(reinterpret_cast<UObject*>(World)); T = 0; WalkAt = -1; bMade = false; }
    AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    if (!GameState || WalkAt == -2) { return; }
    ++T;
    if (static_cast<int32_t>(GameState->PlayerBotsLeft) > 0) { NLOG("NAV STOP, Epic's bots are here"); NLOG("ALL DONE"); WalkAt = -2; return; }
    if (T == 20) { bMade = UAthenaNavSystem::SpawnMissingPlayerBotNavigationData(World); NLOG("NAV asked for the navigation data: %d", bMade ? 1 : 0); }
    if (T % 10 == 0 && T >= 20) { NLOG("NAV %d s: phase %d, %s", T, static_cast<int32_t>(static_cast<uint8_t>(GameState->GamePhase)), *UAthenaNavSystem::DescribePlayerBotTiles(World)); }
    if (WalkAt < 0 && T >= 50 && (UAthenaNavSystem::DescribePlayerBotTiles(World).Contains(L" 0 pending") || T >= 700)) { WalkAt = T; DPClassCount(World); }
    if (WalkAt > 0) { DPSurvey(World); }
    if (WalkAt > 0 && T >= WalkAt + 240) { NLOG("ALL DONE"); WalkAt = -2; }
}

static void NTick(UWorld* World)
{
    static const bool bNav = wcsstr(GetCommandLineW(), L"-DPNav") != nullptr;
    if (bNav) { DPNav(World); return; }
    static const bool bBoss = wcsstr(GetCommandLineW(), L"-DPBoss") != nullptr;
    if (bBoss) { BossPlain(World); return; }
    static const FString Mode(DPMode());
    if (Mode == L"bots") { DPBots(World); return; }
    const bool bFlow = Mode == L"flow";
    const bool bWin = Mode == L"win";
    if (bWin) { DPBots(World, true); }
    static FWeakObjectPtr Seen;
    static int32_t Match = 0, T = 0, LoginAt = -1, AirAt = -1, StormAt = -1, FinishAt = -1, EndAt = -1, DiedAt = -1, Step = -1, OverAt = -1;
    if (Seen.Get() != reinterpret_cast<UObject*>(World))
    {
        Seen = FWeakObjectPtr(reinterpret_cast<UObject*>(World));
        ++Match;
        T = 0;
        LoginAt = AirAt = StormAt = FinishAt = EndAt = DiedAt = Step = OverAt = -1;
        NHome = FVector(0.0f, 0.0f, 0.0f);
        NLOG("match %d begins", Match);
        if (Match == 1)
        {
            for (const wchar_t* Path : { L"/Script/FortniteGame.FortPlayerPawn:ServerHoistDBNOPlayer", L"/Script/FortniteGame.FortPlayerPawn:ServerDropCarriedPlayer", L"/Script/FortniteGame.FortPlayerPawn:ServerReviveFromDBNO", L"/Script/FortniteGame.FortControllerComponent_Interaction:ServerAttemptInteract",
                     L"/Script/Engine.Character:ServerMove", L"/Script/Engine.PlayerController:ServerUpdateCamera", L"/Script/FortniteGame.FortPlayerPawn:ServerAttemptExitVehicle", L"/Script/FortniteGame.FortPlayerPawn:GetVehicleActor" }) { NParams(Path); }
        }
    }
    AFortGameModeAthena* const GameMode = Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(World->GetAuthGameMode()));
    AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    if (!GameMode || !GameState || Match > 2) { return; }
    ++T;
    const int32_t Phase = static_cast<uint8_t>(GameState->GamePhase);
    AirAt = AirAt < 0 && Phase >= static_cast<uint8_t>(EAthenaGamePhase::GetAircraft()) ? T : AirAt;
    StormAt = StormAt < 0 && Phase >= static_cast<uint8_t>(EAthenaGamePhase::GetSafeZones()) ? T : StormAt;
    const auto Counts = [&](const wchar_t* When) { NLOG("match %d, %d s, %s: phase %d, PlayersLeft %d, PlayerBotsLeft %d, TeamsLeft %d", Match, T, When, Phase, static_cast<int32_t>(GameState->PlayersLeft), static_cast<int32_t>(GameState->PlayerBotsLeft), static_cast<int32_t>(GameState->TeamsLeft)); };
    if (T % 15 == 1) { Counts(L"state"); }
    if (DPLong() && Match == 1 && AirAt >= 0 && EndAt < 0) { DPWatch(World, T - AirAt); }
    if (EndAt < 0 && Phase >= static_cast<uint8_t>(EAthenaGamePhase::GetEndGame())) { EndAt = T; Counts(FinishAt >= 0 ? L"the match ends" : L"FAIL, the match ended by itself"); }

    if (LoginAt < 0 && T >= 5 && GameState->GetCurrentPlaylist() && (!AFortGameStateAthena::HasPlaylistDataLoadState() || GameState->bPlaylistDataIsLoaded))
    {
        LoginAt = T;
        NLOG("match %d's playlist: %s", Match, *NameOf(reinterpret_cast<UObject*>(GameState->GetCurrentPlaylist())));
        for (FNPlayer& P : NP)
        {
            const wchar_t* const Found = P.Match == Match ? wcsstr(GetCommandLineW(), P.Login.Option) : nullptr;
            if (Found) { P.Login.Id = FString(Found + wcslen(P.Login.Option)).Left(32); SM1Login(World, GameMode, P.Login); }
        }
    }
    const bool bPlain = !bWin && Packed::Changelist() > 14312695;
    if (bPlain && static_cast<int32_t>(GameState->PlayerBotsLeft) > 0) { Counts(L"FAIL Epic player bots are here"); NLOG("ALL DONE"); return; }
    int32_t Out = 0, Playing = 0;
    for (FNPlayer& P : NP)
    {
        AFortPlayerControllerAthena* const PC = LoginAt >= 0 && P.Match == Match ? NPc(P) : nullptr;
        if (!PC) { continue; }
        const int32_t S = T - LoginAt;
        AFortPlayerPawnAthena* const Pawn = NPawn(P);
        if (P.Login.GoneAt < 0 && PC->IsDisconnecting()) { PC->bIsDisconnecting = false; NLOG("CLEARED bIsDisconnecting of %s (no beacon client)", P.Login.Tag); }
        if (S == 3)
        {
            SM1Rpc(reinterpret_cast<UObject*>(PC), L"ServerSetClientHasFinishedLoading", [](Reflection::FParams& Params) { return Params.Set(L"bInHasFinishedLoading", true); });
            SM1Rpc(reinterpret_cast<UObject*>(PC), L"ServerLoadingScreenDropped", [](Reflection::FParams&) { return true; });
        }
        if (S == 4) { SM1Rpc(reinterpret_cast<UObject*>(PC), L"ServerReadyToStartMatch", [](Reflection::FParams&) { return true; }); }
        if (S == 12)
        {
            AFortPlayerStateAthena* const State = SM1StateOf(PC);
            NCheck(State && Pawn, L"player state and pawn", FString::Printf(L"%s, team %d", P.Login.Tag, State ? static_cast<int32_t>(static_cast<uint8_t>(State->TeamIndex)) : -1));
        }
        if (AirAt < 0 || P.Login.GoneAt >= 0) { continue; }
        ++Playing;
        if (!Pawn)
        {
            if (P.Login.LandedAt < 0 && ++P.Login.JumpTries % 3 == 0)
            {
                const FRotator Rotation(0.0f, 0.0f, 0.0f);
                SM1Rpc(SM1Component(PC, L"/Script/FortniteGame.FortControllerComponent_Aircraft"), L"ServerAttemptAircraftJump", [&](Reflection::FParams& Params) { return Params.CopyStruct(L"ClientRotation", &Rotation); });
            }
        }
        else if (P.Login.LandedAt < 0 && P.Login.JumpTries == 0 && T > AirAt + 25) { P.Login.LandedAt = T - 10; NLOG("%s has a pawn without a bus", P.Login.Tag); }
        else if (P.Login.LandedAt < 0 && P.Login.JumpTries > 0)
        {
            P.Login.LandedAt = T;
            NLOG("%s is out of the bus at %d s (%d s after the bus phase began)", P.Login.Tag, T, T - AirAt);
            SM1Rpc(reinterpret_cast<UObject*>(PC), L"ServerAcknowledgePossession", [&](Reflection::FParams& Params) { return Params.Set(L"P", reinterpret_cast<APawn*>(Pawn)); });
            SM1Rpc(reinterpret_cast<UObject*>(PC), L"ServerClientPawnLoaded", [](Reflection::FParams& Params) { return Params.Set(L"bIsPawnLoaded", true); });
            if (NHome.Z != 0.0f || NFindHome(World)) { NPut(World, P, NHome + FVector(500.0f * static_cast<float>(&P - NP), 0.0f, 0.0f), 1200.0f); }
            else { NLOG("FAIL no home"); }
        }
        else if (P.Login.LandedAt >= 0)
        {
            const int32_t Since = T - P.Login.LandedAt;
            if (Since <= 8 && Since % 2 == 0) { NLine(L"coming down", P); }
            if (Since == 6)
            {
                NCheck(NMode(NActor(P)) == 1 && !ProbeTags(NActor(P)).Contains(L"Skydiving") && !ProbeTags(NActor(P)).Contains(L"Parachuting"), L"lands by its own moves", FString::Printf(L"%s mode %d", P.Login.Tag, NMode(NActor(P))));
                if (NMode(NActor(P)) != 1) { ProbeLand(NActor(P)); }
            }
            Out += Since >= 7 ? 1 : 0;
            if (P.bKeep) { Pawn->SetHealth(100.0f); }
        }
    }

    // Match 1: B eliminates A while the bus still flies.
    if (bFlow && DiedAt < 0 && AirAt >= 0) { DiedAt = T - 20; }
    if (Match == 1 && DiedAt < 0 && Phase == static_cast<uint8_t>(EAthenaGamePhase::GetAircraft()) && NA.Login.LandedAt >= 0 && NB.Login.LandedAt >= 0 && T >= FMath::Max(NA.Login.LandedAt, NB.Login.LandedAt) + 4 && NPawn(NA) && NPawn(NB))
    {
        DiedAt = T;
        Counts(L"before A is eliminated");
        ProbeTake(NPc(NB), NRifle);
        int32_t Hits = 0;
        while (Hits < 40 && NPawn(NA) && !NPawn(NA)->bIsDying && ProbeHit(NPawn(NB), NPawn(NB)->CurrentWeapon, NActor(NA))) { ++Hits; }
        NLOG("B hit A %d times", Hits);
        if (NPawn(NA) && !NPawn(NA)->bIsDying)
        {
            NLOG("still alive, health %.0f: killed by reason instead", NPawn(NA)->GetHealth());
            NPawn(NA)->ForceKillWithReason(FGameplayTag{ FName(L"Gameplay.Damage.Physical") }, reinterpret_cast<AController*>(NPc(NB)), NActor(NB));
        }
        NA.Login.GoneAt = T;
        Counts(L"A is eliminated");
        AFortPlayerStateAthena* const State = SM1StateOf(NPc(NA));
        NCheck(State && (State->Place > 0) == !GameMode->HasTeammateInMatch(reinterpret_cast<AController*>(NPc(NA))), L"Duos: placed in the bus phase only without a teammate left", FString::Printf(L"%d", State ? static_cast<int32_t>(State->Place) : -1));
        NDeath(L"at the death", NA);
    }
    if (DiedAt >= 0 && (T == DiedAt + 1 || T == DiedAt + 6 || T == DiedAt + 12)) { NDeath(L"after the death", NA); }

    if (Step == -1 && EndAt < 0 && Out > 0 && (Out == Playing || (bFlow && T > AirAt + 60)) && (Match == 2 || T >= DiedAt + 13) && Phase > static_cast<uint8_t>(EAthenaGamePhase::GetAircraft())) { Step = 0; if (Match == 1 && DiedAt < 0) { NLOG("FAIL A was never eliminated in the bus phase"); } }
    else if (Step >= 0 && OverAt < 0) { ++Step; }
    if (Step >= 0 && OverAt < 0 && (Match == 2 || !(bWin ? DPWin(World, Step) : bFlow ? DPFlow(World, Step, T) : DPTour(World, Step)))) { OverAt = T; Counts(L"the script is over"); }
    if (Match == 2 && OverAt < 0 && AirAt >= 0 && T >= AirAt + 240) { OverAt = T; NLOG("FAIL match 2's script didn't end"); }

    if (DPLong() && Match == 1 && OverAt < 0 && AirAt >= 0 && T > AirAt + 120 && DPLateNow()) { OverAt = T; NLOG("FAIL the script never began, but the time is up"); }
    // Everyone else falls, so C wins; the second match only has to go on for a while.
    if (bPlain) { if (OverAt >= 0 && T == OverAt + 5) { Counts(L"last look"); NLOG("ALL DONE"); } return; }
    if (Match == 1 && EndAt < 0 && OverAt >= 0 && T >= OverAt + 2)
    {
        NC.bKeep = true;
        if (FinishAt < 0) { FinishAt = T; Counts(L"finish: everyone but C falls"); }
        if (bWin && DPStorm()) { DPIntoStorm(World, T - FinishAt); return; }
        if (bWin && T >= FinishAt + 10 && (T - FinishAt) % 4 == 2) { DPKillLast(World); }
        if ((T - FinishAt) % 4 == 0)
        {
            for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), AFortPlayerPawnAthena::StaticClass()))
            {
                AFortPlayerPawnAthena* const Pawn = reinterpret_cast<AFortPlayerPawnAthena*>(Actor);
                if (Pawn != NPawn(NC) && !Pawn->bIsDying && (!bWin || !DPLast(Pawn))) { Pawn->ForceKillWithReason(FGameplayTag{ FName(L"Gameplay.Damage.Physical") }, nullptr, nullptr); }
            }
        }
    }
    if (Match == 1 && EndAt >= 0 && T == EndAt + 4)
    {
        AFortPlayerStateAthena* const State = SM1StateOf(NPc(NC));
        NCheck(State && State->Place == 1, L"C wins", FString::Printf(L"place %d", State ? static_cast<int32_t>(State->Place) : -1));
        NDeath(L"at the end", NA); NDeath(L"at the end", NC); DPEnd(World);
        if (bWin && DPStorm() && DPDuo()) { AFortPlayerStateAthena* const Mate = SM1StateOf(NPc(NH)); NCheck(Mate && Mate->Place == 1, L"Duos: H, out before, wins with C", FString::Printf(L"place %d", Mate ? static_cast<int32_t>(Mate->Place) : -1)); NDeath(L"at the end", NH); }
    }
    if (bWin && DPStorm() && Match == 1 && EndAt >= 0 && T == EndAt + 20) { NLOG("ALL DONE"); }
    if (Match == 2 && OverAt >= 0 && T == OverAt + 8) { Counts(L"last look"); NLOG("ALL DONE"); }
}

void SM1Begin(UWorld* World)
{
    static FTimerHandle Second, Frame;
    NQueue.Empty(); Second = FTimerHandle();
    Frame = FTimerHandle();
    const auto Bind = [World](FTimerHandle& Handle, float Rate, void (*Run)(UWorld*)) { World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([Weak = FWeakObjectPtr(reinterpret_cast<UObject*>(World)), Run]() { if (UWorld* const Match = reinterpret_cast<UWorld*>(Weak.Get())) Run(Match); }), Rate, true); };
    Bind(Second, 1.0f, &NTick);
    Bind(Frame, 1.0f / 30.0f, [](UWorld* Match) { NWorldPtr = FWeakObjectPtr(reinterpret_cast<UObject*>(Match)); NDrive(1.0f / 30.0f); NFrame(1.0f / 30.0f); });
}
#endif
