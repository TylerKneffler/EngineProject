---
name: todo-next
description: Pick the next item from .md/todo.md (or the one named), implement it, verify it, and take it off the list.
disable-model-invocation: true
---

# Work the next todo item

Item: `$ARGUMENTS` (if empty, choose one as below).

1. **Choose.** Read `.md/todo.md` (open work only). Without an argument, take the first unchecked item in
   the nearest "next, in order" list that can be implemented and checked here. Skip performance,
   profiling and benchmark items, and items waiting on the user (a go-ahead, a choice). Say which item you chose and why in one or two lines before starting; if the item
   is too large for one session, propose the first slice instead.
2. **Context.** Read the notes file the item points to, and search the git log for related earlier work
   (`git log -S<name>`, `git log --grep`).
3. **Implement** following AGENTS.md: editor-first (every result is saved scene data, every tunable a
   property shown in the inspector), terrain authored not generated, features in their own folders.
4. **Verify**: build the touched targets, run matching tests in `.local/tests`, use the `capture` skill for
   visual changes, and for editor features check the property appears, applies, and survives undo and save.
5. **Record**:
   - Remove the item from `todo.md` (leave follow-ups you found as new unchecked items in the same section).
   - Update the notes file or README if the work changed how something works.
   - Keep what was measured or checked, and known limits, for the report and the commit message.
6. **Report** what changed, how it was verified (commands and results), and what is left. Do not commit
   unless asked; commits are batched (AGENTS.md, Git).
