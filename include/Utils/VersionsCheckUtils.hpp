#pragma once
#include <dpp/dpp.h>
#include "ProcessRunner.hpp"
#include "../Settings/SettingsManager.hpp"

namespace bumbleBee {
class VersionsCheckUtils {
public:
    static bool validateFFMPEG(std::shared_ptr<dpp::cluster> cluster) {
        const ProcessResult result = ProcessRunner::run({
            .executable = SettingsManager::getFFMPEG_CMD(),
            .arguments = {"-version"}
        });
        const std::vector<std::string> lines = result.outputLines();
        const bool valid = result.exitCode == 0 && !lines.empty() && lines.front().compare(0, 6, "ffmpeg") == 0;
        if (!valid)
            cluster->log(dpp::ll_error, "ffmpeg is unavailable; provide it through the application package or configured path");
        return valid;
    }

    static bool validateYTDLP(std::shared_ptr<dpp::cluster> cluster) {
        const ProcessResult result = ProcessRunner::run({
            .executable = SettingsManager::getYTDLP_CMD(),
            .arguments = {"--version"}
        });
        const std::vector<std::string> lines = result.outputLines();
        const bool valid = result.exitCode == 0 && !lines.empty();
        if (!valid)
            cluster->log(dpp::ll_error, "yt-dlp is unavailable; provide it through the application package or configured path");
        return valid;
    }

    static bool validateYTDLPFFMPEGBinary(std::shared_ptr<dpp::cluster> cluster) {
        cluster->log(dpp::ll_info, "Checking if yt-dlp and ffmpeg is available...");
        return validateFFMPEG(cluster) && validateYTDLP(cluster);
    }

    static void updateytdlp(std::shared_ptr<dpp::cluster> cluster) {
        cluster->log(dpp::ll_info, "Checking if yt-dlp update is available...");
        const ProcessResult result = ProcessRunner::run({
            .executable = SettingsManager::getYTDLP_CMD(),
            .arguments = {"-U"}
        });
        for (const std::string& line : result.outputLines())
            cluster->log(dpp::ll_info, line);
        if (result.exitCode != 0)
            cluster->log(dpp::ll_warning, "yt-dlp update check failed: " + result.standardError);
    }
};
}
