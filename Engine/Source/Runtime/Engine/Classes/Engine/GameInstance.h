#pragma once

#include "ObjectLayout.h"
#include "Templates/SharedPointer.h"
#include "UObject/CoreOnline.h"
#include "UObject/Object.h"

class FTimerManager;
struct FWorldContext;
class ULocalPlayer;

class UGameInstance : public UObject
{
    DefineUnrealClass(UGameInstance, Engine)

public:
    DefineNativeMember(FWorldContext*, WorldContext, UGameInstance_WorldContext)
    DefineNativeMember(FTimerManager*, TimerManager, UGameInstance_TimerManager)
    DefineUProperty(TArray<ULocalPlayer*>, LocalPlayers)
    // A UPROPERTY, so what it holds survives garbage collection (5.0+; earlier builds don't reflect it).
    DefineUProperty(TArray<UObject*>, ReferencedObjects)

    bool IsDedicatedServerInstance() const;

    // Epic's UGameInstance::RegisterReferencedObject / UnregisterReferencedObject (UBlueprintAsyncActionBase::
    // RegisterWithGameInstance and SetReadyToDestroy use them). Nothing on builds without ReferencedObjects.
    void RegisterReferencedObject(UObject* ObjectToReference);
    void UnregisterReferencedObject(UObject* ObjectToReference);

    FTimerManager& GetTimerManager() const { return *TimerManager; }

    // Fortnite's UGameInstance::GetGameSessionId (Natives::UGameInstance_GetGameSessionId): the game session's id, or
    // null when there is none or the native was not found.
    TSharedPtr<const FUniqueNetId> GetGameSessionId() const;

    static void Hook();

private:
    static bool IsDedicatedServerInstanceHK(const UGameInstance* This);
};
