#include "testkit.h"
#include "modelManager/search/modelfit.h"

namespace {
Hardware machine()   // 8 GiB VRAM, ~21.7 GiB RAM available
{
    Hardware hw;
    hw.gpuName = "RTX 3060 Ti";
    hw.vramBytes = 8192LL * 1024 * 1024;
    hw.ramTotalBytes = 32665992LL * 1024;
    hw.ramAvailableBytes = 22754384LL * 1024;
    return hw;
}
}

TEST(modelfit, sizes_as_ollama_shows_them)
{
    CHECK(modelfit::parseSize("5.2GB") == 5'200'000'000LL);
    CHECK(modelfit::parseSize("523MB") == 523'000'000LL);
    CHECK(modelfit::parseSize("19GB") == 19'000'000'000LL);
    CHECK(modelfit::parseSize("1.1 GB") == 1'100'000'000LL);
    CHECK(modelfit::parseSize("big") == 0);
    CHECK(modelfit::parseSize("-") == 0);
    CHECK(modelfit::parseSize("5.2XB") == 0);
    CHECK(modelfit::sizeText(18'556'686'912LL) == "18.6 GB");
    CHECK(modelfit::sizeText(523'000'000LL) == "523 MB");
}

TEST(modelfit, fit_rating)
{
    using modelfit::Fit;
    const Hardware hw = machine();
    CHECK(modelfit::rateFit(5'200'000'000LL, hw) == Fit::FitsGpu);       // 6.7 GB <= 8.59 GB
    CHECK(modelfit::rateFit(8'200'000'000LL, hw) == Fit::PartlyCpu);     // 9.7 GB
    CHECK(modelfit::rateFit(19'000'000'000LL, hw) == Fit::TooBig);       // 20.5 GB > 8.59 + 11.65
    Hardware cpu = hw;
    cpu.gpuName.clear();
    cpu.vramBytes = 0;
    CHECK(modelfit::rateFit(5'200'000'000LL, cpu) == Fit::CpuOnly);
    CHECK(modelfit::rateFit(14'000'000'000LL, cpu) == Fit::TooBig);
    CHECK(modelfit::fitText(Fit::PartlyCpu) == "Partly CPU (slower)");
}

TEST(modelfit, uncensored_guess_and_filter)
{
    CHECK(modelfit::looksUncensored("llama2-uncensored"));
    CHECK(modelfit::looksUncensored("Qwen3-8B-Abliterated-GGUF"));
    CHECK(modelfit::looksUncensored("Dolphin 3.0 by Cognitive Computations"));
    CHECK(modelfit::looksUncensored("An UNFILTERED fine-tune"));
    CHECK(!modelfit::looksUncensored("qwen3 Qwen3 is the latest generation"));
    using modelfit::Censorship;
    CHECK(modelfit::passes(Censorship::All, true) && modelfit::passes(Censorship::All, false));
    CHECK(modelfit::passes(Censorship::Uncensored, true) && !modelfit::passes(Censorship::Uncensored, false));
    CHECK(modelfit::passes(Censorship::Censored, false) && !modelfit::passes(Censorship::Censored, true));
}

TEST(modelfit, best_download_of_a_result)
{
    using modelfit::Fit;
    const Hardware hw = machine();   // GPU fit up to ~7.1 GB, partly CPU up to ~18.7 GB
    CHECK(!modelfit::bestOf({}, hw).known);
    const auto best = modelfit::bestOf({9'000'000'000LL, 3'000'000'000LL, 6'000'000'000LL, 40'000'000'000LL}, hw);
    CHECK(best.known && best.index == 2 && best.fit == Fit::FitsGpu && best.sizeBytes == 6'000'000'000LL);
    CHECK(best.smallestBytes == 3'000'000'000LL);
    const auto slow = modelfit::bestOf({40'000'000'000LL, 9'000'000'000LL, 12'000'000'000LL}, hw);
    CHECK(slow.index == 2 && slow.fit == Fit::PartlyCpu);
    const auto huge = modelfit::bestOf({40'000'000'000LL, 30'000'000'000LL}, hw);
    CHECK(huge.index == 0 && huge.fit == Fit::TooBig && huge.smallestBytes == 30'000'000'000LL);
    Hardware cpu = hw;
    cpu.gpuName.clear();
    cpu.vramBytes = 0;
    CHECK(modelfit::bestOf({6'000'000'000LL}, cpu).fit == Fit::CpuOnly);
}

TEST(modelfit, sort_orders)
{
    using modelfit::SortOrder;
    const Hardware hw = machine();
    const std::vector<modelfit::Best> bests{
        modelfit::bestOf({40'000'000'000LL}, hw),                    // 0: too big
        modelfit::bestOf({}, hw),                                    // 1: unknown
        modelfit::bestOf({2'000'000'000LL, 5'000'000'000LL}, hw),   // 2: fits, best 5 GB, smallest 2 GB
        modelfit::bestOf({12'000'000'000LL}, hw),                    // 3: partly CPU
        modelfit::bestOf({1'000'000'000LL}, hw),                     // 4: fits, best 1 GB
    };
    using V = std::vector<std::size_t>;
    CHECK((modelfit::sortResults(bests, SortOrder::Relevance) == V{0, 1, 2, 3, 4}));
    CHECK((modelfit::sortResults(bests, SortOrder::SmallestFirst) == V{4, 2, 3, 0, 1}));
    CHECK((modelfit::sortResults(bests, SortOrder::LargestFirst) == V{0, 3, 2, 4, 1}));
    CHECK((modelfit::sortResults(bests, SortOrder::BestFit) == V{2, 4, 3, 0, 1}));
    const std::vector<long long> sizes{12'000'000'000LL, 1'000'000'000LL, 40'000'000'000LL, 6'000'000'000LL};
    CHECK((modelfit::sortDownloads(sizes, hw, SortOrder::SmallestFirst) == V{1, 3, 0, 2}));
    CHECK((modelfit::sortDownloads(sizes, hw, SortOrder::BestFit) == V{3, 1, 0, 2}));
    CHECK((modelfit::sortDownloads(sizes, hw, SortOrder::Relevance) == V{0, 1, 2, 3}));
}

TEST(modelfit, categories)
{
    using modelfit::Category;
    const auto general = modelfit::categorySearch(Category::General, true);
    CHECK(general.name == "General" && general.ollamaSkipEmbedding && general.words.empty());
    CHECK(modelfit::categorySearch(Category::General, false).huggingFacePipeline == "text-generation");
    const auto coding = modelfit::categorySearch(Category::Coding, true);
    CHECK(coding.name == "Coding?" && (coding.words == std::vector<std::string>{"coder", "code"}));
    CHECK(modelfit::categorySearch(Category::Coding, false).words == coding.words);
    const auto reasoning = modelfit::categorySearch(Category::Reasoning, true);
    CHECK(reasoning.name == "Reasoning" && (reasoning.ollamaCapabilities == std::vector<std::string>{"thinking"}));
    CHECK(reasoning.words.empty());
    const auto hfReasoning = modelfit::categorySearch(Category::Reasoning, false);
    CHECK(hfReasoning.name == "Reasoning?" && hfReasoning.ollamaCapabilities.empty() && hfReasoning.words.size() == 2);
    CHECK(modelfit::categorySearch(Category::Writing, true).name == "Writing?");
    CHECK((modelfit::categorySearch(Category::Vision, true).ollamaCapabilities == std::vector<std::string>{"vision"}));
    CHECK(modelfit::categorySearch(Category::Vision, false).huggingFacePipeline == "image-text-to-text");
    CHECK(modelfit::categorySearch(Category::FitsGpu, true).byFit && modelfit::categorySearch(Category::All, false).tip.size() > 0);
    for (int i = 0; i < modelfit::categoryCount; ++i)
        for (bool ollama : {true, false}) {
            const auto c = modelfit::categorySearch(Category(i), ollama);
            CHECK(!c.name.empty() && !c.tip.empty());
            CHECK((c.name.back() == '?') == !c.words.empty());   // only word guesses end in "?"
        }

    CHECK(modelfit::containsAnyWord("qwen3-CODER", {"coder", "code"}));
    CHECK(modelfit::containsAnyWord("anything", {}));
    CHECK(!modelfit::containsAnyWord("llama3", {"coder", "code"}));
}

TEST(modelfit, uncensored_search_words)
{
    CHECK((modelfit::uncensoredSearchWords() == std::vector<std::string>{"uncensored", "abliterated"}));
    for (const auto& word : modelfit::uncensoredSearchWords()) CHECK(modelfit::looksUncensored(word));
    CHECK(modelfit::withWord("  qwen ", "abliterated") == "qwen abliterated");
    CHECK(modelfit::withWord("", "uncensored") == "uncensored");
    CHECK(modelfit::withWord(" qwen ", "") == "qwen");
}
