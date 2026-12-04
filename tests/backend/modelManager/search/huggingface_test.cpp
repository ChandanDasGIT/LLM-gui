#include "testkit.h"
#include "modelManager/search/huggingface.h"

TEST(huggingface, search_results)
{
    const char* json = R"([
      {"_id":"1","id":"AtomicChat/Inkling-2-Mini-Uncensored-GGUF","gated":false,"likes":1122,"downloads":2029583,
       "tags":["gguf","uncensored","license:apache-2.0","conversational"],"pipeline_tag":"image-text-to-text"},
      {"id":"meta/Locked-GGUF","gated":"manual","likes":3,"downloads":10,"tags":[]},
      {"id":""}
    ])";
    std::string error;
    const auto repos = huggingface::parseSearch(json, &error);
    CHECK(error.empty() && repos.size() == 2);
    CHECK(repos[0].id == "AtomicChat/Inkling-2-Mini-Uncensored-GGUF" && repos[0].downloads == 2029583 && repos[0].likes == 1122);
    CHECK(repos[0].licence == "apache-2.0" && repos[0].pipeline == "image-text-to-text" && !repos[0].gated);
    CHECK(repos[0].tags.size() == 4);
    CHECK(repos[1].gated);
    CHECK(huggingface::parseSearch("{}", &error).empty() && !error.empty());
    CHECK(huggingface::parseSearch("not json").empty());
}

TEST(huggingface, paths_and_paging)
{
    CHECK(huggingface::searchPath("") == "/api/models?filter=gguf&sort=downloads&limit=20"
                                         "&expand[]=downloads&expand[]=likes&expand[]=tags&expand[]=gated&expand[]=pipeline_tag");
    CHECK(huggingface::searchPath("qwen 3").ends_with("&search=qwen%203"));
    CHECK(huggingface::searchPath("qwen", "image-text-to-text").ends_with("&pipeline_tag=image-text-to-text&search=qwen"));
    CHECK(huggingface::filesPath("unsloth/Qwen3-30B-A3B-GGUF") == "/api/models/unsloth/Qwen3-30B-A3B-GGUF/tree/main?recursive=true");
    CHECK(huggingface::nextPath(R"(<https://huggingface.co/api/models?search=q&cursor=eyJ9>; rel="next")")
          == "/api/models?search=q&cursor=eyJ9");
    CHECK(huggingface::nextPath(R"(<https://huggingface.co/api/models?x=1>; rel="prev")").empty());
    CHECK(huggingface::nextPath("").empty());
}

TEST(huggingface, quant_names)
{
    CHECK(huggingface::quantName("Qwen3-30B-A3B-Q4_K_M.gguf") == "Q4_K_M");
    CHECK(huggingface::quantName("Qwen3-30B-A3B-UD-Q4_K_XL.gguf") == "UD-Q4_K_XL");
    CHECK(huggingface::quantName("Qwen3-30B-A3B-UD-IQ1_M.gguf") == "UD-IQ1_M");
    CHECK(huggingface::quantName("Llama-3.2-1B-Instruct.Q8_0.gguf") == "Q8_0");
    CHECK(huggingface::quantName("model-q5_k_s.gguf") == "q5_k_s");
    CHECK(huggingface::quantName("BF16/Qwen3-30B-A3B-BF16-00001-of-00002.gguf") == "BF16");
    CHECK(huggingface::quantName("QwQ-32B-IQ4_XS.gguf") == "IQ4_XS");
    CHECK(huggingface::quantName("gpt-oss-20b-MXFP4.gguf") == "MXFP4");
    CHECK(huggingface::quantName("model.gguf").empty());
    CHECK(huggingface::quantName("Qwen3-8B.gguf").empty());
}

TEST(huggingface, files_of_a_repo)
{
    const char* json = R"([
      {"type":"directory","path":"BF16","size":0},
      {"type":"file","path":".gitattributes","size":3313},
      {"type":"file","path":"Qwen3-30B-A3B-Q4_K_M.gguf","size":18556686912},
      {"type":"file","path":"Qwen3-30B-A3B-UD-Q4_K_XL.gguf","size":17715663424},
      {"type":"file","path":"mmproj-F16.gguf","size":800000000},
      {"type":"file","path":"BF16/Qwen3-30B-A3B-BF16-00001-of-00002.gguf","size":49693950144},
      {"type":"file","path":"BF16/Qwen3-30B-A3B-BF16-00002-of-00002.gguf","size":11401853280},
      {"type":"file","path":"Qwen3-big-Q8_0-00001-of-00002.gguf","size":100},
      {"type":"file","path":"plain.gguf","size":5},
      {"type":"file","path":"Other-Variant-Q4_K_M.gguf","size":7},
      {"type":"file","path":"extra/Small-Q2_K.gguf","size":9}
    ])";
    const auto quants = huggingface::parseFiles(json, "unsloth/Qwen3-30B-A3B-GGUF");
    CHECK(quants.size() == 7);
    CHECK(quants[0].quant == "Q4_K_M" && quants[0].sizeBytes == 18556686912LL && !quants[0].split && !quants[0].inFolder);
    CHECK(quants[0].installName == "hf.co/unsloth/Qwen3-30B-A3B-GGUF:Q4_K_M" && quants[0].sharedQuant);
    CHECK(quants[1].quant == "UD-Q4_K_XL" && !quants[1].sharedQuant);
    CHECK(quants[2].quant == "BF16" && quants[2].split && quants[2].inFolder && quants[2].sizeBytes == 49693950144LL + 11401853280LL);
    CHECK(quants[3].quant == "Q8_0" && quants[3].split && quants[3].sizeBytes == 100);
    CHECK(quants[4].quant.empty() && quants[4].installName.empty() && quants[4].file == "plain.gguf");
    CHECK(quants[5].quant == "Q4_K_M" && quants[5].sizeBytes == 7 && !quants[5].split && quants[5].sharedQuant);
    CHECK(quants[6].quant == "Q2_K" && quants[6].inFolder && !quants[6].split);
    CHECK(huggingface::parseFiles("{}", "x").empty());
}
