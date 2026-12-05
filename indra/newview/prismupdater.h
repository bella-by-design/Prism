/**
 * @file prismupdater.h
 * @brief Silent, SHA-256-verified GitHub Releases auto-updater for Prism (Windows).
 */

#ifndef PRISM_UPDATER_H
#define PRISM_UPDATER_H

#include <string>

class PrismUpdater
{
public:
    /// Launches an asynchronous coroutine to check GitHub Releases for a newer version.
    /// Safe to call from the main thread (no-op if disabled or under --autologin/--multiple).
    static void checkForUpdatesAsync();

private:
    static void checkForUpdatesCoro();
    static void downloadAndInstallCoro(std::string version_str,
                                       std::string setup_name,
                                       std::string setup_url,
                                       std::string checksums_url);
};

#endif // PRISM_UPDATER_H
