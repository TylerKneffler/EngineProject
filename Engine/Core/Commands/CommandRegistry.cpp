#include "Core/Commands/CommandRegistry.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>
#include <sstream>
#include <stdexcept>

namespace Engine::Commands
{
namespace
{
std::string Lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(),
        [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
    return text;
}

bool ParseNumber(const std::string& text, double& value)
{
    try
    {
        size_t used = 0;
        value = std::stod(text, &used);
        return used == text.size() && std::isfinite(value);
    }
    catch (const std::exception&) { return false; }
}

bool ParseBoolean(const std::string& text, bool& value)
{
    const std::string lower = Lower(text);
    if (lower == "true" || lower == "1" || lower == "on" || lower == "yes") { value = true; return true; }
    if (lower == "false" || lower == "0" || lower == "off" || lower == "no") { value = false; return true; }
    return false;
}

const CommandArgument* FindArgument(const Command& command, const std::string& name)
{
    const std::string wanted = NormalizeCommandName(name);
    for (const auto& argument : command.arguments)
        if (NormalizeCommandName(argument.name) == wanted) return &argument;
    return nullptr;
}

// One value to the argument's type; a reason when it does not fit.
bool Convert(const CommandArgument& argument, const std::string& text, JsonValue& value, std::string& error)
{
    double number = 0.;
    bool boolean = false;
    switch (argument.type)
    {
    case ArgumentType::Integer:
        if (!ParseNumber(text, number) || number != std::floor(number) || std::abs(number) > 2147483647.)
        { error = "'" + argument.name + "' needs a whole number, not '" + text + "'."; return false; }
        value = JsonValue(number);
        break;
    case ArgumentType::Number:
        if (!ParseNumber(text, number))
        { error = "'" + argument.name + "' needs a number, not '" + text + "'."; return false; }
        value = JsonValue(number);
        break;
    case ArgumentType::Boolean:
        if (!ParseBoolean(text, boolean))
        { error = "'" + argument.name + "' needs true or false, not '" + text + "'."; return false; }
        value = JsonValue(boolean);
        break;
    case ArgumentType::Json:
        try { value = Engine::Serialization::JsonParse(text); }
        catch (const std::exception&) { value = JsonValue(text); }
        break;
    default:
        value = JsonValue(text);
    }
    if (argument.choices.empty()) return true;
    for (const auto& choice : argument.choices)
        if (Lower(choice) == Lower(text)) { value = JsonValue(choice); return true; }
    error = "'" + argument.name + "' must be one of:";
    for (const auto& choice : argument.choices) error += " " + choice;
    error += " (not '" + text + "').";
    return false;
}

std::string MissingArguments(const Command& command, const JsonValue& values)
{
    std::string missing;
    for (const auto& argument : command.arguments)
        if (argument.required && !values.Has(argument.name))
            missing += (missing.empty() ? "" : ", ") + argument.name;
    return missing;
}

std::string Spoken(std::string name)
{
    std::replace(name.begin(), name.end(), '.', ' ');
    return name;
}

std::string Usage(const Command& command)
{
    std::string usage = Spoken(command.name);
    for (const auto& argument : command.arguments)
    {
        std::string part;
        if (argument.positional) part = "<" + argument.name + ">" + (argument.variadic ? "..." : "");
        else if (argument.type == ArgumentType::Boolean) part = "--" + argument.name;
        else part = "--" + argument.name + " <" + ArgumentTypeName(argument.type) + ">";
        usage += argument.required ? " " + part : " [" + part + "]";
    }
    if (command.needsConfirmation) usage += " --yes";
    return usage;
}

size_t EditDistance(const std::string& a, const std::string& b)
{
    std::vector<size_t> row(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) row[j] = j;
    for (size_t i = 1; i <= a.size(); ++i)
    {
        size_t diagonal = row[0];
        row[0] = i;
        for (size_t j = 1; j <= b.size(); ++j)
        {
            const size_t above = row[j];
            row[j] = std::min({ row[j] + 1, row[j - 1] + 1, diagonal + (a[i - 1] == b[j - 1] ? 0 : 1) });
            diagonal = above;
        }
    }
    return row[b.size()];
}

std::vector<std::string> SplitPath(const std::string& path)
{
    std::vector<std::string> parts;
    std::stringstream stream(path);
    for (std::string part; std::getline(stream, part, '.');) parts.push_back(part);
    return parts;
}

bool ParseIndex(const std::string& text, size_t size, size_t& index)
{
    if (text.empty() || text.size() > 9 || !std::all_of(text.begin(), text.end(),
        [](unsigned char character) { return std::isdigit(character) != 0; })) return false;
    index = static_cast<size_t>(std::stoul(text));
    return index < size;
}

// The stored key for a typed one; empty when absent.
std::string ResolveKey(const JsonValue& object, const std::string& key)
{
    if (object.Has(key)) return key;
    for (size_t index = 0; index < object.ObjectSize(); ++index)
        if (Lower(object.ObjectKey(index)) == Lower(key)) return object.ObjectKey(index);
    return {};
}

// Copies each level and puts it back, so a copied tree never shares the change.
bool SetAt(JsonValue& node, const std::vector<std::string>& parts, size_t depth, const JsonValue& value)
{
    if (depth == parts.size()) { node = value; return true; }
    const JsonValue& current = node;
    size_t index = 0;
    if (node.IsArray() && ParseIndex(parts[depth], node.ArraySize(), index))
    {
        JsonValue child = current.ArrayAt(index);
        if (!SetAt(child, parts, depth + 1, value)) return false;
        node.ArrayAt(index) = std::move(child);
        return true;
    }
    if (!node.IsObject()) return false;
    const std::string key = ResolveKey(node, parts[depth]);
    if (key.empty()) return false;
    JsonValue child = current[key];
    if (!SetAt(child, parts, depth + 1, value)) return false;
    node.Set(key, std::move(child));
    return true;
}
}

const char* ArgumentTypeName(ArgumentType type)
{
    switch (type)
    {
    case ArgumentType::Integer: return "integer";
    case ArgumentType::Number: return "number";
    case ArgumentType::Boolean: return "boolean";
    case ArgumentType::Path: return "path";
    case ArgumentType::Json: return "json";
    default: return "string";
    }
}

std::string NormalizeCommandName(std::string name)
{
    name = Lower(std::move(name));
    std::replace(name.begin(), name.end(), '-', '_');
    return name;
}

std::vector<std::string> SplitCommandLine(const std::string& line)
{
    std::vector<std::string> words;
    std::string word;
    bool quoted = false, started = false;
    for (size_t index = 0; index < line.size(); ++index)
    {
        const char character = line[index];
        if (character == '\\' && index + 1 < line.size() && line[index + 1] == '"')
        { word += '"'; started = true; ++index; }
        else if (character == '"') { quoted = !quoted; started = true; }
        else if (!quoted && std::isspace(static_cast<unsigned char>(character)))
        {
            if (started) words.push_back(std::exchange(word, {}));
            started = false;
        }
        else { word += character; started = true; }
    }
    if (started) words.push_back(word);
    return words;
}

std::vector<CommandLine> SplitCommandScript(const std::string& text)
{
    std::vector<CommandLine> lines;
    int number = 0;
    // Editors and PowerShell may put a UTF-8 byte order mark in front.
    for (size_t begin = text.rfind("\xEF\xBB\xBF", 0) == 0 ? 3 : 0; begin < text.size();)
    {
        const size_t end = std::min(text.find('\n', begin), text.size());
        CommandLine line{ ++number, text.substr(begin, end - begin), {} };
        begin = end + 1;
        while (!line.text.empty() && std::isspace(static_cast<unsigned char>(line.text.back()))) line.text.pop_back();
        line.text.erase(0, std::min(line.text.find_first_not_of(" \t"), line.text.size()));
        if (line.text.empty() || line.text.front() == '#') continue;
        line.words = SplitCommandLine(line.text);
        if (line.words.size() > 1 && line.words.front() == "engine") line.words.erase(line.words.begin());
        lines.push_back(std::move(line));
    }
    return lines;
}

// ---- CommandArguments ------------------------------------------------------
std::string CommandArguments::String(const std::string& name, const std::string& fallback) const
{
    return m_values.Has(name) && m_values[name].IsString() ? m_values[name].AsString() : fallback;
}
int CommandArguments::Integer(const std::string& name, int fallback) const
{
    return m_values.Has(name) && m_values[name].IsNumber() ? m_values[name].AsInt() : fallback;
}
double CommandArguments::Number(const std::string& name, double fallback) const
{
    return m_values.Has(name) && m_values[name].IsNumber() ? m_values[name].AsDouble() : fallback;
}
bool CommandArguments::Flag(const std::string& name) const
{
    return m_values.Has(name) && m_values[name].IsBool() && m_values[name].AsBool();
}
std::vector<std::string> CommandArguments::Strings(const std::string& name) const
{
    std::vector<std::string> result;
    const JsonValue& value = m_values[name];
    if (value.IsString()) result.push_back(value.AsString());
    for (size_t index = 0; index < value.ArraySize(); ++index)
        if (value.ArrayAt(index).IsString()) result.push_back(value.ArrayAt(index).AsString());
    return result;
}

// ---- CommandResult ---------------------------------------------------------
CommandResult CommandResult::Success(std::string text, JsonValue data)
{
    CommandResult result;
    result.text = std::move(text);
    result.data = std::move(data);
    return result;
}
CommandResult CommandResult::Failure(std::string error, int exitCode)
{
    CommandResult result;
    result.exitCode = exitCode;
    result.error = std::move(error);
    return result;
}

// ---- CommandRegistry -------------------------------------------------------
CommandRegistry& CommandRegistry::Get()
{
    static CommandRegistry instance;
    return instance;
}

void CommandRegistry::Register(Command command)
{
    command.name = NormalizeCommandName(command.name);
    if (command.name.empty() || command.name.find(' ') != std::string::npos)
        throw std::invalid_argument("Invalid command name '" + command.name + "'");
    if (!command.run) throw std::invalid_argument("Command '" + command.name + "' has no handler");
    bool variadic = false, optional = false;
    std::set<std::string> names;
    for (const auto& argument : command.arguments)
    {
        if (argument.name.empty() || !names.insert(NormalizeCommandName(argument.name)).second)
            throw std::invalid_argument("Command '" + command.name + "' repeats argument '" + argument.name + "'");
        if (!argument.positional) continue;
        if (variadic)
            throw std::invalid_argument("Command '" + command.name + "' has a positional argument after a variadic one");
        if (optional && argument.required)
            throw std::invalid_argument("Command '" + command.name + "' has a required positional argument after an optional one");
        variadic = argument.variadic;
        optional = !argument.required;
    }
    for (auto alias = m_aliases.begin(); alias != m_aliases.end();)
        alias = alias->second == command.name ? m_aliases.erase(alias) : std::next(alias);
    for (auto& alias : command.aliases)
    {
        alias = NormalizeCommandName(alias);
        m_aliases[alias] = command.name;
    }
    const std::string name = command.name;
    m_commands[name] = std::move(command);
}

const Command* CommandRegistry::Find(const std::string& name) const
{
    const std::string wanted = NormalizeCommandName(name);
    if (const auto found = m_commands.find(wanted); found != m_commands.end()) return &found->second;
    if (const auto alias = m_aliases.find(wanted); alias != m_aliases.end())
        if (const auto found = m_commands.find(alias->second); found != m_commands.end()) return &found->second;
    return nullptr;
}

std::vector<const Command*> CommandRegistry::Matching(const std::string& topic) const
{
    std::vector<const Command*> result;
    const std::string wanted = NormalizeCommandName(topic);
    // A group wins over an alias of the same name ("play" lists every play command).
    for (const auto& [name, command] : m_commands)
        if (wanted.empty() || name == wanted || name.rfind(wanted + ".", 0) == 0) result.push_back(&command);
    if (result.empty())
        if (const Command* command = Find(wanted)) result.push_back(command);
    return result;
}

bool CommandRegistry::HasTopic(const std::string& topic) const { return !Matching(topic).empty(); }

std::string CommandRegistry::Suggestion(const std::string& name) const
{
    const std::string wanted = NormalizeCommandName(name);
    std::string best;
    size_t bestDistance = std::max<size_t>(2, wanted.size() / 3) + 1;
    const auto consider = [&](const std::string& candidate)
    {
        const size_t distance = EditDistance(wanted, candidate);
        if (distance < bestDistance) { bestDistance = distance; best = candidate; }
    };
    for (const auto& [candidate, command] : m_commands) consider(candidate);
    for (const auto& [candidate, target] : m_aliases) consider(candidate);
    return Spoken(best);
}

CommandRegistry::Invocation CommandRegistry::Parse(const std::vector<std::string>& words) const
{
    Invocation invocation;
    std::string joined;
    size_t used = 0;
    for (size_t index = 0; index < words.size() && index < 4 && words[index].rfind("-", 0) != 0; ++index)
    {
        joined += (joined.empty() ? "" : ".") + words[index];
        if (const Command* command = Find(joined)) { invocation.command = command; used = index + 1; }
    }
    if (!invocation.command)
    {
        invocation.helpTopic = joined;
        if (joined.empty() || HasTopic(joined)) { invocation.help = true; return invocation; }
        const bool hasVerb = words.size() > 1 && words[1].rfind("-", 0) != 0;
        const std::string named = words.front() + (hasVerb ? "." + words[1] : "");
        const std::string suggestion = Suggestion(named);
        invocation.error = "Unknown command '" + Spoken(named) + "'.";
        if (!suggestion.empty()) invocation.error += " Did you mean '" + suggestion + "'?";
        invocation.error += HasTopic(words.front())
            ? " 'engine help " + words.front() + "' lists its commands."
            : " 'engine help' lists all commands.";
        return invocation;
    }

    const Command& command = *invocation.command;
    std::vector<const CommandArgument*> positionals;
    for (const auto& argument : command.arguments)
        if (argument.positional) positionals.push_back(&argument);
    size_t nextPositional = 0;
    bool optionsEnded = false;
    const auto fail = [&](const std::string& error)
    {
        invocation.error = error + "\nUsage: engine " + Usage(command);
        return invocation;
    };
    const auto store = [&](const CommandArgument& argument, const std::string& text, std::string& error)
    {
        JsonValue value;
        if (!Convert(argument, text, value, error)) return false;
        if (argument.variadic)
        {
            JsonValue list = invocation.arguments.Has(argument.name)
                ? invocation.arguments[argument.name] : JsonValue::MakeArray();
            list.Push(std::move(value));
            invocation.arguments.Set(argument.name, std::move(list));
            return true;
        }
        if (invocation.arguments.Has(argument.name))
        { error = "'" + argument.name + "' is given twice."; return false; }
        invocation.arguments.Set(argument.name, std::move(value));
        return true;
    };

    for (size_t index = used; index < words.size(); ++index)
    {
        const std::string& word = words[index];
        std::string error;
        if (!optionsEnded && word == "--") { optionsEnded = true; continue; }
        if (!optionsEnded && (word == "--help" || word == "-h"))
        { invocation.help = true; invocation.helpTopic = command.name; return invocation; }
        if (!optionsEnded && word.rfind("--", 0) == 0)
        {
            const size_t equals = word.find('=');
            const std::string name = word.substr(2, equals == std::string::npos ? equals : equals - 2);
            if (NormalizeCommandName(name) == "yes")
            { invocation.arguments.Set("yes", JsonValue(true)); continue; }
            const CommandArgument* argument = FindArgument(command, name);
            const bool negated = !argument && name.rfind("no-", 0) == 0;
            if (negated) argument = FindArgument(command, name.substr(3));
            if (!argument || (negated && argument->type != ArgumentType::Boolean))
                return fail("'" + Spoken(command.name) + "' has no option '--" + name + "'.");
            std::string text;
            if (equals != std::string::npos) text = word.substr(equals + 1);
            else if (argument->type == ArgumentType::Boolean) text = negated ? "false" : "true";
            else if (index + 1 < words.size()) text = words[++index];
            else return fail("'--" + name + "' needs a value.");
            if (!store(*argument, text, error)) return fail(error);
            continue;
        }
        while (nextPositional < positionals.size() && !positionals[nextPositional]->variadic &&
            invocation.arguments.Has(positionals[nextPositional]->name)) ++nextPositional;
        if (nextPositional >= positionals.size()) return fail("Unexpected '" + word + "'.");
        if (!store(*positionals[nextPositional], word, error)) return fail(error);
    }
    const std::string missing = MissingArguments(command, invocation.arguments);
    if (!missing.empty()) return fail("Missing: " + missing + ".");
    return invocation;
}

CommandRegistry::Invocation CommandRegistry::Bind(const std::string& name, const JsonValue& values) const
{
    Invocation invocation;
    invocation.command = Find(name);
    if (!invocation.command)
    {
        const std::string suggestion = Suggestion(name);
        invocation.error = "Unknown command '" + name + "'." +
            (suggestion.empty() ? "" : " Did you mean '" + suggestion + "'?");
        return invocation;
    }
    for (size_t index = 0; index < values.ObjectSize(); ++index)
    {
        const std::string& key = values.ObjectKey(index);
        const JsonValue& value = values.ObjectValue(index);
        if (NormalizeCommandName(key) == "yes")
        { invocation.arguments.Set("yes", JsonValue(value.IsBool() && value.AsBool())); continue; }
        const CommandArgument* argument = FindArgument(*invocation.command, key);
        if (!argument)
        {
            invocation.error = "'" + invocation.command->name + "' has no argument '" + key + "'.";
            return invocation;
        }
        const auto convert = [&](const JsonValue& item, JsonValue& converted)
        {
            if (argument->type == ArgumentType::Json) { converted = item; return true; }
            return Convert(*argument, item.IsString() ? item.AsString()
                : Engine::Serialization::JsonWriteCompact(item), converted, invocation.error);
        };
        JsonValue converted;
        if (argument->variadic)
        {
            converted = JsonValue::MakeArray();
            const size_t count = value.IsArray() ? value.ArraySize() : 1;
            for (size_t item = 0; item < count; ++item)
            {
                JsonValue element;
                if (!convert(value.IsArray() ? value.ArrayAt(item) : value, element)) return invocation;
                converted.Push(std::move(element));
            }
        }
        else if (!convert(value, converted)) return invocation;
        invocation.arguments.Set(argument->name, std::move(converted));
    }
    const std::string missing = MissingArguments(*invocation.command, invocation.arguments);
    if (!missing.empty()) invocation.error = "Missing: " + missing + ".";
    return invocation;
}

CommandOutcome CommandRegistry::Run(const Invocation& invocation, CommandContext& context,
    const std::string& callerDirectory) const
{
    if (!invocation.error.empty()) return CommandResult::Failure(invocation.error, UsageError);
    if (invocation.help || !invocation.command)
        return CommandResult::Success(HelpText(invocation.helpTopic), HelpJson(invocation.helpTopic));
    const Command& command = *invocation.command;
    CommandArguments arguments(invocation.arguments);
    arguments.callerDirectory = callerDirectory;
    if (command.needsConfirmation && !arguments.Flag("yes"))
        return CommandResult::Failure("'" + Spoken(command.name) +
            "' overwrites or deletes data. Add --yes to run it.", UsageError);
    try
    {
        CommandOutcome outcome = command.run(context, arguments);
        if (!outcome.poll) return outcome;
        return CommandOutcome::Poll([poll = std::move(outcome.poll)]() -> std::optional<CommandResult>
        {
            try { return poll(); }
            catch (const std::exception& error) { return CommandResult::Failure(error.what()); }
        });
    }
    catch (const std::exception& error) { return CommandResult::Failure(error.what()); }
}

std::string CommandRegistry::HelpText(const std::string& topic) const
{
    const auto commands = Matching(topic);
    if (commands.empty()) return "No command or group '" + topic + "'.";
    std::string text;
    // "log" is a command and has others below it: its own help, then theirs.
    const bool leads = !topic.empty() && commands.front()->name == NormalizeCommandName(topic);
    if (commands.size() == 1 || leads)
    {
        const Command& command = *commands.front();
        text = command.help + "\n\nUsage: engine " + Usage(command) + "\n";
        size_t width = 0;
        for (const auto& argument : command.arguments) width = std::max(width, argument.name.size() + 2);
        if (!command.arguments.empty()) text += "\n";
        for (const auto& argument : command.arguments)
        {
            std::string label = argument.positional ? "<" + argument.name + ">" : "--" + argument.name;
            label.resize(width, ' ');
            text += "  " + label + "  " + argument.help;
            for (size_t index = 0; index < argument.choices.size(); ++index)
                text += (index ? " | " : " (") + argument.choices[index];
            text += argument.choices.empty() ? "\n" : ")\n";
        }
        for (size_t index = 0; index < command.aliases.size(); ++index)
            text += (index ? ", " : "\nAlso: ") + Spoken(command.aliases[index]);
        if (!command.aliases.empty()) text += "\n";
        for (size_t index = 0; index < command.examples.size(); ++index)
            text += std::string(index ? "" : "\nExamples:\n") + "  engine " + command.examples[index] + "\n";
        if (commands.size() == 1) return text;
        text += "\nSee also:\n";
        for (size_t index = 1; index < commands.size(); ++index)
            text += "  engine " + Spoken(commands[index]->name) + "  " + commands[index]->help + "\n";
        return text;
    }
    size_t width = 0;
    for (const Command* command : commands) width = std::max(width, command->name.size());
    std::string group;
    for (const Command* command : commands)
    {
        const std::string commandGroup = command->name.substr(0, command->name.find('.'));
        if (commandGroup != group && !text.empty()) text += "\n";
        group = commandGroup;
        std::string spoken = Spoken(command->name);
        spoken.resize(width, ' ');
        text += "  " + spoken + "  " + command->help + "\n";
    }
    return text + "\n'engine help <command>' shows its arguments and examples.\n";
}

JsonValue CommandRegistry::HelpJson(const std::string& topic) const
{
    const auto strings = [](const std::vector<std::string>& values)
    {
        JsonValue list = JsonValue::MakeArray();
        for (const auto& value : values) list.Push(JsonValue(value));
        return list;
    };
    JsonValue list = JsonValue::MakeArray();
    for (const Command* command : Matching(topic))
    {
        JsonValue arguments = JsonValue::MakeArray();
        for (const auto& argument : command->arguments)
        {
            JsonValue entry = JsonValue::MakeObject();
            entry.Set("name", JsonValue(argument.name));
            entry.Set("type", JsonValue(ArgumentTypeName(argument.type)));
            entry.Set("help", JsonValue(argument.help));
            entry.Set("required", JsonValue(argument.required));
            entry.Set("positional", JsonValue(argument.positional));
            entry.Set("variadic", JsonValue(argument.variadic));
            if (!argument.choices.empty()) entry.Set("choices", strings(argument.choices));
            arguments.Push(std::move(entry));
        }
        JsonValue entry = JsonValue::MakeObject();
        entry.Set("name", JsonValue(command->name));
        entry.Set("usage", JsonValue(Usage(*command)));
        entry.Set("help", JsonValue(command->help));
        entry.Set("arguments", std::move(arguments));
        entry.Set("aliases", strings(command->aliases));
        entry.Set("examples", strings(command->examples));
        entry.Set("changesData", JsonValue(command->changesData));
        entry.Set("needsWindow", JsonValue(command->needsWindow));
        entry.Set("standalone", JsonValue(command->standalone));
        entry.Set("needsConfirmation", JsonValue(command->needsConfirmation));
        list.Push(std::move(entry));
    }
    JsonValue result = JsonValue::MakeObject();
    result.Set("commands", std::move(list));
    return result;
}

// ---- JSON paths ------------------------------------------------------------
const JsonValue* FindJsonPath(const JsonValue& root, const std::string& path)
{
    const JsonValue* value = &root;
    for (const auto& part : SplitPath(path))
    {
        size_t index = 0;
        if (value->IsArray() && ParseIndex(part, value->ArraySize(), index)) value = &value->ArrayAt(index);
        else if (value->IsObject())
        {
            const std::string key = ResolveKey(*value, part);
            if (key.empty()) return nullptr;
            value = &(*value)[key];
        }
        else return nullptr;
    }
    return value;
}

bool SetJsonPath(JsonValue& root, const std::string& path, const JsonValue& value)
{
    const auto parts = SplitPath(path);
    return !parts.empty() && SetAt(root, parts, 0, value);
}

bool ConvertToTypeOf(const JsonValue& current, const std::string& text, JsonValue& converted, std::string& error)
{
    double number = 0.;
    bool boolean = false;
    switch (current.GetType())
    {
    case JsonValue::Type::Bool:
        if (!ParseBoolean(text, boolean)) { error = "needs true or false, not '" + text + "'"; return false; }
        converted = JsonValue(boolean);
        return true;
    case JsonValue::Type::Number:
        if (!ParseNumber(text, number)) { error = "needs a number, not '" + text + "'"; return false; }
        converted = JsonValue(number);
        return true;
    case JsonValue::Type::String:
        converted = JsonValue(text);
        return true;
    case JsonValue::Type::Array:
        // "[1, 0, 0]" or "1,0,0"
        try { converted = Engine::Serialization::JsonParse(text.empty() || text.front() != '[' ? "[" + text + "]" : text); }
        catch (const std::exception&) { error = "needs a list such as [1, 0.5, 0], not '" + text + "'"; return false; }
        if (converted.ArraySize() != current.ArraySize())
        { error = "needs " + std::to_string(current.ArraySize()) + " values"; return false; }
        for (size_t index = 0; index < current.ArraySize(); ++index)
            if (static_cast<const JsonValue&>(converted).ArrayAt(index).GetType() != current.ArrayAt(index).GetType())
            { error = "value " + std::to_string(index + 1) + " has the wrong type"; return false; }
        return true;
    case JsonValue::Type::Object:
        error = "is a group; set one of the values inside it";
        return false;
    default:
        try { converted = Engine::Serialization::JsonParse(text); }
        catch (const std::exception&) { converted = JsonValue(text); }
        return true;
    }
}

void FlattenJson(const JsonValue& root, const std::string& prefix,
    std::vector<std::pair<std::string, JsonValue>>& leaves)
{
    const auto join = [&](const std::string& key) { return prefix.empty() ? key : prefix + "." + key; };
    if (root.IsObject())
    {
        for (size_t index = 0; index < root.ObjectSize(); ++index)
            FlattenJson(root.ObjectValue(index), join(root.ObjectKey(index)), leaves);
        return;
    }
    bool nested = false;
    for (size_t index = 0; index < root.ArraySize(); ++index)
        nested |= root.ArrayAt(index).IsObject() || root.ArrayAt(index).IsArray();
    if (!nested) { leaves.emplace_back(prefix, root); return; }
    for (size_t index = 0; index < root.ArraySize(); ++index)
        FlattenJson(root.ArrayAt(index), join(std::to_string(index)), leaves);
}
}
