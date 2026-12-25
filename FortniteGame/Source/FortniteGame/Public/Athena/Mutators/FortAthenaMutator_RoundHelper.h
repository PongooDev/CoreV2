#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Containers/Array.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "StructArray.h"

class AActor;

// One team's side of a place: the first entry attacks and the second defends (Infiltration's round handler, 14.10 0x213CAC0).
struct FPlayerStartInfo
{
    DefineUnrealStruct(FPlayerStartInfo, FortniteGame)
    DefineUProperty(uint8_t, TeamNum)
    DefineUProperty(FGameplayTagContainer, RequiredTags)
    DefineUProperty(TArray<AActor*>, PlayerStartActors)
};

struct FPOIRoundInfo
{
    DefineUnrealStruct(FPOIRoundInfo, FortniteGame)
    DefineUStructProperty(FScalableFloat, bIsPOIEnabled)
    DefineUProperty(FGameplayTag, POITag)
    DefineUStructArrayProperty(FPlayerStartInfo, PlayerStartInfos)
    DefineUProperty(AActor*, CameraActor)

    // As the build's (14.10 0x217E180): enabled, a tag, and two sides or more, each with a team, tags and player starts.
    bool IsValid() const;
};

// The rounds of Operation: Infiltration (12.60 to 14.20): which place each is played at and where its teams spawn. The build
// keeps all that uses them (StartNextRound, SetCurrentRound, FindPlayerStartForPlayer); what makes them is stripped.
class AFortAthenaMutator_RoundHelper : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_RoundHelper, FortniteGame)
    DefineUFunction(OnInitialTeleportComplete)

public:
    DefineUProperty(int32_t, NumOfRounds)
    DefineUProperty(int32_t, NumOfTeams)
    DefineUProperty(uint8_t, StartingTeamNum)
    DefineUStructArrayProperty(FPOIRoundInfo, RoundInfos)
    DefineUStructArrayProperty(FPOIRoundInfo, GeneratedRoundInfo)
    DefineUProperty(TArray<AActor*>, UsedSpawnSlots)

    static void HookNatives();
    // Core's: whether the helper gave Start to a player, who is then not to come back in the air over their death.
    static bool IsUsedSpawnSlot(const AActor* Start);

    // Bound by the intact BeginPlay to the game state's OnAllAdditionalPlaylistLevelsLoadedDelegate, as the empty function up to
    // 14.10; a virtual of the mutators on 14.20. The name is Core's.
    void OnAllAdditionalPlaylistLevelsLoaded();

private:
    void GenerateRounds();
    // Core's: SetCurrentRound's delegate. A new round takes the players' pawns and starts them at their side's places (14.10
    // 0x2132FC0, 0x212B3C0), by their player controllers: the mode never had bots, which stayed on the warmup island.
    void PlacePlayersForRound(int32_t Round, const FPOIRoundInfo& Info);
};
