#pragma once

#include "Components/ActorComponent.h"
#include "Containers/Array.h"
#include "Creative/FortCreativeMoveTool.h"
#include "Items/FortItemDefinition.h"
#include "Math/Box.h"
#include "Math/Transform.h"
#include "Reflection.h"

#include <memory>

class AFortPlayerController;
class UFortItem;

// What a Creative quickbar slot holds: the actors as the level save's records, placed from the selection's pivot. Epic's
// server keeps a ULevelSaveRecord; Core keeps the same templates (FActorTemplateRecord) without its unreflected instance
// records, whose layout changes between builds. A playset's is read from its own record (AFortCreativeMoveTool::
// ServerAddItemToMoveTool).
struct FCreativeUserContent
{
    struct FSavedActor
    {
        // A playset's is its record's own, not deleted with this.
        std::shared_ptr<const FActorTemplateRecord> Template;
        // From the pivot (Rotation and Scale3D the actor's own).
        FTransform Transform;
    };

    TArray<FSavedActor> Actors;
    // The actors' box from the pivot.
    FBox Bounds;
    // The player's yaw as they saved it (the record's Rotation).
    float Yaw = 0.0f;
    // A building piece is in it, so the pivot is on the building grid (the record's bRequiresGridPlacement).
    bool bRequiresGridPlacement = false;
};

// A quickbar slot's item (9.00+; FortCreativeQuickbarSlot1 to 8ItemDefinition): PreferredQuickbarSlot is its slot,
// UserSaveContentName the name of what it holds in the content manager. It has content while its entry's
// CreativeUserPrefabHasContent state is set: the client's slot press (11.10 0x1647630) fills a slot without it from the
// selection and executes one with it, and its ClientExecute (0x186BC80) readies the phone, then asks the server.
class UFortCreativeUserPrefabItemDefinition : public UFortWorldItemDefinition
{
    DefineUnrealClass(UFortCreativeUserPrefabItemDefinition, FortniteGame)

public:
    DefineUProperty(FName, UserSaveContentName)

    // Restored (11.10 CL-9901083 slot 0x8A, the shared return-false stub): the slot's content goes into the player's
    // phone, to be placed.
    bool ServerExecute(const UFortItem* Item, AFortPlayerController* Controller);
    // Nothing happens on builds without the Creative quickbar's component.
    static void RestoreStrippedServerFunctions();

private:
    static bool ServerExecuteHK(UFortCreativeUserPrefabItemDefinition* This, const UFortItem* Item, AFortPlayerController* Controller);
};

// A player's saved Creative content (9.00+, AFortPlayerControllerAthena::CreativeUserContentManager, replicated to its
// player, whose client draws the slots' thumbnails with it). The server's records are its LevelSaveRecords, which only the
// stripped server code used.
class UCreativeUserContentManager : public UActorComponent
{
    DefineUnrealClass(UCreativeUserContentManager, FortniteGame)

public:
    void SetContent(FName ContentName, std::shared_ptr<FCreativeUserContent> Content);
    std::shared_ptr<FCreativeUserContent> FindContent(FName ContentName) const;
};
