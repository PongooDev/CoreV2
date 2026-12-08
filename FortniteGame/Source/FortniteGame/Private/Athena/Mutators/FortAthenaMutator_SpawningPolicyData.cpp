#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_SpawningPolicyData.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/AI/FortAthenaAIBotCustomizationData.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Engine/AssetManager.h"
#include "Engine/DataTable.h"
#include "Engine/Engine.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Finder.h"
#include "GameFramework/Pawn.h"
#include "Hooks.h"
#include "Log.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

namespace
{
    // The object a cosmetic table row names, loaded: the asset manager's path for the id (UAssetManager::GetPrimaryAssetPath
    // through UKismetSystemLibrary::GetSoftObjectReferenceFromPrimaryAssetId), else its listed asset of that primary
    // asset type and name (the rows say "AthenaCharacter:cid_565_athena_commando_f_rockclimber"; names compare without
    // case).
    UObject* LoadPrimaryAsset(const FPrimaryAssetId& AssetId)
    {
        if (AssetId.IsValid())
        {
            const FString AssetPath = UKismetSystemLibrary::GetSoftObjectReferenceFromPrimaryAssetId(AssetId);
            if (UObject* Loaded = AssetPath.Len() > 0 ? LoadObject<UObject>(nullptr, *AssetPath) : nullptr)
            {
                return Loaded;
            }
        }
        // Asset names are unique across the cosmetic types (CID_, Pickaxe_ID_, Glider_ID_...), so one map holds every
        // listed type's.
        static TArray<FName> ListedTypes;
        static TMap<FName, FName> Paths;
        if (!AssetId.IsValid())
        {
            return nullptr;
        }
        bool bListed = false;
        for (int32_t Index = 0; Index < ListedTypes.Num() && !bListed; ++Index)
        {
            bListed = ListedTypes[Index] == AssetId.PrimaryAssetType.Name;
        }
        if (!bListed)
        {
            ListedTypes.Add(AssetId.PrimaryAssetType.Name);
            UAssetManager* AssetManager = GEngine ? static_cast<UAssetManager*>(GEngine->AssetManager) : nullptr;
            TArray<FAssetData> AssetDataList;
            if (AssetManager && AssetManager->GetPrimaryAssetDataList(AssetId.PrimaryAssetType.Name, AssetDataList))
            {
                for (int32_t Index = 0; Index < AssetDataList.Num(); ++Index)
                {
                    Paths.Add(AssetDataList[Index].AssetName, AssetDataList[Index].ObjectPath);
                }
            }
        }
        const FName* Path = Paths.Find(AssetId.PrimaryAssetName);
        return Path ? LoadObject<UObject>(nullptr, *Path->ToString()) : nullptr;
    }

    // One row of a cosmetic table (FFortBotCosmeticItemDataTableRow), drawn by its Weight, loaded; null when the table
    // has no row with weight or its asset doesn't load.
    UObject* PickWeightedCosmetic(const TAssetPtr<UObject>& TableAsset)
    {
        UDataTable* Table = Cast<UDataTable>(TableAsset.LoadSynchronous());
        if (!Table)
        {
            return nullptr;
        }
        float TotalWeight = 0.0f;
        for (auto& Pair : Table->GetRowMap())
        {
            TotalWeight += FMath::Max(reinterpret_cast<const FFortBotCosmeticItemDataTableRow*>(Pair.Value)->Weight, 0.0f);
        }
        if (TotalWeight <= 0.0f)
        {
            return nullptr;
        }
        float Draw = FMath::FRand() * TotalWeight;
        const FFortBotCosmeticItemDataTableRow* Picked = nullptr;
        for (auto& Pair : Table->GetRowMap())
        {
            const FFortBotCosmeticItemDataTableRow* Row = reinterpret_cast<const FFortBotCosmeticItemDataTableRow*>(Pair.Value);
            const float Weight = FMath::Max(Row->Weight, 0.0f);
            if (Weight <= 0.0f)
            {
                continue;
            }
            Picked = Row;
            if ((Draw -= Weight) < 0.0f)
            {
                break;
            }
        }
        return Picked ? LoadPrimaryAsset(Picked->PrimaryAssetId) : nullptr;
    }

