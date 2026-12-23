#pragma once

#include "Online/FortGameSession.h"

class AFortGameSessionDedicated : public AFortGameSession
{
    DefineUnrealClass(AFortGameSessionDedicated, FortniteGame)

public:
    // 13.40 (600 s in DefaultGame.ini): how long a Save the World server waits for the players it was reserved for.
    DefineUProperty(float, ReservationAbandonmentTime)

    static void ResolveReservationAbandonment();

    // Server: a player came, so the server isn't abandoned.
    void ClearReservationAbandonedTimer();
};
