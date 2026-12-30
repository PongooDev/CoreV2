#pragma once

namespace EpicGamesLauncher
{
    // Keeps the game from opening the Epic Games Launcher. Before the engine starts, and before a packed exe's stub runs.
    void KeepClosed();
}
