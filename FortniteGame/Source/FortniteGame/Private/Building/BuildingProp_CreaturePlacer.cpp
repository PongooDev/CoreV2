#include "pch.h"
#include "Building/BuildingProp_CreaturePlacer.h"
#include "Creative/FortGameplayTriggerMessageComponent.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Minigame/FortMinigame.h"
#include "Natives.h"
#include "Packed.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

DEFINE_LOG_CATEGORY_STATIC(LogFortBuilding, Log, All);

void ABuildingProp_CreaturePlacer::MinigameStateChanged_Implementation(AFortMinigame* Minigame, uint8_t NewMinigameState)
{
#if WITH_SERVER_CODE
    // 10.40 0x13C8300: "if (NewMinigameState == Setup && bEnableCreativeCreatureSpawners) SpawnRift();" (the call goes to
    // nullsub_2), then a placer not enabled on the game's state turns its rift off (AAthenaCreativeRift 0xF8A430) until
    // its Turn On receiver. The spawn is Core's restored SpawnRift, before the build's own body runs the rest. Core's: one
    // rift at a time, as MinigameEnded destroys only the one it has (DestroyRift).
    // 11.00 on (11.01 0x14FD8E0): only "if (bEnabledOnGameState && NewMinigameState == GameStateEnable) switch the rift on"
    // is left, and nothing in the native code or BP_CreaturePlacer spawns the rift any more. Best guess: 10.40's spawn.
    // OnOverrideAssetsLoaded (0x1500610) is whole and leaves the new rift off until that switch or Turn On.
    if (NewMinigameState == SpawnRiftState && bEnableCreativeCreatureSpawners && Role == ROLE_Authority && !CreativeRift)
    {
        SpawnRift();
    }
#endif
    if (bStateChangedPassesMinigame)
    {
        reinterpret_cast<void (*)(ABuildingProp_CreaturePlacer*, AFortMinigame*, uint8_t)>(MinigameStateChangedOriginal)(this, Minigame, NewMinigameState);
    }
    else
    {
        reinterpret_cast<void (*)(ABuildingProp_CreaturePlacer*, uint8_t)>(MinigameStateChangedOriginal)(this, NewMinigameState);
    }
}

void ABuildingProp_CreaturePlacer::MinigameStateChangedHK(ABuildingProp_CreaturePlacer* This, uint8_t NewMinigameState)
{
    This->MinigameStateChanged_Implementation(nullptr, NewMinigameState);
}

void ABuildingProp_CreaturePlacer::MinigameStateChangedOfMinigameHK(ABuildingProp_CreaturePlacer* This, AFortMinigame* Minigame, uint8_t NewMinigameState)
{
    This->MinigameStateChanged_Implementation(Minigame, NewMinigameState);
}

bool ABuildingProp_CreaturePlacer::FindStrippedSpawnRift(uintptr_t Function, uint8_t& OutSpawnState)
{
    // 10.40 at +9: "cmp dl, 1; jnz; cmp byte ptr [rcx+bEnableCreativeCreatureSpawners], 0; jz; call nullsub_2". 12.00
    // (CL-11556442 0x1A2A210) has the same at +0x11, with the state in r8b after the minigame: "cmp r8b, 1".
    if (!Function || !Member_bEnableCreativeCreatureSpawners.IsAvailable())
    {
        return false;
    }
    const uint8_t* Code = reinterpret_cast<const uint8_t*>(Function);
    for (int32_t Offset = 1; Offset < 0x20; ++Offset)
    {
        const uint8_t* Site = Code + Offset;
        const bool bState = bStateChangedPassesMinigame ? Site[-1] == 0x41 && Site[1] == 0xF8 : Site[1] == 0xFA;
        if (Site[0] == 0x80 && bState && Site[3] == 0x75 && Site[5] == 0x80 && Site[6] == 0xB9
            && *reinterpret_cast<const int32_t*>(Site + 7) == Member_bEnableCreativeCreatureSpawners.GetOffsetChecked() && Site[11] == 0x00 && Site[12] == 0x74
            && Site[14] == 0xE8 && Finder::IsStubFunction(Finder::RelativeTarget(Function + Offset + 14, 1, 5)))
        {
            OutSpawnState = Site[2];
            return true;
        }
    }
    return false;
}