    // Up to Count distinct rows of a cosmetic table, each drawn by its Weight from the rows not yet drawn, loaded.
    // OutWeightedRows: the table's rows with weight, -1 when the table didn't load.
    TArray<UObject*> PickWeightedCosmetics(const TAssetPtr<UObject>& TableAsset, int32_t Count, int32_t& OutWeightedRows)
    {
        TArray<UObject*> Picked;
        OutWeightedRows = -1;
        UDataTable* Table = Count > 0 ? Cast<UDataTable>(TableAsset.LoadSynchronous()) : nullptr;
        if (!Table)
        {
            return Picked;
        }
        TArray<const FFortBotCosmeticItemDataTableRow*> Rows;
        float TotalWeight = 0.0f;
        for (auto& Pair : Table->GetRowMap())
        {
            const FFortBotCosmeticItemDataTableRow* Row = reinterpret_cast<const FFortBotCosmeticItemDataTableRow*>(Pair.Value);
            if (Row->Weight > 0.0f)
            {
                Rows.Add(Row);
                TotalWeight += Row->Weight;
            }
        }
        OutWeightedRows = Rows.Num();
        while (Picked.Num() < Count && Rows.Num() > 0 && TotalWeight > 0.0f)
        {
            float Draw = FMath::FRand() * TotalWeight;
            int32_t Index = Rows.Num() - 1;
            for (int32_t RowIndex = 0; RowIndex < Rows.Num(); ++RowIndex)
            {
                if ((Draw -= Rows[RowIndex]->Weight) < 0.0f)
                {
                    Index = RowIndex;
                    break;
                }
            }
            const FFortBotCosmeticItemDataTableRow* Row = Rows[Index];
            TotalWeight -= Row->Weight;
            Rows.RemoveAt(Index);
            if (UObject* Asset = LoadPrimaryAsset(Row->PrimaryAssetId))
            {
                Picked.Add(Asset);
            }
        }
        return Picked;
    }
}

int32_t UFortAthenaMutator_PlayerBotSpawningPolicyData::GetEmotesMaxCount() const
{
    // The emote skill set among SkillSets (BP_PhoebeSpawningItemData's FortAthenaAIBotEmoteSkillSet_0: EmotesMaxCount on
    // Phoebe_SkillSets' Phoebe.Skill.emotes.MaxCount, 30 at every skill), at the item's skill as the bot's digested skill
    // sets take it. -1 without one.
    static UClass* const EmoteSkillSetClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotEmoteSkillSet");
    if (!EmoteSkillSetClass || !Member_SkillSets.IsAvailable())
    {
        return -1;
    }
    static UProperty* const MaxCountProperty = EmoteSkillSetClass->FindPropertyByName(FName(L"EmotesMaxCount", FNAME_Find));
    const TArray<UObject*>& ItemSkillSets = SkillSets;
    for (UObject* SkillSet : ItemSkillSets)
    {
        if (SkillSet && MaxCountProperty && SkillSet->IsA(EmoteSkillSetClass))
        {
            const FScalableFloat* MaxCount = MaxCountProperty->ContainerPtrToValuePtr<FScalableFloat>(SkillSet);
            return FMath::Max(static_cast<int32_t>(MaxCount->GetValueAtLevel(Member_Skill.IsAvailable() ? Skill : 0.0f)), 0);
        }
    }
    return -1;
}

bool UFortAthenaAIBotCosmeticLibraryData::PickRandomCosmeticLoadout(FFortAthenaLoadout& OutLoadout) const
{
#if WITH_SERVER_CODE
    if (!StaticClass() || !FFortBotCosmeticItemDataTableRow::StaticStruct())
    {
        return false;
    }
    UAthenaCharacterItemDefinition* Character = Cast<UAthenaCharacterItemDefinition>(PickWeightedCosmetic(CharactersDataTable));
    UAthenaPickaxeItemDefinition* Pickaxe = Cast<UAthenaPickaxeItemDefinition>(PickWeightedCosmetic(PickaxesDataTable));
    if (Character)
    {
        OutLoadout.Character = Character;
    }
    if (Pickaxe)
    {
        OutLoadout.Pickaxe = Pickaxe;
    }
    if (FFortAthenaLoadout::HasGlider())
    {
        if (UAthenaGliderItemDefinition* Glider = Cast<UAthenaGliderItemDefinition>(PickWeightedCosmetic(GlidersDataTable)))
        {
            OutLoadout.Glider = Glider;
        }
    }
    if (FFortAthenaLoadout::HasSkyDiveContrail())
    {
        if (UObject* Contrail = PickWeightedCosmetic(SkyDiveContrailsDataTable))
        {
            OutLoadout.SkyDiveContrail = Contrail;
        }
    }
    if (FFortAthenaLoadout::HasBackpack())
    {
        if (UObject* Backpack = PickWeightedCosmetic(BackpacksDataTable))
        {
            OutLoadout.Backpack = Backpack;
        }
    }
    return Character || Pickaxe;
#else
    return false;
#endif
}

