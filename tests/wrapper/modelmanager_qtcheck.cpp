#include "testkit.h"
#include "fakeollama.h"

#include "wrapper/common/appSession/appSessionWrap.h"
#include "wrapper/modelManager/modelManagerWrap.h"
#include "wrapper/modelManager/search/searchWrap.h"

#include "common/json.h"
#include "modelManager/sha256.h"

#include <QFile>
#include <QSignalSpy>
#include <QtTest>

namespace {

const QByteArray tags = R"({"models":[{"name":"qwen3:8b","size":5200000000,"details":{"family":"qwen3","parameter_size":"8.2B","quantization_level":"Q4_K_M"}}]})";

QVariant role(ModelListModel* m, int row, const char* name)
{
    return m->data(m->index(row), m->roleNames().key(name));
}

} // namespace

TEST(qtmodelmanager, hardware_and_installed)
{
    FakeSession s;
    s.ollama->onJson("GET", "/api/tags", tags);
    AppSessionWrap::instance()->setCurrentModel("qwen3:8b");
    ModelManagerWrap manager;
    CHECK(manager.hardwareText().contains("GB RAM"));
    CHECK(QTest::qWaitFor([&] { return manager.installed()->rowCount() == 1; }, 3000));
    CHECK(manager.installedSummary() == "1 model · 5.2 GB on disk");
    CHECK(role(manager.installed(), 0, "details") == "5.2 GB · 8.2B · Q4_K_M" && role(manager.installed(), 0, "current").toBool());
    CHECK(manager.isInstalled("qwen3:8b") && !manager.isInstalled("qwen3"));
}

namespace {

QVariant resultRole(SearchWrap& search, int row, const char* name)
{
    auto* m = search.results();
    return m->data(m->index(row), m->roleNames().key(name));
}

QVariantMap variant(SearchWrap& search, int row, int index)
{
    return resultRole(search, row, "variants").toList().value(index).toMap();
}

QByteArray ollamaResult(const QByteArray& name, const QByteArray& description)
{
    return R"(<li><a href="/library/)" + name + R"(" class="group grid grid-cols-1"><h2 title=")" + name
           + R"("><span >)" + name + R"(</span></h2><p class="mt-1">)" + description
           + R"(</p><span class="x" title="1,234 downloads"><svg><path d="M0"/></svg>1.2K</span><span  class="b">7b</span></a></li>)";
}

const QByteArray tagsPage = R"(
<input class="command hidden" value="qwen3:8b" /><button><svg><path d="M1"/></svg></button></span>
<p class="col-span-2">5.2GB</p><p class="col-span-2">40K</p><div class="col-span-2">Text</div>
<input class="command hidden" value="qwen3:huge" />
<p class="col-span-2">900GB</p><p class="col-span-2">40K</p><div class="col-span-2">Text</div>
)";

} // namespace

