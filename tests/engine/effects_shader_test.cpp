#include <windows.h>

#include <d3dcompiler.h>

#include <atomic>
#include <cstdio>
#include <regex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "gx_effects_shader.h"

int main() {
    const std::string source = wp::gx::render::kEffectsShaderSource;
    const std::regex entry(R"(\b(\w+_main|\w+_vertex|leaf_grow)\()");
    std::set<std::string> names;
    for (std::sregex_iterator i(source.begin(), source.end(), entry), end; i != end; ++i) {
        names.insert((*i)[1]);
    }
    std::atomic<int> failures = names.size() < 20 ? 1 : 0;
    std::vector<std::thread> workers;
    for (const char* high : {"0", "1"}) {
        workers.emplace_back([&, high] {
            const std::string text = std::string("#define HIGH ") + high + "\n" + source;
            for (const std::string& name : names) {
                const char* profile = name == "leaf_grow" ? "gs_5_0" : name.find("_vertex") != std::string::npos ? "vs_5_0" : "ps_5_0";
                ID3DBlob* code = nullptr;
                ID3DBlob* errors = nullptr;
                if (FAILED(D3DCompile(text.data(), text.size(), "effects", nullptr, nullptr, name.c_str(), profile, D3DCOMPILE_SKIP_OPTIMIZATION, 0, &code, &errors))) {
                    failures++;
                    std::printf("%s, HIGH %s: %s\n", name.c_str(), high, errors ? static_cast<const char*>(errors->GetBufferPointer()) : "no message");
                }
                if (code) { code->Release(); }
                if (errors) { errors->Release(); }
            }
        });
    }
    for (std::thread& worker : workers) {
        worker.join();
    }
    std::printf("%zu shaders, %d failures\n", names.size(), failures.load());
    return failures != 0;
}
