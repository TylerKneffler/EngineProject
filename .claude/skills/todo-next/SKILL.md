---
name: todo-next
description: Pick the next item from .md/todo.md (or the one named), implement it, verify it, and move it to todo_history.md in the project's format.
disable-model-invocation: true
---

# Work the next todo item

Item: `$ARGUMENTS` (if empty, choose one as below).

1. **Choose.** Read `.md/todo.md` (open work only). Without an argument, take the first unchecked item in
   the nearest "next, in order" list that can be implemented and checked on this PC. Skip performance,
   profiling and benchmark items, items that need the heavy scenes, and items waiting on the user (a
   go-ahead, a choice). Say which item you chose and why in one or two lines before starting; if the item
   is too large for one session, propose the first slice instead.
2. **Context.** Read the notes file the item points to (`*_notes.md`), and search `todo_history.md` for
   related earlier work; never read it whole.
3. **Implement** following AGENTS.md: editor-first (every result is saved scene data, every tunable a
   property shown in the inspector), terrain authored not generated, features in their own folders.
4. **Verify**: build the touched targets, run matching tests in `.local/tests`, use the `capture` skill for
   visual changes, and for editor features check the property appears, applies, and survives undo and save.
5. **Record**:
   - Remove the item from `todo.md` (leave follow-ups you found as new unchecked items in the same section).
   - Append to `todo_history.md` under a `### <Section> (<YYYY-MM-DD>)` heading at the end (reuse the last
     heading if it is the same section and date): `- [x] **<What was done, as a short sentence>.** <How:
     the settings, files and numbers that matter; what was measured or checked; known limits>`.
   - Update the notes file if the work changed how something works.
6. **Report** what changed, how it was verified (commands and results), and what is left. Do not commit
   unless asked; commits are batched (AGENTS.md, Git).
