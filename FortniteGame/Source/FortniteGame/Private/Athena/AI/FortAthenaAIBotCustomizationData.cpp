#include "pch.h"
#include "Athena/AI/FortAthenaAIBotCustomizationData.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Cosmetics/GameDataCosmetics.h"
#include "FortAssetManager.h"
#include "Finder.h"
#include "GameFramework/Pawn.h"
#include "Hooks.h"
#include "Log.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogAthenaBots, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogAthenaBots)

void UFortAthenaAIBotCustomizationData::GetOverrideCosmeticLoadout(APawn* BotPawn, FFortAthenaLoadout& OutLoadout, const FFortAthenaAIBotRunTimeCustomizationData* RuntimeBotData) const
{
#if WITH_SERVER_CODE
    UScriptStruct* const LoadoutStruct = FFortAthenaLoadout::StaticStruct();
    if (!LoadoutStruct)
    {
        return;
    }
    // Core's: the library mode starts from CharacterCustomization's loadout too, so the slots the library has no table
    // for (Dances, MusicPack) keep the BotData's own; the library's picks replace the rest.
    UFortAthenaAIBotCharacterCustomization* Customization = Cast<UFortAthenaAIBotCharacterCustomization>(static_cast<UObject*>(CharacterCustomization));
    if (Customization)
    {
        LoadoutStruct->CopyScriptStruct(&OutLoadout, &Customization->CustomizationLoadout);
    }
    const bool bLibraryMode = HasCosmeticLibrary() && OverrideCosmeticMode == 1;
    UFortAthenaAIBotCosmeticLibraryData* Library = bLibraryMode ? Cast<UFortAthenaAIBotCosmeticLibraryData>(CosmeticCustomizationLibrary.LoadSynchronous()) : nullptr;
    // 12.00's henchmen: the spawner's faction tag picks a whole outfit from the library's predefined sets; their library
    // has no per-slot tables, so without it they kept CharacterCustomization's CID_556 default body.
    const FGameplayTag SetTag = RuntimeBotData ? RuntimeBotData->PredefinedCosmeticSetTag : FGameplayTag();
    const bool bPickedSet = Library && Library->PickPredefinedCosmeticSet(SetTag, OutLoadout);
    bool bPicked = bPickedSet || (Library && Library->PickRandomCosmeticLoadout(OutLoadout));
    // The per-slot tables are server-only (12.00's FrenchYedoc_Cosmetic_*_Default, the Battle Lab Bot Grenade's library,
    // are in no client pak): with them missing the bot kept CharacterCustomization's outfit (BD_FrenchYedoc_JW's CID_416)
    // and its SkinName name step called it after that outfit. Best guess at the library's Default tables: the game's own
    // default outfits, so the bot is a Recruit and the intact name step makes it "Recruit_<BotControllerUID>". A library
    // with only predefined sets (the henchmen's) has no CharactersDataTable and keeps CharacterCustomization's.
    const bool bLibraryCharacterMissing = !bPicked && Library && Library->CharactersDataTable.ToStringReference().IsValid();
    if (bLibraryCharacterMissing && UGameDataCosmetics::HasRandomCharacters())
    {
        UGameDataCosmetics* const GameDataCosmetics = UFortAssetManager::Get().GetGameDataCosmetics();
        const TArray<UAthenaCharacterItemDefinition*>* const Defaults = GameDataCosmetics ? &GameDataCosmetics->RandomCharacters : nullptr;
        if (Defaults && Defaults->Num() > 0)
        {
            if (UAthenaCharacterItemDefinition* const Default = (*Defaults)[FMath::Rand() % Defaults->Num()])
            {
                OutLoadout.Character = Default;
                bPicked = true;
            }
        }
    }

    // The configure step's copy of this loadout into the bot's CosmeticLoadoutBC (11.31 0x1296DF0, 11.50 0x134E300: the
    // loadout is only tested) is compiled out too, and the bot's hero, health and movement set come from
    // CosmeticLoadoutBC's character: without it a Bot Grenade's bot stood still with a default body (#982).
    AFortAthenaAIBotController* BotController = BotPawn ? Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(static_cast<AController*>(BotPawn->Controller))) : nullptr;
    if (BotController && AFortAthenaAIBotController::HasStartupInventory())
    {
        LoadoutStruct->CopyScriptStruct(&BotController->CosmeticLoadoutBC, &OutLoadout);
    }

    static int32_t Logged = 0;
    if (Logged < 6)
    {
        ++Logged;
        UObject* Character = reinterpret_cast<UObject*>(OutLoadout.Character);
        UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s gives %s its look (%s): %s%s"), *GetName(), BotController ? *reinterpret_cast<UObject*>(BotController)->GetName() : L"a pawn without a bot controller",
            bLibraryMode ? (bPickedSet ? L"its cosmetic library's set for the spawner's tag" : bLibraryCharacterMissing && bPicked ? L"its cosmetic library's tables aren't installed, a default outfit" : bPicked ? L"picked from its cosmetic library" : L"its cosmetic library picked nothing, its own loadout") : L"its own loadout",
            Character ? *Character->GetName() : L"no character", Customization ? L"" : L" (no CharacterCustomization)");
    }
