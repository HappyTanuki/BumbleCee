#include <Utils/ProcessRunner.hpp>

#include <boost/process.hpp>

#include <istream>
#include <sstream>
#include <string>
#include <thread>

namespace bumbleBee {
namespace {
void readAll(std::istream& stream, std::string& destination) {
    std::string line;
    while (std::getline(stream, line)) {
        destination += line;
        destination.push_back('\n');
    }
}
}

std::vector<std::string> ProcessResult::outputLines() const {
    std::vector<std::string> lines;
    std::istringstream stream(standardOutput);
    std::string line;
    while (std::getline(stream, line))
        lines.push_back(line);
    return lines;
}

int ProcessRunner::runStreaming(const ProcessSpec& spec, const std::function<bool(const std::string&)>& onLine) {
    namespace bp = boost::process;

    bp::ipstream standardOutput;
    bp::ipstream standardError;
    bp::child process(
        spec.executable.string(),
        bp::args(spec.arguments),
        bp::std_out > standardOutput,
        bp::std_err > standardError
    );
    // stderr를 비우지 않으면 자식이 파이프에 막힐 수 있다.
    std::string ignoredError;
    std::thread errorReader(readAll, std::ref(standardError), std::ref(ignoredError));

    bool stopped = false;
    std::string line;
    while (std::getline(standardOutput, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (!onLine(line)) {
            stopped = true;
            std::error_code ignored;
            process.terminate(ignored);
            break;
        }
    }
    std::error_code ignored;
    if (process.running(ignored))
        process.wait(ignored);
    errorReader.join();
    return stopped ? -1 : process.exit_code();
}

ProcessResult ProcessRunner::run(const ProcessSpec& spec) {
    namespace bp = boost::process;

    ProcessResult result;
    bp::ipstream standardError;

    if (spec.standardOutputFile.has_value()) {
        bp::child process(
            spec.executable.string(),
            bp::args(spec.arguments),
            bp::std_out > spec.standardOutputFile->string(),
            bp::std_err > standardError
        );
        std::thread errorReader(readAll, std::ref(standardError), std::ref(result.standardError));
        process.wait();
        errorReader.join();
        result.exitCode = process.exit_code();
        return result;
    }

    bp::ipstream standardOutput;
    bp::child process(
        spec.executable.string(),
        bp::args(spec.arguments),
        bp::std_out > standardOutput,
        bp::std_err > standardError
    );

    std::thread outputReader(readAll, std::ref(standardOutput), std::ref(result.standardOutput));
    std::thread errorReader(readAll, std::ref(standardError), std::ref(result.standardError));

    process.wait();
    outputReader.join();
    errorReader.join();
    result.exitCode = process.exit_code();
    return result;
}

}
