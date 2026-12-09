#include <Settings/SettingsManager.hpp>
#include <dpp/nlohmann/json.hpp>
#include <Utils/ProcessRunner.hpp>
#include <fstream>
#include <sstream>

namespace bumbleBee {

std::string SettingsManager::TOKEN = "";
std::string SettingsManager::YTDLP_CMD = "./yt-dlp";
std::string SettingsManager::FFMPEG_CMD = "./ffmpeg";
dpp::loglevel SettingsManager::LOGLEVEL = dpp::ll_debug;
bool SettingsManager::REGISTER_COMMAND = false;
std::string SettingsManager::HERMES_API_URL = "";
std::string SettingsManager::HERMES_API_KEY = "";
std::vector<std::string> SettingsManager::HERMES_ALLOWED_USERS = {};
int SettingsManager::HERMES_TIMEOUT_SECONDS = 3600;
std::string SettingsManager::HERMES_STATE_PATH = "/state/hermes-sessions.json";
std::string SettingsManager::HERMES_MODEL = "";
std::string SettingsManager::HERMES_PROVIDER = "";
std::string SettingsManager::HERMES_DM_MODEL = "";
std::string SettingsManager::HERMES_DM_PROVIDER = "";
int SettingsManager::HERMES_DM_IDLE_SECONDS = 300;
std::string SettingsManager::GUEST_LLM_URL = "";
std::string SettingsManager::GUEST_LLM_API_KEY = "";
std::string SettingsManager::GUEST_LLM_MODEL = "";
std::string SettingsManager::GUEST_SEARCH_URL = "";
std::string SettingsManager::GUEST_SYSTEM_PROMPT = "";
int SettingsManager::GUEST_HISTORY_TURNS = 8;
int SettingsManager::GUEST_TIMEOUT_SECONDS = 300;

bool SettingsManager::validateToken() {
    nlohmann::json response;
    const ProcessResult curlLookup = ProcessRunner::run({
        .executable = "/usr/bin/which",
        .arguments = {"curl"}
    });
    const std::vector<std::string> curlLines = curlLookup.outputLines();
    if (curlLines.empty()) {
        std::cout << "curl is unavaliable. unresolable error please install curl." << std::endl;
        return false;
    }
    const std::string& curl = curlLines.front();

    const ProcessResult tokenCheck = ProcessRunner::run({
        .executable = curl,
        .arguments = {
            "-sX",
            "GET",
            "https://discord.com/api/v10/users/@me",
            "-H",
            std::string("Authorization: ") + "Bot " + TOKEN
        }
    });
    std::stringstream ss(tokenCheck.standardOutput);
    ss >> response;

    if (response.contains("message") && response["message"] == "401: Unauthorized") {
        std::cout << "Token is invalid" << std::endl;
        return false;
    }
    else
        return true;
}

bool SettingsManager::load() {
    nlohmann::json configdocument;
    try {
        std::ifstream configfile("config.json");
        if (!configfile) {
            saveToFile();
            return false;
        }
        configfile >> configdocument;

        TOKEN = configdocument["TOKEN"];

        if (!validateToken())
            return false;

        YTDLP_CMD = configdocument["YTDLP_CMD"];
        FFMPEG_CMD = configdocument["FFMPEG_CMD"];

        std::string level = configdocument["LOGLEVEL"];
        
        std::transform(level.begin(), level.end(), level.begin(), ::tolower);
        if (level == "trace")
            LOGLEVEL = dpp::ll_trace;
        else if (level == "debug")
            LOGLEVEL = dpp::ll_debug;
        else if (level == "warning")
            LOGLEVEL = dpp::ll_warning;
        else if (level == "error")
            LOGLEVEL = dpp::ll_error;
        else if (level == "critical")
            LOGLEVEL = dpp::ll_critical;
        else // 값이 병신같을때 기본값으로 ll_info 부여
            LOGLEVEL = dpp::ll_info;

        REGISTER_COMMAND = configdocument["CLEAR_PREVIOUS_COMMAND"];

        // Hermes 채팅 키는 선택 사항: 없을 때 type_error로 config 전체를 재작성하지 않도록 value() 사용
        HERMES_API_URL = configdocument.value("HERMES_API_URL", std::string());
        HERMES_API_KEY = configdocument.value("HERMES_API_KEY", std::string());
        HERMES_ALLOWED_USERS = configdocument.value("HERMES_ALLOWED_USERS", std::vector<std::string>());
        HERMES_TIMEOUT_SECONDS = configdocument.value("HERMES_TIMEOUT_SECONDS", 3600);
        HERMES_STATE_PATH = configdocument.value("HERMES_STATE_PATH", std::string("/state/hermes-sessions.json"));
        HERMES_MODEL = configdocument.value("HERMES_MODEL", std::string());
        HERMES_PROVIDER = configdocument.value("HERMES_PROVIDER", std::string());
        HERMES_DM_MODEL = configdocument.value("HERMES_DM_MODEL", std::string());
        HERMES_DM_PROVIDER = configdocument.value("HERMES_DM_PROVIDER", std::string());
        HERMES_DM_IDLE_SECONDS = configdocument.value("HERMES_DM_IDLE_SECONDS", 300);
        GUEST_LLM_URL = configdocument.value("GUEST_LLM_URL", std::string());
        GUEST_LLM_API_KEY = configdocument.value("GUEST_LLM_API_KEY", std::string());
        GUEST_LLM_MODEL = configdocument.value("GUEST_LLM_MODEL", std::string());
        GUEST_SEARCH_URL = configdocument.value("GUEST_SEARCH_URL", std::string());
        GUEST_SYSTEM_PROMPT = configdocument.value("GUEST_SYSTEM_PROMPT", std::string());
        GUEST_HISTORY_TURNS = configdocument.value("GUEST_HISTORY_TURNS", 8);
        GUEST_TIMEOUT_SECONDS = configdocument.value("GUEST_TIMEOUT_SECONDS", 300);
    }
    catch (const nlohmann::json::type_error& e) {
        saveToFile();
        return load();
    }
    catch (const nlohmann::json::parse_error& e) {
        saveToFile();
        return load();
    }
    return true;
}

void SettingsManager::saveToFile() {
    nlohmann::json configdocument;

    configdocument["TOKEN"] = TOKEN;
    configdocument["YTDLP_CMD"] = YTDLP_CMD;
    configdocument["FFMPEG_CMD"] = FFMPEG_CMD;

    switch (LOGLEVEL) {
    case dpp::ll_trace:
        configdocument["LOGLEVEL"] = "trace";
        break;
    case dpp::ll_debug:
        configdocument["LOGLEVEL"] = "debug";
        break;
    case dpp::ll_info:
        configdocument["LOGLEVEL"] = "info";
        break;
    case dpp::ll_warning:
        configdocument["LOGLEVEL"] = "warning";
        break;
    case dpp::ll_error:
        configdocument["LOGLEVEL"] = "error";
        break;
    default:
        configdocument["LOGLEVEL"] = "critical";
        break;
    }
    
    configdocument["CLEAR_PREVIOUS_COMMAND"] = REGISTER_COMMAND;
    configdocument["HERMES_API_URL"] = HERMES_API_URL;
    configdocument["HERMES_API_KEY"] = HERMES_API_KEY;
    configdocument["HERMES_ALLOWED_USERS"] = HERMES_ALLOWED_USERS;
    configdocument["HERMES_TIMEOUT_SECONDS"] = HERMES_TIMEOUT_SECONDS;
    configdocument["HERMES_STATE_PATH"] = HERMES_STATE_PATH;
    configdocument["HERMES_MODEL"] = HERMES_MODEL;
    configdocument["HERMES_PROVIDER"] = HERMES_PROVIDER;
    configdocument["HERMES_DM_MODEL"] = HERMES_DM_MODEL;
    configdocument["HERMES_DM_PROVIDER"] = HERMES_DM_PROVIDER;
    configdocument["HERMES_DM_IDLE_SECONDS"] = HERMES_DM_IDLE_SECONDS;
    configdocument["GUEST_LLM_URL"] = GUEST_LLM_URL;
    configdocument["GUEST_LLM_API_KEY"] = GUEST_LLM_API_KEY;
    configdocument["GUEST_LLM_MODEL"] = GUEST_LLM_MODEL;
    configdocument["GUEST_SEARCH_URL"] = GUEST_SEARCH_URL;
    configdocument["GUEST_SYSTEM_PROMPT"] = GUEST_SYSTEM_PROMPT;
    configdocument["GUEST_HISTORY_TURNS"] = GUEST_HISTORY_TURNS;
    configdocument["GUEST_TIMEOUT_SECONDS"] = GUEST_TIMEOUT_SECONDS;

    std::ofstream configFile("config.json");
    if (configFile.is_open()) {
        configFile << configdocument.dump(4);
        configFile.close();
    }
}
}