TEST(qtmodelmanager, ollama_search_filter_pages_and_tags)
{
    FakeSession s;
    s.ollama->onJson("GET", "/api/tags", tags);
    s.ollama->onJson("GET", "/search?q=&c=local",
                     "<ul>" + ollamaResult("qwen3", "Qwen3 by Alibaba") + ollamaResult("llama2-uncensored", "Uncensored Llama 2")
                         + R"(</ul><div hx-get="/search?page=2"></div>)");
    s.ollama->onJson("GET", "/search?q=&c=local&page=2", ollamaResult("dolphin-mistral", "The Dolphin model"));
    s.ollama->onJson("GET", "/library/qwen3/tags", tagsPage);
    AppSessionWrap::instance()->setCurrentModel("qwen3:8b");
    ModelManagerWrap manager;
    SearchWrap search;
    search.setBaseUrl(s.ollama->url());
    search.setManager(&manager);
    CHECK(QTest::qWaitFor([&] { return manager.installed()->rowCount() == 1; }, 3000));

    search.search();
    CHECK(search.loading() && search.status().contains("ollama.com"));
    CHECK(QTest::qWaitFor([&] { return !search.loading(); }, 3000));
    CHECK(search.status().isEmpty() && search.hasMore() && search.results()->rowCount() == 2);
    CHECK(resultRole(search, 0, "name") == "qwen3" && resultRole(search, 0, "description") == "Qwen3 by Alibaba");
    CHECK(resultRole(search, 0, "details") == "1.2K downloads · 7b");
    CHECK(!resultRole(search, 0, "uncensored").toBool() && resultRole(search, 1, "uncensored").toBool());

    search.setCensorship(1);                               // "censored" only filters what is loaded
    CHECK(search.results()->rowCount() == 1 && resultRole(search, 0, "name") == "qwen3");
    search.setCensorship(0);
    CHECK(search.results()->rowCount() == 2 && s.ollama->requestsTo("/search?q=&c=local").size() == 1);

    search.more();
    CHECK(QTest::qWaitFor([&] { return search.results()->rowCount() == 3; }, 3000));
    CHECK(!search.hasMore() && resultRole(search, 2, "uncensored").toBool());   // "dolphin"
    CHECK(s.ollama->requestsTo("/search?q=&c=local&page=2").value(0).headers.toLower().contains("hx-request: true"));

    search.toggle(resultRole(search, 0, "name").toString());
    CHECK(resultRole(search, 0, "expanded").toBool());
    CHECK(QTest::qWaitFor([&] { return resultRole(search, 0, "variants").toList().size() == 1; }, 3000));
    CHECK(variant(search, 0, 0)["name"] == "qwen3:8b" && variant(search, 0, 0)["details"] == "5.2GB · 40K context · Text");
    CHECK(variant(search, 0, 0)["installed"].toBool() && variant(search, 0, 0)["current"].toBool());
    CHECK(resultRole(search, 0, "note").toString().contains("1 too big"));
    manager.setShowAll(true);
    CHECK(resultRole(search, 0, "variants").toList().size() == 2 && variant(search, 0, 1)["badgeLevel"] == 2);
    search.toggle(resultRole(search, 0, "name").toString());
    CHECK(!resultRole(search, 0, "expanded").toBool());

    // "uncensored" searches the site for the query plus each word and merges the results.
    s.ollama->onJson("GET", "/search?q=llama%20uncensored&c=local",
                     ollamaResult("llama2-uncensored", "Uncensored Llama 2") + ollamaResult("qwen3", "Qwen3 by Alibaba")
                         + R"(<div hx-get="/search?page=2"></div>)");
    s.ollama->onJson("GET", "/search?q=llama%20abliterated&c=local",
                     ollamaResult("llama-abliterated", "Refusals removed") + ollamaResult("llama2-uncensored", "Uncensored Llama 2"));
    s.ollama->onJson("GET", "/search?q=llama%20uncensored&c=local&page=2", ollamaResult("dolphin-mistral", "The Dolphin model"));
    s.ollama->onJson("GET", "/search?q=llama&c=local", ollamaResult("llama3", "Meta Llama 3"));
    search.setQuery("llama");
    search.setCensorship(2);
    CHECK(search.loading());
    CHECK(QTest::qWaitFor([&] { return !search.loading(); }, 3000));
    CHECK(search.status().isEmpty() && search.hasMore() && search.results()->rowCount() == 2);
    CHECK(resultRole(search, 0, "name") == "llama2-uncensored" && resultRole(search, 1, "name") == "llama-abliterated");
    search.more();                                         // only the search that has another page
    CHECK(QTest::qWaitFor([&] { return search.results()->rowCount() == 3; }, 3000));
    CHECK(resultRole(search, 2, "name") == "dolphin-mistral" && !search.hasMore());
    CHECK(s.ollama->requestsTo("/search?q=llama%20abliterated&c=local&page=2").isEmpty());
    search.setCensorship(0);                               // back to one plain search
    CHECK(QTest::qWaitFor([&] { return !search.loading() && search.results()->rowCount() == 1; }, 3000));
    CHECK(resultRole(search, 0, "name") == "llama3" && s.ollama->requestsTo("/search?q=llama&c=local").size() == 1);

    search.setQuery("nothing here");
    s.ollama->onJson("GET", "/search?q=nothing%20here&c=local", "<ul></ul>");
    search.search();
    CHECK(QTest::qWaitFor([&] { return !search.loading(); }, 3000));
    CHECK(search.results()->rowCount() == 0 && search.status() == "No models found.");
}