bool UFortAthenaAIBotCosmeticLibraryData::PickPredefinedCosmeticSet(const FGameplayTag& SetTag, FFortAthenaLoadout& OutLoadout) const
{
#if WITH_SERVER_CODE
    if (!SetTag.IsValid() || !Member_PredefineSetsDataTable.IsAvailable() || !FFortBotCosmeticItemSetDataTableRow::StaticStruct())
    {
        return false;
    }
    UDataTable* Table = Cast<UDataTable>(PredefineSetsDataTable.LoadSynchronous());
    if (!Table)
    {
        return false;
    }
    // The tag or one of its parents (FGameplayTag::MatchesTag): BP_MANG_Spawner's faction tags name the rows exactly.
    const FString Wanted = SetTag.TagName.ToString();
    TArray<const FFortBotCosmeticItemSetDataTableRow*> Rows;
    float TotalWeight = 0.0f;
    for (auto& Pair : Table->GetRowMap())
    {
        const FFortBotCosmeticItemSetDataTableRow* Row = reinterpret_cast<const FFortBotCosmeticItemSetDataTableRow*>(Pair.Value);
        const FGameplayTag& RowTag = Row->SetTag;
        if (Row->Weight <= 0.0f || !RowTag.IsValid())
        {
            continue;
        }
        if (RowTag == SetTag || Wanted.StartsWith(*(RowTag.TagName.ToString() + L"."), ESearchCase::IgnoreCase))
        {
            Rows.Add(Row);
            TotalWeight += Row->Weight;
        }
    }
    const FFortBotCosmeticItemSetDataTableRow* Picked = nullptr;
    float Draw = FMath::FRand() * TotalWeight;
    for (const FFortBotCosmeticItemSetDataTableRow* Row : Rows)
    {
        Picked = Row;
        if ((Draw -= Row->Weight) < 0.0f)
        {
            break;
        }
    }
    UAthenaCharacterItemDefinition* Character = Picked ? Cast<UAthenaCharacterItemDefinition>(LoadPrimaryAsset(Picked->CharacterAssetId)) : nullptr;
    if (!Character)
    {
        return false;
    }
    OutLoadout.Character = Character;
    if (UAthenaPickaxeItemDefinition* Pickaxe = Cast<UAthenaPickaxeItemDefinition>(LoadPrimaryAsset(Picked->PickaxeAssetId)))
    {
        OutLoadout.Pickaxe = Pickaxe;
    }
    if (FFortAthenaLoadout::HasGlider())
    {
        if (UAthenaGliderItemDefinition* Glider = Cast<UAthenaGliderItemDefinition>(LoadPrimaryAsset(Picked->GliderAssetId)))
        {
            OutLoadout.Glider = Glider;
        }
    }
    if (FFortAthenaLoadout::HasSkyDiveContrail())
    {
        if (UObject* Contrail = LoadPrimaryAsset(Picked->SkyDiveContrailAssetId))
        {
            OutLoadout.SkyDiveContrail = Contrail;
        }
    }
    if (FFortAthenaLoadout::HasBackpack())
    {
        if (UObject* Backpack = LoadPrimaryAsset(Picked->BackpackAssetId))
        {
            OutLoadout.Backpack = Backpack;
        }
    }
    return true;
#else
    return false;
#endif
}

