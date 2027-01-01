#pragma once

#include "Components/ActorComponent.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Math/Vector2D.h"
#include "Reflection.h"
#include "Styling/SlateBrush.h"

// Its owner is a special actor while the component is active: on the game state's list
// (AFortSpecialActorReplicationInfo), so every client's map draws the component's icon where the owner is, within
// RenderDistance of the player. 15.00's characters have one (NPCSpecialActorComponent_C, the speech icon, 75 m by
// Tandem.MapDisplay.RenderRadius), made by the spawner's conversation data (UFortAthenaAISpawnerDataComponent_
// AIBotConversation::OnSpawned, 0x1F9F750). It isn't replicated; the list is.
class UAthenaSpecialActorComponent : public UActorComponent
{
    DefineUnrealClass(UAthenaSpecialActorComponent, FortniteGame)

public:
    DefineUProperty(FGameplayTag, SpecialActorTag)
    DefineUStructProperty(FSlateBrush, SpecialActorMinimapIconBrush)
    DefineUProperty(FVector2D, SpecialActorMinimapIconScale)
    DefineUStructProperty(FSlateBrush, SpecialActorCompassIconBrush)
    DefineUProperty(FVector2D, SpecialActorCompassIconScale)
    DefineUProperty(bool, bUseCompassIcon)
    DefineUStructProperty(FScalableFloat, RenderDistance)
    DefineUProperty(FGameplayTagContainer, RenderTags)
    // False on 14.40 to 14.60, whose actors carry the component too.
    static bool HasRenderDistance() { return Member_RenderDistance.IsAvailable() && Member_RenderTags.IsAvailable(); }
    // The owner's id on the list; none while it isn't there.
    DefineUProperty(FName, SpecialActorID)

    // Core's name: the actor's, null without one.
    static UAthenaSpecialActorComponent* Get(const AActor* Actor);
    void RegisterSpecialActor();
    void UnregisterSpecialActor();
    static void HookVTables();

private:
    static void ActivateHK(UAthenaSpecialActorComponent* This, bool bReset);
    static void DeactivateHK(UAthenaSpecialActorComponent* This);
    static void OnUnregisterHK(UAthenaSpecialActorComponent* This);
    static void UnregisterSpecialActorHK(UAthenaSpecialActorComponent* This);
    // InternalConvertPawn's search for the component, on a build that inlined the call above away.
    static UActorComponent* FindHiredSpecialActorHK(AActor* Pawn);
    static inline UActorComponent* (*FindHiredSpecialActorOG)(AActor* Pawn) = nullptr;
    static inline void (*ActivateOG)(UAthenaSpecialActorComponent* This, bool bReset) = nullptr;
    static inline void (*DeactivateOG)(UAthenaSpecialActorComponent* This) = nullptr;
    static inline void (*OnUnregisterOG)(UAthenaSpecialActorComponent* This) = nullptr;
};
