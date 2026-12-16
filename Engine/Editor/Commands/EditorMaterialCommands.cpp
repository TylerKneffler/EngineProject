#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Components/Materials/Material.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/View/Views/AssetsExplorerView.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/Core/View/Views/PropertiesView.h"
#include "Editor/State/EditorState.h"

#include <algorithm>
#include <fstream>

// Commands for material files. The Material on an object is a component:
// 'engine component set <object> Material.<field>'.
namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Components::Material;
using Engine::Core::Object;
namespace fs = std::filesystem;

namespace
{
bool IsMaterial(const fs::path& path)
{
    const std::string extension = Lower(path.extension().string());
    return extension == ".material" || extension == ".mat";
}

// A material file: what it says, and that over the defaults of what it leaves out.
struct File
{
    std::string path, error;
    JsonValue written, all;

    File(const EditorCommandContext& context, const CommandArguments& arguments)
    {
        path = ResolveAsset(context, arguments.String("material"), arguments.callerDirectory, error);
        if (path.empty()) return;
        if (!IsMaterial(path)) { error = path + " is not a .material file."; return; }
        try { written = Engine::Serialization::JsonParseFile(path); }
        catch (const std::exception& exception) { error = "Could not read " + path + ": " + exception.what(); return; }
        if (!written.IsObject()) { error = path + " is not a material."; return; }
        all = Material().FileData(true);
        for (size_t index = 0; index < written.ObjectSize(); ++index) all.Set(written.ObjectKey(index), written.ObjectValue(index));
    }
    bool Ok() const { return error.empty(); }

