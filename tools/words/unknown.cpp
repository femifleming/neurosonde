// Lists the content words of text files that the lexicon does not know (with counts) and the coverage.
//   clang++ -std=c++20 -O2 -I Source tools/words/unknown.cpp -o /tmp/unknown && /tmp/unknown file1 file2
#include "words/Lexicon.h"
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
using namespace ns::words;
int main (int argc, char** argv)
{
    const auto& L = Lexicon::get();
    if (! L.errors.empty()) std::fprintf (stderr, "lexicon errors:\n%s\n", L.errors.c_str());
    std::fprintf (stderr, "%d entries, %d fields\n", L.size(), L.nFields);
    std::map<std::string, int> unk; int content = 0, known = 0;
    for (int a = 1; a < argc; ++a)
    {
        std::ifstream f (argv[a]); std::stringstream ss; ss << f.rdbuf();
        for (auto& t : tokenize (ss.str()))
        {
            const std::string b = bareWord (t.text); if (t.isNumber || isNegator (t.text) || modifierGain (b) > 0 || numberWord (b) > 0 || isStopWord (b) || isStopWord (t.text)) continue;
            std::string w = t.text; if (auto p = w.find ('\''); p != std::string::npos && isStopWord (w.substr (0, p))) continue;
            ++content;
            auto r = resolve (t.text);
            if (r.entry >= 0) ++known; else unk[r.lemma]++;
        }
    }
    std::vector<std::pair<int, std::string>> v; for (auto& [w, n] : unk) v.push_back ({ n, w });
    std::sort (v.begin(), v.end(), [] (auto& a, auto& b) { return a.second < b.second; });
    for (auto& [n, w] : v) std::printf ("%s ", w.c_str());
    std::printf ("\n");
    std::fprintf (stderr, "content %d known %d (%.2f%%) unknown-unique %zu\n", content, known, 100.0 * known / std::max (1, content), v.size());
}
