// main() for builds without libFuzzer (gcc, or clang without the runtime): replays files and directories,
// and with --mutate=N derives N random edits of every input. Same entry point, same sanitizers; no coverage
// guidance. libFuzzer builds (the CI job) do not link this file.
//
//   fuzz_patch_json [--mutate=N] [--seed=S] [--dict=patch.dict] [--max_len=BYTES] <file|dir>...
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size);

namespace
{
   namespace fs = std::filesystem;

   std::vector<uint8_t> readFile(const fs::path& path)
   {
      std::ifstream in(path, std::ios::binary);
      return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
   }

   // libFuzzer dictionary format: optional `name=` then a quoted string with \\ \" \xNN escapes.
   std::vector<std::vector<uint8_t>> readDictionary(const fs::path& path)
   {
      std::vector<std::vector<uint8_t>> tokens;
      std::ifstream in(path);
      std::string line;
      while (std::getline(in, line))
      {
         const size_t open = line.find('"');
         const size_t close = line.rfind('"');
         if (line.empty() || line[0] == '#' || open == std::string::npos || close <= open)
            continue;
         std::vector<uint8_t> token;
         for (size_t i = open + 1; i < close; ++i)
         {
            if (line[i] == '\\' && i + 1 < close)
            {
               if (line[i + 1] == 'x' && i + 3 < close)
               {
                  token.push_back(static_cast<uint8_t>(std::strtoul(line.substr(i + 2, 2).c_str(), nullptr, 16)));
                  i += 3;
               }
               else
               {
                  token.push_back(static_cast<uint8_t>(line[++i]));
               }
            }
            else
            {
               token.push_back(static_cast<uint8_t>(line[i]));
            }
         }
         tokens.push_back(std::move(token));
      }
      return tokens;
   }

   void mutate(std::vector<uint8_t>& bytes, std::mt19937_64& rng, const std::vector<std::vector<uint8_t>>& dict, size_t maxLen)
   {
      const int edits = 1 + static_cast<int>(rng() % 6);
      for (int e = 0; e < edits; ++e)
      {
         if (bytes.empty())
            bytes.push_back(static_cast<uint8_t>(rng()));
         const size_t at = rng() % bytes.size();
         switch (rng() % 7)
         {
            case 0:
               bytes[at] ^= static_cast<uint8_t>(1u << (rng() % 8));
               break;
            case 1:
               bytes[at] = static_cast<uint8_t>(rng());
               break;
            case 2:
               bytes.erase(bytes.begin() + static_cast<long>(at),
                           bytes.begin() + static_cast<long>(std::min(bytes.size(), at + 1 + rng() % 16)));
               break;
            case 3:
            {
               const size_t len = 1 + rng() % std::min<size_t>(32, bytes.size() - at);
               const std::vector<uint8_t> copy(bytes.begin() + static_cast<long>(at), bytes.begin() + static_cast<long>(at + len));
               bytes.insert(bytes.begin() + static_cast<long>(rng() % bytes.size()), copy.begin(), copy.end());
               break;
            }
            case 4:
               if (!dict.empty())
               {
                  const auto& token = dict[rng() % dict.size()];
                  bytes.insert(bytes.begin() + static_cast<long>(at), token.begin(), token.end());
               }
               break;
            case 5:
               if (!dict.empty())
               {
                  const auto& token = dict[rng() % dict.size()];
                  for (size_t i = 0; i < token.size() && at + i < bytes.size(); ++i)
                     bytes[at + i] = token[i];
               }
               break;
            default:
               bytes.resize(at + 1);
               break;
         }
         if (bytes.size() > maxLen)
            bytes.resize(maxLen);
      }
   }
}

int main(int argc, char** argv)
{
   long mutations = 0;
   uint64_t seed = 1;
   size_t maxLen = 1 << 16;
   std::vector<std::vector<uint8_t>> dict;
   std::vector<fs::path> inputs;
   for (int i = 1; i < argc; ++i)
   {
      const std::string arg = argv[i];
      if (arg.rfind("--mutate=", 0) == 0)
         mutations = std::strtol(arg.c_str() + 9, nullptr, 10);
      else if (arg.rfind("--seed=", 0) == 0)
         seed = std::strtoull(arg.c_str() + 7, nullptr, 10);
      else if (arg.rfind("--max_len=", 0) == 0)
         maxLen = std::strtoul(arg.c_str() + 10, nullptr, 10);
      else if (arg.rfind("--dict=", 0) == 0)
         dict = readDictionary(arg.substr(7));
      else if (fs::is_directory(arg))
      {
         for (const auto& entry : fs::recursive_directory_iterator(arg))
         {
            if (entry.is_regular_file())
               inputs.push_back(entry.path());
         }
      }
      else
         inputs.emplace_back(arg);
   }
   std::sort(inputs.begin(), inputs.end());

   std::mt19937_64 rng(seed);
   long runs = 0;
   for (const fs::path& path : inputs)
   {
      std::vector<uint8_t> bytes = readFile(path);
      if (bytes.size() > maxLen)
         bytes.resize(maxLen);
      LLVMFuzzerTestOneInput(bytes.data(), bytes.size());
      ++runs;
      for (long m = 0; m < mutations; ++m)
      {
         std::vector<uint8_t> mutant = bytes;
         mutate(mutant, rng, dict, maxLen);
         LLVMFuzzerTestOneInput(mutant.data(), mutant.size());
         ++runs;
      }
   }
   std::printf("ran %ld inputs (%zu seeds, %ld mutations each): no findings\n", runs, inputs.size(), mutations);
   return 0;
}
