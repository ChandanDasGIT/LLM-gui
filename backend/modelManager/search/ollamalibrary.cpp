#include "modelManager/search/ollamalibrary.h"

#include "modelManager/search/modelfit.h"

#include <cstdlib>

namespace ollamalibrary {

namespace {

constexpr auto npos = std::string_view::npos;

std::string trim(std::string_view text)
{
    std::size_t a = 0, b = text.size();
    while (a < b && (text[a] == ' ' || text[a] == '\n' || text[a] == '\r' || text[a] == '\t')) ++a;
    while (b > a && (text[b - 1] == ' ' || text[b - 1] == '\n' || text[b - 1] == '\r' || text[b - 1] == '\t')) --b;
    return std::string(text.substr(a, b - a));
}

// The value of attribute `name` in the tag that starts at `from`, or empty.
std::string attribute(std::string_view tag, std::string_view name)
{
    const std::string key = std::string(" ") + std::string(name) + "=\"";
    const std::size_t at = tag.find(key);
    if (at == npos) return {};
    const std::size_t start = at + key.size();
    const std::size_t end = tag.find('"', start);
    return end == npos ? std::string() : std::string(tag.substr(start, end - start));
}

// The text between the end of the opening tag at `open` and the next '<'.
std::string textAfter(std::string_view html, std::size_t open)
{
    const std::size_t start = html.find('>', open);
    if (start == npos) return {};
    const std::size_t end = html.find('<', start + 1);
    if (end == npos) return {};
    return trim(decodeEntities(html.substr(start + 1, end - start - 1)));
}

// The next opening tag `<name ...>` or `<name>` from `from` (so "<p" does not match "<path").
std::size_t findTag(std::string_view html, std::string_view name, std::size_t from)
{
    const std::string open = "<" + std::string(name);
    for (std::size_t at = html.find(open, from); at != npos; at = html.find(open, at + 1)) {
        const std::size_t after = at + open.size();
        if (after < html.size() && (html[after] == ' ' || html[after] == '>' || html[after] == '\n')) return at;
    }
    return npos;
}

bool isSizeLabel(std::string_view s)
{
    // 7b, 0.6b, 8x7b, e4b, 270m, 1t
    if (s.empty()) return false;
    const char last = s.back();
    if (last != 'b' && last != 'm' && last != 't' && last != 'k') return false;
    bool digit = false;
    for (std::size_t i = 0; i + 1 < s.size(); ++i) {
        const char c = s[i];
        if (c >= '0' && c <= '9') digit = true;
        else if (c != '.' && c != 'x' && c != 'e') return false;
    }
    return digit;
}

long long digitsOf(std::string_view text)
{
    std::string digits;
    for (char c : text)
        if (c >= '0' && c <= '9') digits += c;
    return digits.empty() ? -1 : std::atoll(digits.c_str());
}

} // namespace

std::string percentEncode(std::string_view text)
{
    static const char hex[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : text) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out += char(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

std::string decodeEntities(std::string_view text)
{
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '&') {
            out += text[i];
            continue;
        }
        const std::size_t semi = text.find(';', i);
        if (semi == npos || semi - i > 10) {
            out += '&';
            continue;
        }
        const std::string_view name = text.substr(i + 1, semi - i - 1);
        long code = -1;
        if (name == "amp") code = '&';
        else if (name == "lt") code = '<';
        else if (name == "gt") code = '>';
        else if (name == "quot") code = '"';
        else if (name == "apos") code = '\'';
        else if (name == "nbsp") code = ' ';
        else if (name.size() > 1 && name[0] == '#') {
            const std::string number(name.substr(1));
            code = (number[0] == 'x' || number[0] == 'X') ? std::strtol(number.c_str() + 1, nullptr, 16)
                                                          : std::strtol(number.c_str(), nullptr, 10);
        }
        if (code <= 0) {
            out += '&';
            continue;
        }
        // UTF-8
        const unsigned long u = (unsigned long)code;
        if (u < 0x80) out += char(u);
        else if (u < 0x800) { out += char(0xC0 | (u >> 6)); out += char(0x80 | (u & 0x3F)); }
        else if (u < 0x10000) { out += char(0xE0 | (u >> 12)); out += char(0x80 | ((u >> 6) & 0x3F)); out += char(0x80 | (u & 0x3F)); }
        else { out += char(0xF0 | (u >> 18)); out += char(0x80 | ((u >> 12) & 0x3F)); out += char(0x80 | ((u >> 6) & 0x3F)); out += char(0x80 | (u & 0x3F)); }
        i = semi;
    }
    return out;
}

std::string searchPath(std::string_view query, int page, const std::vector<std::string>& capabilities)
{
    std::string path = "/search?q=" + percentEncode(query) + "&c=local";
    for (const auto& c : capabilities) path += "&c=" + percentEncode(c);
    if (page > 1) path += "&page=" + std::to_string(page);
    return path;
}

SearchPage parseSearch(std::string_view html)
{
    SearchPage page;
    std::size_t at = 0;
    while ((at = html.find("<a href=\"/", at)) != npos) {
        const std::size_t tagEnd = html.find('>', at);
        if (tagEnd == npos) break;
        const std::string_view tag = html.substr(at, tagEnd - at);
        if (tag.find("class=\"group grid") == npos) {
            at = tagEnd;
            continue;
        }
        const std::size_t blockEnd = std::min(html.find("</a>", tagEnd), html.size());
        const std::string_view block = html.substr(tagEnd, blockEnd - tagEnd);
        at = blockEnd;

        Model m;
        std::string href = attribute(std::string(" ") + std::string(tag.substr(3)), "href");
        if (href.rfind("/library/", 0) == 0) m.name = href.substr(9);
        else m.name = href.substr(1);
        if (m.name.empty()) continue;

        if (const std::size_t p = findTag(block, "p", 0); p != npos) m.description = textAfter(block, p);
        if (const std::size_t d = block.find(" downloads\""); d != npos) {
            const std::size_t q = block.rfind('"', d);
            m.downloads = digitsOf(block.substr(q + 1, d - q - 1));
        }
        for (std::size_t s = 0; (s = findTag(block, "span", s)) != npos; ++s) {
            const std::size_t open = block.find('>', s);
            if (open == npos) break;
            if (block.substr(s, open - s).find("title=") != npos) continue;   // the "updated" age
            const std::string text = textAfter(block, s);
            if (text.empty() || text == m.name) continue;
            if (isSizeLabel(text)) m.sizes.push_back(text);
            else if (text == "tools" || text == "vision" || text == "thinking" || text == "embedding" || text == "audio")
                m.capabilities.push_back(text);
        }
        page.models.push_back(std::move(m));
    }
    page.hasMore = html.find("hx-get=\"/search?page=") != npos;
    return page;
}

std::string tagsPath(std::string_view modelName)
{
    const std::string name(modelName);
    return (name.find('/') == std::string::npos ? "/library/" + name : "/" + name) + "/tags";
}

std::vector<Tag> parseTags(std::string_view html)
{
    std::vector<Tag> tags;
    const std::string_view marker = "class=\"command hidden\" value=\"";
    std::size_t at = 0;
    while ((at = html.find(marker, at)) != npos) {
        const std::size_t start = at + marker.size();
        const std::size_t end = html.find('"', start);
        if (end == npos) break;
        Tag t;
        t.name = decodeEntities(html.substr(start, end - start));
        const std::size_t next = html.find(marker, end);
        const std::string_view row = html.substr(end, (next == npos ? html.size() : next) - end);
        at = end;
        std::vector<std::string> cells;
        for (std::size_t p = 0; (p = findTag(row, "p", p)) != npos; ++p) cells.push_back(textAfter(row, p));
        if (const std::size_t d = findTag(row, "div", 0); d != npos) t.input = textAfter(row, d);
        if (!cells.empty()) t.sizeText = cells[0];
        if (cells.size() > 1) t.context = cells[1];
        t.sizeBytes = modelfit::parseSize(t.sizeText);
        if (t.name.empty() || t.sizeBytes <= 0) continue;
        tags.push_back(std::move(t));
    }
    return tags;
}

} // namespace ollamalibrary
