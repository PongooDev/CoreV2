#include "pch.h"
#include "Weapons/FortWeapon.h"
#include "Abilities/FortGameplayAbility_RangedWeapon.h"
#include "Abilities/GameplayAbilityTargetTypes.h"
#include "Containers/Map.h"
#include "Engine/DataTable.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "HAL/UnrealMemory.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "Pawns/FortPlayerPawn.h"
#include "Templates/Casts.h"
#include "Templates/SharedPointer.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortWeapon, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortWeapon)

int32_t AFortWeaponRanged::GetMinHitsPerCartridge() const
{
    const UFortWeaponItemDefinition* const Definition = WeaponData;
    const FDataTableRowHandle* const StatHandle = Definition ? &static_cast<const FDataTableRowHandle&>(Definition->WeaponStatHandle) : nullptr;
    const UDataTable* const StatTable = StatHandle ? static_cast<UDataTable*>(StatHandle->DataTable) : nullptr;
    const FFortRangedWeaponStats* const Stats = StatTable && FFortRangedWeaponStats::StaticStruct() ? StatTable->FindRow<FFortRangedWeaponStats>(StatHandle->RowName, L"AFortWeaponRanged::GetMinHitsPerCartridge", false) : nullptr;
    if (!Stats)
    {
        return 1;
    }
    static IConsoleVariable* const NumberOfMinHits = Natives::IConsoleManager_Singleton ? IConsoleManager::Get().FindConsoleVariable(L"Weapon.NumberOfMinHitsForShotguns") : nullptr;
    const int32_t MinHits = FFortRangedWeaponStats::HasMinHitsPerCartridge() ? Stats->MinHitsPerCartridge : NumberOfMinHits ? NumberOfMinHits->GetInt() : 1;
    return FMath::Min(MinHits, static_cast<int32_t>(Stats->BulletsPerCartridge));
}

// The FHitResult in a shot's target data, and what Core needs of it (Actor and BoneName aren't always 8-aligned).
struct FTargetDataHitLayout
{
    UScriptStruct* TargetDataStruct = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.FortGameplayAbilityTargetData_SingleTargetHit");
    UScriptStruct* HitStruct = nullptr;
    int32_t HitOffset = 0;
    int32_t ActorOffset = 0;
    int32_t BoneNameOffset = 0;
    int32_t CartridgeIDOffset = -1;

    FTargetDataHitLayout()
    {
        const UStructProperty* const Hit = TargetDataStruct ? static_cast<const UStructProperty*>(TargetDataStruct->FindPropertyByName(FName(L"HitResult", FNAME_Find))) : nullptr;
        UScriptStruct* const Struct = Hit ? Hit->Struct : nullptr;
        const UProperty* const Actor = Struct ? Struct->FindPropertyByName(FName(L"Actor", FNAME_Find)) : nullptr;
        const UProperty* const BoneName = Struct ? Struct->FindPropertyByName(FName(L"BoneName", FNAME_Find)) : nullptr;
        if (!Actor || Actor->ElementSize != sizeof(FWeakObjectPtr) || !BoneName || BoneName->ElementSize != sizeof(FName))
        {
            return;
        }
        HitStruct = Struct;
        HitOffset = Hit->GetOffset_ForInternal();
        ActorOffset = Actor->GetOffset_ForInternal();
        BoneNameOffset = BoneName->GetOffset_ForInternal();
        const UProperty* const CartridgeID = TargetDataStruct->FindPropertyByName(FName(L"CartridgeID", FNAME_Find));
        CartridgeIDOffset = CartridgeID && CartridgeID->ElementSize == sizeof(int32_t) ? CartridgeID->GetOffset_ForInternal() : -1;
    }

    AFortPlayerPawn* GetHitPlayer(const FGameplayAbilityTargetData* Data) const
    {
        FWeakObjectPtr Actor;
        FMemory::Memcpy(&Actor, reinterpret_cast<const uint8_t*>(Data) + HitOffset + ActorOffset, sizeof(Actor));
        return Cast<AFortPlayerPawn>(Actor.Get());
    }
};

// 21.40's body (0x14B355DA0, uncalled in the client builds): the hits each player took are counted, and copies of the first
// of them, with no bone (a body shot), make up what is missing. 21.40 takes the minimum from the weapon's stats; 15.x has
// Weapon.NumberOfMinHitsForShotguns.
void AFortWeaponRanged::AttemptShotgunFixupForMinNumberOfHits(FGameplayAbilityTargetDataHandle& ClientData)
{
#if WITH_SERVER_CODE
    static const FTargetDataHitLayout Layout;
    const int32_t MinHits = GetMinHitsPerCartridge();
    if (!Layout.HitStruct || MinHits <= 1)
    {
        return;
    }

    TMap<AFortPlayerPawn*, int32_t> NumberOfHitsPerPlayer;
    TMap<AFortPlayerPawn*, const FGameplayAbilityTargetData*> FirstHits;
    const int32_t NumHits = ClientData.Num();
    for (int32_t Index = 0; Index < NumHits; ++Index)
    {
        const FGameplayAbilityTargetData* const Data = ClientData.Get(Index);
        AFortPlayerPawn* const PlayerPawn = UFortGameplayAbility_RangedWeapon::AsSingleTargetHit(Data) ? Layout.GetHitPlayer(Data) : nullptr;
        if (PlayerPawn && ++NumberOfHitsPerPlayer.FindOrAdd(PlayerPawn) == 1)
        {
            FirstHits.Add(PlayerPawn, Data);
        }
    }

    for (const auto& [PlayerPawn, NumberOfHits] : NumberOfHitsPerPlayer)
    {
        const uint8_t* const FirstHit = reinterpret_cast<const uint8_t*>(*FirstHits.Find(PlayerPawn));
        for (int32_t Missing = MinHits - NumberOfHits; Missing > 0; --Missing)
        {
            const UScriptStruct* const Struct = Layout.TargetDataStruct;
            uint8_t* const NewHit = static_cast<uint8_t*>(FMemory::Malloc(Struct->GetStructureSize(), 16));
            FMemory::Memzero(NewHit, Struct->GetStructureSize());
            Struct->InitializeStruct(NewHit);
            Layout.HitStruct->CopyScriptStruct(NewHit + Layout.HitOffset, FirstHit + Layout.HitOffset);
            const FName NoBone;
            FMemory::Memcpy(NewHit + Layout.HitOffset + Layout.BoneNameOffset, &NoBone, sizeof(NoBone));
            if (Layout.CartridgeIDOffset >= 0)
            {
                *reinterpret_cast<int32_t*>(NewHit + Layout.CartridgeIDOffset) = FMath::Rand();
            }
            ClientData.Add(TSharedPtr<FGameplayAbilityTargetData>(reinterpret_cast<FGameplayAbilityTargetData*>(NewHit), [Struct](FGameplayAbilityTargetData* Data)
            {
                Struct->DestroyStruct(Data);
                FMemory::Free(Data);
            }));
        }
        if (NumberOfHits < MinHits)
        {
            UE_LOG(LogFortWeapon, Verbose, TEXT("%s: %d hits on %s count as %d"), *GetName(), NumberOfHits, *PlayerPawn->GetName(), MinHits);
        }
    }
#endif
}
