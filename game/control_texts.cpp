#include "control_texts.h"

#include "control_texts_table.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <string>

namespace wp::game {

namespace {

constexpr char16_t kTag = 0x0e;
constexpr char16_t kIconTags = 2;
constexpr size_t kTagUnits = 4;
constexpr size_t kFileHeader = 32;
constexpr size_t kBlockHeader = 16;

uint32_t read32(const uint8_t* at) {
    return static_cast<uint32_t>(at[0]) << 24 | static_cast<uint32_t>(at[1]) << 16 | static_cast<uint32_t>(at[2]) << 8 | at[3];
}

std::u16string read_text(const uint8_t* at, size_t room) {
    std::u16string text;
    size_t in_tag = 0;
    for (size_t i = 0; i < room; i++) {
        const char16_t unit = static_cast<char16_t>(at[2 * i] << 8 | at[2 * i + 1]);
        if (in_tag > 0) {
            in_tag--;
        } else if (unit == 0) {
            return text;
        } else if (unit == kTag && i + kTagUnits <= room) {
            in_tag = kTagUnits - 1 + static_cast<size_t>(at[2 * i + 6] << 8 | at[2 * i + 7]) / 2;
        }
        text += unit;
    }
    return {};
}

class Writer {
public:
    void add(char16_t unit) {
        if (wrapping_ && unit == u'\n') {
            const char16_t before = text_.empty() ? u'\0' : text_.back();
            wrapping_ = before != u'.' && before != u'!' && before != u'?';
            unit = wrapping_ ? u' ' : unit;
        }
        if (unit == u'\n') {
            column_ = 0;
            space_ = std::u16string::npos;
        } else {
            column_++;
            space_ = unit == u' ' ? text_.size() : space_;
        }
        text_ += unit;
        if (wrapping_ && column_ > kWidestLine && space_ != std::u16string::npos) {
            text_[space_] = u'\n';
            column_ = text_.size() - space_ - 1;
            space_ = std::u16string::npos;
        }
    }

    void add_tag(std::u16string_view tag) {
        text_ += tag;
        column_ += tag[1] == kIconTags ? kIconColumns : 0;
        if (tag[1] == 0 && tag[2] == kNextPage) {
            wrapping_ = false;
            column_ = 0;
            space_ = std::u16string::npos;
        }
    }

    void add_new(std::u16string_view added) {
        for (size_t i = 0; i < added.size(); i++) {
            if (added[i] == u'{') {
                const char16_t tag[] = {kTag, kIconTags, static_cast<char16_t>(added[i + 1] - u'0'), 0};
                add_tag({tag, std::size(tag)});
                i += 2;
            } else {
                add(added[i]);
            }
        }
    }

    void wrap() {
        wrapping_ = true;
    }

    const std::u16string& text() const {
        return text_;
    }

private:
    static constexpr size_t kWidestLine = 36;
    static constexpr size_t kIconColumns = 2;
    static constexpr char16_t kNextPage = 4;
    std::u16string text_;
    size_t column_ = 0;
    size_t space_ = std::u16string::npos;
    bool wrapping_ = false;
};

bool matches(const std::u16string& text, size_t at, std::u16string_view phrase) {
    if (text.size() - at < phrase.size()) {
        return false;
    }
    for (size_t i = 0; i < phrase.size(); i++) {
        const char16_t unit = text[at + i];
        if (unit != phrase[i] && !(phrase[i] == u' ' && unit == u'\n')) {
            return false;
        }
    }
    return true;
}

std::u16string with_phrases(const std::u16string& text) {
    Writer writer;
    for (size_t i = 0; i < text.size();) {
        const Phrase* found = std::find_if(std::begin(kPhrases), std::end(kPhrases), [&](const Phrase& phrase) { return matches(text, i, phrase.from); });
        if (found != std::end(kPhrases)) {
            writer.wrap();
            writer.add_new(found->to);
            i += found->from.size();
        } else if (text[i] == kTag && i + kTagUnits <= text.size()) {
            const size_t length = std::min(kTagUnits + text[i + 3] / 2, text.size() - i);
            writer.add_tag({text.data() + i, length});
            i += length;
        } else {
            writer.add(text[i++]);
        }
    }
    return writer.text();
}

std::u16string corrected(const std::u16string& text) {
    uint32_t hash = 0x811c9dc5;
    for (const char16_t unit : text) {
        hash = (hash ^ unit) * 0x01000193;
    }
    for (const WholeText& whole : kWholeTexts) {
        if (whole.hash == hash) {
            Writer writer;
            writer.add_new(whole.text);
            return writer.text();
        }
    }
    return text.find(u"Wii") == std::u16string::npos ? text : with_phrases(text);
}

int correct_block(uint8_t* block, size_t size) {
    const size_t count = size >= 4 ? read32(block) : 0;
    if (count > (size - std::min<size_t>(size, 4)) / 4) {
        return 0;
    }
    int changed = 0;
    for (size_t i = 0; i < count; i++) {
        const size_t start = read32(block + 4 + 4 * i);
        const size_t end = i + 1 < count ? read32(block + 8 + 4 * i) : size;
        if (start >= end || end > size) {
            continue;
        }
        const std::u16string text = read_text(block + start, (end - start) / 2);
        const std::u16string better = corrected(text);
        if (better == text || better.size() > text.size()) {
            continue;
        }
        uint8_t* out = block + start;
        for (const char16_t unit : better) {
            *out++ = static_cast<uint8_t>(unit >> 8);
            *out++ = static_cast<uint8_t>(unit);
        }
        std::memset(out, 0, 2);
        changed++;
    }
    return changed;
}

}

int correct_control_texts(uint8_t* file, size_t size) {
    if (size < kFileHeader || std::memcmp(file, "MsgStdBn", 8) != 0) {
        return 0;
    }
    size_t at = kFileHeader;
    while (size - at >= kBlockHeader) {
        const size_t length = read32(file + at + 4);
        const size_t room = size - at - kBlockHeader;
        if (length > room) {
            return 0;
        }
        if (std::memcmp(file + at, "TXT2", 4) == 0) {
            return correct_block(file + at + kBlockHeader, length);
        }
        at += kBlockHeader + std::min(room, (length + 15) & ~size_t{15});
    }
    return 0;
}

}
