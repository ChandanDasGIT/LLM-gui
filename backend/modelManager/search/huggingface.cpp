#include "modelManager/search/huggingface.h"

#include "common/json.h"
#include "modelManager/search/ollamalibrary.h"

namespace huggingface {

namespace {

std::string upper(std::string_view text)
{
    std::string out(text);
    for (char& c : out)
        if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    return out;
}

bool isDigit(char c) { return c >= '0' && c <= '9'; }

// Q4_K_M, IQ2_XXS, Q8_0, TQ1_0, F16, BF16, F32, MXFP4, with an optional "UD-" in front.
bool isQuant(std::string_view s)
{
    if (s.rfind("UD-", 0) == 0) s.remove_prefix(3);
    if (s.empty() || s.find('-') != std::string_view::npos) return false;
    if (s == "F16" || s == "BF16" || s == "F32" || s.rfind("MXFP4", 0) == 0) return true;
    std::size_t i = 0;
    if (s.rfind("IQ", 0) == 0 || s.rfind("TQ", 0) == 0) i = 2;
    else if (s[0] == 'Q') i = 1;
    else return false;
    if (i >= s.size() || !isDigit(s[i])) return false;
    for (; i < s.size(); ++i)
        if (!isDigit(s[i]) && s[i] != '_' && !(s[i] >= 'A' && s[i] <= 'Z')) return false;
    return true;
}

// "-00001-of-00003" at the end of a stem: returns the stem without it.
std::string_view withoutPart(std::string_view stem, bool* split)
{
    const std::size_t of = stem.rfind("-of-");
    if (of != std::string_view::npos && of >= 6 && stem[of - 6] == '-') {
        *split = true;
        return stem.substr(0, of - 6);
    }
    return stem;
}

} // namespace

std::string searchPath(std::string_view query, std::string_view pipeline)
{
    std::string path = "/api/models?filter=gguf&sort=downloads&limit=20"
                       "&expand[]=downloads&expand[]=likes&expand[]=tags&expand[]=gated&expand[]=pipeline_tag";
    if (!pipeline.empty()) path += "&pipeline_tag=" + ollamalibrary::percentEncode(pipeline);
    if (!query.empty()) path += "&search=" + ollamalibrary::percentEncode(query);
    return path;
}

std::vector<Repo> parseSearch(std::string_view text, std::string* error)
{
    std::vector<Repo> repos;
    const auto value = json::parse(text, error);
    if (!value) return repos;
    if (!value->isArray()) {
        if (error) *error = "not a list of models";
        return repos;
    }
    for (const auto& m : value->items()) {
        Repo r;
        r.id = m["id"].asString();
        if (r.id.empty()) continue;
        r.downloads = m["downloads"].asInt();
        r.likes = m["likes"].asInt();
        r.pipeline = m["pipeline_tag"].asString();
        r.gated = m["gated"].isString() || m["gated"].asBool();   // false, or "auto" / "manual"
        for (const auto& t : m["tags"].items()) {
            const std::string& tag = t.asString();
            if (tag.rfind("license:", 0) == 0) r.licence = tag.substr(8);
            r.tags.push_back(tag);
        }
        repos.push_back(std::move(r));
    }
    return repos;
}

std::string nextPath(std::string_view link)
{
    // <https://huggingface.co/api/models?...>; rel="next"
    const std::size_t rel = link.find("rel=\"next\"");
    if (rel == std::string_view::npos) return {};
    const std::size_t close = link.rfind('>', rel);
    const std::size_t open = close == std::string_view::npos ? close : link.rfind('<', close);
    if (open == std::string_view::npos) return {};
    std::string_view url = link.substr(open + 1, close - open - 1);
    const std::size_t scheme = url.find("://");
    if (scheme != std::string_view::npos) {
        const std::size_t slash = url.find('/', scheme + 3);
        url = slash == std::string_view::npos ? std::string_view() : url.substr(slash);
    }
    return std::string(url);
}

std::string filesPath(std::string_view repoId)
{
    return "/api/models/" + std::string(repoId) + "/tree/main?recursive=true";
}

std::string quantName(std::string_view fileName)
{
    std::string_view stem = fileName;
    if (stem.size() > 5 && upper(stem.substr(stem.size() - 5)) == ".GGUF") stem.remove_suffix(5);
    const std::size_t slash = stem.rfind('/');
    if (slash != std::string_view::npos) stem.remove_prefix(slash + 1);
    bool split = false;
    stem = withoutPart(stem, &split);
    const std::string s = upper(stem);
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (i > 0 && s[i - 1] != '-' && s[i - 1] != '.' && s[i - 1] != '_') continue;
        if (isQuant(s.substr(i))) return std::string(stem.substr(i));
    }
    return {};
}

std::vector<Quant> parseFiles(std::string_view text, std::string_view repoId, std::string* error)
{
    std::vector<Quant> quants;
    const auto value = json::parse(text, error);
    if (!value) return quants;
    if (!value->isArray()) {
        if (error) *error = "not a list of files";
        return quants;
    }
    std::vector<std::string> stems;         // per quant: its path without the part number
    for (const auto& f : value->items()) {
        if (f["type"].asString() != "file") continue;
        const std::string& path = f["path"].asString();
        if (path.size() < 5 || upper(path.substr(path.size() - 5)) != ".GGUF") continue;
        if (upper(path).find("MMPROJ") != std::string::npos) continue;
        bool split = false;
        const std::string stem(withoutPart(std::string_view(path).substr(0, path.size() - 5), &split));
        const long long size = f["size"].asInt();
        bool joined = false;
        for (std::size_t i = 0; i < quants.size() && !joined; ++i) {
            if (stems[i] != stem) continue;
            quants[i].sizeBytes += size;   // another part of the same file
            quants[i].split = true;
            joined = true;
        }
        if (joined) continue;
        Quant q;
        q.quant = quantName(path);
        q.file = path;
        q.sizeBytes = size;
        q.split = split;
        q.inFolder = path.find('/') != std::string::npos;
        quants.push_back(std::move(q));
        stems.push_back(stem);
    }
    for (auto& q : quants) {
        for (const auto& other : quants)
            if (&other != &q && !q.quant.empty() && upper(other.quant) == upper(q.quant)) q.sharedQuant = true;
        if (!q.quant.empty()) q.installName = "hf.co/" + std::string(repoId) + ":" + q.quant;
    }
    return quants;
}

} // namespace huggingface
