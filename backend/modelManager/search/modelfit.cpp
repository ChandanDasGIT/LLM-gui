#include "modelManager/search/modelfit.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <cstdio>
#include <cstdlib>

namespace modelfit {

namespace {
constexpr long long headroomBytes = 1'500'000'000LL;   // context and runtime buffers beside the weights
}

long long parseSize(std::string_view text)
{
    std::string number;
    std::size_t i = 0;
    while (i < text.size() && ((text[i] >= '0' && text[i] <= '9') || text[i] == '.')) number += text[i++];
    while (i < text.size() && text[i] == ' ') ++i;
    const std::string_view unit = text.substr(i);
    if (number.empty()) return 0;
    const double value = std::strtod(number.c_str(), nullptr);
    double scale = 0;
    if (unit == "KB") scale = 1e3;
    else if (unit == "MB") scale = 1e6;
    else if (unit == "GB") scale = 1e9;
    else if (unit == "TB") scale = 1e12;
    return scale > 0 ? (long long)std::llround(value * scale) : 0;
}

std::string sizeText(long long bytes)
{
    char text[32];
    if (bytes >= 1'000'000'000LL) std::snprintf(text, sizeof text, "%.1f GB", double(bytes) / 1e9);
    else std::snprintf(text, sizeof text, "%.0f MB", double(bytes) / 1e6);
    return text;
}

Fit rateFit(long long sizeBytes, const Hardware& hw)
{
    const long long need = sizeBytes + headroomBytes;
    const long long spareRam = hw.ramAvailableBytes / 2;
    if (hw.gpuName.empty() || hw.vramBytes <= 0) return need <= spareRam ? Fit::CpuOnly : Fit::TooBig;
    if (need <= hw.vramBytes) return Fit::FitsGpu;
    if (need <= hw.vramBytes + spareRam) return Fit::PartlyCpu;
    return Fit::TooBig;
}

std::string fitText(Fit fit)
{
    switch (fit) {
    case Fit::FitsGpu: return "Fits GPU";
    case Fit::PartlyCpu: return "Partly CPU (slower)";
    case Fit::CpuOnly: return "CPU only (slow)";
    case Fit::TooBig: return "Too big";
    }
    return {};
}

bool looksUncensored(std::string_view text)
{
    std::string lower(text);
    for (char& c : lower)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    for (const char* word : {"uncensor", "abliterat", "dolphin", "unfiltered", "unaligned", "nsfw", "heretic"})
        if (lower.find(word) != std::string::npos) return true;
    return false;
}

const std::vector<std::string>& uncensoredSearchWords()
{
    static const std::vector<std::string> words{"uncensored", "abliterated"};
    return words;
}

std::string withWord(std::string_view query, std::string_view word)
{
    std::size_t a = 0, b = query.size();
    while (a < b && query[a] == ' ') ++a;
    while (b > a && query[b - 1] == ' ') --b;
    std::string out(query.substr(a, b - a));
    if (word.empty()) return out;
    if (!out.empty()) out += ' ';
    out += word;
    return out;
}

bool passes(Censorship filter, bool uncensored)
{
    switch (filter) {
    case Censorship::All: return true;
    case Censorship::Censored: return !uncensored;
    case Censorship::Uncensored: return uncensored;
    }
    return true;
}

int fitRank(Fit fit)
{
    switch (fit) {
    case Fit::FitsGpu: return 0;
    case Fit::PartlyCpu:
    case Fit::CpuOnly: return 1;
    case Fit::TooBig: return 2;
    }
    return 2;
}

Best bestOf(const std::vector<long long>& sizes, const Hardware& hw)
{
    Best best;
    for (std::size_t i = 0; i < sizes.size(); ++i) {
        const Fit fit = rateFit(sizes[i], hw);
        if (!best.known || sizes[i] < best.smallestBytes) best.smallestBytes = sizes[i];
        const bool better = !best.known || fitRank(fit) < fitRank(best.fit)
                            || (fitRank(fit) == fitRank(best.fit) && sizes[i] > best.sizeBytes);
        if (better) {
            best.index = i;
            best.fit = fit;
            best.sizeBytes = sizes[i];
        }
        best.known = true;
    }
    return best;
}

namespace {

// True when a goes before b. Both known.
bool before(const Best& a, const Best& b, SortOrder order)
{
    switch (order) {
    case SortOrder::Relevance: return false;
    case SortOrder::SmallestFirst: return a.smallestBytes < b.smallestBytes;
    case SortOrder::LargestFirst: return a.smallestBytes > b.smallestBytes;
    case SortOrder::BestFit:
        if (fitRank(a.fit) != fitRank(b.fit)) return fitRank(a.fit) < fitRank(b.fit);
        return a.sizeBytes > b.sizeBytes;
    }
    return false;
}

} // namespace

std::vector<std::size_t> sortResults(const std::vector<Best>& bests, SortOrder order)
{
    std::vector<std::size_t> out(bests.size());
    std::iota(out.begin(), out.end(), std::size_t(0));
    if (order == SortOrder::Relevance) return out;
    std::stable_sort(out.begin(), out.end(), [&](std::size_t a, std::size_t b) {
        if (bests[a].known != bests[b].known) return bests[a].known;
        return bests[a].known && before(bests[a], bests[b], order);
    });
    return out;
}

std::vector<std::size_t> sortDownloads(const std::vector<long long>& sizes, const Hardware& hw, SortOrder order)
{
    std::vector<Best> bests;
    for (long long size : sizes) bests.push_back(bestOf({size}, hw));
    return sortResults(bests, order);
}

} // namespace modelfit