    bool Save(EditorCommandContext& context)
    {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << Engine::Serialization::JsonWrite(written);
        output.close();
        if (!output) { error = "Could not write " + path + "."; return false; }
        Material::InvalidateFiles();
        // Open scenes read it again, as after an edit in the inspector.
        if (auto* assets = context.state.GetAssets(); assets && assets->OnAssetContentsChanged) assets->OnAssetContentsChanged(path);
        return true;
    }
};

CommandResult Done(const EditorCommandContext& context, const std::string& text, const std::string& path)
{
    if (auto* console = context.state.GetConsole()) console->AddLog(ConsoleView::Level::Info, "[Material] " + text);
    JsonValue data = JsonValue::MakeObject();
    data.Set("path", JsonValue(path));
    return CommandResult::Success(text, std::move(data));
}

// A field by its name without regard to case; empty with suggestions in error.
std::string FieldName(const File& file, const std::string& typed, std::string& error)
{
    std::vector<std::string> names;
    for (size_t index = 0; index < file.all.ObjectSize(); ++index)
    {
        const std::string& name = file.all.ObjectKey(index);
        if (Lower(name) == Lower(typed)) return name;
        names.push_back(name);
    }
    error = "Materials have no '" + typed + "'.";
    const std::string similar = Similar(names, typed);
    error += similar.empty() ? " 'engine material get <file>' shows what they have." : similar;
    return {};
}

CommandOutcome Get(EditorCommandContext& context, const CommandArguments& arguments)
{
    const File file(context, arguments);
    if (!file.Ok()) return CommandResult::Failure(file.error);
    if (arguments.Has("field"))
    {
        std::string error;
        const std::string name = FieldName(file, arguments.String("field"), error);
        if (name.empty()) return CommandResult::Failure(error, UsageError);
        JsonValue data = JsonValue::MakeObject();
        data.Set(name, Tidy(file.all[name]));
        return CommandResult::Success(ValueText(Tidy(file.all[name])), std::move(data));
    }
    std::string text;
    int defaults = 0;
    const JsonValue standard = Material().FileData(true);
    for (size_t index = 0; index < file.all.ObjectSize(); ++index)
    {
        const std::string& name = file.all.ObjectKey(index);
        const std::string value = ValueText(Tidy(file.all.ObjectValue(index)));
        if (!arguments.Flag("all") && standard.Has(name) && ValueText(Tidy(standard[name])) == value) { ++defaults; continue; }
        text += name + " = " + (value.empty() ? "(none)" : value) + "\n";
    }
    if (defaults) text += std::to_string(defaults) + " more have their default value; --all shows them.";
    return CommandResult::Success(text, Tidy(file.all));
}

// Objects store every value next to the link, and the stored ones win.
std::string UsersNote(const EditorCommandContext& context, const std::string& path)
{
    std::string error;
    const Engine::Scene::Scene* scene = CommandScene(context, error);
    if (!scene) return {};
    std::vector<Object*> users;
    for (const auto& object : scene->GetObjects())
        if (const Material* material = object ? object->GetComponent<Material>() : nullptr)
        {
            std::error_code ignored;
            if (!material->GetFilePath().empty() && fs::equivalent(material->GetFilePath(), path, ignored)) users.push_back(object.get());
        }
    if (users.empty()) return {};
    return "\nUsed by " + ListNames(users) + ", which keep" + (users.size() == 1 ? "s" : "") +
        " the values stored in the scene. 'engine material assign' loads the file again.";
}

CommandOutcome Set(EditorCommandContext& context, const CommandArguments& arguments)
{
    File file(context, arguments);
    if (!file.Ok()) return CommandResult::Failure(file.error);
    const auto words = arguments.Strings("values");
    if (words.size() < 2 || words.size() % 2)
        return CommandResult::Failure("Give a field and its value, or several pairs.", UsageError);
    std::string text, error;
    for (size_t index = 0; index < words.size(); index += 2)
    {
        const std::string name = FieldName(file, words[index], error);
        if (name.empty()) return CommandResult::Failure(error, UsageError);
        if (name == "version") return CommandResult::Failure("The version cannot be changed.", UsageError);
        const JsonValue before = file.all[name];
        JsonValue value;
        if (!ConvertToTypeOf(before, words[index + 1], value, error)) return CommandResult::Failure(name + ": " + error, UsageError);
        if (name == "shader" && !value.AsString().empty() && Lower(fs::path(value.AsString()).extension().string()) != ".hlsl")
            return CommandResult::Failure("A shader is an .hlsl file.", UsageError);
        file.written.Set(name, value);
        file.all.Set(name, value);
        text += "\n  " + name + " = " + ValueText(Tidy(value)) + "  (was " + ValueText(Tidy(before)) + ")";
    }
    if (!file.Save(context)) return CommandResult::Failure(file.error);
    return Done(context, file.path + text + UsersNote(context, file.path), file.path);
}

CommandOutcome SetShader(EditorCommandContext& context, const CommandArguments& arguments)
{
    File file(context, arguments);
    if (!file.Ok()) return CommandResult::Failure(file.error);
    const std::string typed = arguments.String("shader");
    std::string shader, error;
    if (typed != "default")
    {
        shader = fs::path(ResolveAsset(context, typed, arguments.callerDirectory, error)).generic_string();
        if (shader.empty()) return CommandResult::Failure(error);
        if (Lower(fs::path(shader).extension().string()) != ".hlsl") return CommandResult::Failure(shader + " is not an .hlsl file.", UsageError);
    }
    const std::string before = file.all["shader"].AsString();
    file.written.Set("shader", JsonValue(shader));
    if (!file.Save(context)) return CommandResult::Failure(file.error);
    return Done(context, file.path + " now uses " + (shader.empty() ? "the built-in shader" : shader) + "  (was " +
        (before.empty() ? "the built-in shader" : before) + "). 'engine problems' shows errors in it." + UsersNote(context, file.path), file.path);
}

CommandOutcome Create(EditorCommandContext& context, const CommandArguments& arguments)
{
    const AssetsExplorerView* assets = context.state.GetAssets();
    if (!assets) return CommandResult::Failure("The Assets panel is not available.");
    const fs::path typed = fs::u8path(arguments.String("path"));
    std::string error;
    // Only a name: in the folder the Assets panel shows.
    const std::string folder = typed.has_parent_path()
        ? ResolveAsset(context, typed.parent_path().string(), arguments.callerDirectory, error) : assets->GetCurrentDirectory();
    if (folder.empty()) return CommandResult::Failure(error);
    fs::path path = fs::path(folder) / typed.filename();
    if (!IsMaterial(path)) path += ".material";
    std::error_code ignored;
    if (fs::exists(path, ignored) && !arguments.Flag("yes"))
        return CommandResult::Failure(path.generic_string() + " already exists. Add --yes to replace it.", UsageError);
    Material material;
    if (arguments.Has("from"))
    {
        Engine::Scene::Scene* scene = CommandScene(context, error);
        const auto* object = scene ? FindObject(*scene, arguments.String("from"), error) : nullptr;
        if (!object) return CommandResult::Failure(error);
        const auto* source = object->GetComponent<Material>();
        if (!source) return CommandResult::Failure(ObjectPath(*object) + " has no Material.");
        material.Deserialize(source->Serialize());
    }
    if (!material.SaveToFile(path.string())) return CommandResult::Failure("Could not write " + path.generic_string() + ".");
    return Done(context, "Created " + path.string(), path.string());
}

CommandOutcome Assign(EditorCommandContext& context, const CommandArguments& arguments)
{
    const File file(context, arguments);
    if (!file.Ok()) return CommandResult::Failure(file.error);
    std::string error;
    Engine::Scene::Scene* scene = CommandScene(context, error);
    if (!scene) return CommandResult::Failure(error);
    const auto objects = FindObjects(*scene, arguments.Strings("objects"), error);
    if (!error.empty()) return CommandResult::Failure(error);
    if (!context.state.GetProperties()) return CommandResult::Failure("The Properties panel is not available.");
    for (auto* object : objects)
    {
        std::string message;
        if (!PropertiesView::AssignAssetToObject(*object, file.path, message))
            return CommandResult::Failure(ObjectPath(*object) + ": " + message);
        context.state.GetProperties()->NotifyEdited(*object);
    }
    return FinishEdit(context, "Assigned " + file.path + " to " + ListNames(objects) + ".", ObjectPaths(objects));
}
}

