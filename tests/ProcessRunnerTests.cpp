#include <Utils/ProcessRunner.hpp>

#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {
int childLines() {
    // 세 줄을 천천히 내보낸다(스트리밍 중단 확인용)
    for (const char* line : {"first", "second", "third"}) {
        std::cout << line << std::endl;
    }
    std::cout.flush();
    return 0;  // 정상 종료
}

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
    if (argc > 1 && std::string(argv[1]) == "--child-lines")
        return childLines();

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

    // 스트리밍: 모든 줄을 순서대로 받는다.
    std::vector<std::string> streamed;
    const int streamCode = bumbleBee::ProcessRunner::runStreaming(
        {.executable = argv[0], .arguments = {"--child-lines"}},
        [&](const std::string& line) { streamed.push_back(line); return true; });
    if (streamCode != 0 || streamed != std::vector<std::string>{"first", "second", "third"}) {
        std::cerr << "streaming lines wrong, code " << streamCode << "\n";
        return 6;
    }
    // 콜백이 false를 반환하면 거기서 멈춘다.
    streamed.clear();
    const int stopCode = bumbleBee::ProcessRunner::runStreaming(
        {.executable = argv[0], .arguments = {"--child-lines"}},
        [&](const std::string& line) { streamed.push_back(line); return line != "second"; });
    if (stopCode != -1 || streamed != std::vector<std::string>{"first", "second"}) {
        std::cerr << "streaming stop wrong, code " << stopCode << "\n";
        return 7;
    }
    return 0;
}
