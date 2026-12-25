#pragma once

#include "Components/ActorComponent.h"
#include "Internationalization/Text.h"
#include "Reflection.h"
#include "UObject/AssetPtr.h"

// An actor's name and picture for the UI, sent to clients with the actor's first replication (14.20: COND_InitialOnly).
class UFortUIInfoComponent : public UActorComponent
{
    DefineUnrealClass(UFortUIInfoComponent, FortniteGame)

public:
    DefineUProperty(FText, LabelText)
    DefineUProperty(TAssetPtr<UObject>, TextureSoftPointer)

    static bool IsAvailable() { return StaticClass() && Member_LabelText.IsAvailable() && Member_TextureSoftPointer.IsAvailable(); }
};
