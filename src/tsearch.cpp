#include "index.h"
#include "sockets.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace std::chrono;
using std::ifstream;
using std::ofstream;
using std::string;
using std::string_view;
using std::vector;

//-----------------------------------------------------------------------------
// main

bool ParseArguments(
    const vector<string_view> args,
    string_view& indexFile,
    string_view& search,
    bool& incensitive,
    bool& verbose,
    bool& useService,
    int& port,
    vector<string_view>& extensions)
{
    static constexpr const char* usageStr = "Usage: tsearch [OPTION]..PATTERN\n";
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i][0] == '-')  {
            if (args[i] == "-v" || args[i] == "--verbose") {
                verbose = true;
            } else if (args[i] == "-i") {
                incensitive = true;
            } else if (args[i] == "-s" || args[i] == "--service") {
                useService = true;
            } else if (args[i] == "-p" || args[i] == "--port") {
                port = atoi(args[++i].data());
            } else if (args[i] == "-e" || args[i] == "--extension") {
                extensions.push_back(args[++i]);
            } else if ((args[i] == "-f" || args[i] == "--index-file") && i + 1 < args.size() ) {
                indexFile = args[++i]; // Consume the next argument as the value
            } else if (args[i] == "--help") {
                printf("%s", usageStr);
                printf("Options:\n");
                printf("  -v, --verbose         more verbose output\n");
                printf("  -i,                   case insensitive search\n");
                printf("  -s, --service         use tservice backend for search\n");
                printf("  -p, --port            service port for 127.0.0.1\n");
                printf("  -f, --index-file      index file to use for search (pass as next argument)\n");
                printf("  -e, --extension       limit search to files with provided extension.\n");
                return false;
            }
        }
        else {
            search = args[i];
            return true; // only one search argument, last one
        }
    }

    printf("%s", usageStr);
    printf("Try 'tsearch --help' for more information.\n");
    return false;
}

int main(int argc, const char** argv)
{
    // Skip argv[0] (the program name)
    const vector<string> utf8Args = Utf8Arguments(argc, argv);
    const vector<string_view> args(utf8Args.begin(), utf8Args.end());

    int port = c_DefaultPort;
    bool verbose = false;
    bool incensitive = false;
    bool useService = false;
    string_view indexPath = ".tindex";
    string_view search = "";
    vector<string_view> extensions;

    if (ParseArguments(args, indexPath, search, incensitive, verbose, useService, port, extensions)) {
        auto start = steady_clock::now();

        if (useService)
        {
            sock_init();

            sock_t s = socket(AF_INET, SOCK_STREAM, 0);
            if (s == BAD_SOCK) { std::cerr << "socket failed\n"; return 1; }

            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_port = htons(port);
            inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

            if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
                std::cerr << "connect failed (is the server running?)\n";
                return 1;
            }

            if (send_msg(s, string{search}))
            {
                u32 resultCount = 0;
                std::string ext;
                std::string result;
                while(true) {
                    ext.clear();
                    result.clear();
                    if (!recv_msg(s, ext)) break;
                    if (ext == c_EndMessage) break; // intentional end of results
                    if (!recv_msg(s, result)) break; // expecting second msg in this result transmission
                    else if (ext.empty() || std::find(extensions.begin(), extensions.end(), ext) != extensions.end()) {
                        std::cout << result << "\n";
                        ++resultCount;
                    }
                }
                auto end = steady_clock::now();
                printf("Search found %d results in %.4f secs.\n", resultCount, duration<float>(end-start).count());
            }
            sock_close(s);
        }
        else
        {
            const std::filesystem::path indexFilePath = PathFromUtf8(indexPath);
            ifstream indexFile { indexFilePath, std::ios::binary };
            if (indexFile.is_open())
            {
                vector<std::byte> indexData(std::filesystem::file_size(indexFilePath));
                indexFile.read(reinterpret_cast<char*>(indexData.data()), static_cast<std::streamsize>(indexData.size()));
                if (!indexFile) {
                    printf("Error: error in reading index file.\n");
                    return 1; // short read or I/O error
                }
            
                Index index {};
                zpp::bits::in in { indexData };
                std::ignore = in(index);

                string absoluteIndexFilePath = Utf8FromPath(std::filesystem::absolute(indexFilePath));
                index.Init(absoluteIndexFilePath);

                printf("index file: %s\n", indexPath.data());
                if (verbose)
                {
                    auto end = steady_clock::now();
                    printf("%s deserialization finished in %.4f secs.\n", absoluteIndexFilePath.data(), duration<float>(end-start).count());
                }

                start = steady_clock::now();

                printf("%sSearch for \"%s\":\n", (incensitive ? "Case Insensitive " : ""), search.data());
                vector<SearchResult> results = index.Search(search, incensitive);
                auto end = steady_clock::now();

                u32 resultsCount = 0;
                for (const SearchResult& result : results) {
                    if (result.extension.empty() || std::find(extensions.begin(), extensions.end(), result.extension) != extensions.end()) {
                        printf("%s\n", result.result.data());
                        ++resultsCount;
                    }
                }
                printf("Search found %u results in %.4f secs.\n", resultsCount, duration<float>(end-start).count());
            } else {
                printf("Error: Failed to open the index file :%s\n.", indexPath.data());
                return 1;
            }
        }
    } 

    return 0;
}

