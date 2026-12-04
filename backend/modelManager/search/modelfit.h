#pragma once

#include "modelManager/hardwareprobe.h"

#include <string>
#include <string_view>
#include <vector>

// How well a model download fits this machine, and whether its name or description suggests
// an uncensored model.
namespace modelfit {

// "5.2GB" / "523MB" -> bytes (decimal units, as ollama.com uses them); 0 when unreadable.
long long parseSize(std::string_view text);
// Bytes -> "5.2 GB" / "523 MB".
std::string sizeText(long long bytes);

enum class Fit {
    FitsGpu,       // size + 1.5 GB fits in VRAM
    PartlyCpu,     // fits in VRAM plus half the available RAM
    CpuOnly,       // no GPU, fits in half the available RAM
    TooBig,
};
Fit rateFit(long long sizeBytes, const Hardware& hw);
std::string fitText(Fit fit);

// A guess from words only ("uncensored", "abliterated", "dolphin", ...): no site says this as a fact.
bool looksUncensored(std::string_view text);
// The words added to a site search when only uncensored models are wanted, one search per word.
const std::vector<std::string>& uncensoredSearchWords();
// "qwen" + "abliterated" -> "qwen abliterated"; an empty query gives just the word.
std::string withWord(std::string_view query, std::string_view word);

enum class Censorship { All, Censored, Uncensored };
bool passes(Censorship filter, bool uncensored);

// 0 fits the GPU, 1 runs partly or only on the CPU, 2 too big.
int fitRank(Fit fit);

// What a result offers this machine, from the sizes of its installable downloads.
struct Best {
    bool known = false;                     // false: no installable download (or not read yet)
    std::size_t index = 0;                  // the best download: the largest one of the best fit
    Fit fit = Fit::TooBig;
    long long sizeBytes = 0;                // of that download
    long long smallestBytes = 0;            // of the smallest download
};
Best bestOf(const std::vector<long long>& sizes, const Hardware& hw);

enum class SortOrder {
    Relevance,      // the site's order
    SmallestFirst,  // by the smallest download
    LargestFirst,
    BestFit,        // fits the GPU, then partly CPU, then too big; within each, the larger best download first
};
// Positions of `bests` in sorted order; unknown ones last, ties keep their order. Relevance keeps
// the given order.
std::vector<std::size_t> sortResults(const std::vector<Best>& bests, SortOrder order);
// Positions of `sizes` (the downloads of one result) in sorted order, by the same rules.
std::vector<std::size_t> sortDownloads(const std::vector<long long>& sizes, const Hardware& hw, SortOrder order);

} // namespace modelfit
