/**
 * @file prismupdater.cpp
 * @brief Silent, SHA-256-verified GitHub Releases auto-updater for Prism (Windows).
 */

#include "llviewerprecompiledheaders.h"

#include "prismupdater.h"

#if LL_WINDOWS

#include "llappviewer.h"
#include "llcoros.h"
#include "llcorehttputil.h"
#include "llnotificationsutil.h"
#include "llsd.h"
#include "llstring.h"
#include "llversioninfo.h"
#include "llviewercontrol.h"

#include <openssl/evp.h>
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace
{
    constexpr const char* kLatestReleaseApiUrl = "https://api.github.com/repos/bella-by-design/Prism/releases?per_page=1";

    bool hasQaSkipFlag()
    {
        const wchar_t* cmd = GetCommandLineW();
        if (!cmd)
        {
            return false;
        }
        std::wstring s(cmd);
        return (s.find(L"--autologin") != std::wstring::npos) ||
               (s.find(L"--multiple") != std::wstring::npos);
    }

    bool parseSemVer(const std::string& tag, S32& major, S32& minor, S32& patch)
    {
        std::string s = tag;
        if (!s.empty() && (s[0] == 'v' || s[0] == 'V'))
        {
            s.erase(0, 1);
        }
        major = minor = patch = 0;
        return (std::sscanf(s.c_str(), "%d.%d.%d", &major, &minor, &patch) >= 2);
    }

    bool isNewerVersion(S32 r_maj, S32 r_min, S32 r_pat)
    {
        const S32 c_maj = LLVersionInfo::instance().getMajor();
        const S32 c_min = LLVersionInfo::instance().getMinor();
        const S32 c_pat = LLVersionInfo::instance().getPatch();
        if (r_maj != c_maj) return r_maj > c_maj;
        if (r_min != c_min) return r_min > c_min;
        return r_pat > c_pat;
    }

    std::string computeSha256Hex(const std::vector<U8>& data)
    {
        unsigned char digest[EVP_MAX_MD_SIZE];
        unsigned int digest_len = 0;
        if (EVP_Digest(data.data(), data.size(), digest, &digest_len, EVP_sha256(), nullptr) != 1)
        {
            return {};
        }
        static const char kHex[] = "0123456789abcdef";
        std::string out;
        out.reserve(digest_len * 2);
        for (unsigned int i = 0; i < digest_len; ++i)
        {
            out.push_back(kHex[(digest[i] >> 4) & 0xF]);
            out.push_back(kHex[digest[i] & 0xF]);
        }
        return out;
    }

    std::string extractExpectedSha256(const std::string& sums_text, const std::string& filename)
    {
        std::istringstream iss(sums_text);
        std::string line;
        while (std::getline(iss, line))
        {
            if (line.find(filename) != std::string::npos)
            {
                std::istringstream ls(line);
                std::string hash;
                if (ls >> hash && hash.size() == 64)
                {
                    std::transform(hash.begin(), hash.end(), hash.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    return hash;
                }
            }
        }
        return {};
    }

    void notifyUpdateFailed(const std::string& reason)
    {
        LL_WARNS("PrismUpdater") << "Auto-update failed: " << reason << LL_ENDL;
        LLSD args;
        args["REASON"] = reason;
        LLNotificationsUtil::add("PrismUpdateFailed", args);
    }
}

void PrismUpdater::checkForUpdatesAsync()
{
    if (!gSavedSettings.getBOOL("PrismAutoUpdateEnabled"))
    {
        return;
    }
    if (hasQaSkipFlag())
    {
        LL_INFOS("PrismUpdater") << "Skipping update check under --autologin/--multiple." << LL_ENDL;
        return;
    }

    LLCoros::instance().launch("PrismUpdater::checkForUpdates",
                               []() { PrismUpdater::checkForUpdatesCoro(); });
}

void PrismUpdater::checkForUpdatesCoro()
{
    LLCore::HttpRequest::policy_t policy = LLCore::HttpRequest::DEFAULT_POLICY_ID;
    auto adapter = std::make_shared<LLCoreHttpUtil::HttpCoroutineAdapter>("PrismUpdateCheck", policy);
    auto request = std::make_shared<LLCore::HttpRequest>();

    auto headers = std::make_shared<LLCore::HttpHeaders>();
    headers->append("User-Agent", "Prism-Viewer");
    headers->append("Accept", "application/vnd.github+json");

    auto options = std::make_shared<LLCore::HttpOptions>();
    options->setFollowRedirects(true);
    options->setTransferTimeout(15);

    LLSD result = adapter->getJsonAndSuspend(request, kLatestReleaseApiUrl, options, headers);
    LLCore::HttpStatus status = LLCoreHttpUtil::HttpCoroutineAdapter::getStatusFromLLSD(result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS]);
    if (!status)
    {
        LL_INFOS("PrismUpdater") << "Update check HTTP status: " << status.toString() << LL_ENDL;
        return;
    }

    LLSD release = result.isArray() && result.size() > 0 ? result[0] : result;
    const std::string tag = release["tag_name"].asString();
    S32 r_maj = 0, r_min = 0, r_pat = 0;
    if (!parseSemVer(tag, r_maj, r_min, r_pat) || !isNewerVersion(r_maj, r_min, r_pat))
    {
        LL_INFOS("PrismUpdater") << "Viewer is up to date (latest tag: " << tag << ")." << LL_ENDL;
        return;
    }

    std::string setup_name;
    std::string setup_url;
    std::string checksums_url;

    const LLSD& assets = release["assets"];
    if (assets.isArray())
    {
        for (LLSD::array_const_iterator it = assets.beginArray(); it != assets.endArray(); ++it)
        {
            const LLSD& asset = *it;
            const std::string name = asset["name"].asString();
            const std::string url = asset["browser_download_url"].asString();
            if (name.find("Setup.exe") != std::string::npos && name.find("Prism-") == 0)
            {
                setup_name = name;
                setup_url = url;
            }
            else if (name == "SHA256SUMS.txt")
            {
                checksums_url = url;
            }
        }
    }

    if (setup_url.empty() || checksums_url.empty())
    {
        LL_WARNS("PrismUpdater") << "Release " << tag << " missing Setup.exe or SHA256SUMS.txt asset." << LL_ENDL;
        return;
    }

    std::string version_str = tag;
    if (!version_str.empty() && (version_str[0] == 'v' || version_str[0] == 'V'))
    {
        version_str.erase(0, 1);
    }

    LLSD args;
    args["VERSION"] = version_str;
    LLNotificationsUtil::add(
        "PrismUpdateAvailable",
        args,
        LLSD(),
        [version_str, setup_name, setup_url, checksums_url](const LLSD& notification, const LLSD& response)
        {
            const S32 option = LLNotificationsUtil::getSelectedOption(notification, response);
            if (option == 0)
            {
                LLCoros::instance().launch(
                    "PrismUpdater::downloadAndInstall",
                    [version_str, setup_name, setup_url, checksums_url]()
                    {
                        PrismUpdater::downloadAndInstallCoro(version_str, setup_name, setup_url, checksums_url);
                    });
            }
        });
}