#endif
}

void UFortAthenaAIBotCustomizationData::GetOverrideCosmeticLoadoutCall(const UFortAthenaAIBotCustomizationData* This, APawn* BotPawn, FFortAthenaLoadout* OutLoadout, const void* RuntimeBotData)
{
    if (This && OutLoadout && reinterpret_cast<const UObject*>(This)->IsA(StaticClass()))
    {
        static const bool bHasRuntimeBotData = FFortAthenaAIBotRunTimeCustomizationData::StaticStruct() != nullptr;
        This->GetOverrideCosmeticLoadout(BotPawn, *OutLoadout, bHasRuntimeBotData ? static_cast<const FFortAthenaAIBotRunTimeCustomizationData*>(RuntimeBotData) : nullptr);
    }
}

static void (*SpawnBotConfigureNative)(UObject*, APawn*, void*, FFortAthenaLoadout*, void*, void*, void*, void*, void*, void*, void*, void*, void*, void*, const void*,
    const UFortAthenaAIBotCustomizationData*) = nullptr;

void UFortAthenaAIBotCustomizationData::SpawnBotConfigureCall(UObject* BotManager, APawn* BotPawn, void* BehaviorTree, FFortAthenaLoadout* Loadout, void* A5, void* A6, void* A7, void* A8, void* A9, void* A10,
    void* A11, void* A12, void* A13, void* A14, const void* RuntimeBotData, const UFortAthenaAIBotCustomizationData* BotData)
{
    // Without its character the bot gets no hero, and so no health: 0 of 0, which no damage takes away (#1292, the tutorial's enemy).
    GetOverrideCosmeticLoadoutCall(BotData, BotPawn, Loadout, RuntimeBotData);
    SpawnBotConfigureNative(BotManager, BotPawn, BehaviorTree, Loadout, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14, RuntimeBotData, BotData);
}

void UFortAthenaAIBotCustomizationData::GetOverrideCosmeticLoadoutSpawnAICall(const UFortAthenaAIBotCustomizationData* This, APawn* BotPawn, FFortAthenaLoadout* OutLoadout, const void*)
{
    if (This && OutLoadout && reinterpret_cast<const UObject*>(This)->IsA(StaticClass()))
    {
        This->GetOverrideCosmeticLoadout(BotPawn, *OutLoadout, nullptr);
    }
}

void UFortAthenaAIBotCustomizationData::HookSpawnBotCall()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked || !IsAvailable() || !HasCharacterCustomization() || !UFortAthenaAIBotCharacterCustomization::StaticClass() || !FFortAthenaLoadout::StaticStruct())
    {
        return;
    }
    bHooked = true;
    if (uint8_t* const Call = Finder::SpawnBotCosmeticLoadoutCall(Member_bOverrideCharacterCustomization.GetFieldMask()))
    {
        Hooks::RedirectCall(L"UFortAthenaAIBotCustomizationData::GetOverrideCosmeticLoadout", Call, reinterpret_cast<void*>(&GetOverrideCosmeticLoadoutCall));
    }
    else if (uint8_t* const ConfigureCall = Finder::SpawnBotConfigureCall(Member_bOverrideCharacterCustomization.GetFieldMask()))
    {
        SpawnBotConfigureNative = reinterpret_cast<decltype(SpawnBotConfigureNative)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(ConfigureCall), 1, 5));
        Hooks::RedirectCall(L"UFortServerBotManagerAthena::SpawnBot -> UFortAthenaAIBotCustomizationData::GetOverrideCosmeticLoadout", ConfigureCall, reinterpret_cast<void*>(&SpawnBotConfigureCall));
    }
    if (uint8_t* const Call = Finder::SpawnAICosmeticLoadoutCall(Member_bOverrideCharacterCustomization.GetFieldMask()))
    {
        Hooks::RedirectCall(L"UFortServerBotManagerAthena::SpawnAI -> UFortAthenaAIBotCustomizationData::GetOverrideCosmeticLoadout", Call, reinterpret_cast<void*>(&GetOverrideCosmeticLoadoutSpawnAICall));
    }
#endif
}