TEST(qtmodelmanager, hugging_face_search_and_quants)
{
    FakeSession s;
    s.ollama->onJson("GET", "/api/tags", R"({"models":[]})");
    const QByteArray first = "/api/models?filter=gguf&sort=downloads&limit=20"
                             "&expand[]=downloads&expand[]=likes&expand[]=tags&expand[]=gated&expand[]=pipeline_tag&search=qwen";
    FakeOllama::Response page;
    page.body = R"([{"id":"unsloth/Qwen3-8B-GGUF","downloads":1500000,"likes":250,"gated":false,
                     "tags":["gguf","license:apache-2.0"],"pipeline_tag":"text-generation"},
                    {"id":"someone/Qwen3-8B-abliterated-GGUF","downloads":10,"likes":1,"gated":"manual","tags":["gguf"]}])";
    page.headers = "Link: <https://huggingface.co/api/models?search=qwen&cursor=abc>; rel=\"next\"\r\n";
    s.ollama->on("GET", first, page);
    s.ollama->onJson("GET", "/api/models?search=qwen&cursor=abc", "[]");
    s.ollama->onJson("GET", "/api/models/unsloth/Qwen3-8B-GGUF/tree/main?recursive=true", R"([
        {"type":"file","path":"Qwen3-8B-Q4_K_M.gguf","size":5000000000},
        {"type":"file","path":"mmproj-F16.gguf","size":600000000},
        {"type":"file","path":"BF16/Qwen3-8B-BF16-00001-of-00002.gguf","size":800000000},
        {"type":"file","path":"BF16/Qwen3-8B-BF16-00002-of-00002.gguf","size":800000000}])");
    s.ollama->onJson("GET", "/api/models/someone/Qwen3-8B-abliterated-GGUF/tree/main?recursive=true",
                     R"([{"type":"file","path":"x-Q4_0.gguf","size":4000000000}])");
    ModelManagerWrap manager;
    manager.setShowAll(true);
    SearchWrap search;
    search.setSource("huggingface");
    search.setBaseUrl(s.ollama->url());
    search.setManager(&manager);
    search.setQuery("qwen");
    search.search();
    CHECK(QTest::qWaitFor([&] { return !search.loading(); }, 3000));
    CHECK(search.status().isEmpty() && search.results()->rowCount() == 2 && search.hasMore());
    CHECK(resultRole(search, 0, "details") == "1.5M downloads · 250 likes · text-generation · licence: apache-2.0");
    CHECK(resultRole(search, 1, "uncensored").toBool() && resultRole(search, 1, "details").toString().endsWith("gated"));

    search.toggle(resultRole(search, 0, "name").toString());
    CHECK(QTest::qWaitFor([&] { return resultRole(search, 0, "variants").toList().size() == 2; }, 3000));
    CHECK(variant(search, 0, 0)["name"] == "hf.co/unsloth/Qwen3-8B-GGUF:Q4_K_M" && variant(search, 0, 0)["label"] == "Q4_K_M");
    CHECK(variant(search, 0, 0)["blocked"].toString().isEmpty() && variant(search, 0, 0)["details"] == "5.0 GB · Qwen3-8B-Q4_K_M.gguf");
    CHECK(variant(search, 0, 1)["label"] == "BF16" && variant(search, 0, 1)["blocked"].toString().contains("Split"));
    search.toggle(resultRole(search, 1, "name").toString());
    CHECK(QTest::qWaitFor([&] { return resultRole(search, 1, "variants").toList().size() == 1; }, 3000));
    CHECK(variant(search, 1, 0)["blocked"].toString().startsWith("Gated"));

    search.more();
    CHECK(QTest::qWaitFor([&] { return !search.loading(); }, 3000));
    CHECK(!search.hasMore() && search.results()->rowCount() == 2);

    // "uncensored": one search per word; here the "abliterated" one fails, the other still shows.
    const QByteArray base = first.left(first.indexOf("&search="));
    s.ollama->onJson("GET", base + "&search=qwen%20uncensored",
                     R"([{"id":"a/Qwen3-8B-Uncensored-GGUF","downloads":5,"likes":1,"gated":false,"tags":["gguf"]}])");
    search.setCensorship(2);
    CHECK(QTest::qWaitFor([&] { return !search.loading(); }, 3000));
    CHECK(search.results()->rowCount() == 1 && resultRole(search, 0, "name") == "a/Qwen3-8B-Uncensored-GGUF");
    CHECK(search.status().startsWith("Part of the search failed. Could not reach Hugging Face"));
    CHECK(s.ollama->requestsTo(base + "&search=qwen%20abliterated").size() == 1);
}