void PrismUpdater::downloadAndInstallCoro(std::string version_str,
                                          std::string setup_name,
                                          std::string setup_url,
                                          std::string checksums_url)
{
    LL_INFOS("PrismUpdater") << "Downloading Prism " << version_str << " update..." << LL_ENDL;

    LLCore::HttpRequest::policy_t policy = LLCore::HttpRequest::DEFAULT_POLICY_ID;
    auto adapter = std::make_shared<LLCoreHttpUtil::HttpCoroutineAdapter>("PrismUpdateDownload", policy);
    auto request = std::make_shared<LLCore::HttpRequest>();

    auto headers = std::make_shared<LLCore::HttpHeaders>();
    headers->append("User-Agent", "Prism-Viewer");

    auto options = std::make_shared<LLCore::HttpOptions>();
    options->setFollowRedirects(true);
    options->setTransferTimeout(300);

    // 1. Download SHA256SUMS.txt
    LLSD sums_res = adapter->getRawAndSuspend(request, checksums_url, options, headers);
    LLCore::HttpStatus sums_status = LLCoreHttpUtil::HttpCoroutineAdapter::getStatusFromLLSD(sums_res[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS]);
    if (!sums_status)
    {
        notifyUpdateFailed("Could not download SHA256SUMS.txt.");
        return;
    }

    const LLSD::Binary& sums_bin = sums_res[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW].asBinary();
    std::string sums_text(reinterpret_cast<const char*>(sums_bin.data()), sums_bin.size());
    const std::string expected_sha = extractExpectedSha256(sums_text, setup_name);
    if (expected_sha.empty())
    {
        notifyUpdateFailed("Checksum entry not found for " + setup_name);
        return;
    }

    // 2. Download Setup.exe
    LLSD exe_res = adapter->getRawAndSuspend(request, setup_url, options, headers);
    LLCore::HttpStatus exe_status = LLCoreHttpUtil::HttpCoroutineAdapter::getStatusFromLLSD(exe_res[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS]);
    if (!exe_status)
    {
        notifyUpdateFailed("Could not download installer.");
        return;
    }

    const LLSD::Binary& exe_bin = exe_res[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW].asBinary();
    if (exe_bin.empty())
    {
        notifyUpdateFailed("Downloaded installer is empty.");
        return;
    }

    // 3. Verify SHA-256
    const std::string actual_sha = computeSha256Hex(exe_bin);
    if (actual_sha != expected_sha)
    {
        notifyUpdateFailed("SHA-256 verification failed.");
        return;
    }

    // 4. Write to %TEMP%\PrismUpdate\<setup_name>
    wchar_t temp_buf[MAX_PATH] = {};
    if (GetTempPathW(MAX_PATH, temp_buf) == 0)
    {
        notifyUpdateFailed("Could not resolve temporary directory.");
        return;
    }

    std::wstring update_dir = std::wstring(temp_buf) + L"PrismUpdate";
    CreateDirectoryW(update_dir.c_str(), nullptr);

    std::wstring wide_name(setup_name.begin(), setup_name.end());
    std::wstring setup_path = update_dir + L"\\" + wide_name;

    {
        std::ofstream ofs(setup_path, std::ios::binary | std::ios::trunc);
        if (!ofs)
        {
            notifyUpdateFailed("Could not write installer to temporary directory.");
            return;
        }
        ofs.write(reinterpret_cast<const char*>(exe_bin.data()), static_cast<std::streamsize>(exe_bin.size()));
        if (!ofs.good())
        {
            notifyUpdateFailed("Failed while writing installer file.");
            return;
        }
    }

    // 5. Launch Inno Setup silently with CloseApplications + RestartApplications
    std::wstring cmd_line = L"\"" + setup_path +
        L"\" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS /RESTARTAPPLICATIONS";
    std::vector<wchar_t> cmd_buf(cmd_line.begin(), cmd_line.end());
    cmd_buf.push_back(L'\0');

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};

    if (!CreateProcessW(nullptr, cmd_buf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
    {
        notifyUpdateFailed("Could not launch installer process.");
        return;
    }

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    LL_INFOS("PrismUpdater") << "Launched silent installer for Prism " << version_str << "; requesting viewer quit." << LL_ENDL;
    LLAppViewer::instance()->userQuit();
}

#else

void PrismUpdater::checkForUpdatesAsync()
{
}

#endif // LL_WINDOWS
