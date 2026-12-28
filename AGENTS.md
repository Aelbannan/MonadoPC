# Agent Guidelines

## Guidelines

- **Keep vanilla behavior intact behind toggles**: Build new features and improvements behind a toggle whenever possible, so players who want to experience the vanilla game can do so.
- **Fix clearly wrong identifiers**: If you come across a variable, function, or class name that is clearly wrong or misleading, rename it to something accurate.
- **Cross-model review before committing**: Before committing new work, run a council review with two agents from a different model family than the implementation agents (e.g. `deepseek` and `neon` when implemented by Claude) and fix confirmed issues before committing.
- **Look at the running game**: `tests/scenarios/README.md` explains how to steer the game, take screenshots and record videos from a script or an agent.
