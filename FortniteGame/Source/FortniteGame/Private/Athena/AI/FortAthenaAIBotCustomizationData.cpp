#include "pch.h"
#include "Athena/AI/FortAthenaAIBotCustomizationData.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Finder.h"
#include "GameFramework/Pawn.h"
#include "Hooks.h"
#include "Log.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"

void UFortAthenaAIBotCustomizationData::GetOverrideCosmeticLoadout(APawn* BotPawn, FFortAthenaLoadout& OutLoadout) const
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
    const bool bPicked = Library && Library->PickRandomCosmeticLoadout(OutLoadout);

    // The configure step's copy of this loadout into the bot's CosmeticLoadoutBC (11.31 0x1296DF0, 11.50 0x134E300: the
    // loadout is only tested) is compiled out too, and the bot's hero, health and movement set come from
    // CosmeticLoadoutBC's character: without it a Bot Grenade's bot stood still with a default body (#982).
    AFortAthenaAIBotController* BotController = BotPawn ? Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(static_cast<AController*>(BotPawn->Controller))) : nullptr;
    if (BotController && AFortAthenaAIBotController::HasStartupInventory())
    {
        LoadoutStruct->CopyScriptStruct(&BotController->CosmeticLoadoutBC, &OutLoadout);
    }

    static int32_t Logged = 0;
    if (Logged < 3)
    {
        ++Logged;
        UObject* Character = reinterpret_cast<UObject*>(OutLoadout.Character);
        Log::Info(L"Phoebe: {} gives {} its look ({}): {}{}", GetName().ToStdString(), BotController ? reinterpret_cast<UObject*>(BotController)->GetName().ToStdString() : L"a pawn without a bot controller",
            bLibraryMode ? (bPicked ? L"picked from its cosmetic library" : L"its cosmetic library picked nothing, its own loadout") : L"its own loadout",
            Character ? Character->GetName().ToStdString() : L"no character", Customization ? L"" : L" (no CharacterCustomization)");
    }
#endif
}

void UFortAthenaAIBotCustomizationData::GetOverrideCosmeticLoadoutCall(const UFortAthenaAIBotCustomizationData* This, APawn* BotPawn, FFortAthenaLoadout* OutLoadout, void* /*Unused*/)
{
    if (This && OutLoadout && reinterpret_cast<const UObject*>(This)->IsA(StaticClass()))
    {
        This->GetOverrideCosmeticLoadout(BotPawn, *OutLoadout);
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
#endif
}