bool UFortAthenaMutator_PlayerBotSpawningPolicyData::GetRandomCosmeticLoadout(FFortAthenaLoadout& OutLoadout) const
{
#if WITH_SERVER_CODE
    if (!HasCosmeticCustomization() || !UFortAthenaAIBotCosmeticData::StaticClass() || !UFortAthenaAIBotCosmeticLibraryData::StaticClass() || !FFortBotCosmeticItemDataTableRow::StaticStruct())
    {
        return false;
    }
    UFortAthenaAIBotCosmeticData* CosmeticData = Cast<UFortAthenaAIBotCosmeticData>(CosmeticCustomizationData.LoadSynchronous());
    if (!CosmeticData)
    {
        return false;
    }

    // The library: CosmeticLibraryWeight at each library's index (11.00's phoebe_cosmetic_data: Basic 95, Default 5,
    // Promoted 0).
    const TArray<TAssetPtr<UObject>>& Libraries = CosmeticData->CosmeticLibraries;
    TArray<float> Weights;
    float TotalWeight = 0.0f;
    for (int32_t Index = 0; Index < Libraries.Num(); ++Index)
    {
        const float Weight = FMath::Max(CosmeticLibraryWeight.GetValueAtLevel(static_cast<float>(Index)), 0.0f);
        Weights.Add(Weight);
        TotalWeight += Weight;
    }
    int32_t LibraryIndex = -1;
    float Draw = FMath::FRand() * TotalWeight;
    for (int32_t Index = 0; TotalWeight > 0.0f && Index < Weights.Num(); ++Index)
    {
        if (Weights[Index] > 0.0f)
        {
            LibraryIndex = Index;
            if ((Draw -= Weights[Index]) < 0.0f)
            {
                break;
            }
        }
    }
    UFortAthenaAIBotCosmeticLibraryData* Library = LibraryIndex >= 0 ? Cast<UFortAthenaAIBotCosmeticLibraryData>(SoftElementAt(Libraries, LibraryIndex).LoadSynchronous()) : nullptr;
    if (!Library)
    {
        return false;
    }

    const bool bPicked = Library->PickRandomCosmeticLoadout(OutLoadout);
    static UClass* const DanceClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.AthenaDanceItemDefinition");
    if (FFortAthenaLoadout::HasDances() && Member_EmotesDataTable.IsAvailable() && DanceClass)
    {
        const int32_t MaxCount = GetEmotesMaxCount();
        // Without an emote skill set, every row (Pheobe_Cosmetic_Emotes has fewer than EmotesMaxCount's 30).
        int32_t WeightedRows = -1;
        const TArray<UObject*> Emotes = PickWeightedCosmetics(EmotesDataTable, MaxCount >= 0 ? MaxCount : 0x7FFFFFFF, WeightedRows);
        TArray<UObject*>& Dances = OutLoadout.Dances;
        Dances.Reset();
        for (UObject* Emote : Emotes)
        {
            if (Emote->IsA(DanceClass))
            {
                Dances.Add(Emote);
            }
        }
        static bool bLoggedEmotes = false;
        if (!bLoggedEmotes)
        {
            bLoggedEmotes = true;
            const TAssetPtr<UObject>& Table = EmotesDataTable;
            Log::Info(L"Phoebe: {}'s emotes from {}: {} row(s) with weight, {} drawn and loaded, {} of them dances (EmotesMaxCount {})", GetName().ToStdString(),
                Table.ToStringReference().ToString().ToStdString(), WeightedRows, Emotes.Num(), Dances.Num(), MaxCount);
        }
    }
    return bPicked;
#else
    return false;
#endif
}

void UFortAthenaMutator_PlayerBotSpawningPolicyData::PickCosmeticLoadoutFor(AActor* SpawnedActor) const
{
#if WITH_SERVER_CODE
    // The bot's controller possessed the pawn as it spawned; the configure step in the build's body then copies
    // nothing (its loadout argument is null) and works from CosmeticLoadoutBC as it is, so the pick goes there.
    APawn* Pawn = Cast<APawn>(reinterpret_cast<UObject*>(SpawnedActor));
    AFortAthenaAIBotController* BotController = Pawn ? Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(static_cast<AController*>(Pawn->Controller))) : nullptr;
    if (!BotController || !AFortAthenaAIBotController::HasStartupInventory())
    {
        return;
    }
    FFortAthenaLoadout& Loadout = BotController->CosmeticLoadoutBC;
    const bool bPicked = GetRandomCosmeticLoadout(Loadout);
    static int32_t Logged = 0;
    if (Logged < 3)
    {
        ++Logged;
        UObject* Character = reinterpret_cast<UObject*>(Loadout.Character);
        UObject* Pickaxe = reinterpret_cast<UObject*>(Loadout.Pickaxe);
        Log::Info(L"Phoebe: {} {} its look from {}: {}, {}, {} emote(s) (EmotesMaxCount {})", reinterpret_cast<UObject*>(BotController)->GetName().ToStdString(), bPicked ? L"picked" : L"couldn't pick",
            GetName().ToStdString(), Character ? Character->GetName().ToStdString() : L"no character", Pickaxe ? Pickaxe->GetName().ToStdString() : L"no pickaxe",
            FFortAthenaLoadout::HasDances() ? Loadout.Dances.Num() : -1, GetEmotesMaxCount());
    }
