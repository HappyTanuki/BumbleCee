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

int ProcessRunner::runStreaming(const ProcessSpec&, const std::function<bool(const std::string&)>&) {
    return -2;  // RED: 미구현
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
