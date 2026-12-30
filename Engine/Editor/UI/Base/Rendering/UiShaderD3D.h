#pragma once

#include <d3dcompiler.h>
#include <string>
#include <wrl/client.h>

namespace Engine::Editor
{
// The shader is small: compiling it at startup takes milliseconds.
inline Microsoft::WRL::ComPtr<ID3DBlob> CompileUiShader(const std::string& path, const char* entry, const char* profile, std::string& error)
{
    Microsoft::WRL::ComPtr<ID3DBlob> code, messages;
    const std::wstring file(path.begin(), path.end());
    if (FAILED(D3DCompileFromFile(file.c_str(), nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE, entry, profile,
        D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &messages)))
    {
        error = "Could not compile " + path + " (" + entry + ")" +
            (messages ? ": " + std::string(static_cast<const char*>(messages->GetBufferPointer())) : ".");
        return nullptr;
    }
    return code;
}
}
