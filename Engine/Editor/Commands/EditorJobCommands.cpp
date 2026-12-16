#include "pch.h"
#include "Editor/Commands/EditorCommandContext.h"

namespace Engine::Editor
{
using namespace Engine::Commands;

namespace
{
// The job a command names; without a number the running one, else the newest.
int NamedJob(const ProjectCommandContext& context, const CommandArguments& arguments)
{
    if (arguments.Has("id")) return arguments.Integer("id");
    const Job* running = context.jobs.Running();
    return running ? running->id : context.jobs.LastId();
}

CommandOutcome List(ProjectCommandContext& context, const CommandArguments& arguments)
{
    JsonValue list = JsonValue::MakeArray();
    std::string text;
    for (const auto& job : context.jobs.All())
    {
        if (arguments.Flag("running") && job->state != JobState::Running) continue;
        list.Push(JobJson(*job));
        text += DescribeJob(*job) + "\n";
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("jobs", std::move(list));
    return CommandResult::Success(text.empty() ? "No jobs." : text, std::move(data));
}

CommandOutcome Status(ProjectCommandContext& context, const CommandArguments& arguments)
{
    const int id = NamedJob(context, arguments);
    const Job* job = context.jobs.Find(id);
    if (!job) return CommandResult::Failure(id ? "No job " + std::to_string(id) + ". 'engine job list' shows them." : "No jobs yet.");
    std::string text = DescribeJob(*job);
    if (job->state == JobState::Succeeded && !job->result.text.empty()) text += "\n" + job->result.text;
    return CommandResult::Success(text, JobJson(*job));
}

CommandOutcome Cancel(ProjectCommandContext& context, const CommandArguments& arguments)
{
    if (!arguments.Has("id") && !context.jobs.Running()) return CommandResult::Failure("No job is running.");
    const int id = NamedJob(context, arguments);
    std::string error;
    if (!context.jobs.Cancel(id, error)) return CommandResult::Failure(error);
    return CommandOutcome::Poll([&context, id]() -> std::optional<CommandResult>
    {
        const Job* job = context.jobs.Find(id);
        if (job && job->state == JobState::Running) return std::nullopt;
        if (job && job->state == JobState::Succeeded)
            return CommandResult::Success("Job " + std::to_string(id) + " finished before it could be stopped.", JobJson(*job));
        return CommandResult::Success("Stopped job " + std::to_string(id) + ".");
    });
}
}

void RegisterJobCommands()
{
    const CommandArgument id{ "id", ArgumentType::Integer, "its number (default: the running one, else the last)", false, true };
    Command command;
    command.name = "job.list";
    command.help = "Long work, running and finished: bakes, imports, exports, generators.";
    command.arguments = { { "running", ArgumentType::Boolean, "only what still runs" } };
    command.aliases = { "jobs" };
    RegisterProjectCommand(command, List);

    command = {};
    command.name = "job.status";
    command.help = "How far one job is, or how it ended.";
    command.arguments = { id };
    RegisterProjectCommand(command, Status);

    command = {};
    command.name = "job.wait";
    command.help = "Waits for a job; succeeds or fails as it does.";
    command.arguments = { id };
    command.examples = { "landscape regenerate --yes --no-wait", "job wait 3 --timeout 600" };
    RegisterProjectCommand(command, [](ProjectCommandContext& context, const CommandArguments& arguments) -> CommandOutcome
    {
        const int job = NamedJob(context, arguments);
        return job ? context.jobs.Wait(job) : CommandOutcome(CommandResult::Failure("No jobs yet."));
    });

    command = {};
    command.name = "job.cancel";
    command.help = "Stops a job and waits until it has stopped.";
    command.arguments = { id };
    command.changesData = true;
    RegisterProjectCommand(command, Cancel);
}
}