bool ABuildingProp_CreaturePlacer::IsSwitchOnOnly(uintptr_t Function)
{
    // 11.01 0x14FD8E0: "cmp byte ptr [rcx+bEnabledOnGameState], 0; jz; cmp dl, [rcx+GameStateEnable]; jnz". 11.20 (CL-10297577
    // 0x15C84C0) has the state in r8b, after the minigame. 13.30 (0x20FE340) stores it between the first compare and its
    // jump: "mov [rcx+CurrentMinigameState], r8b". 16.00 (0x44AFAE4) starts with "sub rsp, 28h", its switch being a call.
    if (!Function || !Member_bEnabledOnGameState.IsAvailable() || !Member_GameStateEnable.IsAvailable())
    {
        return false;
    }
    const uint8_t* Code = reinterpret_cast<const uint8_t*>(Function);
    if (Finder::HasColdPieces() && Code[0] == 0x48 && Code[1] == 0x83 && Code[2] == 0xEC)
    {
        Code += 4;
    }
    if (Code[0] != 0x80 || Code[1] != 0xB9 || *reinterpret_cast<const int32_t*>(Code + 2) != Member_bEnabledOnGameState.GetOffsetChecked() || Code[6] != 0x00)
    {
        return false;
    }
    const uint8_t* Jump = Code + 7;
    if (bStateChangedPassesMinigame && Member_CurrentMinigameState.IsAvailable() && Jump[0] == 0x44 && Jump[1] == 0x88 && Jump[2] == 0x81
        && *reinterpret_cast<const int32_t*>(Jump + 3) == Member_CurrentMinigameState.GetOffsetChecked())
    {
        Jump += 7;
    }
    const uint8_t* const StateTest = bStateChangedPassesMinigame ? Jump + 3 : Jump + 2;
    return Jump[0] == 0x74 && (!bStateChangedPassesMinigame || Jump[2] == 0x44) && StateTest[0] == 0x3A && StateTest[1] == (bStateChangedPassesMinigame ? 0x81 : 0x91)
        && *reinterpret_cast<const int32_t*>(StateTest + 2) == Member_GameStateEnable.GetOffsetChecked() && StateTest[6] == 0x75;
}

void ABuildingProp_CreaturePlacer::HookVTables()
{
#if WITH_SERVER_CODE
    UClass* Class = StaticClass();
    UFunction* StateChanged = Class ? FindStaticFunction_MinigameStateChanged() : nullptr;
    if (!StateChanged || !Member_bEnableCreativeCreatureSpawners.IsAvailable() || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }
    UObject* Default = Class->GetDefaultObject(false);
    void** VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    const int32_t Index = Finder::ImplementationIndex(StateChanged);
    if (!VTable || Index < 0)
    {
        UE_LOG(LogFort, Error, TEXT("Finder: ABuildingProp_CreaturePlacer::MinigameStateChanged_Implementation slot not found"));
        return;
    }
    const uintptr_t Implementation = reinterpret_cast<uintptr_t>(VTable[Index]);
    bStateChangedPassesMinigame = StateChanged->FindPropertyByName(FName(L"Minigame", FNAME_Find)) != nullptr;
    if (Packed::Changelist() >= 9562734 && IsSwitchOnOnly(Implementation))
    {
        SpawnRiftState = EFortMinigameState::GetSetup();
    }
    else if (!FindStrippedSpawnRift(Implementation, SpawnRiftState))
    {
        UE_LOG(LogFort, Log, TEXT("Finder: ABuildingProp_CreaturePlacer::MinigameStateChanged_Implementation (slot 0x%X) spawns no rift in this build"), Index);
        return;
    }
    if (!ABuildingProp_AISpawner::HookNatives())
    {
        UE_LOG(LogFort, Log, TEXT("Hook ABuildingProp_CreaturePlacer::MinigameStateChanged: not restored, ABuildingProp_AISpawner::SpawnRift isn't restored in this build"));
        return;
    }
    Hooks::SwapVTable(L"ABuildingProp_CreaturePlacer::MinigameStateChanged", VTable, Index,
        bStateChangedPassesMinigame ? reinterpret_cast<void*>(&MinigameStateChangedOfMinigameHK) : reinterpret_cast<void*>(&MinigameStateChangedHK), &MinigameStateChangedOriginal);
    UE_LOG(LogFort, Log, TEXT("Finder: ABuildingProp_CreaturePlacer::MinigameStateChanged_Implementation (slot 0x%X) lost its SpawnRift call (state %u), restored through ABuildingProp_AISpawner::SpawnRift"),
        Index, SpawnRiftState);
#endif
}