namespace {

QByteArray tagsOf(const QList<QPair<QByteArray, QByteArray>>& tags)
{
    QByteArray html;
    for (const auto& [name, size] : tags)
        html += R"(<input class="command hidden" value=")" + name + R"(" /><p class="c">)" + size
                + R"(</p><p class="c">8K</p><div class="c">Text</div>)";
    return html;
}

QStringList rowNames(SearchWrap& search)
{
    QStringList names;
    for (int i = 0; i < search.results()->rowCount(); ++i) names << resultRole(search, i, "name").toString();
    return names;
}

} // namespace

TEST(qtmodelmanager, results_sort_by_size_and_by_fit_for_this_machine)
{
    FakeSession s;
    s.ollama->onJson("GET", "/api/tags", R"({"models":[]})");
    s.ollama->onJson("GET", "/search?q=&c=local", ollamaResult("a", "A") + ollamaResult("b", "B") + ollamaResult("c", "C")
                                                   + ollamaResult("d", "D"));
    s.ollama->onJson("GET", "/library/a/tags", tagsOf({{"a:12b", "12GB"}, {"a:3b", "3GB"}}));
    s.ollama->onJson("GET", "/library/b/tags", tagsOf({{"b:5b", "5GB"}}));
    s.ollama->onJson("GET", "/library/c/tags", tagsOf({{"c:70b", "40GB"}}));
    // d has no tags page: its size stays unknown.
    ModelManagerWrap manager;
    Hardware gpu;                                          // 8 GiB VRAM, 16 GB RAM free
    gpu.gpuName = "Test GPU";
    gpu.vramBytes = 8192LL * 1024 * 1024;
    gpu.ramAvailableBytes = 16'000'000'000LL;
    manager.setHardware(gpu);
    manager.setShowAll(true);
    SearchWrap search;
    search.setBaseUrl(s.ollama->url());
    search.setManager(&manager);
    search.search();
    CHECK(QTest::qWaitFor([&] {
        for (int i = 0; i < search.results()->rowCount(); ++i)
            if (resultRole(search, i, "best").toString().isEmpty() || resultRole(search, i, "best").toString() == "sizing…")
                return false;
        return !search.loading() && search.results()->rowCount() == 4;
    }, 5000));
    CHECK((rowNames(search) == QStringList{"a", "b", "c", "d"}));   // relevance: the site's order
    CHECK(resultRole(search, 0, "best") == "best: a:3b · 3.0 GB · Fits GPU");
    CHECK(resultRole(search, 1, "best") == "best: b:5b · 5.0 GB · Fits GPU");
    CHECK(resultRole(search, 2, "best") == "best: c:70b · 40.0 GB · Too big");
    CHECK(resultRole(search, 3, "best") == "size unknown");
    CHECK(s.ollama->requestsTo("/library/a/tags").size() == 1);   // read once, without opening it

    search.setSortOrder(1);
    CHECK((rowNames(search) == QStringList{"a", "b", "c", "d"}));   // smallest download: 3, 5, 40
    search.setSortOrder(2);
    CHECK((rowNames(search) == QStringList{"c", "b", "a", "d"}));
    search.setSortOrder(3);
    CHECK((rowNames(search) == QStringList{"b", "a", "c", "d"}));   // both fit the GPU: the larger first

    search.toggle("a");                                    // an opened result's downloads follow the order
    CHECK(variant(search, rowNames(search).indexOf("a"), 0)["name"] == "a:3b");
    CHECK(variant(search, rowNames(search).indexOf("a"), 1)["name"] == "a:12b");
    search.setSortOrder(2);
    CHECK(variant(search, rowNames(search).indexOf("a"), 0)["name"] == "a:12b");
    search.setSortOrder(3);

    Hardware cpu;                                          // no GPU, 100 GB RAM free: everything runs on the CPU
    cpu.ramAvailableBytes = 100'000'000'000LL;
    manager.setHardware(cpu);
    CHECK((rowNames(search) == QStringList{"c", "a", "b", "d"}));
    CHECK(resultRole(search, 1, "best") == "best: a:12b · 12.0 GB · CPU only (slow)");
    search.setSortOrder(0);
    CHECK((rowNames(search) == QStringList{"a", "b", "c", "d"}));
}

