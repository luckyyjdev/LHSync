// In-process LHSync link daemon (UDP 47281 discovery + TCP 47280 link) for PICO Space Pro.
#pragma once
#include <string>

namespace pico_lhsync {

// Starts the daemon in a background thread (idempotent if already running).
// files_dir: app's internal files directory; device_id: fallback serial when ro.serialno is unavailable.
bool StartDaemon(const std::string &files_dir, const std::string &device_id);

// Signals the daemon and capture thread to stop (non-blocking).
void RequestStopDaemon();

// Stops the daemon and joins all worker threads.
void StopDaemon();

// Forces camera capture on/off even when no PC client is connected (for on-device stereo self-test).
void SetTestCapture(bool enabled);

// Returns a JSON status object for the Android UI.
std::string StatusJson();

}  // namespace pico_lhsync