// 10.31 0x13C9E90, 10.40 0x13C8C80, 11.01 0x14FE4E0: "if (CreatureKilledTransmitComponent && Killer)", then a tail jump into
// the shared empty function. AFortAIPawn's damage (11.01 0x1A6D060) calls it through the rift (AAthenaCreativeRift 0x10737B0
// -> ParentTrap) as the pawn's health runs out, with the damage's instigating controller: a player's, an AI's, or none for
// the storm or a fall, which the build's own check drops. 13.30 (0x20FF070) calls the empty function instead, then adds the
// pawn to KilledAIs, so that NotifyAIPawnDespawned (0x20FEFF0) switches the rift on again only for a creature nobody killed.
void ABuildingProp_CreaturePlacer::SendCreatureKilledMessageCall(UFortGameplayTriggerMessageComponent* TransmitComponent, AController* Killer)
{
#if WITH_SERVER_CODE
    const AActor* Placer = TransmitComponent->GetOwner();
    UE_LOG(LogFortBuilding, Log, TEXT("ABuildingProp_CreaturePlacer::NotifyAIPawnKilled: %s's creature was eliminated by %s"), Placer ? *Placer->GetName() : TEXT("None"), *Killer->GetName());
    TransmitComponent->SendTriggerMessage(Killer);
#endif
}

void ABuildingProp_CreaturePlacer::NotifyAIPawnKilledHK(ABuildingProp_CreaturePlacer* This, void* Pawn, AController* Killer)
{
    UFortGameplayTriggerMessageComponent* const TransmitComponent = This->CreatureKilledTransmitComponent;
    if (TransmitComponent && Killer)
    {
        SendCreatureKilledMessageCall(TransmitComponent, Killer);
    }
    NotifyAIPawnKilledOG(This, Pawn, Killer);
}

