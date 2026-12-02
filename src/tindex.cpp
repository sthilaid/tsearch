#include "index.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono;
using std::ifstream;
using std::ofstream;
using std::string;
using std::string_view;
using std::vector;


//-----------------------------------------------------------------------------
// main

template<typename T> T min(T a, T b) { return a<b ? a : b; }
template<typename T> T max(T a, T b) { return a>=b ? a : b; }

bool ParseArguments(
    const vector<string_view> args,
    string_view& outputFile,
    vector<string>& inputFiles,
    bool& verbose,
    vector<string_view>& extensions,
    u32& threadCount,
    string_view& filesList,
    bool& showProgress)
{
    static constexpr const char* usageStr = "Usage: tindex [OPTION].. FILES\n";
    bool parsingFiles = false;
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i][0] == '-')  {
            if (parsingFiles)
                return false;

            if (args[i] == "-v" || args[i] == "--verbose") {
                verbose = true;
            } else if ((args[i] == "-o" || args[i] == "--output") && i + 1 < args.size() ) {
                outputFile = args[++i]; // Consume the next argument as the value
            } else if ((args[i] == "-t" || args[i] == "--thread-count") && i + 1 < args.size() ) {
                threadCount = max(1, atoi(args[++i].data())); // Consume the next argument as the value
            } else if ((args[i] == "-e" || args[i] == "--extension") && i + 1 < args.size() ) {
                extensions.push_back(args[++i]); // Consume the next argument as the value
            } else if ((args[i] == "-l" || args[i] == "--list") && i + 1 < args.size() ) {
                filesList = args[++i];
            } else if ((args[i] == "-p" || args[i] == "--progress")) {
                showProgress = true;
            } else if (args[i] == "--help") {
                printf("%s", usageStr);
                printf("Options:\n");
                printf("-v, --verbose       More verbose output during indexing\n");
                printf("-o, --output        Where to output the serialized index, by default it will be '.tsearch'\n");
                printf("-t, --thread-count  Number of threads used during indexation\n");
                printf("-e, --extension     String used to selct files of certain extensions, like '.cpp'. Can be multiple.\n");
                printf("-l, --list          File that contains a list of files to be indexed.\n");
                printf("-p, --progress      Shows progress every 10%% in the output\n");
                printf("--help              Print this help details\n");
                return false;
            }
        }
        else {
            parsingFiles = true;
            inputFiles.push_back(args[i].data());
        }
    }


    const bool parsedOK = inputFiles.size() > 0 || !filesList.empty();
    if (!parsedOK)
    {
        printf("%s", usageStr);
        printf("Try 'tindex --help' for more information.\n");
    }

    return parsedOK;
}

void resolve_dirs(vector<string>& inputFiles, const vector<string_view>& extensions, auto& it, u32& totalBytes)
{
    const std::filesystem::path filePath = PathFromUtf8(*it);
    if (!std::filesystem::exists(filePath))
    {
        it = inputFiles.erase(it); // remove links
    }
    else if (std::filesystem::is_directory(filePath))
    {
        it = inputFiles.erase(it);
        for (auto dirIt : std::filesystem::directory_iterator(filePath))
       {
            it = inputFiles.insert(it, Utf8FromPath(std::filesystem::absolute(dirIt.path())));
        }        
    }
    else if (!extensions.empty())
    {
        const string ext = Utf8FromPath(filePath.extension());
        auto extIt = std::find(extensions.begin(), extensions.end(), ext);
        if (extIt == extensions.end())
        {
            it = inputFiles.erase(it);
        }
        else
        {
            ++it; // keep it, extension valid
            totalBytes += std::filesystem::file_size(filePath);
        }
    }
    else
    {
        ++it; // keep all files
        totalBytes += std::filesystem::file_size(filePath);
    }
}

