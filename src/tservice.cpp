#include "index.h"
#include "sockets.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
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

bool ParseArguments(const vector<string_view> args, bool& verbose, int& port, string_view& indexFile, bool& kill)
{
    static constexpr const char* usageStr = "Usage: tsearch [OPTION]..PATTERN\n";
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i][0] == '-')  {
            if (args[i] == "-v" || args[i] == "--verbose") {
                verbose = true;
            } else if (args[i] == "-p" || args[i] == "--port") {
                port = atoi(args[++i].data());
            } else if (args[i] == "-k" || args[i] == "--kill") {
                kill = true;
            } else if ((args[i] == "-f" || args[i] == "--index-file") && i + 1 < args.size() ) {
                indexFile = args[++i]; // Consume the next argument as the value
            } else if (args[i] == "--help") {
                printf("%s", usageStr);
                printf("Options:\n");
                printf("  -v, --verbose         more verbose output\n");
                printf("  -p, --port            service port for 127.0.0.1\n");
                printf("  -k, --kill            kill the service\n");
                printf("  -f, --index-file      index file to use for search (pass as next argument)\n");
                return false;
            } else {
                printf("unknown argument: \"%s\". Exiting.\n", args[i].data());
                return false;
            }
        }
    }
    return true;
}

int main(int argc, const char** argv)
{
    // Skip argv[0] (the program name)
    const vector<string> utf8Args = Utf8Arguments(argc, argv);
    const vector<string_view> args(utf8Args.begin(), utf8Args.end());

    bool verbose = false;
    bool kill = false;
    int port = c_DefaultPort;
    string_view indexPath = ".tindex";

    if (ParseArguments(args, verbose, port, indexPath, kill)) {
        if (kill)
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
            send_msg(s, c_KillMessage);
            sock_close(s);
            return 0;
        }
        auto start = steady_clock::now();
        const std::filesystem::path indexFilePath = PathFromUtf8(indexPath);
        ifstream indexFile { indexFilePath, std::ios::binary };
        if (indexFile.is_open())
        {
            printf("Opening index %s.\n", indexPath.data());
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

            printf("opened %s indexing %u files\n", indexPath.data(), index.FilesCount());
            if (verbose)
            {
                auto end = steady_clock::now();
                printf("%s deserialization finished in %.4f secs.\n", absoluteIndexFilePath.data(), duration<float>(end-start).count());
            }
            
            sock_init();

            sock_t listener = socket(AF_INET, SOCK_STREAM, 0);
            if (listener == BAD_SOCK) { std::cerr << "socket failed\n"; return 1; }

            int yes = 1;
            setsockopt(listener, SOL_SOCKET, SO_REUSEADDR,
                       reinterpret_cast<const char*>(&yes), sizeof(yes));

            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_port = htons(port);
            inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);   // localhost only

            if (bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
                listen(listener, 1) != 0) {
                std::cerr << "bind/listen failed\n";
                return 1;
            }
            std::cout << "Listening on 127.0.0.1:" << port << "\n";

            while (true)
            {
                sock_t client = accept(listener, nullptr, nullptr);
                if (client == BAD_SOCK) { std::cerr << "accept failed\n"; return 1; }

                std::string searchQuery;
                if (!recv_msg(client, searchQuery))
                    continue;

                if (searchQuery == c_KillMessage) {
                    printf("Service termined from external message.\n");
                    return 0; // end process
                }

                if (verbose)
                    printf("tservice received query: %s\n", searchQuery.data());
                
                start = steady_clock::now();

                constexpr bool incensitive = false; // TODO
                vector<SearchResult> results = index.Search(searchQuery, incensitive);

                if (verbose)
                {
                    auto end = steady_clock::now();
                    printf("tservice found %zu results in %.4f secs.\n", results.size(), duration<float>(end-start).count());
                    start = end;
                }
                for (const SearchResult& res : results) {
                    send_msg(client, res.extension);
                    send_msg(client, res.result);
                }
                send_msg(client, c_EndMessage);

                if (verbose)
                {
                    auto end = steady_clock::now();
                    printf("tservice sent %zu results in %.4f secs.\n", results.size(), duration<float>(end-start).count());
                }
                
                sock_close(client);
            }
            sock_close(listener);
        } else {
            printf("Error: Failed to open the index file :%s.\n", indexPath.data());
            return 1;
        }
    } 

    return 0;
}