void ABuildingProp_CreaturePlacer::HookCallSites()
{
#if WITH_SERVER_CODE
    UClass* Class = StaticClass();
    UFunction* DestroyRiftFunction = Class ? FindStaticFunction_DestroyRift() : nullptr;
    if (!DestroyRiftFunction || !Member_CreatureKilledTransmitComponent.IsAvailable())
    {
        return;
    }
    UFunction* SendTriggerMessage = UFortGameplayTriggerMessageComponent::StaticClass() ? UFortGameplayTriggerMessageComponent::FindStaticFunction_SendTriggerMessage() : nullptr;
    if (!SendTriggerMessage || SendTriggerMessage->GetNativeFunc() != &UFortGameplayTriggerMessageComponent::execSendTriggerMessage)
    {
        UE_LOG(LogFort, Log, TEXT("Hook ABuildingProp_CreaturePlacer::NotifyAIPawnKilled: not restored, SendTriggerMessage isn't restored in this build"));
        return;
    }
    // NotifyAIPawnKilled comes a few virtuals after DestroyRift (BuildingProp_AISpawner.cpp): the one reading the component.
    UObject* Default = Class->GetDefaultObject(false);
    void** VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    const int32_t DestroyRiftSlot = Finder::ImplementationIndex(DestroyRiftFunction);
    for (int32_t Index = DestroyRiftSlot + 1; VTable && DestroyRiftSlot >= 0 && Index <= DestroyRiftSlot + 6; ++Index)
    {
        // "mov rcx, [rcx+CreatureKilledTransmitComponent]; test rcx, rcx; jz; test r8, r8; jz; mov rdx, r8; jmp nullsub";
        // 13.30: "call nullsub", after a prologue of 16 bytes ("mov [rsp+18h], rbx; push rdi; sub rsp, 20h; mov rbx, rcx;
        // mov rdi, rdx").
        uint8_t* Code = static_cast<uint8_t*>(VTable[Index]);
        const bool bHasPrologue = Code[0] == 0x48 && Code[1] == 0x89 && Code[2] == 0x5C && Code[3] == 0x24 && Code[5] == 0x57
            && Code[6] == 0x48 && Code[7] == 0x83 && Code[8] == 0xEC && Code[10] == 0x48 && Code[11] == 0x8B && Code[12] == 0xD9
            && Code[13] == 0x48 && Code[14] == 0x8B && Code[15] == 0xFA;
        // 13.40 (CL-14113327, slot 0x1DA, 0x2188630): "push rbx; sub rsp, 20h; mov rbx, rcx".
        const bool bHasShortPrologue = Code[0] == 0x40 && Code[1] == 0x53 && Code[2] == 0x48 && Code[3] == 0x83 && Code[4] == 0xEC && Code[6] == 0x48
            && Code[7] == 0x8B && Code[8] == 0xD9;
        Code += bHasPrologue ? 16 : bHasShortPrologue ? 9 : 0;
        if (Code[0] == 0x48 && Code[1] == 0x8B && Code[2] == 0x89 && *reinterpret_cast<const int32_t*>(Code + 3) == Member_CreatureKilledTransmitComponent.GetOffsetChecked()
            && Code[7] == 0x48 && Code[8] == 0x85 && Code[9] == 0xC9 && Code[10] == 0x74 && Code[12] == 0x4D && Code[13] == 0x85 && Code[14] == 0xC0 && Code[15] == 0x74
            && Code[17] == 0x49 && Code[18] == 0x8B && Code[19] == 0xD0 && Code[20] == (bHasPrologue || bHasShortPrologue ? 0xE8 : 0xE9) && Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Code + 20), 1, 5)))
        {
            if (Hooks::RedirectCall(L"ABuildingProp_CreaturePlacer::NotifyAIPawnKilled -> UFortGameplayTriggerMessageComponent::SendTriggerMessage", Code + 20, reinterpret_cast<void*>(&SendCreatureKilledMessageCall)))
            {
                UE_LOG(LogFort, Log, TEXT("Finder: ABuildingProp_CreaturePlacer::NotifyAIPawnKilled (slot 0x%X) lost its SendTriggerMessage call (+0x%llX), restored"),
                    Index, reinterpret_cast<uintptr_t>(Code + 20) - Finder::ImageBase());
            }
            return;
        }
    }
    // 16.00 (CL 15685441, slot 0x1DB, 0x44B0488) inlined the empty function away and the checks with it; left is the last line
    // of 15.50's (0x260A1B0): mov byte ptr [rcx+0CC8h], 0; ret.
    for (int32_t Index = DestroyRiftSlot + 1; Finder::HasColdPieces() && VTable && DestroyRiftSlot >= 0 && Index <= DestroyRiftSlot + 6; ++Index)
    {
        const uint8_t* const Code = static_cast<const uint8_t*>(VTable[Index]);
        const int32_t Written = Code[0] == 0xC6 && Code[1] == 0x81 && Code[6] == 0x00 && Code[7] == 0xC3 ? *reinterpret_cast<const int32_t*>(Code + 2) : 0;
        if (Written > Member_CreatureKilledTransmitComponent.GetOffsetChecked() && Written < Class->GetPropertiesSize())
        {
            Hooks::SwapVTable(L"ABuildingProp_CreaturePlacer::NotifyAIPawnKilled", VTable, Index, reinterpret_cast<void*>(&NotifyAIPawnKilledHK), reinterpret_cast<void**>(&NotifyAIPawnKilledOG));
            UE_LOG(LogFort, Log, TEXT("Finder: ABuildingProp_CreaturePlacer::NotifyAIPawnKilled (slot 0x%X, 0x%llX) lost its SendTriggerMessage call, restored"),
                Index, reinterpret_cast<uintptr_t>(Code) - Finder::ImageBase());
            return;
        }
    }
    UE_LOG(LogFort, Log, TEXT("Finder: ABuildingProp_CreaturePlacer::NotifyAIPawnKilled has no stripped SendTriggerMessage call in this build"));
#endif
}
