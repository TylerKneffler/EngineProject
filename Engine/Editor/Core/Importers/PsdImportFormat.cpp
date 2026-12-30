#include "Editor/Core/Importers/PsdImporter.h"
#include "imgui.h"
#include "Editor/Core/Importers/ImportExtensions.h"
#include <cmath>
#include <cwchar>

// Layered drawings in the import dialog, and as a format of the import commands.
namespace Engine::Editor
{
namespace
{
const char* OptionsHelp()
{ return "--pixels-per-unit=<number> (100), --no-hidden-layers (instead of switched-off objects), --rig (bones, warps and controls for a character)"; }

void DrawSettings(PsdImporter::Settings& settings)
{
    auto options = PsdImporter::Options::From(settings);
    ImGui::Separator();
    ImGui::TextUnformatted("Layers");
    ImGui::SetNextItemWidth(130.f);
    bool changed = ImGui::InputFloat("Pixels per unit", &options.pixelsPerUnit, 0.f, 0.f, "%.1f");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "How many pixels of the drawing are as long as one unit of the scene.");
    changed = ImGui::Checkbox("Hidden layers as switched-off objects", &options.hidden) || changed;
    changed = ImGui::Checkbox("Rig as a character", &options.rig) || changed;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "Bones, warps and a board that turns the head, for layers named by what they show:\nFace, Eye White L, Iris L, Brow L, Mouth, Hair Front, Hair Back, Body.\nThe same as Build Layered Character on the control rig later.");
    if (changed) settings = options.Save();
}
}

void RegisterPsdImportFormats()
{
    for (const char* extension : { ".psd", ".psb" })
    {
        ImportFormat format;
        format.extension = extension;
        format.description = "Layered drawing";
        format.model = false;
        format.inspectorNote = "Import makes a prefab with a sprite for each layer. Import Again on that prefab takes over later changes.";
        format.options = OptionsHelp();
        format.defaultSettings = [] { return PsdImporter::Options().Save(); };
        format.drawSettings = DrawSettings;
        format.validateSettings = [](const PsdImporter::Settings& settings)
        {
            const float unit = PsdImporter::Options::From(settings).pixelsPerUnit;
            return std::isfinite(unit) && unit >= .01f ? std::string() : std::string("Pixels per unit must be more than 0.");
        };
        format.parseArgument = [](const std::wstring& argument, PsdImporter::Settings& settings)
        {
            auto options = PsdImporter::Options::From(settings);
            constexpr const wchar_t* Unit = L"--pixels-per-unit=";
            if (argument.rfind(Unit, 0) == 0)
            {
                wchar_t* end = nullptr;
                const wchar_t* number = argument.c_str() + std::wcslen(Unit);
                options.pixelsPerUnit = std::wcstof(number, &end);
                if (end == number || *end) return false;
            }
            else if (argument == L"--no-hidden-layers") options.hidden = false;
            else if (argument == L"--rig") options.rig = true;
            else return false;
            settings = options.Save();
            return true;
        };
        format.import = [](const ImportRequest& request) { return PsdImporter::Import(request.sourcePath, request.assetsDirectory, PsdImporter::Options::From(request.settings)); };
        format.update = [](const ImportRequest& request, const std::string& prefab) { return PsdImporter::Update(prefab, request.sourcePath); };
        ImportExtensions::RegisterFormat(std::move(format));
    }
}
}
