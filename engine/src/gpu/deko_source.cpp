#include "deko_source.h"

#include <algorithm>
#include <cstdlib>

namespace wp::gl_deko {

namespace {

bool starts(const std::string& text, const char* with) {
    return text.rfind(with, 0) == 0;
}

void replace_all(std::string& text, const std::string& from, const std::string& to) {
    for (size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) {
        text.replace(at, from.size(), to);
    }
}

std::vector<std::string> words_of(const std::string& line) {
    std::vector<std::string> words;
    std::string word;
    for (char c : line) {
        if (c == ' ' || c == ';' || c == '\t') {
            if (!word.empty()) {
                words.push_back(word);
                word.clear();
            }
        } else {
            word += c;
        }
    }
    if (!word.empty()) {
        words.push_back(word);
    }
    return words;
}

uint32_t number_after(const std::string& line, const char* what) {
    size_t at = line.find(what);
    return at == std::string::npos ? 0 : static_cast<uint32_t>(std::strtoul(line.c_str() + at + std::string(what).size(), nullptr, 10));
}

}

Source adapt(bool vertex, const std::string& glsl) {
    Source out;
    const bool general = glsl.find("#version 460") == std::string::npos;
    std::vector<std::string> lines;
    for (size_t at = 0; at < glsl.size();) {
        size_t end = glsl.find('\n', at);
        end = end == std::string::npos ? glsl.size() : end;
        lines.push_back(glsl.substr(at, end - at));
        at = end + 1;
    }
    std::string loose;
    uint32_t loose_size = 0;
    size_t loose_at = lines.size();
    uint32_t next_texture = 0;
    int depth = 0;
    for (size_t i = 0; i < lines.size(); i++) {
        std::string& line = lines[i];
        const int before = depth;
        depth += static_cast<int>(std::count(line.begin(), line.end(), '{')) - static_cast<int>(std::count(line.begin(), line.end(), '}'));
        if (before != 0) {
            // OpenGL counts lines from the bottom and deko3d from the top. The Wii's first line comes first in memory with both.
            if (general && vertex && line.find("gl_Position = vec4(") != std::string::npos) {
                replace_all(line, ", -", ", ");
            }
            continue;
        }
        if (starts(line, "#version") || starts(line, "#extension") || starts(line, "precision ")) {
            line.clear();
        } else if (starts(line, "uniform samplerBuffer ")) {
            line = "layout(std430, binding = 0) readonly buffer Rows { vec4 wp_rows[]; };";
            out.rows = true;
        } else if (starts(line, "uniform sampler2D ")) {
            out.textures |= 1u << next_texture;
            line = "layout(binding = " + std::to_string(next_texture++) + ") " + line;
        } else if (starts(line, "layout(binding = ") && line.find("uniform sampler2D ") != std::string::npos) {
            out.textures |= 1u << number_after(line, "binding = ");
        } else if (starts(line, "uniform float flip;")) {
            line = "const float flip = 1.0;"; // The first line is at the top wherever it is drawn to.
        } else if (starts(line, "uniform ")) {
            const std::vector<std::string> words = words_of(line);
            const uint32_t size = words[1] == "vec4" ? 16 : 4;
            loose_size = (loose_size + size - 1) / size * size;
            out.uniforms.push_back({words[2], kLooseBinding, loose_size, size});
            loose_size += size;
            loose += "    " + words[1] + " " + words[2] + ";\n";
            loose_at = std::min(loose_at, i);
            line.clear();
        } else if (starts(line, "layout(std140) uniform ")) {
            const uint32_t buffer = line.find("CopyConstants") != std::string::npos ? 1 : 0;
            out.buffers |= 1u << buffer;
            line.replace(0, std::string("layout(std140)").size(), "layout(std140, binding = " + std::to_string(kBufferBinding + buffer) + ")");
        } else if (starts(line, "layout(std140, binding = ") && i + 1 < lines.size()) {
            // An array of rows of its own: the text says how many.
            const std::vector<std::string> words = words_of(lines[i + 1]);
            const size_t bracket = words.size() < 2 ? std::string::npos : words[1].find('[');
            if (bracket != std::string::npos) {
                const uint32_t binding = number_after(line, "binding = ");
                const uint32_t size = 16 * number_after(words[1], "[");
                out.uniforms.push_back({words[1].substr(0, bracket), binding, 0, size});
                out.blocks.push_back({binding, size});
            }
        } else if (starts(line, "in ") || starts(line, "out ")) {
            line = "layout(location = 0) " + line;
        }
    }
    if (loose_size != 0) {
        lines[loose_at] = "layout(std140, binding = " + std::to_string(kLooseBinding) + ") uniform Loose {\n" + loose + "};";
        out.blocks.push_back({kLooseBinding, loose_size});
    }
    out.text = "#version 460\n";
    for (const std::string& line : lines) {
        if (!line.empty()) {
            out.text += line + "\n";
        }
    }
    if (out.rows) {
        replace_all(out.text, "texelFetch(rows, at)", "wp_rows[at]");
    }
    return out;
}

uint64_t source_hash(bool vertex, const std::string& text) {
    uint64_t hash = 14695981039346656037ull;
    auto add = [&hash](uint8_t byte) { hash = (hash ^ byte) * 1099511628211ull; };
    add(vertex ? 'v' : 'f');
    for (char c : text) {
        add(static_cast<uint8_t>(c));
    }
    return hash;
}

}
