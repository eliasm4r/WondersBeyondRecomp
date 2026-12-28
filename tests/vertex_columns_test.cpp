// Unpacks vertices in random formats with vertex_columns.h and one value at a time, the way the format is described, and
// compares the results byte by byte.
//
// g++ -std=c++20 -Iengine/include -Iengine/src/gpu tests/vertex_columns_test.cpp -o /tmp/vertex_columns_test && /tmp/vertex_columns_test

#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

#include "vertex_columns.h"

namespace {

using namespace wp;
using namespace wp::gx;

std::mt19937 g_random(1);

uint32_t below(uint32_t limit) {
    return static_cast<uint32_t>(g_random() % limit);
}

const uint8_t* fetch(const Element& element, const VertexArray& array, const uint8_t*& stream) {
    if (element.mode == kDirect) {
        const uint8_t* p = stream;
        stream += element.direct_size;
        return p;
    }
    uint32_t index = stream[0];
    stream++;
    if (element.mode == kIndex16) {
        index = index << 8 | stream[0];
        stream++;
    }
    return array.base + index * array.stride;
}

void expected(const Layout& layout, const VertexArray* arrays, const VertexWants& wants, const uint8_t* stream, uint8_t* out, uint32_t count) {
    for (uint32_t i = 0; i < count; i++, out += wants.stride) {
        uint32_t matrix[1 + kTexCoordCount] = {wants.position_matrix};
        std::memcpy(matrix + 1, wants.texture_matrix, sizeof wants.texture_matrix);
        for (uint32_t k = 0; k <= kTexCoordCount; k++) {
            if (k == 0 ? layout.position_matrix : (layout.texture_matrices >> (k - 1) & 1) != 0) {
                matrix[k] = *stream++ & 0x3F;
            }
        }
        float position[3] = {};
        float normal[3] = {0.0f, 0.0f, 1.0f};
        float texture[kTexCoordCount][2] = {};
        if (layout.position.mode != kNone) {
            const uint8_t* p = fetch(layout.position, arrays[0], stream);
            for (uint32_t n = 0; n < layout.position.components; n++) {
                position[n] = read_number(p + n * component_size(layout.position.format), layout.position.format, layout.position.shift);
            }
        }
        if (layout.normal.mode != kNone) {
            const uint8_t* p = fetch(layout.normal, arrays[1], stream);
            for (uint32_t n = 0; n < 3; n++) {
                normal[n] = read_normal_component(p + n * component_size(layout.normal.format), layout.normal.format);
            }
        }
        uint8_t colors[2][4];
        for (uint32_t k = 0; k < 2; k++) {
            std::memcpy(colors[k], wants.material[k], 4);
            if (layout.color[k].mode != kNone) {
                uint8_t given[4];
                uint8_t mask[4];
                read_color(fetch(layout.color[k], arrays[2 + k], stream), layout.color[k].format, given);
                std::memcpy(mask, &wants.from_vertex[k], 4);
                for (uint32_t n = 0; n < 4; n++) {
                    colors[k][n] = mask[n] ? given[n] : wants.material[k][n];
                }
            }
        }
        for (uint32_t k = 0; k < kTexCoordCount; k++) {
            const Element& element = layout.texture[k];
            if (element.mode != kNone) {
                const uint8_t* p = fetch(element, arrays[4 + k], stream);
                for (uint32_t n = 0; n < element.components; n++) {
                    texture[k][n] = read_number(p + n * component_size(element.format), element.format, element.shift);
                }
            }
        }
        uint8_t* to = out;
        auto put = [&to](const void* data, size_t size) {
            std::memcpy(to, data, size);
            to += size;
        };
        put(position, sizeof position);
        put(colors, sizeof colors);
        if (wants.normal) {
            put(normal, sizeof normal);
        }
        if (wants.indices) {
            uint8_t bytes[12] = {};
            for (uint32_t k = 0; k <= kTexCoordCount; k++) {
                bytes[k] = static_cast<uint8_t>(matrix[k]);
            }
            put(bytes, sizeof bytes);
        }
        put(texture, wants.inputs * sizeof texture[0]);
    }
}

Element number_element(uint32_t least, uint32_t most, bool may_lack) {
    Element element;
    element.mode = may_lack ? below(4) : 1 + below(3);
    element.components = least + below(most - least + 1);
    element.format = below(8);
    element.shift = below(32);
    element.direct_size = element.components * component_size(element.format);
    return element;
}

}