#endif
}

void UFortAthenaMutator_PlayerBotSpawningPolicyData::PostActorSpawn(AActor* SpawnedActor, AFortAthenaMutator_SpawningPolicyBase* SpawningPolicy)
{
#if WITH_SERVER_CODE
    PickCosmeticLoadoutFor(SpawnedActor);
    PostActorSpawnOG(this, SpawnedActor, SpawningPolicy);
#endif
}

void UFortAthenaMutator_PlayerBotSpawningPolicyData::PostActorSpawnHK(UFortAthenaMutator_PlayerBotSpawningPolicyData* This, AActor* SpawnedActor, AFortAthenaMutator_SpawningPolicyBase* SpawningPolicy)
{
    This->PostActorSpawn(SpawnedActor, SpawningPolicy);
}

void UFortAthenaMutator_PlayerBotSpawningPolicyData::HookVTables()
{
    // 11.00+ only: earlier items have no cosmetic data, and 10.40 and earlier run Core's bot backport.
    if (!HasCosmeticCustomization() || !AFortAthenaAIBotController::HasStartupInventory())
    {
        return;
    }
    UObject* Default = StaticClass()->GetDefaultObject(false);
    void** VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    const int32_t Index = VTable ? Finder::PlayerBotPostActorSpawnIndex(Member_Skill.GetOffsetChecked(), Member_StartupInventory.GetOffsetChecked()) : -1;
    if (Index < 0)
    {
        return;
    }
    Hooks::SwapVTable(L"UFortAthenaMutator_PlayerBotSpawningPolicyData::PostActorSpawn", VTable, Index, reinterpret_cast<void*>(&PostActorSpawnHK), reinterpret_cast<void**>(&PostActorSpawnOG));
    UBotELOSpawningInfo::HookVTable(Index);
    if (uint8_t* Call = Finder::BotControllerSetStartupInventoryCall(reinterpret_cast<uintptr_t>(PostActorSpawnOG), AFortAthenaAIBotController::StartupInventoryOffset()))
    {
        AFortAthenaAIBotController::HookCallSite(Call);
    }
}

void UBotELOSpawningInfo::PostActorSpawn(AActor* SpawnedActor, AFortAthenaMutator_SpawningPolicyBase* SpawningPolicy)
{
#if WITH_SERVER_CODE
    if (UFortAthenaMutator_PlayerBotSpawningPolicyData* Item = BotSpawningDataInfo)
    {
        Item->PickCosmeticLoadoutFor(SpawnedActor);
    }
    PostActorSpawnOG(this, SpawnedActor, SpawningPolicy);
#endif
}

void UBotELOSpawningInfo::PostActorSpawnHK(UBotELOSpawningInfo* This, AActor* SpawnedActor, AFortAthenaMutator_SpawningPolicyBase* SpawningPolicy)
{
    This->PostActorSpawn(SpawnedActor, SpawningPolicy);
}

void UBotELOSpawningInfo::HookVTable(int32_t Index)
{
    if (!IsAvailable() || Index < 0)
    {
        return;
    }
    UObject* Default = StaticClass()->GetDefaultObject(false);
    void** VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    const uintptr_t Own = VTable ? reinterpret_cast<uintptr_t>(VTable[Index]) : 0;
    // CL-9562734 0x13FD660: mov rcx, [rcx+0A8h] (BotSpawningDataInfo); movss xmm2, [rdi+0B0h]; call the item's helper.
    if (!Own || !Finder::ReadsMemberAt(Own, BotSpawningDataInfoOffset()) || !Finder::ReadsMemberAt(Own, BotSpawningDataInfoOffset() + 8))
    {
        Log::Info(L"Finder: UBotELOSpawningInfo::PostActorSpawn isn't slot 0x{:X} (it doesn't read BotSpawningDataInfo and its skill)", Index);
        return;
    }
    Log::Info(L"Finder: UBotELOSpawningInfo::PostActorSpawn is slot 0x{:X} (0x{:X})", Index, Own - Finder::ImageBase());
    Hooks::SwapVTable(L"UBotELOSpawningInfo::PostActorSpawn", VTable, Index, reinterpret_cast<void*>(&PostActorSpawnHK), reinterpret_cast<void**>(&PostActorSpawnOG));
}
