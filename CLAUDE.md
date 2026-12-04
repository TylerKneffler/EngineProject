@AGENTS.md

## Claude Code

- Shells: Git Bash and Windows PowerShell 5.1 are both available. Inside Python heredocs use `C:/...` paths,
  not `/c/...`.
- Path-scoped guides in `.claude/rules/` load when you touch matching files; for a task that starts before
  any file is touched (e.g. researching a model to build), read the guide from the list above first.
- Keep auto memory for things the repo does not record (user preferences, decisions, dated incidents).
  Project rules belong in `AGENTS.md`, so other agents get them too; propose an edit there instead.
- Long-running captures and builds: run them in the background and keep working, rather than sleeping.
