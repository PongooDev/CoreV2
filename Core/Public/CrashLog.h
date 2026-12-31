#pragma once

namespace CrashLog
{
    // Writes a crash's faulting address and call stack to the Core log, as module+offset (#113).
    void Install();
    // Server: keeps enough stack on the calling thread for a stack overflow's report.
    void ReserveStack();
    // Server: the engine's own report of a hung game thread goes to the Core log too (GLog must be up).
    void LogEngineHangs();
}