namespace {

QByteArray ollamaResultWith(const QByteArray& name, const QByteArray& description, const QByteArray& capability)
{
    return R"(<li><a href="/library/)" + name + R"(" class="group grid"><h2><span >)" + name + R"(</span></h2><p class="d">)"
           + description + R"(</p><span  class="cap">)" + capability + R"(</span></a></li>)";
}

bool waitDone(SearchWrap& search)
{
    return QTest::qWaitFor([&] { return !search.loading(); }, 5000);
}

} // namespace

TEST(qtmodelmanager, categories_use_site_filters_or_words)
{
    FakeSession s;
    s.ollama->onJson("GET", "/api/tags", R"({"models":[]})");
    s.ollama->onJson("GET", "/search?q=&c=local", ollamaResultWith("qwen3", "Chat model", "tools")
                                                   + ollamaResultWith("nomic-embed-text", "Embeddings", "embedding"));
    s.ollama->onJson("GET", "/search?q=&c=local&c=vision", ollamaResultWith("qwen3-vl", "Sees images", "vision"));
    s.ollama->onJson("GET", "/search?q=&c=local&c=thinking", ollamaResultWith("deepseek-r1", "Reasoning", "thinking"));
    s.ollama->onJson("GET", "/search?q=coder&c=local", ollamaResult("qwen3-coder", "For code") + ollamaResult("llama3", "Chat"));
    s.ollama->onJson("GET", "/search?q=code&c=local", ollamaResult("codellama", "Meta's") + ollamaResult("qwen3-coder", "For code"));
    s.ollama->onJson("GET", "/library/qwen3/tags", tagsOf({{"qwen3:8b", "5GB"}}));
    s.ollama->onJson("GET", "/library/nomic-embed-text/tags", tagsOf({{"nomic-embed-text:latest", "300MB"}}));
    ModelManagerWrap manager;
    Hardware gpu;
    gpu.gpuName = "Test GPU";
    gpu.vramBytes = 8192LL * 1024 * 1024;
    gpu.ramAvailableBytes = 16'000'000'000LL;
    manager.setHardware(gpu);
    SearchWrap search;
    search.setBaseUrl(s.ollama->url());
    search.setManager(&manager);
    CHECK(search.categories().size() == 7);
    CHECK(search.categories()[2].toMap()["name"] == "Coding?" && search.categories()[3].toMap()["name"] == "Reasoning");
    search.search();
    CHECK(waitDone(search) && search.results()->rowCount() == 2);

    search.setCategory(1);                                 // General: everything but embedding models
    CHECK(waitDone(search) && (rowNames(search) == QStringList{"qwen3"}));
    search.setCategory(5);                                 // Vision: the site's filter
    CHECK(waitDone(search) && (rowNames(search) == QStringList{"qwen3-vl"}));
    search.setCategory(3);
    CHECK(waitDone(search) && (rowNames(search) == QStringList{"deepseek-r1"}));
    search.setCategory(2);                                 // Coding?: a search per word, merged; "llama3" lacks the words
    CHECK(waitDone(search) && (rowNames(search) == QStringList{"qwen3-coder", "codellama"}));

    search.setCensorship(2);                               // with uncensored: every pair of words
    CHECK(waitDone(search));
    for (const char* path : {"/search?q=coder%20uncensored&c=local", "/search?q=coder%20abliterated&c=local",
                             "/search?q=code%20uncensored&c=local", "/search?q=code%20abliterated&c=local"})
        CHECK(s.ollama->requestsTo(path).size() == 1);
    search.setCensorship(0);
    CHECK(waitDone(search));

    search.setCategory(6);                                 // Fits my GPU: searches like All, then needs the sizes
    CHECK(waitDone(search));
    CHECK(QTest::qWaitFor([&] { return rowNames(search) == QStringList{"qwen3", "nomic-embed-text"}; }, 5000));
    CHECK(search.status().isEmpty());
    const int plain = s.ollama->requestsTo("/search?q=&c=local").size();
    search.setCategory(0);
    search.setCategory(6);                                 // All <-> Fits my GPU: no new search
    CHECK(s.ollama->requestsTo("/search?q=&c=local").size() == plain && search.results()->rowCount() == 2);
    Hardware cpu;
    cpu.ramAvailableBytes = 64'000'000'000LL;
    manager.setHardware(cpu);
    CHECK(search.results()->rowCount() == 0 && search.status().startsWith("No graphics card was found"));
    search.setCategory(0);
    CHECK(search.results()->rowCount() == 2 && search.status().isEmpty());
}

