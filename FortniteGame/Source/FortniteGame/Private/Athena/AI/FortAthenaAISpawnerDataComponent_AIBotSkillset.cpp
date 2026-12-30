#include "pch.h"
#include "Athena/AI/FortAthenaAISpawnerDataComponent_AIBotSkillset.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/Mutators/FortAthenaMutator_Bots.h"
#include "Engine/DataTable.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Pawn.h"
#include "HAL/IConsoleManager.h"
#include "Hooks.h"
#include "Misc/Optional.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogAthenaBots, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogAthenaBots)

static TOptional<float> FindSkillForMMR(UObject* Component, int32_t MMR);

void UFortAthenaAISpawnerDataComponent_AIBotSkillset::OnSpawned(APawn& PawnAI) const
{
#if WITH_SERVER_CODE
    AFortAthenaAIBotController* const Controller = Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(static_cast<AController*>(PawnAI.Controller)));
    if (!Controller)
    {
        UE_LOG(LogAthenaBots, Warning, TEXT("UFortAthenaAISpawnerDataComponent_SkillsetBase::OnSpawned on Pawn=%s can't apply skill sets on non character AI controller."),
            *reinterpret_cast<const UObject*>(&PawnAI)->GetName());
        return;
    }
    UObject* const This = const_cast<UFortAthenaAISpawnerDataComponent_AIBotSkillset*>(this);
    Reflection::FParams SkillSetsParams(FindStaticFunction_GetSkillSets(), true);
    const TArray<UClass*>* const SkillSets = SkillSetsParams.Call(This) ? SkillSetsParams.Get<TArray<UClass*>>(L"ReturnValue") : nullptr;
    if (!SkillSets)
    {
        return;
    }
    Reflection::FParams UseMMRParams(FindStaticFunction_ShouldUseMatchMMRToOverrideSkillLevel(), true);
    const bool bUseMatchMMR = UseMMRParams.Call(This) && UseMMRParams.Take<bool>(L"ReturnValue");
    UWorld* const World = bUseMatchMMR ? PawnAI.GetWorld() : nullptr;
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const UFortPlaylistAthena* const Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    // The match's average MMR (13.40 0x20168E0) is Phoebe.OverrideMMRValue under Phoebe.OverrideMMR, which
    // AFortAthenaMutator_Bots::ApplyMatchAverageMMR sets; the rest of it is stripped to -99999. Without it the component's
    // own skill stands.
    IConsoleVariable* OverrideMMR = nullptr;
    IConsoleVariable* OverrideMMRValue = Playlist && Playlist->UsesPlayerRating() ? AFortAthenaMutator_Bots::FindOverrideMMRValue(&OverrideMMR) : nullptr;
    if (OverrideMMRValue && OverrideMMR->GetInt() == 0)
    {
        OverrideMMRValue = nullptr;
    }
    float Skill = -1.0f;
    if (OverrideMMRValue)
    {
        const TOptional<float> BracketSkill = FindSkillForMMR(This, OverrideMMRValue->GetInt());
        Skill = BracketSkill.IsSet() ? BracketSkill.GetValue() : static_cast<float>(OverrideMMRValue->GetInt());
    }
    else
    {
        Reflection::FParams SkillParams(FindStaticFunction_GetSkill(), true);
        Skill = SkillParams.Call(This) ? SkillParams.Take<float>(L"ReturnValue") : -1.0f;
    }
    Controller->InitializeSkills(Skill != -1.0f ? &Skill : nullptr, SkillSets);
    static int32_t Logged = 0;
    if (Logged < 5)
    {
        ++Logged;
        UE_LOG(LogAthenaBots, Log, TEXT("UFortAthenaAISpawnerDataComponent_SkillsetBase::OnSpawned on Pawn=%s Controller=%s applying %d skill set(s) with Skill=%f %s"),
            *reinterpret_cast<const UObject*>(&PawnAI)->GetName(), *reinterpret_cast<UObject*>(Controller)->GetName(), SkillSets->Num(), Skill,
            OverrideMMRValue ? L"(the match's average MMR)" : L"(its spawner data's)");
    }
#endif
}