void RegisterMaterialCommands()
{
    const CommandArgument material{ "material", ArgumentType::Path, "the .material file", true, true };

    Command command;
    command.name = "material.create";
    command.help = "Creates a material file.";
    command.arguments = { { "path", ArgumentType::Path, "its name, or a folder and a name", true, true },
        { "from", ArgumentType::String, "copy the Material of this object" },
        { "yes", ArgumentType::Boolean, "replace an existing file" } };
    command.examples = { "material create Assets/Materials/Wet.material", "material create Wet --from Floor" };
    command.changesData = true;
    RegisterEditorCommand(command, Create);

    command = {};
    command.name = "material.get";
    command.help = "Shows a material file's values.";
    command.arguments = { material, { "field", ArgumentType::String, "only this one", false, true },
        { "all", ArgumentType::Boolean, "also those with their default value" } };
    RegisterEditorCommand(command, Get);

    command = {};
    command.name = "material.set";
    command.help = "Changes values in a material file. Files have no undo; the answer shows what each was.";
    command.arguments = { material, { "values", ArgumentType::String, "a field and its value, or several pairs", true, true, true } };
    command.examples = { "material set Assets/Materials/Wet.material roughness 0.1 baseColor 0.2,0.2,0.25" };
    command.changesData = true;
    RegisterEditorCommand(command, Set);

    command = {};
    command.name = "material.shader";
    command.help = "Gives a material file another surface shader.";
    command.arguments = { material, { "shader", ArgumentType::String, "an .hlsl file, or default for the built-in one", true, true } };
    command.changesData = true;
    RegisterEditorCommand(command, SetShader);

    command = {};
    command.name = "material.assign";
    command.help = "Puts a material file on objects, as dropping it on them does.";
    command.arguments = { material, { "objects", ArgumentType::String, "the objects", true, true, true } };
    command.examples = { "material assign Assets/Materials/Wet.material Floor Wall" };
    command.changesData = true;
    RegisterEditorCommand(command, Assign);
}
}