TEST(qtmodelmanager, hugging_face_categories)
{
    FakeSession s;
    s.ollama->onJson("GET", "/api/tags", R"({"models":[]})");
    const QByteArray base = "/api/models?filter=gguf&sort=downloads&limit=20"
                            "&expand[]=downloads&expand[]=likes&expand[]=tags&expand[]=gated&expand[]=pipeline_tag";
    s.ollama->onJson("GET", base + "&pipeline_tag=image-text-to-text", R"([{"id":"a/VL-GGUF","tags":[]}])");
    s.ollama->onJson("GET", base + "&search=reasoning", R"([{"id":"a/R1-Reasoning-GGUF","tags":[]},{"id":"b/Plain-GGUF","tags":[]}])");
    s.ollama->onJson("GET", base + "&search=thinking", R"([{"id":"c/Model-GGUF","tags":["thinking"]}])");
    ModelManagerWrap manager;
    SearchWrap search;
    search.setSource("huggingface");
    search.setBaseUrl(s.ollama->url());
    search.setManager(&manager);
    CHECK(search.categories()[3].toMap()["name"] == "Reasoning?" && search.categories()[5].toMap()["name"] == "Vision");
    search.setCategory(5);
    search.search();
    CHECK(waitDone(search) && (rowNames(search) == QStringList{"a/VL-GGUF"}));
    search.setCategory(3);                                 // words, checked against the name and the tags
    CHECK(waitDone(search) && (rowNames(search) == QStringList{"a/R1-Reasoning-GGUF", "c/Model-GGUF"}));
}

