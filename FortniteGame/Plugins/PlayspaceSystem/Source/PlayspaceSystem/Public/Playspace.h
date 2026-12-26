#pragma once

#include "GameFramework/Info.h"
#include "GameFramework/OnlineReplStructs.h"
#include "Reflection.h"

class AController;
class APlayerState;
class APlayspace;

struct FPlayspaceUser
{
    DefineUnrealStruct(FPlayspaceUser, PlayspaceSystem)

public:
    DefineUStructProperty(FUniqueNetIdRepl, UserId)
    // The innermost playspace the user is in.
    DefineUProperty(APlayspace*, LeafPlayspace)
    DefineUProperty(AController*, ControllerCached)
};

class APlayspace : public AInfo
{
    DefineUnrealClass(APlayspace, PlayspaceSystem)
};
