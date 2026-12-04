#pragma once

#include <string>
#include <string_view>
#include <vector>

// The Hugging Face model search API, limited to GGUF repos, and a repo's file list. Ollama
// installs one GGUF file of a repo as "hf.co/<repo>:<quant>".
namespace huggingface {

struct Repo {
    std::string id;                         // "user/repo"
    long long downloads = 0;
    long long likes = 0;
    std::vector<std::string> tags;
    std::string licence;                    // from the "license:..." tag
    std::string pipeline;                   // "text-generation", ...
    bool gated = false;                     // needs a Hugging Face login: Ollama cannot pull it
};

struct Quant {
    std::string quant;                      // "Q4_K_M", "UD-Q4_K_XL"; empty: no quant in the file name
    std::string file;                       // the (first) file
    long long sizeBytes = 0;                // all parts together
    bool split = false;                     // several part files: Ollama may not load it
    bool inFolder = false;                  // not at the top of the repo: Ollama may not find it
    bool sharedQuant = false;               // another file has the same quant: Ollama cannot pick one
    std::string installName;                // "hf.co/user/repo:Q4_K_M"
};

// pipeline: a model type such as "text-generation"; empty for any.
std::string searchPath(std::string_view query, std::string_view pipeline = {});
std::vector<Repo> parseSearch(std::string_view json, std::string* error = nullptr);
// The rel="next" address of a Link header, as a path and query ("/api/models?...&cursor=...").
std::string nextPath(std::string_view linkHeader);

std::string filesPath(std::string_view repoId);
// GGUF files only, vision projectors (mmproj) left out, the parts of a split file joined.
std::vector<Quant> parseFiles(std::string_view json, std::string_view repoId, std::string* error = nullptr);

// "Qwen3-30B-A3B-UD-Q4_K_XL.gguf" -> "UD-Q4_K_XL"; empty when there is none.
std::string quantName(std::string_view fileName);

} // namespace huggingface