TEST(qtmodelmanager, the_filter_does_not_search_before_the_tab_does)
{
    FakeSession s;
    s.ollama->onJson("GET", "/api/tags", R"({"models":[]})");
    ModelManagerWrap manager;
    SearchWrap search;
    search.setManager(&manager);
    search.setBaseUrl(s.ollama->url());
    search.setCensorship(2);
    QTest::qWait(200);
    CHECK(!search.loading() && s.ollama->requestsTo("/search?q=uncensored&c=local").isEmpty());
    search.search();
    CHECK(QTest::qWaitFor([&] { return !search.loading(); }, 3000));
    CHECK(s.ollama->requestsTo("/search?q=uncensored&c=local").size() == 1);
    CHECK(s.ollama->requestsTo("/search?q=abliterated&c=local").size() == 1);
}

TEST(qtmodelmanager, search_without_internet_says_so)
{
    FakeSession s;
    s.ollama->onJson("GET", "/api/tags", R"({"models":[]})");
    ModelManagerWrap manager;
    SearchWrap search;
    search.setManager(&manager);
    search.setBaseUrl("http://127.0.0.1:1");
    search.search();
    CHECK(QTest::qWaitFor([&] { return !search.loading(); }, 5000));
    CHECK(search.status().startsWith("Could not reach ollama.com") && search.status().endsWith("needs an internet connection."));
    CHECK(search.results()->rowCount() == 0);
}

TEST(qtmodelmanager, install_reports_progress_and_success)
{
    FakeSession s;
    s.ollama->onJson("GET", "/api/tags", tags);
    FakeOllama::Response pull;
    pull.lines = {
        R"({"status":"pulling manifest"})",
        R"({"status":"pulling aa","digest":"sha256:aa","total":4000000000,"completed":1000000000})",
        R"({"status":"pulling aa","digest":"sha256:aa","total":4000000000,"completed":4000000000})",
        R"({"status":"verifying sha256 digest"})",
        R"({"status":"success"})",
    };
    s.ollama->on("POST", "/api/pull", pull);
    ModelManagerWrap manager;
    QStringList texts;
    QObject::connect(&manager, &ModelManagerWrap::installChanged, [&] { texts << manager.installText(); });
    QSignalSpy models(AppSessionWrap::instance(), &AppSessionWrap::modelsChanged);
    manager.install("  gemma3:4b ");
    CHECK(manager.installingName() == "gemma3:4b");
    CHECK(QTest::qWaitFor([&] { return manager.installingName().isEmpty(); }, 3000));
    CHECK(texts.contains("1.0 GB / 4.0 GB · 25%") && texts.contains("pulling manifest"));
    CHECK(manager.message() == "Installed gemma3:4b." && models.count() == 1);
    const auto body = json::parse(s.ollama->requestsTo("/api/pull").last().body.toStdString());
    CHECK(body && (*body)["model"].asString() == "gemma3:4b");
}

TEST(qtmodelmanager, install_errors_and_cancel)
{
    FakeSession s;
    s.ollama->onJson("GET", "/api/tags", tags);
    FakeOllama::Response bad;
    bad.lines = {R"({"error":"pull model manifest: file does not exist"})"};
    s.ollama->on("POST", "/api/pull", bad);
    ModelManagerWrap manager;
    manager.install("nope:1b");
    CHECK(QTest::qWaitFor([&] { return manager.installingName().isEmpty(); }, 3000));
    CHECK(manager.message() == "Could not install nope:1b: pull model manifest: file does not exist");

    FakeOllama::Response held;
    held.lines = {R"({"status":"pulling aa","digest":"sha256:aa","total":100,"completed":10})"};
    held.holdOpen = true;
    s.ollama->on("POST", "/api/pull", held);
    manager.install("big:70b");
    CHECK(QTest::qWaitFor([&] { return manager.installProgress() > 0.0; }, 3000));
    manager.install("other:1b");                           // one at a time
    CHECK(manager.message() == "Wait for big:70b to finish, or cancel it.");
    manager.cancelInstall();
    CHECK(QTest::qWaitFor([&] { return manager.installingName().isEmpty(); }, 3000));
    CHECK(manager.message() == "Install of big:70b canceled.");
    CHECK(QTest::qWaitFor([&] { return s.ollama->closedByClient == 1; }, 3000));
}