// The skill of the MMR's bracket in the component's OverrideSkillLevelMMRTable (FMMRSpawningBracketNPCDataTableRow; 14.00's
// GasketMMRSpawning: 1100 up to 1000, 1250 up to 1599, 1400 above). 🟡 The property is new in 14.00, whose body is
// stripped, so 13.40's has no such step (it takes the MMR itself as the skill, as here without a table).
static TOptional<float> FindSkillForMMR(UObject* Component, int32_t MMR)
{
    UProperty* const TableProperty = Component->GetClass()->FindPropertyByName(FName(L"OverrideSkillLevelMMRTable", FNAME_Find));
    const FSoftObjectPtr* const TablePtr = TableProperty ? TableProperty->ContainerPtrToValuePtr<FSoftObjectPtr>(Component) : nullptr;
    const FString TablePath = TablePtr && TablePtr->ObjectID.AssetPathName != FName() ? TablePtr->ObjectID.AssetPathName.ToString() : FString();
    UDataTable* const Table = TablePath.Len() > 0 ? LoadObject<UDataTable>(nullptr, *TablePath, nullptr, LOAD_NoWarn | LOAD_Quiet) : nullptr;
    UScriptStruct* const RowStruct = Table ? static_cast<UScriptStruct*>(Table->RowStruct) : nullptr;
    UProperty* const LowProperty = RowStruct ? RowStruct->FindPropertyByName(FName(L"MMRBracketLow", FNAME_Find)) : nullptr;
    UProperty* const HighProperty = LowProperty ? RowStruct->FindPropertyByName(FName(L"MMRBracketHigh", FNAME_Find)) : nullptr;
    UProperty* const SkillProperty = HighProperty ? RowStruct->FindPropertyByName(FName(L"Skill", FNAME_Find)) : nullptr;
    if (!SkillProperty)
    {
        return TOptional<float>();
    }
    for (const auto& [RowName, Row] : Table->GetRowMap())
    {
        if (Row && MMR >= *LowProperty->ContainerPtrToValuePtr<int32_t>(Row) && MMR <= *HighProperty->ContainerPtrToValuePtr<int32_t>(Row))
        {
            return *SkillProperty->ContainerPtrToValuePtr<float>(Row);
        }
    }
    return TOptional<float>();
}

void UFortAthenaAISpawnerDataComponent_AIBotSkillset::OnSpawnedHK(const UFortAthenaAISpawnerDataComponent_AIBotSkillset* This, APawn& PawnAI)
{
    This->OnSpawned(PawnAI);
}

void UFortAthenaAISpawnerDataComponent_AIBotSkillset::HookVTables()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked || !StaticClass() || !FindStaticFunction_GetSkillSets() || !FindStaticFunction_GetSkill() || !FindStaticFunction_ShouldUseMatchMMRToOverrideSkillLevel())
    {
        return;
    }
    bHooked = true;
    const auto VTableOf = [](UClass* Class) -> void**
    {
        UObject* const Default = Class ? Class->GetDefaultObject(false) : nullptr;
        return Default ? *reinterpret_cast<void***>(Default) : nullptr;
    };
    const auto IsStub = [](void* const* VTable, int32_t Index) { return Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])); };
    void** const VTable = VTableOf(StaticClass());
    void** const BaseVTable = VTableOf(FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAISpawnerDataComponent"));
    static const wchar_t* const SiblingPaths[] = {
        L"/Script/FortniteGame.FortAthenaAISpawnerDataComponent_BehaviorBase",
        L"/Script/FortniteGame.FortAthenaAISpawnerDataComponent_CosmeticBase",
        L"/Script/FortniteGame.FortAthenaAISpawnerDataComponent_InventoryBase",
    };
    // OnSpawned is the base class's one empty slot that all of these siblings fill (13.40 0x4C, 14.00 0x4D). The base
    // class's own slots end before the first of UFortAthenaAISpawnerDataComponent_SkillsetBase's, GetSkillSets'.
    const int32_t End = Finder::ImplementationIndex(FindStaticFunction_GetSkillSets());
    int32_t OnSpawnedIndex = -1;
    int32_t Found = 0;
    // 15.20 gives the inventory (0x2024AE0) a virtual of its own right after OnSpawned (0x50), so there the first two
    // siblings say which slot is OnSpawned (0x4F).
    for (int32_t Siblings = 3; Siblings >= 2 && Found == 0; --Siblings)
    {
        for (int32_t Index = 0; VTable && BaseVTable && Index < End; ++Index)
        {
            bool bFilled = IsStub(BaseVTable, Index);
            for (int32_t SiblingIndex = 0; SiblingIndex < Siblings; ++SiblingIndex)
            {
                void** const Sibling = bFilled ? VTableOf(FindObject<UClass>(nullptr, SiblingPaths[SiblingIndex])) : nullptr;
                bFilled = Sibling && Sibling[Index] != BaseVTable[Index] && !IsStub(Sibling, Index);
            }
            if (bFilled)
            {
                OnSpawnedIndex = Index;
                ++Found;
            }
        }
    }
    const bool bStripped = Found == 1 && IsStub(VTable, OnSpawnedIndex);
    UE_LOG(LogAthenaBots, Log, TEXT("Finder: UFortAthenaAISpawnerDataComponent_AIBotSkillset::OnSpawned is slot 0x%X, %d candidate(s) (%s)"), OnSpawnedIndex, Found,
        bStripped ? L"stripped, restored" : L"not the stub, left as it is");
    if (!bStripped || !Finder::ResolveBotInitializeSkillsLive(AFortAthenaAIBotController::SkillOffset()))
    {
        return;
    }
    void* const Stripped = VTable[OnSpawnedIndex];
    // The Blueprint components share their native parent's vtable.
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* const Class = *It;
        void** const ClassVTable = Class->IsChildOf(StaticClass()) ? VTableOf(Class) : nullptr;
        if (ClassVTable && ClassVTable[OnSpawnedIndex] == Stripped)
        {
            Hooks::SwapVTable(L"UFortAthenaAISpawnerDataComponent_AIBotSkillset::OnSpawned", ClassVTable, OnSpawnedIndex, reinterpret_cast<void*>(&OnSpawnedHK));
        }
    }
#endif
}
