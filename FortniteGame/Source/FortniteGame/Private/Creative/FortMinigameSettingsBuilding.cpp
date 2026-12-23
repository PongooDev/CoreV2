#include "pch.h"
#include "Creative/FortMinigameSettingsBuilding.h"
#include "Containers/Set.h"
#include "Creative/FortActorOptionsComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Hooks.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCreative, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortCreative)

// The build's Blueprint machine: the one already loaded (every island and hub spawns it), else by its path, the same
// in 8.50 to 11.10; nothing native refers to the class.
static UClass* GetSettingsMachineClass()
{
    UClass* const NativeClass = AFortMinigameSettingsBuilding::StaticClass();
    for (TObjectIterator<UClass> It; It; ++It)
    {
        if (NativeClass && *It != NativeClass && It->IsChildOf(NativeClass) && It->GetName() == FString(L"MinigameSettingsMachine_C"))
        {
            return *It;
        }
    }
    UClass* const Loaded = LoadObject<UClass>(nullptr, L"/Game/Athena/Items/Gameplay/MinigameSettingsControl/MinigameSettingsMachine.MinigameSettingsMachine_C");
    return Loaded && NativeClass && Loaded->IsChildOf(NativeClass) ? Loaded : nullptr;
}

AFortMinigameSettingsBuilding* AFortMinigameSettingsBuilding::GetForVolume(AFortVolume* Volume)
{
    AFortVolumeManager* const Manager = Volume && StaticClass() ? AFortVolumeManager::Get(Volume) : nullptr;
    if (!Manager)
    {
        return nullptr;
    }
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(Volume, StaticClass()))
    {
        if (Manager->GetVolumeForActor(Actor) == Volume)
        {
            return static_cast<AFortMinigameSettingsBuilding*>(Actor);
        }
    }
    return nullptr;
}

AFortMinigameSettingsBuilding* AFortMinigameSettingsBuilding::SpawnForVolume(AFortVolume* Volume)
{
#if WITH_SERVER_CODE
    UWorld* const World = Volume ? Volume->GetWorld() : nullptr;
    UClass* const MachineClass = World ? GetSettingsMachineClass() : nullptr;
    if (!MachineClass)
    {
        return nullptr;
    }
    FTransform SpawnTransform;
    SpawnTransform.SetLocation(Volume->GetTransform().GetLocation());
    if (!HasSettingsVolume() || !UGameplayStatics::FindStaticFunction_BeginDeferredActorSpawnFromClass() || !UGameplayStatics::FindStaticFunction_FinishSpawningActor())
    {
        FActorSpawnParameters SpawnInfo;
        SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        return static_cast<AFortMinigameSettingsBuilding*>(World->SpawnActor(MachineClass, &SpawnTransform, SpawnInfo));
    }
    AFortMinigameSettingsBuilding* const Machine = static_cast<AFortMinigameSettingsBuilding*>(
        UGameplayStatics::BeginDeferredActorSpawnFromClass(World, MachineClass, SpawnTransform, ESpawnActorCollisionHandlingMethod::AlwaysSpawn));
    if (!Machine)
    {
        return nullptr;
    }
    // Before BeginPlay, where the machine's link looks for its volume (13.00 0x22B5530): GetVolumeForActor, which for an AInfo in
    // no volume's list is its SettingsVolume, else the volume nearest to its root component. Without one that is the volume
    // nearest to the world's origin, the hub: another game got the settings, the island had no machine, and no clear of the
    // island destroyed it.
    Machine->SettingsVolume = Volume;
    return static_cast<AFortMinigameSettingsBuilding*>(UGameplayStatics::FinishSpawningActor(Machine, SpawnTransform));
#else
    return nullptr;
#endif
}

