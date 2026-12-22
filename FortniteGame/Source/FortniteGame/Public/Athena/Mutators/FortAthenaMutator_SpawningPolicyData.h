#pragma once

#include "Containers/Array.h"
#include "GameplayEffect.h"
#include "Misc/Optional.h"
#include "Reflection.h"
#include "UObject/AssetPtr.h"
#include "UObject/Object.h"

class AActor;
class AFortAthenaMutator_SpawningPolicyBase;
class UEnvQuery;
struct FFortAthenaLoadout;

// What a spawning policy mutator spawns (a UDataAsset in the game): how many (NumItemsToSpawn), and where, an EQS query
// over the mutator's base query's results (ItemPlacementQuery, a UFortQueryGenerator_MutatorBaseQueryResults query).
class UFortAthenaMutator_SpawningPolicyData : public UObject
{
    DefineUnrealClass(UFortAthenaMutator_SpawningPolicyData, FortniteGame)

public:
    DefineUStructProperty(FScalableFloat, NumItemsToSpawn)
    DefineUProperty(TAssetPtr<UEnvQuery>, ItemPlacementQuery)
    static bool IsAvailable() { return StaticClass() && Member_NumItemsToSpawn.IsAvailable() && Member_ItemPlacementQuery.IsAvailable(); }
};

// AFortAthenaMutator_Bots' policy (8.20+): spawns PlayerBotPawn through the server bot manager's SpawnBot, then has the
// manager configure the bot (10.40 CL-9380822: its PostActorSpawn 0x130B8A0 calls 0x12AA150).
class UFortAthenaMutator_PlayerBotSpawningPolicyData : public UFortAthenaMutator_SpawningPolicyData
{
    DefineUnrealClass(UFortAthenaMutator_PlayerBotSpawningPolicyData, FortniteGame)

public:
    DefineUProperty(UClass*, PlayerBotPawn)
    // 11.00+: what the item's bots are configured with (its spawned-actor override, CL-9562734 0x14571E0).
    DefineOptionalUProperty(float, Skill)
private:
    // 12.60 (CL-13315662) on, Skill is an FScalableFloat at the same place (+0xB8): the item's PostActorSpawn (0x1B0A600)
    // hands its GetValueAtLevel(0) to the body it shares with UBotELOSpawningInfo's (0x1B0A3C0).
    static inline Reflection::FMemberInfo Member_SkillScalable{ &StaticReflectionOwner, TEXT("Skill"), 0, Reflection::EMemberKind::Struct, &FScalableFloat::StaticReflectionOwner };
public:
    static bool HasSkill() { return Member_Skill.IsAvailable() || Member_SkillScalable.IsAvailable(); }
    static int32_t SkillOffset() { return Member_Skill.IsAvailable() ? Member_Skill.GetOffsetChecked() : Member_SkillScalable.GetOffsetChecked(); }
    // The skill PostActorSpawn configures the bot with: the float, or the scalable float at level 0 (12.60's thunk calls
    // FScalableFloat::GetValue 0x70FDF0: mov r8, rdx; xorps xmm1, xmm1; jmp GetValueAtLevel 0x70FE00).
    float GetSkill() const
    {
        return Member_SkillScalable.IsAvailable() ? Reflection::AccessMember<FScalableFloat>(this, Member_SkillScalable).GetValueAtLevel(0.0f) : Skill;
    }
    DefineOptionalUProperty(TArray<UObject*>, SkillSets)
    // 11.30 (CL-10708866) on: skill set classes instead of instances (TArray<TSubclassOf<UFortAthenaAIBotSkillSet>>).
    DefineOptionalUProperty(TArray<UClass*>, SkillSetOverrideClasses)
    DefineOptionalUProperty(UObject*, StartupInventory)
    // 11.00+: the bots' cosmetics (Phoebe_CosmeticSettings, a UFortAthenaAIBotCosmeticData) and each library's weight
    // (phoebe_cosmetic_data's cosmeticlibrary.weight.default at the library's index).
    DefineUProperty(TAssetPtr<UObject>, CosmeticCustomizationData)
    // CosmeticLibraryWeight up to 12.30. 12.40 also has CosmeticLibraryWeightRegionOverride, a per-region table that
    // Core's servers (no matchmaking region) don't use.
    DefineRenamedUStructProperty(FScalableFloat, DefaultCosmeticLibraryWeight, CosmeticLibraryWeight)
    // 11.00+: the bots' emotes (Pheobe_Cosmetic_Emotes, FFortBotCosmeticItemDataTableRow rows of AthenaDance assets). A
    // reference, not DefineOptionalUProperty's copy: the engine's soft pointer (0x28) is longer than Core's TAssetPtr, so a
    // copy cut its path off and no table loaded. Read it only where Member_EmotesDataTable.IsAvailable().
    DefineUProperty(TAssetPtr<UObject>, EmotesDataTable)
    static bool IsAvailable() { return UFortAthenaMutator_SpawningPolicyData::IsAvailable() && StaticClass() && Member_PlayerBotPawn.IsAvailable(); }
    static bool HasCosmeticCustomization()
    {
        return IsAvailable() && HasSkill() && Member_StartupInventory.IsAvailable() && Member_CosmeticCustomizationData.IsAvailable()
            && Member_DefaultCosmeticLibraryWeight.IsAvailable();
    }

