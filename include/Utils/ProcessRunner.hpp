#pragma once

#include <filesystem>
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
};

}
