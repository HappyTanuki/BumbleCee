#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace bumbleBee {

struct ProcessSpec {
    std::filesystem::path executable;
    std::vector<std::string> arguments;
    std::optional<std::filesystem::path> standardOutputFile;
};

struct ProcessResult {
    int exitCode{-1};
    std::string standardOutput;
    std::string standardError;

    std::vector<std::string> outputLines() const;
};

class ProcessRunner {
public:
    static ProcessResult run(const ProcessSpec& spec);
    /// @brief stdout을 줄 단위로 콜백한다. 콜백이 false를 반환하면 프로세스를 끝내고 돌아온다.
    /// @return 종료 코드(중단했으면 -1)
    static int runStreaming(const ProcessSpec& spec, const std::function<bool(const std::string&)>& onLine);
};

}