int main(int argc, const char** argv)
{
    // Skip argv[0] (the program name)
    const vector<string> utf8Args = Utf8Arguments(argc, argv);
    const vector<string_view> args(utf8Args.begin(), utf8Args.end());

    bool verbose = false;
    string_view outputFile = ".tindex";
    u32 threadCountParam = 8;
    vector<string> inputFiles;
    vector<string_view> extensions;
    string_view filesList = "";
    bool showProgress = false;

    if (ParseArguments(args, outputFile, inputFiles, verbose, extensions, threadCountParam, filesList, showProgress)) {

        if (!filesList.empty()) {
            const std::filesystem::path fileListPath = PathFromUtf8(filesList);
            ifstream fileListStream { fileListPath };
            if (fileListStream.is_open())
            {
                string filePath;
                while(std::getline(fileListStream, filePath))
                {
                    inputFiles.push_back(filePath);
                }
            }
        }
        
        u32 totalBytes = 0;
        auto it=inputFiles.begin();
        while (it != inputFiles.end()) {
            resolve_dirs(inputFiles, extensions, it, totalBytes);
        }

        const std::filesystem::path outputPath = PathFromUtf8(outputFile);
        string absoluteOutputFile = Utf8FromPath(std::filesystem::absolute(outputPath));

        std::atomic<u32> progress = 0;

        auto start = steady_clock::now();
        const u32 totalFiles = inputFiles.size();
        auto indexFun = [&inputFiles, totalFiles, verbose, showProgress, &progress, start] (Index& index, u32 threadID, u32 from, u32 to) {
            for (int i=from; i<to; ++i) {
                const string& f = inputFiles[i];
                const u32 precount = index.TrigramCount();
                index.IndexFile(f, verbose);
                const u32 postcount = index.TrigramCount();
                if (verbose)
                    printf("[%d - %d/%d] %s - %d new trigrams - total: %d\n", threadID, i-from+1, to-from, f.data(), (postcount-precount), postcount);
                if (showProgress) {
                    const u32 current = ++progress;
                    const float prevRatio = (current-1) / static_cast<float>(totalFiles);
                    const float ratio = current / static_cast<float>(totalFiles);
                    if (static_cast<int>(prevRatio*10.0f) != static_cast<int>(ratio*10.0f)) {
                        auto end = steady_clock::now();
                        auto elapsed = end - start;
                        printf("[progress] %d0%% (%d/%d) in %.4f secs\n",
                               static_cast<int>(ratio*10), current, totalFiles, duration<float>(elapsed).count());
                    }
                }
            }};

        const u32 threadCount = max<u32>(1, min<u32>(threadCountParam, totalFiles));
        vector<Index> indexes;
        indexes.resize(threadCount);
        for (Index& i : indexes) i.Init(absoluteOutputFile);
        
        vector<std::jthread> threads;
        threads.resize(threadCount);
        
        const u32 filesPerThread = totalFiles / threadCount;
        for (u32 t=0; t<threadCount; ++t)
        {
            const u32 from = t*filesPerThread;
            const u32 to = (t+1)*filesPerThread;
            threads[t] = std::jthread(indexFun, std::ref(indexes[t]), t, from, to);
            //printf("thread %d from %d to %d\n", t, from, to);
        }
        for (u32 t=0; t<threadCount; ++t) threads[t].join();

        if (verbose)
        {
            auto end = steady_clock::now();
            auto elapsed = end - start;
            printf("Indexation finished in %.4f secs.\n", duration<float>(elapsed).count());
            start = end;
        }
        
        for (u32 t=1; t<threadCount; ++t) indexes[0].Merge(std::move(indexes[t]));
        const Index& newIndex = indexes[0];

        if (verbose)
        {
            auto end = steady_clock::now();
            auto elapsed = end - start;

            printf("Indexation Merging in %.4f secs. Indexed %d kB (avg: %.2f kB/sec)\n",
                   duration<float>(elapsed).count(),
                   totalBytes/1000, totalBytes / (1000*duration<float>(elapsed).count()));
            start = end;
        }

        ofstream indexFile { outputPath, std::ios::binary };
        if (indexFile.is_open())
        {
            auto [data,in,out] = zpp::bits::data_in_out();
            std::ignore = out(newIndex);

            auto processed = out.processed_data();
            indexFile.write(reinterpret_cast<const char*>(processed.data()), processed.size());
            //newIndex.Serialize(indexFile);
        }

        const u32 indexFileSize = std::filesystem::file_size(outputPath);
        if (verbose)
        {
            auto end = steady_clock::now();
            auto elapsed = end - start;
            printf("index serialization %s (%.2u kB) finished in %.4f secs.\n", outputPath.c_str(), indexFileSize/1000, duration<float>(elapsed).count());
        }
        else
        {
            auto end = steady_clock::now();
            auto elapsed = end - start;
            printf("Indexed %u files (%.2u kB) in %.4f secs.\n", newIndex.FilesCount(), indexFileSize/1000, duration<float>(elapsed).count());
        }
    } 

    return 0;
}
