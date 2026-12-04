#include "testkit.h"
#include "modelManager/search/ollamalibrary.h"

namespace {

// The shape of ollama.com's search results (December 2026), cut down.
const char* searchHtml = R"HTML(
<ul>
<li  class="border-t-[0.5px] border-line first:border-t-0">
  <a href="/library/llama2-uncensored" class="group grid grid-cols-1 gap-x-4 px-4 py-6">
    <div class="flex min-w-0 items-baseline gap-2.5">
      <h2 class="min-w-0 truncate text-xl" title="llama2-uncensored">
        <span >llama2-uncensored</span>
      </h2>
      <span class="flex-none text-[15px] tabular-nums text-muted" title="Updated October 29, 2023">3y</span>
    </div>
    <p class="mt-1 line-clamp-2 text-[15px]">Uncensored Llama 2 model by George Sung &amp; Jarrad Hope.</p>
    <div class="mt-3 flex flex-wrap items-center gap-2">
      <span class="inline-flex items-center gap-1.5 tabular-nums" title="2,795,853 downloads"><svg class="flex-none"><path d="M1"/></svg>2.8M</span>
      <span  class="inline-flex items-center rounded-md bg-[#ddf4ff] px-2">7b</span>
      <span  class="inline-flex items-center rounded-md bg-[#ddf4ff] px-2">70b</span>
    </div>
  </a>
</li>
<li  class="border-t-[0.5px] border-line first:border-t-0">
  <a href="/eriktonon/qwen3-coder-uncensored" class="group grid grid-cols-1 gap-x-4 px-4 py-6">
    <svg><path d="M0"/></svg>
    <h2 title="eriktonon/qwen3-coder-uncensored"><span >eriktonon/qwen3-coder-uncensored</span></h2>
    <div class="order-last mt-3"><span  class="inline-flex items-center rounded-md bg-indigo-50">tools</span><span  class="inline-flex bg-indigo-50">thinking</span></div>
    <p class="mt-1 line-clamp-2">Alibaba&#39;s coder, unfiltered</p>
    <span  class="inline-flex items-center rounded-md bg-[#ddf4ff] px-2">8x7b</span>
    <span  class="inline-flex items-center rounded-md bg-[#ddf4ff] px-2">e4b</span>
  </a>
</li>
<a href="/public/icon.png" class="other">x</a>
</ul>
<div hx-get="/search?page=2&q=uncensored" hx-trigger="revealed"></div>
)HTML";

const char* tagsHtml = R"HTML(
<div class="group px-4 py-3">
<a href="/library/llama2-uncensored:7b" class="md:hidden flex flex-col">...</a>
<div class="hidden md:flex flex-col space-y-[6px]">
<span class="flex items-center font-medium col-span-6 group text-sm">
<a href="/library/llama2-uncensored:7b" class="group-hover:underline">llama2-uncensored:7b</a>
<input class="command hidden" value="llama2-uncensored:7b" />
<button class="hidden" onclick="copyToClipboard(this)"><svg><path d="M1 2"/></svg></button>
</span>
<p  class="col-span-2 text-neutral-500 text-[13px]">3.8GB</p>
<p class="col-span-2 text-neutral-500 text-[13px]">2K</p>
<div class="col-span-2 text-neutral-500 text-[13px] ">
Text, Image
</div>
</div>
</div>
<div class="group px-4 py-3">
<input class="command hidden" value="llama2-uncensored:70b" />
<p  class="col-span-2">39GB</p>
<p class="col-span-2">4K</p>
<div class="col-span-2">Text</div>
</div>
<div class="group px-4 py-3">
<input class="command hidden" value="llama2-uncensored:cloud" />
<p  class="col-span-2">-</p>
</div>
)HTML";

} // namespace

TEST(ollamalibrary, search_page)
{
    const auto page = ollamalibrary::parseSearch(searchHtml);
    CHECK(page.hasMore);
    CHECK(page.models.size() == 2);
    const auto& a = page.models[0];
    CHECK(a.name == "llama2-uncensored");
    CHECK(a.description == "Uncensored Llama 2 model by George Sung & Jarrad Hope.");
    CHECK(a.downloads == 2795853);
    CHECK((a.sizes == std::vector<std::string>{"7b", "70b"}));
    CHECK(a.capabilities.empty());
    const auto& b = page.models[1];
    CHECK(b.name == "eriktonon/qwen3-coder-uncensored");
    CHECK(b.description == "Alibaba's coder, unfiltered");
    CHECK(b.downloads == -1);
    CHECK((b.sizes == std::vector<std::string>{"8x7b", "e4b"}));
    CHECK((b.capabilities == std::vector<std::string>{"tools", "thinking"}));

    CHECK(!ollamalibrary::parseSearch("<html></html>").hasMore);
    CHECK(ollamalibrary::parseSearch("").models.empty());
    CHECK(ollamalibrary::parseSearch("<a href=\"/x\" class=\"group grid").models.empty());       // cut inside the tag
    CHECK(ollamalibrary::parseSearch("<a href=\"/x\" class=\"group grid\"><p>d").models.size() == 1);   // cut after it
}

TEST(ollamalibrary, tags_page)
{
    const auto tags = ollamalibrary::parseTags(tagsHtml);
    CHECK(tags.size() == 2);   // the cloud tag has no size
    CHECK(tags[0].name == "llama2-uncensored:7b" && tags[0].sizeText == "3.8GB" && tags[0].sizeBytes == 3'800'000'000LL);
    CHECK(tags[0].context == "2K" && tags[0].input == "Text, Image");
    CHECK(tags[1].name == "llama2-uncensored:70b" && tags[1].sizeBytes == 39'000'000'000LL && tags[1].input == "Text");
    CHECK(ollamalibrary::parseTags("<p>").empty());
}

TEST(ollamalibrary, paths_and_text)
{
    CHECK(ollamalibrary::searchPath("dolphin mistral", 1) == "/search?q=dolphin%20mistral&c=local");
    CHECK(ollamalibrary::searchPath("", 3) == "/search?q=&c=local&page=3");
    CHECK(ollamalibrary::searchPath("qwen", 2, {"vision", "thinking"}) == "/search?q=qwen&c=local&c=vision&c=thinking&page=2");
    CHECK(ollamalibrary::tagsPath("qwen3") == "/library/qwen3/tags");
    CHECK(ollamalibrary::tagsPath("user/model") == "/user/model/tags");
    CHECK(ollamalibrary::percentEncode("a&b=c/é") == "a%26b%3Dc%2F%C3%A9");
    CHECK(ollamalibrary::decodeEntities("&lt;b&gt; &#39;x&#39; &#x2014; &bogus; &") == "<b> 'x' \xE2\x80\x94 &bogus; &");
}
