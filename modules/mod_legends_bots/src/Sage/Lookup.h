#ifndef LOA_LEGENDS_SAGE_LOOKUP_H
#define LOA_LEGENDS_SAGE_LOOKUP_H

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace LegendsBots::Sage
{
enum class Kind { Item, Quest, Npc };

inline std::string_view Trim(std::string_view text)
{
    auto const first = text.find_first_not_of(" \t");
    return first == text.npos ? std::string_view{} : text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

inline std::string Key(std::string_view text)
{
    std::string key;
    for (char c : Trim(text))
    {
        if (c == ' ' || c == '\t')
        {
            if (!key.empty() && key.back() != ' ')
                key += ' ';
        }
        else
            key += c >= 'A' && c <= 'Z' ? char(c + ('a' - 'A')) : c;
    }
    return key;
}

inline uint32_t ParseId(std::string_view text)
{
    if (text.empty())
        return 0;
    uint32_t id = 0;
    auto const result = std::from_chars(text.data(), text.data() + text.size(), id);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size() ? id : 0;
}

struct Query
{
    uint32_t id = 0;
    std::string name;
    explicit operator bool() const { return id || !name.empty(); }
};

inline Query Parse(Kind kind, std::string_view text)
{
    text = Trim(text);
    if (text.empty() || text.size() > 240 || text.find_first_of("\r\n") != text.npos)
        return {};
    if (text.front() == '|')
    {
        if (kind == Kind::Npc)
            return {};
        bool const colored = text.substr(0, 2) == "|c";
        if (colored)
        {
            if (text.size() < 12 || text.substr(2, 8).find_first_not_of("0123456789abcdefABCDEF") != text.npos ||
                text.substr(text.size() - 2) != "|r")
                return {};
            text = text.substr(10, text.size() - 12);
        }
        std::string_view const prefix = kind == Kind::Item ? "|Hitem:" : "|Hquest:";
        if (text.substr(0, prefix.size()) != prefix)
            return {};
        text.remove_prefix(prefix.size());
        auto const split = text.find("|h[");
        if (split == text.npos || text.size() < split + 6 || text.substr(text.size() - 3) != "]|h" ||
            text.substr(split + 3, text.size() - split - 6).find('|') != text.npos)
            return {};
        auto const data = text.substr(0, split);
        if (data.find_first_not_of("0123456789:-+") != data.npos)
            return {};
        return {ParseId(data.substr(0, data.find(':'))), {}};
    }
    if (text.find('|') != text.npos)
        return {};
    if (text.find_first_not_of("0123456789") == text.npos)
        return {ParseId(text), {}};
    return {0, Key(text)};
}

class NameIndex
{
public:
    void Add(std::string_view name, uint32_t id)
    {
        auto key = Key(name);
        if (!key.empty())
        {
            auto& ids = _names[key];
            auto at = std::lower_bound(ids.begin(), ids.end(), id);
            if (at == ids.end() || *at != id)
                ids.insert(at, id);
        }
    }

    std::vector<uint32_t> const* Find(std::string const& key) const
    {
        auto const at = _names.find(key);
        return at == _names.end() ? nullptr : &at->second;
    }

private:
    std::unordered_map<std::string, std::vector<uint32_t>> _names;
};
}

#endif
