// The game's text tables (FEENG.loc and FESP.loc for the menus, MCENG.loc and MCSP.loc for the saves) as the Switch
// shows them: "Xbox" goes from the save messages, and START is the + button. A table finds its strings by their offsets,
// so each is changed where it stands: the new text is never longer, and zeros fill what it leaves.
// A .loc: a "LOCH" header (+0x10 the first table's offset), then "LOCL": tag, size, 0, count, count offsets from its
// start, and the strings, UTF-16LE with a 0 at the end.
#include <cctype>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "core/log.h"

namespace street {
namespace {

struct Change {
    const char16_t *from, *to;
};
constexpr Change kChanges[] = {
    // the space inside "hard disk" is a hard one in the game's tables
    {u"Your Xbox doesn't have enough", u"There are not enough"},
    {u"your Xbox console", u"your console"},
    {u"Xbox hard\u00A0disk", u"SD\u00A0card"},
    {u"press START", u"press +"},
    {u"PRESS START", u"PRESS +"},
    {u"Xbox no tiene suficientes", u"No hay suficientes"},
    {u"la consola Xbox", u"la consola"},
    {u"disco\u00A0de\u00A0memoria de Xbox", u"tarjeta\u00A0SD"},
    {u"pulsa el botón START", u"pulsa el botón +"},
    {u"presiona START", u"presiona +"},
    {u"PRESIONAR START", u"PRESIONAR +"},
};

uint32_t U32(const std::vector<uint8_t>& d, size_t o) {
    uint32_t v;
    std::memcpy(&v, d.data() + o, 4);
    return v;
}

}  // namespace

void PatchText(const std::string& name, std::vector<uint8_t>& d) {
    if (name.size() < 4 || name[name.size() - 4] != '.' || std::tolower(uint8_t(name[name.size() - 3])) != 'l' ||
        std::tolower(uint8_t(name[name.size() - 2])) != 'o' || std::tolower(uint8_t(name[name.size() - 1])) != 'c')
        return;
    if (d.size() < 0x14 || std::memcmp(d.data(), "LOCH", 4) != 0) return;
    const size_t table = U32(d, 0x10);
    if (table > d.size() - 16 || std::memcmp(d.data() + table, "LOCL", 4) != 0) return;
    const size_t size = U32(d, table + 4), count = U32(d, table + 12);
    if (size > d.size() - table || size < 16 || count > (size - 16) / 4) return;
    int changed = 0;
    for (size_t k = 0; k < count; k++) {
        const size_t at = U32(d, table + 16 + k * 4);
        std::u16string s;
        for (size_t p = at; p + 1 < size; p += 2) {
            const char16_t c = char16_t(d[table + p] | d[table + p + 1] << 8);
            if (!c) break;
            s += c;
        }
        const size_t length = s.size();
        for (const Change& c : kChanges) {
            const size_t i = s.find(c.from);
            if (i != std::u16string::npos) s.replace(i, std::char_traits<char16_t>::length(c.from), c.to);
        }
        if (s.size() >= length) continue;  // every change shortens
        changed++;
        s.resize(length, u'\0');
        for (size_t i = 0; i < length; i++) {
            d[table + at + i * 2] = uint8_t(s[i]);
            d[table + at + i * 2 + 1] = uint8_t(s[i] >> 8);
        }
    }
    LOGR("text: %s, %d of %zu strings changed", name.c_str(), changed, count);
}

}  // namespace street
