#include <Audio/TrackPreparer.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--emit-opus") {
        std::cout << "prepared opus bytes";
        return 0;
    }

    const std::filesystem::path cacheDirectory =
        std::filesystem::temp_directory_path() / "bumblecee-track-preparer-test";
    std::filesystem::remove_all(cacheDirectory);

    bumbleBee::TrackPreparer preparer(cacheDirectory);
    const bumbleBee::PreparedTrack prepared = preparer.prepare(
        "track-id",
        {
            .executable = argv[0],
            .arguments = {"--emit-opus"}
        }
    );

    if (!prepared.ready || prepared.path != cacheDirectory / "track-id.opus") {
        std::cerr << "track was not published at the final path\n";
        return 1;
    }
    if (std::filesystem::exists(cacheDirectory / "track-id.opus.part")) {
        std::cerr << "partial file remained after success\n";
        return 2;
    }
    std::ifstream input(prepared.path, std::ios::binary);
    const std::string contents{
        std::istreambuf_iterator<char>(input),
        std::istreambuf_iterator<char>()
    };
    std::filesystem::remove_all(cacheDirectory);
    if (contents != "prepared opus bytes") {
        std::cerr << "prepared bytes differ from process stdout\n";
        return 3;
    }
    return 0;
}
