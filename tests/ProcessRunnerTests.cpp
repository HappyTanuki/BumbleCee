#include <Utils/ProcessRunner.hpp>

#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {
int childMain(int argc, char** argv) {
    if (argc < 4)
        return 90;
    std::cout << argv[2] << "\n" << argv[3] << "\n";
    std::cerr << "child diagnostic\n";
    return 37;
}
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--child-echo")
        return childMain(argc, argv);

    const bumbleBee::ProcessResult result = bumbleBee::ProcessRunner::run({
        .executable = argv[0],
        .arguments = {"--child-echo", "argument with spaces", "literal;not-a-shell-command"}
    });

    if (result.exitCode != 37) {
        std::cerr << "expected exit code 37, got " << result.exitCode << "\n";
        return 1;
    }
    if (result.standardOutput != "argument with spaces\nliteral;not-a-shell-command\n") {
        std::cerr << "unexpected stdout: " << result.standardOutput << "\n";
        return 2;
    }
    if (result.standardError != "child diagnostic\n") {
        std::cerr << "unexpected stderr: " << result.standardError << "\n";
        return 3;
    }
    const std::vector<std::string> lines = result.outputLines();
    if (lines != std::vector<std::string>{"argument with spaces", "literal;not-a-shell-command"}) {
        std::cerr << "unexpected line splitting\n";
        return 4;
    }

    const std::filesystem::path outputPath =
        std::filesystem::temp_directory_path() / "bumblecee-process-runner-test.out";
    const bumbleBee::ProcessResult fileResult = bumbleBee::ProcessRunner::run({
        .executable = argv[0],
        .arguments = {"--child-echo", "file output", "second line"},
        .standardOutputFile = outputPath
    });
    std::ifstream outputFile(outputPath, std::ios::binary);
    const std::string fileContents{
        std::istreambuf_iterator<char>(outputFile),
        std::istreambuf_iterator<char>()
    };
    std::filesystem::remove(outputPath);
    if (fileResult.exitCode != 37 || !fileResult.standardOutput.empty() ||
        fileContents != "file output\nsecond line\n") {
        std::cerr << "stdout file redirection failed\n";
        return 5;
    }
    return 0;
}