TEST(qtmodelmanager, use_and_remove)
{
    FakeSession s;
    s.ollama->onJson("GET", "/api/tags", tags);
    s.ollama->onJson("DELETE", "/api/delete", "");
    ModelManagerWrap manager;
    manager.use("qwen3:8b");
    CHECK(AppSessionWrap::instance()->currentModel() == "qwen3:8b");
    QSignalSpy models(AppSessionWrap::instance(), &AppSessionWrap::modelsChanged);
    manager.remove("qwen3:8b");
    CHECK(QTest::qWaitFor([&] { return manager.message() == "Removed qwen3:8b."; }, 3000));
    CHECK(models.count() == 1);
    CHECK(s.ollama->requestsTo("/api/delete").last().body == R"({"model":"qwen3:8b"})");
    s.ollama->onJson("DELETE", "/api/delete", R"({"error":"model 'x' not found"})", 404);
    manager.remove("x");
    CHECK(QTest::qWaitFor([&] { return manager.message() == "Could not remove x: model 'x' not found"; }, 3000));
}

TEST(qtmodelmanager, gguf_import_hashes_uploads_and_creates)
{
    FakeSession s;
    s.ollama->onJson("GET", "/api/tags", tags);
    QByteArray bytes;
    for (int i = 0; i < 300000; ++i) bytes += char(i * 31);
    const QString path = s.folder->path() + "/tiny-model.gguf";
    { QFile f(path); CHECK(f.open(QIODevice::WriteOnly)); f.write(bytes); }
    Sha256 hash;
    hash.update(bytes.constData(), std::size_t(bytes.size()));
    const QByteArray digest = QByteArray::fromStdString(hash.finishHex());
    const QByteArray blob = "/api/blobs/sha256:" + digest;
    s.ollama->onJson("HEAD", blob, "", 404);
    s.ollama->onJson("POST", blob, "", 201);
    FakeOllama::Response create;
    create.lines = {R"({"status":"parsing GGUF"})", R"({"status":"writing manifest"})", R"({"status":"success"})"};
    s.ollama->on("POST", "/api/create", create);

    ModelManagerWrap manager;
    manager.chooseImportFile(QUrl::fromLocalFile(s.folder->path() + "/notes.txt"));
    CHECK(manager.message().startsWith("Not a .gguf file"));
    manager.importGguf("mine");
    CHECK(manager.message() == "Choose a .gguf file first.");
    manager.chooseImportFile(QUrl::fromLocalFile(path));
    CHECK(manager.importFileText().endsWith("tiny-model.gguf · 0.0 GB"));
    manager.importGguf("  ");
    CHECK(manager.message() == "Give the model a name.");

    QSignalSpy models(AppSessionWrap::instance(), &AppSessionWrap::modelsChanged);
    manager.importGguf("mine");
    CHECK(manager.importing());
    CHECK(QTest::qWaitFor([&] { return !manager.importing(); }, 5000));
    CHECK(manager.message() == "Imported as mine.");
    CHECK(models.count() == 1);
    CHECK(s.ollama->requestsTo(blob).size() == 2);
    CHECK(s.ollama->requestsTo(blob)[1].body == bytes);
    const auto body = json::parse(s.ollama->requestsTo("/api/create").last().body.toStdString());
    CHECK(body && (*body)["model"].asString() == "mine");
    CHECK((*body)["files"]["tiny-model.gguf"].asString() == "sha256:" + digest.toStdString());

    s.ollama->onJson("HEAD", blob, "", 200);               // Ollama has the file: no second upload
    manager.importGguf("mine2");
    CHECK(QTest::qWaitFor([&] { return !manager.importing(); }, 5000));
    CHECK(manager.message() == "Imported as mine2." && s.ollama->requestsTo(blob).size() == 3);
}