void AFortMinigameSettingsBuilding::HookVTables()
{
#if WITH_SERVER_CODE
    // CoreV2 #684. 9.00 adds the replicated SettingsVolume: its OnRep (9.00 0x19922C0) is what links the machine to its
    // volume on a client (UFortMinigameVolumeComponent::CurrentMinigameSettingsMachine, which the GAME tab reads in
    // UFortMatchmakingKnobsModal::SetInScrimmage 0x3653790). The machine's own link can't: BeginPlay (0x1982500) binds
    // OnLinkedVolumeSet only after Super::BeginPlay, where the link component's BeginPlay (0x133D230 -> 0x1345970 ->
    // SetLinkedVolume 0x135FB90, its only caller) has already found the volume and broadcast. Nothing in the build
    // writes SettingsVolume (+0x2D8): its setter is server code, compiled out. The volume is the one the link component
    // found at BeginPlay; SetLinkedVolume has no later caller in the build.
    UClass* const Class = StaticClass();
    if (!Class || !Member_SettingsVolume.IsAvailable() || !Member_CreativeLinkComponent.IsAvailable() || !UFortCreativeVolumeLinkComponent::HasLinkedVolume()
        || !FindStaticFunction_OnRep_SettingsVolume())
    {
        UE_LOG(LogFortCreative, Log, TEXT("Hook AFortMinigameSettingsBuilding::BeginPlay: not needed, this build's machine has no SettingsVolume"));
        return;
    }
    const std::vector<uintptr_t> Refs = Finder::StringRefs(L"AFortMinigameSettingsBuilding::BeginPlay: FullName[%s]");
    const uintptr_t BeginPlay = Refs.empty() ? 0 : Finder::FunctionStart(Refs.front());
    UObject* const Default = Class->GetDefaultObject(false);
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    int32_t BeginPlayIndex = -1;
    for (int32_t Index = 1; BeginPlay && VTable && Index < 0x200; ++Index)
    {
        if (reinterpret_cast<uintptr_t>(VTable[Index]) == BeginPlay)
        {
            BeginPlayIndex = Index;
            break;
        }
    }
    if (BeginPlayIndex < 0)
    {
        UE_LOG(LogFortCreative, Error, TEXT("Finder: AFortMinigameSettingsBuilding::BeginPlay not found (%llu refs to its log line, body 0x%llX), so no island's GAME tab gets its machine"),
            Refs.size(), BeginPlay ? BeginPlay - Finder::ImageBase() : 0);
        return;
    }

    AFortVolume::FindAddActor();
    void* const Original = VTable[BeginPlayIndex];
    BeginPlayOG = reinterpret_cast<decltype(BeginPlayOG)>(Original);
    TSet<void**> Swapped;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UObject* const ClassDefault = It->IsChildOf(Class) ? It->GetDefaultObject(false) : nullptr;
        void** const ClassVTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (ClassVTable && !Swapped.Contains(ClassVTable) && ClassVTable[BeginPlayIndex] == Original)
        {
            Hooks::SwapVTable(L"AFortMinigameSettingsBuilding::BeginPlay", ClassVTable, BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK));
            Swapped.Add(ClassVTable);
        }
    }
    UE_LOG(LogFortCreative, Log, TEXT("Finder: AFortMinigameSettingsBuilding::BeginPlay (slot 0x%X, 0x%llX) sets no SettingsVolume, restored in %d vtables"),
        BeginPlayIndex, BeginPlay - Finder::ImageBase(), Swapped.Num());
#endif
}

void AFortMinigameSettingsBuilding::BeginPlayHK(AFortMinigameSettingsBuilding* This)
{
#if WITH_SERVER_CODE
    // SpawnForVolume's machine, whose SettingsVolume is already set. Before 12.61 GetVolumeForActor doesn't ask an AInfo for it
    // (10.40 0x142ACC0, 12.00 0x1A92960): only the volume's list or the actor's bounds, which a machine without a primitive has
    // at the world's origin, the hub. The record's spawner lists its actors as it spawns them (10.40 0x1747B40, AddActor
    // before the machine's BeginPlay), so this one is listed here, before its link looks for its volume.
    if (AFortVolume* const PresetVolume = This->SettingsVolume)
    {
        AFortVolumeManager* const Manager = AFortVolumeManager::Get(PresetVolume);
        if (Manager && Manager->GetVolumeForActor(This) != PresetVolume)
        {
            PresetVolume->AddActor(This);
        }
    }
#endif
    BeginPlayOG(This);
#if WITH_SERVER_CODE
    UFortCreativeVolumeLinkComponent* const Link = This->CreativeLinkComponent;
    AFortVolume* const Volume = Link ? static_cast<AFortVolume*>(Link->LinkedVolume) : nullptr;
    if (!Volume)
    {
        return;
    }
    if (This->SettingsVolume != Volume)
    {
        // For the clients only: their OnRep also binds the minigame's start/end to the volume's state (0x1991590), which
        // the server's own minigame flow sets.
        This->SettingsVolume = Volume;
        This->ForceNetUpdate();
    }
    // 10.40+ (#879): SettingsVolume is the machine's IFortVolumeAccessor volume, so only now does its options' BeginPlay
    // getter find the island's list. Their BeginPlay ran inside BeginPlayOG without one and skipped their target; the
    // island record's PostFinishSpawning, which comes after, then puts the saved values into the machine.
    for (UActorComponent* Component : This->GetComponentsByClass(UFortActorOptionsComponent::StaticClass()))
    {
        static_cast<UFortActorOptionsComponent*>(Component)->InitializeBaseTarget();
    }
#endif
}
