#include "Core/Commands/CommandPipe.h"
#include "Core/Commands/CommandRegistry.h"
#include "Editor/Commands/CommandPointer.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Commands/ImageCompare.h"
#include "Editor/Commands/SceneChanges.h"
#include "Editor/Core/AssetReferences.h"
#include "Tools/EditorBuild.h"

#include <Windows.h>
#include <cstdio>

using namespace Engine::Commands;
using Engine::Serialization::JsonParse;

static int failures = 0;
#define CHECK(condition) \
    do { if (!(condition)) { ++failures; std::printf("FAILED %s:%d  %s\n", __FILE__, __LINE__, #condition); } } while (false)

static CommandRegistry MakeRegistry()
{
    CommandRegistry registry;
    Command open;
    open.name = "scene.open";
    open.help = "Opens a scene.";
    open.aliases = { "open" };
    open.arguments = {
        { "path", ArgumentType::Path, "the file", true, true },
        { "save", ArgumentType::Boolean, "save first" },
        { "template", ArgumentType::String, "kind", false, false, false, { "3d", "2d" } } };
    open.run = [](CommandContext&, const CommandArguments& arguments) -> CommandOutcome
    { return CommandResult::Success(arguments.String("path") + (arguments.Flag("save") ? " saved" : "")); };
    registry.Register(open);

    Command keys;
    keys.name = "play.input";
    keys.help = "Holds keys.";
    keys.arguments = {
        { "keys", ArgumentType::String, "keys", false, true, true },
        { "frames", ArgumentType::Integer, "count" } };
    keys.run = [](CommandContext&, const CommandArguments& arguments) -> CommandOutcome
    { return CommandResult::Success(std::to_string(arguments.Strings("keys").size()) + "/" + std::to_string(arguments.Integer("frames", 1))); };
    registry.Register(keys);

    Command reset;
    reset.name = "scene.delete_all";
    reset.help = "Deletes.";
    reset.needsConfirmation = true;
    reset.run = [](CommandContext&, const CommandArguments&) -> CommandOutcome { throw std::runtime_error("broken"); };
    registry.Register(reset);
    return registry;
}

static CommandResult RunLine(const CommandRegistry& registry, const std::string& line)
{
    CommandContext context;
    const auto invocation = registry.Parse(SplitCommandLine(line));
    const auto outcome = registry.Run(invocation, context);
    return outcome.result ? *outcome.result : CommandResult::Failure("no result");
}

static void TestParsing()
{
    const CommandRegistry registry = MakeRegistry();
    CHECK(RunLine(registry, "scene open a.scene").text == "a.scene");
    CHECK(RunLine(registry, "scene.open \"my level.scene\" --save").text == "my level.scene saved");
    CHECK(RunLine(registry, "open --path=a.scene --no-save").text == "a.scene");
    CHECK(RunLine(registry, "play input W Shift --frames 12").text == "2/12");
    CHECK(RunLine(registry, "scene open").exitCode == UsageError);                         // missing path
    CHECK(RunLine(registry, "scene open a b").exitCode == UsageError);                     // one too many
    CHECK(RunLine(registry, "scene open a --speed 3").exitCode == UsageError);             // unknown option
    CHECK(RunLine(registry, "scene open a --template 4d").exitCode == UsageError);         // not a choice
    CHECK(RunLine(registry, "play input W --frames many").exitCode == UsageError);         // not a number
    const auto typo = RunLine(registry, "scene opne a");
    CHECK(typo.exitCode == UsageError && typo.error.find("scene open") != std::string::npos);
    CHECK(RunLine(registry, "scene").Ok() && RunLine(registry, "scene").text.find("scene delete_all") != std::string::npos);
    CHECK(RunLine(registry, "scene open --help").text.find("Usage: engine scene open <path>") != std::string::npos);
    // Confirmation, '-' for '_', and an exception becoming a failure.
    CHECK(RunLine(registry, "scene delete-all").exitCode == UsageError);
    const auto broken = RunLine(registry, "scene delete-all --yes");
    CHECK(broken.exitCode == Failed && broken.error == "broken");
}

static void TestBinding()
{
    const CommandRegistry registry = MakeRegistry();
    JsonValue values = JsonValue::MakeObject();
    values.Set("frames", JsonValue(3));
    JsonValue keys = JsonValue::MakeArray();
    keys.Push(JsonValue("W"));
    values.Set("keys", std::move(keys));
    CommandContext context;
    const auto bound = registry.Run(registry.Bind("play.input", values), context);
    CHECK(bound.result && bound.result->text == "1/3");
    values.Set("unknown", JsonValue(1));
    CHECK(!registry.Bind("play.input", values).error.empty());
    CHECK(!registry.Bind("play.nothing", JsonValue::MakeObject()).error.empty());
    CHECK(registry.HelpJson("play")["commands"].ArraySize() == 1);

    bool refused = false;
    CommandRegistry other;
    Command wrong;
    wrong.name = "bad";
    wrong.run = [](CommandContext&, const CommandArguments&) -> CommandOutcome { return CommandResult::Success(); };
    wrong.arguments = { { "rest", ArgumentType::String, "", false, true, true }, { "after", ArgumentType::String, "", false, true } };
    try { other.Register(wrong); } catch (const std::invalid_argument&) { refused = true; }
    CHECK(refused);
}

static void TestJsonPaths()
{
    JsonValue root = Engine::Serialization::JsonParse(R"({"fog":{"density":0.5,"on":true},"color":[1,0,0],"name":"a"})");
    const JsonValue original = root;
    CHECK(FindJsonPath(root, "FOG.Density") && FindJsonPath(root, "fog.density")->AsDouble() == 0.5);
    CHECK(!FindJsonPath(root, "fog.nothing"));
    CHECK(SetJsonPath(root, "fog.density", JsonValue(2.)));
    CHECK(!SetJsonPath(root, "fog.nothing", JsonValue(2.)));
    CHECK(FindJsonPath(root, "fog.density")->AsDouble() == 2.);
    CHECK(FindJsonPath(original, "fog.density")->AsDouble() == 0.5);    // the copy is untouched
    JsonValue value;
    std::string error;
    CHECK(ConvertToTypeOf(*FindJsonPath(root, "color"), "0,0.5,1", value, error) && value.ArrayAt(1).AsDouble() == 0.5);
    CHECK(!ConvertToTypeOf(*FindJsonPath(root, "color"), "0,1", value, error));
    CHECK(!ConvertToTypeOf(*FindJsonPath(root, "fog.on"), "maybe", value, error));
    std::vector<std::pair<std::string, JsonValue>> leaves;
    FlattenJson(root, "scene", leaves);
    CHECK(leaves.size() == 4);
}

static void TestPipe()
{
    CommandPipeServer server;
    std::string error;
    CHECK(server.Start([](CommandConnection& connection)
    {
        JsonValue request;
        if (connection.Read(request, 5000) != CommandConnection::ReadResult::Message) return;
        JsonValue log = JsonValue::MakeObject();
        log.Set("type", JsonValue("log"));
        connection.Write(log);
        connection.Write(request);
    }, error));
    const auto pipes = FindCommandPipes();
    CHECK(std::find(pipes.begin(), pipes.end(), GetCurrentProcessId()) != pipes.end());
    const std::string large(300000, 'x');       // more than one pipe buffer
    for (int round = 0; round < 3; ++round)
    {
        CommandConnection client;
        CHECK(client.Connect(GetCurrentProcessId(), 2000, error));
        JsonValue request = JsonValue::MakeObject(), reply;
        request.Set("text", JsonValue(large));
        CHECK(client.Write(request));
        CHECK(client.Read(reply, 5000) == CommandConnection::ReadResult::Message);
        CHECK(reply["type"].AsString() == "log");
        CHECK(client.Read(reply, 5000) == CommandConnection::ReadResult::Message);
        CHECK(reply["text"].AsString() == large);
    }
    // A client that says nothing must not hold up Stop.
    CommandConnection silent;
    CHECK(silent.Connect(GetCurrentProcessId(), 2000, error));
    const ULONGLONG begin = GetTickCount64();
    server.Stop();
    CHECK(GetTickCount64() - begin < 2000);
    CHECK(!server.IsRunning());
    CommandConnection late;
    CHECK(!late.Connect(GetCurrentProcessId(), 100, error));
}

static std::vector<std::string> Changes(const char* before, const char* after)
{
    return Engine::Editor::DescribeSceneChanges(JsonParse(before), JsonParse(after));
}

static void TestSceneChanges()
{
    const char* scene = R"({"name":"a","objects":[{"name":"Lamp","components":[{"type":"Transform"},{"type":"Light","intensity":1}]},{"name":"Box"}]})";
    CHECK(Changes(scene, scene).empty());
    auto changes = Changes(scene, R"({"name":"a","objects":[{"name":"Lamp","components":[{"type":"Transform"},{"type":"Light","intensity":3}]},{"name":"Box"}]})");
    CHECK(changes.size() == 1 && changes[0] == "Lamp: Light.intensity 1 -> 3");
    changes = Changes(scene, R"({"name":"a","objects":[{"name":"Lamp","components":[{"type":"Transform"}]},{"name":"Box"},{"name":"Crate"}]})");
    CHECK(changes.size() == 2 && changes[0] == "Lamp: removed component Light" && changes[1] == "Added Crate");
    changes = Changes(scene, R"({"name":"a","objects":[{"name":"Box"},{"name":"Lamp","components":[{"type":"Transform"},{"type":"Light","intensity":1}]}]})");
    CHECK(changes.size() == 1 && changes[0] == "Reordered the objects of the scene");
    changes = Changes(scene, R"({"name":"a","objects":[{"name":"Lamp","components":[{"type":"Transform"},{"type":"Light","intensity":1}]},{"name":"Cube"}]})");
    CHECK(changes.size() == 1 && changes[0].find("name Box -> Cube") != std::string::npos);
    changes = Changes(R"({"objects":[{"name":"Box"}]})", R"({"objects":[{"prefab":"C:/A/Box.prefab"}]})");
    CHECK(changes.size() == 1 && changes[0] == "Box: became an instance of C:/A/Box.prefab");
    changes = Changes(R"({"objects":[{"prefab":"C:/A/Box.prefab"}]})",
        R"({"objects":[{"prefab":"C:/A/Box.prefab","prefabOverrides":[{"path":[{"key":"components"},{"index":1},{"key":"roughness"}],"value":0.5}]}]})");
    CHECK(changes.size() == 1 && changes[0] == "Box: override.components.1.roughness set to 0.5");
}

static void TestText()
{
    using namespace Engine::Editor;
    CHECK(NumberText(static_cast<double>(0.3f)) == "0.3");
    CHECK(NumberText(2.) == "2");
    CHECK(ValueText(JsonParse("[0.1,0.2,3]")) == "0.1,0.2,3");
    CHECK(Counted(1, "object") == "1 object");
    CHECK(Counted(3, "object") == "3 objects");
    CHECK(Similar({ "Sun Light", "Box" }, "light").find("Sun Light") != std::string::npos);
    CHECK(Similar({ "Box" }, "light").empty());
}

static void TestImageCompare()
{
    std::vector<uint8_t> first(4 * 4 * 4, 100), second = first, picture;
    CHECK(Engine::Editor::CompareImages(first, second, 4, 4).maximum == 0);
    for (int channel = 0; channel < 3; ++channel) second[(2 * 4 + 1) * 4 + channel] = 200;
    const auto difference = Engine::Editor::CompareImages(first, second, 4, 4, 8, &picture);
    CHECK(difference.maximum >= 99 && difference.maximum <= 100);
    CHECK(std::abs(difference.changed - 1. / 16.) < 1e-9);
    CHECK(difference.left == 1 && difference.right == 1 && difference.top == 2 && difference.bottom == 2);
    CHECK(picture.size() == first.size());
    second = first;
    second[2] = 140;        // blue alone
    CHECK(Engine::Editor::CompareImages(first, second, 4, 4).changed > 0.);
}

static void TestAssetPaths()
{
    namespace References = Engine::Editor::AssetReferences;
    const std::string text = R"({"a":"Assets/Wood.mat.old","b":"Assets/Wood.mat"})";
    CHECK(References::FindPath(text, "Assets/Wood.mat") == text.rfind("Assets/Wood.mat"));
    CHECK(References::FindPath(text, "Wood.mat2") == std::string::npos);
    CHECK(References::CanReference("a.scene") && !References::CanReference("a.png"));
}

static void TestPointer()
{
    using Pointer = Engine::Editor::CommandPointer;
    Pointer pointer;
    const auto start = Pointer::Clock::now();
    const auto after = [&](int milliseconds) { return start + std::chrono::milliseconds(milliseconds); };
    CHECK(!pointer.IsVisible(start));
    pointer.Click({ 10.f, 20.f }, start);
    CHECK(pointer.Opacity(after(900)) == 1.f && !pointer.IsDown());
    CHECK(pointer.Ring(after(100)) < 1.f && pointer.Ring(after(500)) == 1.f);
    CHECK(pointer.Trail().size() == 1);
    CHECK(pointer.Opacity(after(1250)) > 0.f && pointer.Opacity(after(1250)) < 1.f);
    CHECK(!pointer.IsVisible(after(1600)));
    pointer.Update({ 0.f, 0.f }, true, after(2000));
    pointer.Update({ 5.f, 0.f }, true, after(2100));
    pointer.Update({ 5.f, 0.f }, true, after(2200));       // held still
    pointer.Update({ 9.f, 0.f }, false, after(2300));
    pointer.Update({ 50.f, 0.f }, false, after(2400));     // moving on is no drag
    CHECK(pointer.Trail().size() == 3 && pointer.Trail().back().x == 9.f);
}

static void TestScript()
{
    const auto lines = SplitCommandScript("\xEF\xBB\xBF# look\r\nengine scene open \"my level.scene\"\r\n\r\n"
        "  object select #12  \r\nanimation key-set --keys [{\\\"time\\\":0}]");
    CHECK(lines.size() == 3);
    CHECK(lines[0].number == 2 && lines[0].words.size() == 3 && lines[0].words[2] == "my level.scene");
    CHECK(lines[1].number == 4 && lines[1].words.back() == "#12");
    CHECK(lines[2].words.back() == "[{\"time\":0}]");
    CHECK(SplitCommandScript("").empty() && SplitCommandScript("# only\n\n").empty());
}

static void TestBuildErrors()
{
    const auto errors = Engine::Tools::BuildErrors(
        "  Object.cpp\r\nC:\\a b\\x.cpp(3,5): error C2065: 'y': undeclared identifier [C:\\build\\Engine.vcxproj]\r\n"
        "C:\\a b\\x.cpp(3,5): error C2065: 'y': undeclared identifier [C:\\build\\Engine.vcxproj]\r\n"
        "LINK : fatal error LNK1104: cannot open file 'Editor.exe' [C:\\build\\Editor.vcxproj]\n"
        "  errors.cpp\nx.cpp(1): warning C4100: an error here\nCMake Error at CMakeLists.txt:3 (add):");
    CHECK(errors.size() == 3);
    CHECK(errors[0] == "C:\\a b\\x.cpp(3,5): error C2065: 'y': undeclared identifier");
    CHECK(errors[1] == "LINK : fatal error LNK1104: cannot open file 'Editor.exe'");
}

int main()
{
    TestParsing();
    TestBinding();
    TestJsonPaths();
    TestPipe();
    TestSceneChanges();
    TestText();
    TestImageCompare();
    TestAssetPaths();
    TestPointer();
    TestScript();
    TestBuildErrors();
    std::printf(failures ? "%d checks failed\n" : "All command tests passed\n", failures);
    return failures ? 1 : 0;
}
