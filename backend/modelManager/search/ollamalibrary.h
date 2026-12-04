#pragma once

#include <string>
#include <string_view>
#include <vector>

// ollama.com has no search API: these read its HTML search and tags pages. A change to the
// site's markup can break them; an unreadable page gives empty results, never a crash.
namespace ollamalibrary {

struct Model {
    std::string name;                       // "dolphin-mistral", or "user/model" for community uploads
    std::string description;
    std::vector<std::string> sizes;         // "7b", "8x7b", ...
    std::vector<std::string> capabilities;  // "tools", "vision", "thinking", ...
    long long downloads = -1;               // -1: not shown
};

struct SearchPage {
    std::vector<Model> models;
    bool hasMore = false;
};

struct Tag {
    std::string name;                       // what `ollama pull` takes, e.g. "dolphin-mistral:7b"
    std::string sizeText;                   // "4.1GB"
    long long sizeBytes = 0;
    std::string context;                    // "32K"
    std::string input;                      // "Text", "Text, Image"
};

// Page 1 is the first page; later pages are asked for with the "HX-Request: true" header.
// Cloud-only models are left out (c=local); capabilities ("vision", "thinking", ...) are the
// site's own filters.
std::string searchPath(std::string_view query, int page, const std::vector<std::string>& capabilities = {});
SearchPage parseSearch(std::string_view html);

std::string tagsPath(std::string_view modelName);
// Tags without a readable size (cloud tags) are left out.
std::vector<Tag> parseTags(std::string_view html);

// Helpers, also used by the Hugging Face reader.
std::string percentEncode(std::string_view text);
std::string decodeEntities(std::string_view text);

} // namespace ollamalibrary
