#pragma once

#include "Core/Serialization/Json.h"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Typed commands: what the editor (and later a headless run) can do, by name.
// The `engine` terminal program sends them to a running editor
// (CommandPipe.h). Standard library and Json only, so the terminal program and
// tests compile these files without the Engine library.
namespace Engine::Commands
{
using Engine::Serialization::JsonValue;

// The terminal program's exit codes.
enum ExitCode
{
    Succeeded = 0,
    Failed = 1,         // the command ran and reported an error
    UsageError = 2,     // unknown command, missing or invalid argument
    NoEditor = 3,       // no running editor, or the connection was lost
    TimedOut = 4        // the editor stayed busy, or --timeout passed
};

enum class ArgumentType
{
    String, Integer, Number, Boolean,
    Path,       // resolved against the project, then the caller's folder
    Json        // JSON text; anything that does not parse stays a string
};
const char* ArgumentTypeName(ArgumentType type);

// Given in order ("scene open <path>") or by name ("--path <path>"). A Boolean
// is a flag: "--save", "--save=false" or "--no-save".
struct CommandArgument
{
    std::string name;
    ArgumentType type = ArgumentType::String;
    std::string help;
    bool required = false;
    bool positional = false;        // may be given without its name, in declaration order
    bool variadic = false;          // takes all remaining values (an array); last positional only
    std::vector<std::string> choices;
};

class CommandArguments
{
public:
    explicit CommandArguments(JsonValue values = JsonValue::MakeObject()) : m_values(std::move(values)) {}
    bool Has(const std::string& name) const { return m_values.Has(name); }
    std::string String(const std::string& name, const std::string& fallback = {}) const;
    int Integer(const std::string& name, int fallback = 0) const;
    double Number(const std::string& name, double fallback = 0.) const;
    bool Flag(const std::string& name) const;
    std::vector<std::string> Strings(const std::string& name) const;
    const JsonValue& Values() const { return m_values; }
    // The caller's current folder; relative paths outside the project start there.
    std::string callerDirectory;

private:
    JsonValue m_values;
};

struct CommandResult
{
    int exitCode = Succeeded;
    std::string text;       // for people; empty prints the data
    std::string error;
    JsonValue data = JsonValue::MakeObject();

    bool Ok() const { return exitCode == Succeeded; }
    static CommandResult Success(std::string text = {}, JsonValue data = JsonValue::MakeObject());
    static CommandResult Failure(std::string error, int exitCode = Failed);
};

// A handler either returns its result or, for work that takes several frames, a
// function its host calls every frame until it returns one.
struct CommandOutcome
{
    using Poll = std::function<std::optional<CommandResult>()>;
    std::optional<CommandResult> result;
    Poll poll;

    CommandOutcome(CommandResult value) : result(std::move(value)) {}
    CommandOutcome(Poll function) : poll(std::move(function)) {}
};

// What a command acts on. Each host derives its own (the editor:
// Editor/Commands/EditorCommandContext.h).
struct CommandContext
{
    virtual ~CommandContext() = default;
};

struct Command
{
    std::string name;                       // "group.verb": typed "group verb" or "group.verb"
    std::string help;                       // one line
    std::vector<CommandArgument> arguments;
    std::function<CommandOutcome(CommandContext&, const CommandArguments&)> run;
    std::vector<std::string> aliases;
    std::vector<std::string> examples;      // without the leading "engine"
    bool changesData = false;               // logged in the host's Console
    bool needsWindow = false;               // works on the editor's panels or the running game
    bool standalone = false;                // needs only the project: a headless run starts no editor
    bool needsConfirmation = false;         // refused without --yes
};

class CommandRegistry
{
public:
    static CommandRegistry& Get();

    // Replaces a command of the same name, so a project can extend one.
    // Throws std::invalid_argument when the definition is inconsistent.
    void Register(Command command);
    const std::map<std::string, Command>& All() const { return m_commands; }
    // By name or alias; '-' and '_' are the same.
    const Command* Find(const std::string& name) const;

    struct Invocation
    {
        const Command* command = nullptr;
        JsonValue arguments = JsonValue::MakeObject();
        bool help = false;          // "--help" was given, or only a group was named
        std::string helpTopic;
        std::string error;          // not empty: a usage error
    };
    // Terminal words: the longest command name they start with, then arguments.
    Invocation Parse(const std::vector<std::string>& words) const;
    // Named JSON values, as a program sends them: checked like typed ones.
    Invocation Bind(const std::string& command, const JsonValue& values) const;

    // Runs on the caller's thread. Exceptions become a failed result.
    CommandOutcome Run(const Invocation& invocation, CommandContext& context,
        const std::string& callerDirectory = {}) const;

    // Help for everything (no topic), a group ("scene") or one command.
    std::string HelpText(const std::string& topic = {}) const;
    JsonValue HelpJson(const std::string& topic = {}) const;
    bool HasTopic(const std::string& topic) const;

private:
    std::vector<const Command*> Matching(const std::string& topic) const;
    std::string Suggestion(const std::string& name) const;

    std::map<std::string, Command> m_commands;
    std::map<std::string, std::string> m_aliases;
};

std::string NormalizeCommandName(std::string name);
// Splits a typed line into words: spaces separate, double quotes group.
std::vector<std::string> SplitCommandLine(const std::string& line);

// A file of commands: one a line, as typed, with or without the leading
// "engine". Empty lines and lines that start with '#' are skipped.
struct CommandLine
{
    int number = 0;             // in the file, from 1
    std::string text;
    std::vector<std::string> words;
};
std::vector<CommandLine> SplitCommandScript(const std::string& text);

// Values inside nested JSON by a dotted path ("atmosphereFog.density",
// "gridColor.0"). Keys are matched without case.
const JsonValue* FindJsonPath(const JsonValue& root, const std::string& path);
// False when the path does not exist: settings are changed, never invented.
bool SetJsonPath(JsonValue& root, const std::string& path, const JsonValue& value);
// Text to the type of the value it replaces ("true", "0.5", "[1, 0, 0]").
// False with a reason when it does not fit.
bool ConvertToTypeOf(const JsonValue& current, const std::string& text, JsonValue& converted,
    std::string& error);
// Every leaf as "path" -> value; an array of plain values (a colour) is one leaf.
void FlattenJson(const JsonValue& root, const std::string& prefix,
    std::vector<std::pair<std::string, JsonValue>>& leaves);
}