    // Core's: a random look from CosmeticCustomizationData into OutLoadout's character, backpack, glider, contrail and
    // pickaxe: a library by DefaultCosmeticLibraryWeight, then one weighted row of each of its tables; and its emotes, up to the
    // item's emote skill set's EmotesMaxCount distinct weighted rows of EmotesDataTable, into Dances (what
    // UFortAthenaBTTask_PlayEmote picks from, CL-9562734 0x1261570: CosmeticLoadoutBC.Dances, failing with none). False
    // when the item has no cosmetic data or no character or pickaxe could be picked.
    bool GetRandomCosmeticLoadout(FFortAthenaLoadout& OutLoadout) const;
    // Core's: the item's emote skill set's EmotesMaxCount at its Skill; -1 when SkillSets has none.
    int32_t GetEmotesMaxCount() const;
    // Core's: the restored pick for one spawned bot, into its controller's CosmeticLoadoutBC (both PostActorSpawns).
    void PickCosmeticLoadoutFor(AActor* SpawnedActor) const;

    // 11.00 (CL-9562734 slot 0x55, 0x14571E0; CL-9603448 0x1457950): the spawning policy hands each bot it spawns here
    // (AFortAthenaMutator_SpawningPolicyBase's spawn, CL-9562734 0x145C950, vtable +0x2A8). Epic's body has the game
    // mode's server bot manager configure the bot with Skill, SkillSets, StartupInventory and the item's cosmetic loadout;
    // the build keeps the call but its loadout argument is a constant null, with the local FFortAthenaLoadout it was built
    // in still constructed and destroyed around it: the pick from CosmeticCustomizationData is compiled out, so every bot
    // kept its controller's empty CosmeticLoadoutBC (a default body, no pickaxe). Restored: the pick goes into the bot
    // controller's CosmeticLoadoutBC, which the configure step uses as the copied loadout (hero, pawn loadout, the
    // startup pickaxe), then the build's body runs.
    void PostActorSpawn(AActor* SpawnedActor, AFortAthenaMutator_SpawningPolicyBase* SpawningPolicy);
    static void HookVTables();

private:
    static void PostActorSpawnHK(UFortAthenaMutator_PlayerBotSpawningPolicyData* This, AActor* SpawnedActor, AFortAthenaMutator_SpawningPolicyBase* SpawningPolicy);
    static inline void (*PostActorSpawnOG)(UFortAthenaMutator_PlayerBotSpawningPolicyData* This, AActor* SpawnedActor, AFortAthenaMutator_SpawningPolicyBase* SpawningPolicy) = nullptr;
};

// 11.00+: the Phoebe deathmatch mutators' items (BP_Phoebe_Mutator_DM_*'s BotSpawningDataItems): one player bot item
// (BotSpawningDataInfo) at an ELO's skill (+0xB0, unreflected).
class UBotELOSpawningInfo : public UFortAthenaMutator_SpawningPolicyData
{
    DefineUnrealClass(UBotELOSpawningInfo, FortniteGame)

public:
    DefineOptionalUProperty(UFortAthenaMutator_PlayerBotSpawningPolicyData*, BotSpawningDataInfo)
    static bool IsAvailable() { return StaticClass() && Member_BotSpawningDataInfo.IsAvailable(); }
    static int32_t BotSpawningDataInfoOffset() { return Member_BotSpawningDataInfo.GetOffsetChecked(); }
    // The skill of the MMR table's row this info was made from (+0xB0, unreflected; HookVTable checks PostActorSpawn reads
    // it). Unset where that check failed.
    TOptional<float> GetSkill() const;

    // 11.00 (CL-9562734 UBotELOSpawningInfo_VFT slot 0x55, 0x13FD660): the policy hands each bot here, not to the player
    // bot item's own PostActorSpawn. It runs the item's configure helper (0x14570A0: the same body as the item's
    // PostActorSpawn, with this ELO's skill and the same constant null loadout), then stores itself on the bot
    // controller. So the bots of Epic's playlists never reached the item's PostActorSpawn and its restored pick. The
    // pick runs here first, then the build's body.
    void PostActorSpawn(AActor* SpawnedActor, AFortAthenaMutator_SpawningPolicyBase* SpawningPolicy);
    // The same vtable slot as the player bot item's PostActorSpawn, checked to read BotSpawningDataInfo.
    static void HookVTable(int32_t Index);

private:
    static void PostActorSpawnHK(UBotELOSpawningInfo* This, AActor* SpawnedActor, AFortAthenaMutator_SpawningPolicyBase* SpawningPolicy);
    static inline void (*PostActorSpawnOG)(UBotELOSpawningInfo* This, AActor* SpawnedActor, AFortAthenaMutator_SpawningPolicyBase* SpawningPolicy) = nullptr;
};