int main() {
    constexpr uint32_t kMemory = 0x1100000;
    std::vector<uint8_t> memory(kMemory);
    for (size_t i = 0; i < memory.size(); i += 4) {
        const uint32_t word = static_cast<uint32_t>(g_random());
        std::memcpy(&memory[i], &word, sizeof word);
    }
    uint32_t planned = 0;
    for (uint32_t round = 0; round < 200000; round++) {
        Layout layout;
        layout.position_matrix = below(3) == 0;
        layout.texture_matrices = below(4) == 0 ? below(256) : 0;
        layout.position = number_element(2, 3, below(50) == 0);
        layout.normal = number_element(3, 3, true);
        if (below(4) == 0) {
            layout.normal.components = 9;
            layout.normal.direct_size *= 3;
        }
        layout.size = (layout.position_matrix ? 1 : 0) + static_cast<uint32_t>(__builtin_popcount(layout.texture_matrices)) + element_size(layout.position) + element_size(layout.normal);
        for (Element& color : layout.color) {
            color.mode = below(4);
            color.format = below(8);
            color.direct_size = color_size(color.format);
            layout.size += element_size(color);
        }
        const uint32_t coordinates = below(kTexCoordCount + 1);
        for (uint32_t k = 0; k < coordinates; k++) {
            layout.texture[k] = number_element(1, 2, true);
            layout.size += element_size(layout.texture[k]);
        }
        VertexArray arrays[4 + kTexCoordCount];
        for (VertexArray& array : arrays) {
            array.stride = below(256);
            array.address = 0x80000000u | below(1000);
            array.base = memory.data() + (array.address & kAddressMask);
        }
        VertexWants wants;
        wants.normal = below(2) != 0;
        wants.indices = layout.position_matrix || layout.texture_matrices != 0 || below(4) == 0;
        wants.inputs = below(kTexCoordCount + 1);
        wants.stride = 20 + (wants.normal ? 12 : 0) + (wants.indices ? 12 : 0) + wants.inputs * 8;
        for (uint32_t k = 0; k < 2; k++) {
            const uint32_t masks[4] = {0, 0x00FFFFFF, 0xFF000000, 0xFFFFFFFF};
            wants.from_vertex[k] = masks[below(4)];
            for (uint8_t& value : wants.material[k]) {
                value = static_cast<uint8_t>(below(256));
            }
        }
        wants.position_matrix = below(64);
        for (uint32_t& matrix : wants.texture_matrix) {
            matrix = below(64);
        }
        const uint32_t count = 1 + below(12);
        // A piece of memory of its own: nothing behind the display list may be read.
        const uint32_t from = below(1000000);
        const std::vector<uint8_t> stream(memory.begin() + from, memory.begin() + from + count * layout.size);
        std::vector<uint8_t> wanted(count * wants.stride + 16, 0xA5);
        std::vector<uint8_t> found = wanted;
        VertexPlan plan;
        if (!plan_vertices(plan, layout, arrays, wants)) {
            std::printf("round %u: no plan\n", round);
            return 1;
        }
        planned++;
        expected(layout, arrays, wants, stream.data(), wanted.data(), count);
        unpack_vertices(plan, stream.data(), found.data(), count);
        if (wanted != found) {
            size_t at = 0;
            while (wanted[at] == found[at]) {
                at++;
            }
            std::printf("round %u: vertex %zu differs at byte %zu\n", round, at / wants.stride, at % wants.stride);
            return 1;
        }
    }
    // An array at the end of memory has no plan.
    Layout layout;
    layout.position = {kIndex16, 3, 4, 0, 12};
    layout.size = 2;
    VertexArray arrays[4 + kTexCoordCount] = {};
    arrays[0] = {0x90000000u | (kPhysicalSize - 0x1000), 12, nullptr};
    VertexWants wants;
    wants.stride = 20;
    VertexPlan plan;
    if (plan_vertices(plan, layout, arrays, wants)) {
        std::printf("an array past the end of memory was accepted\n");
        return 1;
    }
    std::printf("%u random vertex formats, no difference\n", planned);
    return 0;
}
